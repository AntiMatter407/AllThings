#pragma once
#include "CoreMinimal.h"

class UBlueprint;
namespace BlueprintScript
{
    // Resolve only selected scripts. Dependencies outside the selection must already exist.
    BLUEPRINTSCRIPTEDITOR_API bool PrepareBlueprints(const TSet<FString>& Packages, bool CreateMissing,
        TArray<UBlueprint*>& Work, TMap<FString,FString>& NewSources);
}
