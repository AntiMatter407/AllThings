#pragma once

#include "Commandlets/Commandlet.h"
#include "BuildGravityBallLabCommandlet.generated.h"

UCLASS()
class UBuildGravityBallLabCommandlet : public UCommandlet
{
    GENERATED_BODY()

public:
    virtual int32 Main(const FString& Params) override;
};
