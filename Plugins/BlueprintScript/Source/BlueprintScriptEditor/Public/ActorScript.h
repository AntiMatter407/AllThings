#pragma once
#include "CoreMinimal.h"

class UBlueprint;
namespace BlueprintScript
{
    struct FScriptDocument;
    BLUEPRINTSCRIPTEDITOR_API bool IsScriptFieldEditable(const UObject& Target, const FProperty& Property);
    BLUEPRINTSCRIPTEDITOR_API bool CheckScriptDraft(UBlueprint& Blueprint, FScriptDocument& Document);
    BLUEPRINTSCRIPTEDITOR_API bool IsSupportedBlueprint(const UBlueprint& Blueprint);
    BLUEPRINTSCRIPTEDITOR_API FString ActorSource(const UBlueprint& Blueprint, const FString& Name);
    BLUEPRINTSCRIPTEDITOR_API bool ImportActor(UBlueprint& Blueprint, FScriptDocument& Document, const FString& Before, FString& After, bool& Changed,
        TSet<UBlueprint*>* Propagated = nullptr);
    BLUEPRINTSCRIPTEDITOR_API bool RebuildSource(UBlueprint& Blueprint, const FString& Name, FString& Source, FText& Problem);
    BLUEPRINTSCRIPTEDITOR_API bool ImportActor(UBlueprint& Blueprint, FScriptDocument& Document);
    BLUEPRINTSCRIPTEDITOR_API void RelocateSource(FString& Source, const UBlueprint& BP, const FString& Previous, const FString& Next);
    BLUEPRINTSCRIPTEDITOR_API void PreviewReflection(const UBlueprint& Blueprint, FScriptDocument& Document);
    enum class EActorTransfer { Compare, Load, Export, PreviewExport };
    BLUEPRINTSCRIPTEDITOR_API bool SyncActor(UBlueprint& Blueprint, FScriptDocument& Document, EActorTransfer Direction = EActorTransfer::Compare,
        bool KeepBlueprintGraphs = false);
}
