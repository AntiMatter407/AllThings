#pragma once

#include "AllThingsGameMode.h"
#include "NativeGameplayTags.h"
#include "StateTreeTaskBase.h"
#include "AllThingsGameFlowTask.generated.h"

ALLTHINGS_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(TAG_AllThings_StartSimulation);
ALLTHINGS_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(TAG_AllThings_EndSimulation);
ALLTHINGS_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(TAG_AllThings_Retry);

USTRUCT()
struct FAllThingsGameFlowTaskData
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, Category = Parameter)
    EAllThingsPhase Phase = EAllThingsPhase::None;
};

USTRUCT(meta = (DisplayName = "Enter Game Phase"))
struct ALLTHINGS_API FAllThingsGameFlowTask : public FStateTreeTaskCommonBase
{
    GENERATED_BODY()

    using FInstanceDataType = FAllThingsGameFlowTaskData;

    FAllThingsGameFlowTask() { bShouldCallTick = false; }
    virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
    virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context,
        const FStateTreeTransitionResult& Transition) const override;
};
