#pragma once

#include "Framework/Text/PlainTextLayoutMarshaller.h"

namespace BlueprintScript
{
    class BLUEPRINTSCRIPTEDITOR_API FScriptHighlight final : public FPlainTextLayoutMarshaller
    {
    public:
        virtual bool RequiresLiveUpdate() const override { return true; }
        virtual void SetText(const FString& Source, FTextLayout& Layout) override;
    };
}
