#if WITH_DEV_AUTOMATION_TESTS
#include "AllThings/BlueprintScriptTests/ScriptNetworkProbe.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "Engine/Level.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "PlayInEditorDataTypes.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "Tests/AutomationEditorCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScriptNetworkTest, "BlueprintScript.P5.Network",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

class FWaitForNetworkProbe final : public IAutomationLatentCommand
{
    FAutomationTestBase& Test;
    TWeakObjectPtr<AScriptNetworkProbe> Server;
    FString Stage = TEXT("PIE connection");

public:
    explicit FWaitForNetworkProbe(FAutomationTestBase& InTest) : Test(InTest) {}

    virtual bool Update() override
    {
        if (GetCurrentRunTime() > 35)
        {
            Test.AddError(TEXT("Network timeout waiting for ") + Stage);
            return true;
        }
        UWorld* Host = nullptr;
        UWorld* Remote = nullptr;
        for (const auto& Context : GEngine->GetWorldContexts())
        {
            UWorld* World = Context.World();
            if (Context.WorldType != EWorldType::PIE || !World || !World->HasBegunPlay()) continue;
            if (World->GetNetMode() == NM_ListenServer) Host = World;
            if (World->GetNetMode() == NM_Client) Remote = World;
        }
        if (!Host || !Remote) return false;
        if (!Server.IsValid())
        {
            Stage = TEXT("remote owner");
            APlayerController* Owner = nullptr;
            for (TActorIterator<APlayerController> It(Host); It; ++It)
                if (!It->IsLocalController() && It->GetNetConnection()) Owner = *It;
            if (!Owner) return false;
            auto* Class = LoadClass<AScriptNetworkProbe>(nullptr,
                TEXT("/Game/BlueprintScriptTests/BP_ScriptNetworkProbe.BP_ScriptNetworkProbe_C"));
            if (!Test.TestNotNull(TEXT("Network blueprint"), Class)) return true;
            Test.TestEqual(TEXT("Native calculation"), GetDefault<AScriptNetworkProbe>()->Calculate(50), 100);
            auto* Other = LoadClass<AActor>(nullptr,
                TEXT("/Game/BlueprintScriptTests/BP_AutoBinding.BP_AutoBinding_C"));
            if (!Test.TestNotNull(TEXT("Second script class"), Other)) return true;
            Test.TestTrue(TEXT("Default damage enabled"), Other->GetDefaultObject<AActor>()->CanBeDamaged());
            auto* First = Host->SpawnActor<AActor>(Other);
            if (!Test.TestNotNull(TEXT("First automatic binding"), First)) return true;
            Test.TestFalse(TEXT("TS ran on first BeginPlay"), First->CanBeDamaged());
            FActorSpawnParameters Params;
            Params.Owner = Owner;
            Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
            Server = Host->SpawnActor<AScriptNetworkProbe>(Class, Params);
            if (!Test.TestNotNull(TEXT("Server actor"), Server.Get())) return true;
            auto* Second = Host->SpawnActor<AActor>(Other);
            if (!Test.TestNotNull(TEXT("Repeated spawn"), Second)) return true;
            Test.TestFalse(TEXT("First class remains bound after second class"), Second->CanBeDamaged());
        }
        Stage = TEXT("replicated actor and owner");
        for (TActorIterator<AScriptNetworkProbe> It(Remote); It; ++It)
        {
            auto* Client = *It;
            if (Client->GetClass() != Server->GetClass() || !Client->HasLocalNetOwner() ||
                !Client->GetOwner() || Client->GetOwner() != Remote->GetFirstPlayerController()) continue;
            Stage = FString::Printf(TEXT("requests=%d scores=%d/%d confirm=%d multicast=%d/%d notify=%d script=%d/%d"),
                Server->Requests, Server->Score, Client->Score, Client->Confirmed, Server->Broadcast,
                Client->Broadcast, Client->Notifications, Server->ScriptValue, Client->ScriptValue);
            if (!Client->Notifications || !Client->Confirmed || !Client->Broadcast) return false;
            Test.AddInfo(Stage);
            Test.TestEqual(TEXT("Server request"), Server->Requests, 1);
            Test.TestEqual(TEXT("No client execution"), Client->Requests, 0);
            Test.TestEqual(TEXT("Script calculation"), Server->Score, 101);
            Test.TestEqual(TEXT("Replicated score"), Client->Score, 101);
            Test.TestEqual(TEXT("Owner confirmation"), Client->Confirmed, 101);
            Test.TestEqual(TEXT("No host confirmation"), Server->Confirmed, 0);
            Test.TestEqual(TEXT("Server multicast"), Server->Broadcast, 101);
            Test.TestEqual(TEXT("Client multicast"), Client->Broadcast, 101);
            Test.TestEqual(TEXT("Client RepNotify"), Client->Notifications, 1);
            Test.TestEqual(TEXT("No server RepNotify"), Server->Notifications, 0);
            Test.TestEqual(TEXT("Server script state"), Server->ScriptValue, 102);
            Test.TestEqual(TEXT("Client script state"), Client->ScriptValue, 102);
            return true;
        }
        return false;
    }
};

bool FScriptNetworkTest::RunTest(const FString&)
{
    if (!TestNull(TEXT("No active PIE session"), GEditor->PlayWorld)) return false;
    FRequestPlaySessionParams Params;
    Params.EditorPlaySettings = NewObject<ULevelEditorPlaySettings>();
    Params.EditorPlaySettings->SetPlayNetMode(PIE_ListenServer);
    Params.EditorPlaySettings->SetRunUnderOneProcess(true);
    Params.EditorPlaySettings->SetPlayNumberOfClients(2);
    GEditor->RequestPlaySession(Params);
    ADD_LATENT_AUTOMATION_COMMAND(FWaitForNetworkProbe(*this));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}
// A temporary editor-world actor is duplicated into PIE without saving a level.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlacedScriptTest, "BlueprintScript.P5.Placed",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

DEFINE_LATENT_AUTOMATION_COMMAND_TWO_PARAMETER(FCheckPlacedScript, FAutomationTestBase*, Test, FName, ActorName);
bool FCheckPlacedScript::Update()
{
    UWorld* World = GEditor->PlayWorld;
    if (!World || !World->HasBegunPlay())
    {
        if (GetCurrentRunTime() < 30) return false;
        Test->AddError(TEXT("Timed out waiting for placed actor"));
        return true;
    }
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        if (It->GetFName() != ActorName) continue;
        Test->TestFalse(TEXT("Placed script ran on BeginPlay"), It->CanBeDamaged());
        return true;
    }
    Test->AddError(TEXT("PIE did not duplicate the placed actor"));
    return true;
}

DEFINE_LATENT_AUTOMATION_COMMAND_TWO_PARAMETER(FCleanupPlacedScript, FAutomationTestBase*, Test, TWeakObjectPtr<AActor>, Actor);
bool FCleanupPlacedScript::Update()
{
    if (GEditor->PlayWorld && GetCurrentRunTime() < 30) return false;
    if (Actor.IsValid())
    {
        Test->TestNull(TEXT("Session restored on PIE exit"),
            Actor->GetClass()->FindFunctionByName(TEXT("ReceiveBeginPlay__puerts_mixin__")));
        Actor->GetWorld()->DestroyActor(Actor.Get(), false, false);
    }
    return true;
}

bool FPlacedScriptTest::RunTest(const FString&)
{
    if (!TestNull(TEXT("No active PIE session"), GEditor->PlayWorld)) return false;
    UWorld* EditorWorld = GEditor->GetEditorWorldContext().World();
    auto* Class = LoadClass<AActor>(nullptr, TEXT("/Game/BlueprintScriptTests/BP_AutoBinding.BP_AutoBinding_C"));
    if (!TestNotNull(TEXT("Placed blueprint"), Class)) return false;
    FActorSpawnParameters Params;
    Params.ObjectFlags = RF_NoFlags;
    Params.bCreateActorPackage = false;
    UPackage* LevelPackage = EditorWorld->GetCurrentLevel()->GetOutermost();
    const bool bDirty = LevelPackage->IsDirty();
    auto* Actor = EditorWorld->SpawnActor<AActor>(Class, Params);
    if (!bDirty) LevelPackage->SetDirtyFlag(false);
    if (!TestNotNull(TEXT("Editor placement"), Actor)) return false;
    TestTrue(TEXT("No script execution in editor world"), Actor->CanBeDamaged());
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    ADD_LATENT_AUTOMATION_COMMAND(FCheckPlacedScript(this, Actor->GetFName()));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    ADD_LATENT_AUTOMATION_COMMAND(FCleanupPlacedScript(this, Actor));
    return true;
}
#endif
