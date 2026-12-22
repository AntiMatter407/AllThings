#if WITH_DEV_AUTOMATION_TESTS

#include "ScriptFunctions.h"
#include "Dom/JsonObject.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "GameFramework/Actor.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/MetaData.h"
#include "UObject/SavePackage.h"

namespace BlueprintScriptPersistenceTest
{
    static const FString PackageName = TEXT("/Game/BlueprintScriptFunctionPersistence");
    static const FString ObjectName = TEXT("BlueprintScriptFunctionPersistence");
    static const FString PackageFile = FPackageName::LongPackageNameToFilename(
        PackageName, FPackageName::GetAssetPackageExtension());
    static const FString IdentityFile = FPaths::ProjectSavedDir() / TEXT("BlueprintScriptFunctionPersistence.guid");
    static constexpr auto MetadataKey = TEXT("BlueprintScript.FunctionGraphs");
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintScriptFunctionPersistenceWrite,
    "BlueprintScript.Regression.Functions.Persistence.Write",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBlueprintScriptFunctionPersistenceWrite::RunTest(const FString&)
{
    using namespace BlueprintScript;
    using namespace BlueprintScriptPersistenceTest;
    IFileManager::Get().Delete(*PackageFile, false, true);
    IFileManager::Get().Delete(*IdentityFile, false, true);

    UPackage* Package = CreatePackage(*PackageName);
    UBlueprint* BP = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, *ObjectName,
        BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    if (!TestNotNull(TEXT("Create persistence Blueprint"), BP)) return false;

    TArray<TSharedPtr<FJsonValue>> Parameters;
    TArray<TSharedPtr<FJsonValue>> Rows;
    auto Function = MakeShared<FJsonObject>();
    Function->SetStringField(TEXT("name"), TEXT("GetHealth"));
    Function->SetStringField(TEXT("returnType"), TEXT("BS.int32"));
    Function->SetStringField(TEXT("category"), TEXT("Health"));
    Function->SetStringField(TEXT("id"), TEXT(""));
    Function->SetArrayField(TEXT("parameters"), MoveTemp(Parameters));
    Rows.Add(MakeShared<FJsonValueObject>(Function));
    FText Problem;
    if (!TestTrue(TEXT("Create persisted function graph"), ApplyScriptFunctions(*BP, Rows, {}, true, Problem)))
    {
        AddError(Problem.ToString());
        return false;
    }
    RememberFunctions(*BP, &Rows);

    UEdGraph* Graph = nullptr;
    for (UEdGraph* Candidate : BP->FunctionGraphs)
        if (Candidate && Candidate->GetFName() == TEXT("GetHealth")) Graph = Candidate;
    if (!TestNotNull(TEXT("Find persisted function graph"), Graph)) return false;
    const FString Id = Graph->GraphGuid.ToString(EGuidFormats::Digits);
    if (!TestTrue(TEXT("Save expected GraphGuid"), FFileHelper::SaveStringToFile(Id, *IdentityFile))) return false;

    FSavePackageArgs Args;
    Args.TopLevelFlags = RF_Public | RF_Standalone;
    if (!TestTrue(TEXT("Save function Blueprint"), UPackage::SavePackage(Package, BP, *PackageFile, Args)))
    {
        IFileManager::Get().Delete(*IdentityFile);
        return false;
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintScriptFunctionPersistenceRead,
    "BlueprintScript.Regression.Functions.Persistence.Read",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBlueprintScriptFunctionPersistenceRead::RunTest(const FString&)
{
    using namespace BlueprintScriptPersistenceTest;
    ON_SCOPE_EXIT
    {
        IFileManager::Get().Delete(*PackageFile, false, true);
        IFileManager::Get().Delete(*IdentityFile, false, true);
    };

    FString ExpectedId;
    if (!TestTrue(TEXT("Read expected GraphGuid"), FFileHelper::LoadFileToString(ExpectedId, *IdentityFile))) return false;
    UPackage* Package = LoadPackage(nullptr, *PackageName, LOAD_None);
    if (!TestNotNull(TEXT("Load persisted Blueprint package"), Package)) return false;
    UBlueprint* BP = FindObject<UBlueprint>(Package, *ObjectName);
    if (!TestNotNull(TEXT("Find persisted Blueprint"), BP)) return false;

    UEdGraph* Graph = nullptr;
    for (UEdGraph* Candidate : BP->FunctionGraphs)
        if (Candidate && Candidate->GetFName() == TEXT("GetHealth")) Graph = Candidate;
    if (!TestNotNull(TEXT("Find persisted function graph"), Graph)) return false;
    TestEqual(TEXT("GraphGuid survives a process restart"), Graph->GraphGuid.ToString(EGuidFormats::Digits), ExpectedId);
    TestNotNull(TEXT("Reflected function survives a process restart"),
        BP->GeneratedClass ? BP->GeneratedClass->FindFunctionByName(TEXT("GetHealth")) : nullptr);

    const FString Metadata = Package->GetMetaData().GetValue(BP, MetadataKey);
    TSharedPtr<FJsonObject> Managed;
    const bool bParsed = !Metadata.IsEmpty() &&
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Metadata), Managed) && Managed.IsValid();
    TestTrue(TEXT("Read persisted function ownership metadata"), bParsed);
    if (bParsed)
        TestEqual(TEXT("Ownership metadata retains the function name"), Managed->GetStringField(ExpectedId), FString(TEXT("GetHealth")));
    return !HasAnyErrors();
}

#endif
