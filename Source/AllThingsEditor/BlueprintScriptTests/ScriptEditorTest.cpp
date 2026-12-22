#if WITH_DEV_AUTOMATION_TESTS

#include "SScriptEditor.h"
#include "ScriptAccessActor.h"
#include "Editor.h"
#include "Engine/World.h"
#include "HAL/PlatformFileManager.h"
#include "BlueprintScriptSettings.h"
#include "ActorScript.h"
#include "BlueprintEditor.h"
#include "UObject/SavePackage.h"
#include "ScriptLanguage.h"
#include "ScriptBinding.h"
#include "BlueprintEditorModule.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "GameFramework/Actor.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Slate/WidgetRenderer.h"
#include "ImageUtils.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Text/SMultiLineEditableText.h"

#include "ScriptFolds.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScriptRegionsTest, "BlueprintScript.Editor.Regions",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FScriptRegionsTest::RunTest(const FString&)
{
    BlueprintScript::FScriptFolds Folds;
    const FString Source = TEXT("// #region A\n//#region B\nvalue\n//#endregion\n// #endregion\n")
        TEXT("/*\n// #region ignored\n*/\n// #endregion\n// #regional\nx\n// #endregion");
    Folds.Parse(Source);
    TestEqual(TEXT("Only standalone markers"), Folds.Ends.Num(), 2);
    TestEqual(TEXT("Nested region"), Folds.Ends.FindRef(1), 3);
    Folds.Closed.Add(0);
    Folds.Project(Source);
    TestFalse(TEXT("Collapsed"), Folds.View.Contains(TEXT("value")));
    Folds.Closed.Reset();
    Folds.Project(Source);
    TestEqual(TEXT("Expanded"), Folds.View, Source);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScriptAccessTest, "BlueprintScript.P4.ClassAccess",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FScriptAccessTest::RunTest(const FString&)
{
    using namespace BlueprintScript;
    UWorld* World = GEditor->GetEditorWorldContext().World();
    if (!World) return false;
    FActorSpawnParameters Spawn;
    Spawn.ObjectFlags = RF_Transient;
    auto* Instance = World->SpawnActor<AScriptAccessActor>(Spawn);
    if (!Instance) return false;
    ON_SCOPE_EXIT { World->DestroyActor(Instance); };
    const auto* Template = GetDefault<AScriptAccessActor>();
    for (const FName Name : {FName(TEXT("InstanceValue")),FName(TEXT("TemplateValue"))})
    {
        auto* Field = Template->GetClass()->FindPropertyByName(Name);
        if (!TestNotNull(TEXT("Reflected test property"),Field)) return false;
        const bool InstanceOnly = Name == TEXT("InstanceValue");
        TestEqual(TEXT("Instance permissions"),IsScriptFieldEditable(*Instance,*Field),InstanceOnly);
        TestEqual(TEXT("CDO permissions"),IsScriptFieldEditable(*Template,*Field),!InstanceOnly);
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScriptSessionTest, "BlueprintScript.P2.Session",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FScriptSessionTest::RunTest(const FString&)
{
    using namespace BlueprintScript;
    const FString Name = TEXT("BP_Session_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    TGuardValue<FString> Root(GetMutableDefault<UBlueprintScriptSettings>()->ScriptRoot.Path,TEXT("Saved/BlueprintScriptTests"));
    TGuardValue<FString> Suffix(GetMutableDefault<UBlueprintScriptSettings>()->ScriptSuffix,TEXT("Script"));
    const FString Path = TEXT("Saved/BlueprintScriptTests/") + Name + TEXT("_Script.ts");
    const FString File = FPaths::ProjectDir() / Path;
    const FString AssetFile = File + TEXT(".uasset");
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
    auto* Package = CreatePackage(*(TEXT("/Game/") + Name));
    auto* BP = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(),Package,*Name,BPTYPE_Normal,
        UBlueprint::StaticClass(),UBlueprintGeneratedClass::StaticClass());
    if (!BP) return false;
    ON_SCOPE_EXIT {
        Package->SetDirtyFlag(false);
        IFileManager::Get().Delete(*File);
        IFileManager::Get().Delete(*AssetFile);
    };
    auto* Actor = BP->GeneratedClass->GetDefaultObject<AActor>();
    Actor->InitialLifeSpan = 12;
    FString Source = ActorSource(*BP,Name+TEXT("_Script"));
    Actor->InitialLifeSpan = 0;
    FText Error;
    if (!FFileHelper::SaveStringToFile(Source,*File) || BoundPath(*BP) != Path) return false;
    Package->SetDirtyFlag(false);
    auto& Kismet = FModuleManager::LoadModuleChecked<FBlueprintEditorModule>("Kismet");
    auto Editor = Kismet.CreateBlueprintEditor(EToolkitMode::Standalone,nullptr,BP,false);
    ON_SCOPE_EXIT { Editor->CloseWindow(EAssetEditorCloseReason::AssetEditorHostClosed); };
    TestTrue(TEXT("Opening keeps asset authoritative"), Actor->InitialLifeSpan == 0 && !Package->IsDirty());
    auto Tab = Editor->GetTabManager()->TryInvokeTab(FTabId(TEXT("BlueprintScript.Script")));
    if (!Tab) return false;
    auto Panel = StaticCastSharedPtr<SScriptEditor>(Tab->GetContent().ToSharedPtr());
    Source.ReplaceInline(TEXT("\"InitialLifeSpan\": 12"),TEXT("\"InitialLifeSpan\": 24"));
    FFileHelper::SaveStringToFile(Source,*File);
    Panel->Sync();
    TestEqual(TEXT("External save isolated"),Actor->InitialLifeSpan,0.f);
    Panel->Reload();
    TestTrue(TEXT("Explicit load dirty"), Actor->InitialLifeSpan == 24 && Package->IsDirty());
    Actor->InitialLifeSpan = 36;
    BeginScriptSession(StaticCastSharedRef<FBlueprintEditor>(Editor));
    FString Disk;
    TestTrue(TEXT("Re-register does not reload or export"), Actor->InitialLifeSpan == 36 &&
        FFileHelper::LoadFileToString(Disk,*File) && Disk == Source);
    FSavePackageArgs Args;
    Args.TopLevelFlags = RF_Public | RF_Standalone;
    Args.SaveFlags = SAVE_FromAutosave | SAVE_KeepDirty;
    TestTrue(TEXT("Autosave isolated"),UPackage::SavePackage(Package,BP,*AssetFile,Args) &&
        FFileHelper::LoadFileToString(Disk,*File) && Disk == Source);
    Args.SaveFlags = SAVE_None;
    if (!UPackage::SavePackage(Package,BP,*AssetFile,Args)) return false;
    Actor->InitialLifeSpan=42;
    Package->SetDirtyFlag(true);
    FlushSavedBlueprints();
    TestTrue(TEXT("Post-save changes are not exported"), FFileHelper::LoadFileToString(Disk,*File) && Disk==Source);
    Actor->InitialLifeSpan=36;
    if (!UPackage::SavePackage(Package,BP,*AssetFile,Args)) return false;
    ExportSavedBlueprint(*BP);
    FlushSavedBlueprints();
    TestTrue(TEXT("Asset save exports"),
        FFileHelper::LoadFileToString(Disk,*File) && Disk.Contains(TEXT("\"InitialLifeSpan\": 36")));
    {
        const FString OtherName = Name + TEXT("_Other");
        auto* OtherPackage = CreatePackage(*(TEXT("/Game/") + OtherName));
        auto* Other = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(),OtherPackage,*OtherName,
            BPTYPE_Normal,UBlueprint::StaticClass(),UBlueprintGeneratedClass::StaticClass());
        if (!Other) return false;
        const FString OtherFile = FPaths::GetPath(File) / (OtherName + TEXT("_Script.ts"));
        if (!FFileHelper::SaveStringToFile(ActorSource(*Other,OtherName+TEXT("_Script")),*OtherFile)) return false;
        OtherPackage->SetDirtyFlag(false);
        auto OtherEditor = Kismet.CreateBlueprintEditor(EToolkitMode::Standalone,nullptr,Other,false);
        FDelegateHandle WrittenHandle;
        ON_SCOPE_EXIT {
            OnScriptWritten().Remove(WrittenHandle);
            OtherEditor->CloseWindow(EAssetEditorCloseReason::AssetEditorHostClosed);
            IFileManager::Get().Delete(*OtherFile);
        };
        BeginScriptSession(StaticCastSharedRef<FBlueprintEditor>(OtherEditor));
        int32 FirstWrites = 0, OtherWrites = 0;
        WrittenHandle = OnScriptWritten().AddLambda([&](UBlueprint& Written)
        {
            if (&Written != BP && &Written != Other) return;
            UBlueprint* Next = &Written == BP ? Other : BP;
            if (&Written == BP) ++FirstWrites;
            else ++OtherWrites;
            Next->GeneratedClass->GetDefaultObject<AActor>()->InitialLifeSpan += 1;
            ExportSavedBlueprint(*Next);
            ExportSavedBlueprint(*Next);
            FlushSavedBlueprints();
        });
        auto& Files = FPlatformFileManager::Get().GetPlatformFile();
        Actor->InitialLifeSpan = 37;
        if (!Files.SetReadOnly(*File,true)) return false;
        ON_SCOPE_EXIT { Files.SetReadOnly(*File,false); };
        ExportSavedBlueprint(*BP);
        FlushSavedBlueprints();
        FString Unchanged;
        TestTrue(TEXT("Read-only failure preserves script"),FirstWrites==0 &&
            FFileHelper::LoadFileToString(Unchanged,*File) && Unchanged==Disk);
        if (!Files.SetReadOnly(*File,false)) return false;
        ExportSavedBlueprint(*BP);
        FlushSavedBlueprints();
        TestTrue(TEXT("Retry writes only A"),FirstWrites==1 && OtherWrites==0);
        FlushSavedBlueprints();
        FlushSavedBlueprints();
        FString OtherDisk;
        TestTrue(TEXT("A to B to A writes once each"),FirstWrites==1 && OtherWrites==1 &&
            FFileHelper::LoadFileToString(OtherDisk,*OtherFile) && OtherDisk.Contains(TEXT("\"InitialLifeSpan\": 1")));
        TestTrue(TEXT("No recursive write to A"),FFileHelper::LoadFileToString(Disk,*File) &&
            Disk.Contains(TEXT("\"InitialLifeSpan\": 37")));
    }
    Disk.ReplaceInline(TEXT("\"InitialLifeSpan\": 37"), TEXT("\"InitialLifeSpan\": 48"));
    FFileHelper::SaveStringToFile(Disk,*File);
    Actor->InitialLifeSpan = 60;
    Package->SetDirtyFlag(true);
    FString Preserved;
    if (!UPackage::SavePackage(Package,BP,*AssetFile,Args)) return false;
    FlushSavedBlueprints();
    TestTrue(TEXT("Independent disk edits preserved on asset save"),
        FFileHelper::LoadFileToString(Preserved,*File) && Preserved == Disk && Actor->InitialLifeSpan == 60);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScriptSaveSyncTest, "BlueprintScript.P2.SaveSync",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FScriptSaveSyncTest::RunTest(const FString&)
{
    using namespace BlueprintScript;
    const FString Name = TEXT("BP_SaveSync_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString Folder = TEXT("Saved/BlueprintScriptTests");
    TGuardValue<FString> Root(GetMutableDefault<UBlueprintScriptSettings>()->ScriptRoot.Path, Folder);
    TGuardValue<FString> Suffix(GetMutableDefault<UBlueprintScriptSettings>()->ScriptSuffix, TEXT("Script"));
    const FString Path = Folder / (Name + TEXT("_Script.ts"));
    const FString File = FPaths::ProjectDir() / Path;
    const FString AssetFile = FPackageName::LongPackageNameToFilename(
        *(TEXT("/Game/") + Name), FPackageName::GetAssetPackageExtension());
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
    auto* Package = CreatePackage(*(TEXT("/Game/") + Name));
    auto* BP = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, *Name, BPTYPE_Normal,
        UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    if (!BP) return false;
    ON_SCOPE_EXIT
    {
        Package->SetDirtyFlag(false);
        IFileManager::Get().Delete(*File);
        IFileManager::Get().Delete(*AssetFile);
    };
    auto* Actor = BP->GeneratedClass->GetDefaultObject<AActor>();
    Actor->InitialLifeSpan = 12;
    FString Source = ActorSource(*BP, Name + TEXT("_Script"));
    Actor->InitialLifeSpan = 0;
    if (!FFileHelper::SaveStringToFile(Source, *File)) return false;
    FSavePackageArgs Args;
    Args.TopLevelFlags = RF_Public | RF_Standalone;
    if (!TestTrue(TEXT("Save initial Blueprint"), UPackage::SavePackage(Package, BP, *AssetFile, Args))) return false;

    auto& Kismet = FModuleManager::LoadModuleChecked<FBlueprintEditorModule>("Kismet");
    auto Editor = Kismet.CreateBlueprintEditor(EToolkitMode::Standalone, nullptr, BP, false);
    ON_SCOPE_EXIT { Editor->CloseWindow(EAssetEditorCloseReason::AssetEditorHostClosed); };
    auto Tab = Editor->GetTabManager()->TryInvokeTab(FTabId(TEXT("BlueprintScript.Script")));
    if (!Tab) return false;
    auto Panel = StaticCastSharedPtr<SScriptEditor>(Tab->GetContent().ToSharedPtr());
    Panel->Sync();
    auto& Doc = Panel->GetDocument();
    Package->SetDirtyFlag(false);

    Actor->InitialLifeSpan = 15;
    if (!TestTrue(TEXT("Save Blueprint syncs script"), UPackage::SavePackage(Package, BP, *AssetFile, Args))) return false;
    FlushSavedBlueprints();
    FString Disk;
    TestTrue(TEXT("Saved Blueprint updates memory script"),
        Doc.Text.Contains(TEXT("\"InitialLifeSpan\": 15")) && !Panel->IsDirty());
    TestTrue(TEXT("Saved Blueprint updates disk script"),
        FFileHelper::LoadFileToString(Disk, *File) && Disk.Contains(TEXT("\"InitialLifeSpan\": 15")));
    TArray<uint8> BlueprintBeforeScriptSave;
    FFileHelper::LoadFileToArray(BlueprintBeforeScriptSave, *AssetFile);

    Doc.Text.ReplaceInline(TEXT("\"InitialLifeSpan\": 15"), TEXT("\"InitialLifeSpan\": 25"));
    Panel->RefreshView();
    TestTrue(TEXT("Script edit stays in memory"), Panel->IsDirty() && Actor->InitialLifeSpan == 15 &&
        FFileHelper::LoadFileToString(Disk, *File) && Disk.Contains(TEXT("\"InitialLifeSpan\": 15")));
    Tab->RequestCloseTab();
    Tab.Reset();
    Panel.Reset();
    Tab = Editor->GetTabManager()->TryInvokeTab(FTabId(TEXT("BlueprintScript.Script")));
    if (!TestTrue(TEXT("Reopen Script tab"), Tab.IsValid())) return false;
    Panel = StaticCastSharedPtr<SScriptEditor>(Tab->GetContent().ToSharedPtr());
    TestTrue(TEXT("Script memory survives closing the tab"),
        Panel->IsDirty() && Doc.Text.Contains(TEXT("\"InitialLifeSpan\": 25")) &&
        FFileHelper::LoadFileToString(Disk, *File) && Disk.Contains(TEXT("\"InitialLifeSpan\": 15")));
    const FString ValidDraft = Doc.Text;
    Doc.Text += TEXT("\nconst bad = ;");
    Panel->CompileScript();
    TestTrue(TEXT("Compile reports syntax error without saving"), !Doc.Problem.IsEmpty() && Panel->IsDirty() &&
        FFileHelper::LoadFileToString(Disk, *File) && Disk.Contains(TEXT("\"InitialLifeSpan\": 15")));
    Panel->Save();
    TestTrue(TEXT("Saving does not require compilation"), !Panel->IsDirty() &&
        FFileHelper::LoadFileToString(Disk, *File) && Disk.Contains(TEXT("const bad")));
    Doc.Text = ValidDraft;
    Panel->CompileScript();
    TestTrue(TEXT("Compile leaves draft, disk and live Blueprint alone"), Doc.Problem.IsEmpty() && Panel->IsDirty() &&
        Actor->InitialLifeSpan == 15 && FFileHelper::LoadFileToString(Disk, *File) && Disk.Contains(TEXT("const bad")));
    Panel->Save();
    TestTrue(TEXT("Save Script updates disk script"),
        FFileHelper::LoadFileToString(Disk, *File) && Disk.Contains(TEXT("\"InitialLifeSpan\": 25")));
    TestTrue(TEXT("Save leaves memory Blueprint alone"), Actor->InitialLifeSpan == 15 && !Panel->IsDirty());
    Panel->Reload();
    TestTrue(TEXT("Explicit load updates memory Blueprint"),
        Actor->InitialLifeSpan == 25 && Package->IsDirty() && !Panel->IsDirty());
    TArray<uint8> BlueprintAfterScriptSave;
    FFileHelper::LoadFileToArray(BlueprintAfterScriptSave, *AssetFile);
    TestTrue(TEXT("Save Script leaves disk Blueprint untouched"), BlueprintBeforeScriptSave == BlueprintAfterScriptSave);

    Actor->InitialLifeSpan = 35;
    if (!TestTrue(TEXT("Save Blueprint after script save"),
        UPackage::SavePackage(Package, BP, *AssetFile, Args))) return false;
    FlushSavedBlueprints();
    TestTrue(TEXT("Save Blueprint updates disk and memory script"),
        FFileHelper::LoadFileToString(Disk, *File) && Disk.Contains(TEXT("\"InitialLifeSpan\": 35")) &&
        Doc.Text.Contains(TEXT("\"InitialLifeSpan\": 35")) && !Panel->IsDirty());
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintScriptEditorTest, "BlueprintScript.P2.InlineEditor",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBlueprintScriptEditorTest::RunTest(const FString&)
{
    using namespace BlueprintScript;
    const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    TGuardValue<FString> Root(GetMutableDefault<UBlueprintScriptSettings>()->ScriptRoot.Path,TEXT("Saved/BlueprintScriptTests"));
    TGuardValue<FString> Suffix(GetMutableDefault<UBlueprintScriptSettings>()->ScriptSuffix,TEXT("Script"));
    const FString Path = TEXT("Saved/BlueprintScriptTests/BP_") + Id + TEXT("_Script.ts");
    const FString File = FPaths::ProjectDir() / Path;
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
    const FString Original = TEXT("export default class BP_Pawn_Script {\n")
        TEXT("\t// 初始速度，单位 cm/s\n")
        TEXT("\tprivate speed: number = 120;\n\n")
        TEXT("\t// @BS.Event() ignored() {}\n")
        TEXT("\toverride ReceiveBeginPlay(): void {\n\t\tthis.speed = 120;\n\t}\n\n")
        TEXT("\tprivate helper() { return '@BS.Bind() fake() {}'; }\n\n")
        TEXT("\t@BS.Function({ category: 'Physics' })\n")
        TEXT("\tdistance(time: number): number {\n")
        TEXT("\t\treturn this.speed * time;\n\t}\n}\n");
    if (!FFileHelper::SaveStringToFile(Original, *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)) return false;
    ON_SCOPE_EXIT { IFileManager::Get().Delete(*File); };

    auto* Package = CreatePackage(*(TEXT("/Game/BP_") + Id));
    auto* BP = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, *(TEXT("BP_")+Id),
        BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    FText Error;
    if (!BP || !TestEqual(TEXT("Discover fixture"), BoundPath(*BP), Path)) return false;
    Package->SetDirtyFlag(false);
    auto& Kismet = FModuleManager::LoadModuleChecked<FBlueprintEditorModule>("Kismet");
    auto Editor = Kismet.CreateBlueprintEditor(EToolkitMode::Standalone, nullptr, BP, false);
    ON_SCOPE_EXIT { Editor->CloseWindow(EAssetEditorCloseReason::AssetEditorHostClosed); };
    auto Tabs = Editor->GetTabManager();
    const FTabId ScriptId(TEXT("BlueprintScript.Script"));
    auto Viewport = Tabs->TryInvokeTab(FTabId(TEXT("SCSViewport")));
    auto Tab = Tabs->TryInvokeTab(ScriptId);
    if (!TestTrue(TEXT("Both tabs opened"), Tab && Viewport)) return false;
    TestTrue(TEXT("Script shares the Viewport stack"), Tab->GetParentDockTabStack().IsValid() &&
        Tab->GetParentDockTabStack() == Viewport->GetParentDockTabStack());
    auto Panel = StaticCastSharedPtr<SScriptEditor>(Tab->GetContent().ToSharedPtr());
    Panel->Sync();
    auto Code = Panel->GetCodeBox();
    TestTrue(TEXT("Status log is read-only and selectable"), Panel->GetStatusLog()->IsReadOnly());
    TestFalse(TEXT("Default hides method body"), Code->GetText().ToString().Contains(TEXT("this.speed = 120")));
    Panel->SetFoldDepth(0);
    TestFalse(TEXT("Class folds"), Code->GetText().ToString().Contains(TEXT("ReceiveBeginPlay")));
    Panel->ToggleAllFolds();
    TestTrue(TEXT("Toggle all expands every fold"), Code->GetText().ToString().Contains(TEXT("this.speed = 120")));
    Panel->ToggleAllFolds();
    TestFalse(TEXT("Toggle all folds every block again"), Code->GetText().ToString().Contains(TEXT("ReceiveBeginPlay")));
    Panel->ToggleFold(0);
    TestTrue(TEXT("Nested fold retained"), Code->GetText().ToString().Contains(TEXT("ReceiveBeginPlay")) &&
        !Code->GetText().ToString().Contains(TEXT("this.speed = 120")));
    Panel->FindMatches(FText::FromString(TEXT("this.speed = 120")));
    TestTrue(TEXT("Search reveals target only"),Code->GetText().ToString().Contains(TEXT("this.speed = 120")) &&
        !Code->GetText().ToString().Contains(TEXT("return this.speed")) && !Panel->IsDirty());
    Panel->FindMatches(FText::GetEmpty());
    Panel->SetFoldDepth(1);
    Code->GoTo(FTextLocation(0,0));
    Code->InsertTextAtCursor(FString(TEXT("// edit\n")));
    Panel->Save();
    FString FoldedDisk;
    TestTrue(TEXT("Folded edit preserves all hidden bodies"),FFileHelper::LoadFileToString(FoldedDisk,*File) &&
        FoldedDisk.Equals(TEXT("// edit\n")+Original,ESearchCase::CaseSensitive));
    FFileHelper::SaveStringToFile(Original,*File,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    Panel->Reload();
    TestEqual(TEXT("Only two reflection methods"), FindReflectedMethods(Original).Num(), 2);
    TestTrue(TEXT("Full script by default"), Panel->VisibleEditor() == Code);
    Panel->ToggleMethods();
    auto First = Panel->VisibleEditor();
    Panel->FindMatches(FText::FromString(TEXT("this.speed")));
    Panel->StepMatch(1);
    TestTrue(TEXT("Next method"), Panel->VisibleEditor() != First);
    Panel->StepMatch(-1);
    TestTrue(TEXT("Previous method"), Panel->VisibleEditor() == First);
    Panel->FindMatches(FText::GetEmpty());
    if (!TestTrue(TEXT("Filtered view hides helpers"), First != Code &&
        First->GetText().ToString().Contains(TEXT("ReceiveBeginPlay")) &&
        !First->GetText().ToString().Contains(TEXT("helper")))) return false;
    First->SelectAllText();
    First->InsertTextAtCursor(FString(TEXT("\toverride ReceiveBeginPlay(): void {\n\t\tthis.speed = 1250;\n\t}")));
    Panel->Save();
    FString FilteredDisk;
    TestTrue(TEXT("Hidden source preserved"), FFileHelper::LoadFileToString(FilteredDisk, *File) &&
        FilteredDisk.Equals(Original.Replace(TEXT("this.speed = 120"), TEXT("this.speed = 1250")), ESearchCase::CaseSensitive));
    First.Reset();
    Panel->ToggleMethods();
    if (FParse::Param(FCommandLine::Get(), TEXT("ScriptEditorScreenshot")) &&
        !FParse::Param(FCommandLine::Get(), TEXT("NullRHI")))
    {
        TArray<FColor> Pixels;
        const FVector2D Size(1060, 540);
        TSharedPtr<SWidget> Surface = Panel;
        for (auto Parent = Panel->GetParentWidget(); Parent; Parent = Parent->GetParentWidget())
        {
            if (Parent->GetType() == TEXT("SDockingTabStack"))
            {
                Surface = Parent;
                break;
            }
        }
        FWidgetRenderer* Renderer = new FWidgetRenderer(true);
        auto* Target = Renderer->DrawWidget(Surface.ToSharedRef(), Size);
        if (TestTrue(TEXT("Render Blueprint editor"), Target &&
            Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels)))
        {
            for (auto& Pixel : Pixels) Pixel.A = 255;
            const FString Output = FPaths::ProjectSavedDir() / TEXT("BlueprintScriptEditor.png");
            TestTrue(TEXT("Save preview"), FImageUtils::SaveImageByExtension(*Output, FImageView(Pixels.GetData(), Size.X, Size.Y)));
        }
        BeginCleanup(Renderer);
    }
    Panel->SetFoldDepth(MAX_int32);
    TestEqual(TEXT("Read full TS into Slate"), Code->GetText().ToString().Replace(TEXT("\r"), TEXT("")), FilteredDisk);
    const FString Updated = TEXT("export default class ActorTest { count = 2; }");
    Code->SelectAllText();
    Code->InsertTextAtCursor(Updated);
    TestTrue(TEXT("Local edit dirty"), Panel->IsDirty());
    Panel->Save();
    FString Disk;
    TestTrue(TEXT("Saved TS"), FFileHelper::LoadFileToString(Disk, *File) && Disk == Updated && !Panel->IsDirty());
    Code->SelectAllText();
    Code->InsertTextAtCursor(FString(TEXT("// unsaved")));
    Code.Reset();
    Panel.Reset();
    Tab->RequestCloseTab();
    Tab.Reset();
    Tab = Tabs->TryInvokeTab(ScriptId);
    if (!Tab) return false;
    Panel = StaticCastSharedPtr<SScriptEditor>(Tab->GetContent().ToSharedPtr());
    TestEqual(TEXT("Draft on reopen"), Panel->GetCodeBox()->GetText().ToString(), FString(TEXT("// unsaved")));
    Panel->Save();
    TestFalse(TEXT("Saved restored draft"), Panel->IsDirty());

    FScriptDocument Doc;
    Doc.Open(Path);
    Doc.Text = TEXT("local");
    FFileHelper::SaveStringToFile(TEXT("external"), *File);
    TestFalse(TEXT("Conflict refused"), Doc.Save());
    TestTrue(TEXT("Local and disk preserved"), Doc.bConflict && Doc.Text == TEXT("local") &&
        FFileHelper::LoadFileToString(Disk, *File) && Disk == TEXT("external"));
    TestTrue(TEXT("Explicit reload"), Doc.Reload() && Doc.Text == Disk && !Doc.Dirty());
    const FString EmptyFile = File;
    if (!IFileManager::Get().Delete(*File)) return false;
    Panel->Sync();
    TestTrue(TEXT("Missing optional script"),BoundPath(*BP).IsEmpty());
    if (!FFileHelper::SaveStringToFile(TEXT(""), *EmptyFile)) return false;
    Package->SetDirtyFlag(false);
    Panel->Sync();
    auto EmptyCode = Panel->GetCodeBox();
    TestTrue(TEXT("Zero byte file opens in full editor"), Panel->VisibleEditor() == EmptyCode &&
        EmptyCode->GetText().IsEmpty() && !EmptyCode->IsTextReadOnly());
    const FString Starter = TEXT("export default class BP_Pawn_Script {}");
    EmptyCode->InsertTextAtCursor(Starter);
    {
        auto& I18n = FInternationalization::Get();
        const FString OriginalLanguage = I18n.GetCurrentLanguage()->GetName();
        ON_SCOPE_EXIT { I18n.SetCurrentLanguage(OriginalLanguage); };
        TestTrue(TEXT("Set UE language to Chinese"), I18n.SetCurrentLanguage(TEXT("zh-Hans")));
        TestEqual(TEXT("Chinese tab"), Tab->GetTabLabel().ToString(), FString(TEXT("脚本")));
        TestTrue(TEXT("Set UE language to English"), I18n.SetCurrentLanguage(TEXT("en")));
        TestEqual(TEXT("English tab"), Tab->GetTabLabel().ToString(), FString(TEXT("Script")));
        TestTrue(TEXT("Language keeps edits"), Panel->IsDirty() && EmptyCode->GetText().ToString() == Starter);
    }
    Panel->Save();
    Panel->ToggleMethods();
    TestTrue(TEXT("Empty class stays editable"), Panel->VisibleEditor() == EmptyCode &&
        FFileHelper::LoadFileToString(Disk, *EmptyFile) && Disk == Starter);
    return !HasAnyErrors();
}
#endif
