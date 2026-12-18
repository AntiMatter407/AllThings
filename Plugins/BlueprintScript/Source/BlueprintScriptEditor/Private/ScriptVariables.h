#pragma once
#include "CoreMinimal.h"

class UBlueprint;
class FJsonObject;
class FJsonValue;
namespace BlueprintScript
{
    void RememberVariables(UBlueprint& BP, bool InitializeOnly = false);
    bool ReadBlueprintDeclaration(const FString& Source, TSharedPtr<FJsonObject>& Result, FText& Problem);
    bool PlanSource(UBlueprint& BP, const FString& Current, const FString& Desired, bool Load,
        TSharedPtr<class FJsonObject>& Result, FText& Problem, bool Fresh = false, bool KeepBlueprintGraphs = false);
    bool ApplyScriptVariables(UBlueprint& BP, const TArray<TSharedPtr<class FJsonValue>>& Rows,
        bool MatchingBaseline, FText& Problem);
}
