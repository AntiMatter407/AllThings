#pragma once

#include "CoreMinimal.h"

class UBlueprint;
struct FAssetData;

namespace BlueprintScript
{
    BLUEPRINTSCRIPTEDITOR_API FString BoundPath(const UBlueprint& Blueprint);
    BLUEPRINTSCRIPTEDITOR_API FString DefaultPath(const UBlueprint& Blueprint);
    BLUEPRINTSCRIPTEDITOR_API FString PathForPackage(const FString& Package);
    BLUEPRINTSCRIPTEDITOR_API FString PackageForScript(const FString& Filename);
    BLUEPRINTSCRIPTEDITOR_API FString ModuleName(const UBlueprint& BP);
    BLUEPRINTSCRIPTEDITOR_API void ObserveClass(UObject* Object);
    BLUEPRINTSCRIPTEDITOR_API void OnAssetRenamed(const FAssetData& Data, const FString& OldPath);
    BLUEPRINTSCRIPTEDITOR_API bool CreateScript(UBlueprint& Blueprint, FText& Error);
    BLUEPRINTSCRIPTEDITOR_API void OnAssetCreated(UObject* Asset);
}
