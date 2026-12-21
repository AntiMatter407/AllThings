#if WITH_DEV_AUTOMATION_TESTS

#include "ActorScript.h"
#include "BlueprintScriptSettings.h"
#include "ScriptDocument.h"
#include "ScriptFunctions.h"
#include "ScriptVariables.h"
#include "Dom/JsonObject.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "GameFramework/Actor.h"
#include "K2Node_CallFunction.h"
#include "K2Node_FunctionEntry.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintScriptFunctionsTest, "BlueprintScript.P4.Functions",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBlueprintScriptFunctionsTest::RunTest(const FString&)
{
    using namespace BlueprintScript;
    const FString Name = TEXT("BP_Functions_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString Asset = TEXT("/Game/") + Name;
    UPackage* Package = CreatePackage(*Asset);
    UBlueprint* BP = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, *Name,
        BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    if (!TestNotNull(TEXT("Create test Blueprint"), BP)) return false;

    const FString Current = TEXT("@BS.Blueprint()\nclass Test extends UE.Actor {\n");
    const FString Added = Current +
        TEXT("\t@BS.Function({ category: 'Health' })\n")
        TEXT("\tGetHealth(amount: BS.int32): BS.int32 { return amount; }\n}\n");
    const FString AddedBody = Added.Left(Added.Len() - 2);
    FText Problem;
    TGuardValue<FString> Root(GetMutableDefault<UBlueprintScriptSettings>()->ScriptRoot.Path,
        TEXT("Saved/BlueprintScriptTests"));
    TGuardValue<FString> Suffix(GetMutableDefault<UBlueprintScriptSettings>()->ScriptSuffix, TEXT("Script"));
    const FString RelativePath = TEXT("Saved/BlueprintScriptTests/") + Name + TEXT("_Script.ts");
    const FString SourceFile = FPaths::ProjectDir() / RelativePath;
    if (!FFileHelper::SaveStringToFile(Added, *SourceFile)) return false;
    ON_SCOPE_EXIT { IFileManager::Get().Delete(*SourceFile); };

    FScriptDocument Document;
    Document.Open(RelativePath);
    if (!TestTrue(TEXT("Open function script"), Document.bLoaded && Document.Text == Added)) return false;
    Document.Text = Added + TEXT("\nconst bad = ;");
    TestTrue(TEXT("Syntax errors retain draft"), !CheckScriptDraft(*BP, Document) && Document.Dirty() && !Document.Problem.IsEmpty());
    Document.Text = Added.Replace(TEXT("BS.int32"), TEXT("UE.MissingType"));
    TestTrue(TEXT("Reject unsupported function signature"), !CheckScriptDraft(*BP, Document) && !Document.Problem.IsEmpty());
    Document.Text = Added + TEXT("\n");
    if (!CheckScriptDraft(*BP, Document)) { AddError(Document.Problem.ToString()); return false; }
    TestNull(TEXT("Preview leaves live class alone"), BP->GeneratedClass->FindFunctionByName(TEXT("GetHealth")));
    Document.Text = Added;
    if (!TestTrue(TEXT("Load function through actor script sync"), SyncActor(*BP, Document, EActorTransfer::Load)))
    {
        AddError(Document.Problem.ToString());
        return false;
    }

    TSharedPtr<FJsonObject> Plan;
    FJsonObject FunctionState;
    AddFunctionState(*BP, FunctionState);
    const auto& StateRows = FunctionState.GetArrayField(TEXT("functions"));
    bool bFoundManagedFunction = false;
    for (const TSharedPtr<FJsonValue>& Value : StateRows)
    {
        const auto State = Value->AsObject();
        const FString StateName = State->GetStringField(TEXT("name"));
        if (StateName == TEXT("GetHealth")) bFoundManagedFunction = State->GetBoolField(TEXT("managed"));
    }
    TestTrue(TEXT("New script function is remembered as managed"), bFoundManagedFunction);

    UEdGraph* FunctionGraph = nullptr;
    for (UEdGraph* Graph : BP->FunctionGraphs)
        if (Graph && Graph->GetFName() == TEXT("GetHealth")) FunctionGraph = Graph;
    if (!TestNotNull(TEXT("Find created function graph"), FunctionGraph)) return false;
    const FGuid StableId = FunctionGraph->GraphGuid;
    TestTrue(TEXT("Function graph has a stable identity"), StableId.IsValid());
    UFunction* GeneratedFunction = BP->GeneratedClass->FindFunctionByName(TEXT("GetHealth"));
    if (!TestNotNull(TEXT("Compile reflected function"), GeneratedFunction)) return false;
    TestNotNull(TEXT("Compile reflected input pin"), GeneratedFunction->FindPropertyByName(TEXT("amount")));
    TestNotNull(TEXT("Compile reflected return pin"), GeneratedFunction->FindPropertyByName(UEdGraphSchema_K2::PN_ReturnValue));

    const FString Renamed = Current +
        TEXT("\t@BS.Function({ category: 'Health', renameFrom: 'GetHealth' })\n")
        TEXT("\tReadHealth(amount: BS.int32): BS.int32 { return amount; }\n}\n");
    if (!TestTrue(TEXT("Plan function rename"), PlanSource(*BP, AddedBody, Renamed, true, Plan, Problem)))
    {
        AddError(Problem.ToString());
        return false;
    }
    const auto& RenamedRows = Plan->GetArrayField(TEXT("functions"));
    const auto& NoRenamedRemovals = Plan->GetArrayField(TEXT("removedFunctions"));
    if (!TestTrue(TEXT("Rename function graph"), ApplyScriptFunctions(*BP, RenamedRows, NoRenamedRemovals, true, Problem)))
    {
        AddError(Problem.ToString());
        return false;
    }
    RememberFunctions(*BP, &RenamedRows);
    FunctionGraph = nullptr;
    for (UEdGraph* Graph : BP->FunctionGraphs)
        if (Graph && Graph->GetFName() == TEXT("ReadHealth")) FunctionGraph = Graph;
    if (!TestNotNull(TEXT("Find renamed function graph"), FunctionGraph)) return false;
    TestEqual(TEXT("Rename preserves GraphGuid"), FunctionGraph->GraphGuid, StableId);

    UFunction* ReadHealth = BP->GeneratedClass->FindFunctionByName(TEXT("ReadHealth"));
    if (!TestNotNull(TEXT("Find renamed UFunction"), ReadHealth)) return false;
    UEdGraph* CallerGraph = FBlueprintEditorUtils::CreateNewGraph(BP, TEXT("FunctionReference"),
        UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
    FBlueprintEditorUtils::AddFunctionGraph<UClass>(BP, CallerGraph, true, nullptr);
    auto* Call = NewObject<UK2Node_CallFunction>(CallerGraph);
    CallerGraph->AddNode(Call, false, false);
    Call->CreateNewGuid();
    Call->SetFromFunction(ReadHealth);
    Call->AllocateDefaultPins();
    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(BP);

    const FString Deleted = Current + TEXT("}\n");
    const FString RenamedBody = Renamed.Left(Renamed.Len() - 2);
    if (!TestTrue(TEXT("Plan function deletion"), PlanSource(*BP, RenamedBody, Deleted, true, Plan, Problem)))
    {
        AddError(Problem.ToString());
        return false;
    }
    const auto& DeletedRows = Plan->GetArrayField(TEXT("functions"));
    const auto& RemovedRows = Plan->GetArrayField(TEXT("removedFunctions"));
    TestFalse(TEXT("Keep referenced Blueprint function"),
        ApplyScriptFunctions(*BP, DeletedRows, RemovedRows, true, Problem));
    TestTrue(TEXT("Report reference protection"), Problem.ToString().Contains(TEXT("referenced")));

    FBlueprintEditorUtils::RemoveGraph(BP, CallerGraph, EGraphRemoveFlags::MarkTransient);
    if (!TestTrue(TEXT("Delete unreferenced Blueprint function"),
        ApplyScriptFunctions(*BP, DeletedRows, RemovedRows, true, Problem)))
    {
        AddError(Problem.ToString());
        return false;
    }
    TestNull(TEXT("Deleted UFunction is removed"), BP->GeneratedClass->FindFunctionByName(TEXT("ReadHealth")));

    TSharedPtr<FJsonObject> Declaration;
    if (!TestTrue(TEXT("Read offline function declaration"), ReadBlueprintDeclaration(Added, Declaration, Problem)))
    {
        AddError(Problem.ToString());
        return false;
    }
    if (!TestTrue(TEXT("Create function from offline schema"), ApplyScriptFunctions(*BP,
        Declaration->GetArrayField(TEXT("functions")), {}, true, Problem)))
    {
        AddError(Problem.ToString());
        return false;
    }
    TestNotNull(TEXT("Offline schema creates a callable UFunction"), BP->GeneratedClass->FindFunctionByName(TEXT("GetHealth")));
    UEdGraph* RecreatedGraph = nullptr;
    for (UEdGraph* Graph : BP->FunctionGraphs)
        if (Graph && Graph->GetFName() == TEXT("GetHealth")) RecreatedGraph = Graph;
    if (TestNotNull(TEXT("Find recreated function graph"), RecreatedGraph))
        TestNotEqual(TEXT("A deleted function receives a new identity when recreated"), RecreatedGraph->GraphGuid, StableId);
    if (!RecreatedGraph) return false;
    TArray<UK2Node_FunctionEntry*> Entries;
    RecreatedGraph->GetNodesOfClass(Entries);
    if (!TestEqual(TEXT("Find unique function entry"), Entries.Num(), 1)) return false;
    FEdGraphPinType BonusType;
    BonusType.PinCategory = UEdGraphSchema_K2::PC_Int;
    if (!TestNotNull(TEXT("Add parameter in the Blueprint graph"),
        Entries[0]->CreateUserDefinedPin(TEXT("bonus"), BonusType, EGPD_Output))) return false;
    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(BP);
    Document.Text = Added;
    FKismetEditorUtilities::CompileBlueprint(BP);
    if (!SyncActor(*BP, Document, EActorTransfer::Export))
    {
        AddError(Document.Problem.ToString());
        return false;
    }
    TestTrue(TEXT("Export Blueprint signature and retain the handwritten body"),
        Document.Text.Contains(TEXT("bonus: BS.int32")) && Document.Text.Contains(TEXT("return amount;")));
    if (!ReadBlueprintDeclaration(Document.Text, Declaration, Problem))
    {
        AddError(Problem.ToString());
        return false;
    }
    const FString RebuildName = Name + TEXT("_Rebuilt");
    UBlueprint* Rebuilt = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(),
        CreatePackage(*(TEXT("/Game/") + RebuildName)), *RebuildName, BPTYPE_Normal,
        UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    if (!TestNotNull(TEXT("Create independent Blueprint for signature reimport"), Rebuilt)) return false;
    ON_SCOPE_EXIT { Rebuilt->GetOutermost()->SetDirtyFlag(false); };
    if (!ApplyScriptFunctions(*Rebuilt, Declaration->GetArrayField(TEXT("functions")), {}, true, Problem))
    {
        AddError(Problem.ToString());
        return false;
    }
    const auto* RebuiltFunction = Rebuilt->GeneratedClass->FindFunctionByName(TEXT("GetHealth"));
    if (!TestNotNull(TEXT("Reimport reflected function"), RebuiltFunction)) return false;
    TestNotNull(TEXT("Reimport Blueprint-authored input"), FindFProperty<FIntProperty>(RebuiltFunction, TEXT("bonus")));
    return !HasAnyErrors();
}

#endif
