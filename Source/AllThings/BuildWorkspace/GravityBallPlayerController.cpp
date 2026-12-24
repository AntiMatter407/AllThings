#include "GravityBallPlayerController.h"

#include "Camera/CameraActor.h"
#include "DrawDebugHelpers.h"
#include "Engine/LocalPlayer.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "EnhancedPlayerInput.h"
#include "AllThings/GravityBall/GravityBallConstruction.h"
#include "AllThings/GravityBall/GravityBallGameMode.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "InputTriggers.h"
#include "GravityBallWorkspaceWidget.h"

AGravityBallPlayerController::AGravityBallPlayerController()
{
    WorkspaceClass = TSoftClassPtr<UGravityBallWorkspaceWidget>(
        FSoftObjectPath(TEXT("/Game/GravityBall/UI/WBP_GravityBallWorkspace.WBP_GravityBallWorkspace_C")));
}

void AGravityBallPlayerController::BeginPlay()
{
    bAutoManageActiveCameraTarget = false;
    Super::BeginPlay();
    if (!GetLocalPlayer())
    {
        return;
    }

    LabCamera = GetWorld()->SpawnActor<ACameraActor>();
    if (LabCamera)
    {
        UpdateCamera();
        SetViewTarget(LabCamera);
    }
    if (UClass* WidgetClass = WorkspaceClass.LoadSynchronous())
    {
        Workspace = CreateWidget<UGravityBallWorkspaceWidget>(this, WidgetClass);
        if (Workspace)
        {
            Workspace->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
            Workspace->AddToViewport();
        }
    }
    bShowMouseCursor = true;
    FInputModeGameAndUI Mode;
    Mode.SetHideCursorDuringCapture(false);
    Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
    SetInputMode(Mode);
}
void AGravityBallPlayerController::EndPlay(const EEndPlayReason::Type Reason)
{
    if (auto* Input = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(GetLocalPlayer()); Input && WorkspaceInput)
    {
        Input->RemoveMappingContext(WorkspaceInput);
        if (HistoryInput)
        {
            Input->RemoveMappingContext(HistoryInput);
        }
    }
    if (Workspace)
    {
        Workspace->RemoveFromParent();
    }
    Super::EndPlay(Reason);
}

void AGravityBallPlayerController::SetupInputComponent()
{
    Super::SetupInputComponent();
    auto* Input = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(GetLocalPlayer());
    auto* EnhancedComponent = Cast<UEnhancedInputComponent>(InputComponent);
    if (!Input || !EnhancedComponent)
    {
        return;
    }

    if (!WorkspaceInput || !Select || !Zoom || !OrbitHeld || !MouseMotion || !HeightModifier)
    {
        UE_LOG(LogTemp, Warning, TEXT("%s is missing the gravity ball workspace input assets."), *GetClass()->GetName());
        return;
    }

    EnhancedComponent->BindAction(Select, ETriggerEvent::Started, this, &ThisClass::SelectOrBeginDrag);
    EnhancedComponent->BindAction(Select, ETriggerEvent::Completed, this, &ThisClass::EndDrag);
    EnhancedComponent->BindAction(Select, ETriggerEvent::Canceled, this, &ThisClass::EndDrag);
    EnhancedComponent->BindAction(Zoom, ETriggerEvent::Triggered, this, &ThisClass::ZoomCamera);
    Input->AddMappingContext(WorkspaceInput, 0);

    HistoryInput = NewObject<UInputMappingContext>(this);
    auto* Control = NewObject<UInputAction>(HistoryInput);
    HistoryInput->MapKey(Control, EKeys::LeftControl);
    HistoryInput->MapKey(Control, EKeys::RightControl);
    const auto BindShortcut = [&](FKey Key, void (ThisClass::*Callback)(), bool bRequiresControl)
    {
        auto* Action = NewObject<UInputAction>(HistoryInput);
        if (bRequiresControl)
        {
            auto* Chord = NewObject<UInputTriggerChordAction>(Action);
            Chord->ChordAction = Control;
            Action->Triggers.Add(Chord);
        }
        Action->Triggers.Add(NewObject<UInputTriggerPressed>(Action));
        HistoryInput->MapKey(Action, Key);
        EnhancedComponent->BindAction(Action, ETriggerEvent::Triggered, this, Callback);
    };
    BindShortcut(EKeys::Z, &ThisClass::UndoShortcut, true);
    BindShortcut(EKeys::Y, &ThisClass::RedoShortcut, true);
    BindShortcut(EKeys::Delete, &ThisClass::DeleteSelection, false);
    BindShortcut(EKeys::F, &ThisClass::FocusSelection, false);
    Input->AddMappingContext(HistoryInput, 1);
}

AGravityBallGameMode* AGravityBallPlayerController::GetLab() const
{
    return GetWorld()->GetAuthGameMode<AGravityBallGameMode>();
}

UGravityBallConstruction* AGravityBallPlayerController::GetConstruction() const
{
    AGravityBallGameMode* Lab = GetLab();
    return Lab ? Lab->GetConstruction() : nullptr;
}

const FGravityBallDesign* AGravityBallPlayerController::GetSelectedBall() const
{
    const UGravityBallConstruction* Construction = GetConstruction();
    return Construction ? Construction->GetDesign().FindByPredicate(
        [this](const FGravityBallDesign& Ball) { return Ball.Id == SelectedId; }) : nullptr;
}

void AGravityBallPlayerController::PlayerTick(float DeltaTime)
{
    Super::PlayerTick(DeltaTime);
    const UGravityBallConstruction* Construction = GetConstruction();
    if (!IsLocalController() || !Construction || !LabCamera)
    {
        return;
    }

    const UEnhancedPlayerInput* EnhancedInput = Cast<UEnhancedPlayerInput>(PlayerInput);
    if (EnhancedInput && OrbitHeld && EnhancedInput->GetActionValue(OrbitHeld).Get<bool>())
    {
        const FVector2D Motion = EnhancedInput->GetActionValue(MouseMotion).Get<FVector2D>();
        CameraRotation.Yaw += Motion.X * 0.25;
        CameraRotation.Pitch = FMath::Clamp(CameraRotation.Pitch + Motion.Y * 0.25, -85.0, -10.0);
        UpdateCamera();
    }
    if (!Construction->CanEditDesign())
    {
        bPlaceBall = false;
        EndDrag();
    }
    if (bDragging)
    {
        UpdateDrag();
    }
    DrawWorkspace();
}

void AGravityBallPlayerController::UpdateCamera()
{
    if (LabCamera)
    {
        LabCamera->SetActorLocationAndRotation(CameraPivot - CameraRotation.Vector() * CameraDistance, CameraRotation);
    }
}

void AGravityBallPlayerController::ZoomCamera(const FInputActionValue& Value)
{
    CameraDistance = FMath::Clamp(CameraDistance * FMath::Pow(0.85f, Value.Get<float>()), 150.0f, 15000.0f);
    UpdateCamera();
}

void AGravityBallPlayerController::SelectOrBeginDrag()
{
    const UGravityBallConstruction* Construction = GetConstruction();
    if (!Construction || !Construction->CanEditDesign())
    {
        return;
    }

    if (bPlaceBall)
    {
        FVector Origin, Direction;
        if (DeprojectMousePositionToWorld(Origin, Direction) && !FMath::IsNearlyZero(Direction.Z))
        {
            const double Distance = -Origin.Z / Direction.Z;
            if (Distance > 0.0)
            {
                UGravityBallConstruction* Editor = GetConstruction();
                auto Before = Editor->GetDesign();
                SelectBall(Editor->AddBall());
                if (const FGravityBallDesign* Ball = GetSelectedBall())
                {
                    FGravityBallDesign Updated = *Ball;
                    Updated.Position = (Origin + Distance * Direction) / 100.0;
                    Updated.Position.Z = Updated.Radius;
                    Editor->EditBall(Updated);
                }
                bPlaceBall = false;
                RecordEdit(MoveTemp(Before));
            }
        }
        return;
    }

    FHitResult Hit;
    GetHitResultUnderCursorByChannel(UEngineTypes::ConvertToTraceType(ECC_Visibility), false, Hit);
    SelectBall(Construction->FindBallByActor(Hit.GetActor()));
    const FGravityBallDesign* Ball = GetSelectedBall();
    FVector RayOrigin, RayDirection;
    float MouseX;
    if (!Ball || !GetMousePosition(MouseX, DragMouseY) || !DeprojectMousePositionToWorld(RayOrigin, RayDirection)
        || FMath::IsNearlyZero(RayDirection.Z))
    {
        return;
    }

    DragOrigin = Ball->Position * 100.0;
    const double Distance = (DragOrigin.Z - RayOrigin.Z) / RayDirection.Z;
    DragOffset = DragOrigin - (RayOrigin + Distance * RayDirection);
    const UEnhancedPlayerInput* EnhancedInput = Cast<UEnhancedPlayerInput>(PlayerInput);
    bDragHeight = EnhancedInput && HeightModifier && EnhancedInput->GetActionValue(HeightModifier).Get<bool>();
    DragStartDesign = Construction->GetDesign();
    bDragging = true;
}

void AGravityBallPlayerController::SelectBall(FGuid Id)
{
    EndDrag();
    bPlaceBall = false;
    SelectedId = Id;
}

void AGravityBallPlayerController::EndDrag()
{
    if (bDragging)
    {
        RecordEdit(MoveTemp(DragStartDesign));
    }
    bDragging = false;
}

void AGravityBallPlayerController::RecordEdit(TArray<FGravityBallDesign> Before)
{
    if (const auto* Construction = GetConstruction(); Construction && Before != Construction->GetDesign())
    {
        constexpr int32 HistoryLimit = 100;
        if (UndoHistory.Num() == HistoryLimit)
        {
            UndoHistory.RemoveAt(0);
        }
        UndoHistory.Add(MoveTemp(Before));
        RedoHistory.Reset();
    }
}

bool AGravityBallPlayerController::CanUndo() const
{
    const auto* Construction = GetConstruction();
    return Construction && Construction->CanEditDesign() && !bDragging && !UndoHistory.IsEmpty();
}

bool AGravityBallPlayerController::CanRedo() const
{
    const auto* Construction = GetConstruction();
    return Construction && Construction->CanEditDesign() && !bDragging && !RedoHistory.IsEmpty();
}

void AGravityBallPlayerController::Undo()
{
    if (CanUndo())
    {
        ApplyHistory(UndoHistory, RedoHistory);
    }
}

void AGravityBallPlayerController::Redo()
{
    if (CanRedo())
    {
        ApplyHistory(RedoHistory, UndoHistory);
    }
}

void AGravityBallPlayerController::ApplyHistory(TArray<TArray<FGravityBallDesign>>& From, TArray<TArray<FGravityBallDesign>>& To)
{
    auto* Construction = GetConstruction();
    To.Add(Construction->GetDesign());
    Construction->RestoreDesign(From.Pop(EAllowShrinking::No));
    SelectBall(GetSelectedBall() ? SelectedId : FGuid());
}

void AGravityBallPlayerController::DeleteSelection()
{
    UGravityBallConstruction* Construction = GetConstruction();
    if (!Construction || !Construction->CanEditDesign() || bDragging || !SelectedId.IsValid()
        || (Workspace && Workspace->HasParameterFocus()))
    {
        return;
    }

    auto Before = Construction->GetDesign();
    if (Construction->RemoveBall(SelectedId))
    {
        SelectBall(FGuid());
        RecordEdit(MoveTemp(Before));
    }
}

void AGravityBallPlayerController::FocusSelection()
{
    const auto* Construction = GetConstruction();
    if (!Construction || !Construction->CanEditDesign() || bDragging || (Workspace && Workspace->HasParameterFocus()))
    {
        return;
    }

    if (const FGravityBallDesign* Ball = GetSelectedBall())
    {
        CameraPivot = Ball->Position * 100.0;
        CameraDistance = FMath::Clamp(Ball->Radius * 400.0, 150.0, 15000.0);
    }
    else
    {
        CameraPivot = FVector::ZeroVector;
        CameraDistance = 950.0f;
    }
    UpdateCamera();
}

void AGravityBallPlayerController::UndoShortcut()
{
    if (!Workspace || !Workspace->HasParameterFocus())
    {
        Undo();
    }
}

void AGravityBallPlayerController::RedoShortcut()
{
    if (!Workspace || !Workspace->HasParameterFocus())
    {
        Redo();
    }
}

void AGravityBallPlayerController::UpdateDrag()
{
    const FGravityBallDesign* Ball = GetSelectedBall();
    if (!Ball)
    {
        EndDrag();
        return;
    }
    FGravityBallDesign Updated = *Ball;
    if (bDragHeight)
    {
        float MouseX, MouseY;
        if (!GetMousePosition(MouseX, MouseY))
        {
            return;
        }
        Updated.Position.Z = (DragOrigin.Z + (DragMouseY - MouseY) * CameraDistance / 600.0) / 100.0;
    }
    else
    {
        FVector Origin, Direction;
        if (!DeprojectMousePositionToWorld(Origin, Direction) || FMath::IsNearlyZero(Direction.Z))
        {
            return;
        }
        const double Distance = (DragOrigin.Z - Origin.Z) / Direction.Z;
        if (Distance <= 0.0)
        {
            return;
        }
        Updated.Position = (Origin + Distance * Direction + DragOffset) / 100.0;
    }
    if (!Updated.Position.Equals(Ball->Position, UE_DOUBLE_SMALL_NUMBER))
    {
        GetConstruction()->EditBall(Updated);
    }
}

void AGravityBallPlayerController::DrawWorkspace() const
{
    UWorld* World = GetWorld();
    constexpr double GridSize = 1000.0;
    for (int32 Index = -10; Index <= 10; ++Index)
    {
        const double Line = Index * 100.0;
        DrawDebugLine(World, FVector(-GridSize, Line, 0), FVector(GridSize, Line, 0),
            Index == 0 ? FColor(170, 68, 83) : FColor(41, 53, 72));
        DrawDebugLine(World, FVector(Line, -GridSize, 0), FVector(Line, GridSize, 0),
            Index == 0 ? FColor(53, 140, 114) : FColor(41, 53, 72));
    }
    DrawDebugLine(World, FVector::ZeroVector, FVector(0, 0, 400), FColor(75, 125, 255));

    if (GetLab()->GetPhase() != EAllThingsPhase::Construction)
    {
        return;
    }
    for (const FGravityBallDesign& Ball : GetConstruction()->GetDesign())
    {
        const FVector Position = Ball.Position * 100.0;
        const bool bSelected = Ball.Id == SelectedId;
        if (!Ball.Velocity.IsNearlyZero())
        {
            DrawDebugDirectionalArrow(World, Position, Position + Ball.Velocity * 100.0, 20.0f,
                FColor(94, 216, 245), false, -1.0f, 0, 2.0f);
        }
        if (bSelected)
        {
            DrawDebugSphere(World, Position, Ball.Radius * 101.0, 20, FColor(94, 216, 245));
            DrawDebugLine(World, Position, FVector(Position.X, Position.Y, 0.0), FColor(94, 216, 245));
        }
    }
}
