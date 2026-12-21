#if WITH_DEV_AUTOMATION_TESTS
#include "ActorScript.h"
#include "BlueprintScriptSettings.h"
#include "ScriptDocument.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "GameFramework/Pawn.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"
#include "Tests/BlueprintScriptProbe.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScriptClassTest,"BlueprintScript.P4.ClassDefinition",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FScriptClassTest::RunTest(const FString&)
{
    using namespace BlueprintScript;
    TGuardValue<FString> Root(GetMutableDefault<UBlueprintScriptSettings>()->ScriptRoot.Path,TEXT("Saved/BlueprintScriptTests"));
    TGuardValue<FString> Suffix(GetMutableDefault<UBlueprintScriptSettings>()->ScriptSuffix,TEXT("Script"));
    const FString Name=TEXT("BP_Class_")+FGuid::NewGuid().ToString(EGuidFormats::Digits);
    auto* BP=FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(),CreatePackage(*(TEXT("/Game/")+Name)),
        *Name,BPTYPE_Normal,UBlueprint::StaticClass(),UBlueprintGeneratedClass::StaticClass());
    if (!BP) return false;
    const FString Relative=TEXT("Saved/BlueprintScriptTests/")+Name+TEXT("_Script.ts");
    const FString File=FPaths::ProjectDir()/Relative;
    ON_SCOPE_EXIT { IFileManager::Get().Delete(*File); };
    const FString Initial=ActorSource(*BP,Name+TEXT("_Script"));
    TestTrue(TEXT("Empty Actor baseline"),BP->GeneratedClass && BP->SkeletonGeneratedClass &&
        BP->GeneratedClass->GetDefaultObject() && BP->SimpleConstructionScript &&
        !BP->FunctionGraphs.IsEmpty() && !BP->UbergraphPages.IsEmpty());
    if (!FFileHelper::SaveStringToFile(Initial,*File)) return false;
    FScriptDocument Doc;
    Doc.Open(Relative);
    auto CheckMember = [&](const FString& Member,bool Expected)
    {
        Doc.Text=Initial;
        Doc.Text.InsertAt(Doc.Text.Find(TEXT("}"),ESearchCase::CaseSensitive,ESearchDir::FromEnd),Member+TEXT("\n"));
        const bool Preview=CheckScriptDraft(*BP,Doc);
        TestEqual(*(TEXT("Preview: ")+Member+TEXT(" ")+Doc.Problem.ToString()),Preview,Expected);
        if (!Expected)
        {
            const bool Saved=Doc.Save();
            TestTrue(TEXT("Save invalid fixture for independent import"),Saved);
            if (Saved) TestFalse(*(TEXT("Reject on load: ")+Member),SyncActor(*BP,Doc,EActorTransfer::Load));
        }
    };
    CheckMember(TEXT("@BS.Method() update(){this.bCanBeDamaged=this.InitialLifeSpan>0;}"),true);
    CheckMember(TEXT("@BS.Method() update(){this.InitialLifeSpan++;}"),false);
    CheckMember(TEXT("@BS.Method() update(){this['bReplicates']=true;}"),false);
    CheckMember(TEXT("@BS.Override() ReceiveBeginPlay(): void {super.ReceiveBeginPlay();}"),true);
    CheckMember(TEXT("@BS.Override() DestroyActor(): void {}"),false);
    CheckMember(TEXT("@BS.Override() override InitialLifeSpan: number = 5;"),true);
    TestEqual(TEXT("Preview never changes the original CDO"),BP->GeneratedClass->GetDefaultObject<AActor>()->InitialLifeSpan,0.f);
    auto Apply=[&](FString Source)
    {
        Doc.Text=MoveTemp(Source);
        if ((!Doc.Dirty() || Doc.Save()) && SyncActor(*BP,Doc,EActorTransfer::Load)) return true;
        AddError(TEXT("Import: ")+Doc.Problem.ToString());
        return false;
    };
    auto Export=[&]()
    {
        if (SyncActor(*BP,Doc,EActorTransfer::Export)) return true;
        AddError(TEXT("Export: ")+Doc.Problem.ToString());
        return false;
    };
    if (!Apply(Initial.Replace(TEXT("extends UE.Actor"),TEXT("extends UE.Pawn")))) return false;
    TestTrue(TEXT("Reparent to Pawn"),BP->ParentClass==APawn::StaticClass());
    BP->ParentClass=AActor::StaticClass();
    FBlueprintEditorUtils::RefreshAllNodes(BP);
    FKismetEditorUtilities::CompileBlueprint(BP);
    if (!Export()) return false;
    TestTrue(TEXT("Export parent"),Doc.Text.Contains(TEXT("extends UE.Actor")));
    const FString Settings=TEXT("@BS.ClassSettings({description:'Class test',category:'Combat',abstract:true,constant:true,deprecated:true,")
        TEXT("displayName:'Combat Test', namespace:'Tests.Combat', hideCategories:['Physics','Rendering'],runOnDrag:false,runInSequencer:true})");
    const FString WithSettings=Doc.Text.Replace(TEXT("export default class "),*(Settings+TEXT("\nexport default class ")));
    Doc.Text=WithSettings;
    Doc.Text.InsertAt(Doc.Text.Find(TEXT("}"),ESearchCase::CaseSensitive,ESearchDir::FromEnd),
        TEXT("  @BS.Method() bad(): number { return 'oops'; }\n"));
    TestTrue(TEXT("Bad private method prevents class mutation"),!CheckScriptDraft(*BP,Doc) &&
        Doc.Problem.ToString().Contains(TEXT("TS2322")) && BP->BlueprintDescription.IsEmpty());
    Doc.Text=Doc.Text.Replace(*Settings,TEXT(""));
    TestTrue(TEXT("Unchanged header still validates a private method on import"),Doc.Save() &&
        !SyncActor(*BP,Doc,EActorTransfer::Load) && Doc.Problem.ToString().Contains(TEXT("TS2322")));
    if (!TestTrue(TEXT("Fixture contains class settings"),WithSettings.Contains(Settings)) || !Apply(WithSettings)) return false;
    TestTrue(TEXT("Description"),BP->BlueprintDescription==TEXT("Class test"));
    TestTrue(TEXT("Category"),BP->BlueprintCategory==TEXT("Combat"));
    TestTrue(TEXT("Abstract"),BP->bGenerateAbstractClass);
    TestTrue(TEXT("Const"),BP->bGenerateConstClass);
    TestTrue(TEXT("Deprecated"),BP->bDeprecate);
    TestEqual(TEXT("Display name"),BP->BlueprintDisplayName,FString(TEXT("Combat Test")));
    TestEqual(TEXT("Namespace"),BP->BlueprintNamespace,FString(TEXT("Tests.Combat")));
    TestTrue(TEXT("Hidden categories"),BP->HideCategories==TArray<FString>{TEXT("Physics"),TEXT("Rendering")});
    TestTrue(TEXT("Construction flags"),!BP->bRunConstructionScriptOnDrag && BP->bRunConstructionScriptInSequencer);
    BP->BlueprintDisplayName=TEXT("Edited name");
    BP->BlueprintNamespace=TEXT("Tests.Other");
    BP->HideCategories={TEXT("Collision")};
    BP->BlueprintDescription=TEXT("Changed");
    BP->BlueprintCategory=TEXT("UI");
    BP->bGenerateAbstractClass=BP->bGenerateConstClass=BP->bDeprecate=false;
    FKismetEditorUtilities::CompileBlueprint(BP);
    if (!Export()) return false;
    TestTrue(TEXT("Export metadata and omit defaults"),Doc.Text.Contains(TEXT("Changed")) &&
        Doc.Text.Contains(TEXT("Edited name")) && Doc.Text.Contains(TEXT("Tests.Other")) &&
        Doc.Text.Contains(TEXT("Collision")) && Doc.Text.Contains(TEXT("runInSequencer")) && Doc.Text.Contains(TEXT("runOnDrag")) &&
        Doc.Text.Contains(TEXT("UI")) && !Doc.Text.Contains(TEXT("abstract")) &&
        !Doc.Text.Contains(TEXT("constant")) && !Doc.Text.Contains(TEXT("deprecated")));
    if (!Apply(Initial)) return false;
    TestTrue(TEXT("Reset extended settings"),BP->BlueprintDisplayName.IsEmpty() && BP->BlueprintNamespace.IsEmpty() &&
        BP->HideCategories.IsEmpty() && BP->bRunConstructionScriptOnDrag==GetDefault<UBlueprint>()->bRunConstructionScriptOnDrag &&
        BP->bRunConstructionScriptInSequencer==GetDefault<UBlueprint>()->bRunConstructionScriptInSequencer);
    TestTrue(TEXT("Reset metadata"),BP->BlueprintCategory.IsEmpty() && BP->BlueprintDescription.IsEmpty());
    const FString WithInterface=Initial.Replace(TEXT("extends UE.Actor"),TEXT("extends UE.Actor implements UE.BlueprintScriptProbe"));
    if (!Apply(WithInterface)) return false;
    TestTrue(TEXT("Add interface"),BP->GeneratedClass->ImplementsInterface(UBlueprintScriptProbe::StaticClass()));
    if (!Apply(Initial)) return false;
    TestTrue(TEXT("Remove interface"),BP->ImplementedInterfaces.IsEmpty());
    if (!FBlueprintEditorUtils::ImplementNewInterface(BP,UBlueprintScriptProbe::StaticClass()->GetClassPathName())) return false;
    FKismetEditorUtilities::CompileBlueprint(BP);
    if (!Export()) return false;
    TestTrue(TEXT("Export interface"),Doc.Text.Contains(TEXT("implements UE.BlueprintScriptProbe")));
    FBlueprintEditorUtils::RemoveInterface(BP,UBlueprintScriptProbe::StaticClass()->GetClassPathName());
    FKismetEditorUtilities::CompileBlueprint(BP);
    if (!Export()) return false;
    TestFalse(TEXT("Export removal"),Doc.Text.Contains(TEXT("implements UE.BlueprintScriptProbe")));
    auto* BPI=FKismetEditorUtilities::CreateBlueprint(UInterface::StaticClass(),
        CreatePackage(*(TEXT("/Game/")+Name+TEXT("_I"))),FName(*(Name+TEXT("_I"))),
        BPTYPE_Interface,UBlueprint::StaticClass(),UBlueprintGeneratedClass::StaticClass());
    if (!BPI || !BPI->GeneratedClass) return false;
    if (!FBlueprintEditorUtils::ImplementNewInterface(BP,BPI->GeneratedClass->GetClassPathName())) return false;
    FKismetEditorUtilities::CompileBlueprint(BP);
    if (!Export()) return false;
    const FString InterfaceSource=Doc.Text;
    TestTrue(TEXT("Blueprint interface class path"),InterfaceSource.Contains(BPI->GeneratedClass->GetPathName()));
    if (!Apply(Initial) || !Apply(InterfaceSource)) return false;
    TestTrue(TEXT("Rebuild Blueprint interface"),BP->GeneratedClass->ImplementsInterface(BPI->GeneratedClass));
    if (!Apply(Initial)) return false;
    TestTrue(TEXT("Delete Blueprint interface"),BP->ImplementedInterfaces.IsEmpty());
    Doc.Text=Initial.Replace(TEXT("extends UE.Actor"),TEXT("extends UE.MissingParent"));
    TestTrue(TEXT("Invalid parent rejected before mutation"),Doc.Save() && !SyncActor(*BP,Doc,EActorTransfer::Load) &&
        BP->ParentClass==AActor::StaticClass());
    return !HasAnyErrors();
}
#endif
