#if WITH_DEV_AUTOMATION_TESTS

#include "Components/StateTreeComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "AllThings/GameFlow/AllThingsGameMode.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAllThingsGameFlowTest, "AllThings.GameFlow.StateTree",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAllThingsGameFlowTest::RunTest(const FString& Parameters)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };

    World->SetGameInstance(NewObject<UGameInstance>(GEngine));
    const FURL Url;
    if (!TestTrue(TEXT("World created the configured GameMode"), World->SetGameMode(Url)))
    {
        return false;
    }
    World->InitializeActorsForPlay(Url);
    World->BeginPlay();

    AAllThingsGameMode* Mode = World->GetAuthGameMode<AAllThingsGameMode>();
    if (!TestNotNull(TEXT("GameMode"), Mode))
    {
        return false;
    }
    UStateTreeComponent* Tree = Mode->FindComponentByClass<UStateTreeComponent>();
    if (!TestNotNull(TEXT("StateTree component"), Tree) || !TestTrue(TEXT("StateTree started"), Tree->IsRunning()))
    {
        return false;
    }

    const auto TickTree = [Tree] { Tree->TickComponent(0.016f, LEVELTICK_All, nullptr); };
    TestEqual(TEXT("Initial phase"), Mode->GetPhase(), EAllThingsPhase::Construction);
    TestFalse(TEXT("Retry before settlement rejected"), Mode->RequestRetry());
    TestTrue(TEXT("Start accepted"), Mode->RequestSimulation());
    TestFalse(TEXT("Duplicate start rejected"), Mode->RequestSimulation());
    TickTree();
    TestEqual(TEXT("StateTree entered simulation"), Mode->GetPhase(), EAllThingsPhase::Simulation);

    TestTrue(TEXT("Goal outcome accepted"), Mode->ReportSimulationEnd(EAllThingsSimulationEnd::GoalReached));
    TestFalse(TEXT("A second outcome cannot overwrite the first"), Mode->ReportSimulationEnd(EAllThingsSimulationEnd::Failed));
    TickTree();
    TestEqual(TEXT("StateTree entered settlement"), Mode->GetPhase(), EAllThingsPhase::Settlement);
    TestEqual(TEXT("Settlement retained goal result"), Mode->GetSimulationEnd(), EAllThingsSimulationEnd::GoalReached);

    TestTrue(TEXT("Retry accepted"), Mode->RequestRetry());
    TickTree();
    TestEqual(TEXT("StateTree returned to construction"), Mode->GetPhase(), EAllThingsPhase::Construction);
    TestEqual(TEXT("Result cleared for retry"), Mode->GetSimulationEnd(), EAllThingsSimulationEnd::None);

    TestTrue(TEXT("Next start accepted"), Mode->RequestSimulation());
    TickTree();
    TestTrue(TEXT("Time limit outcome accepted"), Mode->ReportSimulationEnd(EAllThingsSimulationEnd::TimeLimit));
    TickTree();
    TestEqual(TEXT("Time limit entered settlement"), Mode->GetPhase(), EAllThingsPhase::Settlement);
    TestEqual(TEXT("Settlement retained time limit result"), Mode->GetSimulationEnd(), EAllThingsSimulationEnd::TimeLimit);
    return !HasAnyErrors();
}

#endif
