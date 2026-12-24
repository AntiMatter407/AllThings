#pragma once

#include "GameFramework/PlayerController.h"
#include "AllThings/GravityBall/GravityBallConstruction.h"
#include "GravityBallPlayerController.generated.h"

class ACameraActor;
class AGravityBallGameMode;
class UInputAction;
class UInputMappingContext;
class UGravityBallConstruction;
class UGravityBallWorkspaceWidget;
struct FGravityBallDesign;
struct FInputActionValue;

UCLASS(Blueprintable)
class ALLTHINGS_API AGravityBallPlayerController : public APlayerController
{
    GENERATED_BODY()

public:
    AGravityBallPlayerController();

    UPROPERTY(EditDefaultsOnly, Category = "Workspace")
    TSoftClassPtr<UGravityBallWorkspaceWidget> WorkspaceClass;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Workspace Input")
    TObjectPtr<UInputMappingContext> WorkspaceInput;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Workspace Input")
    TObjectPtr<UInputAction> Select;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Workspace Input")
    TObjectPtr<UInputAction> Zoom;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Workspace Input")
    TObjectPtr<UInputAction> OrbitHeld;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Workspace Input")
    TObjectPtr<UInputAction> MouseMotion;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Workspace Input")
    TObjectPtr<UInputAction> HeightModifier;

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual void SetupInputComponent() override;
    virtual void PlayerTick(float DeltaTime) override;

private:
    friend class FGravityBallConstructionTest;
    friend class UGravityBallWorkspaceWidget;
    friend class UGravityBallObjectButton;
    void SelectOrBeginDrag();
    void SelectBall(FGuid Id);
    void EndDrag();
    void RecordEdit(TArray<FGravityBallDesign> Before);
    bool CanUndo() const;
    bool CanRedo() const;
    void Undo();
    void Redo();
    void ApplyHistory(TArray<TArray<FGravityBallDesign>>& From, TArray<TArray<FGravityBallDesign>>& To);
    void UndoShortcut();
    void DeleteSelection();
    void FocusSelection();
    void RedoShortcut();
    void ZoomCamera(const FInputActionValue& Value);
    void UpdateCamera();
    void UpdateDrag();
    void DrawWorkspace() const;
    AGravityBallGameMode* GetLab() const;
    UGravityBallConstruction* GetConstruction() const;
    const FGravityBallDesign* GetSelectedBall() const;

    UPROPERTY()
    TObjectPtr<ACameraActor> LabCamera;

    UPROPERTY(Transient)
    TObjectPtr<UGravityBallWorkspaceWidget> Workspace;

    UPROPERTY(Transient)
    TObjectPtr<UInputMappingContext> HistoryInput;

    TArray<TArray<FGravityBallDesign>> UndoHistory;
    TArray<TArray<FGravityBallDesign>> RedoHistory;
    TArray<FGravityBallDesign> DragStartDesign;

    bool bPlaceBall = false;
    FGuid SelectedId;
    FRotator CameraRotation = FRotator(-28.0, -115.0, 0.0);
    float CameraDistance = 950.0f;
    FVector CameraPivot = FVector::ZeroVector;
    FVector DragOrigin = FVector::ZeroVector;
    FVector DragOffset = FVector::ZeroVector;
    float DragMouseY = 0.0f;
    bool bDragging = false;
    bool bDragHeight = false;
};
