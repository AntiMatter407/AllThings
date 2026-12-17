#pragma once

#include "ScriptDocument.h"
#include "ScriptFolds.h"
#include "ReflectedMethods.h"
#include "Widgets/SCompoundWidget.h"

class FBlueprintEditor;
class UBlueprint;
class SEditableTextBox;
class SMultiLineEditableText;
class STextBlock;
class SScrollBox;

namespace BlueprintScript
{
    class SScriptEditor final : public SCompoundWidget
    {
    public:
        SLATE_BEGIN_ARGS(SScriptEditor) {}
            SLATE_ARGUMENT(TWeakPtr<FBlueprintEditor>, Host)
        SLATE_END_ARGS()

        void Construct(const FArguments& Args);
        virtual ~SScriptEditor() override;
        virtual FReply OnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Key) override;
        void Sync();
        FReply Save();
        FReply Reload();
        bool IsDirty() const { return Document && Document->Dirty(); }
        FScriptDocument& GetDocument() { check(Document.IsValid()); return *Document; }
        void RefreshView();
        TSharedPtr<SMultiLineEditableText> GetCodeBox() const { return Code; }
        TSharedPtr<SEditableTextBox> GetStatusLog() const { return StatusLog; }
        FReply ToggleMethods();
        FReply SetFoldDepth(int32 Depth);
        FReply ToggleAllFolds();
        FReply ToggleFold(int32 Line);
        void FindMatches(const FText& Query);
        FReply StepMatch(int32 Step);
        TSharedPtr<SMultiLineEditableText> VisibleEditor() const;

    private:
        UBlueprint* Asset() const;
        FReply CreateMissingScript();
        void ShowText();
        void BuildMethods();
        void EditMethod(const FText& Value, int32 Index);
        void Changed(const FText& Text);
        void NumberLines();
        FText Status() const;
        EActiveTimerReturnType Poll(double, float);

        TWeakPtr<FBlueprintEditor> Host;
        FScriptFolds Folds;
        bool bProjecting = false;
        void RenderFolds();
        TSharedPtr<FScriptDocument> Document;
        TSharedPtr<SMultiLineEditableText> Code;
        TSharedPtr<SEditableTextBox> StatusLog;
        TSharedPtr<SScrollBox> MethodList;
        TArray<TSharedPtr<SMultiLineEditableText>> Editors;
        TArray<FMethodSlice> Methods;
        bool bMethodsOnly = false;
        struct FHit { int32 Field, Line, Column, Length; };
        TArray<FHit> Hits;
        int32 Hit = INDEX_NONE;
        bool bRefreshSearch = false;
        bool bNoMethods = false;
        int32 SelectedMethod = 0;
        TSharedPtr<STextBlock> Numbers;
        TSharedPtr<SEditableTextBox> Search;
    };
    void BeginScriptSession(TSharedPtr<FBlueprintEditor> Editor);
    void ExportSavedBlueprint(UBlueprint& BP);
    void ClearScriptSessions();
}
