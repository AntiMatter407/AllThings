#if WITH_DEV_AUTOMATION_TESTS

#include "BlueprintEditorModule.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "GameFramework/Actor.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Widgets/Docking/SDockTab.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintScriptTabTest, "BlueprintScript.P0.ActorTab",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBlueprintScriptTabTest::RunTest(const FString&)
{
    TestTrue(TEXT("Runtime loaded"), FModuleManager::Get().IsModuleLoaded(TEXT("BlueprintScriptRuntime")));
    TestTrue(TEXT("Editor loaded"), FModuleManager::Get().IsModuleLoaded(TEXT("BlueprintScriptEditor")));

    UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/BlueprintScriptTest_%s"),
        *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package,
        TEXT("BP_ScriptTabTest"), BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    if (!TestNotNull(TEXT("Actor Blueprint"), Blueprint))
    {
        return false;
    }
    Package->SetDirtyFlag(false);
    auto& Kismet = FModuleManager::LoadModuleChecked<FBlueprintEditorModule>("Kismet");
    const FTabId Id(TEXT("BlueprintScript.Script"));
    for (int32 Pass = 0; Pass < 2; ++Pass)
    {
        auto Editor = Kismet.CreateBlueprintEditor(EToolkitMode::Standalone, nullptr, Blueprint, false);
        auto Tabs = Editor->GetTabManager();
        if (TestTrue(TEXT("Tab manager available"), Tabs.IsValid()))
        {
            auto Tab = Tabs->TryInvokeTab(Id);
            if (TestTrue(TEXT("Script tab opens"), Tab.IsValid()))
            {
                TestTrue(TEXT("Repeated invocation reuses tab"), Tabs->TryInvokeTab(Id) == Tab);
                TestTrue(TEXT("Script is docked"), Tabs->FindExistingLiveTab(Id) == Tab);
                Tab->RequestCloseTab();
                // Slate reuses a singleton while any strong reference keeps it alive.
                Tab.Reset();
                TestFalse(TEXT("Script tab closed"), Tabs->FindExistingLiveTab(Id).IsValid());
                auto Reopened = Tabs->TryInvokeTab(Id);
                TestTrue(TEXT("Script tab reopens and docks"),
                    Reopened.IsValid() && Tabs->FindExistingLiveTab(Id) == Reopened);
                TestTrue(TEXT("Reopened tab remains unique"), Tabs->TryInvokeTab(Id) == Reopened);
                AddInfo(FString::Printf(TEXT("Actor editor pass %d: Script open, close, reopen"), Pass + 1));
            }
        }
        TestTrue(TEXT("Editor closes"), Editor->CloseWindow(EAssetEditorCloseReason::AssetEditorHostClosed));
    }
    return !HasAnyErrors();
}

#endif
