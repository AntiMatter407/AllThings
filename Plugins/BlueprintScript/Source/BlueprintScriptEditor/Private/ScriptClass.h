#pragma once
#include "CoreMinimal.h"
class UBlueprint;
class FJsonObject;

namespace BlueprintScript
{
    FString ClassSettingsSource(const UBlueprint& BP, bool HasParentModule);
    bool CanChangeReferencedClass(const UBlueprint& BP, FText& Error);
    UClass* ResolveScriptClass(const FString& Name, const FJsonObject& Settings, bool Interface);
    bool ApplyClassEdit(UBlueprint& BP, const FJsonObject& Edit, const FString& ScriptPath, FText& Error);
}
