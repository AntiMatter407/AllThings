#if WITH_DEV_AUTOMATION_TESTS
#include "SCodeGutter.h"
#include "ScriptHighlight.h"
#include "Input/HittestGrid.h"
#include "Misc/AutomationTest.h"
#include "Types/PaintArgs.h"
#include "Widgets/SWindow.h"

namespace BlueprintScript
{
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
}
#endif
