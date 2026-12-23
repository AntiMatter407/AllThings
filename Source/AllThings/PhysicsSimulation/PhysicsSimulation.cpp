#include "PhysicsSimulation.h"

namespace AllThings::PhysicsSimulation
{
    namespace
    {
        void Kick(TArrayView<FPhysicsBodyState> Bodies, double HalfStep)
        {
            for (int32 First = 0; First < Bodies.Num(); ++First)
            {
                for (int32 Second = First + 1; Second < Bodies.Num(); ++Second)
                {
                    FPhysicsBodyState& A = Bodies[First];
                    FPhysicsBodyState& B = Bodies[Second];
                    const FVector Offset = B.Position - A.Position;
                    const double DistanceSquared = Offset.SizeSquared();
                    if (DistanceSquared == 0.0)
                    {
                        // Coincident centers have no defined force direction.
                        continue;
                    }
                    const FVector KickPerKilogram = (Offset / FMath::Sqrt(DistanceSquared))
                        * (GravitationalConstant * HalfStep / DistanceSquared);
                    A.Velocity += KickPerKilogram * B.Mass;
                    B.Velocity -= KickPerKilogram * A.Mass;
                }
            }
        }
    }

    void Advance(TArrayView<FPhysicsBodyState> Bodies, double DeltaSeconds)
    {
        // Velocity Verlet in kick-drift-kick form.
        const double HalfStep = DeltaSeconds * 0.5;
        Kick(Bodies, HalfStep);
        for (FPhysicsBodyState& Body : Bodies)
        {
            Body.Position += Body.Velocity * DeltaSeconds;
        }
        Kick(Bodies, HalfStep);
    }
}
