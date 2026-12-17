#pragma once

#include "CoreMinimal.h"

class UBlueprint;
struct FAssetData;

namespace BlueprintScript
{
    FString BoundPath(const UBlueprint& Blueprint);
    FString DefaultPath(const UBlueprint& Blueprint);
    FString PathForPackage(const FString& Package);
    FString PackageForScript(const FString& Filename);
    FString ModuleName(const UBlueprint& BP);
    void ObserveClass(UObject* Object);
    void OnAssetRenamed(const FAssetData& Data, const FString& OldPath);
    bool CreateScript(UBlueprint& Blueprint, FText& Error);
    void OnAssetCreated(UObject* Asset);
}
