#include "SScriptEditor.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Fonts/FontMeasure.h"
#include "Algo/BinarySearch.h"
#include "Widgets/Input/SCheckBox.h"
#include "ActorScript.h"
#include "ScriptVariables.h"
#include "ScriptLanguage.h"
#include "Algo/Count.h"
#include "BlueprintEditor.h"
#include "Engine/Blueprint.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Text/SlateTextLayout.h"
#include "Misc/MessageDialog.h"
#include "ScriptBinding.h"
#include "ScriptHighlight.h"
#include "Styling/AppStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Layout/SScrollBar.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/Text/STextBlock.h"
#include "Rendering/DrawElements.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Input/HittestGrid.h"
#include "Misc/AutomationTest.h"
#include "Types/PaintArgs.h"
#include "Widgets/SWindow.h"
#endif

#define LOCTEXT_NAMESPACE "BlueprintScriptEditor"

namespace BlueprintScript
{
    class SCodeGutter final : public SLeafWidget
    {
    public:
        SLATE_BEGIN_ARGS(SCodeGutter) {}
            SLATE_ARGUMENT(FSlateFontInfo, Font)
            SLATE_ARGUMENT(TSharedPtr<FSlateTextLayout>, Layout)
            SLATE_ARGUMENT(const FScriptFolds*, Folds)
            SLATE_EVENT(TDelegate<FReply(int32)>, OnToggleFold)
        SLATE_END_ARGS()

        void Construct(const FArguments& Args)
        {
            Font = Args._Font;
            Layout = Args._Layout;
            Folds = Args._Folds;
            OnToggleFold = Args._OnToggleFold;
            SetClipping(EWidgetClipping::ClipToBounds);
            ForceVolatile(true);
        }

        virtual FVector2D ComputeDesiredSize(float) const override
        {
            const auto Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
            return FVector2D(LeftPadding + Measure->Measure(TEXT("0000"), Font).X +
                ArrowGap + Measure->Measure(TEXT("▼"), Font).X + RightPadding, 0);
        }

        virtual int32 OnPaint(const FPaintArgs&, const FGeometry& Geometry, const FSlateRect&,
            FSlateWindowElementList& Elements, int32 Layer, const FWidgetStyle& Style, bool) const override
        {
            const auto& Lines = Layout->GetLineViews();
            const float Scale = Layout->GetScale();
            const float Offset = Layout->GetVerticalDisplayOffset();
            const float Bottom = Geometry.GetLocalSize().Y * Scale;
            const auto Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
            const float ArrowX = Geometry.GetLocalSize().X - RightPadding - Measure->Measure(TEXT("▼"), Font).X;
            const float FontHeight = Measure->GetMaxCharacterHeight(Font, Scale);
            const FLinearColor Color = Style.GetColorAndOpacityTint() * FLinearColor(0.30f, 0.36f, 0.44f);
            for (int32 Index = FirstLineAfter(0); Index < Lines.Num(); ++Index)
            {
                const auto& Line = Lines[Index];
                if (Line.OffsetY + Offset >= Bottom) break;
                if (!Folds->Rows.IsValidIndex(Line.ModelIndex)) continue;
                const int32 SourceLine = Folds->Rows[Line.ModelIndex];
                const float Y = (Line.OffsetY + Offset + (Line.TextHeight - FontHeight) * 0.5f) / Scale;
                auto Draw = [&](float X, const FString& Text)
                {
                    FSlateDrawElement::MakeText(Elements, Layer,
                        Geometry.ToPaintGeometry(FVector2D(Geometry.GetLocalSize().X - X, Line.Size.Y / Scale),
                            FSlateLayoutTransform(FVector2D(X, Y))),
                        Text, Font, ESlateDrawEffect::None, Color);
                };
                const FString Number = FString::FromInt(SourceLine + 1);
                Draw(ArrowX - ArrowGap - Measure->Measure(Number, Font).X, Number);
                if (Folds->Ends.Contains(SourceLine))
                    Draw(ArrowX, Folds->Closed.Contains(SourceLine) ? TEXT("▶") : TEXT("▼"));
            }
            return Layer;
        }

        virtual FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override
        {
            if (Event.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
            const float Y = Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition()).Y * Layout->GetScale();
            const auto& Lines = Layout->GetLineViews();
            const int32 Index = FirstLineAfter(Y);
            if (Lines.IsValidIndex(Index) && Y >= Lines[Index].OffsetY + Layout->GetVerticalDisplayOffset() &&
                Folds->Rows.IsValidIndex(Lines[Index].ModelIndex))
            {
                const int32 SourceLine = Folds->Rows[Lines[Index].ModelIndex];
                if (Folds->Ends.Contains(SourceLine) && OnToggleFold.IsBound()) return OnToggleFold.Execute(SourceLine);
            }
            return FReply::Unhandled();
        }

    private:
        int32 FirstLineAfter(float Y) const
        {
            return Algo::UpperBoundBy(Layout->GetLineViews(), Y - Layout->GetVerticalDisplayOffset(),
                &FTextLayout::FLineView::GetBottomOffset);
        }

        static constexpr float LeftPadding = 4;
        static constexpr float RightPadding = 6;
        static constexpr float ArrowGap = 4;
        FSlateFontInfo Font;
        TSharedPtr<FSlateTextLayout> Layout;
        const FScriptFolds* Folds = nullptr;
        TDelegate<FReply(int32)> OnToggleFold;
    };

#if WITH_DEV_AUTOMATION_TESTS
    IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScriptGutterTest, "BlueprintScript.P2.ScriptGutter",
        EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

    bool FScriptGutterTest::RunTest(const FString&)
    {
        FString Source = TEXT("class Sample {\n");
        for (int32 Index = 0; Index < 120; ++Index) Source += TEXT("\t// 中文注释\n");
        Source += TEXT("\tlast() {\n\t\treturn 1;\n\t}\n}");
        FScriptFolds Folds;
        Folds.Parse(Source);
        Folds.SetDepth(1);
        Folds.Project(Source);

        const auto Font = FCoreStyle::GetDefaultFontStyle(TEXT("Mono"), 11);
        auto Window = SNew(SWindow).ClientSize(FVector2D(360, 96));
        auto Layout = FSlateTextLayout::Create(&Window.Get(), FTextBlockStyle().SetFont(Font));
        FScriptHighlight Highlight;
        Highlight.SetText(Folds.View, Layout.Get());
        constexpr float Scale = 1.25f;
        Layout->SetScale(Scale);
        Layout->SetVisibleSize(FVector2f(300, 96));
        Layout->UpdateIfNeeded();
        constexpr int32 TailLine = 121;
        const int32 TailRow = Folds.Rows.IndexOfByKey(TailLine);
        if (!TestTrue(TEXT("The late method is a collapsed row"), Folds.Closed.Contains(TailLine) &&
            Layout->GetLineViews().IsValidIndex(TailRow))) return false;

        int32 ClickedLine = INDEX_NONE;
        auto Gutter = SNew(SCodeGutter).Font(Font).Layout(Layout).Folds(&Folds)
            .OnToggleFold_Lambda([&](int32 Line) { ClickedLine = Line; return FReply::Handled(); });
        const float Top = Layout->GetLineViews()[TailRow].OffsetY / Scale;
        Layout->SetUnscaledScrollOffset(FVector2f(40, Top - 40));
        Layout->UpdateIfNeeded();
        const FGeometry Geometry = FGeometry::MakeRoot(FVector2D(64, 96), FSlateLayoutTransform(Scale));
        FSlateWindowElementList Elements(Window);
        FHittestGrid Grid;
        Gutter->OnPaint(FPaintArgs(nullptr, Grid, FVector2D::ZeroVector, 0, 0), Geometry,
            Geometry.GetLayoutBoundingRect(), Elements, 0, FWidgetStyle(), true);
        const auto& Labels = Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Text)>();
        TestTrue(TEXT("Draw the original line number beyond row 120"), Labels.ContainsByPredicate(
            [](const FSlateTextElement& Label) { return FCString::Strcmp(Label.GetText(), TEXT("122")) == 0; }));
        TestTrue(TEXT("Draw the collapsed arrow in the scrolled viewport"), Labels.ContainsByPredicate(
            [](const FSlateTextElement& Label) { return FCString::Strcmp(Label.GetText(), TEXT("▶")) == 0; }));
        const FVector2D Click = Geometry.LocalToAbsolute(FVector2D(53, 42));
        const FPointerEvent Mouse(0, Click, Click, TSet<FKey>{EKeys::LeftMouseButton}, EKeys::LeftMouseButton, 0, {});
        TestTrue(TEXT("The arrow accepts a left click after scrolling"), Gutter->OnMouseButtonDown(Geometry, Mouse).IsEventHandled());
        TestEqual(TEXT("Click resolves the same source line as the label"), ClickedLine, TailLine);
        return !HasAnyErrors();
    }
#endif

    struct FScriptSession
    {
        TWeakPtr<FBlueprintEditor> Editor;
        TWeakPtr<SScriptEditor> Panel;
        FString Path;
        FString LoadedBlock;
        TSharedPtr<FScriptDocument> Document;
        bool bReady = false;
    };
    static TMap<TWeakObjectPtr<UBlueprint>, FScriptSession> Sessions;

    static FString ManagedBlock(const FString& Source)
    {
        return Source.Contains(TEXT("@BS.Blueprint"),ESearchCase::CaseSensitive) ? Source : FString();
    }

    static void ReportSessionIssue(const FText& Message)
    {
        UE_LOG(LogTemp, Warning, TEXT("BlueprintScript: %s"), *Message.ToString());
        if (!FApp::IsUnattended()) FSlateNotificationManager::Get().AddNotification(FNotificationInfo(Message));
    }

    static bool LoadSession(UBlueprint& BP, FScriptSession& Session, FScriptDocument& Doc)
    {
        Session.Path = Doc.Path;
        Session.LoadedBlock = ManagedBlock(Doc.Text);
        Session.bReady = false;
        if (Session.LoadedBlock.IsEmpty()) return false;
        if (!ImportActor(BP, Doc)) return false;
        Session.bReady = true;
        return true;
    }

    void BeginScriptSession(TSharedPtr<FBlueprintEditor> Editor)
    {
        auto* BP = Editor ? Editor->GetBlueprintObj() : nullptr;
        if (!BP || !IsActorScript(*BP) || !GEditor || GEditor->PlayWorld) return;
        for (auto It = Sessions.CreateIterator(); It; ++It)
            if (!It.Key().IsValid() || !It.Value().Editor.IsValid()) It.RemoveCurrent();
        auto& Session = Sessions.FindOrAdd(BP);
        if (Session.Editor.Pin() == Editor) return;
        Session = FScriptSession();
        Session.Editor = Editor;
        Session.Document = MakeShared<FScriptDocument>();
        auto Toolbar = MakeShared<FExtender>();
        Toolbar->AddToolBarExtension(TEXT("CommonActions"), EExtensionHook::After, nullptr,
            FToolBarExtensionDelegate::CreateLambda([WeakBP = TWeakObjectPtr<UBlueprint>(BP)](FToolBarBuilder& Builder)
            {
                Builder.AddToolBarButton(FUIAction(FExecuteAction::CreateLambda([WeakBP]
                {
                    auto* Active = Sessions.Find(WeakBP);
                    if (!Active || !WeakBP.IsValid()) return;
                    if (auto Panel = Active->Panel.Pin())
                    {
                        Panel->Reload();
                        return;
                    }
                    auto* Asset = WeakBP.Get();
                    if (!Active->Document || !Asset) return;
                    if (Active->Document->Dirty() && FMessageDialog::Open(EAppMsgType::YesNo,
                        Label(TEXT("放弃未保存的修改并从磁盘重新加载？"), TEXT("Discard unsaved script changes and reload from disk?"))) != EAppReturnType::Yes)
                    {
                        return;
                    }
                    if (!Active->Document->Reload() || !LoadSession(*Asset, *Active, *Active->Document))
                        ReportSessionIssue(Active->Document->Problem.IsEmpty() ? Label(TEXT("脚本缺少蓝图声明。"), TEXT("No Blueprint declaration.")) : Active->Document->Problem);
                }), FCanExecuteAction::CreateLambda([WeakBP]
                {
                    return GEditor && !GEditor->PlayWorld && WeakBP.IsValid() && !BoundPath(*WeakBP.Get()).IsEmpty();
                })), NAME_None, Label(TEXT("加载"), TEXT("Load")),
                    Label(TEXT("从磁盘加载脚本到内存并应用到蓝图，不保存蓝图。"),
                        TEXT("Load the script from disk into memory and apply it to the Blueprint without saving.")),
                    FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Refresh"));
                Builder.AddWidget(SNew(SButton)
                    .Text_Lambda([WeakBP] {
                        auto* Asset = WeakBP.Get();
                        if (!Asset) return FText::GetEmpty();
                        FString Module = ModuleName(*Asset);
                        if (!Module.IsEmpty() && BoundPath(*Asset).IsEmpty())
                            Module = Label(TEXT("创建脚本  "),TEXT("Create Script  ")).ToString() + Module;
                        if (auto* Active = Sessions.Find(WeakBP))
                            if (Active->Document && Active->Document->Dirty()) Module += TEXT("*");
                        return FText::FromString(Module);
                    })
                    .ToolTipText_Lambda([WeakBP] { return WeakBP.IsValid() ? FText::FromString(DefaultPath(*WeakBP.Get())) : FText::GetEmpty(); })
                    .IsEnabled_Lambda([WeakBP] { return WeakBP.IsValid() && GEditor && !GEditor->PlayWorld && !DefaultPath(*WeakBP.Get()).IsEmpty(); })
                    .OnClicked_Lambda([WeakBP] {
                        auto* Asset = WeakBP.Get();
                        if (!Asset) return FReply::Handled();
                        if (BoundPath(*Asset).IsEmpty())
                        {
                            FText Error;
                            if (!CreateScript(*Asset,Error)) ReportSessionIssue(Error);
                        }
                        if (auto* Active = Sessions.Find(WeakBP))
                            if (auto Host = Active->Editor.Pin())
                                Host->GetTabManager()->TryInvokeTab(FTabId(TEXT("BlueprintScript.Script")));
                        return FReply::Handled();
                    }));
            }));
        Editor->AddToolbarExtender(Toolbar);
        Session.Path = BoundPath(*BP);
        if (Session.Path.IsEmpty()) return;
        Session.Document->Open(Session.Path);
        if (!Session.Document->bLoaded) return;
        RememberVariables(*BP,true);
        Session.LoadedBlock = ManagedBlock(Session.Document->Baseline);
        Session.bReady = !Session.LoadedBlock.IsEmpty();
    }

    struct FPendingScriptExport
    {
        TWeakObjectPtr<UBlueprint> Blueprint;
        TWeakPtr<FScriptDocument> Document;
        FString Path, Baseline, Snapshot;
        int32 Depth = 0;
        TSet<TWeakObjectPtr<UBlueprint>> Origins;
    };
    static TMap<TWeakObjectPtr<UBlueprint>, FPendingScriptExport> PendingExports;
    static bool bFlushingScripts = false;
    static const FPendingScriptExport* ActiveExport = nullptr;
#if WITH_DEV_AUTOMATION_TESTS
    TFunction<void(UBlueprint&)> OnTestScriptWritten;
#endif
    void ClearScriptSessions() { PendingExports.Reset(); Sessions.Reset(); }

    void ExportSavedBlueprint(UBlueprint& BP)
    {
        auto* Session = Sessions.Find(&BP);
        if (!Session || !Session->Document || !Session->Editor.IsValid() || Session->Path.IsEmpty()) return;
        // Keep unrelated saves for the next tick. Stop a callback returning to its origin.
        if (ActiveExport && ActiveExport->Origins.Contains(&BP)) return;
        if (BP.bBeingCompiled || Session->Document->Dirty())
        {
            PendingExports.Remove(&BP);
            ReportSessionIssue(Label(TEXT("脚本存在草稿或正在同步，已阻止覆盖。"),TEXT("Draft or nested sync detected. Export skipped.")));
            return;
        }
        int32 Depth = 0;
        for (UClass* C=BP.ParentClass; C; C=C->GetSuperClass()) ++Depth;
        auto& Pending = PendingExports.Add(&BP, FPendingScriptExport{&BP, Session->Document, Session->Path,
            Session->Document->Baseline, ActorSource(BP,FPaths::GetBaseFilename(Session->Path)), Depth, {}});
        if (ActiveExport) Pending.Origins = ActiveExport->Origins;
        Pending.Origins.Add(&BP);
    }

    static void WriteSavedScript(UBlueprint& BP)
    {
        auto* Session = Sessions.Find(&BP);
        if (!Session || !Session->Editor.IsValid() || !Session->Document || Session->Path.IsEmpty() ||
            Session->Path != BoundPath(BP)) return;
        if (!Session->bReady)
        {
            if (!Session->LoadedBlock.IsEmpty())
            {
                ReportSessionIssue(Label(TEXT("蓝图已保存，脚本上次同步失败，未写回。"),
                    TEXT("Blueprint saved. Script was not updated because its last sync failed.")));
            }
            return;
        }
        FScriptDocument& Doc = *Session->Document;
        if (!Doc.bLoaded || Doc.Path != Session->Path || Doc.Dirty() || Doc.bConflict ||
            !ManagedBlock(Doc.Text).Equals(Session->LoadedBlock, ESearchCase::CaseSensitive))
        {
            ReportSessionIssue(Label(TEXT("蓝图已保存，脚本有未同步修改或磁盘已变化，未覆盖。请先保存或加载脚本。"),
                TEXT("Blueprint saved. Script has unsynced or external changes and was not overwritten. Save or load it first.")));
            return;
        }
        if (SyncActor(BP, Doc, EActorTransfer::Export))
        {
            Session->LoadedBlock = ManagedBlock(Doc.Text);
            if (auto Panel = Session->Panel.Pin()) Panel->RefreshView();
        }
        else ReportSessionIssue(Label(TEXT("蓝图已保存，脚本写回失败。"), TEXT("Blueprint saved. Script export failed.")));
    }

    void FlushSavedBlueprints()
    {
        if (bFlushingScripts || PendingExports.IsEmpty()) return;
        TGuardValue<bool> Guard(bFlushingScripts,true);
        TArray<FPendingScriptExport> Batch;
        PendingExports.GenerateValueArray(Batch);
        PendingExports.Reset();
        Batch.Sort([](const auto& A,const auto& B){ return A.Depth<B.Depth; });
        for (const auto& Item : Batch)
        {
            UBlueprint* BP = Item.Blueprint.Get();
            auto Doc = Item.Document.Pin();
            const auto* Session = Sessions.Find(Item.Blueprint);
            if (!BP || !Doc || !Session || Session->Document!=Doc || !Session->Editor.IsValid()) continue;
            if (!GEditor || GEditor->PlayWorld || BP->bBeingCompiled || BP->GetOutermost()->IsDirty() ||
                Doc->Path!=Item.Path || !Doc->Baseline.Equals(Item.Baseline,ESearchCase::CaseSensitive) ||
                !Item.Snapshot.Equals(ActorSource(*BP,FPaths::GetBaseFilename(Item.Path)),ESearchCase::CaseSensitive))
            {
                ReportSessionIssue(Label(TEXT("保存后内容已变化，请再次保存。"),TEXT("Changes after save detected. Save again.")));
                continue;
            }
            TGuardValue<const FPendingScriptExport*> Origin(ActiveExport,&Item);
            WriteSavedScript(*BP);
#if WITH_DEV_AUTOMATION_TESTS
            if (OnTestScriptWritten && !Doc->Baseline.Equals(Item.Baseline,ESearchCase::CaseSensitive))
                OnTestScriptWritten(*BP);
#endif
        }
    }

    UBlueprint* SScriptEditor::Asset() const
    {
        const auto Editor = Host.Pin();
        return Editor ? Editor->GetBlueprintObj() : nullptr;
    }

    void SScriptEditor::RenderFolds()
    {
        TGuardValue<bool> Guard(bProjecting,true);
        Folds.Project(Document->Text);
        Code->SetText(FText::FromString(Folds.View));
    }

    FReply SScriptEditor::SetFoldDepth(int32 Depth)
    {
        Folds.SetDepth(Depth);
        RenderFolds();
        return FReply::Handled();
    }

    FReply SScriptEditor::ToggleAllFolds()
    {
        return SetFoldDepth(Folds.Closed.Num() ? MAX_int32 : 0);
    }

    FReply SScriptEditor::ToggleFold(int32 Line)
    {
        if (!Folds.Closed.Remove(Line)) Folds.Closed.Add(Line);
        RenderFolds();
        return FReply::Handled();
    }

    void SScriptEditor::Construct(const FArguments& Args)
    {
        Host = Args._Host;
        BeginScriptSession(Host.Pin());
        if (auto* Session = Sessions.Find(Asset()))
        {
            Session->Panel = SharedThis(this);
            Document = Session->Document;
        }
        if (!Document) Document = MakeShared<FScriptDocument>();
        auto Horizontal = SNew(SScrollBar).Orientation(Orient_Horizontal);
        auto Vertical = SNew(SScrollBar).Orientation(Orient_Vertical);
        const auto Mono = FCoreStyle::GetDefaultFontStyle(TEXT("Mono"), 11);
        const auto CodeLayout = MakeShared<TWeakPtr<FSlateTextLayout>>();
        auto Box = SNew(SMultiLineEditableText)
            .Font(Mono)
            .Marshaller(MakeShared<FScriptHighlight>())
            .CreateSlateTextLayout(FCreateSlateTextLayout::CreateLambda(
                [CodeLayout](SWidget* Owner, const FTextBlockStyle& Style)
                {
                    auto Layout = FSlateTextLayout::Create(Owner, Style);
                    if (!CodeLayout->IsValid()) *CodeLayout = Layout;
                    return Layout;
                }))
            .AutoWrapText(false)
            .RevertTextOnEscape(false)
            .ClearKeyboardFocusOnCommit(false)
            .HScrollBar(Horizontal)
            .VScrollBar(Vertical)
            .OnTextChanged(this, &SScriptEditor::Changed);
        Code = Box;
        ChildSlot
        [
            SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().Padding(6, 4)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth()
                [
                    SNew(SHorizontalBox).Visibility_Lambda([this]{ return bMethodsOnly ? EVisibility::Collapsed : EVisibility::Visible; })
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        SNew(SButton)
                        .Text_Lambda([this]
                        {
                            return Folds.Closed.Num() ? Label(TEXT("全展开"), TEXT("Expand All")) : Label(TEXT("全折叠"), TEXT("Fold All"));
                        })
                        .ToolTipText_Lambda([this]
                        {
                            return Folds.Closed.Num() ? Label(TEXT("展开全部代码块"), TEXT("Expand all code blocks")) : Label(TEXT("折叠全部代码块"), TEXT("Fold all code blocks"));
                        })
                        .OnClicked(this, &SScriptEditor::ToggleAllFolds)
                    ]
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(4, 0)
                [
                    SNew(SButton).Text_Lambda([] { return Label(TEXT("保存脚本"), TEXT("Save Script")); })
                    .ToolTipText_Lambda([] { return Label(TEXT("仅保存 TypeScript 文件（Ctrl+S）"),
                        TEXT("Save only the TypeScript file (Ctrl+S)")); })
                    .IsEnabled_Lambda([this] { return Document->Dirty() && !Document->bConflict; })
                    .OnClicked(this, &SScriptEditor::Save)
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(4, 0)
                [
                    SNew(SButton).Text_Lambda([] { return Label(TEXT("编译"), TEXT("Compile")); })
                    .ToolTipText_Lambda([] { return Label(TEXT("检查当前脚本并试编译蓝图副本，不保存文件"), TEXT("Check the current script and compile a Blueprint copy without saving")); })
                    .IsEnabled_Lambda([this] { return Document->bLoaded && !Document->bConflict && Asset() != nullptr; })
                    .OnClicked(this, &SScriptEditor::CompileScript)
                ]
                + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(6, 0)
                [
                    SNew(STextBlock)
                    .OverflowPolicy(ETextOverflowPolicy::Ellipsis)
                    .Text_Lambda([this] {
                        return FText::FromString((Asset() ? ModuleName(*Asset()) : FString()) +
                            (Document->Dirty() ? FString(TEXT("*")) : FString()));
                    })
                    .ToolTipText_Lambda([this] { return FText::FromString(Asset() ? DefaultPath(*Asset()) : FString()); })
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(4, 0)
                [
                    SNew(SCheckBox)
                    .IsChecked_Lambda([this] { return bMethodsOnly ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
                    .OnCheckStateChanged_Lambda([this](ECheckBoxState) { ToggleMethods(); })
                    .IsEnabled_Lambda([this] { return Document->bLoaded; })
                    [ SNew(STextBlock).Text_Lambda([] { return Label(TEXT("仅脚本内容"), TEXT("Script Only")); }) ]
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(4, 0)
                [
                    SNew(SButton).Text_Lambda([] { return Label(TEXT("创建脚本"),TEXT("Create Script")); })
                    .Visibility_Lambda([this] { return Document->Path.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
                    .IsEnabled_Lambda([this] { return Asset() && !DefaultPath(*Asset()).IsEmpty(); })
                    .OnClicked(this, &SScriptEditor::CreateMissingScript)
                ]
            ]
            + SVerticalBox::Slot().FillHeight(1)
            [
                SNew(SBorder)
                .BorderImage(FAppStyle::GetBrush("WhiteBrush"))
                .BorderBackgroundColor(FLinearColor(0.012f, 0.016f, 0.023f))
                .Padding(0, 8, 0, 0)
                [
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight().Padding(8, 4)
                    [
                        SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(0, 0, 8, 0)
                        [
                            SAssignNew(Search, SEditableTextBox)
                            .HintText_Lambda([] { return Label(TEXT("查找   Ctrl+F"), TEXT("Find   Ctrl+F")); })
                            .SelectAllTextWhenFocused(true)
                            .ClearKeyboardFocusOnCommit(false)
                            .OnTextChanged(this, &SScriptEditor::FindMatches)
                        ]
                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)
                        [ SNew(STextBlock).Text_Lambda([this] { return FText::FromString(FString::Printf(TEXT("%d/%d"), Hit+1, Hits.Num())); }) ]
                        + SHorizontalBox::Slot().AutoWidth()
                        [ SNew(SButton).Text(FText::FromString(TEXT("↑"))).OnClicked(this, &SScriptEditor::StepMatch, -1) ]
                        + SHorizontalBox::Slot().AutoWidth().Padding(2, 0, 0, 0)
                        [ SNew(SButton).Text(FText::FromString(TEXT("↓"))).OnClicked(this, &SScriptEditor::StepMatch, 1) ]
                    ]
                    + SVerticalBox::Slot().FillHeight(1)
                    [
                        SAssignNew(MethodList, SScrollBox)
                        .Visibility_Lambda([this] { return bMethodsOnly ? EVisibility::Visible : EVisibility::Collapsed; })
                    ]
                    + SVerticalBox::Slot().FillHeight(1)
                    [
                    SNew(SGridPanel)
                    .FillColumn(1, 1)
                    .FillRow(0, 1)
                    .Visibility_Lambda([this] { return bMethodsOnly ? EVisibility::Collapsed : EVisibility::Visible; })
                    + SGridPanel::Slot(0, 0).Layer(1)
                    [
                        SNew(SCodeGutter).Font(Mono).Layout(CodeLayout->Pin()).Folds(&Folds)
                        .OnToggleFold(this, &SScriptEditor::ToggleFold)
                    ]
                    + SGridPanel::Slot(1, 0)[Box]
                    + SGridPanel::Slot(2, 0)[Vertical]
                    + SGridPanel::Slot(1, 1)[Horizontal]
                    ]
                ]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(8, 4)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
                [
                    SAssignNew(StatusLog, SEditableTextBox)
                    .Text(this, &SScriptEditor::Status)
                    .IsReadOnly(true)
                    .ClearKeyboardFocusOnCommit(false)
                    .ToolTipText(Label(TEXT("只读日志，可选择文本并按 Ctrl+C 复制"),
                        TEXT("Read-only log. Select text and press Ctrl+C to copy.")))
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(8, 0).VAlign(VAlign_Center)
                [
                    SNew(STextBlock).Text_Lambda([this] {
                        const FTextLocation Cursor = VisibleEditor()->GetCursorLocation();
                        return FText::Format(Label(TEXT("第 {0} 行   第 {1} 列"), TEXT("Ln {0}   Col {1}")),
                            (bMethodsOnly ? Cursor.GetLineIndex() : Folds.SourceLine(Cursor.GetLineIndex())) + 1, Cursor.GetOffset() + 1);
                    })
                ]
            ]
        ];
        Code->SetIsReadOnly(true);
        Sync();
        ShowText();
        RegisterActiveTimer(1.0f, FWidgetActiveTimerDelegate::CreateSP(this, &SScriptEditor::Poll));
    }

    SScriptEditor::~SScriptEditor()
    {
        if (Document) Document->KeepDraft();
    }

    EActiveTimerReturnType SScriptEditor::Poll(double, float)
    {
        Sync();
        return EActiveTimerReturnType::Continue;
    }

    void SScriptEditor::Sync()
    {
        UBlueprint* BP = Asset();
        const FString Path = BP ? BoundPath(*BP) : FString();
        if (Path != Document->Path)
        {
            Document->Open(Path);
            if (auto* Session = Sessions.Find(BP))
            {
                Session->Path = Path;
                Session->Document = Document;
                Session->LoadedBlock = ManagedBlock(Document->Baseline);
                Session->bReady = BP && !Session->LoadedBlock.IsEmpty();
            }
            bMethodsOnly = false;
            ShowText();
        }
        else if (Document->Refresh()) ShowText();
    }

    void SScriptEditor::ShowText()
    {
        Hits.Reset();
        Hit = INDEX_NONE;
        Search->SetText(FText::GetEmpty());
        Code->SetIsReadOnly(!Document->bLoaded);
        bCompileSucceeded = false;
        Folds.Reset(Document->Text);
        RenderFolds();
        BuildMethods();
    }

    TSharedPtr<SMultiLineEditableText> SScriptEditor::VisibleEditor() const
    {
        return bMethodsOnly && Editors.IsValidIndex(SelectedMethod) ? Editors[SelectedMethod] : Code;
    }

    void SScriptEditor::RefreshView()
    {
        ShowText();
    }

    FReply SScriptEditor::ToggleMethods()
    {
        bMethodsOnly = !bMethodsOnly;
        ShowText();
        return FReply::Handled();
    }

    void SScriptEditor::BuildMethods()
    {
        MethodList->ClearChildren();
        Methods.Reset();
        Editors.Reset();
        SelectedMethod = 0;
        bNoMethods = false;
        if (!bMethodsOnly || !Document->bLoaded) return;
        Methods = FindReflectedMethods(Document->Text);
        if (Methods.IsEmpty())
        {
            bMethodsOnly = false;
            bNoMethods = true;
            return;
        }
        for (int32 Index = 0; Index < Methods.Num(); ++Index)
        {
            const auto Range = Methods[Index];
            TSharedPtr<SMultiLineEditableText> Field;
            MethodList->AddSlot().Padding(8, 6, 8, 12)
            [
                SAssignNew(Field, SMultiLineEditableText)
                .Font(FCoreStyle::GetDefaultFontStyle(TEXT("Mono"), 11))
                .Marshaller(MakeShared<FScriptHighlight>())
                .AutoWrapText(true)
                .RevertTextOnEscape(false)
                .Text(FText::FromString(Document->Text.Mid(Range.Start, Range.Length)))
                .OnCursorMoved_Lambda([this, Index](const FTextLocation&) { SelectedMethod = Index; })
                .OnTextChanged(this, &SScriptEditor::EditMethod, Index)
            ];
            Editors.Add(Field);
        }
        MethodList->ScrollToStart();
    }

    void SScriptEditor::EditMethod(const FText& Value, int32 Index)
    {
        if (!bMethodsOnly || !Methods.IsValidIndex(Index)) return;
        bRefreshSearch = true;
        Hits.Reset();
        Hit = INDEX_NONE;
        auto& Range = Methods[Index];
        const FString Replacement = Value.ToString().Replace(TEXT("\r\n"), TEXT("\n"));
        const int32 Delta = Replacement.Len() - Range.Length;
        bCompileSucceeded = false;
        Document->Problem = FText::GetEmpty();
        Document->Text.RemoveAt(Range.Start, Range.Length, EAllowShrinking::No);
        Document->Text.InsertAt(Range.Start, Replacement);
        Range.Length = Replacement.Len();
        for (int32 Next = Index + 1; Next < Methods.Num(); ++Next) Methods[Next].Start += Delta;
        SelectedMethod = Index;
    }

    void SScriptEditor::Changed(const FText& NewText)
    {
        if (bMethodsOnly || bProjecting) return;
        bRefreshSearch = true;
        Hits.Reset();
        Hit = INDEX_NONE;
        bNoMethods = false;
        const FString Input = NewText.ToString().Replace(TEXT("\r"),TEXT(""));
        if (!Folds.Edit(Input,Document->Text))
        {
            SetFoldDepth(MAX_int32);
            return;
        }
        bCompileSucceeded = false;
        Document->Problem = FText::GetEmpty();
        if (!Input.Equals(Folds.View,ESearchCase::CaseSensitive)) RenderFolds();
    }

    FText SScriptEditor::Status() const
    {
        if (Document->bConflict) return Label(TEXT("磁盘文件已更改。请先复制本地修改，再重新加载。"), TEXT("File changed on disk. Copy your edits before reloading."));
        if (!Document->Problem.IsEmpty()) return Document->Problem;
        if (bCompileSucceeded) return Document->Dirty()
            ? Label(TEXT("编译通过 · 未保存"), TEXT("Compile succeeded · Unsaved"))
            : Label(TEXT("编译通过"), TEXT("Compile succeeded"));
        if (!Document->bLoaded) return Label(TEXT("未找到脚本，可按需创建。"), TEXT("No script. Creation is optional."));
        if (bMethodsOnly) return FText::Format(Label(TEXT("仅脚本内容   ·   {0} 个函数{1}"), TEXT("Script only   ·   {0} functions{1}")),
            Methods.Num(), Document->Dirty() ? Label(TEXT("   ·   未保存"), TEXT("   ·   Unsaved")) : FText::GetEmpty());
        if (bNoMethods && !Document->Dirty())
            return Label(TEXT("暂无反射函数，已显示完整脚本"), TEXT("No reflected methods. Editing full script."));
        return Document->Dirty() ? Label(TEXT("TypeScript   •   未保存"), TEXT("TypeScript   •   Unsaved changes")) : LOCTEXT("Saved", "TypeScript");
    }

    FReply SScriptEditor::Save()
    {
        UBlueprint* BP = Asset();
        if (!BP || Document->Path != BoundPath(*BP))
        {
            Sync();
            return FReply::Handled();
        }
        if (!Document->Dirty()) return FReply::Handled();
        Document->Problem = FText::GetEmpty();
        bCompileSucceeded = false;
        Document->Save();
        return FReply::Handled();
    }

    FReply SScriptEditor::CompileScript()
    {
        UBlueprint* BP = Asset();
        bCompileSucceeded = BP && CheckScriptDraft(*BP, *Document);
        if (!bCompileSucceeded && Document->Problem.IsEmpty())
            Document->Problem = Label(TEXT("脚本无法生成蓝图。"), TEXT("Cannot generate Blueprint."));
        return FReply::Handled();
    }

    FReply SScriptEditor::Reload()
    {
        if (Document->Dirty() && FMessageDialog::Open(EAppMsgType::YesNo,
            Label(TEXT("放弃未保存的修改并从磁盘重新加载？"), TEXT("Discard unsaved script changes and reload from disk?"))) != EAppReturnType::Yes)
        {
            return FReply::Handled();
        }
        if (Document->Reload())
        {
            auto* BP = Asset();
            if (auto* Session = Sessions.Find(BP))
            {
                if (!LoadSession(*BP, *Session, *Document) && Document->Problem.IsEmpty())
                    Document->Problem = Label(TEXT("已读取脚本，缺少可加载的蓝图声明。"), TEXT("Script read. No managed Blueprint declaration."));
            }
            ShowText();
        }
        return FReply::Handled();
    }

    void SScriptEditor::FindMatches(const FText& Query)
    {
        bRefreshSearch = false;
        Hit = INDEX_NONE;
        Hits.Reset();
        const FString Needle = Query.ToString();
        for (int32 I = 0; I < (bMethodsOnly ? Editors.Num() : 1); ++I)
        {
            auto Box = bMethodsOnly ? Editors[I] : Code;
            Box->SetSearchText(Query);
            Box->ClearSelection();
            if (Needle.IsEmpty()) continue;
            TArray<FString> Lines;
            (bMethodsOnly ? Box->GetText().ToString() : Document->Text).ParseIntoArrayLines(Lines, false);
            for (int32 L = 0; L < Lines.Num(); ++L)
            {
                for (int32 Col = 0; Col < Lines[L].Len(); Col += Needle.Len())
                {
                    Col = Lines[L].Find(Needle, ESearchCase::IgnoreCase, ESearchDir::FromStart, Col);
                    if (Col == INDEX_NONE) break;
                    Hits.Add({I, L, Col, Needle.Len()});
                }
            }
        }
        StepMatch(1);
    }

    FReply SScriptEditor::StepMatch(int32 Step)
    {
        if (bRefreshSearch && !Search->GetText().IsEmpty())
        {
            FindMatches(Search->GetText());
            if (Step > 0) return FReply::Handled();
        }
        if (Hits.Num())
        {
            VisibleEditor()->ClearSelection();
            Hit = (Hit + Step + Hits.Num()) % Hits.Num();
            const auto& Match = Hits[Hit];
            SelectedMethod = Match.Field;
            auto Box = VisibleEditor();
            int32 Row = Match.Line;
            if (!bMethodsOnly)
            {
                bool ChangedView = false;
                for (auto& Range : Folds.Ends)
                    if (Range.Key < Match.Line && Match.Line <= Range.Value)
                        ChangedView |= Folds.Closed.Remove(Range.Key) != 0;
                if (ChangedView) RenderFolds();
                Row = Folds.Rows.IndexOfByKey(Match.Line);
                if (Row == INDEX_NONE) return FReply::Handled();
            }
            Box->SelectText(FTextLocation(Row, Match.Column), FTextLocation(Row, Match.Column + Match.Length));
            if (bMethodsOnly) MethodList->ScrollDescendantIntoView(Box, false);
        }
        return FReply::Handled();
    }

    FReply SScriptEditor::OnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Key)
    {
        if (Search->HasKeyboardFocus() || Search->HasFocusedDescendants())
        {
            if (Key.GetKey() == EKeys::Up) return StepMatch(-1);
            if (Key.GetKey() == EKeys::Down || Key.GetKey() == EKeys::Enter) return StepMatch(Key.IsShiftDown() ? -1 : 1);
            if (Key.GetKey() == EKeys::Escape) return FReply::Handled().SetUserFocus(VisibleEditor().ToSharedRef());
        }
        if (Key.GetKey() == EKeys::F3) return StepMatch(Key.IsShiftDown() ? -1 : 1);
        if (Key.IsControlDown() && !Key.IsAltDown() && !Key.IsShiftDown())
        {
            if (Key.GetKey() == EKeys::S && Document->Dirty()) return Save();
            if (Key.GetKey() == EKeys::F) return FReply::Handled().SetUserFocus(Search.ToSharedRef());
        }
        for (int32 Index = 0; Index < Editors.Num(); ++Index)
        {
            if (Editors[Index]->HasKeyboardFocus()) SelectedMethod = Index;
        }
        if (Key.GetKey() == EKeys::Tab && !Key.IsControlDown() && !Key.IsShiftDown() &&
            VisibleEditor()->HasKeyboardFocus() && Document->bLoaded)
        {
            VisibleEditor()->InsertTextAtCursor(FString(TEXT("\t")));
            return FReply::Handled();
        }
        return FReply::Unhandled();
    }

    FReply SScriptEditor::CreateMissingScript()
    {
        FText Error;
        if (Asset()) CreateScript(*Asset(),Error);
        Sync();
        if (!Error.IsEmpty()) FMessageDialog::Open(EAppMsgType::Ok, Error);
        return FReply::Handled();
    }

}

#undef LOCTEXT_NAMESPACE
