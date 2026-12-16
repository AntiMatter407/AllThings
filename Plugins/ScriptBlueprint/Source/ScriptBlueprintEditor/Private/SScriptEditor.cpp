#include "SScriptEditor.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Fonts/FontMeasure.h"
#include "Widgets/Input/SCheckBox.h"
#include "ActorScript.h"
#include "ScriptLanguage.h"
#include "Algo/Count.h"
#include "BlueprintEditor.h"
#include "Engine/Blueprint.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/MessageDialog.h"
#include "ScriptBinding.h"
#include "ScriptHighlight.h"
#include "Styling/AppStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBar.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "ScriptBlueprintEditor"

namespace ScriptBlueprint
{
    class SCodeBox final : public SMultiLineEditableText
    {
    public:
        float ScrollY() const { return SlateEditableTextLayout.GetScrollOffset().Y; }
    };

    struct FScriptSession
    {
        TWeakPtr<FBlueprintEditor> Editor;
        TWeakPtr<SScriptEditor> Panel;
        FString Path;
        FString LoadedBlock;
        bool bReady = false;
    };
    static TMap<TWeakObjectPtr<UBlueprint>, FScriptSession> Sessions;

    static FString ManagedBlock(const FString& Source)
    {
        int32 Start = Source.Find(TEXT("// <SB.Actor> "), ESearchCase::CaseSensitive);
        int32 End = Source.Find(TEXT("// </SB.Actor>"), ESearchCase::CaseSensitive);
        return Start >= 0 && End > Start ? Source.Mid(Start, End-Start) : FString();
    }

    static void ReportSessionIssue(const FText& Message)
    {
        UE_LOG(LogTemp, Warning, TEXT("ScriptBlueprint: %s"), *Message.ToString());
        if (!FApp::IsUnattended()) FSlateNotificationManager::Get().AddNotification(FNotificationInfo(Message));
    }

    static bool LoadSession(UBlueprint& BP, FScriptSession& Session, FScriptDocument& Doc)
    {
        Session.Path = Doc.Path;
        Session.LoadedBlock = ManagedBlock(Doc.Text);
        Session.bReady = false;
        if (Session.LoadedBlock.IsEmpty()) return false;
        if (!SyncActor(BP, Doc, EActorTransfer::Load)) return false;
        Session.bReady = true;
        BP.MarkPackageDirty();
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
                    FScriptDocument Script;
                    Script.Path = BoundPath(*WeakBP.Get());
                    if (!Script.Reload(false) || !LoadSession(*WeakBP.Get(), *Active, Script))
                        ReportSessionIssue(Script.Problem.IsEmpty() ? Label(TEXT("脚本缺少蓝图声明。"), TEXT("No Blueprint declaration.")) : Script.Problem);
                }), FCanExecuteAction::CreateLambda([WeakBP]
                {
                    return GEditor && !GEditor->PlayWorld && WeakBP.IsValid() && !BoundPath(*WeakBP.Get()).IsEmpty();
                })), NAME_None, Label(TEXT("加载"), TEXT("Load")),
                    Label(TEXT("加载磁盘脚本到蓝图，保留未保存状态。"), TEXT("Load the script into the Blueprint without saving.")),
                    FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Refresh"));
                Builder.AddWidget(SNew(SButton)
                    .Text_Lambda([WeakBP] {
                        auto* Asset = WeakBP.Get();
                        if (!Asset) return FText::GetEmpty();
                        FString Module = ModuleName(*Asset);
                        if (!Module.IsEmpty() && BoundPath(*Asset).IsEmpty())
                            Module = Label(TEXT("创建脚本  "),TEXT("Create Script  ")).ToString() + Module;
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
                                Host->GetTabManager()->TryInvokeTab(FTabId(TEXT("ScriptBlueprint.Script")));
                        return FReply::Handled();
                    }));
            }));
        Editor->AddToolbarExtender(Toolbar);
        FScriptDocument Disk;
        Disk.Path = BoundPath(*BP);
        if (Disk.Path.IsEmpty()) return;
        if (!Disk.Reload(false)) return;
        Session.Path = Disk.Path;
        Session.LoadedBlock = ManagedBlock(Disk.Text);
        Session.bReady = !Session.LoadedBlock.IsEmpty() &&
            Session.LoadedBlock.Equals(ManagedBlock(ActorSource(*BP,FPaths::GetBaseFilename(Disk.Path))), ESearchCase::CaseSensitive);
    }

    void ClearScriptSessions() { Sessions.Reset(); }

    void ExportSavedBlueprint(UBlueprint& BP)
    {
        auto* Session = Sessions.Find(&BP);
        if (!Session || !Session->Editor.IsValid() || !Session->bReady || Session->Path != BoundPath(BP)) return;
        FScriptDocument Disk;
        Disk.Path = Session->Path;
        auto Panel = Session->Panel.Pin();
        Disk.Open(Session->Path);
        if ((Panel && Panel->IsDirty()) || !Disk.bLoaded || Disk.Dirty() ||
            !ManagedBlock(Disk.Text).Equals(Session->LoadedBlock, ESearchCase::CaseSensitive))
        {
            ReportSessionIssue(Label(TEXT("蓝图已保存，脚本有独立修改，未覆盖。请先核对并加载脚本。"),
                TEXT("Blueprint saved. Script edits preserved. Review and load the script first.")));
            return;
        }
        if (SyncActor(BP, Disk, EActorTransfer::Export))
        {
            Session->LoadedBlock = ManagedBlock(Disk.Text);
            if (Panel) Panel->Sync();
        }
        else ReportSessionIssue(Label(TEXT("蓝图已保存，脚本写回失败。"), TEXT("Blueprint saved. Script export failed.")));
    }

    UBlueprint* SScriptEditor::Asset() const
    {
        const auto Editor = Host.Pin();
        return Editor ? Editor->GetBlueprintObj() : nullptr;
    }

    void SScriptEditor::RenderFolds()
    {
        TGuardValue<bool> Guard(bProjecting,true);
        Folds.Project(Document.Text);
        Code->SetText(FText::FromString(Folds.View));
        NumberLines();
    }

    FReply SScriptEditor::SetFoldDepth(int32 Depth)
    {
        Folds.SetDepth(Depth);
        RenderFolds();
        return FReply::Handled();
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
        if (auto* Session = Sessions.Find(Asset())) Session->Panel = SharedThis(this);
        auto Horizontal = SNew(SScrollBar).Orientation(Orient_Horizontal);
        auto Vertical = SNew(SScrollBar).Orientation(Orient_Vertical);
        const auto Mono = FCoreStyle::GetDefaultFontStyle(TEXT("Mono"), 11);
        auto Box = SNew(SCodeBox)
            .Font(Mono)
            .Marshaller(MakeShared<FScriptHighlight>())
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
                    [ SNew(SButton).Text_Lambda([]{return Label(TEXT("仅一级"),TEXT("Level 1"));}).OnClicked(this,&SScriptEditor::SetFoldDepth,1) ]
                    + SHorizontalBox::Slot().AutoWidth()
                    [ SNew(SButton).Text_Lambda([]{return Label(TEXT("全展开"),TEXT("Expand All"));}).OnClicked(this,&SScriptEditor::SetFoldDepth,MAX_int32) ]
                    + SHorizontalBox::Slot().AutoWidth()
                    [ SNew(SButton).Text_Lambda([]{return Label(TEXT("全折叠"),TEXT("Fold All"));}).OnClicked(this,&SScriptEditor::SetFoldDepth,0) ]
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(4, 0)
                [
                    SNew(SButton).Text_Lambda([] { return Label(TEXT("保存脚本"), TEXT("Save Script")); })
                    .ToolTipText_Lambda([] { return Label(TEXT("保存 TypeScript 文件（Ctrl+S）"), TEXT("Save the TypeScript file (Ctrl+S)")); })
                    .IsEnabled_Lambda([this] { return Document.Dirty() && !Document.bConflict; })
                    .OnClicked(this, &SScriptEditor::Save)
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(4, 0)
                [
                    SNew(SButton).Text_Lambda([] { return Label(TEXT("加载"), TEXT("Load")); })
                    .ToolTipText_Lambda([] { return Label(TEXT("从磁盘重新读取脚本并应用到蓝图，不保存蓝图。"),
                        TEXT("Reload the script into the Blueprint without saving the asset.")); })
                    .IsEnabled_Lambda([this] { return !Document.Path.IsEmpty() && GEditor && !GEditor->PlayWorld; })
                    .OnClicked(this, &SScriptEditor::Reload)
                ]
                + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(6, 0)
                [
                    SNew(STextBlock)
                    .OverflowPolicy(ETextOverflowPolicy::Ellipsis)
                    .Text_Lambda([this] {
                        return FText::FromString((Document.Dirty() ? FString(TEXT("* ")) : FString()) + (Asset() ? ModuleName(*Asset()) : FString()));
                    })
                    .ToolTipText_Lambda([this] { return FText::FromString(Asset() ? DefaultPath(*Asset()) : FString()); })
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(4, 0)
                [
                    SNew(SCheckBox)
                    .IsChecked_Lambda([this] { return bMethodsOnly ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
                    .OnCheckStateChanged_Lambda([this](ECheckBoxState) { ToggleMethods(); })
                    .IsEnabled_Lambda([this] { return Document.bLoaded; })
                    [ SNew(STextBlock).Text_Lambda([] { return Label(TEXT("仅脚本内容"), TEXT("Script Only")); }) ]
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(4, 0)
                [
                    SNew(SButton).Text_Lambda([] { return Label(TEXT("创建脚本"),TEXT("Create Script")); })
                    .Visibility_Lambda([this] { return Document.Path.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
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
                    + SVerticalBox::Slot().FillHeight(1)
                    [
                        SAssignNew(MethodList, SScrollBox)
                        .Visibility_Lambda([this] { return bMethodsOnly ? EVisibility::Visible : EVisibility::Collapsed; })
                    ]
                    + SVerticalBox::Slot().FillHeight(1)
                    [
                    SNew(SHorizontalBox)
                    .Visibility_Lambda([this] { return bMethodsOnly ? EVisibility::Collapsed : EVisibility::Visible; })
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        SNew(SBorder).BorderImage(FAppStyle::GetBrush("NoBorder"))
                        .Padding(4,0,6,0).Clipping(EWidgetClipping::ClipToBounds)
                        .VAlign(VAlign_Top).HAlign(HAlign_Right)
                        .OnMouseButtonDown_Lambda([this,Box,Mono](const FGeometry& Geometry,const FPointerEvent& Event)
                        {
                            if (Event.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
                            const float Y = Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition()).Y + Box->ScrollY();
                            const float Height = FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->GetMaxCharacterHeight(Mono);
                            const int32 Row = FMath::FloorToInt(Y / FMath::Max(Height,1.f));
                            if (Folds.Rows.IsValidIndex(Row) && Folds.Ends.Contains(Folds.Rows[Row])) return ToggleFold(Folds.Rows[Row]);
                            return FReply::Unhandled();
                        })
                        [
                            SAssignNew(Numbers, STextBlock).Font(Mono)
                            .Justification(ETextJustify::Right)
                            .ColorAndOpacity(FLinearColor(0.30f, 0.36f, 0.44f))
                            .RenderTransform_Lambda([Box]() -> TOptional<FSlateRenderTransform> {
                                return FSlateRenderTransform(FVector2f(0, -Box->ScrollY()));
                            })
                        ]
                    ]
                    + SHorizontalBox::Slot().FillWidth(1)
                    [
                        SNew(SVerticalBox)
                        + SVerticalBox::Slot().FillHeight(1)[Box]
                        + SVerticalBox::Slot().AutoHeight()[Horizontal]
                    ]
                    + SHorizontalBox::Slot().AutoWidth()[Vertical]
                    ]
                ]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(8, 4)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
                [
                    SNew(STextBlock).AutoWrapText(true).Text(this, &SScriptEditor::Status)
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(8, 0)
                [
                    SNew(SBox).WidthOverride(160)
                    [
                        SAssignNew(Search, SEditableTextBox)
                        .HintText_Lambda([] { return Label(TEXT("查找   Ctrl+F"), TEXT("Find   Ctrl+F")); })
                        .SelectAllTextWhenFocused(true)
                        .ClearKeyboardFocusOnCommit(false)
                        .OnTextChanged(this, &SScriptEditor::FindMatches)
                    ]
                ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                [ SNew(STextBlock).Text_Lambda([this] { return FText::FromString(FString::Printf(TEXT("%d/%d "), Hit+1, Hits.Num())); }) ]
                + SHorizontalBox::Slot().AutoWidth()
                [ SNew(SButton).Text(FText::FromString(TEXT("↑"))).OnClicked(this, &SScriptEditor::StepMatch, -1) ]
                + SHorizontalBox::Slot().AutoWidth().Padding(2,0,8,0)
                [ SNew(SButton).Text(FText::FromString(TEXT("↓"))).OnClicked(this, &SScriptEditor::StepMatch, 1) ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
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
        RegisterActiveTimer(1.0f, FWidgetActiveTimerDelegate::CreateSP(this, &SScriptEditor::Poll));
    }

    SScriptEditor::~SScriptEditor()
    {
        Document.KeepDraft();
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
        if (Path != Document.Path)
        {
            Document.Open(Path);
            if (auto* Session = Sessions.Find(BP))
            {
                Session->Path = Path;
                Session->LoadedBlock = ManagedBlock(Document.Baseline);
                Session->bReady = BP && !Session->LoadedBlock.IsEmpty() &&
                    Session->LoadedBlock.Equals(ManagedBlock(ActorSource(*BP,FPaths::GetBaseFilename(Path))),ESearchCase::CaseSensitive);
            }
            bMethodsOnly = false;
            ShowText();
        }
        else if (Document.Refresh()) ShowText();
    }

    void SScriptEditor::ShowText()
    {
        Hits.Reset();
        Hit = INDEX_NONE;
        Search->SetText(FText::GetEmpty());
        Code->SetIsReadOnly(!Document.bLoaded);
        Folds.Parse(Document.Text);
        SetFoldDepth(1);
        BuildMethods();
    }

    TSharedPtr<SMultiLineEditableText> SScriptEditor::VisibleEditor() const
    {
        return bMethodsOnly && Editors.IsValidIndex(SelectedMethod) ? Editors[SelectedMethod] : Code;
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
        if (!bMethodsOnly || !Document.bLoaded) return;
        Methods = FindReflectedMethods(Document.Text);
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
                .Text(FText::FromString(Document.Text.Mid(Range.Start, Range.Length)))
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
        Document.Text.RemoveAt(Range.Start, Range.Length, EAllowShrinking::No);
        Document.Text.InsertAt(Range.Start, Replacement);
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
        if (!Folds.Edit(Input,Document.Text))
        {
            SetFoldDepth(MAX_int32);
            return;
        }
        if (!Input.Equals(Folds.View,ESearchCase::CaseSensitive)) RenderFolds();
        NumberLines();
    }

    void SScriptEditor::NumberLines()
    {
        FString Labels;
        for (int32 Line : Folds.Rows)
        {
            if (!Labels.IsEmpty()) Labels.AppendChar('\n');
            Labels += FString::Printf(TEXT("%4d "),Line+1);
            Labels += !Folds.Ends.Contains(Line) ? TEXT(" ") : Folds.Closed.Contains(Line) ? TEXT("▶") : TEXT("▼");
        }
        Numbers->SetText(FText::FromString(Labels));
    }

    FText SScriptEditor::Status() const
    {
        if (Document.bConflict) return Label(TEXT("磁盘文件已更改。请先复制本地修改，再重新加载。"), TEXT("File changed on disk. Copy your edits before reloading."));
        if (!Document.Problem.IsEmpty()) return Document.Problem;
        if (!Document.bLoaded) return Label(TEXT("未找到脚本，可按需创建。"), TEXT("No script. Creation is optional."));
        if (bMethodsOnly) return FText::Format(Label(TEXT("仅脚本内容   ·   {0} 个函数{1}"), TEXT("Script only   ·   {0} functions{1}")),
            Methods.Num(), Document.Dirty() ? Label(TEXT("   ·   未保存"), TEXT("   ·   Unsaved")) : FText::GetEmpty());
        if (bNoMethods && !Document.Dirty())
            return Label(TEXT("暂无反射函数，已显示完整脚本"), TEXT("No reflected methods. Editing full script."));
        return Document.Dirty() ? Label(TEXT("TypeScript   •   未保存"), TEXT("TypeScript   •   Unsaved changes")) : LOCTEXT("Saved", "TypeScript");
    }

    FReply SScriptEditor::Save()
    {
        if (Asset() && Document.Path == BoundPath(*Asset())) Document.Save();
        else Sync();
        return FReply::Handled();
    }

    FReply SScriptEditor::Reload()
    {
        if (Document.Dirty() && FMessageDialog::Open(EAppMsgType::YesNo,
            Label(TEXT("放弃未保存的修改并从磁盘重新加载？"), TEXT("Discard unsaved script changes and reload from disk?"))) != EAppReturnType::Yes)
        {
            return FReply::Handled();
        }
        if (Document.Reload())
        {
            auto* BP = Asset();
            if (auto* Session = Sessions.Find(BP))
            {
                if (!LoadSession(*BP, *Session, Document) && Document.Problem.IsEmpty())
                    Document.Problem = Label(TEXT("已读取脚本，缺少可加载的蓝图声明。"), TEXT("Script read. No managed Blueprint declaration."));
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
            (bMethodsOnly ? Box->GetText().ToString() : Document.Text).ParseIntoArrayLines(Lines, false);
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
            if (Key.GetKey() == EKeys::S && Document.Dirty()) return Save();
            if (Key.GetKey() == EKeys::F) return FReply::Handled().SetUserFocus(Search.ToSharedRef());
        }
        for (int32 Index = 0; Index < Editors.Num(); ++Index)
        {
            if (Editors[Index]->HasKeyboardFocus()) SelectedMethod = Index;
        }
        if (Key.GetKey() == EKeys::Tab && !Key.IsControlDown() && !Key.IsShiftDown() &&
            VisibleEditor()->HasKeyboardFocus() && Document.bLoaded)
        {
            VisibleEditor()->InsertTextAtCursor(FString(TEXT("    ")));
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
