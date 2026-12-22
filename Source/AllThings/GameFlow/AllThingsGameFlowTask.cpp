#include "AllThingsGameFlowTask.h"

#include "StateTreeExecutionContext.h"

UE_DEFINE_GAMEPLAY_TAG(TAG_AllThings_StartSimulation, "AllThings.Flow.StartSimulation");
UE_DEFINE_GAMEPLAY_TAG(TAG_AllThings_EndSimulation, "AllThings.Flow.EndSimulation");
UE_DEFINE_GAMEPLAY_TAG(TAG_AllThings_Retry, "AllThings.Flow.Retry");

EStateTreeRunStatus FAllThingsGameFlowTask::EnterState(FStateTreeExecutionContext& Context,
    const FStateTreeTransitionResult& Transition) const
{
    UObject* Owner = Context.GetOwner();
    AAllThingsGameMode* GameMode = Cast<AAllThingsGameMode>(Owner);
    const EAllThingsPhase Phase = Context.GetInstanceData(*this).Phase;
    if (!GameMode || Phase == EAllThingsPhase::None)
    {
        return EStateTreeRunStatus::Failed;
    }
    GameMode->EnterPhase(Phase);
    return EStateTreeRunStatus::Running;
}
