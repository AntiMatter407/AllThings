#pragma once
#include "CoreMinimal.h"

class UBlueprint;
class FJsonObject;
class FJsonValue;
namespace BlueprintScript
{
    BLUEPRINTSCRIPTEDITOR_API void RememberVariables(UBlueprint& BP, bool InitializeOnly = false);
    BLUEPRINTSCRIPTEDITOR_API bool ReadBlueprintDeclaration(const FString& Source, TSharedPtr<FJsonObject>& Result, FText& Problem, const UBlueprint* Context = nullptr, bool MembersOnly = false);
    BLUEPRINTSCRIPTEDITOR_API bool PlanSource(UBlueprint& BP, const FString& Current, const FString& Desired, bool Load,
        TSharedPtr<class FJsonObject>& Result, FText& Problem, bool Fresh = false, bool KeepBlueprintGraphs = false,
        const FString& CheckDraft = FString(), bool CheckLogicOnly = false, const FString& SyncedBody = FString());
    BLUEPRINTSCRIPTEDITOR_API bool ApplyScriptVariables(UBlueprint& BP, const TArray<TSharedPtr<class FJsonValue>>& Rows,
        bool MatchingBaseline, FText& Problem);
}
