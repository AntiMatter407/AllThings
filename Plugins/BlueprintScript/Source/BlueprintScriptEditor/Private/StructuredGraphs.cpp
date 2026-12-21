#include "StructuredGraphs.h"
#include "ScriptComponents.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "K2Node_CallFunction.h"
#include "K2Node_CallParentFunction.h"
#include "K2Node_CustomEvent.h"
#include "K2Node_Event.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "K2Node_IfThenElse.h"
#include "K2Node_VariableGet.h"
#include "K2Node_VariableSet.h"
#include "Kismet2/CompilerResultsLog.h"
#include "KismetCompilerMisc.h"
#include "UObject/MetaData.h"
#include "UObject/UnrealType.h"

namespace BlueprintScript
{
    namespace
    {
        using FNodes = TMap<FString, UEdGraphNode*>;
        using FEvents = TMap<FName, const FJsonObject*>;
        using FObject = TSharedPtr<FJsonObject>;
        using FValues = TArray<TSharedPtr<FJsonValue>>;
        using K2 = UEdGraphSchema_K2;
        constexpr auto KeyMetadata = TEXT("BlueprintScript.GraphNodeKey");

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
                {UK2Node_CallFunction::StaticClass(), TEXT("CallFunction")},
                {UK2Node_CallParentFunction::StaticClass(), TEXT("CallParentFunction")},
                {UK2Node_VariableGet::StaticClass(), TEXT("VariableGet")},
                {UK2Node_VariableSet::StaticClass(), TEXT("VariableSet")},
                {UK2Node_IfThenElse::StaticClass(), TEXT("IfThenElse")},
            };
            return Types.FindRef(Node.GetClass());
        }

        const FMemberReference* MemberReference(const UEdGraphNode& Node)
        {
            if (const auto* Call = Cast<UK2Node_CallFunction>(&Node)) return &Call->FunctionReference;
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

        bool DescribeIdentity(const UEdGraphNode& Node, FJsonObject& Data)
        {
            const FString Type = NodeType(Node);
            if (Type.IsEmpty()) return false;
            Data.SetStringField(TEXT("type"), Type);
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
            else if (const FMemberReference* Reference = MemberReference(Node))
            {
                if (Reference->IsLocalScope() || Reference->GetMemberName().IsNone()) return false;
                Data.SetStringField(TEXT("member"), Reference->GetMemberName().ToString());
                if (!Reference->IsSelfContext())
                {
                    UClass* Owner = Reference->GetMemberParentClass();
                    if (!Owner) return false;
                    Data.SetStringField(TEXT("owner"), ClassName(Owner->GetAuthoritativeClass()));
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
            Ordered.Remove(nullptr);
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
                if (!Entry->LocalVariables.IsEmpty() || !Entry->CustomGeneratedFunctionName.IsNone() || !Entry->bEnforceConstCorrectness)
                    return false;
                const auto& Metadata = Entry->MetaData;
                const auto& Default = GetDefault<UK2Node_FunctionEntry>()->MetaData;
                if (!Metadata.ToolTip.IsEmpty() || !Metadata.Keywords.IsEmpty() || !Metadata.CompactNodeTitle.IsEmpty() ||
                    Metadata.InstanceTitleColor != Default.InstanceTitleColor || !Metadata.DeprecationMessage.IsEmpty() ||
                    Metadata.bIsDeprecated || Metadata.bCallInEditor || Metadata.bThreadSafe || Metadata.bIsUnsafeDuringActorConstruction ||
                    !Metadata.GetMetaDataMap().IsEmpty()) return false;
                const UClass* Owner = Entry->FunctionReference.GetMemberParentClass();
                const UFunction* Signature = Owner ? Owner->FindFunctionByName(Node.GetGraph()->GetFName()) : nullptr;
                const int32 Flags = Signature ? Signature->FunctionFlags & (FUNC_Const | FUNC_Static | FUNC_BlueprintPure) :
                    (FUNC_BlueprintCallable | FUNC_BlueprintEvent | FUNC_Public);
                if (Entry->GetExtraFlags() != Flags && !(Signature && Entry->GetExtraFlags() == 0)) return false;
            }
            for (const auto& Pin : Node.UserDefinedPins)
                if (!Pin || SimplePinName(Pin->PinType).IsEmpty()) return false;
            return true;
        }

        bool AddCustomPins(UK2Node_CustomEvent& Node, const FJsonObject& Data)
        {
            const FJsonObject* Pins = ObjectField(Data, TEXT("pins"));
            if (!Pins) return !Data.HasField(TEXT("pins"));
            for (const auto& Pair : Pins->Values)
            {
                FEdGraphPinType Type;
                const auto* Spec = Pair.Value->Type == EJson::Object ? Pair.Value->AsObject().Get() : nullptr;
                if (!Spec || !HasOnlyFields(*Spec, {TEXT("direction"), TEXT("type")}) ||
                    StringField(*Spec, TEXT("direction")) != TEXT("out") || !SimplePinType(StringField(*Spec, TEXT("type")), Type) ||
                    Pair.Key.IsEmpty() || Pair.Key.Len() >= NAME_SIZE || Node.FindPin(*Pair.Key)) return false;
                if (!Node.CreateUserDefinedPin(*Pair.Key, Type, EGPD_Output, false)) return false;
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
            const FEvents& Events, const UEdGraphNode* Existing = nullptr)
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
                Node->CreateNewGuid();
                Node->AllocateDefaultPins();
                return AddCustomPins(*Node, Data) ? Node : nullptr;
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
                FProperty* Property = FindFProperty<FProperty>(Owner, *Member);
                if (!Property) return nullptr;
                UK2Node_Variable* Node = Type == TEXT("VariableGet") ? static_cast<UK2Node_Variable*>(NewObject<UK2Node_VariableGet>(&Graph, NAME_None, RF_Transient)) :
                    static_cast<UK2Node_Variable*>(NewObject<UK2Node_VariableSet>(&Graph, NAME_None, RF_Transient));
                Node->VariableReference.SetFromField<FProperty>(Property, OwnerName.IsEmpty(), Owner);
                Node->AllocateDefaultPins();
                return Node;
            }
            if (Type == TEXT("IfThenElse") && Member.IsEmpty() && OwnerName.IsEmpty())
            {
                auto* Node = NewObject<UK2Node_IfThenElse>(&Graph, NAME_None, RF_Transient);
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
                A.PinFriendlyName.EqualTo(B.PinFriendlyName) && !A.bOrphanedPin && !A.bDeprecated && !A.ParentPin &&
                A.SubPins.IsEmpty() && !A.ReferencePassThroughConnection && !A.PersistentGuid.IsValid() && !A.IsSnapped() &&
                (A.AutogeneratedDefaultValue == B.AutogeneratedDefaultValue ||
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
            return EffectiveResultDefault(A) == EffectiveResultDefault(B) &&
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
                TEXT("EventReference"), TEXT("VariableReference"), TEXT("CustomFunctionName")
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
            auto* Generated = BuildNode(BP, *Node.GetGraph(), Data, {}, &Node);
            if (!Generated)
            {
                UE_LOG(LogTemp, Verbose, TEXT("Graph node signature cannot be regenerated: %s"), *Node.GetPathName());
                return false;
            }
            if (!SamePins(Node, *Generated, false) || !SameOtherProperties(Node, *Generated)) return false;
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
                        return false;
                    }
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
            return DescribeIdentity(A, *Left) && DescribeIdentity(B, *Right) &&
                FJsonValue::CompareEqual(FJsonValueObject(Left), FJsonValueObject(Right));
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

    bool CaptureStructuredGraph(const UBlueprint& BP, const UEdGraph& Graph, FJsonObject& Data)
    {
        if (Graph.Schema != K2::StaticClass() || !Graph.SubGraphs.IsEmpty()) return false;
        TArray<UK2Node_FunctionEntry*> Entries;
        Graph.GetNodesOfClass(Entries);
        if (Entries.Num() > 1) return false;
        auto Nodes = MakeShared<FJsonObject>();
        auto Links = MakeShared<FJsonObject>();
        FNodes Keys = NodeKeys(Graph);
        Keys.KeySort([](const FString& A, const FString& B) { return A < B; });
        for (const auto& Pair : Keys)
        {
            auto Node = MakeShared<FJsonObject>();
            if (!CaptureNode(BP, *Pair.Value, *Node)) return false;
            Nodes->SetObjectField(Pair.Key, Node);
        }
        if (!CaptureLinks(Keys, *Links)) return false;
        Data.SetObjectField(TEXT("nodes"), Nodes);
        if (!Links->Values.IsEmpty()) Data.SetObjectField(TEXT("links"), Links);
        return true;
    }

    bool PrepareStructuredGraphs(const UBlueprint& BP, TArray<FStructuredGraphEdit>& Edits, bool CreatingBlueprint, FText& Problem)
    {
        FEvents Events;
        for (auto& Edit : Edits)
        {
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
        for (auto& Edit : Edits)
        {
            auto Fail = [&](const FString& Issue)
            {
                Problem = FText::FromString(TEXT("Blueprint graph ") + Edit.Graph->GetName() + TEXT(": ") + Issue);
                return false;
            };
            UEdGraph& Graph = *Edit.Graph;
            const FString Kind = StringField(*Edit.Data, TEXT("kind"));
            if (!Graph.SubGraphs.IsEmpty() || Graph.Schema != K2::StaticClass() || Kind == TEXT("macro") || Kind == TEXT("subgraph"))
                return Fail(TEXT("unsupported graph schema or nested graphs"));
            FJsonObject Before;
            if (!CreatingBlueprint && !CaptureStructuredGraph(BP, Graph, Before))
                return Fail(TEXT("current graph contains nodes or properties that require native node text"));
            Edit.Existing = NodeKeys(Graph);
            Edit.OriginalNodes = Graph.Nodes;
            int32 Entries = 0, Results = 0;
            const auto& Nodes = *ObjectField(*Edit.Data, TEXT("nodes"));
            for (const auto& Pair : Nodes.Values)
            {
                const FString Key(*Pair.Key);
                const auto* NodeData = ObjectField(Nodes, *Pair.Key);
                if (Key.IsEmpty() || Key.Contains(TEXT(".")) || !NodeData ||
                    !HasOnlyFields(*NodeData, {TEXT("type"), TEXT("member"), TEXT("owner"), TEXT("pos"), TEXT("size"),
                        TEXT("state"), TEXT("comment"), TEXT("properties"), TEXT("pins"), TEXT("defaults")}))
                    return Fail(TEXT("invalid node ") + Key);
                auto* Node = BuildNode(BP, Graph, *NodeData, Events, Edit.Existing.FindRef(Key));
                if (!Node || !ApplyLayout(*Node, *NodeData)) return Fail(TEXT("cannot reconstruct node ") + Key);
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
            const bool bFunction = Kind != TEXT("event");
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
        }
        return true;
    }

    void InstallStructuredGraph(const FStructuredGraphEdit& Edit)
    {
        if (!Edit.bLogicChanged) return;
        Edit.Graph->Modify();
        Edit.Graph->Nodes.Reset();
        for (const auto& Pair : Edit.Prepared)
        {
            auto* Node = Pair.Value;
            Node->ClearFlags(RF_Transient);
            Node->SetFlags(RF_Transactional);
            Edit.Graph->Nodes.Add(Node);
        }
    }

    void FinishStructuredGraph(const FStructuredGraphEdit& Edit)
    {
        if (!Edit.bChanged) return;
        Edit.Graph->Modify();
        auto& Metadata = Edit.Graph->GetOutermost()->GetMetaData();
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
