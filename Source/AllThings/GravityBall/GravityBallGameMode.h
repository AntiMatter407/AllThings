#pragma once

#include "AllThings/GameFlow/AllThingsGameMode.h"
#include "GravityBallGameMode.generated.h"

class UGravityBallConstruction;

UCLASS()
class ALLTHINGS_API AGravityBallGameMode : public AAllThingsGameMode
{
    GENERATED_BODY()

public:
    AGravityBallGameMode();
    UGravityBallConstruction* GetConstruction() const { return Construction; }

protected:
    virtual bool PrepareSimulation() override;
    virtual void OnPhaseEntered(EAllThingsPhase NewPhase) override;

private:
    UPROPERTY(VisibleAnywhere, Category = "Gravity Ball")
    TObjectPtr<UGravityBallConstruction> Construction;
};
