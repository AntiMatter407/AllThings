#pragma once

#include "Blueprint/UserWidget.h"
#include "Components/Button.h"
#include "GravityBallWorkspaceWidget.generated.h"

class UEditableTextBox;
class UScrollBox;
class UTextBlock;
class AGravityBallPlayerController;

UCLASS()
class UGravityBallObjectButton : public UButton
{
    GENERATED_BODY()

public:
    void Configure(FGuid BallId, AGravityBallPlayerController* Owner);

private:
    UFUNCTION()
    void SelectObject();

    FGuid Id;
    TWeakObjectPtr<AGravityBallPlayerController> Controller;
};

UCLASS(Abstract, Blueprintable)
class ALLTHINGS_API UGravityBallWorkspaceWidget : public UUserWidget
{
    GENERATED_BODY()

public:
    bool HasParameterFocus() const;

protected:
    virtual void NativeConstruct() override;
    virtual void NativeTick(const FGeometry& Geometry, float DeltaTime) override;

private:
    UFUNCTION()
    void OnPauseClicked();

    UPROPERTY(Transient)
    TObjectPtr<UButton> PauseButton;

    UFUNCTION()
    void OnUndoClicked();

    UFUNCTION()
    void OnRedoClicked();

    UPROPERTY(Transient)
    TObjectPtr<UButton> UndoButton;

    UPROPERTY(Transient)
    TObjectPtr<UButton> RedoButton;
    UFUNCTION()
    void OnPlaceClicked();

    UFUNCTION()
    void OnRunClicked();

    UFUNCTION()
    void CommitPositionX(const FText& Text, ETextCommit::Type Method);
    UFUNCTION()
    void CommitPositionY(const FText& Text, ETextCommit::Type Method);
    UFUNCTION()
    void CommitPositionZ(const FText& Text, ETextCommit::Type Method);
    UFUNCTION()
    void CommitVelocityX(const FText& Text, ETextCommit::Type Method);
    UFUNCTION()
    void CommitVelocityY(const FText& Text, ETextCommit::Type Method);
    UFUNCTION()
    void CommitVelocityZ(const FText& Text, ETextCommit::Type Method);
    UFUNCTION()
    void CommitRadius(const FText& Text, ETextCommit::Type Method);
    UFUNCTION()
    void CommitMass(const FText& Text, ETextCommit::Type Method);

    void CommitField(int32 Field, const FText& Text, ETextCommit::Type Method);
    void RefreshObjects(AGravityBallPlayerController& Controller);

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UButton> PlaceBall;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UButton> Run;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UTextBlock> RunLabel;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UTextBlock> PhaseLabel;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UTextBlock> SelectedLabel;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UTextBlock> Status;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UScrollBox> SceneObjects;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UEditableTextBox> PositionX;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UEditableTextBox> PositionY;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UEditableTextBox> PositionZ;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UEditableTextBox> VelocityX;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UEditableTextBox> VelocityY;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UEditableTextBox> VelocityZ;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UEditableTextBox> Radius;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UEditableTextBox> Mass;

    TArray<FGuid> DisplayedObjects;
    FGuid DisplayedSelection;
    FText FieldError;
};
