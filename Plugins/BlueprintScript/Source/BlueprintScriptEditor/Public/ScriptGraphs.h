#pragma once

#include "CoreMinimal.h"

class FJsonValue;
class UBlueprint;

namespace BlueprintScript
{
    BLUEPRINTSCRIPTEDITOR_API TArray<TSharedPtr<FJsonValue>> CaptureGraphData(const UBlueprint& BP);
    BLUEPRINTSCRIPTEDITOR_API FString GraphDataSource(const UBlueprint& BP);
    BLUEPRINTSCRIPTEDITOR_API bool ApplyScriptGraphs(UBlueprint& BP, const TArray<TSharedPtr<FJsonValue>>& Graphs, FText& Problem, bool CreatingBlueprint = false);
}
