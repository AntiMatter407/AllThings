#include "BlueprintScriptSubsystem.h"
#include "BlueprintScriptClass.h"
#include "BlueprintScriptHost.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "UObject/StrongObjectPtr.h"
#include "Interfaces/IPluginManager.h"
#include "PapiBackendQuickjs.h"
#include "ScriptEnvMixinApi.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonSerializer.h"

namespace
{
    // Puerts patches UFunctions on the class, so two VMs must not claim the same class.
    TMap<TWeakObjectPtr<UClass>, TWeakPtr<FBlueprintScriptSession>> BoundClasses;

    // Mount plugin content and only the compiler outputs approved by InstallCompiled.
    // CommonJS resolution, module caching and evaluation belong to Puerts.
    class FScriptLoader final : public puerts::IScriptFileLoader
    {
    public:
        FScriptLoader()
        {
            Root = IPluginManager::Get().FindPlugin(TEXT("Puerts"))->GetContentDir() / TEXT("JavaScript");
            Files.Add(TEXT("dispatch.js"), IPluginManager::Get().FindPlugin(TEXT("BlueprintScript"))->GetContentDir()
                / TEXT("Runtime/dispatch.js"));
        }

        bool ReadFile(const FString& Path, TArray<uint8>& Bytes, FString& DebugPath) override
        {
            if (const FString* File = Files.Find(Path))
                return puerts::FDefaultScriptFileLoader::ReadFileByFullPath(*File, Bytes, DebugPath);
            return Path.StartsWith(TEXT("puerts/")) && !Path.Contains(TEXT("..")) &&
                puerts::FDefaultScriptFileLoader::ReadFileByFullPath(Root / Path, Bytes, DebugPath);
        }

        TMap<FString, FString> Files;
    private:
        FString Root;
    };

    struct FCompiledEnvironment
    {
        TStrongObjectPtr<UBlueprintScriptHost> Host{NewObject<UBlueprintScriptHost>()};
        std::shared_ptr<FScriptLoader> Loader = std::make_shared<FScriptLoader>();
        puerts::FScriptEnv Env{puerts::FPapiBackendQuickjs::Create, Loader, std::make_shared<puerts::FDefaultLogger>(), -1};
        uint64 NextModule = 0;

        FCompiledEnvironment()
        {
            puerts::EnableMixin(Env);
            Env.Start(TEXT("dispatch.js"), {{TEXT("Host"), Host.Get()}});
            UE_LOG(LogTemp, Display, TEXT("BlueprintScript: started shared Puerts environment"));
        }
    };

    TWeakPtr<FCompiledEnvironment> SharedEnvironment;
}

class FBlueprintScriptSession
{
public:
    explicit FBlueprintScriptSession(UClass* InClass) : Target(InClass)
    {
        BoundClasses.Add(Target, TWeakPtr<FBlueprintScriptSession>());
    }

    ~FBlueprintScriptSession()
    {
        if (Environment)
        {
            // The final environment destructor restores all remaining classes via Puerts.
            if (Environment.GetSharedReferenceCount() > 1 && Target.IsValid() && !Module.IsEmpty())
                Environment->Host->Release.Broadcast(Target.Get(), Module);
            Environment->Loader->Files.Remove(Module);
            Environment.Reset();
        }
        Legacy.Reset();
        BoundClasses.Remove(Target);
    }

    // Explicit, standalone JS entry points have their own argv contract.
    bool Start(const FString& Entry, const TArray<FName>& Methods)
    {
        auto Loader = std::make_shared<FScriptLoader>();
        Loader->Files.Add(TEXT("entry.js"), Entry);
        Legacy = MakeUnique<puerts::FScriptEnv>(puerts::FPapiBackendQuickjs::Create,
            Loader, std::make_shared<puerts::FDefaultLogger>(), -1);
        puerts::EnableMixin(*Legacy);
        Legacy->Start(TEXT("entry.js"), {{TEXT("Target"), Target.Get()}});
        return Verify(Methods);
    }

    bool Install(const FString& Entry, const TArray<FString>& Allowed, int32 Depth, const TArray<FName>& Methods)
    {
        Environment = SharedEnvironment.Pin();
        if (!Environment)
        {
            Environment = MakeShared<FCompiledEnvironment>();
            SharedEnvironment = Environment;
        }
        if (!Environment->Host->Install.IsBound()) return false;
        Module = FString::Printf(TEXT("compiled/%llu.js"), ++Environment->NextModule);
        Environment->Loader->Files.Add(Module, Entry);
        Environment->Host->Install.Broadcast(Target.Get(), Module, Allowed, Depth);
        return Verify(Methods);
    }

private:
    bool Verify(const TArray<FName>& Methods) const
    {
        for (FName Method : Methods)
        {
            if (!Target->FindFunctionByName(*FString::Printf(TEXT("%s__puerts_mixin__"), *Method.ToString())))
                return false;
        }
        return true;
    }

    TWeakObjectPtr<UClass> Target;
    TSharedPtr<FCompiledEnvironment> Environment;
    TUniquePtr<puerts::FScriptEnv> Legacy;
    FString Module;
};

bool UBlueprintScriptSubsystem::Bind(UClass* Class, const FString& EntryFile, const TArray<FName>& Methods)
{
    if (!IsInGameThread() || Sessions.Contains(Class) || !IsValid(Class) || !Cast<UBlueprintGeneratedClass>(Class) || !BlueprintScript::IsSupportedBlueprintClass(Class) ||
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

    auto Candidate = MakeShared<FBlueprintScriptSession>(Class);
    if (!Candidate->Start(EntryFile, Methods))
    {
        return false;
    }
    BoundClasses.Add(Class, Candidate);
    Sessions.Add(Class, Candidate);
    return true;
}

UBlueprintScriptSubsystem::FResolveManifest& UBlueprintScriptSubsystem::EditorResolver()
{
    static FResolveManifest Resolver;
    return Resolver;
}

void UBlueprintScriptSubsystem::BindActorClass(UClass* Class)
{
    if (!IsValid(Class) || !Cast<UBlueprintGeneratedClass>(Class) || !BlueprintScript::IsSupportedBlueprintClass(Class) || Sessions.Contains(Class) ||
        CheckedClasses.Contains(Class)) return;

    // PIE clients share UClasses. Keep the mixin until the last game instance releases it.
    if (auto* Shared = BoundClasses.Find(Class))
    {
        if (auto Existing = Shared->Pin()) Sessions.Add(Class, Existing);
        return;
    }
    const FString Package = Class->GetOutermost()->GetName();
    if (!Package.StartsWith(TEXT("/Game/")) || Class->GetName() != FPaths::GetCleanFilename(Package) + TEXT("_C")) return;
    CheckedClasses.Add(Class);
    FString Manifest;
    if (EditorResolver().IsBound())
    {
        Manifest = EditorResolver().Execute(Package);
    }
    else
    {
        Manifest = FPaths::ProjectContentDir() / TEXT("BlueprintScript/Runtime") / (Package.Mid(6) + TEXT(".bindings.json"));
        if (!FPaths::FileExists(Manifest)) return;
    }
    if (!Manifest.IsEmpty() && !InstallCompiled(Class, Manifest, true))
    {
        UE_LOG(LogTemp, Error, TEXT("BlueprintScript: cannot bind %s from %s"), *Class->GetPathName(), *Manifest);
    }
}

bool UBlueprintScriptSubsystem::BindCompiled(UClass* Class, const FString& Manifest)
{
    return InstallCompiled(Class, Manifest, false);
}

bool UBlueprintScriptSubsystem::InstallCompiled(UClass* Class, const FString& Manifest, bool bAutomatic)
{
    if (!IsInGameThread() || Sessions.Contains(Class) || !IsValid(Class) || !Cast<UBlueprintGeneratedClass>(Class) || !BlueprintScript::IsSupportedBlueprintClass(Class) ||
        BoundClasses.Contains(Class) || !Manifest.EndsWith(TEXT(".bindings.json"))) return false;

    FString Json;
    if (!FFileHelper::LoadFileToString(Json, *Manifest)) return false;
    TSharedPtr<FJsonObject> Root;
    const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Root) || !Root ||
        !Root->TryGetArrayField(TEXT("methods"),Rows)) return false;

    TArray<FName> Methods;
    int32 Depth = 0;
    Root->TryGetNumberField(TEXT("depth"),Depth);
    if (Depth < 0 || Depth > 128) return false;
    const FString Entry = Manifest.LeftChop(14) + (Depth ? TEXT(".runtime.js") : TEXT(".js"));
    if (!FPaths::FileExists(Entry)) return false;
    TArray<FString> Allowed;
    for (const auto& Value : *Rows)
    {
        const TSharedPtr<FJsonObject>* Row = nullptr;
        FString Kind, Name;
        if (!Value->TryGetObject(Row) || !(*Row)->TryGetStringField(TEXT("kind"),Kind) ||
            !(*Row)->TryGetStringField(TEXT("name"),Name)) return false;
        bool Override = false;
        if (Kind != TEXT("Override") && (Kind != TEXT("Method") ||
            !(*Row)->TryGetBoolField(TEXT("override"),Override) || !Override)) continue;
        UFunction* Function = Class->FindFunctionByName(*Name);
        if (!Function || Function->GetName()!=Name || Function->HasAnyFunctionFlags(FUNC_Static|FUNC_Final|FUNC_Net))
            return false;
        const bool Graph = Cast<UBlueprintGeneratedClass>(Function->GetOuterUClass()) != nullptr;
        const TArray<TSharedPtr<FJsonValue>>* Params = nullptr;
        if ((!Graph && !Function->HasAnyFunctionFlags(FUNC_BlueprintEvent)) ||
            !(*Row)->TryGetArrayField(TEXT("parameters"),Params) ||
            Function->NumParms != Params->Num() + (Function->GetReturnProperty() ? 1 : 0)) return false;
        Methods.Add(*Name);
        Allowed.Add(Name);
    }
    if (Methods.IsEmpty()) return bAutomatic;
    auto Candidate = MakeShared<FBlueprintScriptSession>(Class);
    if (!Candidate->Install(Entry, Allowed, Depth, Methods)) return false;
    BoundClasses.Add(Class, Candidate);
    Sessions.Add(Class, Candidate);
    UE_LOG(LogTemp, Display, TEXT("BlueprintScript: bound %s [%s]"), *Class->GetPathName(), *FString::Join(Allowed, TEXT(", ")));
    return true;
}

void UBlueprintScriptSubsystem::Deinitialize()
{
    Sessions.Reset();
    CheckedClasses.Reset();
    Super::Deinitialize();
}
