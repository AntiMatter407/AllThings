#pragma once
#include "CoreMinimal.h"

class UBlueprint;
namespace BlueprintScript
{
    struct FScriptDocument;
    bool IsScriptFieldEditable(const UObject& Target, const FProperty& Property);
    bool CheckScriptDraft(UBlueprint& Blueprint, FScriptDocument& Document);
    bool IsActorScript(const UBlueprint& Blueprint);
    FString ActorSource(const UBlueprint& Blueprint, const FString& Name);
    bool ImportActor(UBlueprint& Blueprint, FScriptDocument& Document, const FString& Before, FString& After, bool& Changed,
        TSet<UBlueprint*>* Propagated = nullptr);
    bool RebuildSource(UBlueprint& Blueprint, const FString& Name, FString& Source, FText& Problem);
    bool ImportActor(UBlueprint& Blueprint, FScriptDocument& Document);
    void RelocateSource(FString& Source, const UBlueprint& BP, const FString& Previous, const FString& Next);
    void PreviewReflection(const UBlueprint& Blueprint, FScriptDocument& Document);
    enum class EActorTransfer { Compare, Load, Export, PreviewExport };
    bool SyncActor(UBlueprint& Blueprint, FScriptDocument& Document, EActorTransfer Direction = EActorTransfer::Compare,
        bool KeepBlueprintGraphs = false);
}
