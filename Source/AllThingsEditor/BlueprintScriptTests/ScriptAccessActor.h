#pragma once

#include "GameFramework/Actor.h"
#include "ScriptAccessActor.generated.h"

UCLASS(NotPlaceable, Transient)
class AScriptAccessActor : public AActor
{
    GENERATED_BODY()
public:
    UPROPERTY(EditInstanceOnly, Category="Test")
    int32 InstanceValue = 0;

    UPROPERTY(EditDefaultsOnly, Category="Test")
    int32 TemplateValue = 0;
};
