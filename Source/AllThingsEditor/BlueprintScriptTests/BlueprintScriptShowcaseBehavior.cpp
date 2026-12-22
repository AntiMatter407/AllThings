#if WITH_DEV_AUTOMATION_TESTS

#include "AllThings/BlueprintScriptTests/BlueprintScriptProbe.h"
#include "BlueprintScriptSubsystem.h"
#include "Engine/GameInstance.h"
#include "Interfaces/IPluginManager.h"
#include "Components/SceneComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/UnrealType.h"
#include "UObject/StructOnScope.h"
#include "UObject/Script.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintScriptDispatch, "BlueprintScript.P5.Dispatch",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBlueprintScriptDispatch::RunTest(const FString&)
{
    FEditorScriptExecutionGuard Guard;
    const FString Plugin = FPaths::ConvertRelativePathToFull(IPluginManager::Get().FindPlugin(TEXT("BlueprintScript"))->GetBaseDir());
    const FString Args = FString::Printf(TEXT("\"%s/Tools/TypeScript/compiler.cjs\" \"%s/Tests/BlueprintScript/P1/DispatchProbe.ts\""),*Plugin,*FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
    int32 Code = -1;
    FString Output, Error;
    if (!FPlatformProcess::ExecProcess(TEXT("node"),*Args,&Code,&Output,&Error) || Code)
    {
        AddError(Error);
        return false;
    }
    auto* Class = LoadClass<AActor>(nullptr,TEXT("/Game/BlueprintScriptExamples/BP_ActorFeatureShowcase.BP_ActorFeatureShowcase_C"));
    if (!TestNotNull(TEXT("Showcase class"),Class)) return false;
    UWorld* World = UWorld::CreateWorld(EWorldType::Game,false);
    auto* Runtime = NewObject<UBlueprintScriptSubsystem>(NewObject<UGameInstance>());
    ON_SCOPE_EXIT { Runtime->Deinitialize(); World->DestroyWorld(false); };
    if (!TestTrue(TEXT("Install compiled native override"),Runtime->BindCompiled(Class,Output.TrimStartAndEnd()/TEXT("DispatchProbe.bindings.json")))) return false;
    TestNull(TEXT("Local method stays private"),Class->FindFunctionByName(TEXT("next")));
    TestNotNull(TEXT("Script overrides graph event"),Class->FindFunctionByName(TEXT("ReceiveBeginPlay__puerts_mixin__")));
    auto* A = World->SpawnActor<AActor>(Class);
    auto* B = World->SpawnActor<AActor>(Class);
    if (!A || !B) return false;
    auto Tick = [](AActor* Actor)
    {
        float Delta = 2;
        Actor->ProcessEvent(Actor->FindFunctionChecked(TEXT("ReceiveTick")),&Delta);
        return IBlueprintScriptProbe::Execute_ProbeInteract(Actor,0);
    };
    A->ProcessEvent(A->FindFunctionChecked(TEXT("ReceiveBeginPlay")),nullptr);
    TestEqual(TEXT("Event and interface prefer script"),IBlueprintScriptProbe::Execute_ProbeInteract(A,5),115);
    struct { int32 Steps; int32 Result; } Params{2,0};
    A->ProcessEvent(A->FindFunctionChecked(TEXT("ReadRemaining")),&Params);
    TestEqual(TEXT("Function prefers script"),Params.Result,3);
    TestEqual(TEXT("Native event to script event and local method"),Tick(A),114);
    TestEqual(TEXT("One dispatch per call"),Tick(A),115);
    TestEqual(TEXT("Independent state"),Tick(B),113);

    // Release one class while another still owns the shared Puerts environment.
    UClass* Other = LoadClass<AActor>(nullptr, TEXT("/Game/BlueprintScriptTests/BP_AutoBinding.BP_AutoBinding_C"));
    if (!TestNotNull(TEXT("Second script class"), Other)) return false;
    for (int32 Pass = 0; Pass < 2; ++Pass)
    {
        auto* Peer = NewObject<UBlueprintScriptSubsystem>(NewObject<UGameInstance>());
        Peer->BindActorClass(Other);
        TestNotNull(TEXT("Peer mixin installed"), Other->FindFunctionByName(TEXT("ReceiveBeginPlay__puerts_mixin__")));
        auto* Instance = World->SpawnActor<AActor>(Other);
        if (Instance)
        {
            Instance->ProcessEvent(Instance->FindFunctionChecked(TEXT("ReceiveBeginPlay")), nullptr);
            TestFalse(TEXT("Peer TS method runs"), Instance->CanBeDamaged());
        }
        TestNotNull(TEXT("Peer instance"), Instance);
        Peer->Deinitialize();
        TestNull(TEXT("Peer mixin restored"), Other->FindFunctionByName(TEXT("ReceiveBeginPlay__puerts_mixin__")));
        TestEqual(TEXT("Original script state survives peer release"), Tick(B), 114 + Pass);
    }
    return !HasAnyErrors();
}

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

    UFunction* PreviewMovement = Parent->FindFunction(TEXT("PreviewMovement"));
    UFunction* PreviewSteps = Parent->FindFunction(TEXT("PreviewSteps"));
    UFunction* Clamp = Child->FindFunction(TEXT("ClampMovementSteps"));
    UFunction* CallProbe = Parent->FindFunction(TEXT("CallProbe"));
    if (!TestTrue(TEXT("Find Showcase graph examples"),PreviewMovement && PreviewSteps && Clamp && CallProbe)) return false;
    auto Preview = [&](int32 Mode, bool bMovementEnabled, bool bExpectedHidden)
    {
        MovementEnabled->SetPropertyValue_InContainer(Parent,bMovementEnabled);
        Parent->ProcessEvent(PreviewMovement,&Mode);
        TestEqual(TEXT("Switch and Select drive the custom visibility event"),bool(Mesh->bHiddenInGame),bExpectedHidden);
    };
    Preview(0,true,true);
    Preview(1,true,false);
    Preview(1,false,true);
    Preview(9,false,false);
    MovementEnabled->SetPropertyValue_InContainer(Parent,true);
    int32 StepCount = 3;
    Parent->ProcessEvent(PreviewSteps,&StepCount);
    TestEqual(TEXT("Sequence and inclusive loop update the count"),IBlueprintScriptProbe::Execute_ProbeInteract(Parent,0),3);
    TestTrue(TEXT("Loop Completed executes the visibility event"),Mesh->bHiddenInGame);
    FStructOnScope ClampParameters(Clamp);
    const auto* ClampSteps = FindFProperty<FIntProperty>(Clamp,TEXT("steps"));
    const auto* ClampResult = CastField<FIntProperty>(Clamp->GetReturnProperty());
    if (!TestTrue(TEXT("Find parent call signature"),ClampSteps && ClampResult)) return false;
    ClampSteps->SetPropertyValue_InContainer(ClampParameters.GetStructMemory(),99);
    Child->ProcessEvent(Clamp,ClampParameters.GetStructMemory());
    TestEqual(TEXT("Child calls the parent clamp graph"),ClampResult->GetPropertyValue_InContainer(ClampParameters.GetStructMemory()),8);
    FStructOnScope ProbeParameters(CallProbe);
    const auto* Target = FindFProperty<FInterfaceProperty>(CallProbe,TEXT("target"));
    const auto* Delta = FindFProperty<FIntProperty>(CallProbe,TEXT("delta"));
    const auto* ProbeResult = CastField<FIntProperty>(CallProbe->GetReturnProperty());
    if (!TestTrue(TEXT("Find interface instance call signature"),Target && Delta && ProbeResult)) return false;
    auto* Receiver = Target->ContainerPtrToValuePtr<FScriptInterface>(ProbeParameters.GetStructMemory());
    Receiver->SetObject(Child);
    Receiver->SetInterface(Child->GetInterfaceAddress(UBlueprintScriptProbe::StaticClass()));
    Delta->SetPropertyValue_InContainer(ProbeParameters.GetStructMemory(),4);
    Parent->ProcessEvent(CallProbe,ProbeParameters.GetStructMemory());
    TestEqual(TEXT("Typed receiver dispatches to the child interface"),ProbeResult->GetPropertyValue_InContainer(ProbeParameters.GetStructMemory()),5);
    const auto* MarkerProperty = FindFProperty<FObjectPropertyBase>(Parent->GetClass(), TEXT("Marker"));
    auto* Marker = MarkerProperty ? Cast<USceneComponent>(MarkerProperty->GetObjectPropertyValue_InContainer(Parent)) : nullptr;
    auto* Hide = Parent->FindFunction(TEXT("HidePreview"));
    auto* Show = Parent->FindFunction(TEXT("ShowPreview"));
    auto* Play = Parent->FindFunction(TEXT("PlaySamples"));
    auto* Clear = Parent->FindFunction(TEXT("ClearSteps"));
    auto* Remaining = Parent->FindFunction(TEXT("ReadRemaining"));
    if (!TestTrue(TEXT("Find shared event and loop examples"), Marker && Hide && Show && Play && Clear && Remaining)) return false;
    Parent->ProcessEvent(Show, nullptr);
    TestFalse(TEXT("Show restores the mesh"), Mesh->bHiddenInGame);
    Parent->ProcessEvent(Hide, nullptr);
    TestTrue(TEXT("One call targets the mesh and marker"), Mesh->bHiddenInGame && Marker->bHiddenInGame);
    Marker->SetHiddenInGame(false);
    MovementEnabled->SetPropertyValue_InContainer(Parent,false);
    Parent->ProcessEvent(Show, nullptr);
    TestTrue(TEXT("Disabled show shares the hide path"), Marker->bHiddenInGame);
    MovementEnabled->SetPropertyValue_InContainer(Parent,true);
    Parent->ProcessEvent(Play, nullptr);
    TestEqual(TEXT("ForEach processes all samples"), IBlueprintScriptProbe::Execute_ProbeInteract(Parent,0),5);
    Parent->ProcessEvent(Clear, nullptr);
    TestEqual(TEXT("While clears the count"), IBlueprintScriptProbe::Execute_ProbeInteract(Parent,0),0);
    FStructOnScope ReadArgs(Remaining);
    auto* ReadSteps = FindFProperty<FIntProperty>(Remaining,TEXT("steps"));
    auto* ReadResult = CastField<FIntProperty>(Remaining->GetReturnProperty());
    if (!TestTrue(TEXT("Find named result consumer"), ReadSteps && ReadResult)) return false;
    ReadSteps->SetPropertyValue_InContainer(ReadArgs.GetStructMemory(),3);
    Parent->ProcessEvent(Remaining,ReadArgs.GetStructMemory());
    TestEqual(TEXT("Read remaining from two outputs"), ReadResult->GetPropertyValue_InContainer(ReadArgs.GetStructMemory()),5);
    return !HasAnyErrors();
}

#endif
