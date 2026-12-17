#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class FJsonValue;
class UBlueprint;

namespace BlueprintScript
{
    void AddFunctionState(const UBlueprint& BP, FJsonObject& Request);
    void RememberFunctions(UBlueprint& BP,
        const TArray<TSharedPtr<FJsonValue>>* ScriptFunctions = nullptr,
        const TArray<TSharedPtr<FJsonValue>>* RemovedFunctions = nullptr,
        bool InitializeOnly = false, bool IncludeAllCurrent = false);
    bool ApplyScriptFunctions(UBlueprint& BP, const TArray<TSharedPtr<FJsonValue>>& Rows,
        const TArray<TSharedPtr<FJsonValue>>& Removed, bool MatchingBaseline, FText& Problem);
}
