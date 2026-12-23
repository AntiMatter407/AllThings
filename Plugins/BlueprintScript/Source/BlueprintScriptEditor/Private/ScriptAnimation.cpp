#include "ScriptAnimation.h"

#include "Animation/AnimBlueprint.h"
#include "Animation/AnimBlueprintGeneratedClass.h"
#include "Animation/AnimInstance.h"
#include "Animation/Skeleton.h"
#include "AnimGraphNode_StateResult.h"
#include "AnimGraphNode_TransitionResult.h"
#include "Animation/AnimSequence.h"
#include "Animation/BlendSpace.h"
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
#include "AnimGraphNode_UseCachedPose.h"
#include "AnimGraphNode_Base.h"
#include "AnimStateNode.h"
#include "AnimStateEntryNode.h"
#include "AnimStateTransitionNode.h"
#include "EdGraphSchema_K2.h"
#include "Factories/AnimBlueprintFactory.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"
#include "Logging/TokenizedMessage.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
    FString Quote(const FString& Value)
    {
        return FString::Printf(TEXT("\"%s\""), *Value.ReplaceCharWithEscapedChar());
    }
    struct FAnimationBuildContext
    {
        UAnimBlueprint& Blueprint;
        FText& Problem;

        template<class T>
        T* Place(UEdGraph& Graph, int32 X, int32 Y)
        {
            FGraphNodeCreator<T> Creator(Graph);
            T* Node = Creator.CreateNode();
            Node->NodePosX = X;
            Node->NodePosY = Y;
            Creator.Finalize();
            return Node;
        }

        bool ReadObject(const FString& Path, UClass* Type, UObject*& Result)
        {
            Result = StaticLoadObject(Type, nullptr, *Path);
            const auto* Animation = Cast<UAnimationAsset>(Result);
            if (Animation && Animation->GetSkeleton() &&
                Blueprint.TargetSkeleton->IsCompatibleForEditor(Animation->GetSkeleton())) return true;
            Problem = FText::FromString(TEXT("Missing or invalid animation asset: ") + Path);
            return false;
        }

        UEdGraphPin* Output(UEdGraphNode& Node)
        {
            for (UEdGraphPin* Pin : Node.Pins)
                if (Pin->Direction == EGPD_Output) return Pin;
            return nullptr;
        }

        UEdGraphPin* PoseInput(UEdGraphNode& Node, int32 Index = 0)
        {
            for (UEdGraphPin* Pin : Node.Pins)
            {
                if (Pin->Direction == EGPD_Input &&
                    Pin->PinType.PinSubCategoryObject == FPoseLink::StaticStruct() && Index-- == 0)
                    return Pin;
            }
            return nullptr;
        }

        bool Connect(UEdGraphPin* From, UEdGraphPin* To)
        {
            if (From && To && To->GetOwningNode()->GetGraph()->GetSchema()->TryCreateConnection(From, To))
                return true;
            Problem = NSLOCTEXT("BlueprintScript", "AnimationPinConnectionFailed", "Animation graph pin connection failed.");
            return false;
        }

        UAnimGraphNode_StateMachine* BuildMachine(UEdGraph& Parent, int32 X, int32 Y, const FJsonObject& Model)
        {
            const TArray<TSharedPtr<FJsonValue>>* States = nullptr;
            const TArray<TSharedPtr<FJsonValue>>* Transitions = nullptr;
            FString Name;
            int32 Entry = INDEX_NONE;
            if (!Model.TryGetStringField(TEXT("name"), Name) ||
                !Model.TryGetNumberField(TEXT("entry"), Entry) ||
                !Model.TryGetArrayField(TEXT("states"), States) ||
                !Model.TryGetArrayField(TEXT("transitions"), Transitions) ||
                States->IsEmpty() || Entry < 0 || Entry >= States->Num())
                return nullptr;

            auto* Machine = Place<UAnimGraphNode_StateMachine>(Parent, X, Y);
            UAnimationStateMachineGraph* MachineGraph = Machine->EditorStateMachineGraph.Get();
            if (!MachineGraph || !MachineGraph->Rename(*Name, Machine)) return nullptr;
            TArray<UAnimStateNode*> StateNodes;
            for (int32 Index = 0; Index < States->Num(); ++Index)
            {
                FString StateName;
                const TSharedPtr<FJsonObject>* State = nullptr;
                if (!(*States)[Index]->TryGetObject(State) || !(*State)->TryGetStringField(TEXT("name"), StateName))
                    return nullptr;
                auto* StateNode = Place<UAnimStateNode>(*MachineGraph, 180 + Index * 320, (Index % 2) * 180);
                if (!StateNode->BoundGraph || !StateNode->BoundGraph->Rename(*StateName, StateNode)) return nullptr;
                const TSharedPtr<FJsonObject>* StateGraph = nullptr;
                if (!(*State)->TryGetObjectField(TEXT("graph"), StateGraph) ||
                    !BuildGraph(*StateNode->BoundGraph, **StateGraph, true)) return nullptr;
                StateNodes.Add(StateNode);
            }
            if (!MachineGraph->EntryNode ||
                !Connect(MachineGraph->EntryNode->GetOutputPin(), StateNodes[Entry]->GetInputPin())) return nullptr;
            for (int32 Index = 0; Index < Transitions->Num(); ++Index)
            {
                const auto Value = (*Transitions)[Index]->AsObject();
                int32 From = INDEX_NONE, To = INDEX_NONE;
                double Duration = 0;
                bool Enabled = false;
                if (!Value || !Value->TryGetNumberField(TEXT("from"), From) ||
                    !Value->TryGetNumberField(TEXT("to"), To) ||
                    From < 0 || To < 0 || From >= StateNodes.Num() || To >= StateNodes.Num() ||
                    !Value->TryGetNumberField(TEXT("duration"), Duration) || Duration < 0 ||
                    !Value->TryGetBoolField(TEXT("enabled"), Enabled)) return nullptr;
                auto* Transition = Place<UAnimStateTransitionNode>(*MachineGraph, 360, Index * 160);
                Transition->CreateConnections(StateNodes[From], StateNodes[To]);
                Transition->CrossfadeDuration = static_cast<float>(Duration);
                auto* Rule = Cast<UAnimationTransitionGraph>(Transition->BoundGraph.Get());
                auto* Result = Rule ? Rule->GetResultNode() : nullptr;
                auto* Pin = Result ? Result->FindPin(TEXT("bCanEnterTransition"), EGPD_Input) : nullptr;
                if (!Pin) return nullptr;
                Pin->DefaultValue = Enabled ? TEXT("true") : TEXT("false");
            }
            return Machine;
        }

        bool BuildGraph(UEdGraph& Graph, const FJsonObject& Model, bool StateGraph)
        {
            const TArray<TSharedPtr<FJsonValue>>* Nodes = nullptr;
            int32 OutputIndex = INDEX_NONE;
            if (!Model.TryGetArrayField(TEXT("nodes"), Nodes) ||
                !Model.TryGetNumberField(TEXT("output"), OutputIndex) ||
                OutputIndex < 0 || OutputIndex >= Nodes->Num()) return false;
            TArray<UEdGraphNode*> Built;
            for (int32 Index = 0; Index < Nodes->Num(); ++Index)
            {
                const TSharedPtr<FJsonObject> Node = (*Nodes)[Index]->AsObject();
                FString Kind;
                if (!Node || !Node->TryGetStringField(TEXT("kind"), Kind)) return false;
                const int32 X = -500 + (Index % 4) * 260;
                const int32 Y = (Index / 4) * 180;
                UEdGraphNode* Created = nullptr;
                if (Kind == TEXT("sequence"))
                {
                    FString Path;
                    UObject* Asset = nullptr;
                    if (!Node->TryGetStringField(TEXT("asset"), Path) || !ReadObject(Path, UAnimSequenceBase::StaticClass(), Asset))
                        return false;
                    auto* Sequence = Place<UAnimGraphNode_SequencePlayer>(Graph, X, Y);
                    Sequence->Node.SetSequence(CastChecked<UAnimSequenceBase>(Asset));
                    Created = Sequence;
                }
                else if (Kind == TEXT("blendSpace"))
                {
                    FString Path;
                    double Value = 0;
                    UObject* Asset = nullptr;
                    if (!Node->TryGetStringField(TEXT("asset"), Path) || !Node->TryGetNumberField(TEXT("x"), Value) ||
                        !ReadObject(Path, UBlendSpace::StaticClass(), Asset)) return false;
                    auto* Blend = Place<UAnimGraphNode_BlendSpacePlayer>(Graph, X, Y);
                    Blend->SetAnimationAsset(CastChecked<UBlendSpace>(Asset));
                    auto* Pin = Blend->FindPin(TEXT("X"), EGPD_Input);
                    if (!Pin || !FMath::IsFinite(static_cast<float>(Value))) return false;
                    Pin->DefaultValue = FString::SanitizeFloat(Value);
                    Created = Blend;
                }
                else if (Kind == TEXT("machine"))
                {
                    Created = BuildMachine(Graph, X, Y, *Node);
                    if (!Created) return false;
                }
                else if (Kind == TEXT("save"))
                {
                    FString Name;
                    if (!Node->TryGetStringField(TEXT("name"), Name)) return false;
                    auto* Cache = Place<UAnimGraphNode_SaveCachedPose>(Graph, X, Y);
                    Cache->CacheName = Name;
                    Created = Cache;
                    int32 Source = INDEX_NONE;
                    if (!Node->TryGetNumberField(TEXT("source"), Source)) return false;
                    if (!Built.IsValidIndex(Source) || !Connect(Output(*Built[Source]), PoseInput(*Cache))) return false;
                }
                else if (Kind == TEXT("use"))
                {
                    auto* Use = Place<UAnimGraphNode_UseCachedPose>(Graph, X, Y);
                    Created = Use;
                    int32 Cache = INDEX_NONE;
                    if (!Node->TryGetNumberField(TEXT("cache"), Cache)) return false;
                    if (!Built.IsValidIndex(Cache)) return false;
                    auto* Saved = Cast<UAnimGraphNode_SaveCachedPose>(Built[Cache]);
                    if (!Saved) return false;
                    Use->SaveCachedPoseNode = Saved;
                }
                else if (Kind == TEXT("slot"))
                {
                    FString Name;
                    int32 Source = INDEX_NONE;
                    if (!Node->TryGetStringField(TEXT("name"), Name) || !Node->TryGetNumberField(TEXT("source"), Source) ||
                        !Built.IsValidIndex(Source)) return false;
                    auto* Slot = Place<UAnimGraphNode_Slot>(Graph, X, Y);
                    Slot->Node.SlotName = FName(*Name);
                    if (!Connect(Output(*Built[Source]), PoseInput(*Slot))) return false;
                    Created = Slot;
                }
                else if (Kind == TEXT("bool"))
                {
                    bool Active = false;
                    int32 True = INDEX_NONE, False = INDEX_NONE;
                    if (!Node->TryGetBoolField(TEXT("active"), Active) ||
                        !Node->TryGetNumberField(TEXT("whenTrue"), True) ||
                        !Node->TryGetNumberField(TEXT("whenFalse"), False) ||
                        !Built.IsValidIndex(True) || !Built.IsValidIndex(False)) return false;
                    auto* Blend = Place<UAnimGraphNode_BlendListByBool>(Graph, X, Y);
                    auto* Pin = Blend->FindPin(TEXT("bActiveValue"), EGPD_Input);
                    if (!Pin) return false;
                    Pin->DefaultValue = Active ? TEXT("true") : TEXT("false");
                    if (!Connect(Output(*Built[True]), PoseInput(*Blend, 0)) ||
                        !Connect(Output(*Built[False]), PoseInput(*Blend, 1))) return false;
                    Created = Blend;
                }
                else return false;
                Built.Add(Created);
            }
            UEdGraphNode* Result = nullptr;
            for (UEdGraphNode* Node : Graph.Nodes)
            {
                if (StateGraph ? Node->IsA<UAnimGraphNode_StateResult>() : Node->IsA<UAnimGraphNode_Root>())
                {
                    Result = Node;
                    break;
                }
            }
            return Result && Connect(Output(*Built[OutputIndex]), PoseInput(*Result));
        }
    };
}

namespace BlueprintScript
{
    bool ParseAnimationGraph(const FString& Source, TSharedPtr<FJsonObject>& Result, FText& Problem)
    {
        const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("BlueprintScript"));
        const FString Tool = Plugin ? Plugin->GetBaseDir() / TEXT("Tools/TypeScript/animation-graphs.cjs") : FString();
        if (Tool.IsEmpty() || !FPaths::FileExists(Tool))
        {
            Problem = NSLOCTEXT("BlueprintScript", "AnimationParserMissing", "Animation TypeScript parser is missing.");
            return false;
        }
        const FString Directory = FPaths::ProjectIntermediateDir() / TEXT("BlueprintScript/Animation");
        IFileManager::Get().MakeDirectory(*Directory, true);
        const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
        const FString Input = Directory / (Id + TEXT(".ts"));
        ON_SCOPE_EXIT { IFileManager::Get().Delete(*Input); };
        if (!FFileHelper::SaveStringToFile(Source, *Input, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
        {
            Problem = NSLOCTEXT("BlueprintScript", "AnimationSourceWriteFailed", "Cannot stage animation script for parsing.");
            return false;
        }
        int32 Code = -1;
        FString Json, Error;
        const FString Args = FString::Printf(TEXT("\"%s\" \"%s\""), *Tool, *Input);
        if (!FPlatformProcess::ExecProcess(TEXT("node"), *Args, &Code, &Json, &Error) || Code != 0)
        {
            Problem = FText::FromString(Error.IsEmpty() ? TEXT("Animation TypeScript parsing failed.") : Error);
            return false;
        }
        if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Result) && Result.IsValid())
            return true;
        Problem = NSLOCTEXT("BlueprintScript", "AnimationParserNoOutput", "Animation TypeScript parser did not produce graph JSON.");
        return false;
    }

    bool IsSupportedAnimationBlueprint(const UBlueprint& Blueprint)
    {
        const auto* Animation = Cast<UAnimBlueprint>(&Blueprint);
        return Animation && Animation->GetClass() == UAnimBlueprint::StaticClass() &&
            Animation->BlueprintType == BPTYPE_Normal && !Animation->bIsTemplate &&
            Animation->TargetSkeleton && Animation->ParentClass &&
            Animation->ParentClass->IsChildOf(UAnimInstance::StaticClass());
    }

    UAnimationGraph* FindMainAnimationGraph(const UAnimBlueprint& Blueprint)
    {
        UAnimationGraph* MainGraph = nullptr;
        for (UEdGraph* Graph : Blueprint.FunctionGraphs)
        {
            if (Graph && Graph->GetFName() == UEdGraphSchema_K2::GN_AnimGraph && Graph->GetOuter() == &Blueprint)
            {
                if (MainGraph) return nullptr;
                MainGraph = Cast<UAnimationGraph>(Graph);
            }
        }
        return MainGraph;
    }

    bool CompileAnimationBlueprint(UAnimBlueprint& Blueprint, FText& Problem)
    {
        Problem = FText::GetEmpty();
        if (!IsSupportedAnimationBlueprint(Blueprint) ||
            (!FindMainAnimationGraph(Blueprint) && !UAnimBlueprint::FindRootAnimBlueprint(&Blueprint)))
        {
            Problem = NSLOCTEXT("BlueprintScript", "UnsupportedAnimationBlueprint",
                "Expected a non-template Animation Blueprint with a skeleton, AnimInstance parent and primary AnimGraph.");
            return false;
        }

        FCompilerResultsLog Results;
        FKismetEditorUtilities::CompileBlueprint(&Blueprint, EBlueprintCompileOptions::SkipSave, &Results);
        const auto* Generated = Blueprint.GetAnimBlueprintGeneratedClass();
        if (Results.NumErrors == 0 &&
            (Blueprint.Status == BS_UpToDate || Blueprint.Status == BS_UpToDateWithWarnings) &&
            Generated && Generated->GetTargetSkeleton() == Blueprint.TargetSkeleton)
            return true;

        FString Message = TEXT("Native Animation Blueprint compilation failed.");
        for (const auto& Entry : Results.Messages)
        {
            if (Entry->GetSeverity() == EMessageSeverity::Error)
                Message += TEXT("\n") + Entry->ToText().ToString();
        }
        Problem = FText::FromString(Message);
        return false;
    }

    static UAnimBlueprint* CreateAnimationBlueprint(USkeleton& Skeleton, UClass& Parent,
        UPackage& Package, FName Name, FText& Problem)
    {
        auto* Factory = NewObject<UAnimBlueprintFactory>();
        Factory->BlueprintType = BPTYPE_Normal;
        Factory->ParentClass = &Parent;
        Factory->TargetSkeleton = &Skeleton;
        Factory->bTemplate = false;
        auto* Blueprint = Cast<UAnimBlueprint>(Factory->FactoryCreateNew(
            UAnimBlueprint::StaticClass(), &Package, Name,
            &Package == GetTransientPackage() ? RF_Transient : RF_Public | RF_Standalone, nullptr, GWarn));
        if (!Blueprint)
        {
            Problem = NSLOCTEXT("BlueprintScript", "AnimationBlueprintFactoryFailed",
                "The native factory could not create an Animation Blueprint.");
            return nullptr;
        }
        return Blueprint;
    }

    UAnimBlueprint* CreateScratchAnimationBlueprint(USkeleton& Skeleton, FText& Problem)
    {
        auto* Package = GetTransientPackage();
        auto* Blueprint = CreateAnimationBlueprint(Skeleton, *UAnimInstance::StaticClass(), *Package,
            MakeUniqueObjectName(Package, UAnimBlueprint::StaticClass(), TEXT("BlueprintScriptAnim")), Problem);
        return Blueprint && CompileAnimationBlueprint(*Blueprint, Problem) ? Blueprint : nullptr;
    }

    UAnimBlueprint* BuildAnimationFromScript(const FString& Source, FText& Problem,
        UPackage& Package, FName Name)
    {
        TSharedPtr<FJsonObject> Model;
        if (!ParseAnimationGraph(Source, Model, Problem)) return nullptr;
        FString SkeletonPath;
        const TSharedPtr<FJsonObject>* GraphModel = nullptr;
        if (!Model->TryGetStringField(TEXT("skeleton"), SkeletonPath))
        {
            Problem = FText::FromString(TEXT("Missing animation graph or skeleton."));
            return nullptr;
        }
        auto* Skeleton = LoadObject<USkeleton>(nullptr, *SkeletonPath);
        if (!Skeleton)
        {
            Problem = FText::FromString(TEXT("Missing animation skeleton: ") + SkeletonPath);
            return nullptr;
        }
        const FString ParentPath = Model->GetStringField(TEXT("parent"));
        UClass* Parent = ParentPath.IsEmpty() ? UAnimInstance::StaticClass() : LoadObject<UClass>(nullptr, *ParentPath);
        const auto* ParentBlueprint = Parent ? Cast<UAnimBlueprint>(Parent->ClassGeneratedBy) : nullptr;
        const bool HasGraph = Model->TryGetObjectField(TEXT("graph"), GraphModel);
        if (!Parent || !Parent->IsChildOf(UAnimInstance::StaticClass()) ||
            !FKismetEditorUtilities::CanCreateBlueprintOfClass(Parent) || HasGraph == (ParentBlueprint != nullptr) ||
            (ParentBlueprint && (!IsSupportedAnimationBlueprint(*ParentBlueprint) ||
                ParentBlueprint->TargetSkeleton != Skeleton || !ParentBlueprint->ParentAssetOverrides.IsEmpty())))
        {
            Problem = FText::FromString(TEXT("Invalid animation parent, inherited graph or target skeleton."));
            return nullptr;
        }
        auto* Blueprint = CreateAnimationBlueprint(*Skeleton, *Parent, Package, Name, Problem);
        if (!Blueprint) return nullptr;
        FAnimationBuildContext Context{*Blueprint, Problem};
        auto* Main = FindMainAnimationGraph(*Blueprint);
        if (HasGraph && (!Main || !Context.BuildGraph(*Main, **GraphModel, false)))
        {
            if (Problem.IsEmpty()) Problem = FText::FromString(TEXT("Cannot reconstruct animation graph."));
            return nullptr;
        }
        return CompileAnimationBlueprint(*Blueprint, Problem) ? Blueprint : nullptr;
    }

    UAnimBlueprint* BuildAnimationFromScript(const FString& Source, FText& Problem)
    {
        auto* Package = GetTransientPackage();
        return BuildAnimationFromScript(Source, Problem, *Package,
            MakeUniqueObjectName(Package, UAnimBlueprint::StaticClass(), TEXT("BlueprintScriptAnim")));
    }

    bool ExportAnimationSource(const UAnimBlueprint& Blueprint, const FString& Name,
        FString& Source, FText& Problem)
    {
        if (!IsSupportedAnimationBlueprint(Blueprint) || !Blueprint.ParentAssetOverrides.IsEmpty())
        {
            Problem = FText::FromString(TEXT("Unsupported animation blueprint or asset overrides."));
            return false;
        }
        FString Settings = TEXT("skeleton: ") + Quote(Blueprint.TargetSkeleton->GetPathName());
        if (Blueprint.ParentClass != UAnimInstance::StaticClass())
            Settings += TEXT(", parent: ") + Quote(Blueprint.ParentClass->GetPathName());
        FString Methods;
        int32 NextMethod = 0;
        auto AddMethod = [&](const FString& Method, const TCHAR* Type, const FString& Body, const TCHAR* Tag)
        {
            Methods += FString::Printf(TEXT("%s    %s(): %s {\n%s    }\n\n"), Tag, *Method, Type, *Body);
        };
        TFunction<bool(UEdGraph&, const FString&, bool)> EmitGraph;
        EmitGraph = [&](UEdGraph& Graph, const FString& Method, bool Main)
        {
            FAnimationBuildContext Pins{const_cast<UAnimBlueprint&>(Blueprint), Problem};
            TMap<UEdGraphNode*, FString> Locals;
            TSet<UEdGraphNode*> Active;
            FString Body;
            TFunction<FString(UEdGraphNode*)> Emit;
            auto Input = [&](UEdGraphNode& Node, int32 Index = 0) -> FString
            {
                auto* Pin = Pins.PoseInput(Node, Index);
                return Pin && Pin->LinkedTo.Num() == 1 ? Emit(Pin->LinkedTo[0]->GetOwningNode()) : FString();
            };
            Emit = [&](UEdGraphNode* Node) -> FString
            {
                if (!Node || Node->GetGraph() != &Graph || Active.Contains(Node)) return {};
                if (const auto* Local = Locals.Find(Node)) return *Local;
                Active.Add(Node);
                ON_SCOPE_EXIT { Active.Remove(Node); };
                FString Expr;
                if (auto* Player = Cast<UAnimGraphNode_SequencePlayer>(Node))
                {
                    if (auto* Asset = Player->Node.GetSequence())
                        Expr = TEXT("BS.sequencePlayer(") + Quote(Asset->GetPathName()) + TEXT(")");
                }
                else if (auto* BlendPlayer = Cast<UAnimGraphNode_BlendSpacePlayer>(Node))
                {
                    auto* Pin = BlendPlayer->FindPin(TEXT("X"), EGPD_Input);
                    auto* Asset = BlendPlayer->Node.GetBlendSpace();
                    if (Asset && Pin && Pin->LinkedTo.IsEmpty() && Pin->DefaultValue.IsNumeric())
                        Expr = FString::Printf(TEXT("BS.blendSpacePlayer(%s, %s)"), *Quote(Asset->GetPathName()), *Pin->DefaultValue);
                }
                else if (auto* Save = Cast<UAnimGraphNode_SaveCachedPose>(Node))
                {
                    const FString Pose = Input(*Save);
                    if (Main && !Pose.IsEmpty())
                        Expr = TEXT("BS.saveCachedPose(") + Quote(Save->CacheName) + TEXT(", ") + Pose + TEXT(")");
                }
                else if (auto* Use = Cast<UAnimGraphNode_UseCachedPose>(Node))
                {
                    const FString Cache = Emit(Use->SaveCachedPoseNode.Get());
                    if (!Cache.IsEmpty()) Expr = TEXT("BS.useCachedPose(") + Cache + TEXT(")");
                }
                else if (auto* Slot = Cast<UAnimGraphNode_Slot>(Node))
                {
                    const FString Pose = Input(*Slot);
                    if (!Pose.IsEmpty())
                        Expr = TEXT("BS.slot(") + Pose + TEXT(", ") + Quote(Slot->Node.SlotName.ToString()) + TEXT(")");
                }
                else if (auto* Blend = Cast<UAnimGraphNode_BlendListByBool>(Node))
                {
                    const FString Yes = Input(*Blend, 0), No = Input(*Blend, 1);
                    auto* Pin = Blend->FindPin(TEXT("bActiveValue"), EGPD_Input);
                    if (!Yes.IsEmpty() && !No.IsEmpty() && Pin && Pin->LinkedTo.IsEmpty())
                        Expr = FString::Printf(TEXT("BS.blendByBool({ active: %s, whenTrue: %s, whenFalse: %s })"),
                            Pin->DefaultValue.ToBool() ? TEXT("true") : TEXT("false"), *Yes, *No);
                }
                else if (auto* Machine = Cast<UAnimGraphNode_StateMachine>(Node))
                {
                    auto* StateGraph = Machine->EditorStateMachineGraph.Get();
                    auto* Entry = StateGraph && StateGraph->EntryNode ? StateGraph->EntryNode->GetOutputPin() : nullptr;
                    if (!Entry || Entry->LinkedTo.Num() != 1) return {};
                    const FString MachineName = FString::Printf(TEXT("StateMachine%d"), ++NextMethod);
                    TMap<UEdGraphNode*, FString> States;
                    TArray<FString> StateRefs, Rules;
                    TArray<UAnimStateTransitionNode*> Transitions;
                    for (UEdGraphNode* Child : StateGraph->Nodes)
                    {
                        if (auto* State = Cast<UAnimStateNode>(Child))
                        {
                            const FString StateName = FString::Printf(TEXT("State%d"), ++NextMethod);
                            if (!State->BoundGraph || !EmitGraph(*State->BoundGraph, StateName, false)) return {};
                            States.Add(State, TEXT("this.") + StateName);
                            StateRefs.Add(TEXT("this.") + StateName);
                        }
                        else if (auto* Transition = Cast<UAnimStateTransitionNode>(Child)) Transitions.Add(Transition);
                        else if (Child != StateGraph->EntryNode.Get()) return {};
                    }
                    const FString EntryName = States.FindRef(Entry->LinkedTo[0]->GetOwningNode());
                    if (EntryName.IsEmpty()) return {};
                    Transitions.StableSort([](const UAnimStateTransitionNode& A, const UAnimStateTransitionNode& B)
                    {
                        return A.PriorityOrder < B.PriorityOrder;
                    });
                    for (auto* Transition : Transitions)
                    {
                        const FString From = States.FindRef(Transition->GetPreviousState());
                        const FString To = States.FindRef(Transition->GetNextState());
                        auto* Rule = Cast<UAnimationTransitionGraph>(Transition->BoundGraph.Get());
                        auto* Result = Rule ? Rule->GetResultNode() : nullptr;
                        auto* Pin = Result ? Result->FindPin(TEXT("bCanEnterTransition"), EGPD_Input) : nullptr;
                        if (From.IsEmpty() || To.IsEmpty() || !Pin || !Pin->LinkedTo.IsEmpty() || Rule->Nodes.Num() != 1)
                            return {};
                        const FString RuleName = FString::Printf(TEXT("Rule%d"), ++NextMethod);
                        AddMethod(RuleName, TEXT("boolean"), Pin->DefaultValue.ToBool() ?
                            TEXT("        return true;\n") : TEXT("        return false;\n"), TEXT(""));
                        Rules.Add(FString::Printf(TEXT("BS.transition(%s, %s, { rule: this.%s, blend: { duration: %s } })"),
                            *From, *To, *RuleName, *FString::SanitizeFloat(Transition->CrossfadeDuration)));
                    }
                    AddMethod(MachineName, TEXT("BS.Pose"), FString::Printf(
                        TEXT("        return BS.stateMachine({ entry: %s, states: [%s], transitions: [%s] });\n"),
                        *EntryName, *FString::Join(StateRefs, TEXT(", ")), *FString::Join(Rules, TEXT(", "))),
                        TEXT("    @BS.StateMachine()\n"));
                    Expr = TEXT("this.") + MachineName + TEXT("()");
                }
                if (Expr.IsEmpty()) return {};
                const FString Local = FString::Printf(TEXT("pose%d"), Locals.Num() + 1);
                Body += TEXT("        const ") + Local + TEXT(" = ") + Expr + TEXT(";\n");
                Locals.Add(Node, Local);
                return Local;
            };
            UEdGraphNode* Root = nullptr;
            for (UEdGraphNode* Node : Graph.Nodes)
                if (Main ? Node->IsA<UAnimGraphNode_Root>() : Node->IsA<UAnimGraphNode_StateResult>())
                {
                    if (Root) return false;
                    Root = Node;
                }
            const FString Result = Root ? Input(*Root) : FString();
            if (Result.IsEmpty() || Locals.Num() + 1 != Graph.Nodes.Num()) return false;
            AddMethod(Method, TEXT("BS.Pose"), Body + TEXT("        return ") + Result + TEXT(";\n"),
                Main ? TEXT("    @BS.AnimGraph()\n") : TEXT(""));
            return true;
        };

        auto* Main = FindMainAnimationGraph(Blueprint);
        if ((Main && !EmitGraph(*Main, TEXT("AnimGraph"), true)) ||
            (!Main && !Cast<UAnimBlueprint>(Blueprint.ParentClass->ClassGeneratedBy)))
        {
            Problem = FText::FromString(TEXT("Animation graph contains an unsupported node, rule or connection."));
            return false;
        }
        FString Candidate = TEXT("import * as UE from \"ue\";\nimport { BS } from \"blueprintscript\";\n\n@BS.AnimBlueprint({ ") +
            Settings + TEXT(" })\nexport default class ") + Name + TEXT(" extends UE.AnimInstance {\n") + Methods + TEXT("}\n");
        TSharedPtr<FJsonObject> Model;
        if (!ParseAnimationGraph(Candidate, Model, Problem)) return false;
        Source = MoveTemp(Candidate);
        return true;
    }

}
