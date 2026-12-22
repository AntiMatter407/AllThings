#if WITH_DEV_AUTOMATION_TESTS
#include "AllThings/BlueprintScriptTests/BlueprintScriptProbe.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "EdGraphSchema_K2.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/SavePackage.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintScriptFixture, "BlueprintScript.Fixture.Create",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBlueprintScriptFixture::RunTest(const FString&)
{
    using namespace BlueprintScriptProbe;
    if (FPackageName::DoesPackageExist(Asset))
    {
        AddInfo(TEXT("Using existing P1 fixture without overwriting it"));
        return TestNotNull(TEXT("Load existing Blueprint"), LoadObject<UBlueprint>(nullptr, Asset));
    }
    UPackage* Package = CreatePackage(Asset);
    auto* BP = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, TEXT("BP_P1"),
        BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    if (!BP) return false;

    FEdGraphPinType IntType;
    IntType.PinCategory = UEdGraphSchema_K2::PC_Int;
    if (!FBlueprintEditorUtils::AddMemberVariable(BP, TEXT("Speed"), IntType, TEXT("100")) ||
        !FBlueprintEditorUtils::AddMemberVariable(BP, TEXT("BeginCount"), IntType, TEXT("0")) ||
        !FBlueprintEditorUtils::ImplementNewInterface(BP, UBlueprintScriptProbe::StaticClass()->GetClassPathName()))
    {
        AddError(TEXT("Could not create interface and properties"));
        return false;
    }
    // Only the signature is compiled into the asset. JS supplies the implementation.
    UEdGraph* Graph = FBlueprintEditorUtils::CreateNewGraph(BP, TEXT("ReadCalls"),
        UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
    FBlueprintEditorUtils::AddFunctionGraph<UClass>(BP, Graph, true, nullptr);
    TArray<UK2Node_FunctionEntry*> Entries;
    Graph->GetNodesOfClass(Entries);
    if (Entries.Num() != 1) return false;
    auto* Result = FBlueprintEditorUtils::FindOrCreateFunctionResultNode(Entries[0]);
    if (!Result || !Result->CreateUserDefinedPin(UEdGraphSchema_K2::PN_ReturnValue, IntType, EGPD_Input))
    {
        AddError(TEXT("Could not create reflected return pin"));
        return false;
    }
    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(BP);
    FKismetEditorUtilities::CompileBlueprint(BP);
    if (BP->Status == BS_Error) return false;
    const FString File = FPackageName::LongPackageNameToFilename(Asset, FPackageName::GetAssetPackageExtension());
    FSavePackageArgs Args;
    Args.TopLevelFlags = RF_Public | RF_Standalone;
    return TestTrue(TEXT("Saved probe Blueprint"), UPackage::SavePackage(Package, BP, *File, Args));
}

DEFINE_LATENT_AUTOMATION_COMMAND_TWO_PARAMETER(FCheckProbePIE, FAutomationTestBase*, Test, bool, bPlaying);
bool FCheckProbePIE::Update()
{
    UWorld* World = GEditor->PlayWorld;
    if (bPlaying ? (World && World->HasBegunPlay()) : !World)
    {
        if (bPlaying) BlueprintScriptProbe::Run(World, *Test);
        else BlueprintScriptProbe::VerifyReleased(*Test);
        return true;
    }
    if (GetCurrentRunTime() < 30.0) return false;
    Test->AddError(TEXT("PIE state transition timed out"));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintScriptPIEProbe, "BlueprintScript.P1.PIE",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBlueprintScriptPIEProbe::RunTest(const FString&)
{
    if (GEditor->PlayWorld || !FPackageName::DoesPackageExist(BlueprintScriptProbe::Asset))
    {
        AddError(TEXT("Requires idle editor and BlueprintScript.Fixture.Create"));
        return false;
    }
    for (int32 Pass = 0; Pass < 2; ++Pass)
    {
        ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
        ADD_LATENT_AUTOMATION_COMMAND(FCheckProbePIE(this, true));
        ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
        ADD_LATENT_AUTOMATION_COMMAND(FCheckProbePIE(this, false));
    }
    return true;
}
#endif
