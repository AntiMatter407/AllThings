#if WITH_DEV_AUTOMATION_TESTS
#include "ActorScript.h"
#include "BlueprintScriptSettings.h"
#include "ScriptBinding.h"
#include "ScriptDocument.h"
#include "Components/BoxComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/SCS_Node.h"
#include "GameFramework/Character.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScriptInheritanceTest,"BlueprintScript.P4.Inheritance",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FScriptInheritanceTest::RunTest(const FString&)
{
    using namespace BlueprintScript;
    TGuardValue<FString> Root(GetMutableDefault<UBlueprintScriptSettings>()->ScriptRoot.Path,TEXT("Saved/BlueprintScriptTests"));
    TArray<UBlueprint*> Assets;
    ON_SCOPE_EXIT
    {
        for (auto* BP : Assets)
        {
            IFileManager::Get().Delete(*(FPaths::ProjectDir() / DefaultPath(*BP)));
            BP->GetOutermost()->SetDirtyFlag(false);
        }
    };
    auto Make = [&](UClass* Parent,FScriptDocument& Doc)->UBlueprint*
    {
        FString Name = TEXT("BP_IN_")+FGuid::NewGuid().ToString(EGuidFormats::Digits);
        auto* BP = FKismetEditorUtilities::CreateBlueprint(Parent,CreatePackage(*(TEXT("/Game/")+Name)),*Name,
            BPTYPE_Normal,UBlueprint::StaticClass(),UBlueprintGeneratedClass::StaticClass());
        if (!BP) return nullptr;
        Assets.Add(BP);
        FText Error;
        if (BoundPath(*BP).IsEmpty() && !CreateScript(*BP,Error))
        {
            AddError(Error.ToString());
            return nullptr;
        }
        Doc.Open(BoundPath(*BP));
        return BP;
    };
    auto Load=[&](UBlueprint* BP,FScriptDocument& Doc)
    {
        if (!Doc.Save() || !ImportActor(*BP,Doc))
        {
            AddError(TEXT("Import failed: ")+Doc.Problem.ToString());
            return false;
        }
        return true;
    };
    FScriptDocument A,B,C,D;
    auto* Parent=Make(AActor::StaticClass(),A);
    if (!Parent) return false;
    A.Text.InsertAt(A.Text.Len()-2,TEXT(
        "  @BS.Property() TitleValue: string = 'hello';\n"
        "  @BS.Property() KeyName: BS.Name = 'Alpha';\n"
        "  @BS.Property() OffsetValue: BS.Vector = {X:10,Y:25};\n"
        "  @BS.Property() AimValue: BS.Rotator = {Yaw:45};\n"
        "  @BS.Property() TintValue: BS.LinearColor = {R:1,A:1};\n"
        "  @BS.Property() Scores: BS.int32[] = [1,2];\n"
        "  @BS.Property() KeysValue: BS.Set<string> = ['b','a'];\n"
        "  @BS.Property() TableValue: BS.Map<BS.int32> = {left:3};\n"
        "  @BS.Property() IconValue: BS.SoftObject = '/Engine/EngineResources/DefaultTexture.DefaultTexture';\n"));
    if (!Load(Parent,A)) return false;
    const FString Generated=ActorSource(*Parent,TEXT("Test"));
    TestTrue(TEXT("Export all complex types"),Generated.Contains(TEXT("BS.Map<BS.int32>")) &&
        Generated.Contains(TEXT("BS.Set<string>")) && Generated.Contains(TEXT("BS.SoftObject")) &&
        Generated.Contains(TEXT("BS.Rotator")) && Generated.Contains(TEXT("BS.LinearColor")) &&
        Generated.Contains(TEXT("BS.Name")) && Generated.Contains(TEXT("hello")));
    auto* Child=Make(Parent->GeneratedClass,B);
    auto* Sibling=Make(Parent->GeneratedClass,D);
    if (!Child || !Sibling) return false;
    const FString Reset=B.Text;
    B.Text.ReplaceInline(TEXT("@BS.Blueprint()"),TEXT("@BS.Blueprint({overrides:{properties:{OffsetValue:{X:0},Scores:[],IconValue:null,TableValue:{}}}})"));
    if (!Load(Child,B)) return false;
    auto* Grand=Make(Child->GeneratedClass,C);
    if (!Grand) return false;
    auto Offset=[](UBlueprint* BP)
    {
        auto* P=FindFProperty<FStructProperty>(BP->GeneratedClass,TEXT("OffsetValue"));
        return P?*P->ContainerPtrToValuePtr<FVector>(BP->GeneratedClass->GetDefaultObject()):FVector(-1);
    };
    auto Count=[](UBlueprint* BP)
    {
        auto* P=FindFProperty<FArrayProperty>(BP->GeneratedClass,TEXT("Scores"));
        return P?FScriptArrayHelper(P,P->ContainerPtrToValuePtr<void>(BP->GeneratedClass->GetDefaultObject())).Num():-1;
    };
    TestTrue(TEXT("Inherited empty and null are explicit"),Count(Grand)==0 &&
        ActorSource(*Child,TEXT("Child")).Contains(TEXT("IconValue")) &&
        ActorSource(*Child,TEXT("Child")).Contains(TEXT("TableValue")));
    A.Text.ReplaceInline(TEXT("X:10,Y:25"),TEXT("X:20,Y:50"));
    A.Text.ReplaceInline(TEXT("[1,2]"),TEXT("[3,4,5]"));
    if (!Load(Parent,A)) return false;
    TestTrue(TEXT("Follow unmodified axes through three levels"),Offset(Child)==FVector(0,50,0) &&
        Offset(Grand)==FVector(0,50,0) && Offset(Sibling)==FVector(20,50,0));
    TestTrue(TEXT("Container override and sibling isolation"),Count(Sibling)==3 && Count(Child)==0 && Count(Grand)==0);
    B.Text=Reset;
    if (!Load(Child,B)) return false;
    TestTrue(TEXT("Reset follows latest parent through descendants"),Count(Grand)==3 && Offset(Grand)==Offset(Parent));
    auto* Str=FindFProperty<FStrProperty>(Parent->GeneratedClass,TEXT("TitleValue"));
    if (!Str) return false;
    Str->SetPropertyValue_InContainer(Parent->GeneratedClass->GetDefaultObject(),TEXT("changed"));
    TestTrue(TEXT("Reverse value update"),SyncActor(*Parent,A,EActorTransfer::Export) && A.Text.Contains(TEXT("changed")));
    auto* ChildOffset = FindFProperty<FStructProperty>(Child->GeneratedClass, TEXT("OffsetValue"));
    if (!TestNotNull(TEXT("Child inherited vector"), ChildOffset)) return false;
    ChildOffset->ContainerPtrToValuePtr<FVector>(Child->GeneratedClass->GetDefaultObject())->Y = 75;
    if (!TestTrue(TEXT("Reverse inherited default edit"), SyncActor(*Child, B, EActorTransfer::Export) &&
        B.Text.Contains(TEXT("75")))) return false;
    Child->GetOutermost()->SetDirtyFlag(false);
    if (!SyncActor(*Child, B, EActorTransfer::Load)) return false;
    TestFalse(TEXT("Reloading the exported inherited default keeps the asset clean"), Child->GetOutermost()->IsDirty());
    TestTrue(TEXT("Parent retains its default"), Offset(Parent).Y == 50 && Offset(Child).Y == 75);
    B.Text = Reset;
    B.Text.ReplaceInline(TEXT("@BS.Blueprint()"),TEXT("@BS.Blueprint({overrides:{properties:{Scores:[1.5]}}})"));
    TestTrue(TEXT("Reject inherited int fraction"),B.Save() && !ImportActor(*Child,B) && Count(Child)==3);
    return true;
}
#endif
