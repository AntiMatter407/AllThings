#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class FJsonValue;
class UBlueprint;
class UFunction;

namespace BlueprintScript
{
    BLUEPRINTSCRIPTEDITOR_API void AddFunctionState(const UBlueprint& BP, FJsonObject& Request);
    BLUEPRINTSCRIPTEDITOR_API TSharedPtr<FJsonObject> DescribeFunctionSignature(const UFunction& Function);
    BLUEPRINTSCRIPTEDITOR_API void RememberFunctions(UBlueprint& BP,
        const TArray<TSharedPtr<FJsonValue>>* ScriptFunctions = nullptr,
        const TArray<TSharedPtr<FJsonValue>>* RemovedFunctions = nullptr,
        bool InitializeOnly = false, bool IncludeAllCurrent = false);
    BLUEPRINTSCRIPTEDITOR_API bool ApplyScriptFunctions(UBlueprint& BP, const TArray<TSharedPtr<FJsonValue>>& Rows,
        const TArray<TSharedPtr<FJsonValue>>& Removed, bool MatchingBaseline, FText& Problem);
}
