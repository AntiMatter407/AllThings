#pragma once

#include "CoreMinimal.h"

namespace BlueprintScript
{
    struct BLUEPRINTSCRIPTEDITOR_API FScriptFolds
    {
        TMap<int32,int32> Ends;
        TSet<int32> Closed;
        TArray<int32> Rows;
        TArray<FString> Hidden;
        FString View;

        void Parse(const FString& Source);
        void Reset(const FString& Source);
        void Project(const FString& Source);
        bool Edit(const FString& Input, FString& Source);
        void SetDepth(int32 Depth);
        int32 SourceLine(int32 Row) const { return Rows.IsValidIndex(Row) ? Rows[Row] : Row; }
    };
}
