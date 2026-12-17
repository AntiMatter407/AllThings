#include "ApplyBlueprintScriptCommandlet.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetRegistry/ARFilter.h"
#include "ActorScript.h"
#include "BlueprintCreation.h"
#include "ScriptBinding.h"
#include "ScriptDocument.h"
#include "ScriptVariables.h"
#include "Engine/Blueprint.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/PackageName.h"
#include "Misc/SecureHash.h"
#include "UObject/SavePackage.h"

static int32 ProcessBlueprintScript(UBlueprint* BP, bool Apply, const FString* NewSource, const FString& Before)
{
    using namespace BlueprintScript;
    auto Fail = [](const FString& Reason)
    {
        UE_LOG(LogTemp, Error, TEXT("BlueprintScript: %s"), *Reason);
        return 1;
    };
    const FString Asset = BP->GetOutermost()->GetName();
    const FString File = FPackageName::LongPackageNameToFilename(Asset,FPackageName::GetAssetPackageExtension());
    if (NewSource && FPaths::FileExists(File)) return Fail(TEXT("Destination appeared: ") + File);
    const auto Original = NewSource ? FMD5Hash() : FMD5Hash::HashFile(*File);
    FScriptDocument Doc;
    Doc.Path = BoundPath(*BP);
    if (Doc.Path.IsEmpty() || !Doc.Reload(false)) return Fail(TEXT("Cannot read bound script: ") + Doc.Path);
    const FString Name = FPaths::GetBaseFilename(Doc.Path);
    if (NewSource && !Doc.Text.Equals(*NewSource,ESearchCase::CaseSensitive)) return Fail(TEXT("Source changed during creation"));
    if (!SyncActor(*BP,Doc,EActorTransfer::Load)) return Fail(TEXT("Import rejected. ") + Doc.Problem.ToString());
    const FString Expected = ActorSource(*BP,Name);
    if (Before.Equals(Expected,ESearchCase::CaseSensitive))
    {
        UE_LOG(LogTemp,Display,TEXT("BlueprintScript: NO CHANGE %s"),*Asset);
        return 0;
    }
    UE_LOG(LogTemp,Display,TEXT("BlueprintScript: %s -> %s\nBefore:\n%sAfter:\n%s"),*Doc.Path,*Asset,*Before,*Expected);
    FKismetEditorUtilities::CompileBlueprint(BP);
    if ((BP->Status != BS_UpToDate && BP->Status != BS_UpToDateWithWarnings) ||
        !Expected.Equals(ActorSource(*BP,Name),ESearchCase::CaseSensitive))
        return Fail(TEXT("Compilation failed or changed the imported values"));
    if (!Apply)
    {
        UE_LOG(LogTemp,Display,TEXT("BlueprintScript: PREVIEW ONLY"));
        return 0;
    }
    auto& Files = IFileManager::Get();
    if (NewSource)
    {
        if (!Doc.Reload(false) || !Doc.Text.Equals(*NewSource,ESearchCase::CaseSensitive) ||
            FPackageName::DoesPackageExist(Asset) || Files.FileExists(*File) ||
            !Files.MakeDirectory(*FPaths::GetPath(File),true)) return Fail(TEXT("Creation conflict: ") + Asset);
        FSavePackageArgs Save;
        Save.TopLevelFlags = RF_Public | RF_Standalone;
        if (!UPackage::SavePackage(BP->GetOutermost(),BP,*File,Save)) return Fail(TEXT("Creation failed: ") + Asset);
        UE_LOG(LogTemp,Display,TEXT("BlueprintScript: CREATED %s"),*Asset);
        return 0;
    }
    const FString Backup = FPaths::ProjectSavedDir() / TEXT("BlueprintScript/Backups") /
        FGuid::NewGuid().ToString() / (Asset.Mid(6) + TEXT(".uasset"));
    const FString Source = Doc.Text;
    if (!Original.IsValid() || Files.IsReadOnly(*File) || !Doc.Reload(false) ||
        !Source.Equals(Doc.Text,ESearchCase::CaseSensitive) || Original != FMD5Hash::HashFile(*File))
        return Fail(TEXT("Read-only asset or input changed during import"));
    if (!Files.MakeDirectory(*FPaths::GetPath(Backup),true) || Files.Copy(*Backup,*File,false) != COPY_OK ||
        Original != FMD5Hash::HashFile(*Backup)) return Fail(TEXT("Backup failed"));
    UE_LOG(LogTemp,Display,TEXT("BlueprintScript: BACKUP %s"),*Backup);
    // Saving a package offline has no editor session to refresh member IDs or the deletion baseline.
    if (!SyncActor(*BP,Doc,EActorTransfer::PreviewExport)) return Fail(TEXT("Cannot prepare script baseline"));
    if (Doc.Dirty())
    {
        const FString Script = FPaths::ProjectDir() / Doc.Path;
        const FString ScriptBackup = Backup + TEXT(".ts");
        if (Files.IsReadOnly(*Script) || Files.Copy(*ScriptBackup,*Script,false) != COPY_OK ||
            FMD5Hash::HashFile(*ScriptBackup) != FMD5Hash::HashFile(*Script))
            return Fail(TEXT("Cannot back up source script: ") + Doc.Path);
        UE_LOG(LogTemp,Display,TEXT("BlueprintScript: BACKUP %s"),*ScriptBackup);
    }
    FSavePackageArgs Args;
    Args.TopLevelFlags = RF_Public | RF_Standalone;
    if (!UPackage::SavePackage(BP->GetOutermost(),BP,*File,Args)) return Fail(TEXT("Save failed. Backup: ") + Backup);
    UE_LOG(LogTemp,Display,TEXT("BlueprintScript: SAVED %s"),*Asset);
    if (Doc.Dirty() && !Doc.Save(false))
        return Fail(TEXT("Blueprint saved but script baseline could not be updated: ") + Doc.Path);
    return 0;
}

static int32 ExportBlueprintScripts(const FString& Params)
{
    using namespace BlueprintScript;
    FString Asset, Folder;
    const bool Single = FParse::Value(*Params,TEXT("Asset="),Asset);
    const bool Batch = FParse::Value(*Params,TEXT("Folder="),Folder);
    const bool Apply = FParse::Param(*Params,TEXT("Apply"));
    const bool Create = FParse::Param(*Params,TEXT("CreateMissing"));
    Folder.RemoveFromEnd(TEXT("/"));
    auto Fail = [](const FString& Message)
    {
        UE_LOG(LogTemp,Error,TEXT("BlueprintScript export: %s"),*Message);
        return 1;
    };
    const FString Target = Single ? Asset : Folder;
    if (Single == Batch || (!Target.StartsWith(TEXT("/Game/")) && !(Batch && Target == TEXT("/Game"))) ||
        !FPackageName::IsValidLongPackageName(Target))
        return Fail(TEXT("Expected -Asset=/Game/Folder/BP_Name or -Folder=/Game/Folder"));

    TArray<FString> Packages;
    if (Single) Packages.Add(Asset);
    else
    {
        auto& Registry = IAssetRegistry::GetChecked();
        Registry.ScanPathsSynchronous({Folder},true);
        Registry.WaitForCompletion();
        FARFilter Filter;
        Filter.PackagePaths.Add(*Folder);
        Filter.bRecursivePaths = true;
        Filter.bIncludeOnlyOnDiskAssets = true;
        Filter.ClassPaths.Add(UBlueprint::StaticClass()->GetClassPathName());
        Filter.bRecursiveClasses = true;
        TArray<FAssetData> Assets;
        Registry.GetAssets(Filter,Assets);
        for (const auto& Data : Assets) Packages.AddUnique(Data.PackageName.ToString());
        if (Packages.IsEmpty()) return Fail(TEXT("No Blueprints in ") + Folder);
    }
    struct FExportItem
    {
        UBlueprint* BP;
        FString File;
        FMD5Hash Original;
        int32 Depth;
    };
    TArray<FExportItem> Work;
    for (const FString& Package : Packages)
    {
        const FString File = FPackageName::LongPackageNameToFilename(Package,FPackageName::GetAssetPackageExtension());
        if (!FPaths::FileExists(File)) return Fail(TEXT("Missing asset: ") + File);
        const auto Original = FMD5Hash::HashFile(*File);
        const FString Path = Package + TEXT(".") + FPackageName::GetLongPackageAssetName(Package);
        auto* BP = LoadObject<UBlueprint>(nullptr,*Path);
        if (!Original.IsValid() || !BP || BP->GetPathName() != Path) return Fail(TEXT("Cannot load ") + Path);
        if (Batch && (!IsActorScript(*BP) || (!Create && BoundPath(*BP).IsEmpty())))
        {
            UE_LOG(LogTemp,Display,TEXT("BlueprintScript: SKIP %s"),*Package);
            continue;
        }
        if (!IsActorScript(*BP) || !BP->GeneratedClass || DefaultPath(*BP).IsEmpty() ||
            (BP->Status != BS_UpToDate && BP->Status != BS_UpToDateWithWarnings))
            return Fail(TEXT("Unsupported Blueprint, invalid path or compilation error: ") + Path);
        int32 Depth = 0;
        for (auto* Class = BP->ParentClass.Get(); Class; Class = Class->GetSuperClass()) ++Depth;
        Work.Add({BP,File,Original,Depth});
    }
    Work.Sort([](const FExportItem& A,const FExportItem& B){ return A.Depth < B.Depth; });
    auto& Files = IFileManager::Get();
    const FString BackupDir = FPaths::ProjectSavedDir() / TEXT("BlueprintScript/Backups") / FGuid::NewGuid().ToString();
    for (const auto& Item : Work)
    {
        auto& BP = *Item.BP;
        FScriptDocument Doc;
        Doc.Path = DefaultPath(BP);
        const FString File = FPaths::ProjectDir() / Doc.Path;
        const bool Exists = Files.FileExists(*File);
        if (Exists)
        {
            if (!Doc.Reload(false) || !SyncActor(BP,Doc,EActorTransfer::PreviewExport))
                return Fail(Doc.Path + TEXT(": ") + Doc.Problem.ToString());
            if (!Doc.Dirty())
            {
                UE_LOG(LogTemp,Display,TEXT("BlueprintScript: NO CHANGE %s"),*Doc.Path);
                continue;
            }
            if (Files.IsReadOnly(*File)) return Fail(TEXT("Read-only: ") + Doc.Path);
        }
        else if (!Single && !Create) return Fail(TEXT("Script disappeared: ") + Doc.Path);
        UE_LOG(LogTemp,Display,TEXT("BlueprintScript: %s %s -> %s"), Exists ? TEXT("UPDATE") : TEXT("CREATE"),
            *BP.GetPathName(),*Doc.Path);
        if (!Apply) continue;
        if (Item.Original != FMD5Hash::HashFile(*Item.File)) return Fail(TEXT("Asset changed: ") + Item.File);
        if (!Exists)
        {
            FText Error;
            if (!CreateScript(BP,Error)) return Fail(Error.ToString());
        }
        else
        {
            const FString Backup = BackupDir / Doc.Path;
            if (!Files.MakeDirectory(*FPaths::GetPath(Backup),true) || Files.Copy(*Backup,*File,false) != COPY_OK ||
                FMD5Hash::HashFile(*Backup) != FMD5Hash::HashFile(*File)) return Fail(TEXT("Backup failed: ") + Doc.Path);
            UE_LOG(LogTemp,Display,TEXT("BlueprintScript: BACKUP %s"),*Backup);
            if (!Doc.Save(false)) return Fail(TEXT("Script changed or write failed: ") + Doc.Path);
        }
        UE_LOG(LogTemp,Display,TEXT("BlueprintScript: SAVED %s"),*Doc.Path);
    }
    UE_LOG(LogTemp,Display,TEXT("BlueprintScript: %s (%d eligible)"),Apply ? TEXT("EXPORT COMPLETE") : TEXT("PREVIEW ONLY"),Work.Num());
    return 0;
}

int32 UApplyBlueprintScriptCommandlet::Main(const FString& Params)
{
    if (FParse::Param(*Params,TEXT("Export"))) return ExportBlueprintScripts(Params);
    FString Asset, Input;
    const bool Apply = FParse::Param(*Params,TEXT("Apply"));
    const bool ByAsset = FParse::Value(*Params,TEXT("Asset="),Asset);
    const bool ByScript = FParse::Value(*Params,TEXT("Script="),Input);
    if (ByAsset == ByScript || (ByScript && Input.IsEmpty()))
    {
        UE_LOG(LogTemp,Error,TEXT("Specify exactly one of -Asset=/Game/... or -Script=<file or directory>"));
        return 1;
    }
    TSet<FString> Packages;
    bool Create = FParse::Param(*Params,TEXT("CreateMissing"));
    if (ByAsset)
    {
        Packages.Add(Asset);
        Create = true;
    }
    else
    {
        Input = FPaths::ConvertRelativePathToFull(FPaths::IsRelative(Input) ? FPaths::ProjectDir() / Input : Input);
        TArray<FString> Files;
        const bool Batch = FPaths::DirectoryExists(Input);
        if (Batch) IFileManager::Get().FindFilesRecursive(Files,*Input,TEXT("*.ts"),true,false);
        else if (FPaths::FileExists(Input)) { Files.Add(Input); Create = true; }
        for (const FString& File : Files)
        {
            if (File.EndsWith(TEXT(".d.ts"))) continue;
            const FString Package = BlueprintScript::PackageForScript(File);
            if (Package.IsEmpty())
            {
                if (Batch && Create)
                {
                    UE_LOG(LogTemp,Display,TEXT("BlueprintScript: SKIP non-binding file %s"),*File);
                    continue;
                }
                UE_LOG(LogTemp,Error,TEXT("Invalid script root or suffix: %s"),*File);
                return 1;
            }
            Packages.Add(Package);
        }
    }
    if (Packages.IsEmpty())
    {
        UE_LOG(LogTemp,Error,TEXT("No matching scripts in %s"),*Input);
        return 1;
    }
    TArray<UBlueprint*> Work;
    TMap<FString,FString> NewSources;
    if (!BlueprintScript::PrepareBlueprints(Packages,Create,Work,NewSources)) return 1;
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
    // A parent rename can change an already-loaded child's edge before the child's turn.
    TMap<UBlueprint*,FString> Baselines;
    for (auto* BP : Work)
    {
        BlueprintScript::RememberVariables(*BP);
        const FString Name = FPaths::GetBaseFilename(BlueprintScript::DefaultPath(*BP));
        Baselines.Add(BP,NewSources.Contains(BP->GetOutermost()->GetName()) ? FString() : BlueprintScript::ActorSource(*BP,Name));
    }
    for (auto* BP : Work)
        if (ProcessBlueprintScript(BP,Apply,NewSources.Find(BP->GetOutermost()->GetName()),Baselines.FindChecked(BP))) return 1;
    return 0;
}
