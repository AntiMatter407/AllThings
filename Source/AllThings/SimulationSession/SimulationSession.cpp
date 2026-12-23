#include "SimulationSession.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"

USimulationSession::USimulationSession()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.bStartWithTickEnabled = false;
}

bool USimulationSession::Start(const TArray<FSimulationBodySeed>& Seeds, UStaticMesh* Mesh)
{
    Clear();
    if (Seeds.IsEmpty() || !Mesh)
    {
        return false;
    }

    FActorSpawnParameters Spawn;
    Spawn.Owner = GetOwner();
    Spawn.ObjectFlags |= RF_Transient;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    for (const FSimulationBodySeed& Seed : Seeds)
    {
        auto* Body = GetWorld()->SpawnActor<AStaticMeshActor>(Seed.Physics.Position * 100.0, FRotator::ZeroRotator, Spawn);
        if (!Body)
        {
            Clear();
            return false;
        }
        Bodies.Add(Body);
        PhysicsBodies.Add(Seed.Physics);
        UStaticMeshComponent* Component = Body->GetStaticMeshComponent();
        Component->SetMobility(EComponentMobility::Movable);
        Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Component->SetStaticMesh(Mesh);
        Body->SetActorScale3D(Seed.Scale);
    }
    SetPaused(false);
    return true;
}

void USimulationSession::SetPaused(bool bInPaused)
{
    bPaused = bInPaused;
    SetComponentTickEnabled(IsActive() && !bPaused);
}

void USimulationSession::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction)
{
    Super::TickComponent(DeltaTime, TickType, TickFunction);
    if (bPaused)
    {
        return;
    }
    using namespace AllThings::PhysicsSimulation;
    PendingPhysicsSeconds += DeltaTime;
    constexpr int32 MaxStepsPerTick = 120;
    for (int32 Step = 0; Step < MaxStepsPerTick && PendingPhysicsSeconds + UE_DOUBLE_SMALL_NUMBER >= StepSeconds; ++Step)
    {
        Advance(PhysicsBodies, StepSeconds);
        PendingPhysicsSeconds = FMath::Max(0.0, PendingPhysicsSeconds - StepSeconds);
    }
    for (int32 Index = 0; Index < Bodies.Num(); ++Index)
    {
        if (IsValid(Bodies[Index]))
        {
            Bodies[Index]->SetActorLocation(PhysicsBodies[Index].Position * 100.0);
        }
    }
}

void USimulationSession::Clear()
{
    SetComponentTickEnabled(false);
    for (AStaticMeshActor* Body : Bodies)
    {
        if (IsValid(Body))
        {
            Body->Destroy();
        }
    }
    Bodies.Reset();
    PhysicsBodies.Reset();
    PendingPhysicsSeconds = 0.0;
    bPaused = false;
}

void USimulationSession::EndPlay(const EEndPlayReason::Type Reason)
{
    Clear();
    Super::EndPlay(Reason);
}
