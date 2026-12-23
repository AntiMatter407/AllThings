#pragma once

#include "Components/ActorComponent.h"
#include "AllThings/PhysicsSimulation/PhysicsSimulation.h"
#include "SimulationSession.generated.h"

class AStaticMeshActor;
class UStaticMesh;

struct FSimulationBodySeed
{
    FPhysicsBodyState Physics;
    FVector Scale;
};

UCLASS()
class ALLTHINGS_API USimulationSession : public UActorComponent
{
    GENERATED_BODY()

public:
    USimulationSession();
    bool Start(const TArray<FSimulationBodySeed>& Seeds, UStaticMesh* Mesh);
    void Clear();
    void SetPaused(bool bPaused);
    bool IsPaused() const { return bPaused; }
    bool IsActive() const { return !Bodies.IsEmpty(); }
    const TArray<TObjectPtr<AStaticMeshActor>>& GetBodies() const { return Bodies; }

    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction) override;

protected:
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
    UPROPERTY(Transient)
    TArray<TObjectPtr<AStaticMeshActor>> Bodies;

    TArray<FPhysicsBodyState> PhysicsBodies;
    double PendingPhysicsSeconds = 0.0;
    bool bPaused = false;
};
