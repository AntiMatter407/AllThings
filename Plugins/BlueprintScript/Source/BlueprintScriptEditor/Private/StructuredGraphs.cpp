#include "StructuredGraphs.h"
#include "ScriptComponents.h"
#include "ScriptTimelines.h"
#include "ScriptValues.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphNode_Comment.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/TimelineTemplate.h"
#include "K2Node_CallFunction.h"
#include "K2Node_CallParentFunction.h"
#include "K2Node_CallDelegate.h"
#include "K2Node_AddDelegate.h"
#include "K2Node_RemoveDelegate.h"
#include "K2Node_ClearDelegate.h"
#include "K2Node_ComponentBoundEvent.h"
#include "K2Node_Composite.h"
#include "K2Node_CustomEvent.h"
#include "K2Node_Event.h"
#include "K2Node_ExecutionSequence.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "K2Node_IfThenElse.h"
#include "K2Node_InputAction.h"
#include "K2Node_InputKey.h"
#include "K2Node_MacroInstance.h"
#include "K2Node_PromotableOperator.h"
#include "K2Node_Select.h"
#include "K2Node_SwitchEnum.h"
#include "K2Node_SwitchInteger.h"
#include "K2Node_SwitchName.h"
#include "K2Node_SwitchString.h"
#include "K2Node_Tunnel.h"
#include "K2Node_Timeline.h"
#include "K2Node_VariableGet.h"
#include "K2Node_VariableSet.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetDebugUtilities.h"
#include "KismetCompilerMisc.h"
#include "Internationalization/Regex.h"
#include "UObject/MetaData.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"

namespace BlueprintScript
{
    namespace
    {
        using FNodes = TMap<FString, UEdGraphNode*>;
        using FEvents = TMap<FName, const FJsonObject*>;
        using FMacroNodes = TMap<UEdGraph*,TArray<TObjectPtr<UEdGraphNode>>>;
        using FObject = TSharedPtr<FJsonObject>;
        using FValues = TArray<TSharedPtr<FJsonValue>>;
        using K2 = UEdGraphSchema_K2;
        constexpr auto KeyMetadata = TEXT("BlueprintScript.GraphNodeKey");
        constexpr auto StandardMacros = TEXT("/Engine/EditorBlueprintResources/StandardMacros.StandardMacros:");

        bool IsStandardArrayLoop(const FString& Path)
        {
            return Path == FString(StandardMacros) + TEXT("ForEachLoop") || Path == FString(StandardMacros) + TEXT("ForEachLoopWithBreak");
        }

        const FJsonObject* ObjectField(const FJsonObject& Data, const TCHAR* Key)
        {
            const FObject* Object = nullptr;
            return Data.TryGetObjectField(Key, Object) && Object && Object->IsValid() ? Object->Get() : nullptr;
        }

        FString StringField(const FJsonObject& Data, const TCHAR* Key)
        {
            FString Result;
            Data.TryGetStringField(Key, Result);
            return Result;
        }


        bool HasOnlyFields(const FJsonObject& Data, std::initializer_list<const TCHAR*> Fields)
        {
            for (const auto& Pair : Data.Values)
            {
                bool Found = false;
                for (const TCHAR* Field : Fields) Found |= Pair.Key == Field;
                if (!Found) return false;
            }
            return true;
        }

        FString ClassName(const UClass* Class)
        {
            if (!Class) return {};
            const FString Native = TEXT("UE.") + Class->GetName();
            return Class->HasAnyClassFlags(CLASS_Native) && NativeScriptType(Native) == Class ? Native : Class->GetPathName();
        }

        UClass* ResolveClass(const FString& Name)
        {
            if (Name.StartsWith(TEXT("UE."))) return NativeScriptType(Name);
            if (UClass* Class = FindObject<UClass>(nullptr, *Name)) return Class;
            return Name.StartsWith(TEXT("/")) ? LoadObject<UClass>(nullptr, *Name) : nullptr;
        }

        UClass* SelfClass(const UBlueprint& BP)
        {
            return BP.SkeletonGeneratedClass ? BP.SkeletonGeneratedClass.Get() : BP.GeneratedClass.Get();
        }

        FString NodeType(const UEdGraphNode& Node)
        {
            static const TMap<UClass*, FString> Types = {
                {UK2Node_FunctionEntry::StaticClass(), TEXT("FunctionEntry")},
                {UK2Node_FunctionResult::StaticClass(), TEXT("FunctionResult")},
                {UK2Node_Event::StaticClass(), TEXT("Event")},
                {UK2Node_CustomEvent::StaticClass(), TEXT("CustomEvent")},
                {UK2Node_ComponentBoundEvent::StaticClass(), TEXT("ComponentEvent")},
                {UK2Node_InputAction::StaticClass(), TEXT("InputAction")},
                {UK2Node_InputKey::StaticClass(), TEXT("InputKey")},
                {UK2Node_CallFunction::StaticClass(), TEXT("CallFunction")},
                {UK2Node_CallParentFunction::StaticClass(), TEXT("CallParentFunction")},
                {UK2Node_CallDelegate::StaticClass(), TEXT("CallDelegate")},
                {UK2Node_AddDelegate::StaticClass(), TEXT("AddDelegate")},
                {UK2Node_RemoveDelegate::StaticClass(), TEXT("RemoveDelegate")},
                {UK2Node_ClearDelegate::StaticClass(), TEXT("ClearDelegate")},
                {UK2Node_VariableGet::StaticClass(), TEXT("VariableGet")},
                {UK2Node_VariableSet::StaticClass(), TEXT("VariableSet")},
                {UK2Node_IfThenElse::StaticClass(), TEXT("IfThenElse")},
                {UK2Node_ExecutionSequence::StaticClass(), TEXT("Sequence")},
                {UK2Node_Select::StaticClass(), TEXT("Select")},
                {UK2Node_SwitchEnum::StaticClass(), TEXT("SwitchEnum")},
                {UK2Node_SwitchInteger::StaticClass(), TEXT("SwitchInteger")},
                {UK2Node_SwitchName::StaticClass(), TEXT("SwitchName")},
                {UK2Node_SwitchString::StaticClass(), TEXT("SwitchString")},
                {UK2Node_Tunnel::StaticClass(), TEXT("Tunnel")},
                {UK2Node_Composite::StaticClass(), TEXT("Composite")},
                {UK2Node_MacroInstance::StaticClass(), TEXT("MacroInstance")},
                {UK2Node_Timeline::StaticClass(), TEXT("Timeline")},
                {UK2Node_PromotableOperator::StaticClass(), TEXT("PromotableOperator")},
            };
            return Types.FindRef(Node.GetClass());
        }

        const FMemberReference* MemberReference(const UEdGraphNode& Node)
        {
            if (const auto* Call = Cast<UK2Node_CallFunction>(&Node)) return &Call->FunctionReference;
            if (const auto* Delegate = Cast<UK2Node_BaseMCDelegate>(&Node)) return &Delegate->DelegateReference;
            if (const auto* Variable = Cast<UK2Node_Variable>(&Node)) return &Variable->VariableReference;
            if (const auto* Event = Cast<UK2Node_Event>(&Node))
                if (!Event->IsA<UK2Node_CustomEvent>()) return &Event->EventReference;
            return nullptr;
        }

        bool SimplePinType(const FString& Name, FEdGraphPinType& Type)
        {
            if (Name == TEXT("BS.int32")) Type.PinCategory = K2::PC_Int;
            else if (Name == TEXT("boolean")) Type.PinCategory = K2::PC_Boolean;
            else if (Name == TEXT("string")) Type.PinCategory = K2::PC_String;
            else if (Name == TEXT("BS.Name")) Type.PinCategory = K2::PC_Name;
            else if (Name == TEXT("BS.float") || Name == TEXT("number"))
            {
                Type.PinCategory = K2::PC_Real;
                Type.PinSubCategory = Name == TEXT("BS.float") ? K2::PC_Float : K2::PC_Double;
            }
            else return false;
            return true;
        }

        FString SimplePinName(const FEdGraphPinType& Type)
        {
            for (const TCHAR* Name : {TEXT("BS.int32"), TEXT("boolean"), TEXT("string"), TEXT("BS.Name"), TEXT("BS.float"), TEXT("number")})
            {
                FEdGraphPinType Candidate;
                if (SimplePinType(Name, Candidate) && Candidate == Type) return Name;
            }
            return {};
        }

        FString FunctionPinName(FEdGraphPinType Type)
        {
            return ScriptGraphPinName(Type);
        }

        bool DescribeIdentity(const UEdGraphNode& Node, FJsonObject& Data)
        {
            const FString Type = NodeType(Node);
            if (Type.IsEmpty()) return false;
            Data.SetStringField(TEXT("type"), Type);
            if (const auto* Sequence = Cast<UK2Node_ExecutionSequence>(&Node))
            {
                int32 Outputs = 0;
                for (const auto* Pin : Sequence->Pins) if (Pin && Pin->Direction == EGPD_Output) ++Outputs;
                if (Outputs != 2) Data.SetNumberField(TEXT("outputs"), Outputs);
            }
            if (const auto* Switch = Cast<UK2Node_Switch>(&Node))
            {
                auto Options = MakeShared<FJsonObject>();
                Options->SetBoolField(TEXT("default"), Switch->bHasDefaultPin);
                if (const auto* Enum = Cast<UK2Node_SwitchEnum>(Switch))
                {
                    if (!Enum->GetEnum()) return false;
                    Options->SetStringField(TEXT("enum"), Enum->GetEnum()->GetPathName());
                }
                else
                {
                    FValues Cases;
                    for (const auto* Pin : Switch->Pins)
                        if (Pin && Pin->Direction == EGPD_Output && Pin != Switch->GetDefaultPin())
                            Cases.Add(MakeShared<FJsonValueString>(Pin->PinName.ToString()));
                    Options->SetArrayField(TEXT("cases"), MoveTemp(Cases));
                    if (const auto* Integer = Cast<UK2Node_SwitchInteger>(Switch)) Options->SetNumberField(TEXT("start"), Integer->StartIndex);
                    if (const auto* String = Cast<UK2Node_SwitchString>(Switch)) Options->SetBoolField(TEXT("caseSensitive"), String->bIsCaseSensitive);
                }
                Data.SetObjectField(TEXT("switch"), Options);
            }
            if (const auto* Select = Cast<UK2Node_Select>(&Node))
            {
                const auto* Index = Select->GetIndexPin();
                const auto* Result = Select->GetReturnValuePin();
                if (!Index || !Result) return false;
                const FString IndexType = ScriptGraphPinName(Index->PinType);
                const FString ResultType = ScriptGraphPinName(Result->PinType);
                const auto* Enum = Select->GetEnum();
                if ((!Enum && IndexType != TEXT("BS.int32") && IndexType != TEXT("boolean")) || IndexType.IsEmpty() || ResultType.IsEmpty()) return false;
                TArray<UEdGraphPin*> Pins;
                Select->GetOptionPins(Pins);
                auto Options = MakeShared<FJsonObject>();
                Options->SetStringField(TEXT("index"),IndexType);
                Options->SetStringField(TEXT("result"),ResultType);
                Options->SetNumberField(TEXT("options"),Pins.Num());
                if (Enum) Options->SetStringField(TEXT("enum"),Enum->GetPathName());
                Data.SetObjectField(TEXT("select"),Options);
            }
            if (Type == TEXT("Tunnel"))
            {
                const auto& Tunnel = *CastChecked<UK2Node_Tunnel>(&Node);
                if (Tunnel.bCanHaveInputs == Tunnel.bCanHaveOutputs) return false;
                if (const auto* Composite = Cast<UK2Node_Composite>(Node.GetGraph()->GetOuter()))
                {
                    if (Tunnel.bCanHaveOutputs ? Tunnel.OutputSourceNode != Composite || Tunnel.InputSinkNode :
                        Tunnel.InputSinkNode != Composite || Tunnel.OutputSourceNode) return false;
                }
                else if (Tunnel.OutputSourceNode || Tunnel.InputSinkNode) return false;
                Data.SetStringField(TEXT("direction"),Tunnel.bCanHaveOutputs ? TEXT("out") : TEXT("in"));
                auto Pins = MakeShared<FJsonObject>();
                for (const auto& Pin : Tunnel.UserDefinedPins)
                {
                    if (!Pin || Pin->DesiredPinDirection != (Tunnel.bCanHaveOutputs ? EGPD_Output : EGPD_Input) || !Pin->PinDefaultValue.IsEmpty()) return false;
                    const FString PinType = Pin->PinType.PinCategory == K2::PC_Exec ? FString(TEXT("exec")) : SimplePinName(Pin->PinType);
                    if (PinType.IsEmpty() || Pins->HasField(Pin->PinName.ToString())) return false;
                    auto Spec = MakeShared<FJsonObject>();
                    Spec->SetStringField(TEXT("type"),PinType);
                    Spec->SetStringField(TEXT("direction"),Tunnel.bCanHaveOutputs ? TEXT("out") : TEXT("in"));
                    Pins->SetObjectField(Pin->PinName.ToString(),Spec);
                }
                if (!Pins->Values.IsEmpty()) Data.SetObjectField(TEXT("pins"),Pins);
            }
            if (const auto* Composite = Cast<UK2Node_Composite>(&Node))
            {
                const auto* BP = FBlueprintEditorUtils::FindBlueprintForGraph(Node.GetGraph());
                if (!BP || !Composite->BoundGraph || Composite->BoundGraph->GetOuter() != Composite) return false;
                auto Subgraph = MakeShared<FJsonObject>();
                Subgraph->SetStringField(TEXT("name"),Composite->BoundGraph->GetName());
                if (!CaptureStructuredGraph(*BP,*Composite->BoundGraph,*Subgraph)) return false;
                Data.SetObjectField(TEXT("subgraph"),Subgraph);
            }
            if (const auto* Macro = Cast<UK2Node_MacroInstance>(&Node))
            {
                const auto* Target = Macro->GetMacroGraph();
                const auto* BP = Macro->GetSourceBlueprint();
                if (!Target || !BP || !BP->MacroGraphs.Contains(Target)) return false;
                const auto* Host = FBlueprintEditorUtils::FindBlueprintForGraph(Node.GetGraph());
                const FString Path = Host == BP ? Target->GetName() : Target->GetPathName();
                Data.SetStringField(TEXT("macro"),Path);
                if (IsStandardArrayLoop(Path))
                    for (const auto* Pin : Node.Pins)
                        if (Pin && Pin->Direction == EGPD_Input && Pin->PinName == TEXT("Array") && Pin->PinType.PinCategory != K2::PC_Wildcard)
                        {
                            const FString ArrayType = ScriptGraphPinName(Pin->PinType);
                            if (ArrayType.IsEmpty()) return false;
                            Data.SetStringField(TEXT("arrayType"),ArrayType);
                        }
            }
            if (const auto* TimelineNode = Cast<UK2Node_Timeline>(&Node))
            {
                const auto* BP = FBlueprintEditorUtils::FindBlueprintForGraph(Node.GetGraph());
                const auto* Timeline = BP ? BP->FindTimelineTemplateByVariableName(TimelineNode->TimelineName) : nullptr;
                const auto Source = Timeline ? DescribeTimeline(*Timeline) : nullptr;
                if (!Source) return false;
                Data.SetStringField(TEXT("member"),TimelineNode->TimelineName.ToString());
                Data.SetObjectField(TEXT("timeline"),Source);
            }
            if (const auto* Event = Cast<UK2Node_CustomEvent>(&Node))
            {
                if (Event->CustomFunctionName.IsNone()) return false;
                Data.SetStringField(TEXT("member"), Event->CustomFunctionName.ToString());
                if (!Event->UserDefinedPins.IsEmpty())
                {
                    auto Pins = MakeShared<FJsonObject>();
                    for (const auto& Pin : Event->UserDefinedPins)
                    {
                        if (!Pin || Pin->DesiredPinDirection != EGPD_Output || !Pin->PinDefaultValue.IsEmpty()) return false;
                        const FString PinType = SimplePinName(Pin->PinType);
                        if (PinType.IsEmpty() || Pins->HasField(Pin->PinName.ToString())) return false;
                        auto Spec = MakeShared<FJsonObject>();
                        Spec->SetStringField(TEXT("direction"), TEXT("out"));
                        Spec->SetStringField(TEXT("type"), PinType);
                        Pins->SetObjectField(Pin->PinName.ToString(), Spec);
                    }
                    Data.SetObjectField(TEXT("pins"), Pins);
                }
            }
            else if (const auto* ComponentEvent = Cast<UK2Node_ComponentBoundEvent>(&Node))
            {
                if (ComponentEvent->ComponentPropertyName.IsNone() || ComponentEvent->DelegatePropertyName.IsNone() || !ComponentEvent->DelegateOwnerClass) return false;
                Data.SetStringField(TEXT("member"),ComponentEvent->DelegatePropertyName.ToString());
                Data.SetStringField(TEXT("component"),ComponentEvent->ComponentPropertyName.ToString());
                Data.SetStringField(TEXT("owner"),ClassName(ComponentEvent->DelegateOwnerClass->GetAuthoritativeClass()));
            }
            else if (const auto* Action = Cast<UK2Node_InputAction>(&Node))
            {
                if (Action->InputActionName.IsNone()) return false;
                Data.SetStringField(TEXT("member"),Action->InputActionName.ToString());
                auto Input = MakeShared<FJsonObject>();
                Input->SetBoolField(TEXT("consume"),Action->bConsumeInput);
                Input->SetBoolField(TEXT("paused"),Action->bExecuteWhenPaused);
                Input->SetBoolField(TEXT("overrideParent"),Action->bOverrideParentBinding);
                Data.SetObjectField(TEXT("input"),Input);
            }
            else if (const auto* Key = Cast<UK2Node_InputKey>(&Node))
            {
                if (!Key->InputKey.IsValid()) return false;
                Data.SetStringField(TEXT("member"),Key->InputKey.GetFName().ToString());
                auto Input = MakeShared<FJsonObject>();
                Input->SetBoolField(TEXT("consume"),Key->bConsumeInput);
                Input->SetBoolField(TEXT("paused"),Key->bExecuteWhenPaused);
                Input->SetBoolField(TEXT("overrideParent"),Key->bOverrideParentBinding);
                if (Key->bControl) Input->SetBoolField(TEXT("control"),true);
                if (Key->bAlt) Input->SetBoolField(TEXT("alt"),true);
                if (Key->bShift) Input->SetBoolField(TEXT("shift"),true);
                if (Key->bCommand) Input->SetBoolField(TEXT("command"),true);
                Data.SetObjectField(TEXT("input"),Input);
            }
            else if (const FMemberReference* Reference = MemberReference(Node))
            {
                if (Reference->GetMemberName().IsNone()) return false;
                Data.SetStringField(TEXT("member"), Reference->GetMemberName().ToString());
                if (Reference->IsLocalScope())
                {
                    if (!Node.IsA<UK2Node_Variable>() || Reference->GetMemberScopeName() != Node.GetGraph()->GetName()) return false;
                    Data.SetBoolField(TEXT("local"),true);
                }
                else if (!Reference->IsSelfContext())
                {
                    UClass* Owner = Reference->GetMemberParentClass();
                    if (!Owner) return false;
                    Data.SetStringField(TEXT("owner"), ClassName(Owner->GetAuthoritativeClass()));
                }
            }
            if (const auto* Event = Cast<UK2Node_CustomEvent>(&Node))
            {
                constexpr uint32 NetworkFlags = FUNC_Net | FUNC_NetServer | FUNC_NetClient | FUNC_NetMulticast | FUNC_NetReliable;
                if (Event->FunctionFlags & NetworkFlags)
                {
                    const uint32 Target = Event->FunctionFlags & (FUNC_NetServer | FUNC_NetClient | FUNC_NetMulticast);
                    if (Target != FUNC_NetServer && Target != FUNC_NetClient && Target != FUNC_NetMulticast) return false;
                    auto Network = MakeShared<FJsonObject>();
                    Network->SetStringField(TEXT("target"),Target == FUNC_NetServer ? TEXT("server") : Target == FUNC_NetClient ? TEXT("client") : TEXT("multicast"));
                    if (Event->FunctionFlags & FUNC_NetReliable) Network->SetBoolField(TEXT("reliable"),true);
                    Data.SetObjectField(TEXT("network"),Network);
                }
            }
            return true;
        }

        FString SuggestedKey(const UEdGraphNode& Node)
        {
            FString Type = NodeType(Node);
            if (Type == TEXT("FunctionEntry")) return TEXT("Entry");
            if (Type == TEXT("FunctionResult")) return TEXT("Return");
            if (const auto* Event = Cast<UK2Node_CustomEvent>(&Node)) return Event->CustomFunctionName.ToString();
            if (const FMemberReference* Ref = MemberReference(Node))
            {
                FString Member = Ref->GetMemberName().ToString();
                if (!Member.IsEmpty()) Member[0] = FChar::ToUpper(Member[0]);
                if (Type == TEXT("Event"))
                {
                    Member.RemoveFromStart(TEXT("Receive"));
                    return Member;
                }
                if (Type == TEXT("VariableGet")) return TEXT("Read") + Member;
                if (Type == TEXT("VariableSet")) return TEXT("Write") + Member;
                if (Type == TEXT("CallParentFunction")) return TEXT("Parent") + Member;
                if (Type == TEXT("CallFunction")) return TEXT("Call") + Member;
            }
            return Type.IsEmpty() ? Node.GetName() : Type;
        }

        FNodes NodeKeys(const UEdGraph& Graph)
        {
            TArray<UEdGraphNode*> Ordered = Graph.Nodes;
            Ordered.RemoveAll([](const UEdGraphNode* Node) { return !Node || Node->IsA<UEdGraphNode_Comment>(); });
            Ordered.Sort([](const UEdGraphNode& A, const UEdGraphNode& B) { return A.GetName() < B.GetName(); });
            FNodes Result;
            for (UEdGraphNode* Node : Ordered)
            {
                const FString Key = Graph.GetOutermost()->GetMetaData().GetValue(Node, KeyMetadata);
                if (!Key.IsEmpty() && !Key.Contains(TEXT(".")) && !Result.Contains(Key)) Result.Add(Key, Node);
            }
            for (UEdGraphNode* Node : Ordered)
            {
                if (Result.FindKey(Node)) continue;
                const FString Base = SuggestedKey(*Node).Replace(TEXT("."), TEXT("_"));
                FString Key = Base;
                for (int32 Index = 2; Result.Contains(Key); ++Index) Key = Base + FString::FromInt(Index);
                Result.Add(Key, Node);
            }
            return Result;
        }

        bool SignatureSupported(const UK2Node_FunctionTerminator& Node)
        {
            if (Node.FunctionReference.GetMemberName() != Node.GetGraph()->GetFName()) return false;
            if (const auto* Entry = Cast<UK2Node_FunctionEntry>(&Node))
            {
                if (!Entry->CustomGeneratedFunctionName.IsNone() || !Entry->bEnforceConstCorrectness)
                    return false;
                for (const auto& Local : Entry->LocalVariables)
                    if (SimplePinName(Local.VarType).IsEmpty() || Local.PropertyFlags != (CPF_Edit | CPF_BlueprintVisible) || !Local.MetaDataArray.IsEmpty() ||
                        Local.Category.ToString() != K2::VR_DefaultCategory.ToString()) return false;
                const auto& Metadata = Entry->MetaData;
                const auto& Default = GetDefault<UK2Node_FunctionEntry>()->MetaData;
                if ((Node.FunctionReference.GetMemberParentClass() && !Metadata.ToolTip.IsEmpty()) || !Metadata.Keywords.IsEmpty() || !Metadata.CompactNodeTitle.IsEmpty() ||
                    Metadata.InstanceTitleColor != Default.InstanceTitleColor || !Metadata.DeprecationMessage.IsEmpty() ||
                    Metadata.bIsDeprecated || Metadata.bCallInEditor || Metadata.bThreadSafe || Metadata.bIsUnsafeDuringActorConstruction ||
                    !Metadata.GetMetaDataMap().IsEmpty()) return false;
                const UClass* Owner = Entry->FunctionReference.GetMemberParentClass();
                const UFunction* Signature = Owner ? Owner->FindFunctionByName(Node.GetGraph()->GetFName()) : nullptr;
                constexpr uint32 Supported = FUNC_BlueprintCallable | FUNC_BlueprintEvent | FUNC_Public | FUNC_Private | FUNC_Protected | FUNC_Const | FUNC_BlueprintPure;
                if (Signature)
                {
                    const uint32 Flags = Signature->FunctionFlags & (FUNC_Const | FUNC_Static | FUNC_BlueprintPure);
                    if (Entry->GetExtraFlags() != Flags && Entry->GetExtraFlags() != 0) return false;
                }
                else if (Entry->GetExtraFlags() & ~Supported) return false;
            }
            for (const auto& Pin : Node.UserDefinedPins)
                if (!Pin || FunctionPinName(Pin->PinType).IsEmpty()) return false;
            return true;
        }

        bool AddCustomPins(UK2Node_EditablePinBase& Node, const FJsonObject& Data, EEdGraphPinDirection Direction = EGPD_Output, bool bExec = false)
        {
            const FJsonObject* Pins = ObjectField(Data, TEXT("pins"));
            if (!Pins) return !Data.HasField(TEXT("pins"));
            for (const auto& Pair : Pins->Values)
            {
                FEdGraphPinType Type;
                const auto* Spec = Pair.Value->Type == EJson::Object ? Pair.Value->AsObject().Get() : nullptr;
                if (!Spec || !HasOnlyFields(*Spec, {TEXT("direction"), TEXT("type")}) ||
                    StringField(*Spec, TEXT("direction")) != (Direction == EGPD_Output ? TEXT("out") : TEXT("in")) ||
                    Pair.Key.IsEmpty() || Pair.Key.Len() >= NAME_SIZE || Node.FindPin(*Pair.Key)) return false;
                const FString Name = StringField(*Spec,TEXT("type"));
                if (bExec && Name == TEXT("exec")) Type.PinCategory = K2::PC_Exec;
                else if (!SimplePinType(Name,Type)) return false;
                if (!Node.CreateUserDefinedPin(*Pair.Key, Type, Direction, false)) return false;
            }
            return true;
        }

        // Give a call to a newly declared custom event the intended signature during graph preflight.
        UFunction* EventSignature(const UBlueprint& BP, const FJsonObject& Data, const K2* Schema)
        {
            UClass* Owner = SelfClass(BP);
            auto* Signature = NewObject<UFunction>(Owner, NAME_None, RF_Transient);
            Signature->FunctionFlags = FUNC_BlueprintCallable | FUNC_BlueprintEvent | FUNC_Public;
            const FJsonObject* Pins = ObjectField(Data, TEXT("pins"));
            FCompilerResultsLog Log;
            if (Pins)
            {
                TArray<FString> Names;
                for (const auto& Pair : Pins->Values) Names.Add(FString(*Pair.Key));
                for (int32 Index = Names.Num() - 1; Index >= 0; --Index)
                {
                    const FString& Name = Names[Index];
                    const auto* Spec = ObjectField(*Pins, *Name);
                    FEdGraphPinType Type;
                    if (!Spec || !SimplePinType(StringField(*Spec, TEXT("type")), Type)) return nullptr;
                    FProperty* Property = FKismetCompilerUtilities::CreatePropertyOnScope(Signature, *Name, Type, Owner, CPF_Parm, Schema, Log);
                    if (!Property) return nullptr;
                    Signature->AddCppProperty(Property);
                }
            }
            Signature->Bind();
            Signature->StaticLink();
            return Signature;
        }

        UEdGraphNode* BuildNode(const UBlueprint& BP, UEdGraph& Graph, const FJsonObject& Data,
            const FEvents& Events, const UEdGraphNode* Existing = nullptr, const FMacroNodes* Macros = nullptr,
            TMap<UEdGraphNode*,FString>* NestedKeys = nullptr)
        {
            const FString Type = StringField(Data, TEXT("type"));
            const FString Member = StringField(Data, TEXT("member"));
            const FString OwnerName = StringField(Data, TEXT("owner"));
            UClass* Owner = OwnerName.IsEmpty() ? SelfClass(BP) : ResolveClass(OwnerName);
            if (!Owner || (Data.HasField(TEXT("owner")) && OwnerName.IsEmpty())) return nullptr;
            const bool bParentCall = Type == TEXT("CallParentFunction");
            if (Type == TEXT("FunctionEntry") || Type == TEXT("FunctionResult"))
            {
                if (!Member.IsEmpty() || !OwnerName.IsEmpty() || Data.HasField(TEXT("pins"))) return nullptr;
                const UClass* Class = Type == TEXT("FunctionEntry") ? UK2Node_FunctionEntry::StaticClass() : UK2Node_FunctionResult::StaticClass();
                const UK2Node_FunctionTerminator* Template = Cast<UK2Node_FunctionTerminator>(Existing);
                if (!Template || Template->GetClass() != Class)
                    for (UEdGraphNode* Node : Graph.Nodes)
                        if (Node && Node->GetClass() == Class)
                        {
                            Template = CastChecked<UK2Node_FunctionTerminator>(Node);
                            break;
                        }
                if (!Template && Type == TEXT("FunctionResult"))
                {
                    // UE omits the default result node when a function has no outputs.
                    auto* Result = NewObject<UK2Node_FunctionResult>(&Graph, NAME_None, RF_Transient);
                    for (const UEdGraphNode* Candidate : Graph.Nodes)
                        if (const auto* Entry = Cast<UK2Node_FunctionEntry>(Candidate))
                        {
                            Result->FunctionReference = Entry->FunctionReference;
                            break;
                        }
                    Result->AllocateDefaultPins();
                    return Result;
                }
                if (!Template || !SignatureSupported(*Template)) return nullptr;
                auto* Node = NewObject<UK2Node_FunctionTerminator>(&Graph, Template->GetClass(), NAME_None, RF_Transient, const_cast<UK2Node_FunctionTerminator*>(Template));
                Node->UserDefinedPins.Reset();
                for (const auto& Pin : Template->UserDefinedPins)
                {
                    auto Copy = MakeShared<FUserPinInfo>(*Pin);
                    if (Node->IsA<UK2Node_FunctionResult>()) Copy->PinDefaultValue.Reset();
                    Node->UserDefinedPins.Add(MoveTemp(Copy));
                }
                const auto* Default = Node->GetClass()->GetDefaultObject<UEdGraphNode>();
                Node->bCommentBubblePinned = Default->bCommentBubblePinned;
                Node->bCommentBubbleVisible = Default->bCommentBubbleVisible;
                Node->AdvancedPinDisplay = Default->AdvancedPinDisplay;
                Node->AllocateDefaultPins();
                return Node;
            }
            if (Type == TEXT("CustomEvent"))
            {
                if (Member.IsEmpty() || !OwnerName.IsEmpty()) return nullptr;
                auto* Node = NewObject<UK2Node_CustomEvent>(&Graph, NAME_None, RF_Transient);
                Node->CustomFunctionName = *Member;
                if (Data.HasField(TEXT("network")))
                {
                    const auto* Network = ObjectField(Data,TEXT("network"));
                    if (!Network || !HasOnlyFields(*Network,{TEXT("target"),TEXT("reliable")})) return nullptr;
                    const FString Target = StringField(*Network,TEXT("target"));
                    uint32 Flags = Target == TEXT("server") ? FUNC_NetServer : Target == TEXT("client") ? FUNC_NetClient :
                        Target == TEXT("multicast") ? FUNC_NetMulticast : 0;
                    if (!Flags) return nullptr;
                    bool bReliable = false;
                    if (Network->HasField(TEXT("reliable")) && !Network->TryGetBoolField(TEXT("reliable"),bReliable)) return nullptr;
                    Node->FunctionFlags |= Flags | FUNC_Net | (bReliable ? FUNC_NetReliable : 0);
                }
                Node->CreateNewGuid();
                Node->AllocateDefaultPins();
                return AddCustomPins(*Node, Data) ? Node : nullptr;
            }
            if (Type == TEXT("ComponentEvent"))
            {
                const auto* Component = FindFProperty<FObjectProperty>(SelfClass(BP),*StringField(Data,TEXT("component")));
                const auto* Delegate = FindFProperty<FMulticastDelegateProperty>(Owner,*Member);
                if (OwnerName.IsEmpty() || !Component || !Delegate || !Component->PropertyClass->IsChildOf(Owner) ||
                    !Delegate->HasAnyPropertyFlags(CPF_BlueprintAssignable)) return nullptr;
                auto* Node = NewObject<UK2Node_ComponentBoundEvent>(&Graph,NAME_None,RF_Transient);
                Node->InitializeComponentBoundEventParams(Component,Delegate);
                Node->AllocateDefaultPins();
                return Node;
            }
            if (Type == TEXT("InputAction"))
            {
                const auto* Input = ObjectField(Data,TEXT("input"));
                bool bConsume, bPaused, bOverride;
                if (Member.IsEmpty() || !OwnerName.IsEmpty() || !Input || !HasOnlyFields(*Input,{TEXT("consume"),TEXT("paused"),TEXT("overrideParent")}) ||
                    !Input->TryGetBoolField(TEXT("consume"),bConsume) || !Input->TryGetBoolField(TEXT("paused"),bPaused) ||
                    !Input->TryGetBoolField(TEXT("overrideParent"),bOverride)) return nullptr;
                auto* Node = NewObject<UK2Node_InputAction>(&Graph,NAME_None,RF_Transient);
                Node->InputActionName = *Member;
                Node->bConsumeInput = bConsume;
                Node->bExecuteWhenPaused = bPaused;
                Node->bOverrideParentBinding = bOverride;
                Node->AllocateDefaultPins();
                return Node;
            }
            if (Type == TEXT("InputKey"))
            {
                const auto* Input = ObjectField(Data,TEXT("input"));
                bool bConsume, bPaused, bOverride;
                FKey Key(*Member);
                if (!Key.IsValid() || !OwnerName.IsEmpty() || !Input || !HasOnlyFields(*Input,{TEXT("consume"),TEXT("paused"),TEXT("overrideParent"),
                    TEXT("control"),TEXT("alt"),TEXT("shift"),TEXT("command")}) || !Input->TryGetBoolField(TEXT("consume"),bConsume) ||
                    !Input->TryGetBoolField(TEXT("paused"),bPaused) || !Input->TryGetBoolField(TEXT("overrideParent"),bOverride)) return nullptr;
                bool bControl = false, bAlt = false, bShift = false, bCommand = false;
                if ((Input->HasField(TEXT("control")) && !Input->TryGetBoolField(TEXT("control"),bControl)) ||
                    (Input->HasField(TEXT("alt")) && !Input->TryGetBoolField(TEXT("alt"),bAlt)) ||
                    (Input->HasField(TEXT("shift")) && !Input->TryGetBoolField(TEXT("shift"),bShift)) ||
                    (Input->HasField(TEXT("command")) && !Input->TryGetBoolField(TEXT("command"),bCommand))) return nullptr;
                auto* Node = NewObject<UK2Node_InputKey>(&Graph,NAME_None,RF_Transient);
                Node->InputKey = Key;
                Node->bConsumeInput = bConsume;
                Node->bExecuteWhenPaused = bPaused;
                Node->bOverrideParentBinding = bOverride;
                Node->bControl = bControl;
                Node->bAlt = bAlt;
                Node->bShift = bShift;
                Node->bCommand = bCommand;
                Node->AllocateDefaultPins();
                return Node;
            }
            if (Type == TEXT("Tunnel"))
            {
                const FString Direction = StringField(Data,TEXT("direction"));
                if (Direction != TEXT("in") && Direction != TEXT("out")) return nullptr;
                auto* Node = NewObject<UK2Node_Tunnel>(&Graph,NAME_None,RF_Transient);
                Node->bCanHaveInputs = Direction == TEXT("in");
                Node->bCanHaveOutputs = Direction == TEXT("out");
                Node->AllocateDefaultPins();
                if (!AddCustomPins(*Node,Data,Node->bCanHaveOutputs ? EGPD_Output : EGPD_Input,true)) return nullptr;
                if (auto* Composite = Cast<UK2Node_Composite>(Graph.GetOuter()))
                {
                    if (Node->bCanHaveInputs) Node->InputSinkNode = Composite;
                    else Node->OutputSourceNode = Composite;
                }
                return Node;
            }
            if (Type == TEXT("Composite"))
            {
                const auto* Spec = ObjectField(Data,TEXT("subgraph"));
                if (!Spec || !HasOnlyFields(*Spec,{TEXT("name"),TEXT("nodes"),TEXT("links")})) return nullptr;
                const FString Name = StringField(*Spec,TEXT("name"));
                if (Name.IsEmpty() || Name.Len() >= NAME_SIZE) return nullptr;
                auto* Node = NewObject<UK2Node_Composite>(&Graph,NAME_None,RF_Transient);
                const auto* Template = Cast<UK2Node_Composite>(Existing);
                Node->BoundGraph = NewObject<UEdGraph>(Node,*Name,RF_Transactional);
                Node->BoundGraph->Schema = Graph.Schema;
                if (Template && Template->BoundGraph) Node->BoundGraph->GraphGuid = Template->BoundGraph->GraphGuid;
                else Node->BoundGraph->GraphGuid = FGuid::NewGuid();
                auto DataCopy = MakeShared<FJsonObject>(*Spec);
                DataCopy->SetStringField(TEXT("kind"),TEXT("subgraph"));
                TArray<FStructuredGraphEdit> Inner;
                auto& Edit = Inner.AddDefaulted_GetRef();
                Edit.Graph = Node->BoundGraph;
                Edit.Data = DataCopy;
                Edit.BaselineGraph = Template ? Template->BoundGraph.Get() : nullptr;
                FText Problem;
                if (!PrepareStructuredGraphs(BP,Inner,true,Problem)) return nullptr;
                InstallStructuredGraph(Edit);
                if (NestedKeys)
                {
                    NestedKeys->Append(Edit.NestedKeys);
                    for (const auto& Pair : Edit.Prepared) NestedKeys->Add(Pair.Value,Pair.Key);
                }
                for (const auto& Pair : Edit.Prepared)
                    if (auto* Tunnel = Cast<UK2Node_Tunnel>(Pair.Value); Tunnel && !Tunnel->IsA<UK2Node_Composite>() && !Tunnel->IsA<UK2Node_MacroInstance>())
                    {
                        if (Tunnel->bCanHaveOutputs) Node->InputSinkNode = Tunnel;
                        else Node->OutputSourceNode = Tunnel;
                    }
                if (!Node->InputSinkNode || !Node->OutputSourceNode) return nullptr;
                Node->AllocateDefaultPins();
                return Node;
            }
            if (Type == TEXT("MacroInstance"))
            {
                const FString Path = StringField(Data,TEXT("macro"));
                UEdGraph* Target = nullptr;
                if (Path.StartsWith(TEXT("/")))
                {
                    FString Asset, Name;
                    if (!Path.Split(TEXT(":"),&Asset,&Name)) return nullptr;
                    const auto* Library = LoadObject<UBlueprint>(nullptr,*Asset);
                    if (!Library || Library->BlueprintType != BPTYPE_MacroLibrary) return nullptr;
                    for (UEdGraph* Candidate : Library->MacroGraphs)
                        if (Candidate && Candidate->GetPathName() == Path) Target = Candidate;
                }
                else
                    for (UEdGraph* Candidate : BP.MacroGraphs)
                        if (Candidate && Candidate->GetName() == Path) Target = Candidate;
                if (!Target || Target == &Graph) return nullptr;
                auto* Node = NewObject<UK2Node_MacroInstance>(&Graph,NAME_None,RF_Transient);
                Node->SetMacroGraph(Target);
                if (const auto* NewNodes = Macros ? Macros->Find(Target) : nullptr)
                {
                    TGuardValue Guard(Target->Nodes,*NewNodes);
                    Node->AllocateDefaultPins();
                }
                else Node->AllocateDefaultPins();
                if (Data.HasField(TEXT("arrayType")))
                {
                    FEdGraphPinType Array;
                    if (!IsStandardArrayLoop(Path) || !ScriptGraphPinType(StringField(Data,TEXT("arrayType")),Array) ||
                        Array.ContainerType != EPinContainerType::Array) return nullptr;
                    for (auto* Pin : Node->Pins)
                        if (Pin && Pin->PinType.PinCategory == K2::PC_Wildcard)
                        {
                            Pin->PinType.PinCategory = Array.PinCategory;
                            Pin->PinType.PinSubCategory = Array.PinSubCategory;
                            Pin->PinType.PinSubCategoryObject = Array.PinSubCategoryObject;
                            // UE reconstructs wildcard outputs without an input default on reload.
                        }
                    if (const auto* Macro = Cast<UK2Node_MacroInstance>(Existing)) Node->ResolvedWildcardType = Macro->ResolvedWildcardType;
                    else Node->ResolvedWildcardType = Array;
                }
                return Node;
            }
            if (Type == TEXT("Timeline"))
            {
                const auto* Timeline = BP.FindTimelineTemplateByVariableName(*Member);
                const auto Description = Timeline ? DescribeTimeline(*Timeline) : nullptr;
                const auto* Source = ObjectField(Data,TEXT("timeline"));
                if (!Source || !Description || !FJsonValue::CompareEqual(FJsonValueObject(Description),FJsonValueObject(MakeShared<FJsonObject>(*Source)))) return nullptr;
                auto* Node = NewObject<UK2Node_Timeline>(&Graph,NAME_None,RF_Transient);
                Node->TimelineName = *Member;
                Node->TimelineGuid = Timeline->TimelineGuid;
                Node->AllocateDefaultPins();
                return Node;
            }
            if (Data.HasField(TEXT("pins"))) return nullptr;
            if (Type == TEXT("Event"))
            {
                const UFunction* Function = Owner->FindFunctionByName(*Member);
                if (OwnerName.IsEmpty() || !Function || !K2::FunctionCanBePlacedAsEvent(Function) ||
                    (!BP.ParentClass->IsChildOf(Owner) && !SelfClass(BP)->ImplementsInterface(Owner))) return nullptr;
                auto* Node = NewObject<UK2Node_Event>(&Graph, NAME_None, RF_Transient);
                Node->EventReference.SetExternalMember(*Member, Owner);
                Node->bOverrideFunction = true;
                Node->AllocateDefaultPins();
                return Node;
            }
            if (Type == TEXT("PromotableOperator"))
            {
                static const TSet<FString> Supported = {TEXT("Add_IntInt"),TEXT("Subtract_IntInt"),TEXT("Multiply_IntInt"),
                    TEXT("Divide_IntInt"),TEXT("Greater_IntInt"),TEXT("GreaterEqual_IntInt"),TEXT("Less_IntInt"),TEXT("LessEqual_IntInt"),
                    TEXT("EqualEqual_IntInt"),TEXT("NotEqual_IntInt")};
                if (OwnerName != TEXT("UE.KismetMathLibrary") || !Supported.Contains(Member)) return nullptr;
                UFunction* Function = Owner->FindFunctionByName(*Member);
                if (!Function) return nullptr;
                UK2Node_CallFunction* Node = NewObject<UK2Node_PromotableOperator>(&Graph, NAME_None, RF_Transient);
                Node->SetFromFunction(Function);
                Node->AllocateDefaultPins();
                const auto* Schema = CastChecked<K2>(Graph.GetSchema());
                for (UEdGraphPin* Pin : Node->Pins)
                {
                    const FProperty* Parameter = FindFProperty<FProperty>(Function, Pin->PinName);
                    if (!Parameter || !Schema->ConvertPropertyToPinType(Parameter, Pin->PinType)) return nullptr;
                }
                if (const auto* Result = Function->GetReturnProperty(); Result && Result->IsA<FBoolProperty>())
                {
                    // UE adds a hidden, unused tolerance pin when the comparison is resolved.
                    auto* Tolerance = Node->CreatePin(EGPD_Input, FEdGraphPinType(), TEXT("ErrorTolerance"));
                    Tolerance->bHidden = true;
                }
                return Node;
            }
            if (Type == TEXT("CallFunction") || bParentCall)
            {
                if (Member.IsEmpty() || (bParentCall && OwnerName.IsEmpty())) return nullptr;
                UFunction* Function = Owner->FindFunctionByName(*Member);
                const FJsonObject* Declared = OwnerName.IsEmpty() ? Events.FindRef(*Member) : nullptr;
                if (Declared) Function = EventSignature(BP, *Declared, CastChecked<K2>(Graph.GetSchema()));
                if (!Function || (bParentCall && !BP.ParentClass->IsChildOf(Owner))) return nullptr;
                UK2Node_CallFunction* Node = bParentCall ? static_cast<UK2Node_CallFunction*>(NewObject<UK2Node_CallParentFunction>(&Graph, NAME_None, RF_Transient)) :
                    NewObject<UK2Node_CallFunction>(&Graph, NAME_None, RF_Transient);
                Node->SetFromFunction(Function);
                const FGuid MemberGuid = Node->FunctionReference.GetMemberGuid();
                if (OwnerName.IsEmpty()) Node->FunctionReference.SetSelfMember(*Member, MemberGuid);
                else Node->FunctionReference.SetExternalMember(*Member, Owner, MemberGuid);
                if (Declared)
                {
                    if (!Node->CreatePinsForFunctionCall(Function)) return nullptr;
                }
                else Node->AllocateDefaultPins();
                return Node;
            }
            if (Type == TEXT("VariableGet") || Type == TEXT("VariableSet"))
            {
                UK2Node_Variable* Node = Type == TEXT("VariableGet") ? static_cast<UK2Node_Variable*>(NewObject<UK2Node_VariableGet>(&Graph, NAME_None, RF_Transient)) :
                    static_cast<UK2Node_Variable*>(NewObject<UK2Node_VariableSet>(&Graph, NAME_None, RF_Transient));
                if (Data.HasField(TEXT("local")))
                {
                    bool bLocal = false;
                    if (!Data.TryGetBoolField(TEXT("local"),bLocal) || !bLocal || !OwnerName.IsEmpty()) return nullptr;
                    const auto* Local = FBlueprintEditorUtils::FindLocalVariable(&BP,&Graph,*Member);
                    if (!Local) return nullptr;
                    Node->VariableReference.SetLocalMember(*Member,Graph.GetName(),Local->VarGuid);
                }
                else
                {
                    FProperty* Property = FindFProperty<FProperty>(Owner, *Member);
                    if (!Property) return nullptr;
                    Node->VariableReference.SetFromField<FProperty>(Property, OwnerName.IsEmpty(), Owner);
                }
                Node->AllocateDefaultPins();
                return Node;
            }
            if (Type == TEXT("CallDelegate") || Type == TEXT("AddDelegate") || Type == TEXT("RemoveDelegate") || Type == TEXT("ClearDelegate"))
            {
                const auto* Delegate = FindFProperty<FMulticastDelegateProperty>(Owner,*Member);
                if (!Delegate || !Delegate->HasAnyPropertyFlags(Type == TEXT("CallDelegate") ? CPF_BlueprintCallable : CPF_BlueprintAssignable)) return nullptr;
                UClass* NodeClass = Type == TEXT("CallDelegate") ? UK2Node_CallDelegate::StaticClass() :
                    Type == TEXT("AddDelegate") ? UK2Node_AddDelegate::StaticClass() :
                    Type == TEXT("RemoveDelegate") ? UK2Node_RemoveDelegate::StaticClass() : UK2Node_ClearDelegate::StaticClass();
                auto* Node = NewObject<UK2Node_BaseMCDelegate>(&Graph,NodeClass,NAME_None,RF_Transient);
                Node->SetFromProperty(Delegate,OwnerName.IsEmpty(),Owner);
                Node->AllocateDefaultPins();
                return Node;
            }
            if (Type == TEXT("IfThenElse") && Member.IsEmpty() && OwnerName.IsEmpty())
            {
                auto* Node = NewObject<UK2Node_IfThenElse>(&Graph, NAME_None, RF_Transient);
                Node->AllocateDefaultPins();
                return Node;
            }
            if (Type == TEXT("Sequence") && Member.IsEmpty() && OwnerName.IsEmpty())
            {
                int32 Outputs = 2;
                if (Data.HasField(TEXT("outputs")) && (!Data.TryGetNumberField(TEXT("outputs"),Outputs) || Outputs < 2 || Outputs > 128)) return nullptr;
                auto* Node = NewObject<UK2Node_ExecutionSequence>(&Graph,NAME_None,RF_Transient);
                Node->AllocateDefaultPins();
                for (int32 Index = 2; Index < Outputs; ++Index) Node->AddInputPin();
                return Node;
            }
            if (Type == TEXT("Select") && Member.IsEmpty() && OwnerName.IsEmpty())
            {
                const auto* Options = ObjectField(Data,TEXT("select"));
                FEdGraphPinType Index, Result;
                int32 Count = 0;
                if (!Options || !HasOnlyFields(*Options,{TEXT("index"),TEXT("result"),TEXT("options"),TEXT("enum")}) ||
                    !ScriptGraphPinType(StringField(*Options,TEXT("index")),Index) || !ScriptGraphPinType(StringField(*Options,TEXT("result")),Result) ||
                    !Options->TryGetNumberField(TEXT("options"),Count) || Count < 1 || Count > 128 || Index.IsContainer() || Result.IsContainer()) return nullptr;
                const auto* Enum = Cast<UEnum>(Index.PinSubCategoryObject.Get());
                if (Enum ? StringField(*Options,TEXT("enum")) != Enum->GetPathName() : Options->HasField(TEXT("enum")) || Count < 2 ||
                    (Index.PinCategory != K2::PC_Int && (Index.PinCategory != K2::PC_Boolean || Count != 2))) return nullptr;
                auto* Node = NewObject<UK2Node_Select>(&Graph,NAME_None,RF_Transient);
                if (Enum) Node->SetEnum(const_cast<UEnum*>(Enum));
                Node->AllocateDefaultPins();
                if (!Enum) for (int32 Option = 2; Option < Count; ++Option) Node->AddInputPin();
                auto* IndexPin = Node->GetIndexPin();
                IndexPin->PinType = Index;
                Node->PinTypeChanged(IndexPin);
                auto* ResultPin = Node->GetReturnValuePin();
                ResultPin->PinType = Result;
                Node->PinTypeChanged(ResultPin);
                Node->ReconstructNode();
                TArray<UEdGraphPin*> Pins;
                Node->GetOptionPins(Pins);
                if (Pins.Num() != Count) return nullptr;
                return Node;
            }
            if (const auto* Options = ObjectField(Data,TEXT("switch")))
            {
                bool bDefault;
                if (!Member.IsEmpty() || !OwnerName.IsEmpty() || !Options->TryGetBoolField(TEXT("default"),bDefault)) return nullptr;
                UK2Node_Switch* Node = nullptr;
                if (Type == TEXT("SwitchEnum"))
                {
                    auto* Enum = LoadObject<UEnum>(nullptr,*StringField(*Options,TEXT("enum")));
                    if (!Enum || !HasOnlyFields(*Options,{TEXT("default"),TEXT("enum")})) return nullptr;
                    auto* Switch = NewObject<UK2Node_SwitchEnum>(&Graph,NAME_None,RF_Transient);
                    Switch->SetEnum(Enum);
                    Node = Switch;
                }
                else
                {
                    const FValues* List = nullptr;
                    if (!Options->TryGetArrayField(TEXT("cases"),List)) return nullptr;
                    TArray<FName> Names;
                    for (const auto& Value : *List)
                    {
                        FString Name;
                        if (!Value->TryGetString(Name) || Name.IsEmpty() || Name.Len() >= NAME_SIZE || FName(*Name) == TEXT("Default") || Names.Contains(FName(*Name))) return nullptr;
                        Names.Add(FName(*Name));
                    }
                    if (Type == TEXT("SwitchInteger"))
                    {
                        int32 Start;
                        if (!Options->TryGetNumberField(TEXT("start"),Start) || !HasOnlyFields(*Options,{TEXT("default"),TEXT("start"),TEXT("cases")})) return nullptr;
                        auto* Switch = NewObject<UK2Node_SwitchInteger>(&Graph,NAME_None,RF_Transient);
                        Switch->StartIndex = Start;
                        Switch->bHasDefaultPin = bDefault;
                        Switch->AllocateDefaultPins();
                        for (int32 Index = 0; Index < Names.Num(); ++Index)
                        {
                            const int64 Number = static_cast<int64>(Start) + Index;
                            if (Number > MAX_int32 || Names[Index] != Switch->GetPinNameGivenIndex(static_cast<int32>(Number))) return nullptr;
                            Switch->CreatePin(EGPD_Output,K2::PC_Exec,Names[Index]);
                        }
                        return Switch;
                    }
                    if (Type == TEXT("SwitchName") && HasOnlyFields(*Options,{TEXT("default"),TEXT("cases")}))
                    {
                        auto* Switch = NewObject<UK2Node_SwitchName>(&Graph,NAME_None,RF_Transient);
                        Switch->PinNames = MoveTemp(Names);
                        Node = Switch;
                    }
                    if (Type == TEXT("SwitchString") && HasOnlyFields(*Options,{TEXT("default"),TEXT("cases"),TEXT("caseSensitive")}))
                    {
                        bool bCaseSensitive;
                        if (!Options->TryGetBoolField(TEXT("caseSensitive"),bCaseSensitive)) return nullptr;
                        auto* Switch = NewObject<UK2Node_SwitchString>(&Graph,NAME_None,RF_Transient);
                        Switch->PinNames = MoveTemp(Names);
                        Switch->bIsCaseSensitive = bCaseSensitive;
                        Node = Switch;
                    }
                }
                if (!Node) return nullptr;
                Node->bHasDefaultPin = bDefault;
                Node->AllocateDefaultPins();
                return Node;
            }
            return nullptr;
        }

        bool SamePinShape(const UEdGraphPin& A, const UEdGraphPin& B)
        {
            FEdGraphPinType TypeA = A.PinType;
            FEdGraphPinType TypeB = B.PinType;
            if (TypeA.PinCategory == K2::PC_Delegate && A.LinkedTo.IsEmpty() && B.LinkedTo.IsEmpty())
            {
                TypeA.PinSubCategoryMemberReference = {};
                TypeB.PinSubCategoryMemberReference = {};
            }
            return A.PinName == B.PinName && A.Direction == B.Direction && TypeA == TypeB &&
                A.bHidden == B.bHidden && A.bNotConnectable == B.bNotConnectable &&
                A.bDefaultValueIsReadOnly == B.bDefaultValueIsReadOnly && A.bDefaultValueIsIgnored == B.bDefaultValueIsIgnored &&
                A.bAdvancedView == B.bAdvancedView && A.bAllowFriendlyName == B.bAllowFriendlyName &&
                A.PinFriendlyName.EqualTo(B.PinFriendlyName) && !A.bOrphanedPin && !A.bDeprecated &&
                (A.ParentPin ? B.ParentPin && A.ParentPin->PinName == B.ParentPin->PinName : !B.ParentPin) &&
                A.SubPins.Num() == B.SubPins.Num() && !A.ReferencePassThroughConnection && !A.PersistentGuid.IsValid() && !A.IsSnapped() &&
                (A.AutogeneratedDefaultValue == B.AutogeneratedDefaultValue ||
                    (A.GetOwningNode()->IsA<UK2Node_PromotableOperator>() && !A.LinkedTo.IsEmpty()) ||
                    (A.GetOwningNode()->IsA<UK2Node_FunctionResult>() && A.Direction == EGPD_Input &&
                        A.PinType.PinCategory != K2::PC_Exec));
        }

        FString EffectiveResultDefault(const UEdGraphPin& Pin)
        {
            if (Pin.DefaultValue.IsEmpty() && Pin.Direction == EGPD_Input && Pin.GetOwningNode()->IsA<UK2Node_FunctionResult>())
            {
                if (Pin.PinType.PinCategory == K2::PC_Int) return TEXT("0");
                if (Pin.PinType.PinCategory == K2::PC_Boolean) return TEXT("false");
                if (Pin.PinType.PinCategory == K2::PC_Real) return TEXT("0.0");
            }
            return Pin.DefaultValue;
        }

        bool SameDefault(const UEdGraphPin& A, const UEdGraphPin& B)
        {
            const bool bLinkedOperatorPin = !A.LinkedTo.IsEmpty() && A.GetOwningNode()->IsA<UK2Node_PromotableOperator>() &&
                A.DefaultValue == A.AutogeneratedDefaultValue && B.DefaultValue == B.AutogeneratedDefaultValue;
            return (EffectiveResultDefault(A) == EffectiveResultDefault(B) || bLinkedOperatorPin) &&
                A.DefaultObject == B.DefaultObject && A.DefaultTextValue.IdenticalTo(B.DefaultTextValue);
        }

        UEdGraphPin* FindUniquePin(const UEdGraphNode& Node, const FString& Name, EEdGraphPinDirection Direction)
        {
            UEdGraphPin* Result = nullptr;
            for (UEdGraphPin* Pin : Node.Pins)
                if (Pin && Pin->Direction == Direction && Pin->PinName.ToString() == Name)
                {
                    if (Result) return nullptr;
                    Result = Pin;
                }
            return Result;
        }

        UEdGraphPin* FindUniquePin(const UEdGraphNode& Node, const FString& Name)
        {
            UEdGraphPin* Input = FindUniquePin(Node, Name, EGPD_Input);
            UEdGraphPin* Output = FindUniquePin(Node, Name, EGPD_Output);
            return Input && Output ? nullptr : Input ? Input : Output;
        }

        bool ApplySplitPins(UEdGraphNode& Node, const FJsonObject& Data)
        {
            const FValues* Names = nullptr;
            if (!Data.TryGetArrayField(TEXT("split"),Names)) return !Data.HasField(TEXT("split"));
            const auto* Schema = CastChecked<K2>(Node.GetGraph()->GetSchema());
            for (const auto& Name : *Names)
            {
                FString Value;
                if (!Name->TryGetString(Value)) return false;
                auto* Pin = FindUniquePin(Node,Value);
                if (!Pin || !Pin->SubPins.IsEmpty() || !Schema->CanSplitStructPin(*Pin)) return false;
                // Staging nodes are not in the graph's live node array.
                Schema->SplitPin(Pin,false);
                if (Pin->SubPins.IsEmpty()) return false;
            }
            return true;
        }

        bool SamePins(const UEdGraphNode& Node, const UEdGraphNode& Generated, bool Defaults)
        {
            if (Node.Pins.Num() != Generated.Pins.Num()) return false;
            // UE's reconstruction can interleave inputs and outputs differently (e.g. VariableSet).
            // Compare the displayed order independently on each side of the node.
            for (EEdGraphPinDirection Direction : {EGPD_Input, EGPD_Output})
            {
                TArray<const UEdGraphPin*> Original, Regenerated;
                for (const auto* Pin : Node.Pins) if (Pin && Pin->Direction == Direction) Original.Add(Pin);
                for (const auto* Pin : Generated.Pins) if (Pin && Pin->Direction == Direction) Regenerated.Add(Pin);
                if (Original.Num() != Regenerated.Num()) return false;
                for (int32 Index = 0; Index < Original.Num(); ++Index)
                {
                    const UEdGraphPin* A = Original[Index];
                    const UEdGraphPin* B = Regenerated[Index];
                    if (!SamePinShape(*A, *B) || (Defaults && !SameDefault(*A, *B)))
                    {
                        if (!Defaults)
                            UE_LOG(LogTemp, Verbose, TEXT("Graph pin requires native text: %s.%s"), *Node.GetPathName(), *A->PinName.ToString());
                        return false;
                    }
                }
            }
            return true;
        }

        // Any persisted node property outside the supported representation prevents conversion to the table.
        bool SameOtherProperties(const UEdGraphNode& A, const UEdGraphNode& B)
        {
            static const TSet<FName> Handled = {
                TEXT("NodeGuid"), TEXT("NodePosX"), TEXT("NodePosY"), TEXT("NodeWidth"), TEXT("NodeHeight"),
                TEXT("EnabledState"), TEXT("bUserSetEnabledState"), TEXT("bDisplayAsDisabled"), TEXT("NodeComment"),
                TEXT("bCommentBubblePinned"), TEXT("bCommentBubbleVisible"), TEXT("AdvancedPinDisplay"),
                TEXT("ErrorType"), TEXT("ErrorMsg"), TEXT("bHasCompilerMessage"), TEXT("FunctionReference"),
                TEXT("EventReference"), TEXT("VariableReference"), TEXT("CustomFunctionName"), TEXT("MacroGraphReference"), TEXT("DelegateReference"), TEXT("TimelineGuid"),
                TEXT("BoundGraph"), TEXT("InputSinkNode"), TEXT("OutputSourceNode")
            };
            for (TFieldIterator<FProperty> It(A.GetClass()); It; ++It)
            {
                if (It->HasAnyPropertyFlags(CPF_Transient | CPF_Deprecated) || Handled.Contains(It->GetFName())) continue;
                if (!It->Identical_InContainer(&A, &B, 0, PPF_None))
                {
                    UE_LOG(LogTemp, Verbose, TEXT("Graph node property differs %s %s"), *A.GetPathName(), *It->GetName());
                    return false;
                }
            }
            return true;
        }

        using FPair = FIntPoint;

        void WritePair(FJsonObject& Data, const TCHAR* Key, FPair Pair)
        {
            if (Pair != FPair::ZeroValue)
                Data.SetArrayField(Key, {MakeShared<FJsonValueNumber>(Pair.X), MakeShared<FJsonValueNumber>(Pair.Y)});
        }

        bool ReadPair(const FJsonObject& Data, const TCHAR* Key, int32& X, int32& Y)
        {
            X = Y = 0;
            if (!Data.HasField(Key)) return true;
            const FValues* Values = nullptr;
            double A, B;
            if (!Data.TryGetArrayField(Key, Values) || Values->Num() != 2 ||
                !(*Values)[0]->TryGetNumber(A) || !(*Values)[1]->TryGetNumber(B) ||
                A < MIN_int32 || A > MAX_int32 || B < MIN_int32 || B > MAX_int32 ||
                A != FMath::TruncToDouble(A) || B != FMath::TruncToDouble(B)) return false;
            X = static_cast<int32>(A);
            Y = static_cast<int32>(B);
            return true;
        }

        void CaptureLayout(const UEdGraphNode& Node, const UEdGraphNode& Generated, FJsonObject& Data)
        {
            WritePair(Data, TEXT("pos"), {Node.NodePosX, Node.NodePosY});
            WritePair(Data, TEXT("size"), {Node.NodeWidth, Node.NodeHeight});
            if (!Node.NodeComment.IsEmpty()) Data.SetStringField(TEXT("comment"), Node.NodeComment);
            const auto State = Node.GetDesiredEnabledState();
            if (Node.HasUserSetTheEnabledState() || State != ENodeEnabledState::Enabled)
                Data.SetStringField(TEXT("state"), State == ENodeEnabledState::Disabled ? TEXT("disabled") :
                    State == ENodeEnabledState::DevelopmentOnly ? TEXT("developmentOnly") : TEXT("enabled"));
            auto Properties = MakeShared<FJsonObject>();
            if (Node.bCommentBubblePinned != Generated.bCommentBubblePinned) Properties->SetBoolField(TEXT("commentPinned"), Node.bCommentBubblePinned);
            if (Node.bCommentBubbleVisible != Generated.bCommentBubbleVisible) Properties->SetBoolField(TEXT("commentVisible"), Node.bCommentBubbleVisible);
            if (Node.IsDisplayAsDisabledForced()) Properties->SetBoolField(TEXT("displayDisabled"), true);
            if (Data.HasField(TEXT("state")) && !Node.HasUserSetTheEnabledState()) Properties->SetBoolField(TEXT("userState"), false);
            if (Node.AdvancedPinDisplay != Generated.AdvancedPinDisplay) Properties->SetNumberField(TEXT("advancedPins"), Node.AdvancedPinDisplay);
            if (!Properties->Values.IsEmpty()) Data.SetObjectField(TEXT("properties"), Properties);
        }

        bool ApplyLayout(UEdGraphNode& Node, const FJsonObject& Data)
        {
            if (!ReadPair(Data, TEXT("pos"), Node.NodePosX, Node.NodePosY) ||
                !ReadPair(Data, TEXT("size"), Node.NodeWidth, Node.NodeHeight)) return false;
            if (Data.HasField(TEXT("comment")) && !Data.TryGetStringField(TEXT("comment"), Node.NodeComment)) return false;
            if (!Data.HasField(TEXT("comment"))) Node.NodeComment.Reset();
            const FString State = StringField(Data, TEXT("state"));
            bool bUserState = Data.HasField(TEXT("state"));
            bool bDisplayDisabled = false;
            bool Pinned = Node.bCommentBubblePinned, Visible = Node.bCommentBubbleVisible;
            int32 Advanced = Node.AdvancedPinDisplay;
            if (Data.HasField(TEXT("properties")))
            {
                const FJsonObject* Props = ObjectField(Data, TEXT("properties"));
                if (!Props || !HasOnlyFields(*Props, {TEXT("commentPinned"), TEXT("commentVisible"), TEXT("displayDisabled"),
                    TEXT("userState"), TEXT("advancedPins")})) return false;
                if ((Props->HasField(TEXT("commentPinned")) && !Props->TryGetBoolField(TEXT("commentPinned"), Pinned)) ||
                    (Props->HasField(TEXT("commentVisible")) && !Props->TryGetBoolField(TEXT("commentVisible"), Visible)) ||
                    (Props->HasField(TEXT("userState")) && !Props->TryGetBoolField(TEXT("userState"), bUserState)) ||
                    (Props->HasField(TEXT("displayDisabled")) && !Props->TryGetBoolField(TEXT("displayDisabled"), bDisplayDisabled)) ||
                    (Props->HasField(TEXT("advancedPins")) && !Props->TryGetNumberField(TEXT("advancedPins"), Advanced)) ||
                    Advanced < ENodeAdvancedPins::NoPins || Advanced > ENodeAdvancedPins::Hidden) return false;
            }
            if (Data.HasField(TEXT("state")) && State != TEXT("enabled") && State != TEXT("disabled") && State != TEXT("developmentOnly")) return false;
            Node.SetEnabledState(State == TEXT("disabled") ? ENodeEnabledState::Disabled :
                State == TEXT("developmentOnly") ? ENodeEnabledState::DevelopmentOnly : ENodeEnabledState::Enabled, bUserState);
            Node.SetForceDisplayAsDisabled(bDisplayDisabled);
            Node.bCommentBubblePinned = Pinned;
            Node.bCommentBubbleVisible = Visible;
            Node.AdvancedPinDisplay = static_cast<ENodeAdvancedPins::Type>(Advanced);
            return true;
        }

        TSharedPtr<FJsonValue> CaptureDefault(const UEdGraphPin& Pin, const UEdGraphPin& Generated)
        {
            if (SameDefault(Pin, Generated)) return nullptr;
            if (Pin.DefaultObject != Generated.DefaultObject || !Pin.DefaultTextValue.IdenticalTo(Generated.DefaultTextValue))
            {
                auto Data = MakeShared<FJsonObject>();
                if (Pin.DefaultObject != Generated.DefaultObject)
                {
                    if (Pin.DefaultObject) Data->SetStringField(TEXT("object"), Pin.DefaultObject->GetPathName());
                    else Data->SetField(TEXT("object"), MakeShared<FJsonValueNull>());
                }
                if (!Pin.DefaultTextValue.IdenticalTo(Generated.DefaultTextValue))
                {
                    FString Text;
                    FTextStringHelper::WriteToBuffer(Text, Pin.DefaultTextValue);
                    Data->SetStringField(TEXT("text"), Text);
                }
                if (Pin.DefaultValue != Generated.DefaultValue) Data->SetStringField(TEXT("value"), Pin.DefaultValue);
                return MakeShared<FJsonValueObject>(Data);
            }
            if (Pin.DefaultValue == Generated.DefaultValue) return nullptr;
            if (Pin.PinType.PinCategory == K2::PC_Boolean && (Pin.DefaultValue == TEXT("true") || Pin.DefaultValue == TEXT("false")))
                return MakeShared<FJsonValueBoolean>(Pin.DefaultValue == TEXT("true"));
            int32 Integer;
            if (Pin.PinType.PinCategory == K2::PC_Int && LexTryParseString(Integer, *Pin.DefaultValue) && FString::FromInt(Integer) == Pin.DefaultValue)
                return MakeShared<FJsonValueNumber>(Integer);
            return MakeShared<FJsonValueString>(Pin.DefaultValue);
        }

        bool SetDefault(UEdGraphPin& Pin, const FJsonValue& Value)
        {
            if (Value.Type == EJson::Object)
            {
                const auto& Data = *Value.AsObject();
                if (!HasOnlyFields(Data, {TEXT("value"), TEXT("object"), TEXT("text")})) return false;
                if (Data.HasField(TEXT("value")) && !Data.TryGetStringField(TEXT("value"), Pin.DefaultValue)) return false;
                if (const auto Object = Data.TryGetField(TEXT("object")))
                {
                    FString Path;
                    if (Object->Type == EJson::Null) Pin.DefaultObject = nullptr;
                    else if (!Object->TryGetString(Path) || !(Pin.DefaultObject = LoadObject<UObject>(nullptr, *Path))) return false;
                }
                if (Data.HasField(TEXT("text")))
                {
                    FString Text;
                    if (!Data.TryGetStringField(TEXT("text"), Text) || !FTextStringHelper::ReadFromBuffer(*Text, Pin.DefaultTextValue)) return false;
                }
            }
            else if (Value.Type == EJson::Null) Pin.DefaultObject = nullptr;
            else if (Value.Type == EJson::String || Value.Type == EJson::Number || Value.Type == EJson::Boolean)
                Pin.DefaultValue = Value.AsString();
            else return false;
            if (Pin.Direction != EGPD_Input ||
                !Pin.GetOwningNode()->GetSchema()->IsPinDefaultValid(&Pin, Pin.DefaultValue, Pin.DefaultObject, Pin.DefaultTextValue).IsEmpty()) return false;
            if (auto* Result = Cast<UK2Node_FunctionResult>(Pin.GetOwningNode()))
                for (auto& UserPin : Result->UserDefinedPins)
                    if (UserPin->PinName == Pin.PinName) UserPin->PinDefaultValue = Pin.DefaultValue;
            return true;
        }

        bool CaptureNode(const UBlueprint& BP, const UEdGraphNode& Node, FJsonObject& Data)
        {
            if (!DescribeIdentity(Node, Data)) return false;
            FValues Split;
            for (const auto* Pin : Node.Pins)
                if (Pin && !Pin->SubPins.IsEmpty()) Split.Add(MakeShared<FJsonValueString>(Pin->PinName.ToString()));
            if (!Split.IsEmpty()) Data.SetArrayField(TEXT("split"),MoveTemp(Split));
            auto* Generated = BuildNode(BP, *Node.GetGraph(), Data, {}, &Node);
            if (!Generated)
            {
                UE_LOG(LogTemp, Verbose, TEXT("Graph node signature cannot be regenerated: %s"), *Node.GetPathName());
                return false;
            }
            if (!ApplySplitPins(*Generated,Data) || !SamePins(Node, *Generated, false) || !SameOtherProperties(Node, *Generated)) return false;
            CaptureLayout(Node, *Generated, Data);
            auto Defaults = MakeShared<FJsonObject>();
            for (const auto* Pin : Node.Pins)
            {
                if (!Pin) return false;
                const auto* Standard = FindUniquePin(*Generated, Pin->PinName.ToString(), Pin->Direction);
                if (!Standard) return false;
                if (auto Value = CaptureDefault(*Pin, *Standard))
                {
                    const FString Name = Pin->PinName.ToString();
                    if (Pin->Direction != EGPD_Input || !FindUniquePin(Node, Name)) return false;
                    Defaults->SetField(Name, Value);
                }
            }
            if (!Defaults->Values.IsEmpty()) Data.SetObjectField(TEXT("defaults"), Defaults);
            return true;
        }

        FString Endpoint(const FNodes& Nodes, const UEdGraphPin& Pin)
        {
            const FString* Key = Nodes.FindKey(Pin.GetOwningNode());
            return Key ? *Key + TEXT(".") + Pin.PinName.ToString() : FString();
        }

        bool CaptureLinks(const FNodes& Nodes, FJsonObject& Links)
        {
            for (const auto& Pair : Nodes)
                for (const UEdGraphPin* Pin : Pair.Value->Pins)
                {
                    if (!Pin || Pin->Direction != EGPD_Output || Pin->LinkedTo.IsEmpty()) continue;
                    if (FindUniquePin(*Pair.Value, Pin->PinName.ToString(), EGPD_Output) != Pin) return false;
                    const FString From = Endpoint(Nodes, *Pin);
                    FValues Targets;
                    for (const auto* Target : Pin->LinkedTo)
                    {
                        if (!Target || Target->Direction != EGPD_Input || !Target->LinkedTo.Contains(Pin) ||
                            FindUniquePin(*Target->GetOwningNode(), Target->PinName.ToString(), EGPD_Input) != Target) return false;
                        const FString To = Endpoint(Nodes, *Target);
                        if (To.IsEmpty()) return false;
                        Targets.Add(MakeShared<FJsonValueString>(To));
                    }
                    if (Targets.Num() == 1) Links.SetField(From, Targets[0]);
                    else Links.SetArrayField(From, MoveTemp(Targets));
                }
            return true;
        }

        UEdGraphPin* ResolveEndpoint(const FNodes& Nodes, const FString& Address, EEdGraphPinDirection Direction)
        {
            FString Node, Pin;
            if (!Address.Split(TEXT("."), &Node, &Pin)) return nullptr;
            const UEdGraphNode* Target = Nodes.FindRef(Node);
            return Target ? FindUniquePin(*Target, Pin, Direction) : nullptr;
        }

        bool PrepareLinks(const FNodes& Nodes, const FJsonObject& Links, const K2& Schema, FString& Issue)
        {
            for (const auto& Pair : Links.Values)
            {
                const FString From(*Pair.Key);
                auto* Source = ResolveEndpoint(Nodes, From, EGPD_Output);
                const FValues Targets = Pair.Value->Type == EJson::Array ? Pair.Value->AsArray() : FValues{Pair.Value};
                if (!Source || Targets.IsEmpty()) { Issue = From; return false; }
                for (const auto& Target : Targets)
                {
                    FString Address;
                    if (Target->Type != EJson::String || !Target->TryGetString(Address)) { Issue = From; return false; }
                    UEdGraphPin* Pin = ResolveEndpoint(Nodes, Address, EGPD_Input);
                    if (!Pin || Pin->LinkedTo.Contains(Source) || Schema.CanCreateConnection(Source, Pin).Response != CONNECT_RESPONSE_MAKE)
                    {
                        Issue = From + TEXT(" -> ") + Address;
                        if (!Pin)
                        {
                            FString TargetKey, Missing;
                            Address.Split(TEXT("."), &TargetKey, &Missing);
                            if (const auto* Node = Nodes.FindRef(TargetKey))
                                for (const auto* Candidate : Node->Pins)
                                    if (Candidate) Issue += TEXT(" [") + Candidate->PinName.ToString() + TEXT("]");
                        }
                        else Issue += TEXT(" ") + Schema.CanCreateConnection(Source, Pin).Message.ToString();
                        return false;
                    }
                    // These pins belong to the prepared nodes. Apply the schema-validated
                    // link without editing the live graph or converting ghost nodes.
                    Source->LinkedTo.Add(Pin);
                    Pin->LinkedTo.Add(Source);
                }
            }
            return true;
        }

        bool SameIdentity(const UEdGraphNode& A, const UEdGraphNode& B)
        {
            auto Left = MakeShared<FJsonObject>();
            auto Right = MakeShared<FJsonObject>();
            return DescribeIdentity(A, *Left) && DescribeIdentity(B, *Right) && FJsonValue::CompareEqual(FJsonValueObject(Left), FJsonValueObject(Right));
        }

        bool SameLayout(const UEdGraphNode& A, const UEdGraphNode& B)
        {
            return A.NodePosX == B.NodePosX && A.NodePosY == B.NodePosY && A.NodeWidth == B.NodeWidth &&
                A.NodeHeight == B.NodeHeight && A.NodeComment == B.NodeComment &&
                A.bCommentBubblePinned == B.bCommentBubblePinned && A.bCommentBubbleVisible == B.bCommentBubbleVisible &&
                A.AdvancedPinDisplay == B.AdvancedPinDisplay && A.IsDisplayAsDisabledForced() == B.IsDisplayAsDisabledForced();
        }

        void CompareGraph(FStructuredGraphEdit& Edit)
        {
            Edit.bLogicChanged = Edit.Existing.Num() != Edit.Prepared.Num();
            if (!Edit.bLogicChanged)
                for (const auto& Pair : Edit.Prepared)
                {
                    const auto* Old = Edit.Existing.FindRef(Pair.Key);
                    const auto* New = Pair.Value;
                    if (!Old || !SameIdentity(*Old, *New) || !SamePins(*Old, *New, true) ||
                        !SameOtherProperties(*Old, *New) || Old->GetDesiredEnabledState() != New->GetDesiredEnabledState() ||
                        Old->HasUserSetTheEnabledState() != New->HasUserSetTheEnabledState())
                    {
                        Edit.bLogicChanged = true;
                        break;
                    }
                    Edit.bChanged |= !SameLayout(*Old, *New);
                }
            if (!Edit.bLogicChanged)
            {
                auto Before = MakeShared<FJsonObject>();
                auto After = MakeShared<FJsonObject>();
                Edit.bLogicChanged = !CaptureLinks(Edit.Existing, *Before) || !CaptureLinks(Edit.Prepared, *After) ||
                    !FJsonValue::CompareEqual(FJsonValueObject(Before), FJsonValueObject(After));
            }
            Edit.bChanged |= Edit.bLogicChanged;
        }
    }

    static UEnum* NativeGraphEnum(const FString& Name)
    {
        UEnum* Match = nullptr;
        for (TObjectIterator<UEnum> It; It; ++It)
            if (It->GetName().Equals(Name,ESearchCase::CaseSensitive) && It->GetOutermost()->GetName().StartsWith(TEXT("/Script/")))
            {
                if (Match) return nullptr;
                Match = *It;
            }
        return Match;
    }

    FString ScriptGraphPinName(const FEdGraphPinType& Pin)
    {
        if (Pin.bIsConst || Pin.bIsWeakPointer || Pin.bIsUObjectWrapper) return {};
        FEdGraphPinType Base = Pin;
        Base.bIsReference = false;
        Base.ContainerType = EPinContainerType::None;
        FString Name = SimplePinName(Base);
        if (Pin.PinCategory == K2::PC_Object || Pin.PinCategory == K2::PC_Interface)
        {
            const auto* Class = Cast<UClass>(Pin.PinSubCategoryObject.Get());
            if (!Class) return {};
            Name = ClassName(Class->GetAuthoritativeClass());
            if (!Name.StartsWith(TEXT("UE."))) Name = TEXT("BS.Object<\"") + Name + TEXT("\">");
        }
        else if (Pin.PinCategory == K2::PC_Byte)
        {
            const auto* Enum = Cast<UEnum>(Pin.PinSubCategoryObject.Get());
            if (!Enum) return {};
            Name = NativeGraphEnum(Enum->GetName()) == Enum ? TEXT("UE.") + Enum->GetName() : TEXT("BS.Enum<\"") + Enum->GetPathName() + TEXT("\">");
        }
        else if (Pin.PinCategory == K2::PC_Struct)
        {
            const auto* Struct = Cast<UScriptStruct>(Pin.PinSubCategoryObject.Get());
            if (!Struct) return {};
            Name = TEXT("BS.Struct<\"") + Struct->GetPathName() + TEXT("\">");
        }
        if (Name.IsEmpty() || (Pin.ContainerType != EPinContainerType::None && Pin.ContainerType != EPinContainerType::Array)) return {};
        if (Pin.ContainerType == EPinContainerType::Array) Name += TEXT("[]");
        return Pin.bIsReference ? TEXT("BS.Ref<") + Name + TEXT(">") : Name;
    }

    bool ScriptGraphPinType(const FString& Name, FEdGraphPinType& Pin)
    {
        if (Name.StartsWith(TEXT("BS.Ref<")) && Name.EndsWith(TEXT(">")))
        {
            if (!ScriptGraphPinType(Name.Mid(7,Name.Len()-8),Pin) || Pin.bIsReference) return false;
            Pin.bIsReference = true;
            return true;
        }
        if (Name.EndsWith(TEXT("[]")))
        {
            if (!ScriptGraphPinType(Name.LeftChop(2),Pin) || Pin.IsContainer() || Pin.bIsReference) return false;
            Pin.ContainerType = EPinContainerType::Array;
            return true;
        }
        if (Name.StartsWith(TEXT("UE.")))
        {
            if (UClass* Class = NativeScriptType(Name))
            {
                Pin.PinCategory = Class->HasAnyClassFlags(CLASS_Interface) ? K2::PC_Interface : K2::PC_Object;
                Pin.PinSubCategoryObject = Class;
                return true;
            }
            if (UEnum* Enum = NativeGraphEnum(Name.Mid(3)))
            {
                Pin.PinCategory = K2::PC_Byte;
                Pin.PinSubCategoryObject = Enum;
                return true;
            }
            return false;
        }
        if (!SimplePinType(Name,Pin) && !Values::Pin(Name,Pin)) return false;
        if (Pin.PinCategory == K2::PC_Object)
            if (const UClass* Class = Cast<UClass>(Pin.PinSubCategoryObject.Get()); Class && Class->HasAnyClassFlags(CLASS_Interface))
                Pin.PinCategory = K2::PC_Interface;
        return true;
    }

    void DescribeReadableGraphTypes(const UBlueprint* BP, const FString& Source, FJsonObject& Request)
    {
        if (!Source.Contains(TEXT("@BS.Function")) && !Source.Contains(TEXT("override ")) &&
            !Source.Contains(TEXT("@BS.Implement")) && !Source.Contains(TEXT("@BS.Event")) &&
            !Source.Contains(TEXT("@BS.Construction")) && !Source.Contains(TEXT("@BS.GraphData"))) return;
        static const FRegexPattern Identifier(TEXT("[A-Za-z_][A-Za-z_0-9]*"));
        FRegexMatcher Match(Identifier, Source);
        TSet<FString> Names;
        while (Match.FindNext()) Names.Add(Match.GetCaptureGroup(0));
        auto Types = MakeShared<FJsonObject>();
        auto Enums = MakeShared<FJsonObject>();
        TArray<const UClass*> Pending;
        TMap<FString, const UClass*> Native;
        TSet<FString> AmbiguousNative;
        TSet<const UClass*> Seen;
        for (TObjectIterator<UClass> It; It; ++It)
            if (It->HasAnyClassFlags(CLASS_Native))
            {
                const FString Name = It->GetName();
                if (auto** Entry = Native.Find(Name)) { *Entry = nullptr; AmbiguousNative.Add(Name); }
                else Native.Add(Name,*It);
            }
        auto ClassType = [&](const UClass* Class)
        {
            Class = Class->GetAuthoritativeClass();
            if (!Seen.Contains(Class))
            {
                Seen.Add(Class);
                Pending.Add(Class);
            }
            return !AmbiguousNative.Contains(Class->GetName()) && Native.FindRef(Class->GetName()) == Class ?
                TEXT("UE.") + Class->GetName() : Class->GetPathName();
        };
        TMap<FString, const UEnum*> NativeEnums;
        TSet<FString> AmbiguousEnums;
        for (TObjectIterator<UEnum> It; It; ++It)
            if (It->GetOutermost()->GetName().StartsWith(TEXT("/Script/")))
            {
                if (NativeEnums.Contains(It->GetName())) AmbiguousEnums.Add(It->GetName());
                NativeEnums.Add(It->GetName(),*It);
            }
        auto EnumType = [&](const UEnum* Enum)
        {
            const FString Name = NativeEnums.FindRef(Enum->GetName()) == Enum && !AmbiguousEnums.Contains(Enum->GetName()) ?
                TEXT("UE.") + Enum->GetName() : TEXT("BS.Enum<\"") + Enum->GetPathName() + TEXT("\">");
            if (!Enums->HasField(Name))
            {
                auto Row = MakeShared<FJsonObject>();
                Row->SetStringField(TEXT("path"), Enum->GetPathName());
                FValues Entries;
                for (int32 Index = 0; Index + 1 < Enum->NumEnums(); ++Index)
                    if (!Enum->HasMetaData(TEXT("Hidden"),Index) && !Enum->HasMetaData(TEXT("Spacer"),Index))
                    {
                        auto Item = MakeShared<FJsonObject>();
                        Item->SetStringField(TEXT("name"),Enum->GetNameStringByIndex(Index));
                        Item->SetStringField(TEXT("pin"),Enum->GetNameStringByIndex(Index));
                        Item->SetStringField(TEXT("value"),Enum->GetNameByIndex(Index).ToString());
                        Entries.Add(MakeShared<FJsonValueObject>(Item));
                    }
                Row->SetArrayField(TEXT("entries"),MoveTemp(Entries));
                Enums->SetObjectField(Name,Row);
            }
            return Name;
        };
        auto PinType = [&](FEdGraphPinType Pin)
        {
            const auto Container = Pin.ContainerType;
            const bool bRef = Pin.bIsReference;
            Pin.ContainerType = EPinContainerType::None;
            Pin.bIsReference = Pin.bIsConst = false;
            FString Type = ScriptGraphPinName(Pin);
            if (const UClass* Object = Cast<UClass>(Pin.PinSubCategoryObject.Get()); Object &&
                (Pin.PinCategory == K2::PC_Object || Pin.PinCategory == K2::PC_Interface)) ClassType(Object);
            if (const UEnum* Enum = Cast<UEnum>(Pin.PinSubCategoryObject.Get()); Enum && Pin.PinCategory == K2::PC_Byte)
                Type = EnumType(Enum);
            if (Type.IsEmpty() || (Container != EPinContainerType::None && Container != EPinContainerType::Array)) return FString();
            if (Container == EPinContainerType::Array) Type += TEXT("[]");
            return bRef ? TEXT("BS.Ref<") + Type + TEXT(">") : Type;
        };
        const auto* Schema = GetDefault<K2>();
        for (const FString& Name : Names)
        {
            if (!Source.Contains(TEXT("UE.") + Name,ESearchCase::CaseSensitive)) continue;
            if (!AmbiguousNative.Contains(Name)) if (const UClass* Class = Native.FindRef(Name)) ClassType(Class);
            if (const UEnum* Enum = NativeEnums.FindRef(Name); Enum && !AmbiguousEnums.Contains(Name)) EnumType(Enum);
        }
        auto Reflection = MakeShared<FJsonObject>();
        if (BP && SelfClass(*BP)) Reflection->SetStringField(TEXT("self"),ClassType(SelfClass(*BP)));
        for (int32 Index = 0; Index < Pending.Num(); ++Index)
        {
            const UClass* Class = Pending[Index];
            auto Members = MakeShared<FJsonObject>();
            for (TFieldIterator<FProperty> It(Class,EFieldIterationFlags::None); It; ++It)
            {
                FEdGraphPinType Pin;
                if (!Names.Contains(It->GetName()) || !It->HasAnyPropertyFlags(CPF_BlueprintVisible) ||
                    It->HasAnyPropertyFlags(CPF_BlueprintAssignable) || !Schema->ConvertPropertyToPinType(*It, Pin)) continue;
                const FString Type = PinType(Pin);
                if (Type.IsEmpty()) continue;
                auto Property = MakeShared<FJsonObject>();
                Property->SetStringField(TEXT("type"),Type);
                if (It->HasAnyPropertyFlags(CPF_BlueprintReadOnly)) Property->SetBoolField(TEXT("readOnly"),true);
                Members->SetObjectField(It->GetName(),Property);
            }
            for (TFieldIterator<UFunction> It(Class,EFieldIterationFlags::None); It; ++It)
            {
                const UFunction& Function = **It;
                const bool bCallable = K2::CanUserKismetCallFunction(&Function);
                const bool bEvent = K2::FunctionCanBePlacedAsEvent(&Function);
                if (!Names.Contains(Function.GetName()) || (!bCallable && !bEvent) ||
                    Function.HasMetaData(TEXT("Latent")) || (Function.HasMetaData(TEXT("WorldContext")) && Function.GetPathName() != TEXT("/Script/Engine.KismetSystemLibrary:PrintString")) ||
                    Function.HasMetaData(TEXT("CustomThunk")) || Function.HasMetaData(TEXT("ArrayParm"))) continue;
                FValues Inputs, Outputs;
                // Only the zero-argument form is portable for this development-only call.
                const bool DefaultPrint = Function.GetPathName() == TEXT("/Script/Engine.KismetSystemLibrary:PrintString");
                bool bSupported = true;
                for (TFieldIterator<FProperty> Param(&Function); !DefaultPrint && Param && Param->HasAnyPropertyFlags(CPF_Parm); ++Param)
                {
                    FEdGraphPinType Pin;
                    const FString Type = Schema->ConvertPropertyToPinType(*Param,Pin) ? PinType(Pin) : FString();
                    if (Type.IsEmpty()) { bSupported = false; break; }
                    auto Parameter = MakeShared<FJsonObject>();
                    Parameter->SetStringField(TEXT("name"),Param->GetName());
                    Parameter->SetStringField(TEXT("type"),Type);
                    if (Param->HasAnyPropertyFlags(CPF_ReturnParm) ||
                        (Param->HasAnyPropertyFlags(CPF_OutParm) && !Param->HasAnyPropertyFlags(CPF_ReferenceParm)))
                        Outputs.Add(MakeShared<FJsonValueObject>(Parameter));
                    else
                    {
                        FString Default;
                        if (K2::FindFunctionParameterDefaultValue(&Function,*Param,Default))
                            Parameter->SetStringField(TEXT("default"),Default);
                        if (Param->HasAnyPropertyFlags(CPF_RequiredParm)) Parameter->SetBoolField(TEXT("required"),true);
                        Inputs.Add(MakeShared<FJsonValueObject>(Parameter));
                    }
                }
                if (!bSupported) continue;
                auto Call = MakeShared<FJsonObject>();
                Call->SetArrayField(TEXT("inputs"),MoveTemp(Inputs));
                Call->SetArrayField(TEXT("outputs"),MoveTemp(Outputs));
                Call->SetBoolField(TEXT("pure"),Function.HasAnyFunctionFlags(FUNC_BlueprintPure));
                Call->SetBoolField(TEXT("static"),Function.HasAnyFunctionFlags(FUNC_Static));
                if (!bCallable) Call->SetBoolField(TEXT("callable"),false);
                if (bEvent) Call->SetBoolField(TEXT("event"),true);
                Members->SetObjectField(Function.GetName(),Call);
            }
            auto Type = MakeShared<FJsonObject>();
            Type->SetObjectField(TEXT("members"),Members);
            if (const UClass* Base = Class->GetSuperClass()) Type->SetStringField(TEXT("base"),ClassType(Base));
            Types->SetObjectField(ClassType(Class),Type);
        }
        Reflection->SetObjectField(TEXT("classes"),Types);
        Reflection->SetObjectField(TEXT("enums"),Enums);
        Request.SetObjectField(TEXT("reflection"),Reflection);
    }

    bool CaptureStructuredGraph(const UBlueprint& BP, const UEdGraph& Graph, FJsonObject& Data, FString* Issue)
    {
        auto Fail = [&](const FString& Reason)
        {
            if (Issue) *Issue = Reason;
            return false;
        };
        if (Graph.Schema != K2::StaticClass()) return Fail(TEXT("Unsupported graph schema."));
        for (const UEdGraph* Child : Graph.SubGraphs)
            if (!Child || !Cast<UK2Node_Composite>(Child->GetOuter())) return Fail(TEXT("Nested graph has no owning collapsed node."));
        TArray<UK2Node_FunctionEntry*> Entries;
        Graph.GetNodesOfClass(Entries);
        if (Entries.Num() > 1) return Fail(TEXT("Multiple function entries."));
        auto Nodes = MakeShared<FJsonObject>();
        auto Links = MakeShared<FJsonObject>();
        FNodes Keys = NodeKeys(Graph);
        Keys.KeySort([](const FString& A, const FString& B) { return A < B; });
        for (const auto& Pair : Keys)
        {
            auto Node = MakeShared<FJsonObject>();
            if (!CaptureNode(BP, *Pair.Value, *Node))
            {
                TArray<FString> Pins;
                for (const auto* Pin : Pair.Value->Pins)
                    if (Pin) Pins.Add(Pin->PinName.ToString());
                return Fail(FString::Printf(TEXT("Node %s (%s), pins [%s] require a supported node declaration."),
                    *Pair.Key,*Pair.Value->GetClass()->GetName(),*FString::Join(Pins,TEXT(", "))));
            }
            Nodes->SetObjectField(Pair.Key, Node);
        }
        if (!CaptureLinks(Keys, *Links)) return Fail(TEXT("Connections contain an ambiguous or unresolved pin."));
        Data.SetObjectField(TEXT("nodes"), Nodes);
        if (!Links->Values.IsEmpty()) Data.SetObjectField(TEXT("links"), Links);
        return true;
    }

    bool PrepareStructuredGraphs(const UBlueprint& BP, TArray<FStructuredGraphEdit>& Edits, bool CreatingBlueprint, FText& Problem)
    {
        FEvents Events;
        FMacroNodes Macros;
        TArray<FStructuredGraphEdit*> Ordered;
        TMap<FString,FStructuredGraphEdit*> Definitions;
        TSet<FStructuredGraphEdit*> Visiting;
        for (auto& Edit : Edits)
            if (StringField(*Edit.Data,TEXT("kind")) == TEXT("macro")) Definitions.Add(Edit.Graph->GetName(),&Edit);
        TFunction<bool(FStructuredGraphEdit&)> Order = [&](FStructuredGraphEdit& Edit)
        {
            if (Ordered.Contains(&Edit)) return true;
            if (Visiting.Contains(&Edit)) return false;
            Visiting.Add(&Edit);
            const auto* Nodes = ObjectField(*Edit.Data,TEXT("nodes"));
            if (!Nodes) return false;
            for (const auto& Pair : Nodes->Values)
                if (const auto* Node = ObjectField(*Nodes,*Pair.Key))
                    if (auto* Macro = Definitions.FindRef(StringField(*Node,TEXT("macro"))); Macro && !Order(*Macro)) return false;
            Visiting.Remove(&Edit);
            Ordered.Add(&Edit);
            return true;
        };
        for (auto& Edit : Edits)
            if (!Order(Edit))
            {
                Problem = FText::FromString(TEXT("Cyclic Blueprint macro reference: ") + Edit.Graph->GetName());
                return false;
            }
        for (auto* Item : Ordered)
        {
            auto& Edit = *Item;
            const auto* Nodes = ObjectField(*Edit.Data, TEXT("nodes"));
            if (!Nodes) return false;
            for (const auto& Pair : Nodes->Values)
            {
                const auto* Data = ObjectField(*Nodes, *Pair.Key);
                if (!Data || StringField(*Data, TEXT("type")) != TEXT("CustomEvent")) continue;
                const FName Name(*StringField(*Data, TEXT("member")));
                if (Name.IsNone() || Events.Contains(Name))
                {
                    Problem = FText::FromString(TEXT("Duplicate or unnamed custom event in ") + Edit.Graph->GetName() + TEXT(".") + FString(*Pair.Key));
                    return false;
                }
                Events.Add(Name, Data);
            }
        }
        for (auto* Item : Ordered)
        {
            auto& Edit = *Item;
            auto Fail = [&](const FString& Issue)
            {
                Problem = FText::FromString(TEXT("Blueprint graph ") + Edit.Graph->GetName() + TEXT(": ") + Issue);
                return false;
            };
            UEdGraph& Graph = *Edit.Graph;
            const FString Kind = StringField(*Edit.Data, TEXT("kind"));
            if (Graph.Schema != K2::StaticClass())
                return Fail(TEXT("unsupported graph schema or nested graphs"));
            FJsonObject Before;
            FString CaptureIssue;
            if (!CreatingBlueprint && !Edit.Data->HasField(TEXT("timelineChanged")) && !CaptureStructuredGraph(BP, Graph, Before,&CaptureIssue))
                return Fail(CaptureIssue);
            Edit.Existing = NodeKeys(Edit.BaselineGraph ? *Edit.BaselineGraph : Graph);
            Edit.OriginalNodes = Graph.Nodes;
            Edit.OriginalSubGraphs = Graph.SubGraphs;
            if (Edit.BaselineGraph)
                for (UEdGraphNode* Original : Edit.BaselineGraph->Nodes)
                    if (Original && Original->IsA<UEdGraphNode_Comment>())
                        Edit.OriginalNodes.Add(DuplicateObject(Original,&Graph));
            int32 Entries = 0, Results = 0, TunnelInputs = 0, TunnelOutputs = 0;
            const auto& Nodes = *ObjectField(*Edit.Data, TEXT("nodes"));
            for (const auto& Pair : Nodes.Values)
            {
                const FString Key(*Pair.Key);
                const auto* NodeData = ObjectField(Nodes, *Pair.Key);
                if (Key.IsEmpty() || Key.Contains(TEXT(".")) || !NodeData ||
                    !HasOnlyFields(*NodeData, {TEXT("type"), TEXT("member"), TEXT("owner"), TEXT("pos"), TEXT("size"), TEXT("outputs"), TEXT("switch"), TEXT("direction"), TEXT("macro"), TEXT("arrayType"),
                        TEXT("component"), TEXT("input"), TEXT("network"), TEXT("select"), TEXT("timeline"), TEXT("local"), TEXT("subgraph"), TEXT("split"),
                        TEXT("state"), TEXT("comment"), TEXT("properties"), TEXT("pins"), TEXT("defaults")}))
                    return Fail(TEXT("invalid node ") + Key);
                auto* Node = BuildNode(BP, Graph, *NodeData, Events, Edit.Existing.FindRef(Key),&Macros,&Edit.NestedKeys);
                if (!Node || !ApplySplitPins(*Node,*NodeData) || !ApplyLayout(*Node, *NodeData)) return Fail(TEXT("cannot reconstruct node ") + Key);
                if (const FJsonObject* Defaults = ObjectField(*NodeData, TEXT("defaults")))
                    for (const auto& Default : Defaults->Values)
                    {
                        const FString PinName(*Default.Key);
                        auto* Pin = FindUniquePin(*Node, PinName);
                        if (!Pin || !SetDefault(*Pin, *Default.Value)) return Fail(TEXT("invalid default ") + Key + TEXT(".") + PinName);
                    }
                else if (NodeData->HasField(TEXT("defaults"))) return Fail(TEXT("invalid defaults table for ") + Key);
                Entries += Node->IsA<UK2Node_FunctionEntry>();
                Results += Node->IsA<UK2Node_FunctionResult>();
                if (Node->GetClass() == UK2Node_Tunnel::StaticClass())
                {
                    const auto& Tunnel = *CastChecked<UK2Node_Tunnel>(Node);
                    TunnelInputs += Tunnel.bCanHaveInputs;
                    TunnelOutputs += Tunnel.bCanHaveOutputs;
                }
                if (const auto* Existing = Edit.Existing.FindRef(Key))
                {
                    Node->NodeGuid = Existing->NodeGuid;
                    for (auto* Pin : Node->Pins)
                    {
                        const auto* Old = FindUniquePin(*Existing, Pin->PinName.ToString(), Pin->Direction);
                        if (Old && Old->PinType == Pin->PinType) Pin->PinId = Old->PinId;
                    }
                }
                if (!Node->NodeGuid.IsValid()) Node->CreateNewGuid();
                Edit.Prepared.Add(Key, Node);
            }
            const bool bMacro = Kind == TEXT("macro") || Kind == TEXT("subgraph");
            const bool bFunction = Kind != TEXT("event") && !bMacro;
            if (bMacro ? TunnelInputs != 1 || TunnelOutputs != 1 : TunnelInputs || TunnelOutputs)
                return Fail(TEXT("invalid graph tunnels"));
            bool bHasResult = false;
            for (const UEdGraphNode* Node : Graph.Nodes) bHasResult |= Node && Node->IsA<UK2Node_FunctionResult>();
            if (bFunction ? Entries != 1 || (bHasResult && Results == 0) : Entries != 0 || Results != 0)
                return Fail(TEXT("invalid function entry or return nodes"));
            if (const auto* Links = ObjectField(*Edit.Data, TEXT("links")))
            {
                FString Issue;
                if (!PrepareLinks(Edit.Prepared, *Links, *CastChecked<K2>(Graph.GetSchema()), Issue))
                    return Fail(TEXT("invalid connection ") + Issue);
            }
            else if (Edit.Data->HasField(TEXT("links"))) return Fail(TEXT("invalid links table"));
            CompareGraph(Edit);
            if (Edit.BaselineGraph) Edit.bChanged = Edit.bLogicChanged = true;
            if (Edit.Data->HasField(TEXT("timelineChanged"))) Edit.bChanged = Edit.bLogicChanged = true;
            if (Edit.bLogicChanged && Edit.Data->HasField(TEXT("portable")))
                for (const auto& Pair : Edit.Existing)
                {
                    const auto* Next = Edit.Prepared.FindRef(Pair.Key);
                    if (Pair.Value->IsA<UK2Node_Timeline>() && (!Next || !Next->IsA<UK2Node_Timeline>()))
                        return Fail(TEXT("remove the timeline and its references in the Blueprint editor first: ") + Pair.Key);
                    if (const auto* Composite = Cast<UK2Node_Composite>(Pair.Value); Composite && Composite->BoundGraph &&
                        (!Next || !SameIdentity(*Pair.Value,*Next)))
                    {
                        TArray<UEdGraph*> Children{Composite->BoundGraph};
                        for (int32 Index = 0; Index < Children.Num(); ++Index)
                        {
                            const UEdGraph* Child = Children[Index];
                            for (UEdGraph* Descendant : Child->SubGraphs) if (Descendant) Children.AddUnique(Descendant);
                            for (const UEdGraphNode* ChildNode : Child->Nodes)
                                if (ChildNode && (!ChildNode->NodeComment.IsEmpty() || FKismetDebugUtilities::FindBreakpointForNode(ChildNode,&BP,true)))
                                    return Fail(TEXT("cannot replace a collapsed graph with a comment or breakpoint: ") + Pair.Key);
                        }
                    }
                    if (Next && SameIdentity(*Pair.Value, *Next) && SamePins(*Pair.Value, *Next, false)) continue;
                    if (FKismetDebugUtilities::FindBreakpointForNode(Pair.Value, &BP, true) ||
                        FKismetDebugUtilities::FindPinWatchByPredicate(&BP, [&](const UEdGraphPin* Pin)
                        {
                            return Pin && Pin->GetOwningNode() == Pair.Value;
                        })) return Fail(TEXT("cannot replace a node with a breakpoint or watched pin: ") + Pair.Key);
                }
            if (bMacro)
            {
                auto& Pins = Macros.Add(&Graph);
                for (const auto& Pair : Edit.Prepared) Pins.Add(Pair.Value);
            }
        }
        return true;
    }

    void InstallStructuredGraph(const FStructuredGraphEdit& Edit)
    {
        if (!Edit.bLogicChanged) return;
        Edit.Graph->Modify();
        Edit.Graph->Nodes.Reset();
        Edit.Graph->SubGraphs.Reset();
        for (UEdGraphNode* Node : Edit.OriginalNodes)
            if (Node && Node->IsA<UEdGraphNode_Comment>()) Edit.Graph->Nodes.Add(Node);
        for (const auto& Pair : Edit.Prepared)
        {
            auto* Node = Pair.Value;
            Node->ClearFlags(RF_Transient);
            Node->SetFlags(RF_Transactional);
            Edit.Graph->Nodes.Add(Node);
            if (const auto* Composite = Cast<UK2Node_Composite>(Node); Composite && Composite->BoundGraph)
                Edit.Graph->SubGraphs.Add(Composite->BoundGraph);
        }
    }

    void FinishStructuredGraph(const FStructuredGraphEdit& Edit)
    {
        if (!Edit.bChanged) return;
        Edit.Graph->Modify();
        auto& Metadata = Edit.Graph->GetOutermost()->GetMetaData();
        if (Edit.bLogicChanged)
            for (const auto& Pair : Edit.NestedKeys) Metadata.SetValue(Pair.Key,KeyMetadata,*Pair.Value);
        for (const auto& Pair : Edit.Prepared)
        {
            UEdGraphNode* Node = Edit.bLogicChanged ? Pair.Value : Edit.Existing.FindRef(Pair.Key);
            if (!Edit.bLogicChanged)
            {
                Node->Modify();
                const UEdGraphNode& Layout = *Pair.Value;
                Node->NodePosX = Layout.NodePosX;
                Node->NodePosY = Layout.NodePosY;
                Node->NodeWidth = Layout.NodeWidth;
                Node->NodeHeight = Layout.NodeHeight;
                Node->NodeComment = Layout.NodeComment;
                Node->bCommentBubblePinned = Layout.bCommentBubblePinned;
                Node->bCommentBubbleVisible = Layout.bCommentBubbleVisible;
                Node->AdvancedPinDisplay = Layout.AdvancedPinDisplay;
                Node->SetForceDisplayAsDisabled(Layout.IsDisplayAsDisabledForced());
            }
            Metadata.SetValue(Node, KeyMetadata, *Pair.Key);
        }
        Edit.Graph->NotifyGraphChanged();
    }
}
