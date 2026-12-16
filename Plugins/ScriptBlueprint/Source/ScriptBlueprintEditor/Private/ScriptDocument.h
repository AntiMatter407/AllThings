#pragma once

#include "CoreMinimal.h"

namespace ScriptBlueprint
{
    // One edit buffer per open Script tab. Never use the Blueprint package as a source cache.
    struct FScriptDocument
    {
        FString Path;
        FString Text;
        FString Baseline;
        FText Problem;
        bool bLoaded = false;
        bool bConflict = false;

        bool Dirty() const { return bLoaded && !Text.Equals(Baseline, ESearchCase::CaseSensitive); }
        void Open(const FString& RelativePath);
        void KeepDraft() const;
        bool Reload(bool bDiscardDraft = true);
        bool Refresh();
        bool Save();

    private:
        FString Filename() const;
        FString DraftPath() const;
        FDateTime Timestamp;
        bool bCRLF = false;
        bool bBOM = false;
    };
}
