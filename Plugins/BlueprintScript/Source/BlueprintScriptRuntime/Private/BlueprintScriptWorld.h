#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "BlueprintScriptWorld.generated.h"

UCLASS()
class UBlueprintScriptWorld final : public UWorldSubsystem
{
    GENERATED_BODY()

public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void Deinitialize() override;

private:
    virtual bool DoesSupportWorldType(EWorldType::Type Type) const override
    {
        return Type == EWorldType::Game || Type == EWorldType::PIE;
    }
    void BindActor(AActor* Actor);
    FDelegateHandle PreSpawn;
};
