#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/BlueprintScriptProbe.h"
#include "Components/SceneComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/UnrealType.h"
#include "UObject/StructOnScope.h"
#include "UObject/Script.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintScriptShowcaseBehavior, "BlueprintScript.ShowcaseBehavior",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBlueprintScriptShowcaseBehavior::RunTest(const FString&)
{
    // This test uses an editor-owned game world without initializing gameplay.
    FEditorScriptExecutionGuard AllowBlueprintExecution;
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

    auto* Distance = Parent->FindFunction(TEXT("DistanceForSteps"));
    if (!TestNotNull(TEXT("Find distance function"), Distance)) return false;
    auto* Steps = FindFProperty<FIntProperty>(Distance, TEXT("steps"));
    auto* Seconds = FindFProperty<FNumericProperty>(Distance, TEXT("secondsPerStep"));
    auto* Result = CastField<FNumericProperty>(Distance->GetReturnProperty());
    if (!TestNotNull(TEXT("Steps parameter"), Steps) ||
        !TestNotNull(TEXT("Seconds parameter"), Seconds) ||
        !TestNotNull(TEXT("Distance return parameter"), Result) ||
        !TestTrue(TEXT("Distance uses floating point pins"), Seconds->IsFloatingPoint() && Result->IsFloatingPoint()))
        return false;
    FStructOnScope Parameters(Distance);
    auto* Memory = Parameters.GetStructMemory();
    Steps->SetPropertyValue_InContainer(Memory, 12);
    Seconds->SetFloatingPointPropertyValue(Seconds->ContainerPtrToValuePtr<void>(Memory), 0.5);
    Parent->ProcessEvent(Distance, Memory);
    TestEqual(TEXT("Distance graph computes the clamped result"),
        Result->GetFloatingPointPropertyValue(Result->ContainerPtrToValuePtr<void>(Memory)), 800.0);
    auto* MovementEnabled = FindFProperty<FBoolProperty>(Parent->GetClass(), TEXT("bMovementEnabled"));
    if (!TestNotNull(TEXT("Find movement toggle"), MovementEnabled)) return false;
    MovementEnabled->SetPropertyValue_InContainer(Parent, false);
    Parent->ProcessEvent(Distance, Memory);
    TestEqual(TEXT("Disabled movement returns zero"),
        Result->GetFloatingPointPropertyValue(Result->ContainerPtrToValuePtr<void>(Memory)), 0.0);

    const FObjectPropertyBase* MeshProperty = FindFProperty<FObjectPropertyBase>(Parent->GetClass(), TEXT("Mesh"));
    USceneComponent* Mesh = MeshProperty ? Cast<USceneComponent>(MeshProperty->GetObjectPropertyValue_InContainer(Parent)) : nullptr;
    if (!TestNotNull(TEXT("Find generated mesh component"), Mesh)) return false;
    bool bHidden = true;
    Parent->ProcessEvent(Parent->FindFunction(TEXT("SetMeshHidden")), &bHidden);
    TestTrue(TEXT("Graph uses the mesh component"), Mesh->bHiddenInGame);
    bHidden = false;
    Parent->ProcessEvent(Parent->FindFunction(TEXT("SetMeshHidden")), &bHidden);
    TestFalse(TEXT("Graph restores mesh visibility"), Mesh->bHiddenInGame);
    return !HasAnyErrors();
}

#endif
