#include "GravityBallWorkspaceWidget.h"
#include "AllThings/SimulationSession/SimulationSession.h"

#include "Blueprint/WidgetTree.h"
#include "Components/EditableTextBox.h"
#include "Components/ScrollBox.h"
#include "Components/ScrollBoxSlot.h"
#include "Components/TextBlock.h"
#include "AllThings/GravityBall/GravityBallConstruction.h"
#include "AllThings/GravityBall/GravityBallGameMode.h"
#include "GravityBallPlayerController.h"
#include "Misc/DefaultValueHelper.h"
#include "Styling/CoreStyle.h"

#define LOCTEXT_NAMESPACE "GravityBallWorkspace"

void UGravityBallObjectButton::Configure(FGuid BallId, AGravityBallPlayerController* Owner)
{
    Id = BallId;
    Controller = Owner;
    OnClicked.AddUniqueDynamic(this, &ThisClass::SelectObject);
}

void UGravityBallObjectButton::SelectObject()
{
    if (AGravityBallPlayerController* Owner = Controller.Get())
    {
        Owner->SelectBall(Id);
    }
}

void UGravityBallWorkspaceWidget::NativeConstruct()
{
    Super::NativeConstruct();
    PauseButton = CastChecked<UButton>(GetWidgetFromName(TEXT("Pause")));
    PauseButton->OnClicked.AddUniqueDynamic(this, &ThisClass::OnPauseClicked);
    UndoButton = CastChecked<UButton>(GetWidgetFromName(TEXT("Undo")));
    RedoButton = CastChecked<UButton>(GetWidgetFromName(TEXT("Redo")));
    UndoButton->OnClicked.AddUniqueDynamic(this, &ThisClass::OnUndoClicked);
    RedoButton->OnClicked.AddUniqueDynamic(this, &ThisClass::OnRedoClicked);
    PlaceBall->OnClicked.AddUniqueDynamic(this, &ThisClass::OnPlaceClicked);
    Run->OnClicked.AddUniqueDynamic(this, &ThisClass::OnRunClicked);
    PositionX->OnTextCommitted.AddUniqueDynamic(this, &ThisClass::CommitPositionX);
    PositionY->OnTextCommitted.AddUniqueDynamic(this, &ThisClass::CommitPositionY);
    PositionZ->OnTextCommitted.AddUniqueDynamic(this, &ThisClass::CommitPositionZ);
    VelocityX->OnTextCommitted.AddUniqueDynamic(this, &ThisClass::CommitVelocityX);
    VelocityY->OnTextCommitted.AddUniqueDynamic(this, &ThisClass::CommitVelocityY);
    VelocityZ->OnTextCommitted.AddUniqueDynamic(this, &ThisClass::CommitVelocityZ);
    Radius->OnTextCommitted.AddUniqueDynamic(this, &ThisClass::CommitRadius);
    Mass->OnTextCommitted.AddUniqueDynamic(this, &ThisClass::CommitMass);
}

bool UGravityBallWorkspaceWidget::HasParameterFocus() const
{
    const UEditableTextBox* Fields[] = { PositionX, PositionY, PositionZ, VelocityX, VelocityY, VelocityZ, Radius, Mass };
    for (const UEditableTextBox* Field : Fields)
    {
        if (Field->HasKeyboardFocus() || Field->HasFocusedDescendants())
        {
            return true;
        }
    }
    return false;
}

void UGravityBallWorkspaceWidget::OnUndoClicked()
{
    if (auto* Controller = GetOwningPlayer<AGravityBallPlayerController>())
    {
        Controller->Undo();
    }
}

void UGravityBallWorkspaceWidget::OnRedoClicked()
{
    if (auto* Controller = GetOwningPlayer<AGravityBallPlayerController>())
    {
        Controller->Redo();
    }
}

void UGravityBallWorkspaceWidget::OnPlaceClicked()
{
    if (auto* Controller = GetOwningPlayer<AGravityBallPlayerController>())
    {
        Controller->bPlaceBall = !Controller->bPlaceBall;
    }
}

void UGravityBallWorkspaceWidget::OnPauseClicked()
{
    if (auto* Controller = GetOwningPlayer<AGravityBallPlayerController>())
    {
        if (auto* Lab = Controller->GetLab())
        {
            Lab->ToggleSimulationPause();
        }
    }
}

void UGravityBallWorkspaceWidget::OnRunClicked()
{
    if (auto* Controller = GetOwningPlayer<AGravityBallPlayerController>())
    {
        if (AGravityBallGameMode* Lab = Controller->GetLab())
        {
            if (Lab->GetPhase() == EAllThingsPhase::Settlement)
            {
                Lab->RequestRetry();
            }
            else if (Lab->GetPhase() == EAllThingsPhase::Simulation)
            {
                Lab->StopSimulation();
            }
            else if (FieldError.IsEmpty())
            {
                Lab->RequestSimulation();
            }
        }
    }
}

void UGravityBallWorkspaceWidget::RefreshObjects(AGravityBallPlayerController& Controller)
{
    const auto& Design = Controller.GetConstruction()->GetDesign();
    TArray<FGuid> Ids;
    for (const FGravityBallDesign& Ball : Design)
    {
        Ids.Add(Ball.Id);
    }
    if (Ids != DisplayedObjects)
    {
        if (!Ids.Contains(Controller.SelectedId) && !Ids.IsEmpty())
        {
            Controller.SelectBall(Ids[0]);
        }
        DisplayedObjects = MoveTemp(Ids);
        SceneObjects->ClearChildren();
        for (int32 Index = 0; Index < Design.Num(); ++Index)
        {
            auto* Row = WidgetTree->ConstructWidget<UGravityBallObjectButton>();
            Row->Configure(Design[Index].Id, &Controller);
            Row->SetStyle(PlaceBall->GetStyle());
            auto* Label = WidgetTree->ConstructWidget<UTextBlock>();
            Label->SetColorAndOpacity(FSlateColor(FLinearColor::FromSRGBColor(FColor(83, 44, 21))));
            Label->SetFont(FCoreStyle::GetDefaultFontStyle("Regular", 16));
            Label->SetText(FText::Format(LOCTEXT("BallNumber", "球体 {0}"), Index + 1));
            Row->AddChild(Label);
            SceneObjects->AddChild(Row);
            CastChecked<UScrollBoxSlot>(Row->Slot)->SetPadding(FMargin(0, 0, 0, 6));
        }
    }
    const int32 SelectedIndex = DisplayedObjects.IndexOfByKey(Controller.SelectedId);
    if (DisplayedSelection != Controller.SelectedId)
    {
        DisplayedSelection = Controller.SelectedId;
        FieldError = FText::GetEmpty();
    }
    for (int32 Index = 0; Index < SceneObjects->GetChildrenCount(); ++Index)
    {
        CastChecked<UButton>(SceneObjects->GetChildAt(Index))->SetBackgroundColor(
            Index == SelectedIndex ? FLinearColor::White : FLinearColor(0.78f, 0.78f, 0.78f));
    }
    SelectedLabel->SetText(SelectedIndex == INDEX_NONE ? LOCTEXT("NoSelection", "未选择球体")
        : FText::Format(LOCTEXT("SelectedBallNumber", "球体 {0}"), SelectedIndex + 1));
}

void UGravityBallWorkspaceWidget::NativeTick(const FGeometry& Geometry, float DeltaTime)
{
    Super::NativeTick(Geometry, DeltaTime);
    auto* Controller = GetOwningPlayer<AGravityBallPlayerController>();
    AGravityBallGameMode* Lab = Controller ? Controller->GetLab() : nullptr;
    if (!Lab)
    {
        return;
    }

    RefreshObjects(*Controller);
    UndoButton->SetIsEnabled(Controller->CanUndo());
    RedoButton->SetIsEnabled(Controller->CanRedo());
    const bool bCanEdit = Lab->GetConstruction()->CanEditDesign();
    const bool bSettlement = Lab->GetPhase() == EAllThingsPhase::Settlement;
    const bool bSimulating = Lab->GetPhase() == EAllThingsPhase::Simulation;
    PauseButton->SetIsEnabled(bSimulating && Lab->GetSimulationSession()->IsActive());
    if (auto* PauseLabel = Cast<UTextBlock>(PauseButton->GetContent()))
    {
        PauseLabel->SetText(bSimulating && Lab->GetSimulationSession()->IsPaused()
            ? LOCTEXT("Continue", "继续") : LOCTEXT("Pause", "暂停"));
    }
    PlaceBall->SetIsEnabled(bCanEdit);
    Run->SetIsEnabled(bCanEdit || bSettlement || bSimulating);
    PhaseLabel->SetText(bSettlement ? LOCTEXT("Settlement", "结算")
        : Lab->GetPhase() == EAllThingsPhase::Simulation ? LOCTEXT("Simulation", "模拟") : LOCTEXT("Construction", "构建"));
    RunLabel->SetText(bSettlement ? LOCTEXT("Retry", "返回构建")
        : bSimulating ? LOCTEXT("Stop", "停止") : LOCTEXT("Run", "开始模拟"));
    const FText Validation = Lab->GetConstruction()->GetValidationMessage();
    Status->SetText(!FieldError.IsEmpty() ? FieldError : !Validation.IsEmpty() ? Validation
        : Controller->bPlaceBall ? LOCTEXT("Placing", "在视口内点击放置球体") : FText::GetEmpty());

    UEditableTextBox* Inputs[] = { PositionX, PositionY, PositionZ, VelocityX, VelocityY, VelocityZ, Radius, Mass };
    const FGravityBallDesign* Ball = Controller->GetSelectedBall();
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(Inputs); ++Index)
    {
        auto* Input = Inputs[Index];
        Input->SetIsEnabled(Ball && bCanEdit);
        if (Input->HasKeyboardFocus())
        {
            continue;
        }
        const double Value = !Ball ? 0.0 : Index < 3 ? Ball->Position[Index]
            : Index < 6 ? Ball->Velocity[Index - 3] : Index == 6 ? Ball->Radius : Ball->Mass;
        const FText Display = Ball ? FText::FromString(FString::SanitizeFloat(Value)) : FText::GetEmpty();
        if (!Input->GetText().EqualTo(Display))
        {
            Input->SetText(Display);
        }
    }
}

void UGravityBallWorkspaceWidget::CommitField(int32 Field, const FText& Text, ETextCommit::Type Method)
{
    auto* Controller = GetOwningPlayer<AGravityBallPlayerController>();
    const FGravityBallDesign* Ball = Controller ? Controller->GetSelectedBall() : nullptr;
    if (!Ball || Method == ETextCommit::OnCleared)
    {
        return;
    }
    double Value;
    if (!FDefaultValueHelper::ParseDouble(Text.ToString(), Value) || !FMath::IsFinite(Value))
    {
        FieldError = LOCTEXT("InvalidNumber", "请输入有效数值");
        return;
    }
    FGravityBallDesign Updated = *Ball;
    if (Field < 3) Updated.Position[Field] = Value;
    else if (Field < 6) Updated.Velocity[Field - 3] = Value;
    else if (Field == 6) Updated.Radius = Value;
    else Updated.Mass = Value;

    UGravityBallConstruction* Construction = Controller->GetConstruction();
    auto Before = Construction->GetDesign();
    if (Construction->EditBall(Updated))
    {
        Controller->RecordEdit(MoveTemp(Before));
        FieldError = FText::GetEmpty();
    }
    else
    {
        FieldError = Construction->GetValidationMessage();
    }
}

void UGravityBallWorkspaceWidget::CommitPositionX(const FText& Text, ETextCommit::Type Method)
{
    CommitField(0, Text, Method);
}

void UGravityBallWorkspaceWidget::CommitPositionY(const FText& Text, ETextCommit::Type Method)
{
    CommitField(1, Text, Method);
}

void UGravityBallWorkspaceWidget::CommitPositionZ(const FText& Text, ETextCommit::Type Method)
{
    CommitField(2, Text, Method);
}

void UGravityBallWorkspaceWidget::CommitVelocityX(const FText& Text, ETextCommit::Type Method)
{
    CommitField(3, Text, Method);
}

void UGravityBallWorkspaceWidget::CommitVelocityY(const FText& Text, ETextCommit::Type Method)
{
    CommitField(4, Text, Method);
}

void UGravityBallWorkspaceWidget::CommitVelocityZ(const FText& Text, ETextCommit::Type Method)
{
    CommitField(5, Text, Method);
}

void UGravityBallWorkspaceWidget::CommitRadius(const FText& Text, ETextCommit::Type Method)
{
    CommitField(6, Text, Method);
}

void UGravityBallWorkspaceWidget::CommitMass(const FText& Text, ETextCommit::Type Method)
{
    CommitField(7, Text, Method);
}

#undef LOCTEXT_NAMESPACE
