#if WITH_DEV_AUTOMATION_TESTS

#include "AllThings/PhysicsSimulation/PhysicsSimulation.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNewtonianGravityTest, "AllThings.Physics.NewtonianTwoBodyOrbit",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNewtonianGravityTest::RunTest(const FString& Parameters)
{
    using namespace AllThings::PhysicsSimulation;

    constexpr double FirstMass = 1.0e11;
    constexpr double SecondMass = 2.0e11;
    constexpr double TotalMass = FirstMass + SecondMass;
    constexpr double Separation = 2.0;
    const double Omega = FMath::Sqrt(GravitationalConstant * TotalMass / FMath::Cube(Separation));
    const double Period = 2.0 * UE_DOUBLE_PI / Omega;
    const double FirstX = -Separation * SecondMass / TotalMass;
    const double SecondX = Separation * FirstMass / TotalMass;
    FPhysicsBodyState Bodies[] = {
        { FVector(FirstX, 0.0, 0.0), FVector(0.0, Omega * FirstX, 0.0), FirstMass },
        { FVector(SecondX, 0.0, 0.0), FVector(0.0, Omega * SecondX, 0.0), SecondMass }
    };
    const auto Momentum = [&] { return Bodies[0].Velocity * FirstMass + Bodies[1].Velocity * SecondMass; };
    const auto AngularMomentum = [&]
    {
        return FirstMass * FVector::CrossProduct(Bodies[0].Position, Bodies[0].Velocity)
            + SecondMass * FVector::CrossProduct(Bodies[1].Position, Bodies[1].Velocity);
    };
    const auto Energy = [&]
    {
        return 0.5 * (FirstMass * Bodies[0].Velocity.SizeSquared() + SecondMass * Bodies[1].Velocity.SizeSquared())
            - GravitationalConstant * FirstMass * SecondMass / FVector::Distance(Bodies[0].Position, Bodies[1].Position);
    };

    const FVector InitialMomentum = Momentum();
    const FVector InitialAngularMomentum = AngularMomentum();
    const double InitialEnergy = Energy();
    const double MomentumScale = FirstMass * Bodies[0].Velocity.Size();
    const FVector InitialRelative = Bodies[1].Position - Bodies[0].Position;
    double MaxSeparationError = 0.0;
    double MaxMomentumError = 0.0;
    double MaxAngularMomentumError = 0.0;
    double MaxEnergyError = 0.0;
    constexpr int32 OrbitCount = 10;
    const int32 Steps = FMath::RoundToInt(OrbitCount * Period / StepSeconds);
    for (int32 Index = 0; Index < Steps; ++Index)
    {
        Advance(Bodies, StepSeconds);
        MaxSeparationError = FMath::Max(MaxSeparationError,
            FMath::Abs(FVector::Distance(Bodies[0].Position, Bodies[1].Position) - Separation) / Separation);
        MaxMomentumError = FMath::Max(MaxMomentumError, (Momentum() - InitialMomentum).Size() / MomentumScale);
        MaxAngularMomentumError = FMath::Max(MaxAngularMomentumError,
            (AngularMomentum() - InitialAngularMomentum).Size() / InitialAngularMomentum.Size());
        MaxEnergyError = FMath::Max(MaxEnergyError, FMath::Abs(Energy() - InitialEnergy) / FMath::Abs(InitialEnergy));
    }
    const double ClosureError = (Bodies[1].Position - Bodies[0].Position - InitialRelative).Size();
    AddInfo(FString::Printf(TEXT("%d orbits, period %.6f s, %d steps, closure %.6g m, max relative separation %.6g, momentum %.6g, angular momentum %.6g, energy %.6g"),
        OrbitCount, Period, Steps, ClosureError, MaxSeparationError, MaxMomentumError, MaxAngularMomentumError, MaxEnergyError));
    TestTrue(TEXT("Relative position returns near the starting point after ten periods"), ClosureError < 0.02);
    TestTrue(TEXT("Circular orbit separation remains stable"), MaxSeparationError < 0.0001);
    TestTrue(TEXT("Linear momentum is conserved"), MaxMomentumError < 1.0e-10);
    TestTrue(TEXT("Angular momentum is conserved"), MaxAngularMomentumError < 1.0e-10);
    TestTrue(TEXT("Energy stays within tolerance"), MaxEnergyError < 1.0e-6);
    return !HasAnyErrors();
}

#endif
