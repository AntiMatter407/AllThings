#pragma once

#include "CoreMinimal.h"

struct FPhysicsBodyState
{
    // The solver uses SI units.
    FVector Position = FVector::ZeroVector;
    FVector Velocity = FVector::ZeroVector;
    double Mass = 1.0;
};

namespace AllThings::PhysicsSimulation
{
    inline constexpr double GravitationalConstant = 6.67430e-11;
    inline constexpr double StepSeconds = 1.0 / 240.0;

    ALLTHINGS_API void Advance(TArrayView<FPhysicsBodyState> Bodies, double DeltaSeconds);
}
