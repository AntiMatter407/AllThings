#if WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Modules/ModuleManager.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAllThingsStartupTest, "AllThings.Startup.Editor",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAllThingsStartupTest::RunTest(const FString& Parameters)
{
    TestTrue(TEXT("Runtime module loaded"), FModuleManager::Get().IsModuleLoaded(TEXT("AllThings")));
    TestTrue(TEXT("Editor module loaded"), FModuleManager::Get().IsModuleLoaded(TEXT("AllThingsEditor")));

    UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
    if (TestNotNull(TEXT("Editor world"), World))
    {
        AddInfo(FString::Printf(TEXT("Editor world: %s"), *World->GetPathName()));
        TestTrue(TEXT("World initialized"), World->IsInitialized());
    }
    return !HasAnyErrors();
}

#endif
