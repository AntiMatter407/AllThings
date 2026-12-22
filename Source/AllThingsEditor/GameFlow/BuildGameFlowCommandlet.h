#pragma once

#include "Commandlets/Commandlet.h"
#include "BuildGameFlowCommandlet.generated.h"

UCLASS()
class UBuildGameFlowCommandlet : public UCommandlet
{
    GENERATED_BODY()

public:
    virtual int32 Main(const FString& Params) override;
};
