#pragma once
#include "CoreMinimal.h"

class UBlueprint;
namespace BlueprintScript
{
    struct FScriptDocument;
    bool IsActorScript(const UBlueprint& Blueprint);
    FString ActorSource(const UBlueprint& Blueprint, const FString& Name);
    void RelocateSource(FString& Source, const UBlueprint& BP, const FString& Previous, const FString& Next);
    void PreviewReflection(const UBlueprint& Blueprint, FScriptDocument& Document);
    enum class EActorTransfer { Compare, Load, Export, PreviewExport };
    bool SyncActor(UBlueprint& Blueprint, FScriptDocument& Document, EActorTransfer Direction = EActorTransfer::Compare);
}
