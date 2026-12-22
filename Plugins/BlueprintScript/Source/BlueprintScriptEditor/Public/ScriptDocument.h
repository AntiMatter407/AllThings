#pragma once

#include "CoreMinimal.h"

namespace BlueprintScript
{
    // Unsaved drafts stay outside the package.
    struct BLUEPRINTSCRIPTEDITOR_API FScriptDocument
    {
        FString Path;
        FString Text;
        FString Baseline;
        FString SyncedBody;
        bool UsesCRLF() const { return bCRLF; }
        bool UsesBOM() const { return bBOM; }
        // Defer source refactoring until the Blueprint is saved.
        FString RenameInput;
        FString RenameOutput;
        FText Problem;
        bool bLoaded = false;
        bool bConflict = false;

        bool Dirty() const { return bLoaded && !Text.Equals(Baseline, ESearchCase::CaseSensitive); }
        void Open(const FString& RelativePath);
        void KeepDraft() const;
        bool Reload(bool bDiscardDraft = true);
        bool Refresh();
        bool Save(bool bDiscardDraft = true);

    private:
        FString Filename() const;
        FString DraftPath() const;
        FDateTime Timestamp;
        bool bCRLF = false;
        bool bBOM = false;
    };
}
