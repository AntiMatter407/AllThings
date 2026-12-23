#pragma once

#include "GameFramework/GameModeBase.h"
#include "AllThingsGameMode.generated.h"

class UStateTree;
class UStateTreeComponent;
struct FAllThingsGameFlowTask;

UENUM(BlueprintType)
enum class EAllThingsPhase : uint8
{
    None,
    Construction,
    Simulation,
    Settlement
};

UENUM(BlueprintType)
enum class EAllThingsSimulationEnd : uint8
{
    None,
    GoalReached,
    TimeLimit,
    Failed,
    Stopped
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FAllThingsPhaseChanged, EAllThingsPhase, Phase);

UCLASS()
class ALLTHINGS_API AAllThingsGameMode : public AGameModeBase
{
    GENERATED_BODY()

public:
    AAllThingsGameMode();
    virtual void StartPlay() override;

    UFUNCTION(BlueprintCallable, Category = "Game Flow")
    bool RequestSimulation();

    // The simulation or goal evaluator reports a terminal outcome.
    UFUNCTION(BlueprintCallable, Category = "Game Flow")
    bool ReportSimulationEnd(EAllThingsSimulationEnd Reason);

    UFUNCTION(BlueprintCallable, Category = "Game Flow")
    bool RequestRetry();

    UFUNCTION(BlueprintPure, Category = "Game Flow")
    EAllThingsPhase GetPhase() const { return Phase; }

    UFUNCTION(BlueprintPure, Category = "Game Flow")
    EAllThingsSimulationEnd GetSimulationEnd() const { return SimulationEnd; }

    UPROPERTY(BlueprintAssignable, Category = "Game Flow")
    FAllThingsPhaseChanged OnPhaseChanged;

protected:
    bool SetSimulationClockPaused(bool bPaused);
    virtual bool PrepareSimulation() { return true; }
    virtual void OnPhaseEntered(EAllThingsPhase NewPhase) {}

private:
    friend struct FAllThingsGameFlowTask;
    friend class FGravityBallConstructionTest;

    void EnterPhase(EAllThingsPhase NewPhase);
    void HandleSimulationTimeout();

    UPROPERTY(VisibleAnywhere, Category = "Game Flow")
    TObjectPtr<UStateTreeComponent> FlowComponent;

    UPROPERTY(EditDefaultsOnly, Category = "Game Flow")
    TSoftObjectPtr<UStateTree> FlowAsset;

    UPROPERTY(EditDefaultsOnly, Category = "Game Flow", meta = (ClampMin = "0.01", Units = "s"))
    float SimulationTimeLimit = 30.0f;

    EAllThingsPhase Phase = EAllThingsPhase::None;
    EAllThingsSimulationEnd SimulationEnd = EAllThingsSimulationEnd::None;
    bool bTransitionRequested = false;
    FTimerHandle SimulationTimer;
};
