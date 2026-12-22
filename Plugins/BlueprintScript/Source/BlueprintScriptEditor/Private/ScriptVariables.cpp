#include "ScriptVariables.h"
#include "ScriptClass.h"
#include "ScriptValues.h"
#include "ScriptFunctions.h"
#include "ScriptGraphs.h"
#include "StructuredGraphs.h"
#include "Engine/Blueprint.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/SCS_Node.h"
#include "Components/ActorComponent.h"
#include "EdGraphSchema_K2.h"
#include "Interfaces/IPluginManager.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"
#include "ScopedTransaction.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"
#include "UObject/MetaData.h"

namespace BlueprintScript
{
    namespace Variables
    {
        struct FMember
        {
            FGuid Id;
            FName OldName;
            FName Name;
            FEdGraphPinType Pin;
            Values::Json Value;
            bool Editable;
            TSharedPtr<FJsonObject> Metadata;
            FName RepNotify;
            ELifetimeCondition ReplicationCondition = COND_None;
        };

        static constexpr auto Key = TEXT("BlueprintScript.VariableNames");
        static TSharedRef<FJsonObject> Names(const UBlueprint& BP, bool Reverse)
        {
            auto Map = MakeShared<FJsonObject>();
            for (const auto& Var : BP.NewVariables)
            {
                const FString Id = Var.VarGuid.ToString(EGuidFormats::Digits);
                const FString Name = Var.VarName.ToString();
                Map->SetStringField(Reverse ? Id : Name, Reverse ? Name : Id);
            }
            for (auto* Owner = &BP; Owner && Owner->ParentClass; Owner = Cast<UBlueprint>(Owner->ParentClass->ClassGeneratedBy))
            {
                if (!Owner->SimpleConstructionScript) continue;
                for (auto* Node : Owner->SimpleConstructionScript->GetAllNodes())
                {
                    if (!Node) continue;
                    const FString Id = Node->VariableGuid.ToString(EGuidFormats::Digits);
                    const FString Name = Node->GetVariableName().ToString();
                    Map->SetStringField(Reverse ? Id : Name, Reverse ? Name : Id);
                }
            }
            return Map;
        }
        static bool Parse(UBlueprint* BP, const FString& Current, const FString& Desired, bool Load,
            TSharedPtr<FJsonObject>& Result, FText& Problem, bool Fresh=false, bool KeepBlueprintGraphs=false,
            const FString& CheckDraft=FString(), bool CheckLogicOnly=false, const FString& SyncedBody=FString(),
            const UBlueprint* Context=nullptr, bool MembersOnly=false)
        {
            const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("BlueprintScript"));
            if (!Plugin)
            {
                Problem = FText::FromString(TEXT("BlueprintScript plugin is unavailable."));
                return false;
            }
            const FString ToolDirectory = FPaths::ConvertRelativePathToFull(Plugin->GetBaseDir() / TEXT("Tools/TypeScript"));
            const FString Tool = ToolDirectory / TEXT("variables.cjs");
            if (!FPaths::FileExists(Tool))
            {
                Problem = FText::FromString(FString::Printf(TEXT("BlueprintScript TypeScript tool is missing: %s"), *Tool));
                return false;
            }
            const FString TypeScriptModule = ToolDirectory / TEXT("node_modules/typescript/lib/typescript.js");
            if (!FPaths::FileExists(TypeScriptModule))
            {
                Problem = FText::FromString(FString::Printf(
                    TEXT("BlueprintScript TypeScript dependency is not installed. Run `npm ci --ignore-scripts` in `%s`."), *ToolDirectory));
                return false;
            }
            const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir() / TEXT("BlueprintScript"));
            IFileManager::Get().MakeDirectory(*Dir,true);
            const FString Input = Dir / (FGuid::NewGuid().ToString() + TEXT(".json"));
            const FString Output = Input + TEXT(".out");
            ON_SCOPE_EXIT { IFileManager::Get().Delete(*Input); IFileManager::Get().Delete(*Output); };
            auto Request = MakeShared<FJsonObject>();
            Request->SetStringField(TEXT("current"),Current);
            Request->SetBoolField(TEXT("fresh"),Fresh);
            if (BP && BP->ParentClass)
            {
                if (!CheckDraft.IsEmpty())
                {
                    auto Access = MakeShared<FJsonObject>();
                    for (TFieldIterator<FProperty> It(BP->ParentClass); It; ++It)
                    {
                        const bool Visible = It->HasAnyPropertyFlags(CPF_BlueprintVisible) &&
                            (!It->HasAnyPropertyFlags(CPF_NativeAccessSpecifierPrivate) || It->GetBoolMetaData(TEXT("AllowPrivateAccess"))) &&
                            !It->GetBoolMetaData(TEXT("BlueprintPrivate")) && !It->GetBoolMetaData(FBlueprintMetadata::MD_Private);
                        Access->SetStringField(It->GetName(), !Visible ? TEXT("hidden") :
                            It->HasAnyPropertyFlags(CPF_BlueprintReadOnly) ? TEXT("read") : TEXT("write"));
                    }
                    Request->SetObjectField(TEXT("propertyAccess"),Access);
                    TArray<TSharedPtr<FJsonValue>> Allowed;
                    for (TFieldIterator<UFunction> It(BP->ParentClass); It; ++It)
                        if (UEdGraphSchema_K2::CanKismetOverrideFunction(*It) && !It->HasAnyFunctionFlags(FUNC_Final|FUNC_Private))
                            Allowed.Add(MakeShared<FJsonValueString>(It->GetName()));
                    Request->SetArrayField(TEXT("allowedOverrides"),Allowed);
                }
                TArray<TSharedPtr<FJsonValue>> Members;
                for (TFieldIterator<FProperty> It(BP->ParentClass); It; ++It)
                {
                    const auto* Struct = CastField<FStructProperty>(*It);
                    if (const auto* Object = CastField<FObjectProperty>(*It);
                        Object && Object->PropertyClass->IsChildOf(UActorComponent::StaticClass())) continue;
                    if (!Values::TypeOf(*It).IsEmpty() || Values::DefaultEnum(*It) ||
                        (Struct && Values::IsEditableDefaultStruct(*Struct->Struct)))
                        Members.Add(MakeShared<FJsonValueString>(TEXT("property:")+It->GetName()));
                }
                Request->SetArrayField(TEXT("componentNames"),Members);
            }
            Request->SetStringField(TEXT("desired"),Desired);
            if (MembersOnly) Request->SetBoolField(TEXT("membersOnly"),true);
            else DescribeReadableGraphTypes(Context ? Context : BP, Current + TEXT("\n") + Desired + TEXT("\n") + SyncedBody, *Request);
            if (!SyncedBody.IsEmpty()) Request->SetStringField(TEXT("syncedBody"),SyncedBody);
            if (!Load && BP && Current.Contains(TEXT("@BS.ClassSettings")) && !Desired.Contains(TEXT("@BS.ClassSettings")))
            {
                const FString Stored = BP->GetOutermost()->GetMetaData().GetValue(BP,TEXT("BlueprintScript.SourceV1"));
                if (Stored.Len()>2) Request->SetStringField(TEXT("priorSource"),Stored.Mid(2));
            }
            Request->SetBoolField(TEXT("checkLogicOnly"),CheckLogicOnly);
            if (!CheckDraft.IsEmpty())
                Request->SetStringField(TEXT("checkDraft"),FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()/CheckDraft));
            Request->SetBoolField(TEXT("load"),Load);
            if (BP) Request->SetBoolField(TEXT("portable"),true);
            if (KeepBlueprintGraphs) Request->SetBoolField(TEXT("keepBlueprintGraphs"),true);
            if (BP) Request->SetObjectField(TEXT("ids"),Names(*BP,false));
            else Request->SetBoolField(TEXT("declaration"),true);
            if (BP)
            {
                AddFunctionState(*BP,*Request);
                Request->SetArrayField(TEXT("graphs"),CaptureGraphData(*BP));
            }
            const FString Last = BP ? BP->GetOutermost()->GetMetaData().GetValue(BP,Key) : FString();
            TSharedPtr<FJsonObject> Previous;
            if (!Last.IsEmpty() && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Last),Previous))
                Request->SetObjectField(TEXT("previous"),Previous);
            FString Data, Error;
            FJsonSerializer::Serialize(Request,TJsonWriterFactory<>::Create(&Data));
            if (!FFileHelper::SaveStringToFile(Data,*Input,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)) return false;
            int32 Code = -1;
            const FString Args = FString::Printf(TEXT("\"%s\" \"%s\" \"%s\""),*Tool,*Input,*Output);
            if (!FPlatformProcess::ExecProcess(TEXT("node"),*Args,&Code,nullptr,&Error))
            {
                Problem = FText::FromString(TEXT("Could not start Node.js. Install Node.js 18 or newer, add it to PATH, and restart Unreal Editor."));
                return false;
            }
            if (Code != 0)
            {
                Problem = FText::FromString(Error.IsEmpty() ? TEXT("BlueprintScript TypeScript processing failed. Run `npm run check` in the TypeScript tools directory.") : Error);
                return false;
            }
            if (!FFileHelper::LoadFileToString(Data,*Output) ||
                !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Data),Result))
            {
                Problem = FText::FromString(TEXT("BlueprintScript TypeScript processing produced no valid result."));
                return false;
            }
            return true;
        }

        static bool Supported(const FProperty* P)
        {
            return !Values::TypeOf(P).IsEmpty();
        }
    }

    void RememberVariables(UBlueprint& BP, bool InitializeOnly)
    {
        auto& Metadata = BP.GetOutermost()->GetMetaData();
        if (InitializeOnly && !Metadata.GetValue(&BP,Variables::Key).IsEmpty()) return;
        FString Data;
        FJsonSerializer::Serialize(Variables::Names(BP,true),TJsonWriterFactory<>::Create(&Data));
        if (Metadata.GetValue(&BP,Variables::Key) != Data)
            Metadata.SetValue(&BP,Variables::Key,*Data);
    }

    bool PlanSource(UBlueprint& BP, const FString& Current, const FString& Desired, bool Load,
        TSharedPtr<FJsonObject>& Result, FText& Problem, bool Fresh, bool KeepBlueprintGraphs,const FString& CheckDraft,bool CheckLogicOnly,
        const FString& SyncedBody)
    {
        return Variables::Parse(&BP,Current,Desired,Load,Result,Problem,Fresh,KeepBlueprintGraphs,CheckDraft,CheckLogicOnly,SyncedBody);
    }

    bool ReadBlueprintDeclaration(const FString& Source, TSharedPtr<FJsonObject>& Result, FText& Problem, const UBlueprint* Context, bool MembersOnly)
    {
        return Variables::Parse(nullptr,FString(),Source,true,Result,Problem,false,false,FString(),false,FString(),Context,MembersOnly);
    }

    bool ApplyScriptVariables(UBlueprint& BP, const TArray<TSharedPtr<FJsonValue>>& Rows,
        bool MatchingBaseline, FText& Problem)
    {
        using namespace Variables;
        using Utils = FBlueprintEditorUtils;
        using K2 = UEdGraphSchema_K2;
        auto Fail = [&](const FString& Reason)
        {
            Problem = FText::FromString(Reason);
            return false;
        };
        TArray<FMember> Members;
        TSet<FName> Names;
        TSet<FGuid> Ids;
        TArray<UBlueprint*> Children;
        for (TObjectIterator<UBlueprint> It; It; ++It)
            if (*It != &BP && It->ParentClass && It->ParentClass->IsChildOf(BP.GeneratedClass))
                Children.Add(*It);
        auto Used = [&](FName Name)
        {
            if (Utils::IsVariableUsed(&BP,Name)) return true;
            for (auto* Child : Children) if (Utils::IsVariableUsed(Child,Name)) return true;
            return false;
        };
        for (const auto& Row : Rows)
        {
            const auto Obj = Row->AsObject();
            const FString Name = Obj->GetStringField(TEXT("name"));
            const FString Type = Obj->GetStringField(TEXT("type"));
            const FString Id = Obj->GetStringField(TEXT("id"));
            if (Name.IsEmpty() || Name.Len() >= NAME_SIZE) return Fail(TEXT("Invalid property name"));
            auto& M = Members.AddDefaulted_GetRef();
            M.Name = FName(*Name);
            M.Value = Obj->TryGetField(TEXT("value"));
            M.Editable = Obj->GetBoolField(TEXT("editable"));
            M.Metadata = Obj->GetObjectField(TEXT("metadata"));
            FString RepNotify;
            if (M.Metadata->TryGetStringField(TEXT("repNotify"),RepNotify))
            {
                const auto* Notify = BP.GeneratedClass->FindFunctionByName(FName(*RepNotify));
                if (!Notify || Notify->NumParms != 0 || Notify->HasAnyFunctionFlags(FUNC_Static|FUNC_Net))
                    return Fail(TEXT("RepNotify requires a parameterless Blueprint function: ")+RepNotify);
                M.RepNotify = Notify->GetFName();
            }
            FString Condition;
            if (M.Metadata->TryGetStringField(TEXT("replicationCondition"),Condition))
            {
                int64 Value;
                if (!Values::ParseEnum(*StaticEnum<ELifetimeCondition>(),Condition,Value))
                    return Fail(TEXT("Invalid replication condition: ")+Condition);
                M.ReplicationCondition = static_cast<ELifetimeCondition>(Value);
            }
            if (!Values::Pin(Type,M.Pin)) return Fail(TEXT("Unsupported type: ")+Type);
            const int32 Index = Utils::FindNewVariableIndex(&BP,M.Name);
            if (!Id.IsEmpty())
            {
                if (!FGuid::ParseExact(Id,EGuidFormats::Digits,M.Id) || !M.Id.IsValid()) return Fail(TEXT("Invalid id: ") + Name);
            }
            else if (Index != INDEX_NONE) M.Id = BP.NewVariables[Index].VarGuid;
            else
            {
                uint64 Seed = 0;
                do { M.Id = FGuid::NewDeterministicGuid(BP.GetPathName() + TEXT(":") + Name,Seed++); }
                while (BP.NewVariables.ContainsByPredicate([&](const auto& Var){ return Var.VarGuid == M.Id; }));
            }
            if (M.Name.IsNone() || Names.Contains(M.Name) || Ids.Contains(M.Id) ||
                (Index != INDEX_NONE && BP.NewVariables[Index].VarGuid != M.Id))
                return Fail(TEXT("Property name/id collision: ") + Name);
            Names.Add(M.Name);
            Ids.Add(M.Id);
            const auto* V = BP.NewVariables.FindByPredicate([&](const auto& Var){ return Var.VarGuid == M.Id; });
            if (V)
            {
                M.OldName = V->VarName;
                if (!Supported(BP.GeneratedClass->FindPropertyByName(M.OldName)) ||
                    (V->VarType != M.Pin && Used(M.OldName)))
                    return Fail(TEXT("Unsupported or referenced property: ") + M.OldName.ToString());
                if (M.OldName == M.Name && !M.OldName.ToString().Equals(Name,ESearchCase::CaseSensitive))
                    return Fail(TEXT("Case-only rename: ") + Name);
            }
            if (M.OldName != M.Name)
            {
                if (Utils::FindUniqueKismetName(&BP,Name) != M.Name) return Fail(TEXT("Name already used: ") + Name);
                for (auto* Child : Children)
                    if (Utils::FindNewVariableIndex(Child,M.Name) != INDEX_NONE) return Fail(TEXT("Child property conflict: ") + Name);
            }
        }
        TArray<FName> Deleted;
        const FString Baseline = BP.GetOutermost()->GetMetaData().GetValue(&BP,Variables::Key);
        TSharedPtr<FJsonObject> Previous;
        if (!Baseline.IsEmpty()) FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Baseline),Previous);
        for (const auto& V : BP.NewVariables)
        {
            if (Ids.Contains(V.VarGuid) || !Supported(BP.GeneratedClass->FindPropertyByName(V.VarName))) continue;
            if (!MatchingBaseline || !Previous || !Previous->HasField(V.VarGuid.ToString(EGuidFormats::Digits)) || Used(V.VarName))
                return Fail(TEXT("Stale script or referenced property, cannot delete: ") + V.VarName.ToString());
            Deleted.Add(V.VarName);
            if (!CanChangeReferencedClass(BP,Problem)) return false;
        }
        // All schema and reference checks precede mutation. Reacquire fields after reinstancing.
        const FScopedTransaction Transaction(NSLOCTEXT("BlueprintScript","Variables","Sync Blueprint variables"));
        BP.Modify();
        for (const auto& M : Members)
        {
            if (M.OldName.IsNone())
            {
                if (!Utils::AddMemberVariable(&BP,M.Name,M.Pin)) return Fail(TEXT("Cannot add ") + M.Name.ToString());
            }
            else if (M.OldName != M.Name) Utils::RenameMemberVariable(&BP,M.OldName,M.Name);
            const int32 Index = Utils::FindNewVariableIndex(&BP,M.Name);
            if (Index == INDEX_NONE) return Fail(TEXT("Missing property: ") + M.Name.ToString());
            if (BP.NewVariables[Index].VarType != M.Pin) Utils::ChangeMemberVariableType(&BP,M.Name,M.Pin);
            auto& Var = BP.NewVariables[Index];
            if (Var.VarType != M.Pin) return Fail(TEXT("Cannot change type: ") + M.Name.ToString());
            Var.VarGuid = M.Id;
            if (M.Editable) Var.PropertyFlags &= ~CPF_DisableEditOnInstance;
            else Var.PropertyFlags |= CPF_DisableEditOnInstance;
            if (M.Metadata->HasField(TEXT("readOnly")) && M.Metadata->GetBoolField(TEXT("readOnly")))
                Var.PropertyFlags |= CPF_BlueprintReadOnly;
            else Var.PropertyFlags &= ~CPF_BlueprintReadOnly;
            Var.Category = FText::FromString(M.Metadata->HasField(TEXT("category")) ?
                M.Metadata->GetStringField(TEXT("category")) : TEXT("Default"));
            auto SetMetadata = [&](FName MetadataKey, const TCHAR* Option)
            {
                if (const auto Value = M.Metadata->TryGetField(Option))
                    Var.SetMetaData(MetadataKey, Value->Type == EJson::String ? Value->AsString() :
                        Value->Type == EJson::Number ? LexToString(Value->AsNumber()) : TEXT("true"));
                else Var.RemoveMetaData(MetadataKey);
            };
            SetMetadata(TEXT("Tooltip"), TEXT("tooltip"));
            SetMetadata(TEXT("ClampMin"), TEXT("clampMin"));
            SetMetadata(TEXT("ClampMax"), TEXT("clampMax"));
            SetMetadata(TEXT("ExposeOnSpawn"), TEXT("exposeOnSpawn"));
            SetMetadata(FBlueprintMetadata::MD_Private,TEXT("private"));
            Var.PropertyFlags &= ~(CPF_Net|CPF_RepNotify);
            if (M.Metadata->HasField(TEXT("replicated"))) Var.PropertyFlags |= CPF_Net;
            if (!M.RepNotify.IsNone()) Var.PropertyFlags |= CPF_Net|CPF_RepNotify;
            Var.RepNotifyFunc = M.RepNotify;
            Var.ReplicationCondition = M.ReplicationCondition;
        }
        if (Deleted.Num()) Utils::BulkRemoveMemberVariables(&BP,Deleted);
        // Keep unsupported members in their own slots.
        int32 Slot = 0;
        for (const auto& M : Members)
        {
            while (BP.NewVariables.IsValidIndex(Slot) && !Ids.Contains(BP.NewVariables[Slot].VarGuid)) ++Slot;
            if (!BP.NewVariables.IsValidIndex(Slot)) return Fail(TEXT("Invalid member order"));
            BP.NewVariables.Swap(Slot++,Utils::FindNewVariableIndex(&BP,M.Name));
        }
        Utils::MarkBlueprintAsStructurallyModified(&BP);
        FKismetEditorUtilities::CompileBlueprint(&BP);
        if (!BP.GeneratedClass || (BP.Status != BS_UpToDate && BP.Status != BS_UpToDateWithWarnings))
            return Fail(TEXT("Blueprint compilation failed"));
        UObject* CDO = BP.GeneratedClass->GetDefaultObject();
        CDO->Modify();
        for (const auto& M : Members)
        {
            auto* P = BP.GeneratedClass->FindPropertyByName(M.Name);
            if (!Supported(P)) return Fail(TEXT("Missing compiled property: ") + M.Name.ToString());
            if (auto* B = CastField<FBoolProperty>(P)) B->SetPropertyValue_InContainer(CDO,M.Value->AsNumber() != 0);
            else
            {
                Values::FPending Temp(P);
                if (!Temp.Parse(M.Value)) return Fail(TEXT("Invalid property: ")+M.Name.ToString());
                Temp.Apply(CDO);
            }
        }
        CDO->PostEditChange();
        BP.MarkPackageDirty();
        return true;
    }
}
