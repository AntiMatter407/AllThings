#pragma once

#include "ScriptValues.h"
#include "Engine/EngineTypes.h"

struct FBodyInstance;

namespace BlueprintScript
{
    struct FScriptCollisionDefaults
    {
        FName Profile;
        ECollisionEnabled::Type Enabled;
        ECollisionChannel ObjectType;
        FCollisionResponseContainer Responses;

        explicit FScriptCollisionDefaults(const FBodyInstance& Body);
        bool operator==(const FScriptCollisionDefaults& Other) const;
        Values::Json Encode() const;
        bool Parse(const Values::Json& Input);
        void Apply(FBodyInstance& Body) const;
    };
}
