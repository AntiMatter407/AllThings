#include "BlueprintScriptWorld.h"
#include "BlueprintScriptSubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"

void UBlueprintScriptWorld::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    PreSpawn = GetWorld()->AddOnActorPreSpawnInitialization(
        FOnActorSpawned::FDelegate::CreateUObject(this, &UBlueprintScriptWorld::BindActor));
}

void UBlueprintScriptWorld::BindActor(AActor* Actor)
{
    if (!IsValid(Actor) || Actor->GetClass()->HasAnyClassFlags(CLASS_Native)) return;
    if (UGameInstance* Game = GetWorld()->GetGameInstance())
        if (auto* Runtime = Game->GetSubsystem<UBlueprintScriptSubsystem>())
            Runtime->BindActorClass(Actor->GetClass());
}

void UBlueprintScriptWorld::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    // Placed actors do not pass through SpawnActor when a map is loaded.
    for (TActorIterator<AActor> It(&World); It; ++It) BindActor(*It);
}

void UBlueprintScriptWorld::Deinitialize()
{
    GetWorld()->RemoveOnActorPreSpawnInitialization(PreSpawn);
    Super::Deinitialize();
}
