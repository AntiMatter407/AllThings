#pragma once
#include "CoreMinimal.h"
class FJsonValue;
class UBlueprint;
namespace BlueprintScript
{
    UClass* NativeScriptType(FString Type);
    bool ApplyComponents(UBlueprint& BP, const TArray<TSharedPtr<FJsonValue>>& Rows, FText& Problem);
}
