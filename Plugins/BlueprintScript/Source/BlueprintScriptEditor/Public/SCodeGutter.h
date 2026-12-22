#pragma once
#include "ScriptFolds.h"
#include "Fonts/FontMeasure.h"
#include "Algo/BinarySearch.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Text/SlateTextLayout.h"
#include "Widgets/SLeafWidget.h"
#include "Rendering/DrawElements.h"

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
}
