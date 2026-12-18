#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class UBlueprint;
class UEdGraph;
class UEdGraphNode;

namespace BlueprintScript
{
    struct FStructuredGraphEdit
    {
        UEdGraph* Graph = nullptr;
        TSharedPtr<FJsonObject> Data;
        TMap<FString, UEdGraphNode*> Existing;
        TMap<FString, UEdGraphNode*> Prepared;
        TArray<TObjectPtr<UEdGraphNode>> OriginalNodes;
        bool bChanged = false;
        bool bLogicChanged = false;
    };

    bool CaptureStructuredGraph(const UBlueprint& BP, const UEdGraph& Graph, FJsonObject& Data);
    bool PrepareStructuredGraphs(const UBlueprint& BP, TArray<FStructuredGraphEdit>& Edits, bool CreatingBlueprint, FText& Problem);
    void InstallStructuredGraph(const FStructuredGraphEdit& Edit);
    void FinishStructuredGraph(const FStructuredGraphEdit& Edit);
}
