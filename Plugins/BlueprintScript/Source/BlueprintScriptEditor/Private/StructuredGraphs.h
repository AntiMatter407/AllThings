#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class UBlueprint;
class UEdGraph;
class UEdGraphNode;
struct FEdGraphPinType;

namespace BlueprintScript
{
    struct FStructuredGraphEdit
    {
        UEdGraph* Graph = nullptr;
        TSharedPtr<FJsonObject> Data;
        TMap<FString, UEdGraphNode*> Existing;
        TMap<FString, UEdGraphNode*> Prepared;
        TArray<TObjectPtr<UEdGraphNode>> OriginalNodes;
        TArray<TObjectPtr<UEdGraph>> OriginalSubGraphs;
        const UEdGraph* BaselineGraph = nullptr;
        TMap<UEdGraphNode*,FString> NestedKeys;
        bool bChanged = false;
        bool bLogicChanged = false;
    };

    bool CaptureStructuredGraph(const UBlueprint& BP, const UEdGraph& Graph, FJsonObject& Data, FString* Issue = nullptr);
    FString ScriptGraphPinName(const FEdGraphPinType& Pin);
    bool ScriptGraphPinType(const FString& Name, FEdGraphPinType& Pin);
    void DescribeReadableGraphTypes(const UBlueprint* BP, const FString& Source, FJsonObject& Request);
    bool PrepareStructuredGraphs(const UBlueprint& BP, TArray<FStructuredGraphEdit>& Edits, bool CreatingBlueprint, FText& Problem);
    void InstallStructuredGraph(const FStructuredGraphEdit& Edit);
    void FinishStructuredGraph(const FStructuredGraphEdit& Edit);
}
