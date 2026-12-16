#include "ScriptBlueprintSubsystem.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Interfaces/IPluginManager.h"
#include "PapiBackendQuickjs.h"
#include "ScriptEnvMixinApi.h"

namespace
{
    // Puerts patches UFunctions on the class, so two VMs must not claim the same class.
    TSet<TWeakObjectPtr<UClass>> BoundClasses;

    class FScriptLoader final : public puerts::IScriptFileLoader
    {
    public:
        explicit FScriptLoader(const FString& InEntry) : Entry(InEntry)
        {
            Root = IPluginManager::Get().FindPlugin(TEXT("Puerts"))->GetContentDir() / TEXT("JavaScript");
        }

        virtual bool ReadFile(const FString& Path, TArray<uint8>& Bytes, FString& DebugPath) override
        {
            if (Path == TEXT("entry.js"))
            {
                return puerts::FDefaultScriptFileLoader::ReadFileByFullPath(Entry, Bytes, DebugPath);
            }
            return Path.StartsWith(TEXT("puerts/")) && !Path.Contains(TEXT("..")) &&
                puerts::FDefaultScriptFileLoader::ReadFileByFullPath(Root / Path, Bytes, DebugPath);
        }

    private:
        FString Root;
        FString Entry;
    };
}

class FScriptBlueprintSession
{
public:
    explicit FScriptBlueprintSession(UClass* InClass) : Target(InClass)
    {
        BoundClasses.Add(Target);
    }

    ~FScriptBlueprintSession()
    {
        // FScriptEnv destruction runs the mixin extension's Restore before releasing ownership.
        Env.Reset();
        BoundClasses.Remove(Target);
    }

    bool Start(const FString& Entry, const TArray<FName>& Methods)
    {
        Env = MakeUnique<puerts::FScriptEnv>(puerts::FPapiBackendQuickjs::Create,
            std::make_shared<FScriptLoader>(Entry), std::make_shared<puerts::FDefaultLogger>(), -1);
        puerts::EnableMixin(*Env);
        Env->Start(TEXT("entry.js"), {{TEXT("Target"), Target.Get()}});
        for (FName Method : Methods)
        {
            if (!Target->FindFunctionByName(*FString::Printf(TEXT("%s__puerts_mixin__"), *Method.ToString())))
            {
                return false;
            }
        }
        return true;
    }

private:
    TWeakObjectPtr<UClass> Target;
    TUniquePtr<puerts::FScriptEnv> Env;
};

bool UScriptBlueprintSubsystem::Bind(UClass* Class, const FString& EntryFile, const TArray<FName>& Methods)
{
    if (!IsInGameThread() || Session || !IsValid(Class) || !Cast<UBlueprintGeneratedClass>(Class) ||
        Methods.IsEmpty() || BoundClasses.Contains(Class) || !FPaths::FileExists(EntryFile))
    {
        return false;
    }
    for (FName Method : Methods)
    {
        if (!Class->FindFunctionByName(Method))
        {
            return false;
        }
    }

    auto Candidate = MakeShared<FScriptBlueprintSession>(Class);
    if (!Candidate->Start(EntryFile, Methods))
    {
        return false;
    }
    Session = Candidate;
    return true;
}

void UScriptBlueprintSubsystem::Deinitialize()
{
    Session.Reset();
    Super::Deinitialize();
}
