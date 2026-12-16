#include "ApplyBlueprintScriptCommandlet.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetRegistry/ARFilter.h"
#include "ActorScript.h"
#include "ScriptBinding.h"
#include "ScriptDocument.h"
#include "Engine/Blueprint.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/PackageName.h"
#include "Misc/SecureHash.h"
#include "UObject/SavePackage.h"

static int32 ProcessBlueprintScript(const FString& Asset, bool Apply)
{
    using namespace ScriptBlueprint;
    auto Fail = [](const FString& Reason)
    {
        UE_LOG(LogTemp, Error, TEXT("ScriptBlueprint: %s"), *Reason);
        return 1;
    };
    if (!Asset.StartsWith(TEXT("/Game/")) ||
        !FPackageName::IsValidLongPackageName(Asset))
        return Fail(TEXT("Expected -Asset=/Game/Folder/BP_Name [-Apply]"));
    const FString File = FPackageName::LongPackageNameToFilename(Asset,FPackageName::GetAssetPackageExtension());
    if (!FPaths::FileExists(File)) return Fail(TEXT("Missing asset: ") + File);
    const auto Original = FMD5Hash::HashFile(*File);
    const FString ObjectPath = Asset + TEXT(".") + FPackageName::GetLongPackageAssetName(Asset);
    auto* BP = LoadObject<UBlueprint>(nullptr,*ObjectPath);
    if (!BP || BP->GetPathName() != ObjectPath || !IsActorScript(*BP)) return Fail(TEXT("Unsupported Blueprint or redirector"));
    FScriptDocument Doc;
    Doc.Path = BoundPath(*BP);
    if (Doc.Path.IsEmpty() || !Doc.Reload(false)) return Fail(TEXT("Cannot read bound script: ") + Doc.Path);
    const FString Name = FPaths::GetBaseFilename(Doc.Path);
    const FString Before = ActorSource(*BP,Name);
    if (!SyncActor(*BP,Doc,EActorTransfer::Load)) return Fail(TEXT("Import rejected. ") + Doc.Problem.ToString());
    const FString Expected = ActorSource(*BP,Name);
    if (Before.Equals(Expected,ESearchCase::CaseSensitive))
    {
        UE_LOG(LogTemp,Display,TEXT("ScriptBlueprint: NO CHANGE %s"),*Asset);
        return 0;
    }
    UE_LOG(LogTemp,Display,TEXT("ScriptBlueprint: %s -> %s\nBefore:\n%sAfter:\n%s"),*Doc.Path,*Asset,*Before,*Expected);
    FKismetEditorUtilities::CompileBlueprint(BP);
    if ((BP->Status != BS_UpToDate && BP->Status != BS_UpToDateWithWarnings) ||
        !Expected.Equals(ActorSource(*BP,Name),ESearchCase::CaseSensitive))
        return Fail(TEXT("Compilation failed or changed the imported values"));
    if (!Apply)
    {
        UE_LOG(LogTemp,Display,TEXT("ScriptBlueprint: PREVIEW ONLY"));
        return 0;
    }
    auto& Files = IFileManager::Get();
    const FString Backup = FPaths::ProjectSavedDir() / TEXT("ScriptBlueprint/Backups") /
        FGuid::NewGuid().ToString() / (Asset.Mid(6) + TEXT(".uasset"));
    const FString Source = Doc.Text;
    if (!Original.IsValid() || Files.IsReadOnly(*File) || !Doc.Reload(false) ||
        !Source.Equals(Doc.Text,ESearchCase::CaseSensitive) || Original != FMD5Hash::HashFile(*File))
        return Fail(TEXT("Read-only asset or input changed during import"));
    if (!Files.MakeDirectory(*FPaths::GetPath(Backup),true) || Files.Copy(*Backup,*File,false) != COPY_OK ||
        Original != FMD5Hash::HashFile(*Backup)) return Fail(TEXT("Backup failed"));
    UE_LOG(LogTemp,Display,TEXT("ScriptBlueprint: BACKUP %s"),*Backup);
    FSavePackageArgs Args;
    Args.TopLevelFlags = RF_Public | RF_Standalone;
    if (!UPackage::SavePackage(BP->GetOutermost(),BP,*File,Args)) return Fail(TEXT("Save failed. Backup: ") + Backup);
    UE_LOG(LogTemp,Display,TEXT("ScriptBlueprint: SAVED %s"),*Asset);
    return 0;
}

int32 UApplyBlueprintScriptCommandlet::Main(const FString& Params)
{
    FString Asset, Input;
    const bool Apply = FParse::Param(*Params,TEXT("Apply"));
    const bool ByAsset = FParse::Value(*Params,TEXT("Asset="),Asset);
    const bool ByScript = FParse::Value(*Params,TEXT("Script="),Input);
    if (ByAsset == ByScript || (ByScript && Input.IsEmpty()))
    {
        UE_LOG(LogTemp,Error,TEXT("Specify exactly one of -Asset=/Game/... or -Script=<file or directory>"));
        return 1;
    }
    if (ByAsset) return ProcessBlueprintScript(Asset,Apply);
    auto Absolute = [](const FString& Path)
    {
        FString Full = FPaths::ConvertRelativePathToFull(FPaths::IsRelative(Path) ? FPaths::ProjectDir() / Path : Path);
        FPaths::NormalizeFilename(Full);
        return Full;
    };
    Input = Absolute(Input);
    TArray<FString> Files;
    if (FPaths::DirectoryExists(Input))
        IFileManager::Get().FindFilesRecursive(Files,*Input,TEXT("*.ts"),true,false);
    else if (FPaths::FileExists(Input)) Files.Add(Input);
    TMap<FString,TArray<UBlueprint*>> Bindings;
    for (const auto& File : Files)
    {
        if (!File.EndsWith(TEXT(".ts")) || File.EndsWith(TEXT(".d.ts"))) continue;
        Bindings.FindOrAdd(Absolute(File).ToLower());
    }
    if (Bindings.IsEmpty())
    {
        UE_LOG(LogTemp,Error,TEXT("No TypeScript files in %s"),*Input);
        return 1;
    }
    auto& Registry = IAssetRegistry::GetChecked();
    Registry.ScanPathsSynchronous({TEXT("/Game/")},true);
    Registry.WaitForCompletion();
    FARFilter Filter;
    Filter.PackagePaths.Add(TEXT("/Game"));
    Filter.bRecursivePaths = true;
    Filter.ClassPaths.Add(UBlueprint::StaticClass()->GetClassPathName());
    Filter.bRecursiveClasses = true;
    TArray<FAssetData> Assets;
    Registry.GetAssets(Filter,Assets);
    UE_LOG(LogTemp,Display,TEXT("ScriptBlueprint: scanning %d Blueprint assets"),Assets.Num());
    for (const auto& Data : Assets)
    {
        auto* BP = LoadObject<UBlueprint>(nullptr,*Data.GetObjectPathString());
        if (!BP) continue;
        FString Bound = ScriptBlueprint::BoundPath(*BP);
        if (Bound.IsEmpty()) continue;
        if (auto* Match = Bindings.Find(Absolute(Bound).ToLower())) Match->AddUnique(BP);
    }
    bool Invalid = false;
    TArray<UBlueprint*> Work;
    for (auto& Pair : Bindings)
    {
        if (Pair.Value.Num() != 1 || !ScriptBlueprint::IsActorScript(*Pair.Value[0]))
        {
            UE_LOG(LogTemp,Error,TEXT("Expected one supported Blueprint for %s, found %d"),*Pair.Key,Pair.Value.Num());
            Invalid = true;
        }
        else Work.Add(Pair.Value[0]);
    }
    if (Invalid) return 1;
    Work.Sort([](const UBlueprint& A,const UBlueprint& B)
    {
        auto Depth = [](UClass* Class)
        {
            int32 Count = 0;
            for (; Class; Class = Class->GetSuperClass()) ++Count;
            return Count;
        };
        int32 Left = Depth(A.ParentClass), Right = Depth(B.ParentClass);
        return Left == Right ? A.GetPathName() < B.GetPathName() : Left < Right;
    });
    TArray<FString> Packages;
    for (auto* BP : Work) Packages.Add(BP->GetOutermost()->GetName());
    for (const auto& Package : Packages)
        if (ProcessBlueprintScript(Package,Apply)) return 1;
    return 0;
}
