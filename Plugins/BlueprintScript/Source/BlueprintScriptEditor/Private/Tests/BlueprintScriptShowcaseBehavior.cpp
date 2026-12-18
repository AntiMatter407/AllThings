#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/BlueprintScriptProbe.h"
#include "Components/SceneComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintScriptShowcaseBehavior, "BlueprintScript.ShowcaseBehavior",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBlueprintScriptShowcaseBehavior::RunTest(const FString&)
{
    UBlueprint* ParentBP = LoadObject<UBlueprint>(nullptr,
        TEXT("/Game/BlueprintScriptExamples/BP_ActorFeatureShowcase.BP_ActorFeatureShowcase"));
    UBlueprint* ChildBP = LoadObject<UBlueprint>(nullptr,
        TEXT("/Game/BlueprintScriptExamples/BP_ActorFeatureChild.BP_ActorFeatureChild"));
    if (!TestNotNull(TEXT("Parent Blueprint"), ParentBP) || !TestNotNull(TEXT("Child Blueprint"), ChildBP)) return false;
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    AActor* Parent = World->SpawnActor<AActor>(ParentBP->GeneratedClass);
    AActor* Child = World->SpawnActor<AActor>(ChildBP->GeneratedClass);
    if (!TestNotNull(TEXT("Parent instance"), Parent) || !TestNotNull(TEXT("Child instance"), Child)) return false;

    TestEqual(TEXT("Interface graph adds 8"), IBlueprintScriptProbe::Execute_ProbeInteract(Parent, 8), 8);
    TestEqual(TEXT("Interface graph subtracts 3"), IBlueprintScriptProbe::Execute_ProbeInteract(Parent, -3), 5);
    TestEqual(TEXT("Inherited interface graph calls parent"), IBlueprintScriptProbe::Execute_ProbeInteract(Child, 12), 12);
    Parent->ProcessEvent(Parent->FindFunction(TEXT("ReceiveBeginPlay")), nullptr);
    Child->ProcessEvent(Child->FindFunction(TEXT("ReceiveBeginPlay")), nullptr);
    TestEqual(TEXT("BeginPlay calls Reset on the parent"), IBlueprintScriptProbe::Execute_ProbeInteract(Parent, 0), 0);
    TestEqual(TEXT("Child Reset calls its parent and increments"), IBlueprintScriptProbe::Execute_ProbeInteract(Child, 0), 1);

    struct { int32 Steps; float SecondsPerStep; float ReturnValue; } Distance{12, 0.5f, 0};
    Parent->ProcessEvent(Parent->FindFunction(TEXT("DistanceForSteps")), &Distance);
    TestEqual(TEXT("Distance graph computes the clamped result"), Distance.ReturnValue, 800.0f);

    const FObjectPropertyBase* MeshProperty = FindFProperty<FObjectPropertyBase>(Parent->GetClass(), TEXT("Mesh"));
    USceneComponent* Mesh = MeshProperty ? Cast<USceneComponent>(MeshProperty->GetObjectPropertyValue_InContainer(Parent)) : nullptr;
    if (!TestNotNull(TEXT("Find generated mesh component"), Mesh)) return false;
    bool bHidden = true;
    Parent->ProcessEvent(Parent->FindFunction(TEXT("SetMeshHidden")), &bHidden);
    TestTrue(TEXT("Graph uses the mesh component"), Mesh->bHiddenInGame);
    return !HasAnyErrors();
}

#endif
