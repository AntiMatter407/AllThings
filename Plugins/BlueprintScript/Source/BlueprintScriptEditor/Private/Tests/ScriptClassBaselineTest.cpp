#if WITH_DEV_AUTOMATION_TESTS

#include "ActorScript.h"
#include "BlueprintCreation.h"
#include "BlueprintScriptSettings.h"
#include "ScriptBinding.h"
#include "ScriptDocument.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SimpleConstructionScript.h"
#include "GameFramework/Actor.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "PackageTools.h"
#include "ScriptFunctions.h"
#include "Dom/JsonObject.h"
#include "UObject/UnrealType.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

namespace BlueprintScriptClassBaseline
{
    static FString GraphSummary(const UBlueprint& BP, const UEdGraph& Graph)
    {
        TArray<FString> Nodes;
        for (const UEdGraphNode* Node : Graph.Nodes)
            if (Node) Nodes.Add(Node->GetClass()->GetName());
        Nodes.Sort();
        return Graph.GetName() + TEXT(":") + Graph.GetClass()->GetName() + TEXT(":") + FString::Join(Nodes, TEXT(","));
    }

    static FString BlueprintSummary(const UBlueprint& BP)
    {
        TArray<FString> Parts;
        Parts.Add(TEXT("parent=") + (BP.ParentClass ? BP.ParentClass->GetPathName() : FString(TEXT("null"))));
        Parts.Add(FString::Printf(TEXT("type=%d"), static_cast<int32>(BP.BlueprintType)));
        Parts.Add(FString::Printf(TEXT("status=%d"), static_cast<int32>(BP.Status)));
        Parts.Add(FString::Printf(TEXT("gen=%d"), BP.GeneratedClass ? 1 : 0));
        Parts.Add(FString::Printf(TEXT("skel=%d"), BP.SkeletonGeneratedClass ? 1 : 0));
        Parts.Add(FString::Printf(TEXT("cdo=%d"), BP.GeneratedClass && BP.GeneratedClass->GetDefaultObject() ? 1 : 0));
        Parts.Add(FString::Printf(TEXT("scs=%d"), BP.SimpleConstructionScript ? 1 : 0));
        Parts.Add(FString::Printf(TEXT("scsRoots=%d"), BP.SimpleConstructionScript ? BP.SimpleConstructionScript->GetRootNodes().Num() : -1));
        Parts.Add(FString::Printf(TEXT("scsNodes=%d"), BP.SimpleConstructionScript ? BP.SimpleConstructionScript->GetAllNodes().Num() : -1));
        Parts.Add(FString::Printf(TEXT("scsDefaultRoot=%d"),
            BP.SimpleConstructionScript && BP.SimpleConstructionScript->GetDefaultSceneRootNode() ? 1 : 0));
        Parts.Add(FString::Printf(TEXT("functionGraphs=%d"), BP.FunctionGraphs.Num()));
        Parts.Add(FString::Printf(TEXT("ubergraphs=%d"), BP.UbergraphPages.Num()));
        Parts.Add(FString::Printf(TEXT("lastEdited=%d"), BP.LastEditedDocuments.Num()));
        Parts.Add(FString::Printf(TEXT("vars=%d"), BP.NewVariables.Num()));
        Parts.Add(FString::Printf(TEXT("interfaces=%d"), BP.ImplementedInterfaces.Num()));
        Parts.Add(TEXT("desc=") + BP.BlueprintDescription);
        Parts.Add(TEXT("cat=") + BP.BlueprintCategory);
        Parts.Add(FString::Printf(TEXT("abstract=%d,const=%d,deprecated=%d"),
            BP.bGenerateAbstractClass ? 1 : 0, BP.bGenerateConstClass ? 1 : 0, BP.bDeprecate ? 1 : 0));
        for (const UEdGraph* Graph : BP.FunctionGraphs)
            if (Graph) Parts.Add(TEXT("F:") + GraphSummary(BP, *Graph));
        for (const UEdGraph* Graph : BP.UbergraphPages)
            if (Graph) Parts.Add(TEXT("U:") + GraphSummary(BP, *Graph));
        for (const FEditedDocumentInfo& Entry : BP.LastEditedDocuments)
        {
            if (UObject* Obj = Entry.EditedObjectPath.TryLoad())
                Parts.Add(TEXT("E:") + Obj->GetClass()->GetName() + TEXT("/") + Obj->GetName());
            else
                Parts.Add(TEXT("E:") + Entry.EditedObjectPath.ToString());
        }
        return FString::Join(Parts, TEXT(" | "));
    }

    static UBlueprint* NewActorBlueprint(const FString& PackageName, const FString& Name)
    {
        UPackage* Package = CreatePackage(*PackageName);
        return FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, *Name,
            BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    }

    static UEdGraph* AddNativeFunction(UBlueprint& BP, FName Name, bool bTyped)
    {
        UEdGraph* Graph = FBlueprintEditorUtils::CreateNewGraph(&BP, Name,
            UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
        FBlueprintEditorUtils::AddFunctionGraph<UClass>(&BP, Graph, true, nullptr);
        if (bTyped)
        {
            TArray<UK2Node_FunctionEntry*> Entries;
            Graph->GetNodesOfClass(Entries);
            if (Entries.Num() == 1)
            {
                FEdGraphPinType Int;
                Int.PinCategory = UEdGraphSchema_K2::PC_Int;
                Entries[0]->CreateUserDefinedPin(TEXT("delta"), Int, EGPD_Output);
                if (auto* Result = FBlueprintEditorUtils::FindOrCreateFunctionResultNode(Entries[0]))
                    Result->CreateUserDefinedPin(UEdGraphSchema_K2::PN_ReturnValue, Int, EGPD_Input);
            }
        }
        FKismetEditorUtilities::CompileBlueprint(&BP);
        return Graph;
    }

    static FString PersistAsset(const FString& Name)
    {
        return TEXT("/Game/BlueprintScriptClassBaseline/") + Name;
    }

    static FString PersistPackageFile(const FString& Name)
    {
        return FPackageName::LongPackageNameToFilename(PersistAsset(Name), FPackageName::GetAssetPackageExtension());
    }

    static FString PersistScriptRelative(const FString& Name)
    {
        return TEXT("Saved/BlueprintScriptClassBaseline/BlueprintScriptClassBaseline/") + Name + TEXT("_Script.ts");
    }

    static FString PersistTokenFile()
    {
        return FPaths::ProjectSavedDir() / TEXT("BlueprintScriptClassBaseline.token");
    }

    static bool SavePersistent(UBlueprint& BP, const FString& Name)
    {
        const FString File = PersistPackageFile(Name);
        IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
        FSavePackageArgs Args;
        Args.TopLevelFlags = RF_Public | RF_Standalone;
        return UPackage::SavePackage(BP.GetOutermost(), &BP, *File, Args);
    }

    static TSharedPtr<FJsonValue> FunctionRow(const FString& Name, const FString& ReturnType, const FGuid& Id)
    {
        auto Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("name"), Name);
        Row->SetStringField(TEXT("returnType"), ReturnType);
        Row->SetStringField(TEXT("category"), TEXT("Baseline"));
        Row->SetStringField(TEXT("id"), Id.IsValid() ? Id.ToString(EGuidFormats::Digits) : FString());
        auto Parameter = MakeShared<FJsonObject>();
        Parameter->SetStringField(TEXT("name"), TEXT("amount"));
        Parameter->SetStringField(TEXT("type"), TEXT("BS.int32"));
        Row->SetArrayField(TEXT("parameters"), {MakeShared<FJsonValueObject>(Parameter)});
        return MakeShared<FJsonValueObject>(Row);
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintScriptClassBaselineTest,
    "BlueprintScript.P4.ClassBaseline",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBlueprintScriptClassBaselineTest::RunTest(const FString&)
{
    using namespace BlueprintScript;
    using namespace BlueprintScriptClassBaseline;
    const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString NativeName = TEXT("BP_Native_") + Id;
    UBlueprint* Native = NewActorBlueprint(TEXT("/Game/ClassBaseline/") + NativeName, NativeName);
    if (!TestNotNull(TEXT("Native empty Actor"), Native)) return false;
    FKismetEditorUtilities::CompileBlueprint(Native);
    const FString NativeSummary = BlueprintSummary(*Native);
    TestTrue(TEXT("Native empty Actor baseline"),
        NativeSummary.Contains(TEXT("scsDefaultRoot=1")) &&
        NativeSummary.Contains(TEXT("F:UserConstructionScript:EdGraph:K2Node_FunctionEntry")) &&
        NativeSummary.Contains(TEXT("U:EventGraph:EdGraph:K2Node_Event,K2Node_Event,K2Node_Event")) &&
        NativeSummary.Contains(TEXT("lastEdited=3")));

    TGuardValue<FString> Root(GetMutableDefault<UBlueprintScriptSettings>()->ScriptRoot.Path, TEXT("Saved/ClassBaseline"));
    TGuardValue<FString> Suffix(GetMutableDefault<UBlueprintScriptSettings>()->ScriptSuffix, TEXT("Script"));
    const FString ScriptName = TEXT("BP_Script_") + Id;
    const FString ScriptAsset = TEXT("/Game/ClassBaseline/") + ScriptName;
    const FString ScriptClass = ScriptName + TEXT("_Script");
    const FString ScriptPath = TEXT("Saved/ClassBaseline/ClassBaseline/") + ScriptClass + TEXT(".ts");
    const FString ScriptFile = FPaths::ProjectDir() / ScriptPath;
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(ScriptFile), true);
    const FString Minimal = FString::Printf(
        TEXT("import * as UE from \"ue\";\nimport { BS } from \"blueprintscript\";\n\n"
             "@BS.Blueprint()\nexport default class %s extends UE.Actor {\n}\n"), *ScriptClass);
    if (!TestTrue(TEXT("Write empty Actor source"), FFileHelper::SaveStringToFile(Minimal, *ScriptFile))) return false;
    ON_SCOPE_EXIT
    {
        IFileManager::Get().Delete(*ScriptFile);
        if (UPackage* Package = FindPackage(nullptr, *ScriptAsset)) Package->SetDirtyFlag(false);
        if (UPackage* Package = Native->GetOutermost()) Package->SetDirtyFlag(false);
    };
    TSet<FString> Packages;
    Packages.Add(ScriptAsset);
    TArray<UBlueprint*> Work;
    TMap<FString, FString> NewSources;
    if (!TestTrue(TEXT("Create empty Actor from script"),
        PrepareBlueprints(Packages, true, Work, NewSources)))
    {
        return false;
    }
    if (!TestEqual(TEXT("Created one Blueprint"), Work.Num(), 1)) return false;
    UBlueprint* Script = Work[0];
    FKismetEditorUtilities::CompileBlueprint(Script);
    const FString ScriptSummary = BlueprintSummary(*Script);
    TestEqual(TEXT("Minimal script creation matches native baseline"), ScriptSummary, NativeSummary);

    const FString FuncName = TEXT("BP_NativeFunc_") + Id;
    UBlueprint* NativeFunc = NewActorBlueprint(TEXT("/Game/ClassBaseline/") + FuncName, FuncName);
    if (!TestNotNull(TEXT("Native function Blueprint"), NativeFunc)) return false;
    UEdGraph* Function = FBlueprintEditorUtils::CreateNewGraph(NativeFunc, TEXT("FirstHandBuilt"),
        UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
    if (!TestNotNull(TEXT("First function graph"), Function)) return false;
    FBlueprintEditorUtils::AddFunctionGraph<UClass>(NativeFunc, Function, true, nullptr);
    FKismetEditorUtilities::CompileBlueprint(NativeFunc);
    {
        TArray<UK2Node_FunctionResult*> Results;
        Function->GetNodesOfClass(Results);
        TestEqual(TEXT("Native void function has no result node"), Results.Num(), 0);
        TestNotNull(TEXT("Native first function compiles"), NativeFunc->GeneratedClass->FindFunctionByName(TEXT("FirstHandBuilt")));
    }

    const FString CanonicalName = TEXT("BP_Canonical_") + Id;
    const FString CanonicalAsset = TEXT("/Game/ClassBaseline/") + CanonicalName;
    const FString CanonicalClass = CanonicalName + TEXT("_Script");
    const FString CanonicalPath = TEXT("Saved/ClassBaseline/ClassBaseline/") + CanonicalClass + TEXT(".ts");
    const FString CanonicalFile = FPaths::ProjectDir() / CanonicalPath;
    FString Canonical = ActorSource(*Native, NativeName + TEXT("_Script"));
    Canonical.ReplaceInline(*(NativeName + TEXT("_Script")), *CanonicalClass);
    if (!TestTrue(TEXT("Write canonical empty source"), FFileHelper::SaveStringToFile(Canonical, *CanonicalFile))) return false;
    ON_SCOPE_EXIT
    {
        IFileManager::Get().Delete(*CanonicalFile);
        if (UPackage* Package = FindPackage(nullptr, *CanonicalAsset)) Package->SetDirtyFlag(false);
    };
    TSet<FString> CanonicalPackages;
    CanonicalPackages.Add(CanonicalAsset);
    TArray<UBlueprint*> CanonicalWork;
    TMap<FString, FString> CanonicalSources;
    TestTrue(TEXT("Create empty Actor from canonical script"),
        PrepareBlueprints(CanonicalPackages, true, CanonicalWork, CanonicalSources));
    if (CanonicalWork.Num() == 1)
    {
        FKismetEditorUtilities::CompileBlueprint(CanonicalWork[0]);
        TestEqual(TEXT("Canonical creation matches native"), BlueprintSummary(*CanonicalWork[0]), NativeSummary);
    }

    const FString FuncScriptName = TEXT("BP_ScriptFunc_") + Id;
    const FString FuncAsset = TEXT("/Game/ClassBaseline/") + FuncScriptName;
    const FString FuncScriptClass = FuncScriptName + TEXT("_Script");
    const FString FuncPath = TEXT("Saved/ClassBaseline/ClassBaseline/") + FuncScriptClass + TEXT(".ts");
    const FString FuncFile = FPaths::ProjectDir() / FuncPath;
    FString FuncSource = ActorSource(*NativeFunc, FuncName + TEXT("_Script"));
    FuncSource.ReplaceInline(*(FuncName + TEXT("_Script")), *FuncScriptClass);
    if (!TestTrue(TEXT("Write first function source"), FFileHelper::SaveStringToFile(FuncSource, *FuncFile))) return false;
    ON_SCOPE_EXIT
    {
        IFileManager::Get().Delete(*FuncFile);
        if (UPackage* Package = FindPackage(nullptr, *FuncAsset)) Package->SetDirtyFlag(false);
    };
    TSet<FString> FuncPackages;
    FuncPackages.Add(FuncAsset);
    TArray<UBlueprint*> FuncWork;
    TMap<FString, FString> FuncSources;
    const bool bCreatedFunc = PrepareBlueprints(FuncPackages, true, FuncWork, FuncSources);
    TestTrue(TEXT("Create empty Actor with first function from script"), bCreatedFunc);
    if (bCreatedFunc && FuncWork.Num() == 1)
    {
        UBlueprint* ScriptFunc = FuncWork[0];
        FKismetEditorUtilities::CompileBlueprint(ScriptFunc);
        TestTrue(TEXT("First function creation preserves class baseline"),
            BlueprintSummary(*ScriptFunc).Contains(TEXT("F:FirstHandBuilt:EdGraph:K2Node_FunctionEntry")));
        TestNotNull(TEXT("First function compiles"), ScriptFunc->GeneratedClass->FindFunctionByName(TEXT("FirstHandBuilt")));
        FString ScriptSource = ActorSource(*ScriptFunc, FuncScriptClass);
        TestEqual(TEXT("First function round trip is byte stable"), ScriptSource,
            ActorSource(*NativeFunc, FuncName + TEXT("_Script")).Replace(*(FuncName + TEXT("_Script")), *FuncScriptClass));
    }

    const FString TypedFuncName = TEXT("BP_NativeTyped_") + Id;
    UBlueprint* NativeTyped = NewActorBlueprint(TEXT("/Game/ClassBaseline/") + TypedFuncName, TypedFuncName);
    if (!TestNotNull(TEXT("Native typed function Blueprint"), NativeTyped)) return false;
    AddNativeFunction(*NativeTyped, TEXT("FirstTyped"), true);
    const FString TypedScriptName = TEXT("BP_ScriptTyped_") + Id;
    const FString TypedAsset = TEXT("/Game/ClassBaseline/") + TypedScriptName;
    const FString TypedClass = TypedScriptName + TEXT("_Script");
    const FString TypedPath = TEXT("Saved/ClassBaseline/ClassBaseline/") + TypedClass + TEXT(".ts");
    const FString TypedFile = FPaths::ProjectDir() / TypedPath;
    FString TypedSource = ActorSource(*NativeTyped, TypedFuncName + TEXT("_Script"));
    TypedSource.ReplaceInline(*(TypedFuncName + TEXT("_Script")), *TypedClass);
    if (!TestTrue(TEXT("Write typed function source"), FFileHelper::SaveStringToFile(TypedSource, *TypedFile))) return false;
    ON_SCOPE_EXIT
    {
        IFileManager::Get().Delete(*TypedFile);
        if (UPackage* Package = FindPackage(nullptr, *TypedAsset)) Package->SetDirtyFlag(false);
    };
    TSet<FString> TypedPackages;
    TypedPackages.Add(TypedAsset);
    TArray<UBlueprint*> TypedWork;
    TMap<FString, FString> TypedSources;
    TestTrue(TEXT("Create typed function Actor from script"),
        PrepareBlueprints(TypedPackages, true, TypedWork, TypedSources));
    if (TypedWork.Num() == 1)
    {
        UBlueprint* ScriptTyped = TypedWork[0];
        FKismetEditorUtilities::CompileBlueprint(ScriptTyped);
        TestEqual(TEXT("Typed function creation matches native graph"),
            BlueprintSummary(*ScriptTyped), BlueprintSummary(*NativeTyped));
        UFunction* TypedFunction = ScriptTyped->GeneratedClass->FindFunctionByName(TEXT("FirstTyped"));
        if (TestNotNull(TEXT("Typed function compiles"), TypedFunction))
        {
            TestNotNull(TEXT("Typed function input"), TypedFunction->FindPropertyByName(TEXT("delta")));
            TestNotNull(TEXT("Typed function return"), TypedFunction->FindPropertyByName(UEdGraphSchema_K2::PN_ReturnValue));
        }
        const FString ScriptTypedSource = ActorSource(*ScriptTyped, TypedClass);
        TestEqual(TEXT("Typed function round trip is byte stable"), ScriptTypedSource, TypedSource);
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintScriptClassBaselineWrite,
    "BlueprintScript.Regression.ClassBaseline.Write",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBlueprintScriptClassBaselineWrite::RunTest(const FString&)
{
    using namespace BlueprintScript;
    using namespace BlueprintScriptClassBaseline;
    const FString ScriptRootName = TEXT("Saved/BlueprintScriptClassBaseline");
    TGuardValue<FString> Root(GetMutableDefault<UBlueprintScriptSettings>()->ScriptRoot.Path, ScriptRootName);
    TGuardValue<FString> Suffix(GetMutableDefault<UBlueprintScriptSettings>()->ScriptSuffix, TEXT("Script"));
    auto& Files = IFileManager::Get();
    FString PreviousToken;
    if (FFileHelper::LoadFileToString(PreviousToken, *PersistTokenFile()) && !PreviousToken.IsEmpty())
    {
        Files.Delete(*PersistPackageFile(TEXT("NativeEmpty_") + PreviousToken), false, true);
        Files.Delete(*PersistPackageFile(TEXT("NativeFirstFunction_") + PreviousToken), false, true);
        Files.Delete(*PersistPackageFile(TEXT("ScriptFirstFunction_") + PreviousToken), false, true);
        Files.Delete(*(FPaths::ProjectDir() / PersistScriptRelative(TEXT("ScriptFirstFunction_") + PreviousToken)), false, true);
    }
    Files.Delete(*PersistTokenFile(), false, true);
    const FString Token = FGuid::NewGuid().ToString(EGuidFormats::Digits);

    const FString EmptyName = TEXT("NativeEmpty_") + Token;
    UBlueprint* Empty = NewActorBlueprint(PersistAsset(EmptyName), EmptyName);
    if (!TestNotNull(TEXT("Create native empty Blueprint"), Empty)) return false;
    FKismetEditorUtilities::CompileBlueprint(Empty);
    if (!TestTrue(TEXT("Save native empty Blueprint"), SavePersistent(*Empty, EmptyName))) return false;

    const FString NativeFunctionName = TEXT("NativeFirstFunction_") + Token;
    UBlueprint* NativeFunction = NewActorBlueprint(PersistAsset(NativeFunctionName), NativeFunctionName);
    if (!TestNotNull(TEXT("Create native first-function Blueprint"), NativeFunction)) return false;
    AddNativeFunction(*NativeFunction, TEXT("FirstNative"), true);
    if (!TestTrue(TEXT("Save native first-function Blueprint"), SavePersistent(*NativeFunction, NativeFunctionName))) return false;

    const FString ScriptName = TEXT("ScriptFirstFunction_") + Token;
    const FString ScriptClass = ScriptName + TEXT("_Script");
    const FString Source = FString::Printf(
        TEXT("import * as UE from \"ue\";\nimport { BS } from \"blueprintscript\";\n\n"
             "@BS.Blueprint()\n"
             "@BS.ClassSettings({description: \"Class baseline\", category: \"Checks\", abstract: true, constant: true, deprecated: true})\n"
             "export default class %s extends UE.Actor {\n\n"
             "\t@BS.Function({ category: \"Health\" })\n"
             "\tFirstScript(amount: BS.int32): BS.int32 {\n"
             "\t\tthrow new Error(\"Implement FirstScript in TypeScript\");\n"
             "\t}\n}\n"), *ScriptClass);
    const FString Relative = PersistScriptRelative(ScriptName);
    const FString File = FPaths::ProjectDir() / Relative;
    if (!TestTrue(TEXT("Write script baseline source"), FFileHelper::SaveStringToFile(Source, *File))) return false;
    TSet<FString> Packages;
    Packages.Add(PersistAsset(ScriptName));
    TArray<UBlueprint*> Work;
    TMap<FString, FString> NewSources;
    FText Problem;
    if (!TestTrue(TEXT("Create Blueprint from class baseline script"),
        PrepareBlueprints(Packages, true, Work, NewSources)))
    {
        AddError(Problem.ToString());
        return false;
    }
    if (!TestEqual(TEXT("Created one scripted Blueprint"), Work.Num(), 1)) return false;
    UBlueprint* Script = Work[0];
    FScriptDocument Doc;
    Doc.Path = Relative;
    if (!TestTrue(TEXT("Reload script for creation import"), Doc.Reload(false))) return false;
    FString After;
    bool bChanged = false;
    if (!TestTrue(TEXT("Import class baseline script"), ImportActor(*Script, Doc, FString(), After, bChanged)))
    {
        AddError(Doc.Problem.ToString());
        return false;
    }
    FKismetEditorUtilities::CompileBlueprint(Script);
    const FString Canonical = ActorSource(*Script, ScriptClass);
    if (!TestTrue(TEXT("Write canonical script"), FFileHelper::SaveStringToFile(Canonical, *File))) return false;
    if (!TestTrue(TEXT("Save scripted first-function Blueprint"), SavePersistent(*Script, ScriptName))) return false;
    TestTrue(TEXT("Created script has class settings"),
        Script->BlueprintDescription == TEXT("Class baseline") && Script->BlueprintCategory == TEXT("Checks") &&
        Script->bGenerateAbstractClass && Script->bGenerateConstClass && Script->bDeprecate);
    if (!TestTrue(TEXT("Write class baseline token"), FFileHelper::SaveStringToFile(Token, *PersistTokenFile()))) return false;
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintScriptFunctionResultShapeTest,
    "BlueprintScript.P4.ClassFunctionResultShape",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBlueprintScriptFunctionResultShapeTest::RunTest(const FString&)
{
    using namespace BlueprintScript;
    using namespace BlueprintScriptClassBaseline;
    const FString Name = TEXT("BP_FunctionResultShape_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    UBlueprint* BP = NewActorBlueprint(TEXT("/Game/ClassBaseline/") + Name, Name);
    if (!TestNotNull(TEXT("Create function result shape Blueprint"), BP)) return false;
    FText Problem;
    auto FindGraph = [&]()
    {
        for (UEdGraph* Graph : BP->FunctionGraphs)
            if (Graph && Graph->GetFName() == TEXT("ShapeFunction")) return Graph;
        return static_cast<UEdGraph*>(nullptr);
    };
    if (!TestTrue(TEXT("Create typed function"), ApplyScriptFunctions(*BP,
        {FunctionRow(TEXT("ShapeFunction"), TEXT("BS.int32"), FGuid())}, {}, true, Problem)))
    {
        AddError(Problem.ToString());
        return false;
    }
    UEdGraph* Graph = FindGraph();
    if (!TestNotNull(TEXT("Find typed function graph"), Graph)) return false;
    const FGuid Id = Graph->GraphGuid;
    if (!TestTrue(TEXT("Typed function has a result node"), [&]()
    {
        TArray<UK2Node_FunctionResult*> Results;
        Graph->GetNodesOfClass(Results);
        return Results.Num() == 1;
    }())) return false;

    if (!TestTrue(TEXT("Change function to void"), ApplyScriptFunctions(*BP,
        {FunctionRow(TEXT("ShapeFunction"), TEXT("void"), Id)}, {}, true, Problem)))
    {
        AddError(Problem.ToString());
        return false;
    }
    Graph = FindGraph();
    if (!TestNotNull(TEXT("Find void function graph"), Graph)) return false;
    TestEqual(TEXT("Void function removes the result node"), [&]()
    {
        TArray<UK2Node_FunctionResult*> Results;
        Graph->GetNodesOfClass(Results);
        return Results.Num();
    }(), 0);
    UFunction* VoidFunction = BP->GeneratedClass ? BP->GeneratedClass->FindFunctionByName(TEXT("ShapeFunction")) : nullptr;
    TestTrue(TEXT("Void function compiles without a return property"),
        VoidFunction && !VoidFunction->FindPropertyByName(UEdGraphSchema_K2::PN_ReturnValue) &&
        VoidFunction->FindPropertyByName(TEXT("amount")));

    if (!TestTrue(TEXT("Change function back to typed"), ApplyScriptFunctions(*BP,
        {FunctionRow(TEXT("ShapeFunction"), TEXT("BS.int32"), Id)}, {}, true, Problem)))
    {
        AddError(Problem.ToString());
        return false;
    }
    Graph = FindGraph();
    TestTrue(TEXT("Typed function recreates the result node"), Graph && [&]()
    {
        TArray<UK2Node_FunctionResult*> Results;
        Graph->GetNodesOfClass(Results);
        return Results.Num() == 1;
    }());
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintScriptClassBaselineRead,
    "BlueprintScript.Regression.ClassBaseline.Read",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBlueprintScriptClassBaselineRead::RunTest(const FString&)
{
    using namespace BlueprintScript;
    using namespace BlueprintScriptClassBaseline;
    const FString ScriptRootName = TEXT("Saved/BlueprintScriptClassBaseline");
    TGuardValue<FString> Root(GetMutableDefault<UBlueprintScriptSettings>()->ScriptRoot.Path, ScriptRootName);
    TGuardValue<FString> Suffix(GetMutableDefault<UBlueprintScriptSettings>()->ScriptSuffix, TEXT("Script"));
    FString Token;
    if (!TestTrue(TEXT("Read class baseline token"), FFileHelper::LoadFileToString(Token, *PersistTokenFile())) || Token.IsEmpty())
        return false;
    const FString EmptyName = TEXT("NativeEmpty_") + Token;
    const FString NativeFunctionName = TEXT("NativeFirstFunction_") + Token;
    const FString ScriptName = TEXT("ScriptFirstFunction_") + Token;
    TArray<UPackage*> LoadedPackages;
    ON_SCOPE_EXIT
    {
        FText UnloadError;
        UPackageTools::UnloadPackages(LoadedPackages, UnloadError, true);
        auto& Files = IFileManager::Get();
        Files.Delete(*PersistPackageFile(EmptyName), false, true);
        Files.Delete(*PersistPackageFile(NativeFunctionName), false, true);
        Files.Delete(*PersistPackageFile(ScriptName), false, true);
        Files.Delete(*(FPaths::ProjectDir() / PersistScriptRelative(ScriptName)), false, true);
        Files.Delete(*PersistTokenFile(), false, true);
    };
    auto Load = [&](const TCHAR* Name)
    {
        if (!TestTrue(*FString::Printf(TEXT("Package exists: %s"), Name),
            FPackageName::DoesPackageExist(PersistAsset(Name)))) return static_cast<UBlueprint*>(nullptr);
        UPackage* Package = LoadPackage(nullptr, *PersistAsset(Name), LOAD_None);
        if (!TestNotNull(*FString::Printf(TEXT("Load package: %s"), Name), Package)) return static_cast<UBlueprint*>(nullptr);
        LoadedPackages.Add(Package);
        return FindObject<UBlueprint>(Package, Name);
    };

    UBlueprint* Empty = Load(*EmptyName);
    if (!TestNotNull(TEXT("Load native empty Blueprint"), Empty)) return false;
    TestTrue(TEXT("Empty baseline survives reload"),
        Empty->ParentClass == AActor::StaticClass() && Empty->GeneratedClass && Empty->SkeletonGeneratedClass &&
        Empty->SimpleConstructionScript && Empty->SimpleConstructionScript->GetRootNodes().Num() == 1 &&
        Empty->FunctionGraphs.Num() == 1 && Empty->UbergraphPages.Num() == 1 &&
        Empty->FunctionGraphs[0]->GetFName() == TEXT("UserConstructionScript") &&
        Empty->UbergraphPages[0]->GetFName() == TEXT("EventGraph"));
    const FString FreshId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    {
        const FString FreshName = TEXT("NativeEmptyCompare_") + FreshId;
        UBlueprint* Fresh = NewActorBlueprint(PersistAsset(FreshName), FreshName);
        if (!TestNotNull(TEXT("Fresh native empty comparison"), Fresh)) return false;
        FKismetEditorUtilities::CompileBlueprint(Fresh);
        TestEqual(TEXT("Empty baseline summary survives reload"), BlueprintSummary(*Empty), BlueprintSummary(*Fresh));
        Fresh->GetOutermost()->SetDirtyFlag(false);
    }

    UBlueprint* NativeFunction = Load(*NativeFunctionName);
    if (!TestNotNull(TEXT("Load native first-function Blueprint"), NativeFunction)) return false;
    UFunction* NativeUF = NativeFunction->GeneratedClass ? NativeFunction->GeneratedClass->FindFunctionByName(TEXT("FirstNative")) : nullptr;
    TestTrue(TEXT("Native first function survives reload"),
        NativeUF && NativeUF->FindPropertyByName(TEXT("delta")) &&
        NativeUF->FindPropertyByName(UEdGraphSchema_K2::PN_ReturnValue));
    UEdGraph* NativeGraph = nullptr;
    for (UEdGraph* Graph : NativeFunction->FunctionGraphs)
        if (Graph && Graph->GetFName() == TEXT("FirstNative")) NativeGraph = Graph;
    if (TestNotNull(TEXT("Native first-function graph survives reload"), NativeGraph))
    {
        TArray<UK2Node_FunctionEntry*> Entries;
        TArray<UK2Node_FunctionResult*> Results;
        NativeGraph->GetNodesOfClass(Entries);
        NativeGraph->GetNodesOfClass(Results);
        TestTrue(TEXT("Native function nodes survive reload"), Entries.Num() == 1 && Results.Num() == 1);
    }
    {
        const FString FreshName = TEXT("NativeFunctionCompare_") + FreshId;
        UBlueprint* Fresh = NewActorBlueprint(PersistAsset(FreshName), FreshName);
        if (!TestNotNull(TEXT("Fresh native function comparison"), Fresh)) return false;
        AddNativeFunction(*Fresh, TEXT("FirstNative"), true);
        TestEqual(TEXT("Native function baseline summary survives reload"), BlueprintSummary(*NativeFunction), BlueprintSummary(*Fresh));
        Fresh->GetOutermost()->SetDirtyFlag(false);
    }

    UBlueprint* Script = Load(*ScriptName);
    if (!TestNotNull(TEXT("Load scripted first-function Blueprint"), Script)) return false;
    UFunction* ScriptUF = Script->GeneratedClass ? Script->GeneratedClass->FindFunctionByName(TEXT("FirstScript")) : nullptr;
    TestTrue(TEXT("Scripted first function survives reload"),
        ScriptUF && ScriptUF->FindPropertyByName(TEXT("amount")) &&
        ScriptUF->FindPropertyByName(UEdGraphSchema_K2::PN_ReturnValue));
    TestTrue(TEXT("Class settings survive reload"),
        Script->BlueprintDescription == TEXT("Class baseline") && Script->BlueprintCategory == TEXT("Checks") &&
        Script->bGenerateAbstractClass && Script->bGenerateConstClass && Script->bDeprecate);
    const FString Relative = PersistScriptRelative(ScriptName);
    TestEqual(TEXT("Script binding survives reload"), DefaultPath(*Script), Relative);
    FString Disk;
    TestTrue(TEXT("Canonical script still matches persisted Blueprint"),
        FFileHelper::LoadFileToString(Disk, *(FPaths::ProjectDir() / Relative)) &&
        Disk == ActorSource(*Script, ScriptName + TEXT("_Script")));
    return !HasAnyErrors();
}

#endif
