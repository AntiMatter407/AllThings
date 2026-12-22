#include "GravityBallGameMode.h"

#include "GravityBallConstruction.h"
#include "GravityBallPlayerController.h"

AGravityBallGameMode::AGravityBallGameMode()
{
    PlayerControllerClass = AGravityBallPlayerController::StaticClass();
    DefaultPawnClass = nullptr;
    Construction = CreateDefaultSubobject<UGravityBallConstruction>(TEXT("GravityBallConstruction"));
}

bool AGravityBallGameMode::PrepareSimulation()
{
    return Construction->Submit();
}

void AGravityBallGameMode::OnPhaseEntered(EAllThingsPhase NewPhase)
{
    if (NewPhase == EAllThingsPhase::Construction)
    {
        Construction->OpenDesign();
    }
}
