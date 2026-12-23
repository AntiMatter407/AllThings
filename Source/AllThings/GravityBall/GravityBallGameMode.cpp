#include "GravityBallGameMode.h"

#include "GravityBallConstruction.h"
#include "AllThings/BuildWorkspace/GravityBallPlayerController.h"
#include "AllThings/SimulationSession/SimulationSession.h"

AGravityBallGameMode::AGravityBallGameMode()
{
    PlayerControllerClass = AGravityBallPlayerController::StaticClass();
    DefaultPawnClass = nullptr;
    Construction = CreateDefaultSubobject<UGravityBallConstruction>(TEXT("GravityBallConstruction"));
    SimulationSession = CreateDefaultSubobject<USimulationSession>(TEXT("SimulationSession"));
}

bool AGravityBallGameMode::PrepareSimulation()
{
    return Construction->Submit();
}

void AGravityBallGameMode::OnPhaseEntered(EAllThingsPhase NewPhase)
{
    if (NewPhase == EAllThingsPhase::Construction)
    {
        SimulationSession->Clear();
        Construction->OpenDesign();
        Construction->SetPreviewsVisible(true);
    }
    else if (NewPhase == EAllThingsPhase::Simulation)
    {
        TArray<FSimulationBodySeed> Seeds;
        for (const FGravityBallDesign& Ball : Construction->GetSubmittedDesign())
        {
            Seeds.Add({ { Ball.Position, Ball.Velocity, Ball.Mass }, FVector(Ball.Radius * 2.0) });
        }
        if (SimulationSession->Start(Seeds, Construction->GetSphereMesh()))
        {
            Construction->SetPreviewsVisible(false);
        }
        else
        {
            ReportSimulationEnd(EAllThingsSimulationEnd::Failed);
        }
    }
    else if (NewPhase == EAllThingsPhase::Settlement)
    {
        SimulationSession->SetPaused(true);
        if (GetSimulationEnd() == EAllThingsSimulationEnd::Stopped)
        {
            RequestRetry();
        }
    }
}

bool AGravityBallGameMode::ToggleSimulationPause()
{
    const bool bPause = !SimulationSession->IsPaused();
    if (!SimulationSession->IsActive() || !SetSimulationClockPaused(bPause))
    {
        return false;
    }
    SimulationSession->SetPaused(bPause);
    return true;
}

bool AGravityBallGameMode::StopSimulation()
{
    if (!ReportSimulationEnd(EAllThingsSimulationEnd::Stopped))
    {
        return false;
    }
    SimulationSession->SetPaused(true);
    return true;
}
