#pragma once

#include "CoreMinimal.h"

namespace BlueprintScript
{
    struct FMethodSlice
    {
        int32 Start;
        int32 Length;
    };

    TArray<FMethodSlice> FindReflectedMethods(const FString& Source);
}
