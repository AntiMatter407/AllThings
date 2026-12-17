#include "ScriptDocument.h"
#include "ScriptLanguage.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/SecureHash.h"

#define LOCTEXT_NAMESPACE "BlueprintScriptDocument"

namespace BlueprintScript
{
    static FString Canonical(FString Text)
    {
        Text.ReplaceInline(TEXT("\r\n"), TEXT("\n"));
        return Text;
    }

    static FString Digest(const FString& Value)
    {
        return FMD5::HashBytes(reinterpret_cast<const uint8*>(*Value), Value.Len() * sizeof(TCHAR));
    }

    FString FScriptDocument::Filename() const
    {
        return FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / Path);
    }

    FString FScriptDocument::DraftPath() const
    {
        return FPaths::ProjectSavedDir() / TEXT("BlueprintScript/Drafts") / (Digest(Path) + TEXT(".draft"));
    }

    void FScriptDocument::KeepDraft() const
    {
        if (!bLoaded) return;
        const FString File = DraftPath();
        if (!Dirty())
        {
            IFileManager::Get().Delete(*File);
            return;
        }
        IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
        const FString Hash = bConflict ? FString(TEXT("conflict")) : Digest(Baseline);
        if (!FFileHelper::SaveStringToFile(Hash + TEXT("\n") + Text, *File,
            FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
        {
            UE_LOG(LogTemp, Error, TEXT("BlueprintScript could not preserve draft for %s"), *Path);
        }
    }

    void FScriptDocument::Open(const FString& RelativePath)
    {
        KeepDraft();
        *this = FScriptDocument();
        Path = RelativePath;
        if (Path.IsEmpty()) return;
        FString Draft;
        const bool bDraft = FPaths::FileExists(DraftPath()) && FFileHelper::LoadFileToString(Draft, *DraftPath());
        if (!Reload(false)) return;
        FString Hash, Local;
        if (bDraft && Draft.Split(TEXT("\n"), &Hash, &Local))
        {
            Text = MoveTemp(Local);
            bConflict = Hash != Digest(Baseline) && Dirty();
        }
    }

    bool FScriptDocument::Reload(bool bDiscardDraft)
    {
        const FString File = Filename();
        TArray<uint8> Bytes;
        if (Path.IsEmpty() || !FPaths::IsUnderDirectory(File, FPaths::ProjectDir()) ||
            !FFileHelper::LoadFileToArray(Bytes, *File))
        {
            Problem = Label(TEXT("无法读取脚本，请检查路径或绑定其他文件。"), TEXT("Cannot read the script. Check its location or bind another file."));
            return false;
        }
        FString Source;
        if (Bytes.Num()) FFileHelper::BufferToString(Source, Bytes.GetData(), Bytes.Num());
        bBOM = Bytes.Num() >= 3 && Bytes[0] == 0xef && Bytes[1] == 0xbb && Bytes[2] == 0xbf;
        bCRLF = Source.Contains(TEXT("\r\n"));
        Baseline = Canonical(MoveTemp(Source));
        Text = Baseline;
        Timestamp = IFileManager::Get().GetTimeStamp(*File);
        Problem = FText::GetEmpty();
        bLoaded = true;
        bConflict = false;
        if (bDiscardDraft) IFileManager::Get().Delete(*DraftPath());
        return true;
    }

    bool FScriptDocument::Refresh()
    {
        if (Path.IsEmpty() || Timestamp == IFileManager::Get().GetTimeStamp(*Filename())) return false;
        if (Dirty())
        {
            bConflict = true;
            return false;
        }
        return Reload();
    }

    bool FScriptDocument::Save(bool bDiscardDraft)
    {
        if (!Dirty()) return false;
        const FString File = Filename();
        FString Disk;
        if (!FFileHelper::LoadFileToString(Disk, *File) ||
            !Canonical(Disk).Equals(Baseline, ESearchCase::CaseSensitive) || bConflict)
        {
            bConflict = true;
            return false;
        }
        const FString Temp = File + TEXT(".") + FGuid::NewGuid().ToString() + TEXT(".tmp");
        const auto Encoding = bBOM ? FFileHelper::EEncodingOptions::ForceUTF8 : FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM;
        const FString Source = bCRLF ? Text.Replace(TEXT("\n"), TEXT("\r\n")) : Text;
        auto& Files = IFileManager::Get();
        if (Files.IsReadOnly(*File) || !FFileHelper::SaveStringToFile(Source, *Temp, Encoding) ||
            !Files.Move(*File, *Temp, true, false))
        {
            Files.Delete(*Temp);
            Problem = Label(TEXT("保存失败，请检查文件权限。"), TEXT("Save failed. Check file permissions."));
            return false;
        }
        Baseline = Text;
        Timestamp = Files.GetTimeStamp(*File);
        if (bDiscardDraft) Files.Delete(*DraftPath());
        Problem = FText::GetEmpty();
        return true;
    }
}

#undef LOCTEXT_NAMESPACE
