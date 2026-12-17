#include "ScriptBinding.h"
#include "ScriptVariables.h"
#include "ScriptFunctions.h"
#include "ActorScript.h"
#include "ScriptLanguage.h"
#include "BlueprintScriptSettings.h"
#include "Engine/Blueprint.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "UObject/UObjectIterator.h"
#include "AssetRegistry/AssetData.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "BlueprintScriptBinding"

namespace BlueprintScript
{
    static TMap<TWeakObjectPtr<UBlueprint>,FString> CopySources;

    static FString ProjectPath(FString Path)
    {
        Path.TrimStartAndEndInline();
        if (Path.IsEmpty()) return {};
        FPaths::NormalizeFilename(Path);
        const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
        FString Full = FPaths::ConvertRelativePathToFull(Project, Path);
        if (!FPaths::IsUnderDirectory(Full, Project) || !FPaths::MakePathRelativeTo(Full, *Project))
        {
            return {};
        }
        return Full;
    }

    FString BoundPath(const UBlueprint& Blueprint)
    {
        const FString File = DefaultPath(Blueprint);
        return !File.IsEmpty() && FPaths::FileExists(FPaths::ProjectDir() / File) ? File : FString();
    }

    static bool IsProjectAsset(const UBlueprint& Blueprint)
    {
        return Blueprint.IsAsset() && !Blueprint.HasAnyFlags(RF_Transient) &&
            !Blueprint.GetOutermost()->HasAnyPackageFlags(PKG_PlayInEditor) &&
            Blueprint.GetOutermost()->GetName().StartsWith(TEXT("/Game/"));
    }

    static FString ResolvePath(const FString& Package, const FString& AssetName)
    {
        const auto* Settings = GetDefault<UBlueprintScriptSettings>();
        const FString Root = ProjectPath(Settings->ScriptRoot.Path);
        const FString Suffix = Settings->ScriptSuffix.TrimStartAndEnd();
        if (Root.IsEmpty() || Suffix.IsEmpty()) return {};
        for (const TCHAR C : Suffix)
            if (!FChar::IsAlnum(C) && C != '_') return {};
        return Root / FPaths::GetPath(Package) / (AssetName + TEXT("_") + Suffix + TEXT(".ts"));
    }

    FString PathForPackage(const FString& Package)
    {
        if (!Package.StartsWith(TEXT("/Game/")) || !FPackageName::IsValidLongPackageName(Package)) return {};
        return ResolvePath(Package.Mid(6),FPackageName::GetLongPackageAssetName(Package));
    }

    FString PackageForScript(const FString& Filename)
    {
        const auto* Settings = GetDefault<UBlueprintScriptSettings>();
        const FString Root = ProjectPath(Settings->ScriptRoot.Path);
        if (Root.IsEmpty()) return {};
        const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / Root) + TEXT("/");
        FString Path = FPaths::ConvertRelativePathToFull(Filename);
        if (!FPaths::IsUnderDirectory(Path,Dir) || !FPaths::MakePathRelativeTo(Path,*Dir) ||
            !Path.RemoveFromEnd(TEXT("_") + Settings->ScriptSuffix.TrimStartAndEnd() + TEXT(".ts")) ||
            FPaths::GetCleanFilename(Path).IsEmpty()) return {};
        const FString Package = TEXT("/Game/") + Path;
        const FString Back = PathForPackage(Package);
        return !Back.IsEmpty() && FPaths::IsSamePath(FPaths::ProjectDir() / Back,Filename) ? Package : FString();
    }

    FString DefaultPath(const UBlueprint& Blueprint)
    {
        FString Package = Blueprint.GetOutermost()->GetName();
        if (!IsProjectAsset(Blueprint) || !Package.RemoveFromStart(TEXT("/Game/")))
        {
            return {};
        }
        return ResolvePath(Package, Blueprint.GetName());
    }

    FString ModuleName(const UBlueprint& BP)
    {
        const FString Path = DefaultPath(BP);
        if (Path.IsEmpty()) return {};
        FString Relative = Path.Mid(ProjectPath(GetDefault<UBlueprintScriptSettings>()->ScriptRoot.Path).Len()+1);
        Relative.RemoveFromEnd(TEXT(".ts"));
        return Relative.Replace(TEXT("/"), TEXT("."));
    }

    // PostDuplicateBlueprint creates the new generated class before replacing the copied Blueprint GUID.
    void ObserveClass(UObject* Object)
    {
        if (!IsInGameThread() || !Object->IsA<UBlueprintGeneratedClass>() || Object->HasAnyFlags(RF_NeedLoad | RF_Transient)) return;
        UPackage* Package = Object->GetOutermost();
        if (!Package->GetName().StartsWith(TEXT("/Game/")) || Package->HasAnyPackageFlags(PKG_PlayInEditor)) return;
        auto* BP = FindObject<UBlueprint>(Package,*FPackageName::GetLongPackageAssetName(Package->GetName()));
        if (!BP || BP->GeneratedClass || !BP->GetBlueprintGuid().IsValid() || BP->HasAnyFlags(RF_NeedLoad | RF_WasLoaded)) return;
        for (TObjectIterator<UBlueprint> It; It; ++It)
        {
            if (*It == BP || It->GetBlueprintGuid() != BP->GetBlueprintGuid() || !IsProjectAsset(**It)) continue;
            CopySources.Add(BP,BoundPath(**It));
            break;
        }
    }

    static void Transfer(UBlueprint& BP, const FString& Previous, bool Copy)
    {
        const FString Next = DefaultPath(BP);
        if (Previous.IsEmpty() || Next.IsEmpty() || Previous == Next) return;
        const FString From = FPaths::ProjectDir() / Previous;
        const FString To = FPaths::ProjectDir() / Next;
        FString Source;
        if (!FPaths::FileExists(From)) return;
        auto& Files = IFileManager::Get();
        if (!Files.FileExists(*To) && FFileHelper::LoadFileToString(Source,*From) &&
            Files.MakeDirectory(*FPaths::GetPath(To),true))
        {
            const FString Original = Source;
            RelocateSource(Source,BP,Previous,Next);
            if (FFileHelper::SaveStringToFile(Source,*To,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,
                &Files,FILEWRITE_NoReplaceExisting))
            {
                FString Check;
                if (Copy || (FFileHelper::LoadFileToString(Check,*From) && Check.Equals(Original,ESearchCase::CaseSensitive)
                    && Files.Delete(*From,true,false))) return;
            }
        }
        const FString Message = FString::Printf(TEXT("BlueprintScript: %s -> %s. Source preserved. Check destination and permissions."),*Previous,*Next);
        UE_LOG(LogTemp,Warning,TEXT("%s"),*Message);
        if (!FApp::IsUnattended()) FSlateNotificationManager::Get().AddNotification(FNotificationInfo(FText::FromString(Message)));
    }

    void OnAssetRenamed(const FAssetData& Data, const FString& OldPath)
    {
        if (!Data.IsAssetLoaded() || !OldPath.StartsWith(TEXT("/Game/"))) return;
        auto* BP = Cast<UBlueprint>(Data.GetAsset());
        if (!BP || !IsProjectAsset(*BP)) return;
        const FString Package = FPackageName::ObjectPathToPackageName(OldPath).Mid(6);
        Transfer(*BP, ResolvePath(Package,FPackageName::ObjectPathToObjectName(OldPath)), false);
    }

    bool CreateScript(UBlueprint& Blueprint, FText& Error)
    {
        const FString Relative = DefaultPath(Blueprint);
        if (Relative.IsEmpty() || !BoundPath(Blueprint).IsEmpty())
        {
            Error = Label(TEXT("请使用未绑定的项目蓝图，并将脚本根目录设在项目内。"), TEXT("Use an unbound project Blueprint and a Script Root inside the project."));
            return false;
        }
        const FString File = FPaths::ProjectDir() / Relative;
        if (FPaths::FileExists(File))
        {
            Error = Label(TEXT("脚本已存在。"),TEXT("Script already exists."));
            return false;
        }

        FString Name = FPaths::GetBaseFilename(Relative);
        for (TCHAR& Ch : Name)
        {
            if (!FChar::IsAlnum(Ch) && Ch != TEXT('_')) Ch = TEXT('_');
        }
        FString Source;
        if (IsActorScript(Blueprint))
        {
            if (!RebuildSource(Blueprint,Name,Source,Error)) return false;
        }
        else Source = FString::Printf(TEXT("export default class %s {\n}\n"), *Name);
        if (!IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true) ||
            !FFileHelper::SaveStringToFile(Source, *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,
                &IFileManager::Get(), FILEWRITE_NoReplaceExisting))
        {
            Error = FText::Format(Label(TEXT("无法创建 {0}。"), TEXT("Could not create {0}.")), FText::FromString(Relative));
            return false;
        }
        RememberVariables(Blueprint);
        RememberFunctions(Blueprint,nullptr,nullptr,true);
        return true;
    }

    void OnAssetCreated(UObject* Asset)
    {
        UBlueprint* Blueprint = Cast<UBlueprint>(Asset);
        if (!Blueprint || !IsProjectAsset(*Blueprint))
        {
            return;
        }
        FString Source;
        if (CopySources.RemoveAndCopyValue(Blueprint,Source))
        {
            Transfer(*Blueprint,Source,true);
            return;
        }
        if (!BoundPath(*Blueprint).IsEmpty()) return;
        if (!GetDefault<UBlueprintScriptSettings>()->bAutoCreateScripts) return;

        FText Error;
        if (!CreateScript(*Blueprint, Error))
        {
            UE_LOG(LogTemp, Warning, TEXT("BlueprintScript %s: %s"), *Blueprint->GetPathName(), *Error.ToString());
            if (!FApp::IsUnattended())
            {
                FSlateNotificationManager::Get().AddNotification(FNotificationInfo(Error));
            }
        }
    }
}

void UBlueprintScriptSettings::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
    const FString Relative = BlueprintScript::ProjectPath(ScriptRoot.Path);
    if (!Relative.IsEmpty()) ScriptRoot.Path = Relative;
    Super::PostEditChangeProperty(Event);
}

#undef LOCTEXT_NAMESPACE
