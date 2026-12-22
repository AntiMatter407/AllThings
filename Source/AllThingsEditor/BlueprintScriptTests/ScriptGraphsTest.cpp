#if WITH_DEV_AUTOMATION_TESTS

#include "ScriptFunctions.h"
#include "ScriptGraphs.h"
#include "ScriptTimelines.h"
#include "Curves/CurveFloat.h"
#include "Dom/JsonObject.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphUtilities.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/TimelineTemplate.h"
#include "GameFramework/Actor.h"
#include "K2Node_CallFunction.h"
#include "K2Node_CustomEvent.h"
#include "K2Node_Event.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "Kismet/KismetMathLibrary.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Serialization/JsonSerializer.h"
#include "AllThings/BlueprintScriptTests/BlueprintScriptProbe.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintScriptTimelineTracksTest, "BlueprintScript.P4.TimelineTracks",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBlueprintScriptTimelineTracksTest::RunTest(const FString&)
{
    using namespace BlueprintScript;
    auto* Source = NewObject<UTimelineTemplate>(GetTransientPackage());
    auto& Event = Source->EventTracks.AddDefaulted_GetRef();
    Event.SetTrackName(TEXT("Marker"),Source);
    Event.CurveKeys = NewObject<UCurveFloat>(Source);
    Event.CurveKeys->FloatCurve.AddKey(0.75f,0.0f);
    auto& Track = Source->FloatTracks.AddDefaulted_GetRef();
    Track.SetTrackName(TEXT("Progress"),Source);
    Track.CurveFloat = NewObject<UCurveFloat>(Source);
    Track.CurveFloat->FloatCurve.AddKey(0.0f,1.0f);
    const auto Last = Track.CurveFloat->FloatCurve.AddKey(1.0f,3.0f);
    Track.CurveFloat->FloatCurve.SetKeyInterpMode(Last,RCIM_Cubic);
    Source->AddDisplayTrack(FTTTrackId(FTTTrackBase::TT_FloatInterp,0));
    Source->AddDisplayTrack(FTTTrackId(FTTTrackBase::TT_Event,0));
    Source->TimelineLength = 2.5f;
    Source->bLoop = true;
    const auto Data = DescribeTimeline(*Source);
    auto* Draft = NewObject<UTimelineTemplate>(GetTransientPackage());
    if (!TestTrue(TEXT("Read inline float and event curves"),Data && ReadTimeline(*Data,*Draft))) return false;
    auto* Rebuilt = NewObject<UTimelineTemplate>(GetTransientPackage());
    CopyTimelineSettings(*Rebuilt,*Draft);
    const auto Capture = DescribeTimeline(*Rebuilt);
    TestTrue(TEXT("Curve keys, interpolation, settings and track order round trip"),Capture &&
        FJsonValue::CompareEqual(FJsonValueObject(Data),FJsonValueObject(Capture)));
    if (Rebuilt->FloatTracks.Num() == 1 && Rebuilt->EventTracks.Num() == 1)
    {
        TestTrue(TEXT("Inline curve is owned by the rebuilt template"),Rebuilt->FloatTracks[0].CurveFloat->GetOuter() == Rebuilt);
        TestEqual(TEXT("Float curve endpoint"),Rebuilt->FloatTracks[0].CurveFloat->FloatCurve.Eval(1.0f),3.0f);
        TestEqual(TEXT("Event key time"),Rebuilt->EventTracks[0].CurveKeys->FloatCurve.GetLastKey().Time,0.75f);
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintScriptGraphsTest, "BlueprintScript.P4.Graphs",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBlueprintScriptGraphsTest::RunTest(const FString&)
{
    using namespace BlueprintScript;

    const FString Name = TEXT("BP_Graphs_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    UPackage* Package = CreatePackage(*(TEXT("/Game/") + Name));
    UBlueprint* BP = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, *Name,
        BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    if (!TestNotNull(TEXT("Create graph test Blueprint"), BP)) return false;

    auto Function = MakeShared<FJsonObject>();
    Function->SetStringField(TEXT("name"), TEXT("ReadValue"));
    Function->SetStringField(TEXT("returnType"), TEXT("BS.int32"));
    Function->SetStringField(TEXT("category"), TEXT(""));
    Function->SetStringField(TEXT("id"), TEXT(""));
    TArray<TSharedPtr<FJsonValue>> Parameters;
    auto Parameter = MakeShared<FJsonObject>();
    Parameter->SetStringField(TEXT("name"), TEXT("Value"));
    Parameter->SetStringField(TEXT("type"), TEXT("BS.int32"));
    Parameters.Add(MakeShared<FJsonValueObject>(Parameter));
    Function->SetArrayField(TEXT("parameters"), MoveTemp(Parameters));
    TArray<TSharedPtr<FJsonValue>> Functions;
    Functions.Add(MakeShared<FJsonValueObject>(Function));

    FText Problem;
    if (!TestTrue(TEXT("Create a reflected function graph"),
        ApplyScriptFunctions(*BP, Functions, {}, true, Problem)))
    {
        AddError(Problem.ToString());
        return false;
    }

    UEdGraph* Graph = nullptr;
    for (UEdGraph* Candidate : BP->FunctionGraphs)
        if (Candidate && Candidate->GetFName() == TEXT("ReadValue")) Graph = Candidate;
    if (!TestNotNull(TEXT("Find function graph"), Graph)) return false;

    TArray<UK2Node_FunctionEntry*> Entries;
    TArray<UK2Node_FunctionResult*> Results;
    Graph->GetNodesOfClass(Entries);
    Graph->GetNodesOfClass(Results);
    if (!TestEqual(TEXT("Function graph contains one entry node"), Entries.Num(), 1) ||
        !TestEqual(TEXT("Function graph contains one result node"), Results.Num(), 1)) return false;

    UK2Node_FunctionEntry* Entry = Entries[0];
    UK2Node_FunctionResult* Result = Results[0];
    Entry->NodePosX = 160;
    Entry->NodePosY = 96;
    Result->NodePosX = 448;
    Result->NodePosY = 96;
    UEdGraphPin* Then = Entry->FindPin(UEdGraphSchema_K2::PN_Then);
    UEdGraphPin* Execute = Result->FindPin(UEdGraphSchema_K2::PN_Execute);
    if (!TestNotNull(TEXT("Find function entry execution pin"), Then) ||
        !TestNotNull(TEXT("Find function result execution pin"), Execute)) return false;
    if (!TestTrue(TEXT("Connect function execution pins"), Graph->GetSchema()->TryCreateConnection(Then, Execute)))
        return false;
    FGraphNodeCreator<UK2Node_CallFunction> AddCreator(*Graph);
    UK2Node_CallFunction* Add = AddCreator.CreateNode(false);
    Add->SetFromFunction(UKismetMathLibrary::StaticClass()->FindFunctionByName(TEXT("Add_IntInt")));
    Add->NodePosX = 304;
    Add->NodePosY = 224;
    AddCreator.Finalize();
    Entry->FindPinChecked(TEXT("Value"))->MakeLinkTo(Add->FindPinChecked(TEXT("A")));
    Add->FindPinChecked(TEXT("B"))->DefaultValue = TEXT("7");
    Add->FindPinChecked(UEdGraphSchema_K2::PN_ReturnValue)->MakeLinkTo(Result->FindPinChecked(UEdGraphSchema_K2::PN_ReturnValue));

    TArray<TSharedPtr<FJsonValue>> Graphs = CaptureGraphData(*BP);
    TSharedPtr<FJsonObject> FunctionGraph;
    for (const TSharedPtr<FJsonValue>& Value : Graphs)
    {
        if (!Value.IsValid() || Value->Type != EJson::Object) continue;
        const auto Candidate = Value->AsObject();
        if (Candidate->GetStringField(TEXT("name")) == TEXT("ReadValue")) FunctionGraph = Candidate;
    }
    if (!TestTrue(TEXT("Capture function graph source"), FunctionGraph.IsValid())) return false;

    const TSharedPtr<FJsonObject>* Nodes = nullptr;
    if (!TestTrue(TEXT("Function graph is a structured node table"), FunctionGraph->TryGetObjectField(TEXT("nodes"), Nodes))) return false;
    const auto EntryData = (*Nodes)->GetObjectField(TEXT("Entry"));
    const auto AddData = (*Nodes)->GetObjectField(TEXT("CallAdd_IntInt"));
    TestEqual(TEXT("Serialized graph retains the integer input default"), AddData->GetObjectField(TEXT("defaults"))->GetIntegerField(TEXT("B")), 7);
    TestEqual(TEXT("Serialized graph uses pin names for links"), FunctionGraph->GetObjectField(TEXT("links"))->GetStringField(TEXT("Entry.Value")), FString(TEXT("CallAdd_IntInt.A")));
    const FGuid EntryGuid = Entry->NodeGuid;
    const FGuid EntryPinId = Then->PinId;
    EntryData->SetArrayField(TEXT("pos"), {MakeShared<FJsonValueNumber>(240), MakeShared<FJsonValueNumber>(96)});
    Package->SetDirtyFlag(false);

    if (!TestTrue(TEXT("Import structured graph"), ApplyScriptGraphs(*BP, Graphs, Problem)))
    {
        AddError(Problem.ToString());
        return false;
    }
    TestTrue(TEXT("Graph edit marks its package dirty"), Package->IsDirty());

    Entries.Reset();
    Results.Reset();
    Graph->GetNodesOfClass(Entries);
    Graph->GetNodesOfClass(Results);
    TestEqual(TEXT("Import preserves the node count"), Graph->Nodes.Num(), 3);
    if (!TestEqual(TEXT("Imported graph contains one entry"), Entries.Num(), 1) ||
        !TestEqual(TEXT("Imported graph contains one result"), Results.Num(), 1)) return false;
    TestEqual(TEXT("Import preserves the moved entry location"), Entries[0]->NodePosX, 240);
    TestEqual(TEXT("Import preserves the result location"), Results[0]->NodePosX, 448);
    TestTrue(TEXT("Layout-only edit keeps the existing entry node"), Entries[0] == Entry);
    TestEqual(TEXT("Layout edit preserves node GUID"), Entries[0]->NodeGuid, EntryGuid);
    Then = Entries[0]->FindPin(UEdGraphSchema_K2::PN_Then);
    Execute = Results[0]->FindPin(UEdGraphSchema_K2::PN_Execute);
    TestTrue(TEXT("Import preserves the execution connection"),
        Then && Execute && Then->LinkedTo.Contains(Execute) && Execute->LinkedTo.Contains(Then));
    TestEqual(TEXT("Layout edit preserves pin GUID"), Then->PinId, EntryPinId);
    const UEdGraphPin* ReturnValue = Results[0]->FindPin(UEdGraphSchema_K2::PN_ReturnValue);
    TestTrue(TEXT("Import preserves connection from the addition node"),
        ReturnValue && ReturnValue->LinkedTo.Num() == 1 && ReturnValue->LinkedTo[0]->GetOwningNode()->IsA<UK2Node_CallFunction>());

    AddData->GetObjectField(TEXT("defaults"))->SetNumberField(TEXT("B"), 9);
    if (!TestTrue(TEXT("Rebuild changed default from graph table"), ApplyScriptGraphs(*BP, Graphs, Problem)))
    {
        AddError(Problem.ToString());
        return false;
    }
    UObject* Defaults = BP->GeneratedClass->GetDefaultObject();
    UFunction* ReadValue = Defaults->FindFunction(TEXT("ReadValue"));
    if (!TestNotNull(TEXT("Find rebuilt Blueprint function"), ReadValue)) return false;
    struct { int32 Value; int32 ReturnValue; } Arguments{5, 0};
    Defaults->ProcessEvent(ReadValue, &Arguments);
    TestEqual(TEXT("Restored Blueprint graph executes its addition"), Arguments.ReturnValue, 14);

    const TArray<TSharedPtr<FJsonValue>> StableGraphs = CaptureGraphData(*BP);
    Package->SetDirtyFlag(false);
    if (!TestTrue(TEXT("Reimport the captured graph data"), ApplyScriptGraphs(*BP, StableGraphs, Problem)))
    {
        AddError(Problem.ToString());
        return false;
    }
    TestFalse(TEXT("Repeated graph import leaves the package clean"), Package->IsDirty());
    TestEqual(TEXT("Repeated graph import does not duplicate nodes"), Graph->Nodes.Num(), 3);

    // Existing scripts containing native clipboard text are still importable.
    TSet<UObject*> LegacyNodes;
    for (UEdGraphNode* Node : Graph->Nodes) LegacyNodes.Add(Node);
    FString LegacyText;
    FEdGraphUtilities::ExportNodesToText(LegacyNodes, LegacyText);
    auto Legacy = MakeShared<FJsonObject>();
    Legacy->SetStringField(TEXT("kind"), TEXT("function"));
    Legacy->SetStringField(TEXT("name"), TEXT("ReadValue"));
    Legacy->SetStringField(TEXT("nodes"), LegacyText.Replace(TEXT("NodePosX=240"), TEXT("NodePosX=320")));
    if (!TestTrue(TEXT("Import legacy clipboard text"), ApplyScriptGraphs(*BP, {MakeShared<FJsonValueObject>(Legacy)}, Problem)))
        AddError(Problem.ToString());
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintScriptGraphWindowsTest, "BlueprintScript.P4.GraphWindows",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBlueprintScriptGraphWindowsTest::RunTest(const FString&)
{
    using namespace BlueprintScript;
    const FString Name = TEXT("BP_GraphWindows_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    UPackage* Package = CreatePackage(*(TEXT("/Game/") + Name));
    UBlueprint* BP = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, *Name,
        BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    if (!TestNotNull(TEXT("Create Actor for graph window test"), BP)) return false;
    FEdGraphPinType CountType;
    CountType.PinCategory = UEdGraphSchema_K2::PC_Int;
    if (!TestTrue(TEXT("Create Count member"), FBlueprintEditorUtils::AddMemberVariable(BP, TEXT("Count"), CountType))) return false;
    if (!TestTrue(TEXT("Implement probe interface"), FBlueprintEditorUtils::ImplementNewInterface(BP,
        UBlueprintScriptProbe::StaticClass()->GetClassPathName()))) return false;
    FKismetEditorUtilities::CompileBlueprint(BP);

    const FString Source = TEXT(R"json([
        {"kind":"construction","name":"UserConstructionScript","nodes":{"Entry":{"type":"FunctionEntry"}}},
        {"kind":"event","name":"EventGraph","nodes":{
            "BeginPlay":{"type":"Event","owner":"UE.Actor","member":"ReceiveBeginPlay"},
            "Tick":{"type":"Event","owner":"UE.Actor","member":"ReceiveTick","pos":[0,256],"state":"disabled"},
            "Reset":{"type":"CustomEvent","member":"ResetCount","pos":[0,512],"pins":{"Amount":{"direction":"out","type":"BS.int32"}}},
            "CallReset":{"type":"CallFunction","member":"ResetCount","pos":[320,0],"defaults":{"Amount":7}},
            "WriteCount":{"type":"VariableSet","member":"Count","pos":[320,512]}
        },"links":{"BeginPlay.then":"CallReset.execute","Reset.then":"WriteCount.execute","Reset.Amount":"WriteCount.Count"}},
        {"kind":"interface","name":"ProbeInteract","owner":"UE.BlueprintScriptProbe","nodes":{
            "Entry":{"type":"FunctionEntry"},"ReadCount":{"type":"VariableGet","member":"Count","pos":[0,160]},
            "Add":{"type":"CallFunction","owner":"UE.KismetMathLibrary","member":"Add_IntInt","pos":[192,144]},
            "Positive":{"type":"CallFunction","owner":"UE.KismetMathLibrary","member":"Greater_IntInt","pos":[320,144]},
            "Branch":{"type":"IfThenElse","pos":[480,0]},
            "Return":{"type":"FunctionResult","pos":[720,0]},
            "ReturnZero":{"type":"FunctionResult","pos":[720,144]}
        },"links":{"Entry.then":"Branch.execute","Entry.Delta":"Add.B","ReadCount.Count":"Add.A",
            "Add.ReturnValue":["Positive.A","Return.ReturnValue"],"Positive.ReturnValue":"Branch.Condition",
            "Branch.then":"Return.execute","Branch.else":"ReturnZero.execute"}}
    ])json");
    TArray<TSharedPtr<FJsonValue>> Graphs;
    if (!TestTrue(TEXT("Decode graph tables"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Source), Graphs))) return false;
    FText Problem;
    if (!TestTrue(TEXT("Restore construction, event and interface graphs"), ApplyScriptGraphs(*BP, Graphs, Problem, true)))
    {
        AddError(Problem.ToString());
        return false;
    }
    auto* CDO = BP->GeneratedClass->GetDefaultObject();
    auto* BeginPlay = CDO->FindFunction(TEXT("ReceiveBeginPlay"));
    if (!TestNotNull(TEXT("Restore BeginPlay"), BeginPlay)) return false;
    CDO->ProcessEvent(BeginPlay, nullptr);
    auto* Count = FindFProperty<FIntProperty>(BP->GeneratedClass, TEXT("Count"));
    if (!TestNotNull(TEXT("Find reflected Count member"), Count)) return false;
    TestEqual(TEXT("Event calls the custom event and passes its input"), Count->GetPropertyValue_InContainer(CDO), 7);
    TestEqual(TEXT("Interface function uses its own graph"), IBlueprintScriptProbe::Execute_ProbeInteract(CDO, 5), 12);
    TestEqual(TEXT("Interface function follows the second return path"), IBlueprintScriptProbe::Execute_ProbeInteract(CDO, -8), 0);

    auto Captured = CaptureGraphData(*BP);
    for (const auto& Value : Captured)
    {
        const auto Data = Value->AsObject();
        const TSharedPtr<FJsonObject>* Table = nullptr;
        if (!TestTrue(TEXT("Capture structured ") + Data->GetStringField(TEXT("name")), Data->TryGetObjectField(TEXT("nodes"), Table))) continue;
        if (Data->GetStringField(TEXT("kind")) == TEXT("construction"))
        {
            TestEqual(TEXT("Construction Script contains only Entry"), (*Table)->Values.Num(), 1);
            TestEqual(TEXT("Minimal construction entry has only type"), (*Table)->GetObjectField(TEXT("Entry"))->Values.Num(), 1);
        }
        if (Data->GetStringField(TEXT("kind")) == TEXT("event"))
        {
            TestEqual(TEXT("EventGraph contains all its event entries and calls"), (*Table)->Values.Num(), 5);
            TestTrue(TEXT("Custom event retains its user-defined input"), (*Table)->GetObjectField(TEXT("Reset"))->HasField(TEXT("pins")));
        }
    }
    Package->SetDirtyFlag(false);
    if (!TestTrue(TEXT("Reapply every captured window"), ApplyScriptGraphs(*BP, Captured, Problem)))
    {
        AddError(Problem.ToString());
        return false;
    }
    TestFalse(TEXT("Unchanged graph tables leave the asset clean"), Package->IsDirty());

    auto Bad = Graphs[1]->AsObject();
    Bad->GetObjectField(TEXT("links"))->SetStringField(TEXT("Reset.then"), TEXT("WriteCount.unknown"));
    if (!TestFalse(TEXT("Reject missing pin"), ApplyScriptGraphs(*BP, Graphs, Problem))) return false;
    TestTrue(TEXT("Report exact connection"), Problem.ToString().Contains(TEXT("WriteCount.unknown")));
    TestFalse(TEXT("Invalid graph validation leaves asset clean"), Package->IsDirty());
    return !HasAnyErrors();
}

#endif
