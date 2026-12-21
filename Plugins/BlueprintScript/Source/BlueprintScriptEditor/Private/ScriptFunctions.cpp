#include "ScriptFunctions.h"
#include "ScriptClass.h"
#include "Dom/JsonObject.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "K2Node_EditablePinBase.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "ScopedTransaction.h"
#include "UObject/MetaData.h"
#include "UObject/UObjectIterator.h"

namespace BlueprintScript
{
    namespace Functions
    {
        using Utils = FBlueprintEditorUtils;
        using K2 = UEdGraphSchema_K2;

        static constexpr auto Key = TEXT("BlueprintScript.FunctionGraphs");

        struct FParameter
        {
            FName Name;
            FEdGraphPinType Pin;
        };

        struct FGraphInfo
        {
            UEdGraph* Graph = nullptr;
            UK2Node_FunctionEntry* Entry = nullptr;
            UK2Node_FunctionResult* Result = nullptr;
            bool bMultipleResults = false;
            FName Name;
            FGuid Id;
            FString ReturnType = TEXT("void");
            TArray<FParameter> Parameters;
            FString Category;
        };

        struct FSpec
        {
            FName Name;
            FGuid Id;
            FGraphInfo* Existing = nullptr;
            FString ReturnType;
            TArray<FParameter> Parameters;
            FString Category;
        };

        static bool TypeName(const FEdGraphPinType& Pin, FString& Name)
        {
            if (Pin.PinCategory == K2::PC_Boolean) Name = TEXT("boolean");
            else if (Pin.PinCategory == K2::PC_Int) Name = TEXT("BS.int32");
            else if (Pin.PinCategory == K2::PC_Real && Pin.PinSubCategory == K2::PC_Float) Name = TEXT("BS.float");
            else if (Pin.PinCategory == K2::PC_Real && Pin.PinSubCategory == K2::PC_Double) Name = TEXT("number");
            else return false;
            return Pin.ContainerType == EPinContainerType::None && Pin.PinValueType.TerminalCategory.IsNone() &&
                !Pin.bIsReference && !Pin.bIsConst;
        }

        static bool PinType(const FString& Name, FEdGraphPinType& Pin)
        {
            if (Name == TEXT("boolean")) Pin.PinCategory = K2::PC_Boolean;
            else if (Name == TEXT("BS.int32")) Pin.PinCategory = K2::PC_Int;
            else if (Name == TEXT("BS.float"))
            {
                Pin.PinCategory = K2::PC_Real;
                Pin.PinSubCategory = K2::PC_Float;
            }
            else if (Name == TEXT("number"))
            {
                Pin.PinCategory = K2::PC_Real;
                Pin.PinSubCategory = K2::PC_Double;
            }
            else return false;
            return true;
        }

        static TSharedRef<FJsonObject> Managed(const UBlueprint& BP)
        {
            const FString Data = BP.GetOutermost()->GetMetaData().GetValue(&BP, Key);
            TSharedPtr<FJsonObject> Result;
            if (!Data.IsEmpty()) FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Data), Result);
            return Result.IsValid() ? Result.ToSharedRef() : MakeShared<FJsonObject>();
        }

        static TArray<FGraphInfo> Collect(const UBlueprint& BP)
        {
            TArray<FGraphInfo> Result;
            for (UEdGraph* Graph : BP.FunctionGraphs)
            {
                if (!Graph || Graph->GetFName() == K2::FN_UserConstructionScript || !Graph->GraphGuid.IsValid()) continue;
                TArray<UK2Node_FunctionEntry*> Entries;
                Graph->GetNodesOfClass(Entries);
                if (Entries.Num() != 1) continue;
                const UClass* Owner = Entries[0]->FunctionReference.GetMemberParentClass();
                if (Owner && Owner != BP.GeneratedClass && Owner != BP.SkeletonGeneratedClass) continue;

                FGraphInfo& Info = Result.AddDefaulted_GetRef();
                Info.Graph = Graph;
                Info.Entry = Entries[0];
                Info.Name = Graph->GetFName();
                Info.Id = Graph->GraphGuid;
                Info.Category = Info.Entry->MetaData.Category.ToString();

                bool bSupported = true;
                for (const TSharedPtr<FUserPinInfo>& UserPin : Info.Entry->UserDefinedPins)
                {
                    FString Type;
                    if (!UserPin.IsValid() || !TypeName(UserPin->PinType, Type))
                    {
                        bSupported = false;
                        break;
                    }
                    Info.Parameters.Add({UserPin->PinName, UserPin->PinType});
                }
                if (!bSupported) { Result.Pop(); continue; }

                TArray<UK2Node_FunctionResult*> Results;
                Graph->GetNodesOfClass(Results);
                Info.bMultipleResults = Results.Num() > 1;
                if (!Results.IsEmpty())
                {
                    Info.Result = Results[0];
                    for (const auto* Exit : Results)
                    {
                        if (Exit->UserDefinedPins.Num() != Info.Result->UserDefinedPins.Num())
                        {
                            bSupported = false;
                            break;
                        }
                        for (int32 Index = 0; Index < Exit->UserDefinedPins.Num(); ++Index)
                        {
                            const auto& Pin = Exit->UserDefinedPins[Index];
                            const auto& First = Info.Result->UserDefinedPins[Index];
                            if (!Pin || !First || Pin->PinName != First->PinName || Pin->PinType != First->PinType)
                                bSupported = false;
                        }
                    }
                    if (Info.Result->UserDefinedPins.Num() > 1)
                    {
                        Result.Pop();
                        continue;
                    }
                    for (const TSharedPtr<FUserPinInfo>& UserPin : Info.Result->UserDefinedPins)
                    {
                        if (!UserPin.IsValid() || UserPin->PinName != K2::PN_ReturnValue)
                        {
                            bSupported = false;
                            break;
                        }
                        if (!TypeName(UserPin->PinType, Info.ReturnType)) bSupported = false;
                        break;
                    }
                }
                if (!bSupported) { Result.Pop(); continue; }
            }
            return Result;
        }

        static TSharedRef<FJsonObject> Row(const FGraphInfo& Info, const FJsonObject& ManagedRows)
        {
            auto Object = MakeShared<FJsonObject>();
            Object->SetStringField(TEXT("name"), Info.Name.ToString());
            Object->SetStringField(TEXT("returnType"), Info.ReturnType);
            Object->SetStringField(TEXT("category"), Info.Category);
            Object->SetStringField(TEXT("id"), Info.Id.ToString(EGuidFormats::Digits));
            Object->SetBoolField(TEXT("managed"), ManagedRows.HasField(Info.Id.ToString(EGuidFormats::Digits)));
            TArray<TSharedPtr<FJsonValue>> Parameters;
            for (const FParameter& Parameter : Info.Parameters)
            {
                FString Type;
                if (!TypeName(Parameter.Pin, Type)) continue;
                auto Item = MakeShared<FJsonObject>();
                Item->SetStringField(TEXT("name"), Parameter.Name.ToString());
                Item->SetStringField(TEXT("type"), Type);
                Parameters.Add(MakeShared<FJsonValueObject>(Item));
            }
            Object->SetArrayField(TEXT("parameters"), MoveTemp(Parameters));
            return Object;
        }

        static bool ReadSpec(const TSharedPtr<FJsonValue>& Value, FSpec& Spec, FString& Error)
        {
            const TSharedPtr<FJsonObject> Object = Value->AsObject();
            const FString Name = Object->GetStringField(TEXT("name"));
            Spec.Name = FName(*Name);
            Spec.ReturnType = Object->GetStringField(TEXT("returnType"));
            Spec.Category = Object->GetStringField(TEXT("category"));
            const FString Id = Object->GetStringField(TEXT("id"));
            if (Spec.Name.IsNone() || Name.Len() >= NAME_SIZE ||
                (!Id.IsEmpty() && (!FGuid::ParseExact(Id, EGuidFormats::Digits, Spec.Id) || !Spec.Id.IsValid())))
            {
                Error = TEXT("Invalid Blueprint function identity: ") + Name;
                return false;
            }
            FEdGraphPinType ReturnPin;
            if (Spec.ReturnType != TEXT("void") && !PinType(Spec.ReturnType, ReturnPin))
            {
                Error = TEXT("Unsupported Blueprint function return type: ") + Spec.ReturnType;
                return false;
            }
            TSet<FName> ParameterNames;
            for (const TSharedPtr<FJsonValue>& ParameterValue : Object->GetArrayField(TEXT("parameters")))
            {
                const auto ParameterObject = ParameterValue->AsObject();
                FParameter& Parameter = Spec.Parameters.AddDefaulted_GetRef();
                const FString ParameterName = ParameterObject->GetStringField(TEXT("name"));
                Parameter.Name = FName(*ParameterName);
                const bool bReservedName = Parameter.Name == K2::PN_Execute || Parameter.Name == K2::PN_Then ||
                    Parameter.Name == K2::PN_Self || Parameter.Name == K2::PN_EntryPoint ||
                    Parameter.Name == K2::PN_ReturnValue;
                if (Parameter.Name.IsNone() || ParameterName.Len() >= NAME_SIZE || ParameterNames.Contains(Parameter.Name) ||
                    bReservedName ||
                    !PinType(ParameterObject->GetStringField(TEXT("type")), Parameter.Pin))
                {
                    Error = TEXT("Invalid Blueprint function parameter: ") + ParameterName;
                    return false;
                }
                ParameterNames.Add(Parameter.Name);
            }
            return true;
        }

        static bool HasFunctionBody(const FGraphInfo& Graph)
        {
            for (UEdGraphNode* Node : Graph.Graph->Nodes)
                if (Node && !Node->IsA<UK2Node_FunctionEntry>() && !Node->IsA<UK2Node_FunctionResult>()) return true;
            return false;
        }

        static bool SetPins(FSpec& Spec, FText& Problem, UBlueprint& BP)
        {
            auto ResetPins = [](UK2Node_EditablePinBase& Node)
            {
                const auto Existing = Node.UserDefinedPins;
                for (const TSharedPtr<FUserPinInfo>& Pin : Existing)
                    if (Pin.IsValid()) Node.RemoveUserDefinedPin(Pin);
            };
            Spec.Existing->Entry->Modify();
            ResetPins(*Spec.Existing->Entry);
            for (const FParameter& Parameter : Spec.Parameters)
                if (!Spec.Existing->Entry->CreateUserDefinedPin(Parameter.Name, Parameter.Pin, EGPD_Output, false))
                {
                    Problem = FText::FromString(TEXT("Cannot create input pin: ") + Parameter.Name.ToString());
                    return false;
                }

            // Native user-created functions only add a result terminator when they have outputs.
            if (Spec.ReturnType != TEXT("void"))
            {
                if (!Spec.Existing->Result)
                    Spec.Existing->Result = FBlueprintEditorUtils::FindOrCreateFunctionResultNode(Spec.Existing->Entry);
                if (!Spec.Existing->Result)
                {
                    Problem = FText::FromString(TEXT("Cannot create function result node: ") + Spec.Name.ToString());
                    return false;
                }
                Spec.Existing->Result->Modify();
                ResetPins(*Spec.Existing->Result);
                FEdGraphPinType ReturnPin;
                PinType(Spec.ReturnType, ReturnPin);
                if (!Spec.Existing->Result->CreateUserDefinedPin(K2::PN_ReturnValue, ReturnPin, EGPD_Input, false))
                {
                    Problem = FText::FromString(TEXT("Cannot create function return pin: ") + Spec.Name.ToString());
                    return false;
                }
            }
            else if (Spec.Existing->Result)
            {
                Spec.Existing->Result->Modify();
                ResetPins(*Spec.Existing->Result);
                FBlueprintEditorUtils::RemoveNode(&BP, Spec.Existing->Result, true);
                Spec.Existing->Result = nullptr;
            }
            Spec.Existing->Entry->MetaData.Category = FText::FromString(Spec.Category);
            return true;
        }

        static void SaveManaged(UBlueprint& BP, TSharedRef<FJsonObject> Rows)
        {
            FString Data;
            FJsonSerializer::Serialize(Rows, TJsonWriterFactory<>::Create(&Data));
            BP.GetOutermost()->GetMetaData().SetValue(&BP, Key, *Data);
        }
    }

    void AddFunctionState(const UBlueprint& BP, FJsonObject& Request)
    {
        using namespace Functions;
        const auto ManagedRows = Managed(BP);
        TArray<TSharedPtr<FJsonValue>> Rows;
        for (const FGraphInfo& Info : Collect(BP))
            Rows.Add(MakeShared<FJsonValueObject>(Row(Info, *ManagedRows)));
        Request.SetArrayField(TEXT("functions"), MoveTemp(Rows));
        Request.SetObjectField(TEXT("previousFunctions"), ManagedRows);
    }

    void RememberFunctions(UBlueprint& BP, const TArray<TSharedPtr<FJsonValue>>* ScriptFunctions,
        const TArray<TSharedPtr<FJsonValue>>* RemovedFunctions, bool InitializeOnly, bool IncludeAllCurrent)
    {
        using namespace Functions;
        auto& Metadata = BP.GetOutermost()->GetMetaData();
        if (InitializeOnly && !Metadata.GetValue(&BP, Key).IsEmpty()) return;

        TMap<FString, FString> Current;
        for (const FGraphInfo& Info : Collect(BP))
            Current.Add(Info.Id.ToString(EGuidFormats::Digits), Info.Name.ToString());
        const auto Previous = Managed(BP);
        TSet<FString> ManagedIds;
        for (const auto& Pair : Previous->Values)
        {
            const FString Id(*Pair.Key);
            if (Current.Contains(Id)) ManagedIds.Add(Id);
        }
        if (RemovedFunctions)
            for (const TSharedPtr<FJsonValue>& Value : *RemovedFunctions) ManagedIds.Remove(Value->AsString());
        if (ScriptFunctions)
            for (const TSharedPtr<FJsonValue>& Value : *ScriptFunctions)
            {
                FString Id;
                Value->AsObject()->TryGetStringField(TEXT("id"), Id);
                if (Current.Contains(Id))
                {
                    ManagedIds.Add(Id);
                    continue;
                }
                FString Name;
                Value->AsObject()->TryGetStringField(TEXT("name"), Name);
                for (const auto& Pair : Current)
                    if (Pair.Value == Name) ManagedIds.Add(Pair.Key);
            }

        auto Next = MakeShared<FJsonObject>();
        for (const FString& Id : ManagedIds) Next->SetStringField(Id, Current.FindRef(Id));
        if (IncludeAllCurrent)
            for (const auto& Pair : Current) Next->SetStringField(Pair.Key, Pair.Value);
        SaveManaged(BP, Next);
    }

    bool ApplyScriptFunctions(UBlueprint& BP, const TArray<TSharedPtr<FJsonValue>>& Rows,
        const TArray<TSharedPtr<FJsonValue>>& Removed, bool MatchingBaseline, FText& Problem)
    {
        using namespace Functions;
        auto Fail = [&](const FString& Reason)
        {
            Problem = FText::FromString(Reason);
            return false;
        };
        if (!BP.GeneratedClass) return Fail(TEXT("Blueprint has no generated class"));

        TArray<FGraphInfo> Graphs = Collect(BP);
        TMap<FGuid, FGraphInfo*> ById;
        TMap<FName, FGraphInfo*> ByName;
        for (FGraphInfo& Graph : Graphs)
        {
            ById.Add(Graph.Id, &Graph);
            ByName.Add(Graph.Name, &Graph);
        }

        const auto ExistingManaged = Managed(BP);
        TArray<UBlueprint*> Children;
        for (TObjectIterator<UBlueprint> It; It; ++It)
            if (*It != &BP && It->ParentClass && It->ParentClass->IsChildOf(BP.GeneratedClass)) Children.Add(*It);
        auto IsReferenced = [&](FName Name)
        {
            if (Utils::IsFunctionUsed(&BP, Name)) return true;
            for (const UBlueprint* Child : Children)
                if (Utils::IsFunctionUsed(Child, Name)) return true;
            return false;
        };
        TSet<FGuid> RemovedIds;
        if (!Removed.IsEmpty() && !CanChangeReferencedClass(BP,Problem)) return false;
        for (const TSharedPtr<FJsonValue>& Value : Removed)
        {
            FGuid Id;
            if (!FGuid::ParseExact(Value->AsString(), EGuidFormats::Digits, Id) || !Id.IsValid() || RemovedIds.Contains(Id))
                return Fail(TEXT("Invalid removed Blueprint function identity"));
            const FString IdText = Id.ToString(EGuidFormats::Digits);
            if (!MatchingBaseline || !ExistingManaged->HasField(IdText))
                return Fail(TEXT("Stale script cannot delete Blueprint function: ") + IdText);
            FGraphInfo* Graph = ById.FindRef(Id);
            if (!Graph) return Fail(TEXT("Missing Blueprint function to delete: ") + IdText);
            if (IsReferenced(Graph->Name))
                return Fail(TEXT("Cannot delete referenced Blueprint function: ") + Graph->Name.ToString());
            if (HasFunctionBody(*Graph))
                return Fail(TEXT("Cannot delete a Blueprint function with graph nodes: ") + Graph->Name.ToString());
            RemovedIds.Add(Id);
        }

        TArray<FSpec> Specs;
        TSet<FName> Names;
        TSet<FGuid> Ids;
        for (const TSharedPtr<FJsonValue>& Row : Rows)
        {
            FSpec& Spec = Specs.AddDefaulted_GetRef();
            FString Error;
            if (!ReadSpec(Row, Spec, Error)) return Fail(Error);
            if (Names.Contains(Spec.Name) || (!Spec.Id.IsValid() && ByName.Contains(Spec.Name)) ||
                (Spec.Id.IsValid() && Ids.Contains(Spec.Id)))
                return Fail(TEXT("Duplicate or conflicting Blueprint function: ") + Spec.Name.ToString());
            Names.Add(Spec.Name);
            if (Spec.Id.IsValid())
            {
                Spec.Existing = ById.FindRef(Spec.Id);
                if (!Spec.Existing || RemovedIds.Contains(Spec.Id))
                    return Fail(TEXT("Unknown or removed Blueprint function identity: ") + Spec.Id.ToString());
                Spec.Id = Spec.Existing->Id;
                if (Spec.Existing->Name == Spec.Name && !Spec.Existing->Name.ToString().Equals(Spec.Name.ToString(), ESearchCase::CaseSensitive))
                    return Fail(TEXT("Case-only function rename: ") + Spec.Name.ToString());
                if (Spec.Existing->Name != Spec.Name && Utils::FindUniqueKismetName(&BP, Spec.Name.ToString()) != Spec.Name)
                    return Fail(TEXT("Function name conflict: ") + Spec.Name.ToString());
                const bool bSignatureChanged = Spec.Existing->ReturnType != Spec.ReturnType ||
                    Spec.Existing->Parameters.Num() != Spec.Parameters.Num();
                if (bSignatureChanged)
                {
                    if (Spec.Existing->bMultipleResults)
                        return Fail(TEXT("Edit the signature of a function with multiple returns in Blueprint first."));
                    if (IsReferenced(Spec.Existing->Name) || HasFunctionBody(*Spec.Existing))
                        return Fail(TEXT("Cannot change a referenced or implemented function signature: ") + Spec.Existing->Name.ToString());
                }
                else
                {
                    for (int32 Index = 0; Index < Spec.Parameters.Num(); ++Index)
                    {
                        FString OldType;
                        TypeName(Spec.Existing->Parameters[Index].Pin, OldType);
                        FString NewType;
                        TypeName(Spec.Parameters[Index].Pin, NewType);
                        if ((OldType != NewType || Spec.Existing->Parameters[Index].Name != Spec.Parameters[Index].Name) &&
                            (IsReferenced(Spec.Existing->Name) || HasFunctionBody(*Spec.Existing)))
                            return Fail(TEXT("Cannot change a referenced or implemented function signature: ") + Spec.Existing->Name.ToString());
                    }
                }
            }
            else
            {
                if (Utils::FindUniqueKismetName(&BP, Spec.Name.ToString()) != Spec.Name)
                    return Fail(TEXT("Function name conflict: ") + Spec.Name.ToString());
                do { Spec.Id = FGuid::NewGuid(); }
                while (ById.Contains(Spec.Id) || Ids.Contains(Spec.Id));
            }
            Ids.Add(Spec.Id);
        }

        const FScopedTransaction Transaction(NSLOCTEXT("BlueprintScript", "Functions", "Sync Blueprint functions"));
        BP.Modify();
        for (FSpec& Spec : Specs)
        {
            if (!Spec.Existing) continue;
            Spec.Existing->Graph->Modify();
            if (Spec.Existing->Name != Spec.Name) Utils::RenameGraph(Spec.Existing->Graph, Spec.Name.ToString());
            if (Spec.Existing->ReturnType != Spec.ReturnType || Spec.Existing->Parameters.Num() != Spec.Parameters.Num())
                if (!SetPins(Spec, Problem, BP)) return false;
            else
            {
                for (int32 Index = 0; Index < Spec.Parameters.Num(); ++Index)
                {
                    FString OldType, NewType;
                    TypeName(Spec.Existing->Parameters[Index].Pin, OldType);
                    TypeName(Spec.Parameters[Index].Pin, NewType);
                    if (OldType != NewType || Spec.Existing->Parameters[Index].Name != Spec.Parameters[Index].Name)
                    {
                        if (!SetPins(Spec, Problem, BP)) return false;
                        break;
                    }
                }
                Spec.Existing->Entry->MetaData.Category = FText::FromString(Spec.Category);
            }
            Spec.Existing->Graph->GraphGuid = Spec.Id;
        }
        for (FGuid Id : RemovedIds)
            Utils::RemoveGraph(&BP, ById.FindRef(Id)->Graph, EGraphRemoveFlags::MarkTransient);
        for (FSpec& Spec : Specs)
        {
            if (Spec.Existing) continue;
            UEdGraph* Graph = Utils::CreateNewGraph(&BP, Spec.Name, UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
            if (!Graph) return Fail(TEXT("Cannot create function graph: ") + Spec.Name.ToString());
            Graph->GraphGuid = Spec.Id;
            Utils::AddFunctionGraph<UClass>(&BP, Graph, true, nullptr);
            TArray<UK2Node_FunctionEntry*> Entries;
            Graph->GetNodesOfClass(Entries);
            if (Entries.Num() != 1) return Fail(TEXT("Cannot create function entry: ") + Spec.Name.ToString());
            FGraphInfo Created;
            Created.Graph = Graph;
            Created.Entry = Entries[0];
            Created.Name = Spec.Name;
            Created.Id = Spec.Id;
            Created.ReturnType = TEXT("void");
            Spec.Existing = &Created;
            if (!SetPins(Spec, Problem, BP)) return false;
            Spec.Existing = nullptr;
        }

        Utils::MarkBlueprintAsStructurallyModified(&BP);
        FKismetEditorUtilities::CompileBlueprint(&BP);
        if (!BP.GeneratedClass || (BP.Status != BS_UpToDate && BP.Status != BS_UpToDateWithWarnings))
            return Fail(TEXT("Blueprint function compilation failed"));
        BP.MarkPackageDirty();
        return true;
    }
}
