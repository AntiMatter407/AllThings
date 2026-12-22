#if WITH_DEV_AUTOMATION_TESTS

#include "ActorScript.h"
#include "BlueprintScriptSettings.h"
#include "ScriptDocument.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/World.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "K2Node_IfThenElse.h"
#include "K2Node_PromotableOperator.h"
#include "K2Node_VariableGet.h"
#include "Kismet/KismetMathLibrary.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"
#include "AllThings/BlueprintScriptTests/BlueprintScriptProbe.h"
#include "UObject/Script.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintScriptReadableFunctionsTest, "BlueprintScript.P4.ReadableFunctions",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBlueprintScriptReadableFunctionsTest::RunTest(const FString&)
{
    using namespace BlueprintScript;
    using K2 = UEdGraphSchema_K2;
    TGuardValue<FString> Root(GetMutableDefault<UBlueprintScriptSettings>()->ScriptRoot.Path, TEXT("Saved/BlueprintScriptTests"));
    TGuardValue<FString> Suffix(GetMutableDefault<UBlueprintScriptSettings>()->ScriptSuffix, TEXT("Script"));
    const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString Seed = TEXT("BP_ReadableSeed_") + Id;
    const FString Rebuilt = TEXT("BP_ReadableRebuilt_") + Id;
    const FString Child = TEXT("BP_ReadableChild_") + Id;
    auto Create = [](const FString& Name, UClass* Parent)
    {
        return FKismetEditorUtilities::CreateBlueprint(Parent, CreatePackage(*(TEXT("/Game/") + Name)), *Name,
            BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    };
    auto SourcePath = [](const FString& Name) { return TEXT("Saved/BlueprintScriptTests/") + Name + TEXT("_Script.ts"); };
    ON_SCOPE_EXIT
    {
        for (const FString& Name : {Seed,Rebuilt,Child}) IFileManager::Get().Delete(*(FPaths::ProjectDir() / SourcePath(Name)));
    };
    auto OpenSource = [&](const FString& Name, const FString& Text, FScriptDocument& Document)
    {
        const FString Path = SourcePath(Name);
        if (!FFileHelper::SaveStringToFile(Text, *(FPaths::ProjectDir() / Path))) return false;
        Document.Open(Path);
        return Document.bLoaded;
    };
    auto Sync = [&](UBlueprint& BP, FScriptDocument& Doc, EActorTransfer Direction)
    {
        if (SyncActor(BP,Doc,Direction)) return true;
        AddError(Doc.Problem.ToString());
        return false;
    };
    auto FindFunction = [](UBlueprint& BP, FName Name) -> UEdGraph*
    {
        for (UEdGraph* Graph : BP.FunctionGraphs) if (Graph->GetFName() == Name) return Graph;
        return nullptr;
    };
    auto MakeClampSignature = [&](UBlueprint& BP)
    {
        const FString Path = TEXT("export default class ") + BP.GetName() + TEXT("_Script");
        const FString Source = TEXT("import * as UE from \"ue\";\nimport { BS } from \"blueprintscript\";\n@BS.Blueprint()\n") + Path +
            TEXT(" extends UE.Actor {\n\t@BS.Property() MaxSteps: BS.int32 = 10;\n}\n");
        FScriptDocument Doc;
        if (!OpenSource(BP.GetName(),Source,Doc) || !Sync(BP,Doc,EActorTransfer::Load)) return false;
        Doc.Text.InsertAt(Doc.Text.Find(TEXT("\n}")), TEXT("\n\t@BS.Function()\n\tClampSteps(steps: BS.int32, delta: BS.int32): BS.int32 {\n")
            TEXT("\t\tthrow new Error(\"Implement ClampSteps in TypeScript\");\n\t}"));
        return Doc.Save() && Sync(BP,Doc,EActorTransfer::Load);
    };
    UBlueprint* Original = Create(Seed,AActor::StaticClass());
    if (!TestNotNull(TEXT("Create source Blueprint"),Original) || !MakeClampSignature(*Original)) return false;
    UEdGraph* Graph = FindFunction(*Original,TEXT("ClampSteps"));
    if (!TestNotNull(TEXT("Find the source function"),Graph)) return false;
    TArray<UK2Node_FunctionEntry*> Entries;
    TArray<UK2Node_FunctionResult*> Results;
    Graph->GetNodesOfClass(Entries);
    Graph->GetNodesOfClass(Results);
    if (!TestTrue(TEXT("Default entry and result pins"),Entries.Num() == 1 && Results.Num() == 1)) return false;
    auto* Entry = Entries[0];
    auto* Yes = Results[0];
    FGraphNodeCreator<UK2Node_FunctionResult> ResultCreator(*Graph);
    auto* No = ResultCreator.CreateNode(false);
    No->FunctionReference = Yes->FunctionReference;
    for (const auto& Pin : Yes->UserDefinedPins) No->UserDefinedPins.Add(MakeShared<FUserPinInfo>(*Pin));
    ResultCreator.Finalize();
    FGraphNodeCreator<UK2Node_IfThenElse> BranchCreator(*Graph);
    auto* Branch = BranchCreator.CreateNode(false);
    BranchCreator.Finalize();
    auto MakeOperator = [&](FName Name)
    {
        FGraphNodeCreator<UK2Node_PromotableOperator> Creator(*Graph);
        UK2Node_CallFunction* Node = Creator.CreateNode(false);
        Node->SetFromFunction(UKismetMathLibrary::StaticClass()->FindFunctionByName(Name));
        Creator.Finalize();
        return Node;
    };
    auto MakeRead = [&]()
    {
        FGraphNodeCreator<UK2Node_VariableGet> Creator(*Graph);
        auto* Read = Creator.CreateNode(false);
        Read->VariableReference.SetSelfMember(TEXT("MaxSteps"));
        Creator.Finalize();
        return Read;
    };
    auto* Add = MakeOperator(TEXT("Add_IntInt"));
    auto* Compare = MakeOperator(TEXT("Greater_IntInt"));
    auto* Limit = MakeRead();
    auto* Capped = MakeRead();
    const auto* Schema = Graph->GetSchema();
    Entry->FindPinChecked(K2::PN_Then)->BreakAllPinLinks();
    auto Link = [&](UEdGraphNode* From, FName Output, UEdGraphNode* To, FName Input)
    {
        return TestTrue(*FString::Printf(TEXT("Connect %s to %s"),*Output.ToString(),*Input.ToString()),
            Schema->TryCreateConnection(From->FindPinChecked(Output),To->FindPinChecked(Input)));
    };
    if (!Link(Entry,K2::PN_Then,Branch,K2::PN_Execute) || !Link(Branch,K2::PN_Then,Yes,K2::PN_Execute) ||
        !Link(Branch,K2::PN_Else,No,K2::PN_Execute) || !Link(Entry,TEXT("steps"),Add,TEXT("A")) ||
        !Link(Entry,TEXT("delta"),Add,TEXT("B")) || !Link(Add,K2::PN_ReturnValue,Compare,TEXT("A")) ||
        !Link(Limit,TEXT("MaxSteps"),Compare,TEXT("B")) || !Link(Compare,K2::PN_ReturnValue,Branch,K2::PN_Condition) ||
        !Link(Capped,TEXT("MaxSteps"),Yes,K2::PN_ReturnValue) || !Link(Add,K2::PN_ReturnValue,No,K2::PN_ReturnValue)) return false;
    FKismetEditorUtilities::CompileBlueprint(Original);
    FText Problem;
    FString Exported;
    if (!RebuildSource(*Original,Seed + TEXT("_Script"),Exported,Problem))
    {
        AddError(Problem.ToString());
        return false;
    }
    if (!TestTrue(TEXT("Export shares the add output and reads the property twice"),
        !Exported.Contains(TEXT("\"use blueprint\";")) && Exported.Contains(TEXT("const total = steps + delta;")) &&
        Exported.Contains(TEXT("if (total > this.MaxSteps)")) &&
        Exported.Contains(TEXT("return this.MaxSteps;")) && Exported.Contains(TEXT("return total;")))) return false;

    UBlueprint* Copy = Create(Rebuilt,AActor::StaticClass());
    if (!TestNotNull(TEXT("Create independent Blueprint"),Copy) || !MakeClampSignature(*Copy)) return false;
    FScriptDocument CopyDoc;
    if (!OpenSource(Rebuilt,Exported.Replace(*Seed,*Rebuilt),CopyDoc) || !Sync(*Copy,CopyDoc,EActorTransfer::Load)) return false;
    UEdGraph* RebuiltGraph = FindFunction(*Copy,TEXT("ClampSteps"));
    TArray<UK2Node_PromotableOperator*> Operators;
    RebuiltGraph->GetNodesOfClass(Operators);
    Results.Reset();
    RebuiltGraph->GetNodesOfClass(Results);
    TestEqual(TEXT("Two native return nodes"),Results.Num(),2);
    if (!TestEqual(TEXT("Two native operators"),Operators.Num(),2)) return false;
    for (auto* Operator : Operators)
        if (Operator->GetOperationName() == TEXT("Add"))
            TestEqual(TEXT("Rebuilt addition fans out to two inputs"),Operator->FindPinChecked(K2::PN_ReturnValue)->LinkedTo.Num(),2);

    Copy->GetOutermost()->SetDirtyFlag(false);
    if (!Sync(*Copy,CopyDoc,EActorTransfer::Load)) return false;
    TestFalse(TEXT("Unchanged method keeps package clean"),Copy->GetOutermost()->IsDirty());
    TestTrue(TEXT("Unchanged method keeps existing nodes"),RebuiltGraph->Nodes.Contains(Operators[0]));

    if (!TestTrue(TEXT("Implement native interface"),FBlueprintEditorUtils::ImplementNewInterface(Copy,
        UBlueprintScriptProbe::StaticClass()->GetClassPathName()))) return false;
    FKismetEditorUtilities::CompileBlueprint(Copy);
    CopyDoc.Text.ReplaceInline(TEXT("extends UE.Actor {"),TEXT("extends UE.Actor implements UE.BlueprintScriptProbe {"));
    CopyDoc.Text.InsertAt(CopyDoc.Text.Find(TEXT("\n}"),ESearchCase::CaseSensitive,ESearchDir::FromEnd),
        TEXT("\n\t@BS.Implement(UE.BlueprintScriptProbe)\n\tProbeInteract(delta: BS.int32): BS.int32 {\n")
        TEXT("\t\tconst written = (this.MaxSteps = this.MaxSteps + delta);\n\t\treturn written;\n\t}"));
    if (!CopyDoc.Save() || !Sync(*Copy,CopyDoc,EActorTransfer::Load)) return false;
    UBlueprint* Derived = Create(Child,Copy->GeneratedClass);
    const FString DerivedSource = TEXT("import { BS } from \"blueprintscript\";\nimport Parent from \"./") + Rebuilt +
        TEXT("_Script\";\n@BS.Blueprint()\nexport default class ") + Child + TEXT("_Script extends Parent {\n")
        TEXT("\t@BS.Function()\n\toverride ClampSteps(steps: BS.int32, delta: BS.int32): BS.int32 {\n")
        TEXT("\t\treturn super.ClampSteps(steps, delta);\n\t}\n}\n");
    FScriptDocument ChildDoc;
    if (!TestNotNull(TEXT("Create child Blueprint"),Derived) || !OpenSource(Child,DerivedSource,ChildDoc) ||
        !Sync(*Derived,ChildDoc,EActorTransfer::Load)) return false;
    UEdGraph* Override = FindFunction(*Derived,TEXT("ClampSteps"));
    Entries.Reset();
    if (Override) Override->GetNodesOfClass(Entries);
    const UClass* Owner = Entries.Num() == 1 ? Entries[0]->FunctionReference.GetMemberParentClass() : nullptr;
    if (!TestTrue(TEXT("Override entry belongs to the parent declaration"), Owner &&
        Owner->GetAuthoritativeClass() == Copy->GeneratedClass)) return false;

    FEditorScriptExecutionGuard AllowBlueprintExecution;
    UWorld* World = UWorld::CreateWorld(EWorldType::Game,false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    AActor* Actor = World->SpawnActor<AActor>(Copy->GeneratedClass);
    AActor* ChildActor = World->SpawnActor<AActor>(Derived->GeneratedClass);
    UFunction* Clamp = ChildActor ? ChildActor->FindFunction(TEXT("ClampSteps")) : nullptr;
    if (!TestNotNull(TEXT("Find reflected ClampSteps on the rebuilt Actor"),Clamp)) return false;
    FStructOnScope Parameters(Clamp);
    auto* Buffer = Parameters.GetStructMemory();
    auto* Steps = FindFProperty<FIntProperty>(Clamp,TEXT("steps"));
    auto* Delta = FindFProperty<FIntProperty>(Clamp,TEXT("delta"));
    auto* Return = CastField<FIntProperty>(Clamp->GetReturnProperty());
    if (!TestTrue(TEXT("Reflected int32 signature"),Steps && Delta && Return)) return false;
    for (const FIntVector Input : {FIntVector(3,2,5),FIntVector(7,3,10),FIntVector(9,4,10)})
    {
        Steps->SetPropertyValue_InContainer(Buffer,Input.X);
        Delta->SetPropertyValue_InContainer(Buffer,Input.Y);
        ChildActor->ProcessEvent(Clamp,Buffer);
        TestEqual(*FString::Printf(TEXT("ClampSteps(%d, %d)"),Input.X,Input.Y),Return->GetPropertyValue_InContainer(Buffer),Input.Z);
    }
    if (!TestNotNull(TEXT("Spawn the rebuilt Blueprint"),Actor)) return false;
    TestEqual(TEXT("Interface dispatch writes once"),IBlueprintScriptProbe::Execute_ProbeInteract(Actor,8),18);
    TestEqual(TEXT("Interface write persists to the next call"),IBlueprintScriptProbe::Execute_ProbeInteract(Actor,-3),15);

    // Use a second Blueprint so changing its class does not reinstance the actors above.
    FString FlowSource = TEXT("import * as UE from \"ue\";\nimport { BS } from \"blueprintscript\";\n@BS.Blueprint()\nexport default class ") +
        Seed + TEXT("_Script extends UE.Actor implements UE.BlueprintScriptProbe {\n")
        TEXT("\t@BS.Property() MaxSteps: BS.int32 = 10;\n")
        TEXT("\t@BS.EventGraph() private EventGraph(): void {\n")
        TEXT("\t\tBS.events({ SetCount: (value: BS.int32) => { this.MaxSteps = value; } });\n")
        TEXT("\t}\n")
        TEXT("\t@BS.EventGraph() private Preview(): void {\n")
        TEXT("\t\tconst positive = this.MaxSteps > 0;\n")
        TEXT("\t\tconst increment = () => { this.SetCount(this.MaxSteps + 1); };\n")
        TEXT("\t\tBS.events({ First: () => { if (positive) { increment(); } }, Second: () => { if (positive) { increment(); } } });\n")
        TEXT("\t}\n")
        TEXT("\t@BS.EventGraph() private Empty(): void {}\n")
        TEXT("\t@BS.Function() Sequence(): void {\n")
        TEXT("\t\tBS.sequence(() => { this.SetCount(3); }, () => {}, () => { this.MaxSteps = this.MaxSteps + 2; });\n")
        TEXT("\t}\n")
        TEXT("\t@BS.Function() Choose(mode: BS.int32, enabled: boolean): BS.int32 {\n")
        TEXT("\t\tswitch (mode) {\n")
        TEXT("\t\tcase 0: return BS.select(enabled, { false: this.MaxSteps, true: 0 });\n")
        TEXT("\t\tcase 1: return this.MaxSteps;\n")
        TEXT("\t\tdefault: return 0;\n")
        TEXT("\t\t}\n\t}\n")
        TEXT("\t@BS.Function() Loop(last: BS.int32): void {\n")
        TEXT("\t\tfor (let index = 0; index <= last; index++) { this.MaxSteps = index; }\n")
        TEXT("\t\tthis.MaxSteps = this.MaxSteps + 1;\n")
        TEXT("\t}\n")
        TEXT("\t@BS.Function() AddProbe(target: UE.BlueprintScriptProbe, delta: BS.int32): BS.int32 {\n")
        TEXT("\t\treturn target.ProbeInteract(delta);\n")
        TEXT("\t}\n")
        TEXT("\t@BS.Implement(UE.BlueprintScriptProbe)\n")
        TEXT("\tProbeInteract(delta: BS.int32): BS.int32 {\n")
        TEXT("\t\tconst written = (this.MaxSteps = this.MaxSteps + delta);\n")
        TEXT("\t\treturn written;\n")
        TEXT("\t}\n}\n");
    // Retain the first test's reflected function while adding the new declarations.
    const int32 Start = Exported.Find(TEXT("\n\t@BS.Function"));
    const int32 End = Exported.Find(TEXT("\n\t}"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Start);
    if (!TestTrue(TEXT("Locate the exported function body"), Start != INDEX_NONE && End > Start)) return false;
    FlowSource.InsertAt(FlowSource.Find(TEXT("\n}"),ESearchCase::CaseSensitive,ESearchDir::FromEnd),
        Exported.Mid(Start, End + 3 - Start));
    if (!TestTrue(TEXT("Add the interface to the control flow Blueprint"),
        FBlueprintEditorUtils::ImplementNewInterface(Original,UBlueprintScriptProbe::StaticClass()->GetClassPathName()))) return false;
    FKismetEditorUtilities::CompileBlueprint(Original);
    FScriptDocument FlowDoc;
    if (!OpenSource(Seed,FlowSource,FlowDoc) || !Sync(*Original,FlowDoc,EActorTransfer::Load)) return false;
    Original->GetOutermost()->SetDirtyFlag(false);
    if (!Sync(*Original,FlowDoc,EActorTransfer::Load)) return false;
    TestFalse(TEXT("Unchanged control flow and event keep the package clean"),Original->GetOutermost()->IsDirty());
    AActor* FlowActor = World->SpawnActor<AActor>(Original->GeneratedClass);
    if (!TestNotNull(TEXT("Spawn the control flow Blueprint"),FlowActor)) return false;
    const auto* Count = FindFProperty<FIntProperty>(FlowActor->GetClass(),TEXT("MaxSteps"));
    UFunction* Sequence = FlowActor->FindFunction(TEXT("Sequence"));
    UFunction* Choose = FlowActor->FindFunction(TEXT("Choose"));
    UFunction* Loop = FlowActor->FindFunction(TEXT("Loop"));
    UFunction* AddProbe = FlowActor->FindFunction(TEXT("AddProbe"));
    if (!TestTrue(TEXT("Find control flow and interface call parameters"),Count && Sequence && Choose && Loop && AddProbe)) return false;
    FlowActor->ProcessEvent(Sequence,nullptr);
    TestEqual(TEXT("Sequence calls the native event before the final branch"),Count->GetPropertyValue_InContainer(FlowActor),5);
    FStructOnScope Choice(Choose);
    const auto* Mode = FindFProperty<FIntProperty>(Choose,TEXT("mode"));
    const auto* Enabled = FindFProperty<FBoolProperty>(Choose,TEXT("enabled"));
    const auto* Chosen = CastField<FIntProperty>(Choose->GetReturnProperty());
    if (!TestTrue(TEXT("Find Switch and Select pins"),Mode && Enabled && Chosen)) return false;
    for (const FIntVector Input : {FIntVector(0,0,5),FIntVector(0,1,0),FIntVector(1,1,5),FIntVector(9,0,0)})
    {
        Mode->SetPropertyValue_InContainer(Choice.GetStructMemory(),Input.X);
        Enabled->SetPropertyValue_InContainer(Choice.GetStructMemory(),Input.Y != 0);
        FlowActor->ProcessEvent(Choose,Choice.GetStructMemory());
        TestEqual(TEXT("Native Switch and Select result"),Chosen->GetPropertyValue_InContainer(Choice.GetStructMemory()),Input.Z);
    }
    int32 Last = 4;
    FlowActor->ProcessEvent(Loop,&Last);
    TestEqual(TEXT("For Loop includes its upper bound and executes Completed"),Count->GetPropertyValue_InContainer(FlowActor),5);
    if (!TestEqual(TEXT("Three event pages"), Original->UbergraphPages.Num(), 3)) return false;
    TestEqual(TEXT("Shared event page"), Original->UbergraphPages[1]->GetName(), FString(TEXT("Preview")));
    TestEqual(TEXT("Empty page"), Original->UbergraphPages[2]->Nodes.Num(), 0);
    int32 Merges = 0, SharedConditions = 0;
    for (const UEdGraphNode* Node : Original->UbergraphPages[1]->Nodes)
        for (const UEdGraphPin* Pin : Node->Pins)
            if (Pin && Pin->LinkedTo.Num() == 2)
            {
                if (Pin->Direction == EGPD_Input && Pin->PinType.PinCategory == K2::PC_Exec) ++Merges;
                if (Pin->Direction == EGPD_Output && Pin->PinType.PinCategory == K2::PC_Boolean) ++SharedConditions;
            }
    TestEqual(TEXT("One shared execution input"), Merges, 1);
    TestEqual(TEXT("One shared boolean output"), SharedConditions, 1);
    for (const TCHAR* EventName : {TEXT("First"), TEXT("Second"), TEXT("First")})
    {
        UFunction* Event = FlowActor->FindFunction(EventName);
        if (!TestNotNull(EventName, Event)) return false;
        FlowActor->ProcessEvent(Event, nullptr);
    }
    TestEqual(TEXT("Shared tail executes once per event"), Count->GetPropertyValue_InContainer(FlowActor), 8);
    // Edit a pin in UE and export all three pages, including the shared execution and data nodes.
    UEdGraphPin* Increment = nullptr;
    for (UEdGraphNode* Node : Original->UbergraphPages[1]->Nodes)
        if (auto* Operator = Cast<UK2Node_PromotableOperator>(Node))
            if (Operator->GetOperationName() == TEXT("Add")) Increment = Operator->FindPin(TEXT("B"));
    if (!TestNotNull(TEXT("Shared increment literal"), Increment)) return false;
    Original->UbergraphPages[1]->GetSchema()->TrySetDefaultValue(*Increment, TEXT("2"));
    FKismetEditorUtilities::CompileBlueprint(Original);
    if (!Sync(*Original, FlowDoc, EActorTransfer::Export)) return false;
    TestTrue(TEXT("Blueprint increment edit is exported"), FlowDoc.Text.Contains(TEXT("this.MaxSteps + 2")));
    TestTrue(TEXT("Empty event page survives"), FlowDoc.Text.Contains(TEXT("private Empty(): void")));
    TestFalse(TEXT("Event pages export without editor data"), FlowDoc.Text.Contains(TEXT("BS.GraphData")) ||
        FlowDoc.Text.Contains(TEXT("BS.nodes")));

    Original->GetOutermost()->SetDirtyFlag(false);
    if (!Sync(*Original, FlowDoc, EActorTransfer::Load)) return false;
    TestFalse(TEXT("Exported shared event page reload is a no-op"), Original->GetOutermost()->IsDirty());
    FlowActor = World->SpawnActor<AActor>(Original->GeneratedClass);
    if (!TestNotNull(TEXT("Spawn actor after native edit"), FlowActor)) return false;
    Count = FindFProperty<FIntProperty>(FlowActor->GetClass(), TEXT("MaxSteps"));
    AddProbe = FlowActor->FindFunction(TEXT("AddProbe"));
    UFunction* First = FlowActor->FindFunction(TEXT("First"));
    UFunction* Second = FlowActor->FindFunction(TEXT("Second"));
    if (!TestTrue(TEXT("Find exported event endpoints"), Count && AddProbe && First && Second)) return false;
    FlowActor->ProcessEvent(First, nullptr);
    FlowActor->ProcessEvent(Second, nullptr);
    TestEqual(TEXT("Both entries use the edited shared tail"), Count->GetPropertyValue_InContainer(FlowActor), 14);

    if (!Sync(*Derived, ChildDoc, EActorTransfer::Export)) return false;
    TestTrue(TEXT("Child exports its parent call"), ChildDoc.Text.Contains(TEXT("super.ClampSteps(steps, delta)")));
    Derived->GetOutermost()->SetDirtyFlag(false);
    if (!Sync(*Derived, ChildDoc, EActorTransfer::Load)) return false;
    TestFalse(TEXT("Exported child override reload is a no-op"), Derived->GetOutermost()->IsDirty());
    FStructOnScope Call(AddProbe);
    const auto* Target = FindFProperty<FInterfaceProperty>(AddProbe,TEXT("target"));
    const auto* Change = FindFProperty<FIntProperty>(AddProbe,TEXT("delta"));
    const auto* Updated = CastField<FIntProperty>(AddProbe->GetReturnProperty());
    if (!TestTrue(TEXT("Find a typed interface receiver and native input/output pins"),Target && Change && Updated)) return false;
    auto* TargetValue = Target->ContainerPtrToValuePtr<FScriptInterface>(Call.GetStructMemory());
    TargetValue->SetObject(Actor);
    TargetValue->SetInterface(Actor->GetInterfaceAddress(UBlueprintScriptProbe::StaticClass()));
    Change->SetPropertyValue_InContainer(Call.GetStructMemory(),4);
    FlowActor->ProcessEvent(AddProbe,Call.GetStructMemory());
    TestEqual(TEXT("Dot call dispatches to the supplied interface instance"),
        Updated->GetPropertyValue_InContainer(Call.GetStructMemory()),19);
    return !HasAnyErrors();
}

#endif
