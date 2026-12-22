#pragma once

#include "CoreMinimal.h"
#include "BlueprintScriptHost.generated.h"

// Puerts exposes these delegates to the single CommonJS entry module through argv.
DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(FInstallScript, UClass*, Target, const FString&, Module,
    const TArray<FString>&, Methods, int32, Depth);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FReleaseScript, UClass*, Target, const FString&, Module);

UCLASS(Transient)
class UBlueprintScriptHost final : public UObject
{
    GENERATED_BODY()

public:
    UPROPERTY()
    FInstallScript Install;

    UPROPERTY()
    FReleaseScript Release;
};
