#pragma once

#include "Commandlets/Commandlet.h"
#include "ApplyBlueprintScriptCommandlet.generated.h"

UCLASS()
class UApplyBlueprintScriptCommandlet : public UCommandlet
{
    GENERATED_BODY()
public:
    virtual int32 Main(const FString& Params) override;
};
