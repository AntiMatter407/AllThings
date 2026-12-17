#include "Tests/BlueprintScriptProbe.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "BlueprintScriptSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"

namespace BlueprintScriptProbe
{
    static const TArray<FName> Methods = {TEXT("ReceiveBeginPlay"), TEXT("ProbeInteract"), TEXT("ReadCalls")};
    struct FOriginalMethod
    {
        FNativeFuncPtr Native;
        EFunctionFlags Flags;
        TArray<uint8> Script;
    };
    static TStrongObjectPtr<UClass> LastClass;
    static TMap<FName, FOriginalMethod> Originals;

    bool Run(UWorld* World, FAutomationTestBase& Test)
    {
        if (!World || !World->HasBegunPlay() || !World->GetGameInstance())
        {
            Test.AddError(TEXT("Expected a playing world"));
            return false;
        }
        UClass* Class = LoadClass<AActor>(nullptr, TEXT("/Game/BlueprintScriptTests/BP_P1.BP_P1_C"));
        if (!Test.TestNotNull(TEXT("Existing Blueprint class"), Class))
        {
            return false;
        }
        auto* Speed = FindFProperty<FIntProperty>(Class, TEXT("Speed"));
        auto* Begins = FindFProperty<FIntProperty>(Class, TEXT("BeginCount"));
        auto* Runtime = World->GetGameInstance()->GetSubsystem<UBlueprintScriptSubsystem>();
        if (!Speed || !Begins || !Runtime || !Class->ImplementsInterface(UBlueprintScriptProbe::StaticClass()))
        {
            Test.AddError(TEXT("Missing fixture members or subsystem"));
            return false;
        }
        const FString Entry = IPluginManager::Get().FindPlugin(TEXT("BlueprintScript"))->GetBaseDir() /
            TEXT("Tests/P1/ActorProbe.js");
        if (World->WorldType == EWorldType::PIE)
        {
            LastClass.Reset(Class);
            Originals.Reset();
            for (FName Method : Methods)
            {
                UFunction* Function = Class->FindFunctionByName(Method);
                if (!Test.TestNotNull(*Method.ToString(), Function)) return false;
                Originals.Add(Method, FOriginalMethod{Function->GetNativeFunc(), Function->FunctionFlags, Function->Script});
            }
        }
        Test.TestFalse(TEXT("Missing reflected method rejected"), Runtime->Bind(Class, Entry, {TEXT("MissingMethod")}));
        if (!Test.TestTrue(TEXT("Puerts methods installed"), Runtime->Bind(Class, Entry, Methods)))
        {
            return false;
        }
        Test.TestFalse(TEXT("Duplicate binding rejected"), Runtime->Bind(Class, Entry, Methods));

        AActor* A = World->SpawnActor<AActor>(Class);
        AActor* B = World->SpawnActor<AActor>(Class);
        if (!A || !B)
        {
            Test.AddError(TEXT("Actor spawn failed"));
            return false;
        }
        auto ReadCalls = [](AActor* Actor)
        {
            int32 Count = -1;
            Actor->ProcessEvent(Actor->FindFunctionChecked(TEXT("ReadCalls")), &Count);
            return Count;
        };
        Test.TestEqual(TEXT("A BeginPlay once"), Begins->GetPropertyValue_InContainer(A), 1);
        Test.TestEqual(TEXT("B BeginPlay once"), Begins->GetPropertyValue_InContainer(B), 1);
        Speed->SetPropertyValue_InContainer(A, 100);
        Speed->SetPropertyValue_InContainer(B, 200);
        Test.TestEqual(TEXT("A interface return"), IBlueprintScriptProbe::Execute_ProbeInteract(A, 3), 103);
        Test.TestEqual(TEXT("B script state isolated"), ReadCalls(B), 0);
        Test.TestEqual(TEXT("B interface return"), IBlueprintScriptProbe::Execute_ProbeInteract(B, 7), 207);
        Test.TestEqual(TEXT("A reflected property"), Speed->GetPropertyValue_InContainer(A), 103);
        Test.TestEqual(TEXT("B reflected property"), Speed->GetPropertyValue_InContainer(B), 207);
        Test.TestEqual(TEXT("A new function"), ReadCalls(A), 1);
        Test.TestEqual(TEXT("B new function"), ReadCalls(B), 1);
        Test.AddInfo(FString::Printf(TEXT("BeginPlay %d/%d, Speed %d/%d, ReadCalls %d/%d"),
            Begins->GetPropertyValue_InContainer(A), Begins->GetPropertyValue_InContainer(B),
            Speed->GetPropertyValue_InContainer(A), Speed->GetPropertyValue_InContainer(B), ReadCalls(A), ReadCalls(B)));
        A->Destroy();
        B->Destroy();
        return !Test.HasAnyErrors();
    }

    bool VerifyReleased(FAutomationTestBase& Test)
    {
        UClass* Class = LastClass.Get();
        if (Test.TestNotNull(TEXT("Class retained for teardown checks"), Class))
        {
            for (FName Method : Methods)
            {
                Test.TestNull(TEXT("Mixin removed"), Class->FindFunctionByName(
                    *FString::Printf(TEXT("%s__puerts_mixin__"), *Method.ToString())));
                UFunction* Function = Class->FindFunctionByName(Method);
                const auto* Original = Originals.Find(Method);
                Test.TestTrue(*FString::Printf(TEXT("%s implementation restored"), *Method.ToString()),
                    Function && Original && Function->GetNativeFunc() == Original->Native &&
                    Function->FunctionFlags == Original->Flags && Function->Script == Original->Script);
            }
        }
        Originals.Reset();
        LastClass.Reset();
        Test.AddInfo(TEXT("Checked class after PIE shutdown"));
        return !Test.HasAnyErrors();
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintScriptGameProbe, "BlueprintScript.P1.Game",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FBlueprintScriptGameProbe::RunTest(const FString&)
{
    return BlueprintScriptProbe::Run(GEngine->GetCurrentPlayWorld(), *this);
}
#endif
