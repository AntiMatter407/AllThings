#pragma once

#include "CoreMinimal.h"

class FJsonValue;
class UBlueprint;

namespace BlueprintScript
{
    TArray<TSharedPtr<FJsonValue>> CaptureGraphData(const UBlueprint& BP);
    FString GraphDataSource(const UBlueprint& BP);
    bool ApplyScriptGraphs(UBlueprint& BP, const TArray<TSharedPtr<FJsonValue>>& Graphs, FText& Problem, bool CreatingBlueprint = false);
}
