#include "BlueprintScriptClass.h"
#include "BlueprintCreation.h"
#include "ScriptComponents.h"
#include "ScriptBinding.h"
#include "ScriptDocument.h"
#include "ScriptVariables.h"
#include "ScriptFunctions.h"
#include "ScriptGraphs.h"
#include "ActorScript.h"
#include "Components/SceneComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Blueprint.h"
#include "ScriptClass.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/SCS_Node.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/PackageName.h"
#include "UObject/UObjectIterator.h"

namespace BlueprintScript
{
    UClass* NativeScriptType(FString Type)
    {
        if (!Type.RemoveFromStart(TEXT("UE."),ESearchCase::CaseSensitive)) return nullptr;
        UClass* Match = nullptr;
        for (TObjectIterator<UClass> It; It; ++It)
        {
            if (!It->HasAnyClassFlags(CLASS_Native) || !It->GetName().Equals(Type,ESearchCase::CaseSensitive)) continue;
            if (Match) return nullptr;
            Match = *It;
        }
        return Match;
    }

    static bool CreateMembers(UBlueprint& BP, const FJsonObject& Schema, FText& Problem)
    {
        for (const auto& Entry : Schema.GetArrayField(TEXT("interfaces")))
        {
            auto* Interface = ResolveScriptClass(Entry->AsString(),*Schema.GetObjectField(TEXT("settings")),true);
            if (!Interface || !Interface->HasAnyClassFlags(CLASS_Interface) ||
                !FBlueprintEditorUtils::ImplementNewInterface(&BP,Interface->GetClassPathName())) return false;
        }
        const auto& Nodes = Schema.GetArrayField(TEXT("nodes"));
        if (!Nodes.IsEmpty() && !ApplyComponents(BP,Nodes,Problem)) return false;
        FKismetEditorUtilities::CompileBlueprint(&BP);
        if (!BP.GeneratedClass || BP.Status == BS_Error) return false;
        const auto& Functions = Schema.GetArrayField(TEXT("functions"));
        if (!Functions.IsEmpty() && !ApplyScriptFunctions(BP,Functions,{},true,Problem)) return false;
        const auto& Rows = Schema.GetArrayField(TEXT("rows"));
        if (!Rows.IsEmpty() && !ApplyScriptVariables(BP,Rows,true,Problem)) return false;
        if (!Functions.IsEmpty()) RememberFunctions(BP,&Functions);
        return true;
    }

    bool PrepareBlueprints(const TSet<FString>& Packages, bool CreateMissing,
        TArray<UBlueprint*>& Work, TMap<FString,FString>& NewSources)
    {
        TMap<FString,UBlueprint*> Ready;
        TSet<FString> Visiting;
        TFunction<UBlueprint*(const FString&)> Resolve = [&](const FString& Asset)->UBlueprint*
        {
            auto Fail = [&](const FString& Reason)->UBlueprint*
            {
                UE_LOG(LogTemp,Error,TEXT("BlueprintScript: %s: %s"),*Asset,*Reason);
                return nullptr;
            };
            if (auto* Existing = Ready.FindRef(Asset)) return Existing;
            if (Visiting.Contains(Asset)) return Fail(TEXT("Cyclic parent reference"));
            Visiting.Add(Asset);
            const FString Path = PathForPackage(Asset);
            if (Path.IsEmpty()) return Fail(TEXT("Invalid project path or suffix"));
            const FString Name = FPackageName::GetLongPackageAssetName(Asset);
            const FString ObjectPath = Asset + TEXT(".") + Name;
            UBlueprint* BP = nullptr;
            if (FPackageName::DoesPackageExist(Asset))
            {
                BP = LoadObject<UBlueprint>(nullptr,*ObjectPath);
                if (!BP || BP->GetPathName()!=ObjectPath || !IsSupportedBlueprint(*BP))
                    return Fail(TEXT("Unsupported asset or redirector"));
            }
            else
            {
                if (!CreateMissing || !Packages.Contains(Asset)) return Fail(TEXT("Missing Blueprint. Select this script with -CreateMissing"));
                if (FindPackage(nullptr,*Asset) || Name.Len() >= NAME_SIZE || FName(*Name).IsNone())
                    return Fail(TEXT("Invalid or occupied package"));
                FScriptDocument Doc;
                Doc.Path = Path;
                TSharedPtr<FJsonObject> Schema;
                if (!Doc.Reload(false) || !ReadBlueprintDeclaration(Doc.Text,Schema,Doc.Problem,nullptr,true))
                    return Fail(Doc.Problem.ToString());
                const FString Module = Schema->GetStringField(TEXT("module"));
                UClass* Parent = nullptr;
                if (Module.IsEmpty()) Parent = ResolveScriptClass(Schema->GetStringField(TEXT("parent")),*Schema->GetObjectField(TEXT("settings")),false);
                else
                {
                    const FString ParentFile = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / FPaths::GetPath(Path) / (Module+TEXT(".ts")));
                    const FString ParentAsset = PackageForScript(ParentFile);
                    if (ParentAsset.IsEmpty()) return Fail(TEXT("Invalid parent module: ") + Module);
                    auto* ParentBP = Resolve(ParentAsset);
                    if (!ParentBP) return nullptr;
                    Parent = ParentBP->GeneratedClass;
                }
                if (!IsSupportedBlueprintClass(Parent) || !FKismetEditorUtilities::CanCreateBlueprintOfClass(Parent))
                    return Fail(TEXT("Unsupported or unresolved parent: ") + Schema->GetStringField(TEXT("parent")));
                UPackage* Package = CreatePackage(*Asset);
                BP = FKismetEditorUtilities::CreateBlueprint(Parent,Package,*Name,BPTYPE_Normal,
                    UBlueprint::StaticClass(),UBlueprintGeneratedClass::StaticClass());
                if (!BP || !CreateMembers(*BP,*Schema,Doc.Problem) ||
                    !SyncActor(*BP,Doc,EActorTransfer::Load,true) ||
                    !ReadBlueprintDeclaration(Doc.Text,Schema,Doc.Problem,BP) ||
                    !ApplyScriptGraphs(*BP,Schema->GetArrayField(TEXT("graphs")),Doc.Problem,true))
                    return Fail(TEXT("Cannot reconstruct interface, component or defaults. ") + Doc.Problem.ToString());
                NewSources.Add(Asset,Doc.Text);
                UE_LOG(LogTemp,Display,TEXT("BlueprintScript: CREATE %s -> %s"),*Path,*Asset);
            }
            Ready.Add(Asset,BP);
            if (Packages.Contains(Asset)) Work.Add(BP);
            return BP;
        };
        for (const FString& Package : Packages) if (!Resolve(Package)) return false;
        return true;
    }
}
