#include "AllThingsGameMode.h"

#include "Components/StateTreeComponent.h"
#include "AllThingsGameFlowTask.h"
#include "StateTree.h"
#include "TimerManager.h"

AAllThingsGameMode::AAllThingsGameMode()
{
    FlowComponent = CreateDefaultSubobject<UStateTreeComponent>(TEXT("GameFlow"));
    FlowComponent->SetStartLogicAutomatically(false);
    FlowAsset = TSoftObjectPtr<UStateTree>(FSoftObjectPath(TEXT("/Game/GameFlow/ST_GameFlow.ST_GameFlow")));
}

void AAllThingsGameMode::StartPlay()
{
    Super::StartPlay();
    if (UStateTree* Tree = FlowAsset.LoadSynchronous())
    {
        FlowComponent->SetStateTree(Tree);
        FlowComponent->StartLogic();
    }
    if (!FlowComponent->IsRunning())
    {
        UE_LOG(LogTemp, Error, TEXT("AllThings game flow could not start using %s."), *FlowAsset.ToString());
    }
}

bool AAllThingsGameMode::RequestSimulation()
{
    if (Phase != EAllThingsPhase::Construction || bTransitionRequested || !FlowComponent->IsRunning()
        || !PrepareSimulation())
    {
        return false;
    }
    bTransitionRequested = true;
    FlowComponent->SendStateTreeEvent(TAG_AllThings_StartSimulation);
    return true;
}

bool AAllThingsGameMode::ReportSimulationEnd(EAllThingsSimulationEnd Reason)
{
    if (Phase != EAllThingsPhase::Simulation || bTransitionRequested || !FlowComponent->IsRunning()
        || Reason == EAllThingsSimulationEnd::None)
    {
        return false;
    }
    SimulationEnd = Reason;
    bTransitionRequested = true;
    FlowComponent->SendStateTreeEvent(TAG_AllThings_EndSimulation);
    return true;
}

bool AAllThingsGameMode::RequestRetry()
{
    if (Phase != EAllThingsPhase::Settlement || bTransitionRequested || !FlowComponent->IsRunning())
    {
        return false;
    }
    bTransitionRequested = true;
    FlowComponent->SendStateTreeEvent(TAG_AllThings_Retry);
    return true;
}

void AAllThingsGameMode::EnterPhase(EAllThingsPhase NewPhase)
{
    GetWorldTimerManager().ClearTimer(SimulationTimer);
    Phase = NewPhase;
    bTransitionRequested = false;
    if (Phase == EAllThingsPhase::Construction)
    {
        SimulationEnd = EAllThingsSimulationEnd::None;
    }
    if (Phase == EAllThingsPhase::Simulation)
    {
        GetWorldTimerManager().SetTimer(SimulationTimer, this, &ThisClass::HandleSimulationTimeout,
            FMath::Max(SimulationTimeLimit, 0.01f), false);
    }
    OnPhaseEntered(Phase);
    OnPhaseChanged.Broadcast(Phase);
}

void AAllThingsGameMode::HandleSimulationTimeout()
{
    ReportSimulationEnd(EAllThingsSimulationEnd::TimeLimit);
}

bool AAllThingsGameMode::SetSimulationClockPaused(bool bPaused)
{
    if (Phase != EAllThingsPhase::Simulation || bTransitionRequested
        || !GetWorldTimerManager().TimerExists(SimulationTimer))
    {
        return false;
    }
    if (bPaused)
    {
        GetWorldTimerManager().PauseTimer(SimulationTimer);
    }
    else
    {
        GetWorldTimerManager().UnPauseTimer(SimulationTimer);
    }
    return true;
}
