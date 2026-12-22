#include "BlueprintEditor.h"
#include "ActorScript.h"
#include "Engine/Blueprint.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"
#include "ScriptLanguage.h"
#include "BlueprintEditorModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "SScriptEditor.h"
#include "ScriptBinding.h"
#include "BlueprintScriptSubsystem.h"
#include "Interfaces/IPluginManager.h"
#include "Framework/Docking/LayoutExtender.h"
#include "Framework/Docking/LayoutService.h"
#include "Dom/JsonObject.h"
#include "Modules/ModuleManager.h"
#include "Styling/AppStyle.h"
#include "WorkflowOrientedApp/WorkflowTabFactory.h"
#include "WorkflowOrientedApp/WorkflowTabManager.h"

#define LOCTEXT_NAMESPACE "BlueprintScriptEditor"

namespace BlueprintScript
{
    const FName TabId(TEXT("BlueprintScript.Script"));

    static TSharedPtr<FTabManager::FStack> FindStack(const TSharedRef<FTabManager::FLayoutNode>& Node, FName Id)
    {
        if (const auto Stack = Node->AsStack())
        {
            for (const auto& Tab : Stack->GetTabs())
            {
                if (Tab.TabId == FTabId(Id)) return Stack;
            }
        }
        else if (const auto Splitter = Node->AsSplitter())
        {
            for (const auto& Child : Splitter->GetChildNodes())
            {
                if (auto Found = FindStack(Child, Id)) return Found;
            }
        }
        return nullptr;
    }

    // UE 5.9 applies layout extenders to the default layout, but restores the saved
    // layout instead when one exists. Preserve all unrelated tabs and splitters.
    static void DockInSavedLayout(FName LayoutName)
    {
        auto Layout = FLayoutSaveRestore::LoadFromConfig(GEditorLayoutIni, FTabManager::NewLayout(LayoutName));
        auto Primary = Layout->GetPrimaryArea().Pin();
        if (!Primary || FindStack(Primary.ToSharedRef(), TabId)) return;
        auto Documents = FindStack(Primary.ToSharedRef(), TEXT("Document"));
        if (!Documents) return;

        const auto Areas = Layout->GetAreas();
        int32 Floating = INDEX_NONE;
        for (int32 I = 0; I < Areas.Num(); ++I)
        {
            if (const auto Stack = FindStack(Areas[I], TabId))
            {
                // Only migrate the old standalone Script window, never a custom group.
                const auto Children = Areas[I]->GetChildNodes();
                if (Children.Num() != 1 || Children[0]->AsStack() != Stack || Stack->GetTabs().Num() != 1) return;
                Floating = I;
            }
        }
        Documents->AddTab(TabId, ETabState::OpenedTab);
        if (Floating != INDEX_NONE)
        {
            auto Json = Layout->ToJson();
            auto SavedAreas = Json->GetArrayField(TEXT("Areas"));
            SavedAreas.RemoveAt(Floating);
            Json->SetArrayField(TEXT("Areas"), SavedAreas);
            const int32 PrimaryIndex = Json->GetIntegerField(TEXT("PrimaryAreaIndex"));
            if (Floating < PrimaryIndex) Json->SetNumberField(TEXT("PrimaryAreaIndex"), PrimaryIndex - 1);
            const auto Migrated = FTabManager::FLayout::NewFromJson(Json);
            if (!Migrated || !Migrated->GetPrimaryArea().IsValid()) return;
            Layout = Migrated.ToSharedRef();
        }
        FLayoutSaveRestore::SaveToConfig(GEditorLayoutIni, Layout);
    }

    class FScriptTabFactory final : public FWorkflowTabFactory
    {
    public:
        explicit FScriptTabFactory(const TSharedPtr<FBlueprintEditor>& Editor)
            : FWorkflowTabFactory(TabId, Editor), Host(Editor)
        {
            bIsSingleton = true;
            InsideTabPadding = 0.0f;
            TabLabel = Label(TEXT("脚本"), TEXT("Script"));
            ViewMenuDescription = TabLabel;
            ViewMenuTooltip = Label(TEXT("打开此蓝图的脚本编辑器。"), TEXT("Show the script panel for this Blueprint."));
            TabIcon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "ClassIcon.BlueprintCore");
        }

        virtual TAttribute<FText> ConstructTabName(const FWorkflowTabSpawnInfo&) const override
        {
            return TAttribute<FText>::CreateLambda([] { return Label(TEXT("脚本"), TEXT("Script")); });
        }

        virtual TSharedRef<SWidget> CreateTabBody(const FWorkflowTabSpawnInfo&) const override
        {
            return SNew(SScriptEditor).Host(Host);
        }

    private:
        TWeakPtr<FBlueprintEditor> Host;
    };
}

class FBlueprintScriptEditorModule final : public IModuleInterface
{
public:
    virtual void StartupModule() override
    {
        if (IsRunningCommandlet()) return;
        UBlueprintScriptSubsystem::EditorResolver().BindLambda([](const FString& Package) -> FString
        {
            const FString Relative = BlueprintScript::PathForPackage(Package);
            if (Relative.IsEmpty()) return {};
            const FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / Relative);
            if (!FPaths::FileExists(File)) return {};
            const FString Compiler = FPaths::ConvertRelativePathToFull(
                IPluginManager::Get().FindPlugin(TEXT("BlueprintScript"))->GetBaseDir() / TEXT("Tools/TypeScript/compiler.cjs"));
            const FString Args = FString::Printf(TEXT("\"%s\" \"%s\""), *Compiler, *File);
            FString Output, Error;
            int32 Code = -1;
            if (!FPlatformProcess::ExecProcess(TEXT("node"), *Args, &Code, &Output, &Error) || Code)
            {
                UE_LOG(LogTemp, Error, TEXT("BlueprintScript: Node compile failed for %s (%d): %s %s"), *File, Code, *Error, *Output);
                return {};
            }
            return Output.TrimStartAndEnd() / (FPaths::GetBaseFilename(File) + TEXT(".bindings.json"));
        });
        if (GEditor) InstallEditorHooks();
        else FCoreDelegates::GetOnPostEngineInit().AddRaw(this, &FBlueprintScriptEditorModule::InstallEditorHooks);
    }

    void InstallEditorHooks()
    {
        CreatedHandle = IAssetRegistry::GetChecked().OnInMemoryAssetCreated().AddStatic(&BlueprintScript::OnAssetCreated);
        RenamedHandle = IAssetRegistry::GetChecked().OnAssetRenamed().AddStatic(&BlueprintScript::OnAssetRenamed);
        ClassHandle = FCoreUObjectDelegates::OnObjectConstructed.AddStatic(&BlueprintScript::ObserveClass);
        auto& Kismet = FModuleManager::LoadModuleChecked<FBlueprintEditorModule>("Kismet");
        FlushHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
        {
            BlueprintScript::FlushSavedBlueprints();
            return true;
        }));
        SavedHandle = UPackage::PackageSavedWithContextEvent.AddLambda(
            [](const FString&, UPackage* Package, FObjectPostSaveContext Context)
            {
                if (!IsInGameThread() || !Package || Context.IsCooking() || Context.IsFromAutoSave() ||
                    (Context.GetSaveFlags() & SAVE_KeepDirty) || !GEditor || GEditor->PlayWorld) return;
                if (auto* BP = Cast<UBlueprint>(Package->FindAssetInPackage()))
                    BlueprintScript::ExportSavedBlueprint(*BP);
            });
        TabsHandle = Kismet.OnRegisterTabsForEditor().AddLambda(
            [](FWorkflowAllowedTabSet& Tabs, FName, TSharedPtr<FBlueprintEditor> Editor)
            {
                const auto* BP = Editor ? Editor->GetBlueprintObj() : nullptr;
                if (!BP || !BlueprintScript::IsSupportedBlueprint(*BP)) return;
                BlueprintScript::BeginScriptSession(Editor);
                if (!Tabs.GetFactory(BlueprintScript::TabId))
                {
                    Tabs.RegisterFactory(MakeShared<BlueprintScript::FScriptTabFactory>(Editor));
                }
            });
        LayoutHandle = Kismet.OnRegisterLayoutExtensions().AddLambda([](FLayoutExtender& Layout)
        {
            BlueprintScript::DockInSavedLayout(TEXT("Blueprints_Unified_Components_v7"));
            BlueprintScript::DockInSavedLayout(TEXT("Blueprints_Unified_v5"));
            Layout.ExtendLayout(FTabId(TEXT("Document")), ELayoutExtensionPosition::After,
                FTabManager::FTab(BlueprintScript::TabId, ETabState::OpenedTab));
        });
    }

    virtual void ShutdownModule() override
    {
        if (IsRunningCommandlet()) return;
        UBlueprintScriptSubsystem::EditorResolver().Unbind();
        FCoreDelegates::GetOnPostEngineInit().RemoveAll(this);
        UPackage::PackageSavedWithContextEvent.Remove(SavedHandle);
        FTSTicker::GetCoreTicker().RemoveTicker(FlushHandle);
        BlueprintScript::ClearScriptSessions();
        FCoreUObjectDelegates::OnObjectConstructed.Remove(ClassHandle);
        if (IAssetRegistry* Registry = IAssetRegistry::Get())
        {
            Registry->OnInMemoryAssetCreated().Remove(CreatedHandle);
            Registry->OnAssetRenamed().Remove(RenamedHandle);
        }
        if (auto* Kismet = FModuleManager::GetModulePtr<FBlueprintEditorModule>("Kismet"))
        {
            Kismet->OnRegisterTabsForEditor().Remove(TabsHandle);
            Kismet->OnRegisterLayoutExtensions().Remove(LayoutHandle);
        }
    }

private:
    FDelegateHandle CreatedHandle;
    FDelegateHandle RenamedHandle, ClassHandle;
    FDelegateHandle SavedHandle;
    FTSTicker::FDelegateHandle FlushHandle;
    FDelegateHandle TabsHandle;
    FDelegateHandle LayoutHandle;
};

IMPLEMENT_MODULE(FBlueprintScriptEditorModule, BlueprintScriptEditor)

#undef LOCTEXT_NAMESPACE
