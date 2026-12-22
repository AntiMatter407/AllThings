#pragma once

#include "Engine/DataAsset.h"
#include "GameFramework/Actor.h"
#include "ScriptClassPolicyProbe.generated.h"

UCLASS(Blueprintable, meta = (BlueprintScript = "Disabled"))
class AScriptPolicyDisabled : public AActor
{
    GENERATED_BODY()
};

UCLASS()
class AScriptPolicyInherited : public AScriptPolicyDisabled
{
    GENERATED_BODY()
};

UCLASS(meta = (BlueprintScript = "Enabled"))
class AScriptPolicyEnabled : public AScriptPolicyInherited
{
    GENERATED_BODY()
};

UCLASS(Blueprintable, meta = (BlueprintScript = "Enabled"))
class UScriptPolicySpecialAsset : public UDataAsset
{
    GENERATED_BODY()
};
