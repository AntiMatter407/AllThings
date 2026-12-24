#if WITH_DEV_AUTOMATION_TESTS

#include "AllThings/GravityBall/GravityBallGameMode.h"
#include "AllThings/GravityBall/GravityBallConstruction.h"
#include "AllThings/BuildWorkspace/GravityBallPlayerController.h"
#include "AllThings/BuildWorkspace/GravityBallWorkspaceWidget.h"
#include "AllThings/SimulationSession/SimulationSession.h"
#include "Components/EditableTextBox.h"
#include "Components/StateTreeComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EnhancedInputSubsystems.h"
#include "GameFramework/PlayerInput.h"
#include "GameFramework/WorldSettings.h"
#include "InputAction.h"
#include "InputKeyEventArgs.h"
#include "InputMappingContext.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "TimerManager.h"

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

    auto* WorkspaceController = World->SpawnActor<AGravityBallPlayerController>(Lab->PlayerControllerClass);
    if (!TestNotNull(TEXT("Workspace controller"), WorkspaceController))
    {
        return false;
    }
    ULocalPlayer* LocalPlayer = NewObject<ULocalPlayer>(GEngine);
    LocalPlayer->PlayerAdded(nullptr, FPlatformUserId::CreateFromInternalId(0));
    ON_SCOPE_EXIT { LocalPlayer->PlayerRemoved(); };
    WorkspaceController->SetPlayer(LocalPlayer);
    auto* EnhancedInput = LocalPlayer->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>();
    if (!TestNotNull(TEXT("Local player Enhanced Input"), EnhancedInput)
        || !TestNotNull(TEXT("Enhanced Input component"), WorkspaceController->InputComponent.Get())
        || !TestNotNull(TEXT("Player input"), WorkspaceController->PlayerInput.Get()))
    {
        return false;
    }
    FModifyContextOptions Options;
    Options.bForceImmediately = true;
    EnhancedInput->RequestRebuildControlMappings(Options);
    auto* Workspace = CreateWidget<UGravityBallWorkspaceWidget>(
        WorkspaceController, WorkspaceController->WorkspaceClass.LoadSynchronous());
    if (!TestNotNull(TEXT("Workspace widget loaded"), Workspace))
    {
        return false;
    }
    const TSharedRef<SWidget> SlateWorkspace = Workspace->TakeWidget();
    auto* UndoButton = Cast<UButton>(Workspace->GetWidgetFromName(TEXT("Undo")));
    auto* RedoButton = Cast<UButton>(Workspace->GetWidgetFromName(TEXT("Redo")));
    auto* MassField = Cast<UEditableTextBox>(Workspace->GetWidgetFromName(TEXT("Mass")));
    if (!TestNotNull(TEXT("UMG undo button"), UndoButton)
        || !TestNotNull(TEXT("UMG redo button"), RedoButton)
        || !TestNotNull(TEXT("UMG mass field"), MassField))
    {
        return false;
    }
    const auto SendKey = [WorkspaceController](const FKey& Key, EInputEvent Event)
    {
        WorkspaceController->PlayerInput->InputKey(
            FInputKeyEventArgs(nullptr, FInputDeviceId::CreateFromInternalId(0), Key, Event, FPlatformTime::Cycles64()));
        WorkspaceController->PlayerInput->ProcessInputStack({ WorkspaceController->InputComponent }, 0.016f, false);
    };
    const auto InitialLayout = Construction->GetDesign();
    const FGuid Placed = Construction->AddBall();
    WorkspaceController->RecordEdit(InitialLayout);
    WorkspaceController->SelectBall(Placed);
    WorkspaceController->DragStartDesign = Construction->GetDesign();
    WorkspaceController->bDragging = true;
    FGravityBallDesign Moved = Construction->GetDesign().Last();
    for (int32 Step = 0; Step < 3; ++Step)
    {
        Moved.Position.X += 1.0;
        Construction->EditBall(Moved);
    }
    WorkspaceController->EndDrag();
    const auto BeforeMassEdit = Construction->GetDesign();
    Moved.Mass = 5.0;
    MassField->OnTextCommitted.Broadcast(FText::FromString(TEXT("5.0")), ETextCommit::OnEnter);
    TestEqual(TEXT("Placement, three drag updates and mass edit form three entries"), WorkspaceController->UndoHistory.Num(), 3);
    SendKey(EKeys::Z, IE_Pressed);
    SendKey(EKeys::Z, IE_Released);
    TestEqual(TEXT("Z without Control leaves the design unchanged"), Construction->GetDesign().Last().Mass, 5.0);
    SendKey(EKeys::LeftControl, IE_Pressed);
    SendKey(EKeys::Z, IE_Pressed);
    SendKey(EKeys::Z, IE_Released);
    SendKey(EKeys::LeftControl, IE_Released);
    TestEqual(TEXT("Undo mass"), Construction->GetDesign().Last().Mass, 1.0);
    SendKey(EKeys::RightControl, IE_Pressed);
    SendKey(EKeys::Y, IE_Pressed);
    SendKey(EKeys::Y, IE_Released);
    SendKey(EKeys::RightControl, IE_Released);
    TestEqual(TEXT("Redo mass with right Control"), Construction->GetDesign().Last().Mass, 5.0);
    UndoButton->OnClicked.Broadcast();
    TestEqual(TEXT("Undo mass from the UMG button"), Construction->GetDesign().Last().Mass, 1.0);
    RedoButton->OnClicked.Broadcast();
    TestEqual(TEXT("Redo mass from the UMG button"), Construction->GetDesign().Last().Mass, 5.0);
    UndoButton->OnClicked.Broadcast();
    WorkspaceController->Undo();
    TestEqual(TEXT("One undo restores the entire drag"), Construction->GetDesign().Last().Position, Moved.Position - FVector(3, 0, 0));
    WorkspaceController->Undo();
    TestTrue(TEXT("Undo placement restores initial layout"), Construction->GetDesign() == InitialLayout);
    WorkspaceController->Redo();
    WorkspaceController->Redo();
    WorkspaceController->Redo();
    TestTrue(TEXT("Redo retains ball identity and all edited parameters"), Construction->GetDesign().Last() == Moved);
    WorkspaceController->SelectBall(Placed);
    SendKey(EKeys::F, IE_Pressed);
    SendKey(EKeys::F, IE_Released);
    TestEqual(TEXT("Focus centers on selected ball"), WorkspaceController->CameraPivot, Moved.Position * 100.0);
    SendKey(EKeys::Delete, IE_Pressed);
    SendKey(EKeys::Delete, IE_Released);
    TestEqual(TEXT("Delete removes selected ball"), Construction->GetDesign().Num(), 2);
    WorkspaceController->Undo();
    TestTrue(TEXT("Undo delete restores identity and parameters"), Construction->GetDesign().Num() == 3
        && Construction->GetDesign().Last() == Moved);
    WorkspaceController->Redo();
    TestEqual(TEXT("Redo delete removes the same ball again"), Construction->GetDesign().Num(), 2);
    WorkspaceController->Undo();
    WorkspaceController->Undo();
    WorkspaceController->RecordEdit(Construction->GetDesign());
    TestTrue(TEXT("No-op preserves redo"), WorkspaceController->CanRedo());
    Construction->EditBall(Moved);
    WorkspaceController->RecordEdit(BeforeMassEdit);
    TestFalse(TEXT("New edit clears redo"), WorkspaceController->CanRedo());
    WorkspaceController->Undo();
    WorkspaceController->Undo();
    WorkspaceController->Undo();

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
    Ball.Mass = 1.0e11;
    Ball.Velocity = FVector(0.0, 1.5, 0.5);
    TestTrue(TEXT("Update all ball parameters"), Construction->EditBall(Ball));
    FGravityBallDesign Attractor = Construction->GetDesign()[0];
    Attractor.Mass = 2.0e11;
    TestTrue(TEXT("Configure the second gravity mass"), Construction->EditBall(Attractor));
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
    auto* Session = Lab->GetSimulationSession();
    if (!TestEqual(TEXT("Two runtime actors from the snapshot"), Session->GetBodies().Num(), 2))
    {
        return false;
    }
    const TWeakObjectPtr<AStaticMeshActor> FirstRuntimeBody = Session->GetBodies()[1].Get();
    const FVector StartLocation = FirstRuntimeBody->GetActorLocation();
    TestEqual(TEXT("Runtime body begins at the submitted position"), StartLocation, Ball.Position * 100.0);
    Session->TickComponent(0.5f, LEVELTICK_All, nullptr);
    const FVector MovingLocation = FirstRuntimeBody->GetActorLocation();
    const FVector BallisticLocation = StartLocation + Ball.Velocity * 50.0;
    TestTrue(TEXT("Runtime body moves toward the other body's gravity"), MovingLocation.X < BallisticLocation.X - 1.0);
    TestTrue(TEXT("Pause"), Lab->ToggleSimulationPause());
    TestTrue(TEXT("Pause also freezes the time limit"), World->GetTimerManager().IsTimerPaused(Lab->SimulationTimer));
    Session->TickComponent(0.5f, LEVELTICK_All, nullptr);
    TestEqual(TEXT("Paused body is stationary"), FirstRuntimeBody->GetActorLocation(), MovingLocation);
    TestTrue(TEXT("Continue"), Lab->ToggleSimulationPause());
    TestFalse(TEXT("Continue resumes the time limit"), World->GetTimerManager().IsTimerPaused(Lab->SimulationTimer));
    Session->TickComponent(0.5f, LEVELTICK_All, nullptr);
    TestTrue(TEXT("Continued body moves"), !FirstRuntimeBody->GetActorLocation().Equals(MovingLocation));
    TestEqual(TEXT("Runtime motion does not update the editable position"), Construction->GetDesign()[1].Position, Ball.Position);
    TestEqual(TEXT("Runtime motion does not update the snapshot"), Construction->GetSubmittedDesign()[1].Position, Ball.Position);
    TestTrue(TEXT("Stop simulation"), Lab->StopSimulation());
    TickTree();
    TickTree();
    if (!TestEqual(TEXT("Stop returns to editing"), Lab->GetPhase(), EAllThingsPhase::Construction))
    {
        return false;
    }
    TestFalse(TEXT("Stopped session has no runtime actors"), Session->IsActive());
    TestFalse(TEXT("Old runtime actor was destroyed"), FirstRuntimeBody.IsValid());
    TestTrue(TEXT("Start a second independent session"), Lab->RequestSimulation());
    TickTree();
    if (!TestEqual(TEXT("Second run has exactly two runtime actors"), Session->GetBodies().Num(), 2))
    {
        return false;
    }
    TestEqual(TEXT("Second run starts at the design position"), Session->GetBodies()[1]->GetActorLocation(), StartLocation);
    TestTrue(TEXT("Report a time limit outcome"), Lab->ReportSimulationEnd(EAllThingsSimulationEnd::TimeLimit));
    TickTree();
    TestTrue(TEXT("Retry"), Lab->RequestRetry());
    TickTree();
    TestTrue(TEXT("Retry reopens editing"), Construction->CanEditDesign());
    TestFalse(TEXT("Retry clears settled session"), Session->IsActive());
    TestEqual(TEXT("Retry restores the submitted position"), Construction->GetDesign()[1].Position, Ball.Position);
    Ball.Position.X += 2.0;
    TestTrue(TEXT("Edit next attempt"), Construction->EditBall(Ball));
    TestEqual(TEXT("Last snapshot remains independent"), Construction->GetSubmittedDesign()[1].Position, FVector(3.0, 1.5, 2.0));
    return !HasAnyErrors();
}

#endif
