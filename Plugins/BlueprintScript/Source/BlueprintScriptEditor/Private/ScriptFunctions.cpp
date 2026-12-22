#include "ScriptFunctions.h"
#include "StructuredGraphs.h"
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
            FString Default;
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
            TArray<FParameter> Outputs;
            TArray<FParameter> Parameters;
            FString Category;
            TSharedPtr<FJsonObject> Options;
        };

        struct FSpec
        {
            FName Name;
            FGuid Id;
            FGraphInfo* Existing = nullptr;
            FString ReturnType;
            TArray<FParameter> Outputs;
            TArray<FParameter> Parameters;
            FString Category;
            TSharedPtr<FJsonObject> Options;
        };

        static bool TypeName(const FEdGraphPinType& Pin, FString& Name)
        {
            Name = ScriptGraphPinName(Pin);
            return !Name.IsEmpty();
        }

        static bool PinType(const FString& Name, FEdGraphPinType& Pin)
        {
            return ScriptGraphPinType(Name,Pin);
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
                Info.Options = MakeShared<FJsonObject>();
                const uint32 Flags = Info.Entry->GetExtraFlags();
                if (Flags & FUNC_BlueprintPure) Info.Options->SetBoolField(TEXT("pure"),true);
                if (Flags & FUNC_Const) Info.Options->SetBoolField(TEXT("constant"),true);
                if (Flags & FUNC_Protected) Info.Options->SetStringField(TEXT("access"),TEXT("protected"));
                if (Flags & FUNC_Private) Info.Options->SetStringField(TEXT("access"),TEXT("private"));
                if (!Info.Entry->MetaData.ToolTip.IsEmpty()) Info.Options->SetStringField(TEXT("description"),Info.Entry->MetaData.ToolTip.ToString());

                auto Locals = MakeShared<FJsonObject>();
                bool bLocalsSupported = true;
                for (const auto& Local : Info.Entry->LocalVariables)
                {
                    FString Type;
                    if (!TypeName(Local.VarType,Type) || Local.PropertyFlags != (CPF_Edit | CPF_BlueprintVisible) || !Local.MetaDataArray.IsEmpty() ||
                        Local.Category.ToString() != K2::VR_DefaultCategory.ToString()) { bLocalsSupported = false; break; }
                    auto Value = MakeShared<FJsonObject>();
                    Value->SetStringField(TEXT("type"),Type);
                    if (!Local.DefaultValue.IsEmpty()) Value->SetStringField(TEXT("value"),Local.DefaultValue);
                    Locals->SetObjectField(Local.VarName.ToString(),Value);
                }
                if (!bLocalsSupported) { Result.Pop(); continue; }
                if (!Locals->Values.IsEmpty()) Info.Options->SetObjectField(TEXT("locals"),Locals);

                bool bSupported = true;
                for (const TSharedPtr<FUserPinInfo>& UserPin : Info.Entry->UserDefinedPins)
                {
                    FString Type;
                    if (!UserPin.IsValid() || !TypeName(UserPin->PinType, Type))
                    {
                        bSupported = false;
                        break;
                    }
                    Info.Parameters.Add({UserPin->PinName, UserPin->PinType, UserPin->PinDefaultValue});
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
                    for (const TSharedPtr<FUserPinInfo>& UserPin : Info.Result->UserDefinedPins)
                    {
                        FString Type;
                        if (!UserPin.IsValid() || !TypeName(UserPin->PinType,Type) || UserPin->PinType.bIsReference)
                        {
                            bSupported = false;
                            break;
                        }
                        if (UserPin->PinName == K2::PN_ReturnValue) Info.ReturnType = Type;
                        else Info.Outputs.Add({UserPin->PinName,UserPin->PinType,{}});
                    }
                }
                if (!bSupported) { Result.Pop(); continue; }
                if (!Info.Outputs.IsEmpty())
                {
                    auto Outputs = MakeShared<FJsonObject>();
                    for (const auto& Pin : Info.Outputs)
                    {
                        FString Type;
                        TypeName(Pin.Pin,Type);
                        Outputs->SetStringField(Pin.Name.ToString(),Type);
                    }
                    Info.Options->SetObjectField(TEXT("outputs"),Outputs);
                }
            }
            return Result;
        }

        static TSharedRef<FJsonObject> Row(const FGraphInfo& Info, const FJsonObject& ManagedRows)
        {
            auto Object = MakeShared<FJsonObject>();
            Object->SetStringField(TEXT("name"), Info.Name.ToString());
            Object->SetStringField(TEXT("returnType"), Info.ReturnType);
            Object->SetStringField(TEXT("category"), Info.Category);
            if (Info.Options && !Info.Options->Values.IsEmpty()) Object->SetObjectField(TEXT("options"),Info.Options);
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
                if (!Parameter.Default.IsEmpty())
                {
                    if (Parameter.Pin.PinCategory == K2::PC_Boolean) Item->SetBoolField(TEXT("default"),Parameter.Default.ToBool());
                    else if (Parameter.Pin.PinCategory == K2::PC_Int || Parameter.Pin.PinCategory == K2::PC_Real)
                    {
                        double Number = 0;
                        if (LexTryParseString(Number,*Parameter.Default) && FMath::IsFinite(Number)) Item->SetNumberField(TEXT("default"),Number);
                    }
                    else Item->SetStringField(TEXT("default"),Parameter.Default);
                }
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
            const TSharedPtr<FJsonObject>* Options = nullptr;
            if (Object->TryGetObjectField(TEXT("options"),Options)) Spec.Options = *Options;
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
                if (const auto Default = ParameterObject->TryGetField(TEXT("default")))
                {
                    const FName Category = Parameter.Pin.PinCategory;
                    if (Category == K2::PC_Boolean && Default->Type == EJson::Boolean) Parameter.Default = Default->AsBool() ? TEXT("true") : TEXT("false");
                    else if (Category == K2::PC_Int && Default->Type == EJson::Number && Default->AsNumber() >= MIN_int32 &&
                        Default->AsNumber() <= MAX_int32 && Default->AsNumber() == FMath::TruncToDouble(Default->AsNumber()))
                        Parameter.Default = FString::FromInt(static_cast<int32>(Default->AsNumber()));
                    else if (Category == K2::PC_Real && Default->Type == EJson::Number && FMath::IsFinite(Default->AsNumber())) Parameter.Default = Default->AsString();
                    else if ((Category == K2::PC_Name || Category == K2::PC_String) && Default->Type == EJson::String) Parameter.Default = Default->AsString();
                    else
                    {
                        Error = TEXT("Invalid default for Blueprint function parameter: ") + ParameterName;
                        return false;
                    }
                }
            }
            const TSharedPtr<FJsonObject>* Outputs = nullptr;
            if (Spec.Options && Spec.Options->TryGetObjectField(TEXT("outputs"),Outputs))
                for (const auto& Pair : (*Outputs)->Values)
                {
                    const FName OutputName(*Pair.Key);
                    FEdGraphPinType Type;
                    if (OutputName.IsNone() || Pair.Key.Len() >= NAME_SIZE || OutputName == K2::PN_ReturnValue || OutputName == K2::PN_Execute ||
                        OutputName == K2::PN_Then || ParameterNames.Contains(OutputName) || !PinType(Pair.Value->AsString(),Type) || Type.bIsReference)
                    {
                        Error = TEXT("Invalid Blueprint function output: ") + OutputName.ToString();
                        return false;
                    }
                    ParameterNames.Add(OutputName);
                    Spec.Outputs.Add({OutputName,Type,{}});
                }
            return true;
        }

        static bool SameOutputs(const FGraphInfo& Graph, const FSpec& Spec)
        {
            if (Graph.Outputs.Num() != Spec.Outputs.Num()) return false;
            for (int32 Index = 0; Index < Graph.Outputs.Num(); ++Index)
                if (Graph.Outputs[Index].Name != Spec.Outputs[Index].Name || Graph.Outputs[Index].Pin != Spec.Outputs[Index].Pin) return false;
            return true;
        }

        static bool HasFunctionBody(const FGraphInfo& Graph)
        {
            for (UEdGraphNode* Node : Graph.Graph->Nodes)
                if (Node && !Node->IsA<UK2Node_FunctionEntry>() && !Node->IsA<UK2Node_FunctionResult>()) return true;
            return false;
        }

        static void SetFunctionOptions(UK2Node_FunctionEntry& Entry, const FSpec& Spec)
        {
            Entry.Modify();
            Entry.MetaData.Category = FText::FromString(Spec.Category);
            const auto* Schema = GetDefault<K2>();
            for (const auto& Parameter : Spec.Parameters)
                for (const auto& Definition : Entry.UserDefinedPins)
                    if (Definition && Definition->PinName == Parameter.Name && Definition->PinDefaultValue != Parameter.Default)
                    {
                        Entry.ModifyUserDefinedPinDefaultValue(Definition,Parameter.Default);
                        if (auto* Pin = Entry.FindPin(Parameter.Name,EGPD_Output)) Schema->SetPinAutogeneratedDefaultValue(Pin,Parameter.Default);
                    }
            if (!Spec.Options) return;
            bool bPure = false, bConst = false;
            FString Access, Description;
            Spec.Options->TryGetBoolField(TEXT("pure"),bPure);
            Spec.Options->TryGetBoolField(TEXT("constant"),bConst);
            Spec.Options->TryGetStringField(TEXT("access"),Access);
            Spec.Options->TryGetStringField(TEXT("description"),Description);
            Entry.MetaData.ToolTip = FText::FromString(Description);
            constexpr uint32 Mask = FUNC_BlueprintPure | FUNC_Const | FUNC_Public | FUNC_Private | FUNC_Protected;
            const uint32 Flags = (bPure ? FUNC_BlueprintPure : 0) | (bConst ? FUNC_Const : 0) |
                (Access == TEXT("private") ? FUNC_Private : Access == TEXT("protected") ? FUNC_Protected : FUNC_Public);
            Entry.ClearExtraFlags(Mask);
            Entry.AddExtraFlags(Flags);
        }

        static bool SetFunctionLocals(UBlueprint& BP, UK2Node_FunctionEntry& Entry, const FSpec& Spec, FText& Problem)
        {
            const TSharedPtr<FJsonObject>* Locals = nullptr;
            if (!Spec.Options || !Spec.Options->TryGetObjectField(TEXT("locals"),Locals)) return true;
            for (const auto& Local : Entry.LocalVariables)
                if (!(*Locals)->HasField(Local.VarName.ToString()))
                {
                    Problem = FText::FromString(TEXT("Remove referenced Blueprint locals in the Blueprint editor first: ") + Local.VarName.ToString());
                    return false;
                }
            for (const auto& Pair : (*Locals)->Values)
            {
                const FName Name(*Pair.Key);
                const auto Definition = Pair.Value->AsObject();
                if (auto* Current = Utils::FindLocalVariable(&BP,Entry.GetGraph(),Name))
                {
                    FString Type;
                    FString Default;
                    Definition->TryGetStringField(TEXT("value"),Default);
                    if (TypeName(Current->VarType,Type) && Type == Definition->GetStringField(TEXT("type")))
                    {
                        Entry.Modify();
                        Current->DefaultValue = Default;
                        continue;
                    }
                    Problem = FText::FromString(TEXT("Cannot change the type of Blueprint local ") + Name.ToString());
                    return false;
                }
                FString Default;
                Definition->TryGetStringField(TEXT("value"),Default);
                FEdGraphPinType Pin;
                if (Name.IsNone() || Pair.Key.Len() >= NAME_SIZE || !PinType(Definition->GetStringField(TEXT("type")),Pin) ||
                    Entry.FindPin(Name) || !Utils::AddLocalVariable(&BP,Entry.GetGraph(),Name,Pin,Default))
                {
                    Problem = FText::FromString(TEXT("Cannot create Blueprint local ") + Name.ToString());
                    return false;
                }
            }
            return true;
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
            if (Spec.ReturnType != TEXT("void") || !Spec.Outputs.IsEmpty())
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
                if (Spec.ReturnType != TEXT("void") && !Spec.Existing->Result->CreateUserDefinedPin(K2::PN_ReturnValue, ReturnPin, EGPD_Input, false))
                {
                    Problem = FText::FromString(TEXT("Cannot create function return pin: ") + Spec.Name.ToString());
                    return false;
                }
                for (const auto& Output : Spec.Outputs)
                    if (!Spec.Existing->Result->CreateUserDefinedPin(Output.Name,Output.Pin,EGPD_Input,false))
                    {
                        Problem = FText::FromString(TEXT("Cannot create function output pin: ") + Output.Name.ToString());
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
            SetFunctionOptions(*Spec.Existing->Entry,Spec);
            return true;
        }

        static void SaveManaged(UBlueprint& BP, TSharedRef<FJsonObject> Rows)
        {
            FString Data;
            FJsonSerializer::Serialize(Rows, TJsonWriterFactory<>::Create(&Data));
            BP.GetOutermost()->GetMetaData().SetValue(&BP, Key, *Data);
        }
    }

    TSharedPtr<FJsonObject> DescribeFunctionSignature(const UFunction& Function)
    {
        auto Result = MakeShared<FJsonObject>();
        TArray<TSharedPtr<FJsonValue>> Parameters;
        FString ReturnType = TEXT("void");
        auto Outputs = MakeShared<FJsonObject>();
        for (TFieldIterator<FProperty> It(&Function); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
        {
            FEdGraphPinType Pin;
            FString Type;
            if (!GetDefault<UEdGraphSchema_K2>()->ConvertPropertyToPinType(*It, Pin) || !Functions::TypeName(Pin, Type)) return nullptr;
            if (It->HasAnyPropertyFlags(CPF_ReturnParm))
            {
                if (It->GetFName() != UEdGraphSchema_K2::PN_ReturnValue || ReturnType != TEXT("void")) return nullptr;
                ReturnType = Type;
                continue;
            }
            if (It->HasAnyPropertyFlags(CPF_OutParm) && !It->HasAnyPropertyFlags(CPF_ReferenceParm))
            {
                Outputs->SetStringField(It->GetName(),Type);
                continue;
            }
            auto Parameter = MakeShared<FJsonObject>();
            Parameter->SetStringField(TEXT("name"), It->GetName());
            Parameter->SetStringField(TEXT("type"), Type);
            Parameters.Add(MakeShared<FJsonValueObject>(Parameter));
        }
        Result->SetStringField(TEXT("returnType"), ReturnType);
        Result->SetArrayField(TEXT("parameters"), MoveTemp(Parameters));
        if (!Outputs->Values.IsEmpty())
        {
            auto Options = MakeShared<FJsonObject>();
            Options->SetObjectField(TEXT("outputs"),Outputs);
            Result->SetObjectField(TEXT("options"),Options);
        }
        return Result;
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
                    Spec.Existing->Parameters.Num() != Spec.Parameters.Num() || !SameOutputs(*Spec.Existing,Spec);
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
                const FName Available = Utils::FindUniqueKismetName(&BP, Spec.Name.ToString());
                if (Available != Spec.Name)
                    return Fail(TEXT("Function name conflict: ") + Spec.Name.ToString() + TEXT(" (available: ") + Available.ToString() + TEXT(")"));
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
            if (Spec.Existing->ReturnType != Spec.ReturnType || Spec.Existing->Parameters.Num() != Spec.Parameters.Num() || !SameOutputs(*Spec.Existing,Spec))
            {
                if (!SetPins(Spec, Problem, BP)) return false;
            }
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
                SetFunctionOptions(*Spec.Existing->Entry,Spec);
            }
            Spec.Existing->Graph->GraphGuid = Spec.Id;
            if (!SetFunctionLocals(BP,*Spec.Existing->Entry,Spec,Problem)) return false;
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
            if (!SetFunctionLocals(BP,*Spec.Existing->Entry,Spec,Problem)) return false;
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
