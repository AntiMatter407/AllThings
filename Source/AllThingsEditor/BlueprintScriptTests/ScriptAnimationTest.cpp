#if WITH_DEV_AUTOMATION_TESTS

#include "ScriptAnimation.h"

#include "ActorScript.h"
#include "Animation/AnimBlueprint.h"
#include "Animation/AnimBlueprintGeneratedClass.h"
#include "Animation/Skeleton.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScriptAnimationTest, "BlueprintScript.P8.AnimationFactory",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FScriptAnimationTest::RunTest(const FString&)
{
    using namespace BlueprintScript;
    auto* Skeleton = NewObject<USkeleton>();
    FText Problem;
    auto* Blueprint = CreateScratchAnimationBlueprint(*Skeleton, Problem);
    if (!TestNotNull(FString::Printf(TEXT("Native factory and compile. %s"), *Problem.ToString()), Blueprint))
        return false;

    TestNotNull(TEXT("Primary AnimGraph"), FindMainAnimationGraph(*Blueprint));
    TestTrue(TEXT("Generated class uses the selected skeleton"),
        Blueprint->GetAnimBlueprintGeneratedClass()->GetTargetSkeleton() == Skeleton);
    TestTrue(TEXT("Scratch asset uses the transient package"), Blueprint->GetOutermost() == GetTransientPackage());
    TestFalse(TEXT("Animation assets stay out of generic Blueprint conversion"), IsSupportedBlueprint(*Blueprint));
    Blueprint->TargetSkeleton = nullptr;
    TestFalse(TEXT("Missing skeleton is rejected"), CompileAnimationBlueprint(*Blueprint, Problem));
    TestFalse(TEXT("Rejection supplies diagnostic"), Problem.IsEmpty());
    return true;
}

#endif
