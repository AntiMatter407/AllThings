#if WITH_DEV_AUTOMATION_TESTS

#include "AllThings/GravityBall/GravityBallGameMode.h"
#include "AllThings/GravityBall/GravityBallConstruction.h"
#include "AllThings/GravityBall/GravityBallPlayerController.h"
#include "Components/StateTreeComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGravityBallConstructionTest, "AllThings.GravityBall.Construction",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGravityBallConstructionTest::RunTest(const FString& Parameters)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    World->SetGameInstance(NewObject<UGameInstance>(GEngine));
    const UWorld* LabMap = LoadObject<UWorld>(nullptr, TEXT("/Game/GravityBall/GravityBallLab.GravityBallLab"));
    if (!TestNotNull(TEXT("Load the gravity ball lab map"), LabMap))
    {
        return false;
    }
    World->GetWorldSettings()->DefaultGameMode = LabMap->GetWorldSettings()->DefaultGameMode;
    const FURL Url;
    if (!TestTrue(TEXT("Configure gravity ball GameMode"), World->SetGameMode(Url)))
    {
        return false;
    }
    World->InitializeActorsForPlay(Url);
    World->BeginPlay();
    AGravityBallGameMode* Lab = World->GetAuthGameMode<AGravityBallGameMode>();
    const auto* Controller = Lab && Lab->PlayerControllerClass
        ? Cast<AGravityBallPlayerController>(Lab->PlayerControllerClass->GetDefaultObject()) : nullptr;
    if (!TestNotNull(TEXT("Map configures the gravity ball controller"), Controller)
        || !TestNotNull(TEXT("Controller Blueprint configures the input context"), Controller->WorkspaceInput.Get()))
    {
        return false;
    }
    const auto VerifyMapping = [this, Controller](const UInputAction* Action, FKey Key, EInputActionValueType Type)
    {
        return TestTrue(*Key.ToString(), Action && Action->ValueType == Type
            && Controller->WorkspaceInput->GetMappings().ContainsByPredicate([Action, Key](const FEnhancedActionKeyMapping& Mapping)
            {
                return Mapping.Action == Action && Mapping.Key == Key;
            }));
    };
    VerifyMapping(Controller->Select, EKeys::LeftMouseButton, EInputActionValueType::Boolean);
    VerifyMapping(Controller->OrbitHeld, EKeys::RightMouseButton, EInputActionValueType::Boolean);
    VerifyMapping(Controller->MouseMotion, EKeys::Mouse2D, EInputActionValueType::Axis2D);
    VerifyMapping(Controller->Zoom, EKeys::MouseWheelAxis, EInputActionValueType::Axis1D);
    VerifyMapping(Controller->HeightModifier, EKeys::LeftShift, EInputActionValueType::Boolean);
    VerifyMapping(Controller->HeightModifier, EKeys::RightShift, EInputActionValueType::Boolean);
    UGravityBallConstruction* Construction = Lab ? Lab->GetConstruction() : nullptr;
    if (!TestNotNull(TEXT("Gravity ball construction component"), Construction)
        || !TestEqual(TEXT("Opening layout has two balls"), Construction->GetDesign().Num(), 2))
    {
        return false;
    }

    const FGuid Added = Construction->AddBall();
    TestTrue(TEXT("Add ball"), Added.IsValid());
    TestTrue(TEXT("Remove ball"), Construction->RemoveBall(Added));
    FGravityBallDesign Ball = Construction->GetDesign()[1];
    Ball.Radius = -1.0;
    TestFalse(TEXT("Negative radius rejected"), Construction->EditBall(Ball));
    Ball.Radius = 0.75;
    Ball.Position = Construction->GetDesign()[0].Position;
    TestTrue(TEXT("Overlapping position can be edited"), Construction->EditBall(Ball));
    TestFalse(TEXT("Overlap blocks submission"), Lab->RequestSimulation());
    TestEqual(TEXT("Invalid submission stays in construction"), Lab->GetPhase(), EAllThingsPhase::Construction);
    TestTrue(TEXT("No snapshot created for overlap"), Construction->GetSubmittedDesign().IsEmpty());

    Ball.Position = FVector(3.0, 1.5, 2.0);
    Ball.Mass = 4.0;
    Ball.Velocity = FVector(0.0, 1.5, 0.5);
    TestTrue(TEXT("Update all ball parameters"), Construction->EditBall(Ball));
    if (!TestTrue(TEXT("Start simulation with a valid layout"), Lab->RequestSimulation())
        || !TestEqual(TEXT("Submitted layout has two balls"), Construction->GetSubmittedDesign().Num(), 2))
    {
        return false;
    }
    TestFalse(TEXT("Queued start already freezes editing"), Construction->RemoveBall(Ball.Id));
    TestEqual(TEXT("Snapshot position"), Construction->GetSubmittedDesign()[1].Position, Ball.Position);
    TestEqual(TEXT("Snapshot velocity"), Construction->GetSubmittedDesign()[1].Velocity, Ball.Velocity);
    TestEqual(TEXT("Snapshot mass"), Construction->GetSubmittedDesign()[1].Mass, Ball.Mass);
    TestEqual(TEXT("Snapshot radius"), Construction->GetSubmittedDesign()[1].Radius, Ball.Radius);

    UStateTreeComponent* Tree = Lab->FindComponentByClass<UStateTreeComponent>();
    if (!TestNotNull(TEXT("StateTree component"), Tree))
    {
        return false;
    }
    const auto TickTree = [Tree] { Tree->TickComponent(0.016f, LEVELTICK_All, nullptr); };
    TickTree();
    TestTrue(TEXT("Finish the placeholder simulation"), Lab->ReportSimulationEnd(EAllThingsSimulationEnd::TimeLimit));
    TickTree();
    TestTrue(TEXT("Retry"), Lab->RequestRetry());
    TickTree();
    TestTrue(TEXT("Retry reopens editing"), Construction->CanEditDesign());
    TestEqual(TEXT("Retry restores the submitted position"), Construction->GetDesign()[1].Position, Ball.Position);
    Ball.Position.X += 2.0;
    TestTrue(TEXT("Edit next attempt"), Construction->EditBall(Ball));
    TestEqual(TEXT("Last snapshot remains independent"), Construction->GetSubmittedDesign()[1].Position, FVector(3.0, 1.5, 2.0));
    return !HasAnyErrors();
}

#endif
