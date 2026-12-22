#if WITH_DEV_AUTOMATION_TESTS
#include "ActorScript.h"
#include "BlueprintScriptSettings.h"
#include "Components/BoxComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "GameFramework/Actor.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"
#include "ScriptBinding.h"
#include "ScriptDocument.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScriptDefaultsTest, "BlueprintScript.P4.ActorDefaults",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FScriptDefaultsTest::RunTest(const FString&)
{
    using namespace BlueprintScript;
    TGuardValue<FString> Root(GetMutableDefault<UBlueprintScriptSettings>()->ScriptRoot.Path,
        TEXT("Saved/BlueprintScriptTests"));
    const FString Name = TEXT("BP_Defaults_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    auto* Package = CreatePackage(*(TEXT("/Game/")+Name));
    auto* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, *Name, BPTYPE_Normal,
        UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    if (!Blueprint) return false;
    auto* SCS = Blueprint->SimpleConstructionScript.Get();
    auto* Shape = SCS->CreateNode(UBoxComponent::StaticClass(), TEXT("Shape"));
    SCS->AddNode(Shape);
    FKismetEditorUtilities::CompileBlueprint(Blueprint);

    const FString Relative = DefaultPath(*Blueprint);
    const FString File = FPaths::ProjectDir()/Relative;
    ON_SCOPE_EXIT
    {
        IFileManager::Get().Delete(*File);
        Package->SetDirtyFlag(false);
    };
    FString Initial;
    FText Problem;
    if (!RebuildSource(*Blueprint,FPaths::GetBaseFilename(Relative),Initial,Problem) ||
        !FFileHelper::SaveStringToFile(Initial,*File))
    {
        AddError(Problem.ToString());
        return false;
    }
    FScriptDocument Document;
    Document.Open(Relative);
    auto* Actor = Blueprint->GeneratedClass->GetDefaultObject<AActor>();
    auto* Box = CastChecked<UBoxComponent>(Shape->ComponentTemplate);
    Actor->PrimaryActorTick.TickInterval = 0.25f;
    Actor->PrimaryActorTick.TickGroup = TG_PostPhysics;
    Actor->PrimaryActorTick.bTickEvenWhenPaused = true;
    Actor->SetReplicates(true);
    Actor->SetReplicateMovement(true);
    Actor->NetDormancy = DORM_Initial;
    const auto ParentQuantization = GetDefault<AActor>()->GetReplicatedMovement().LocationQuantizationLevel;
    const auto Quantization = ParentQuantization == EVectorQuantization::RoundTwoDecimals ?
        EVectorQuantization::RoundOneDecimal : EVectorQuantization::RoundTwoDecimals;
    Actor->GetReplicatedMovement_Mutable().LocationQuantizationLevel = Quantization;
    Actor->SpawnCollisionHandlingMethod = ESpawnActorCollisionHandlingMethod::DontSpawnIfColliding;
    Box->SetCollisionProfileName(TEXT("BlockAllDynamic"));
    Box->SetGenerateOverlapEvents(!GetDefault<UBoxComponent>()->GetGenerateOverlapEvents());
    if (!SyncActor(*Blueprint,Document,EActorTransfer::Export))
    {
        AddError(Document.Problem.ToString());
        return false;
    }
    const FString Exported = Document.Text;
    TestTrue(TEXT("Tick export includes only changed editable fields"), Exported.Contains(TEXT("PrimaryActorTick")) &&
        Exported.Contains(TEXT("TG_PostPhysics")) && Exported.Contains(TEXT("bTickEvenWhenPaused")) &&
        !Exported.Contains(TEXT("bCanEverTick")));
    TestTrue(TEXT("Replication export"), Exported.Contains(TEXT("bReplicates")) &&
        Exported.Contains(TEXT("bReplicateMovement")) && Exported.Contains(TEXT("DORM_Initial")) &&
        Exported.Contains(TEXT("LocationQuantizationLevel")));
    TestTrue(TEXT("Collision preset and overlap export"), Exported.Contains(TEXT("BlockAllDynamic")) &&
        Exported.Contains(TEXT("bGenerateOverlapEvents")) && Exported.Contains(TEXT("DontSpawnIfColliding")));

    auto Apply = [&](const FString& Text)
    {
        Document.Text = Text;
        if ((!Document.Dirty() || Document.Save()) && SyncActor(*Blueprint,Document,EActorTransfer::Load)) return true;
        AddError(Document.Problem.ToString());
        return false;
    };
    if (!Apply(Initial)) return false;
    const auto* Parent = GetDefault<AActor>();
    TestTrue(TEXT("Deleting overrides restores class and component defaults"),
        Actor->PrimaryActorTick.TickGroup == Parent->PrimaryActorTick.TickGroup &&
        Actor->PrimaryActorTick.TickInterval == Parent->PrimaryActorTick.TickInterval &&
        Actor->GetIsReplicated() == Parent->GetIsReplicated() && Actor->GetRemoteRole() == Parent->GetRemoteRole() &&
        Actor->GetReplicatedMovement().LocationQuantizationLevel == ParentQuantization &&
        Box->GetCollisionProfileName() == GetDefault<UBoxComponent>()->GetCollisionProfileName());
    if (!Apply(Exported)) return false;
    TestTrue(TEXT("Tick import"), Actor->PrimaryActorTick.TickInterval == 0.25f &&
        Actor->PrimaryActorTick.TickGroup == TG_PostPhysics && Actor->PrimaryActorTick.bTickEvenWhenPaused);
    TestTrue(TEXT("Replication import sets the native Replicates and RemoteRole state"),Actor->GetIsReplicated() &&
        Actor->IsReplicatingMovement() && Actor->GetRemoteRole() == ROLE_SimulatedProxy &&
        Actor->NetDormancy == DORM_Initial && Actor->GetReplicatedMovement().LocationQuantizationLevel == Quantization);
    TestTrue(TEXT("Collision preset import"), Box->GetCollisionProfileName() == TEXT("BlockAllDynamic") &&
        Box->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block &&
        Actor->SpawnCollisionHandlingMethod == ESpawnActorCollisionHandlingMethod::DontSpawnIfColliding);

    Box->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    Box->SetCollisionObjectType(ECC_Pawn);
    Box->SetCollisionResponseToChannel(ECC_Visibility, ECR_Ignore);
    if (!SyncActor(*Blueprint,Document,EActorTransfer::Export)) return false;
    const FString Custom = Document.Text;
    TestTrue(TEXT("Custom collision export"), Custom.Contains(TEXT("Custom")) &&
        Custom.Contains(TEXT("ECC_Visibility")) && Custom.Contains(TEXT("ECR_Ignore")));
    if (!Apply(Exported) || !Apply(Custom)) return false;
    TestTrue(TEXT("Custom collision import"), Box->GetCollisionEnabled() == ECollisionEnabled::QueryOnly &&
        Box->GetCollisionObjectType() == ECC_Pawn && Box->GetCollisionResponseToChannel(ECC_Visibility) == ECR_Ignore);

    for (const auto& Invalid : {
        Exported.Replace(TEXT("TG_PostPhysics"),TEXT("TG_StartPhysics")),
        Exported.Replace(TEXT("TickInterval"),TEXT("bCanEverTick")),
        Exported.Replace(TEXT("LocationQuantizationLevel"),TEXT("LinearVelocity")),
        Exported.Replace(TEXT("BlockAllDynamic"),TEXT("MissingBlueprintScriptProfile")),
        Custom.Replace(TEXT("ECC_Pawn"),TEXT("ECC_Visibility")),
        Custom.Replace(TEXT("ECR_Ignore"),TEXT("ECR_NotAResponse"))})
    {
        Document.Text = Invalid;
        TestFalse(TEXT("Compile preview rejects invalid default"),CheckScriptDraft(*Blueprint,Document));
        TestTrue(TEXT("Import rejects invalid default before asset mutation"),Document.Save() &&
            !SyncActor(*Blueprint,Document,EActorTransfer::Load) && Actor->PrimaryActorTick.TickGroup == TG_PostPhysics &&
            Box->GetCollisionObjectType() == ECC_Pawn);
    }
    if (!Apply(Custom)) return false;
    FScriptDocument Reopened;
    Reopened.Open(Relative);
    TestTrue(TEXT("No-change export preserves the source"),
        SyncActor(*Blueprint,Reopened,EActorTransfer::PreviewExport) && !Reopened.Dirty());
    return !HasAnyErrors();
}
#endif
