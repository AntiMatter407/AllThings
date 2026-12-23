#if WITH_DEV_AUTOMATION_TESTS
#include "Animation/AnimBlueprint.h"
#include "Animation/AnimSequence.h"
#include "Animation/BlendSpace.h"
#include "Animation/Skeleton.h"
#include "AnimationGraph.h"
#include "AnimationStateGraph.h"
#include "AnimationStateMachineGraph.h"
#include "AnimationTransitionGraph.h"
#include "AnimGraphNode_BlendListByBool.h"
#include "AnimGraphNode_BlendSpacePlayer.h"
#include "AnimGraphNode_Root.h"
#include "AnimGraphNode_SaveCachedPose.h"
#include "AnimGraphNode_SequencePlayer.h"
#include "AnimGraphNode_Slot.h"
#include "AnimGraphNode_StateMachine.h"
#include "AnimGraphNode_StateResult.h"
#include "AnimGraphNode_TransitionResult.h"
#include "AnimGraphNode_UseCachedPose.h"
#include "AnimStateEntryNode.h"
#include "AnimStateNode.h"
#include "AnimStateTransitionNode.h"
#include "Engine/SkeletalMesh.h"
#include "Factories/AnimBlueprintFactory.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "ScriptAnimation.h"
#include "UObject/SavePackage.h"

namespace
{
    constexpr TCHAR PackagePath[] = TEXT("/Game/BlueprintScriptExamples/ABP_AnimationShowcase");

    template<class T, class Setup>
    T* Place(UEdGraph& Graph, int32 X, int32 Y, Setup Configure)
    {
        FGraphNodeCreator<T> Creator(Graph);
        T* Node = Creator.CreateNode();
        Node->NodePosX = X;
        Node->NodePosY = Y;
        Configure(*Node);
        Creator.Finalize();
        return Node;
    }

    template<class T>
    T* Place(UEdGraph& Graph, int32 X, int32 Y)
    {
        return Place<T>(Graph, X, Y, [](T&) {});
    }

    UEdGraphPin* Output(UEdGraphNode& Node)
    {
        for (auto* Pin : Node.Pins)
            if (Pin->Direction == EGPD_Output) return Pin;
        return nullptr;
    }

    bool Link(UEdGraphPin* From, UEdGraphPin* To)
    {
        return From && To && To->GetOwningNode()->GetGraph()->GetSchema()->TryCreateConnection(From, To);
    }

    UEdGraphPin* PoseInput(UEdGraphNode& Node, int32 Index = 0)
    {
        for (auto* Pin : Node.Pins)
        {
            if (Pin->Direction == EGPD_Input && Pin->PinType.PinSubCategoryObject == FPoseLink::StaticStruct() && Index-- == 0)
                return Pin;
        }
        return nullptr;
    }

    bool BuildMachine(UEdGraph& Parent, UEdGraphPin* Result, FName Name, UAnimSequence& Idle,
        UAnimSequence& Walk, UBlendSpace& BlendSpace, bool Nested)
    {
        auto* Machine = Place<UAnimGraphNode_StateMachine>(Parent, -420, 0);
        auto* Graph = Machine->EditorStateMachineGraph.Get();
        if (!Graph || !Graph->Rename(*Name.ToString(), Machine)) return false;
        auto* A = Place<UAnimStateNode>(*Graph, 240, 0);
        auto* B = Place<UAnimStateNode>(*Graph, 560, 0);
        if (!A->BoundGraph->Rename(Nested ? TEXT("Walk") : TEXT("Idle"), A) ||
            !B->BoundGraph->Rename(Nested ? TEXT("SpeedBlend") : TEXT("Move"), B)) return false;
        auto* Entry = Graph->EntryNode.Get();
        if (!Entry || !Link(Entry->GetOutputPin(), A->GetInputPin())) return false;

        auto PoseResult = [](UAnimStateNode& State)
        {
            return PoseInput(*CastChecked<UAnimationStateGraph>(State.BoundGraph)->GetResultNode());
        };
        auto* Sequence = Place<UAnimGraphNode_SequencePlayer>(*A->BoundGraph, -320, 0,
            [&](auto& Node) { Node.Node.SetSequence(Nested ? &Walk : &Idle); });
        if (!Link(Output(*Sequence), PoseResult(*A))) return false;
        if (Nested)
        {
            auto* Player = Place<UAnimGraphNode_BlendSpacePlayer>(*B->BoundGraph, -320, 0,
                [&](auto& Node) { Node.SetAnimationAsset(&BlendSpace); });
            if (!Link(Output(*Player), PoseResult(*B))) return false;
        }
        else if (!BuildMachine(*B->BoundGraph, PoseResult(*B), TEXT("Gait"), Idle, Walk, BlendSpace, true))
            return false;

        auto Transition = [&](UAnimStateNode* From, UAnimStateNode* To, int32 Y, float Duration, bool Enabled)
        {
            auto* Node = Place<UAnimStateTransitionNode>(*Graph, 400, Y);
            Node->CreateConnections(From, To);
            Node->CrossfadeDuration = Duration;
            auto* Rule = CastChecked<UAnimationTransitionGraph>(Node->BoundGraph)->GetResultNode();
            auto* Pin = Rule->FindPin(TEXT("bCanEnterTransition"), EGPD_Input);
            if (!Pin) return false;
            Pin->DefaultValue = Enabled ? TEXT("true") : TEXT("false");
            return true;
        };
        if (!Link(Output(*Machine), Result)) return false;
        return Transition(A, B, -100, 0.2f, true) && Transition(B, A, 100, 0.15f, false);
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimationShowcaseTest, "BlueprintScript.P8.AnimationShowcase",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAnimationShowcaseTest::RunTest(const FString&)
{
    if (FParse::Param(FCommandLine::Get(), TEXT("ImportAnimationShowcase")))
    {
        FString Source;
        if (!TestTrue(TEXT("Read showcase TypeScript"), FFileHelper::LoadFileToString(Source,
            *(FPaths::ProjectDir() / TEXT("Scripts/BlueprintScriptExamples/ABP_AnimationShowcase_Script.ts"))))) return false;
        FText Problem;
        auto* Blueprint = BlueprintScript::BuildAnimationFromScript(Source, Problem);
        if (!TestNotNull(TEXT("Import and compile showcase: ") + Problem.ToString(), Blueprint)) return false;
        auto* Graph = BlueprintScript::FindMainAnimationGraph(*Blueprint);
        if (!TestNotNull(TEXT("Imported primary graph"), Graph)) return false;
        TestEqual(TEXT("Imported main graph node count"), Graph->Nodes.Num(), 7);
        TArray<UEdGraph*> Graphs;
        Blueprint->GetAllGraphs(Graphs);
        TestEqual(TEXT("Imported state machines"), Graphs.FilterByPredicate(
            [](const UEdGraph* Item) { return Item->IsA<UAnimationStateMachineGraph>(); }).Num(), 2);
        TestEqual(TEXT("Imported transition rules"), Graphs.FilterByPredicate(
            [](const UEdGraph* Item) { return Item->IsA<UAnimationTransitionGraph>(); }).Num(), 4);
        return true;
    }

    if (FParse::Param(FCommandLine::Get(), TEXT("VerifyAnimationShowcase")))
    {
        auto* Blueprint = LoadObject<UAnimBlueprint>(nullptr,
            TEXT("/Game/BlueprintScriptExamples/ABP_AnimationShowcase.ABP_AnimationShowcase"));
        if (!TestNotNull(TEXT("Reload saved animation showcase"), Blueprint)) return false;
        auto* Graph = BlueprintScript::FindMainAnimationGraph(*Blueprint);
        if (!TestNotNull(TEXT("Reload primary AnimGraph"), Graph)) return false;
        TestEqual(TEXT("Primary pose nodes including output"), Graph->Nodes.Num(), 7);
        TestEqual(TEXT("Primary state machine subgraph"), Graph->SubGraphs.Num(), 1);
        FText Problem;
        const bool Compiled = BlueprintScript::CompileAnimationBlueprint(*Blueprint, Problem);
        return TestTrue(FString::Printf(TEXT("Recompile reloaded showcase. %s"), *Problem.ToString()), Compiled);
    }

    const FString Base = TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/");
    auto Load = [&]<class T>(const TCHAR* Name)
    {
        return LoadObject<T>(nullptr, *(Base + Name + TEXT(".") + Name));
    };
    auto* Skeleton = Load.operator()<USkeleton>(TEXT("TutorialTPP_Skeleton"));
    auto* Mesh = Load.operator()<USkeletalMesh>(TEXT("TutorialTPP"));
    auto* Idle = Load.operator()<UAnimSequence>(TEXT("Tutorial_Idle"));
    auto* Walk = Load.operator()<UAnimSequence>(TEXT("Tutorial_Walk_Fwd"));
    auto* BlendSpace = Load.operator()<UBlendSpace>(TEXT("NewBlendSpace1D"));
    if (!TestTrue(TEXT("Engine tutorial skeleton, mesh and animations available"),
        Skeleton && Mesh && Idle && Walk && BlendSpace)) return false;

    const bool Save = FParse::Param(FCommandLine::Get(), TEXT("SaveAnimationShowcase"));
    if (Save && !TestFalse(TEXT("Refuse to overwrite an existing showcase"), FPackageName::DoesPackageExist(PackagePath)))
        return false;
    auto* Factory = NewObject<UAnimBlueprintFactory>();
    Factory->BlueprintType = BPTYPE_Normal;
    Factory->TargetSkeleton = Skeleton;
    Factory->PreviewSkeletalMesh = Mesh;
    UObject* Outer = Save ? CreatePackage(PackagePath) : GetTransientPackage();
    const FName Name = Save ? FName(TEXT("ABP_AnimationShowcase")) : MakeUniqueObjectName(Outer, UAnimBlueprint::StaticClass());
    auto* Blueprint = Cast<UAnimBlueprint>(Factory->FactoryCreateNew(UAnimBlueprint::StaticClass(), Outer, Name,
        Save ? RF_Public | RF_Standalone : RF_Transient, nullptr, GWarn));
    if (!TestNotNull(TEXT("Animation Blueprint"), Blueprint)) return false;
    auto* Graph = BlueprintScript::FindMainAnimationGraph(*Blueprint);
    if (!TestNotNull(TEXT("Primary AnimGraph"), Graph)) return false;
    const auto* RootEntry = Graph->Nodes.FindByPredicate([](const auto& Node) { return Node->template IsA<UAnimGraphNode_Root>(); });
    if (!RootEntry) return false;
    UEdGraphNode* Root = RootEntry->Get();
    Root->NodePosX = 840;

    auto* Cache = Place<UAnimGraphNode_SaveCachedPose>(*Graph, -380, 300,
        [](auto& Node) { Node.CacheName = TEXT("LocomotionPose"); });
    if (!TestTrue(TEXT("Nested state machines and transition graphs"),
        BuildMachine(*Graph, PoseInput(*Cache), TEXT("Locomotion"), *Idle, *Walk, *BlendSpace, false))) return false;
    auto Use = [&](int32 Y)
    {
        return Place<UAnimGraphNode_UseCachedPose>(*Graph, -340, Y,
            [&](auto& Node) { Node.SaveCachedPoseNode = Cache; });
    };
    auto* Direct = Use(-160);
    auto* Montage = Use(0);
    auto* Slot = Place<UAnimGraphNode_Slot>(*Graph, -30, 0);
    auto* Blend = Place<UAnimGraphNode_BlendListByBool>(*Graph, 400, 0);
    if (!TestTrue(TEXT("Cached pose fans out into direct and montage paths"),
        Link(Output(*Montage), PoseInput(*Slot)) && Link(Output(*Direct), PoseInput(*Blend, 0)) &&
        Link(Output(*Slot), PoseInput(*Blend, 1)) && Link(Output(*Blend), PoseInput(*Root)))) return false;

    FText Problem;
    if (!TestTrue(TEXT("Native compilation"), BlueprintScript::CompileAnimationBlueprint(*Blueprint, Problem)))
    {
        AddError(Problem.ToString());
        return false;
    }
    if (!Save) return true;
    const FString File = FPackageName::LongPackageNameToFilename(PackagePath, FPackageName::GetAssetPackageExtension());
    FSavePackageArgs Args;
    Args.TopLevelFlags = RF_Public | RF_Standalone;
    return TestTrue(TEXT("Save showcase asset"), UPackage::SavePackage(Blueprint->GetOutermost(), Blueprint, *File, Args));
}
#endif
