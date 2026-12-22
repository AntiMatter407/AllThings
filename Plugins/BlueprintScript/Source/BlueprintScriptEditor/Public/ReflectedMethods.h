#pragma once

#include "CoreMinimal.h"

namespace BlueprintScript
{
    struct BLUEPRINTSCRIPTEDITOR_API FMethodSlice
    {
        int32 Start;
        int32 Length;
    };

    BLUEPRINTSCRIPTEDITOR_API TArray<FMethodSlice> FindReflectedMethods(const FString& Source);
}
