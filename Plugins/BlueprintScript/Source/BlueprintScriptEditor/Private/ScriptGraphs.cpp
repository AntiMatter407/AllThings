#include "ScriptGraphs.h"
#include "StructuredGraphs.h"
#include "ScriptComponents.h"
#include "ScriptFunctions.h"
#include "ScriptTimelines.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphUtilities.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/TimelineTemplate.h"
#include "Factories.h"
#include "K2Node_Composite.h"
#include "K2Node_FunctionEntry.h"
#include "ScriptValues.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/ScopeExit.h"
#include "ScopedTransaction.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/MetaData.h"
#include "UObject/StrongObjectPtr.h"

namespace BlueprintScript
{
    namespace
    {
        using FValues = TArray<TSharedPtr<FJsonValue>>;

        FString GraphKind(const UBlueprint& BP, const UEdGraph& Graph)
        {
            UEdGraph* MutableGraph = const_cast<UEdGraph*>(&Graph);
            if (Graph.GetFName() == UEdGraphSchema_K2::FN_UserConstructionScript)
                return TEXT("construction");
            if (BP.UbergraphPages.Contains(MutableGraph)) return TEXT("event");
            if (BP.MacroGraphs.Contains(MutableGraph)) return TEXT("macro");
            if (BP.DelegateSignatureGraphs.Contains(MutableGraph)) return TEXT("dispatcher");

            if (BP.FunctionGraphs.Contains(MutableGraph))
            {
                TArray<UK2Node_FunctionEntry*> Entries;
                Graph.GetNodesOfClass(Entries);
                if (Entries.Num() == 1)
                {
                    const UClass* Owner = Entries[0]->FunctionReference.GetMemberParentClass();
                    if (Owner && Owner->HasAnyClassFlags(CLASS_Interface)) return TEXT("interface");
                    if (Owner && Owner != BP.GeneratedClass && Owner != BP.SkeletonGeneratedClass) return TEXT("override");
                }
                return TEXT("function");
            }

            for (const FBPInterfaceDescription& Interface : BP.ImplementedInterfaces)
                if (Interface.Graphs.Contains(MutableGraph)) return TEXT("interface");
            return Graph.SubGraphs.IsEmpty() ? TEXT("function") : TEXT("subgraph");
        }

        FString CanonicalizeNodeText(const FString& Text, int32* NodeCount = nullptr)
        {
            TArray<FString> Lines;
            Text.ParseIntoArrayLines(Lines, false);

            TArray<TArray<FString>> Blocks;
            TArray<FString> Current;
            TArray<FString> Prefix;
            int32 Depth = 0;
            for (const FString& Line : Lines)
            {
                if (Line.StartsWith(TEXT("Begin Object")))
                {
                    if (Depth == 0) Current.Reset();
                    Current.Add(Line);
                    ++Depth;
                    continue;
                }
                if (Depth > 0)
                {
                    Current.Add(Line);
                    if (Line.StartsWith(TEXT("End Object")))
                    {
                        --Depth;
                        if (Depth == 0) Blocks.Add(MoveTemp(Current));
                    }
                    continue;
                }
                Prefix.Add(Line);
            }

            Blocks.Sort([](const TArray<FString>& A, const TArray<FString>& B)
            {
                return A.IsEmpty() ? !B.IsEmpty() : !B.IsEmpty() && A[0] < B[0];
            });

            TArray<FString> Result = MoveTemp(Prefix);
            for (const TArray<FString>& Block : Blocks) Result.Append(Block);
            if (NodeCount) *NodeCount = Depth == 0 ? Blocks.Num() : INDEX_NONE;
            return FString::Join(Result, TEXT("\n"));
        }

        FString ExportNodeText(const UEdGraph& Graph)
        {
            TSet<UObject*> Nodes;
            for (const UEdGraphNode* Node : Graph.Nodes)
                if (Node) Nodes.Add(const_cast<UEdGraphNode*>(Node));

            FString Text;
            if (!Nodes.IsEmpty()) FEdGraphUtilities::ExportNodesToText(Nodes, Text);
            return CanonicalizeNodeText(Text);
        }

        TSharedRef<FJsonObject> CaptureGraph(const UBlueprint& BP, const UEdGraph& Graph,
            const TArray<FString>& Parent)
        {
            auto Data = MakeShared<FJsonObject>();
            Data->SetStringField(TEXT("kind"), Parent.IsEmpty() ? GraphKind(BP, Graph) : TEXT("subgraph"));
            Data->SetStringField(TEXT("name"), Graph.GetName());
            if (!Parent.IsEmpty())
            {
                FValues Segments;
                for (const FString& Segment : Parent) Segments.Add(MakeShared<FJsonValueString>(Segment));
                Data->SetArrayField(TEXT("parent"), MoveTemp(Segments));
            }
            if (Parent.IsEmpty() && (GraphKind(BP, Graph) == TEXT("interface") || GraphKind(BP, Graph) == TEXT("override")))
            {
                TArray<UK2Node_FunctionEntry*> Entries;
                Graph.GetNodesOfClass(Entries);
                if (Entries.Num() == 1)
                    if (const UClass* Owner = Entries[0]->FunctionReference.GetMemberParentClass())
                        Data->SetStringField(TEXT("owner"), Owner->GetPathName());
            }
            const FString Kind = Data->GetStringField(TEXT("kind"));
            if (Kind == TEXT("dispatcher"))
            {
                const FName SignatureName(*(Graph.GetName() + HEADER_GENERATED_DELEGATE_SIGNATURE_SUFFIX));
                const UFunction* Function = BP.GeneratedClass ? BP.GeneratedClass->FindFunctionByName(SignatureName) : nullptr;
                if (!Function && BP.SkeletonGeneratedClass) Function = BP.SkeletonGeneratedClass->FindFunctionByName(SignatureName);
                if (Function)
                    if (const auto Signature = DescribeFunctionSignature(*Function)) Data->SetObjectField(TEXT("signature"),Signature);
                if (!Data->HasField(TEXT("signature"))) Data->SetStringField(TEXT("issue"),TEXT("Unsupported dispatcher signature."));
                Data->SetObjectField(TEXT("nodes"),MakeShared<FJsonObject>());
                return Data;
            }
            if (Parent.IsEmpty() && (Kind == TEXT("function") || Kind == TEXT("interface") || Kind == TEXT("override")))
                if (const UFunction* Function = BP.GeneratedClass ? BP.GeneratedClass->FindFunctionByName(Graph.GetFName()) : nullptr)
                    if (const auto Signature = DescribeFunctionSignature(*Function)) Data->SetObjectField(TEXT("signature"), Signature);
            FString Issue;
            if (Kind == TEXT("subgraph") || !CaptureStructuredGraph(BP, Graph, *Data, &Issue))
            {
                if (!Issue.IsEmpty()) Data->SetStringField(TEXT("issue"),Issue);
                if (Graph.Schema) Data->SetStringField(TEXT("schema"), Graph.Schema->GetPathName());
                Data->SetStringField(TEXT("nodes"), ExportNodeText(Graph));
            }
            return Data;
        }

        void CaptureGraphTree(const UBlueprint& BP, const UEdGraph& Graph,
            const TArray<FString>& Parent, FValues& Result, TSet<const UEdGraph*>& Seen)
        {
            if (Seen.Contains(&Graph)) return;
            Seen.Add(&Graph);
            Result.Add(MakeShared<FJsonValueObject>(CaptureGraph(BP, Graph, Parent)));

            TArray<FString> ChildPath = Parent;
            ChildPath.Add(Graph.GetName());
            for (const UEdGraph* Child : Graph.SubGraphs)
                if (Child && !Cast<UK2Node_Composite>(Child->GetOuter())) CaptureGraphTree(BP, *Child, ChildPath, Result, Seen);
        }

        FString JsonString(const FString& Value)
        {
            FString Result;
            auto Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Result);
            Writer->WriteValue(Value);
            Writer->Close();
            return Result;
        }

        FString TemplateString(const FString& Value)
        {
            FString Result = TEXT("`");
            for (int32 Index = 0; Index < Value.Len(); ++Index)
            {
                const TCHAR Character = Value[Index];
                if (Character == TEXT('\\')) Result += TEXT("\\\\");
                else if (Character == TEXT('`')) Result += TEXT("\\`");
                else if (Character == TEXT('$') && Value.IsValidIndex(Index + 1) && Value[Index + 1] == TEXT('{'))
                    Result += TEXT("\\${");
                else Result.AppendChar(Character);
            }
            Result.AppendChar(TEXT('`'));
            return Result;
        }

        void AppendStringField(const FJsonObject& Graph, const TCHAR* Field, FString& Result)
        {
            FString Value;
            if (Graph.TryGetStringField(Field, Value))
                Result += TEXT("\t") + FString(Field) + TEXT(": ") + JsonString(Value) + TEXT(",\n");
        }

        void AppendParentField(const FJsonObject& Graph, FString& Result)
        {
            const TArray<TSharedPtr<FJsonValue>>* Segments = nullptr;
            if (!Graph.TryGetArrayField(TEXT("parent"), Segments) || !Segments) return;
            TArray<FString> Names;
            for (const TSharedPtr<FJsonValue>& Segment : *Segments) Names.Add(JsonString(Segment->AsString()));
            Result += TEXT("\tparent: [") + FString::Join(Names, TEXT(", ")) + TEXT("],\n");
        }

        void AppendNodeTextField(const FJsonObject& Graph, FString& Result)
        {
            FString Nodes;
            if (Graph.TryGetStringField(TEXT("nodes"), Nodes))
                Result += TEXT("\tnodes: ") + TemplateString(Nodes) + TEXT(",\n");
        }

        void AppendTableField(const FJsonObject& Graph, const TCHAR* Field, FString& Result)
        {
            const TSharedPtr<FJsonObject>* Table = nullptr;
            if (!Graph.TryGetObjectField(Field, Table)) return;
            Result += TEXT("\t") + FString(Field) + TEXT(": {");
            if (!(*Table)->Values.IsEmpty()) Result += TEXT("\n");
            for (const auto& Row : (*Table)->Values)
            {
                FString Value;
                auto Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Value);
                FJsonSerializer::Serialize(Row.Value, FString(), Writer);
                Result += TEXT("\t\t") + JsonString(FString(*Row.Key)) + TEXT(": ") + Value + TEXT(",\n");
            }
            if (!(*Table)->Values.IsEmpty()) Result += TEXT("\t");
            Result += TEXT("},\n");
        }

        UClass* GraphOwner(const FString& Name)
        {
            if (Name.StartsWith(TEXT("UE."))) return NativeScriptType(Name);
            return FindObject<UClass>(nullptr, *Name);
        }

        void AddGraphRoots(const UBlueprint& BP, FValues& Result, TSet<const UEdGraph*>& Seen)
        {
            for (const UEdGraph* Graph : BP.UbergraphPages)
                if (Graph) CaptureGraphTree(BP, *Graph, {}, Result, Seen);
            for (const FBPInterfaceDescription& Interface : BP.ImplementedInterfaces)
                for (const UEdGraph* Graph : Interface.Graphs)
                    if (Graph) CaptureGraphTree(BP, *Graph, {}, Result, Seen);
            for (const UEdGraph* Graph : BP.FunctionGraphs)
                if (Graph) CaptureGraphTree(BP, *Graph, {}, Result, Seen);
            for (const UEdGraph* Graph : BP.MacroGraphs)
                if (Graph) CaptureGraphTree(BP, *Graph, {}, Result, Seen);
            for (const UEdGraph* Graph : BP.DelegateSignatureGraphs)
                if (Graph) CaptureGraphTree(BP, *Graph, {}, Result, Seen);
        }

        FString GraphPathKey(const TArray<FString>& Parent, const FString& Name)
        {
            FString Result = FString::Join(Parent, TEXT("/"));
            if (!Result.IsEmpty()) Result += TEXT("/");
            return Result + Name;
        }

        UEdGraph* FindGraphIn(const UBlueprint& BP, UEdGraph* Graph,
            const TArray<FString>& Parent, const FString& TargetPath, const FString& TargetKind)
        {
            if (!Graph) return nullptr;
            if (GraphPathKey(Parent, Graph->GetName()) == TargetPath &&
                (Parent.IsEmpty() ? GraphKind(BP, *Graph) : TEXT("subgraph")) == TargetKind)
                return Graph;

            TArray<FString> ChildPath = Parent;
            ChildPath.Add(Graph->GetName());
            for (UEdGraph* Child : Graph->SubGraphs)
                if (UEdGraph* Match = FindGraphIn(BP, Child, ChildPath, TargetPath, TargetKind)) return Match;
            return nullptr;
        }

        UEdGraph* FindGraph(const UBlueprint& BP, const FJsonObject& Data)
        {
            const FString Name = Data.GetStringField(TEXT("name"));
            const FString Kind = Data.GetStringField(TEXT("kind"));
            const TArray<TSharedPtr<FJsonValue>>* ParentValues = nullptr;
            TArray<FString> Parent;
            if (Data.TryGetArrayField(TEXT("parent"), ParentValues) && ParentValues)
                for (const TSharedPtr<FJsonValue>& Value : *ParentValues) Parent.Add(Value->AsString());
            const FString TargetPath = GraphPathKey(Parent, Name);

            auto Search = [&](const TArray<UEdGraph*>& Graphs) -> UEdGraph*
            {
                for (UEdGraph* Graph : Graphs)
                    if (UEdGraph* Match = FindGraphIn(BP, Graph, {}, TargetPath, Kind)) return Match;
                return nullptr;
            };

            if (UEdGraph* Match = Search(BP.UbergraphPages)) return Match;
            if (UEdGraph* Match = Search(BP.FunctionGraphs)) return Match;
            if (UEdGraph* Match = Search(BP.MacroGraphs)) return Match;
            if (UEdGraph* Match = Search(BP.DelegateSignatureGraphs)) return Match;
            for (const FBPInterfaceDescription& Interface : BP.ImplementedInterfaces)
                if (UEdGraph* Match = Search(Interface.Graphs)) return Match;
            return nullptr;
        }

        UEdGraph* CreateInheritedFunctionGraph(UBlueprint& BP, const FJsonObject& Data, const FString& Name, const FString& Kind)
        {
            FString OwnerPath;
            if ((Kind != TEXT("interface") && Kind != TEXT("override")) || !BP.ParentClass ||
                !Data.TryGetStringField(TEXT("owner"), OwnerPath) || FindObject<UEdGraph>(&BP, *Name)) return nullptr;

            UClass* Owner = GraphOwner(OwnerPath);
            if (!Owner || (Kind == TEXT("interface") ? !BP.ParentClass->ImplementsInterface(Owner) : !BP.ParentClass->IsChildOf(Owner)))
                return nullptr;
            const FName FunctionName(*Name);
            const UFunction* Function = Owner->FindFunctionByName(FunctionName);
            if (!Function || !UEdGraphSchema_K2::CanKismetOverrideFunction(Function)) return nullptr;

            UEdGraph* Graph = FBlueprintEditorUtils::CreateNewGraph(&BP, FunctionName, UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
            FBlueprintEditorUtils::AddFunctionGraph(&BP, Graph, false, Owner);
            return Graph;
        }

        UClass* ImplementedGraphInterface(const UBlueprint& BP, const FString& Name)
        {
            if (UClass* Resolved = GraphOwner(Name)) return Resolved;
            if (!Name.StartsWith(TEXT("UE."))) return nullptr;
            UClass* Match = nullptr;
            for (const UClass* Class = BP.GeneratedClass; Class; Class = Class->GetSuperClass())
                for (const auto& Entry : Class->Interfaces)
                    if (UClass* Interface = Entry.Class; Interface && Interface->GetName() == Name.Mid(3))
                    {
                        Interface = Interface->GetAuthoritativeClass();
                        if (Match && Match != Interface) return nullptr;
                        Match = Interface;
                    }
            return Match;
        }

        bool ResolveBodySignature(const UBlueprint& BP, FJsonObject& Data, const FString& Name, const FString& Kind)
        {
            const auto& Body = *Data.GetObjectField(TEXT("bodySignature"));
            const FName FunctionName(*Name);
            const UClass* Owner = nullptr;
            const UFunction* Function = nullptr;
            if (Kind == TEXT("function")) Function = BP.GeneratedClass->FindFunctionByName(FunctionName, EIncludeSuperFlag::ExcludeSuper);
            else if (Kind == TEXT("override") && BP.ParentClass)
            {
                Function = BP.ParentClass->FindFunctionByName(FunctionName);
                if (!Function || Function->HasAnyFunctionFlags(FUNC_Final | FUNC_Private) ||
                    !UEdGraphSchema_K2::CanKismetOverrideFunction(Function)) return false;
                Owner = Function->GetOwnerClass()->GetAuthoritativeClass();
            }
            else if (Kind == TEXT("interface"))
            {
                Owner = ImplementedGraphInterface(BP,Data.GetStringField(TEXT("owner")));
                if (!Owner || !Owner->HasAnyClassFlags(CLASS_Interface) || !BP.GeneratedClass->ImplementsInterface(Owner)) return false;
                Function = Owner->FindFunctionByName(FunctionName);
                if (!Function || UEdGraphSchema_K2::FunctionCanBePlacedAsEvent(Function)) return false;
            }
            if (!Function || Function->HasAnyFunctionFlags(FUNC_Static)) return false;
            if (Owner)
            {
                FString Expected;
                if (Kind == TEXT("override") && Data.TryGetStringField(TEXT("owner"), Expected) && GraphOwner(Expected) != Owner) return false;
                Data.SetStringField(TEXT("owner"), Owner->GetPathName());
            }
            const auto Signature = DescribeFunctionSignature(*Function);
            if (!Signature || Signature->GetStringField(TEXT("returnType")) != Body.GetStringField(TEXT("returnType"))) return false;
            auto Outputs = [](const FJsonObject& Signature)
            {
                const TSharedPtr<FJsonObject>* Options = nullptr;
                return Signature.TryGetObjectField(TEXT("options"),Options) ? (*Options)->TryGetField(TEXT("outputs")) : nullptr;
            };
            const auto ActualOutputs = Outputs(*Signature);
            const auto DeclaredOutputs = Outputs(Body);
            if (ActualOutputs.IsValid() != DeclaredOutputs.IsValid() ||
                (ActualOutputs && !FJsonValue::CompareEqual(*ActualOutputs,*DeclaredOutputs))) return false;
            const auto& Actual = Signature->GetArrayField(TEXT("parameters"));
            const auto& Declared = Body.GetArrayField(TEXT("parameters"));
            if (Actual.Num() != Declared.Num()) return false;
            TMap<FString,FString> PinNames;
            for (int32 Index = 0; Index < Actual.Num(); ++Index)
            {
                const auto& A = *Actual[Index]->AsObject();
                const auto& B = *Declared[Index]->AsObject();
                if (A.GetStringField(TEXT("type")) != B.GetStringField(TEXT("type"))) return false;
                PinNames.Add(B.GetStringField(TEXT("name")), A.GetStringField(TEXT("name")));
            }
            const auto& Nodes = *Data.GetObjectField(TEXT("nodes"));
            TSet<FString> SignatureNodes;
            for (const auto& Pair : Nodes.Values)
            {
                const auto Node = Pair.Value->AsObject();
                const FString Type = Node->GetStringField(TEXT("type"));
                if (Type == TEXT("FunctionEntry")) SignatureNodes.Add(FString(*Pair.Key));
                if (Kind == TEXT("override") && Type == TEXT("CallParentFunction") &&
                    Node->GetStringField(TEXT("member")) == Name)
                {
                    Node->SetStringField(TEXT("owner"), Owner->GetPathName());
                    SignatureNodes.Add(FString(*Pair.Key));
                    const TSharedPtr<FJsonObject>* Defaults = nullptr;
                    if (Node->TryGetObjectField(TEXT("defaults"), Defaults))
                    {
                        auto Remapped = MakeShared<FJsonObject>();
                        for (const auto& Default : (*Defaults)->Values)
                            if (const FString* Pin = PinNames.Find(FString(*Default.Key))) Remapped->SetField(*Pin, Default.Value);
                        Node->SetObjectField(TEXT("defaults"), Remapped);
                    }
                }
            }
            auto PinAddress = [&](const FString& Address)
            {
                FString Node, Pin;
                if (Address.Split(TEXT("."), &Node, &Pin) && SignatureNodes.Contains(Node))
                    if (const FString* Resolved = PinNames.Find(Pin)) return Node + TEXT(".") + *Resolved;
                return Address;
            };
            const TSharedPtr<FJsonObject>* Links = nullptr;
            if (Data.TryGetObjectField(TEXT("links"), Links))
            {
                auto Remapped = MakeShared<FJsonObject>();
                for (const auto& Pair : (*Links)->Values)
                {
                    FValues Targets;
                    const FValues Original = Pair.Value->Type == EJson::Array ? Pair.Value->AsArray() : FValues{Pair.Value};
                    for (const auto& Target : Original) Targets.Add(MakeShared<FJsonValueString>(PinAddress(Target->AsString())));
                    Remapped->SetArrayField(PinAddress(FString(*Pair.Key)), MoveTemp(Targets));
                }
                Data.SetObjectField(TEXT("links"), Remapped);
            }
            return true;
        }

        class FGraphNodeTextFactory final : public FCustomizableTextObjectFactory
        {
        public:
            explicit FGraphNodeTextFactory(UEdGraph& InGraph)
                : FCustomizableTextObjectFactory(GWarn), Graph(InGraph)
            {
            }

        private:
            bool CanCreateClass(UClass* Class, bool& bOmitSubObjects) const override
            {
                bOmitSubObjects = true;
                if (!Class->IsChildOf(UEdGraphNode::StaticClass()) || Class->HasAnyClassFlags(CLASS_Abstract)) return false;
                const UEdGraphNode* Default = Class->GetDefaultObject<UEdGraphNode>();
                return !Default->IsA<UK2Node_Composite>() && Default->CanCreateUnderSpecifiedSchema(Graph.GetSchema());
            }

            void ProcessConstructedObject(UObject* Object) override
            {
                Graph.Nodes.Add(CastChecked<UEdGraphNode>(Object));
            }

            UEdGraph& Graph;
        };

        bool ImportGraphNodes(UEdGraph& Graph, const FString& Text, int32 NodeCount)
        {
            const TArray<UEdGraphNode*> ExistingNodes = Graph.Nodes;
            for (UEdGraphNode* Node : ExistingNodes)
            {
                if (!Node) continue;
                Node->Modify();
                Node->DestroyNode();
            }
            // The Blueprint compiler resolves references between the restored nodes after the full graph is present.
            FGraphNodeTextFactory Factory(Graph);
            Factory.ProcessBuffer(&Graph, RF_Transactional, Text);
            UEdGraphPin::ResolveAllPinReferences();
            bool bComplete = Graph.Nodes.Num() == NodeCount;
            for (UEdGraphNode* Node : Graph.Nodes)
            {
                for (UEdGraphPin* Pin : Node->Pins)
                {
                    const int32 InvalidLinks = Pin->LinkedTo.RemoveAll([&](const UEdGraphPin* Link)
                    {
                        return !Link || Link->GetOwningNode()->GetGraph() != &Graph || !Link->LinkedTo.Contains(Pin);
                    });
                    bComplete &= InvalidLinks == 0;
                }
            }
            return bComplete;
        }

        TSharedPtr<FJsonObject> DescribeNativeLogic(const UBlueprint& BP, const FStructuredGraphEdit& Edit)
        {
            auto& Graph = *Edit.Graph;
            auto& Metadata = Graph.GetOutermost()->GetMetaData();
            constexpr auto KeyName = TEXT("BlueprintScript.GraphNodeKey");
            TMap<UEdGraphNode*,FString> SavedKeys;
            for (const auto& Pair : Edit.Prepared)
            {
                SavedKeys.Add(Pair.Value,Metadata.GetValue(Pair.Value,KeyName));
                Metadata.SetValue(Pair.Value,KeyName,*Pair.Key);
            }
            for (const auto& Pair : Edit.NestedKeys)
            {
                SavedKeys.Add(Pair.Key,Metadata.GetValue(Pair.Key,KeyName));
                Metadata.SetValue(Pair.Key,KeyName,*Pair.Value);
            }
            ON_SCOPE_EXIT
            {
                for (const auto& Pair : SavedKeys)
                    if (Pair.Value.IsEmpty()) Metadata.RemoveValue(Pair.Key,KeyName);
                    else Metadata.SetValue(Pair.Key,KeyName,*Pair.Value);
            };
            auto Data = MakeShared<FJsonObject>();
            if (!CaptureStructuredGraph(BP, Graph, *Data)) return nullptr;
            const TFunction<void(FJsonObject&)> RemoveLayout = [&](FJsonObject& Value)
            {
                for (const auto& Pair : Value.GetObjectField(TEXT("nodes"))->Values)
                {
                    const auto Node = Pair.Value->AsObject();
                    for (const TCHAR* Field : {TEXT("pos"), TEXT("size"), TEXT("comment"), TEXT("properties")}) Node->RemoveField(Field);
                    const TSharedPtr<FJsonObject>* Child = nullptr;
                    if (Node->TryGetObjectField(TEXT("subgraph"),Child)) RemoveLayout(**Child);
                }
            };
            RemoveLayout(*Data);
            return Data;
        }

        UEdGraph* CreateDispatcher(UBlueprint& BP, const FString& Name, const FJsonObject& Signature)
        {
            const FName Member(*Name);
            if (Member.IsNone() || FindObject<UEdGraph>(&BP,*Name) ||
                FBlueprintEditorUtils::FindUniqueKismetName(&BP,Name) != Member || Signature.GetStringField(TEXT("returnType")) != TEXT("void")) return nullptr;
            TArray<TPair<FName,FEdGraphPinType>> Parameters;
            TSet<FName> Names;
            for (const auto& Value : Signature.GetArrayField(TEXT("parameters")))
            {
                const auto Pin = Value->AsObject();
                const FString PinName = Pin->GetStringField(TEXT("name"));
                FEdGraphPinType Type;
                if (PinName.IsEmpty() || PinName.Len() >= NAME_SIZE || Names.Contains(*PinName) || FName(*PinName) == UEdGraphSchema_K2::PN_Then ||
                    !Values::Pin(Pin->GetStringField(TEXT("type")),Type) || Type.bIsReference) return nullptr;
                Names.Add(*PinName);
                Parameters.Emplace(*PinName,Type);
            }
            FEdGraphPinType Delegate;
            Delegate.PinCategory = UEdGraphSchema_K2::PC_MCDelegate;
            if (!FBlueprintEditorUtils::AddMemberVariable(&BP,Member,Delegate)) return nullptr;
            UEdGraph* Graph = FBlueprintEditorUtils::CreateNewGraph(&BP,Member,UEdGraph::StaticClass(),UEdGraphSchema_K2::StaticClass());
            if (!Graph)
            {
                FBlueprintEditorUtils::RemoveMemberVariable(&BP,Member);
                return nullptr;
            }
            Graph->bEditable = false;
            const auto* Schema = GetDefault<UEdGraphSchema_K2>();
            Schema->CreateDefaultNodesForGraph(*Graph);
            Schema->CreateFunctionGraphTerminators(*Graph,static_cast<UClass*>(nullptr));
            Schema->AddExtraFunctionFlags(Graph,FUNC_BlueprintCallable | FUNC_BlueprintEvent | FUNC_Public);
            Schema->MarkFunctionEntryAsEditable(Graph,true);
            BP.DelegateSignatureGraphs.Add(Graph);
            TArray<UK2Node_FunctionEntry*> Entries;
            Graph->GetNodesOfClass(Entries);
            if (Entries.Num() == 1)
            {
                bool bPins = true;
                for (const auto& Pin : Parameters) bPins &= Entries[0]->CreateUserDefinedPin(Pin.Key,Pin.Value,EGPD_Output,false) != nullptr;
                if (bPins) return Graph;
            }
            FBlueprintEditorUtils::RemoveGraph(&BP,Graph,EGraphRemoveFlags::MarkTransient);
            FBlueprintEditorUtils::RemoveMemberVariable(&BP,Member);
            return nullptr;
        }
    }

    TArray<TSharedPtr<FJsonValue>> CaptureGraphData(const UBlueprint& BP)
    {
        FValues Result;
        TSet<const UEdGraph*> Seen;
        AddGraphRoots(BP, Result, Seen);
        return Result;
    }

    FString GraphDataSource(const UBlueprint& BP)
    {
        FString Result;
        for (const TSharedPtr<FJsonValue>& Value : CaptureGraphData(BP))
        {
            if (!Value.IsValid() || Value->Type != EJson::Object) continue;
            const FJsonObject& Graph = *Value->AsObject();
            Result += TEXT("@BS.GraphData({\n");
            AppendStringField(Graph, TEXT("kind"), Result);
            AppendStringField(Graph, TEXT("name"), Result);
            AppendParentField(Graph, Result);
            AppendStringField(Graph, TEXT("owner"), Result);
            AppendStringField(Graph, TEXT("schema"), Result);
            AppendNodeTextField(Graph, Result);
            AppendTableField(Graph, TEXT("nodes"), Result);
            AppendTableField(Graph, TEXT("links"), Result);
            Result += TEXT("})\n");
        }
        return Result;
    }

    bool ApplyScriptGraphs(UBlueprint& BP, const TArray<TSharedPtr<FJsonValue>>& Graphs, FText& Problem, bool CreatingBlueprint)
    {
        struct FPendingGraph
        {
            UEdGraph* Graph = nullptr;
            FString Before;
            FString After;
            int32 OldNodeCount = 0;
            int32 NewNodeCount = 0;
        };

        TArray<FPendingGraph> Pending;
        TArray<FStructuredGraphEdit> Structured;
        TSet<UEdGraph*> Seen;
        TArray<UEdGraph*> Created;
        TArray<FName> Dispatchers;
        TArray<FName> NewTimelines;
        TMap<FName,TStrongObjectPtr<UTimelineTemplate>> PreviousTimelines;
        const bool bWasDirty = BP.GetOutermost()->IsDirty();
        bool bComplete = false;
        auto RestoreTimelines = [&]()
        {
            for (const auto& Pair : PreviousTimelines)
                if (auto* Timeline = BP.FindTimelineTemplateByVariableName(Pair.Key)) CopyTimelineSettings(*Timeline,*Pair.Value);
            for (const FName Name : NewTimelines)
                if (auto* Timeline = BP.FindTimelineTemplateByVariableName(Name)) FBlueprintEditorUtils::RemoveTimeline(&BP,Timeline,true);
            PreviousTimelines.Reset();
            NewTimelines.Reset();
        };
        ON_SCOPE_EXIT
        {
            if (bComplete || (Created.IsEmpty() && PreviousTimelines.IsEmpty() && NewTimelines.IsEmpty())) return;
            RestoreTimelines();
            for (UEdGraph* Graph : Created) FBlueprintEditorUtils::RemoveGraph(&BP, Graph, EGraphRemoveFlags::MarkTransient);
            for (FName Member : Dispatchers) FBlueprintEditorUtils::RemoveMemberVariable(&BP,Member);
            FKismetEditorUtilities::CompileBlueprint(&BP, EBlueprintCompileOptions::SkipSave);
            BP.GetOutermost()->SetDirtyFlag(bWasDirty);
        };
        for (const auto& Value : Graphs)
        {
            const auto Data = Value.IsValid() && Value->Type == EJson::Object ? Value->AsObject() : nullptr;
            if (!Data || Data->GetStringField(TEXT("kind")) != TEXT("dispatcher")) continue;
            const FString Name = Data->GetStringField(TEXT("name"));
            const TSharedPtr<FJsonObject>* Signature = nullptr;
            UEdGraph* Graph = nullptr;
            if (!Name.IsEmpty() && Name.Len() < NAME_SIZE && Data->TryGetObjectField(TEXT("bodySignature"),Signature) && !FindGraph(BP,*Data))
                Graph = CreateDispatcher(BP,Name,**Signature);
            if (!Graph)
            {
                Problem = FText::FromString(TEXT("Cannot create or replace dispatcher signature: ") + Name);
                return false;
            }
            Created.Add(Graph);
            Dispatchers.Add(*Name);
        }
        if (!Dispatchers.IsEmpty())
        {
            FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(&BP);
            FKismetEditorUtilities::CompileBlueprint(&BP,EBlueprintCompileOptions::SkipSave);
            if (BP.Status == BS_Error)
            {
                Problem = FText::FromString(TEXT("Cannot compile dispatcher signature."));
                return false;
            }
        }
        TSet<FName> SeenTimelines;
        for (const auto& Value : Graphs)
        {
            const auto Data = Value.IsValid() && Value->Type == EJson::Object ? Value->AsObject() : nullptr;
            const TSharedPtr<FJsonObject>* Nodes = nullptr;
            if (!Data || !Data->HasField(TEXT("portable")) || !Data->TryGetObjectField(TEXT("nodes"),Nodes)) continue;
            for (const auto& Pair : (*Nodes)->Values)
            {
                const auto Node = Pair.Value->Type == EJson::Object ? Pair.Value->AsObject() : nullptr;
                if (!Node || Node->GetStringField(TEXT("type")) != TEXT("Timeline")) continue;
                const FString Name = Node->GetStringField(TEXT("member"));
                const FName Member(*Name);
                const TSharedPtr<FJsonObject>* Source = nullptr;
                if (Data->GetStringField(TEXT("kind")) != TEXT("event") || Name.Len() >= NAME_SIZE || Member.IsNone() ||
                    SeenTimelines.Contains(Member) || !Node->TryGetObjectField(TEXT("timeline"),Source))
                {
                    Problem = FText::FromString(TEXT("Invalid or duplicate timeline: ") + Name);
                    return false;
                }
                SeenTimelines.Add(Member);
                auto* Timeline = BP.FindTimelineTemplateByVariableName(Member);
                if (Timeline)
                {
                    const auto Existing = DescribeTimeline(*Timeline);
                    if (!Existing)
                    {
                        Problem = FText::FromString(TEXT("Unsupported persisted timeline data: ") + Name);
                        return false;
                    }
                    if (FJsonValue::CompareEqual(FJsonValueObject(Existing),FJsonValueObject(*Source))) continue;
                }
                TStrongObjectPtr<UTimelineTemplate> Prepared(NewObject<UTimelineTemplate>(GetTransientPackage()));
                if (!ReadTimeline(**Source,*Prepared))
                {
                    Problem = FText::FromString(TEXT("Invalid timeline settings or curve: ") + Name);
                    return false;
                }
                if (Timeline)
                {
                    PreviousTimelines.Add(Member,TStrongObjectPtr<UTimelineTemplate>(DuplicateObject(Timeline,GetTransientPackage())));
                }
                else
                {
                    if (FBlueprintEditorUtils::FindUniqueKismetName(&BP,Name) == Member) Timeline = FBlueprintEditorUtils::AddNewTimeline(&BP,Member);
                    if (!Timeline)
                    {
                        Problem = FText::FromString(TEXT("Cannot create timeline: ") + Name);
                        return false;
                    }
                    NewTimelines.Add(Member);
                }
                Timeline->Modify();
                CopyTimelineSettings(*Timeline,*Prepared);
                Data->SetBoolField(TEXT("timelineChanged"),true);
            }
        }
        for (const TSharedPtr<FJsonValue>& Value : Graphs)
        {
            if (!Value.IsValid() || Value->Type != EJson::Object)
            {
                Problem = FText::FromString(TEXT("Invalid Blueprint graph data."));
                return false;
            }
            FJsonObject& Data = *Value->AsObject();
            const FString Kind = Data.GetStringField(TEXT("kind"));
            if (Kind == TEXT("dispatcher")) continue;
            const FString Name = Data.GetStringField(TEXT("name"));
            FString Desired;
            const TSharedPtr<FJsonObject>* Nodes = nullptr;
            const bool bStructured = Data.TryGetObjectField(TEXT("nodes"), Nodes);
            if (Name.IsEmpty() || Name.Len() >= NAME_SIZE || (!bStructured && !Data.TryGetStringField(TEXT("nodes"), Desired)))
            {
                Problem = FText::FromString(TEXT("Blueprint graph data requires a name and nodes."));
                return false;
            }
            const bool bReadable = Data.HasField(TEXT("bodySignature"));
            if (bReadable && (!bStructured || !ResolveBodySignature(BP, Data, Name, Kind)))
            {
                Problem = FText::FromString(TEXT("Blueprint function declaration or signature does not match method: ") + Name);
                return false;
            }

            UEdGraph* Graph = FindGraph(BP, Data);
            if (!Graph && (CreatingBlueprint || Data.HasField(TEXT("portable"))) && Kind == TEXT("event") && !Data.HasField(TEXT("parent")) &&
                !FindObject<UEdGraph>(&BP, *Name))
            {
                Graph = FBlueprintEditorUtils::CreateNewGraph(&BP, *Name, UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
                if (Graph)
                {
                    FBlueprintEditorUtils::AddUbergraphPage(&BP, Graph);
                    Created.Add(Graph);
                }
            }
            if (!Graph && Data.HasField(TEXT("portable")) && Kind == TEXT("macro") && !Data.HasField(TEXT("parent")) &&
                !FindObject<UEdGraph>(&BP, *Name))
            {
                Graph = FBlueprintEditorUtils::CreateNewGraph(&BP, *Name, UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
                if (Graph)
                {
                    FBlueprintEditorUtils::AddMacroGraph(&BP, Graph, true, nullptr);
                    Created.Add(Graph);
                }
            }
            if (!Graph && (CreatingBlueprint || bReadable))
                if ((Graph = CreateInheritedFunctionGraph(BP, Data, Name, Kind))) Created.Add(Graph);
            if (!Graph)
            {
                Problem = FText::FromString(TEXT("Blueprint graph does not exist: ") + Name);
                return false;
            }
            if (Seen.Contains(Graph))
            {
                Problem = FText::FromString(TEXT("Duplicate Blueprint graph data: ") + Name);
                return false;
            }
            Seen.Add(Graph);

            FString Schema;
            if (Data.TryGetStringField(TEXT("schema"), Schema) && (!Graph->Schema || Graph->Schema->GetPathName() != Schema))
            {
                Problem = FText::FromString(TEXT("Blueprint graph schema changed: ") + Name);
                return false;
            }

            FString Owner;
            if (Data.TryGetStringField(TEXT("owner"), Owner) &&
                (Kind == TEXT("interface") || Kind == TEXT("override")))
            {
                TArray<UK2Node_FunctionEntry*> Entries;
                Graph->GetNodesOfClass(Entries);
                const UClass* ActualOwner = Entries.Num() == 1 ? Entries[0]->FunctionReference.GetMemberParentClass() : nullptr;
                if (!ActualOwner || ActualOwner->GetAuthoritativeClass() != GraphOwner(Owner))
                {
                    Problem = FText::FromString(TEXT("Blueprint graph owner changed: ") + Name);
                    return false;
                }
            }

            if (bStructured)
            {
                FStructuredGraphEdit& Edit = Structured.AddDefaulted_GetRef();
                Edit.Graph = Graph;
                Edit.Data = Value->AsObject();
                continue;
            }

            const FString Existing = ExportNodeText(*Graph);
            if (Desired.IsEmpty())
            {
                if (!Existing.IsEmpty())
                {
                    Problem = FText::FromString(TEXT("Empty Blueprint graph data cannot clear an existing graph: ") + Name);
                    return false;
                }
                continue;
            }
            int32 NodeCount = 0;
            if (Existing == CanonicalizeNodeText(Desired, &NodeCount)) continue;
            if (!Graph->SubGraphs.IsEmpty())
            {
                Problem = FText::FromString(TEXT("Cannot replace nodes in a Blueprint graph with nested graphs: ") + Name);
                return false;
            }
            if (NodeCount <= 0 || !FGraphNodeTextFactory(*Graph).CanCreateObjectsFromText(Desired))
            {
                Problem = FText::FromString(TEXT("Blueprint graph node text cannot be imported: ") + Name);
                return false;
            }
            Pending.Add({Graph, Existing, Desired, Graph->Nodes.Num(), NodeCount});
        }

        if (!PrepareStructuredGraphs(BP, Structured, CreatingBlueprint, Problem)) return false;
        bool bChanged = !Pending.IsEmpty();
        bool bNeedsCompile = bChanged;
        for (const auto& Edit : Structured)
        {
            bChanged |= Edit.bChanged;
            bNeedsCompile |= Edit.bLogicChanged;
        }
        if (!bChanged) { bComplete = true; return true; }

        FScopedTransaction Transaction(NSLOCTEXT("BlueprintScript", "Graphs", "Sync Blueprint graphs"));
        BP.Modify();
        for (int32 Index = 0; Index < Pending.Num(); ++Index)
        {
            const FPendingGraph& Item = Pending[Index];
            Item.Graph->Modify();
            if (!ImportGraphNodes(*Item.Graph, Item.After, Item.NewNodeCount))
            {
                for (int32 RestoreIndex = 0; RestoreIndex <= Index; ++RestoreIndex)
                {
                    const FPendingGraph& Restore = Pending[RestoreIndex];
                    ImportGraphNodes(*Restore.Graph, Restore.Before, Restore.OldNodeCount);
                }
                Transaction.Cancel();
                BP.GetOutermost()->SetDirtyFlag(bWasDirty);
                Problem = FText::FromString(TEXT("Could not import every node or connection in Blueprint graph: ") + Item.Graph->GetName());
                return false;
            }
        }

        for (const auto& Edit : Structured) InstallStructuredGraph(Edit);
        if (bNeedsCompile)
        {
            TMap<UEdGraph*, TSharedPtr<FJsonObject>> ExpectedLogic;
            UEdGraph* Mismatch = nullptr;
            for (const auto& Edit : Structured)
                if (Edit.bLogicChanged && Edit.Data->HasField(TEXT("portable")))
                {
                    ExpectedLogic.Add(Edit.Graph,DescribeNativeLogic(BP,Edit));
                }
            if (!Mismatch) FKismetEditorUtilities::CompileBlueprint(&BP, EBlueprintCompileOptions::SkipGarbageCollection | EBlueprintCompileOptions::SkipSave);
            const bool bCompiled = BP.GeneratedClass && (BP.Status == BS_UpToDate || BP.Status == BS_UpToDateWithWarnings);
            if (bCompiled && !Mismatch)
                for (const auto& Pair : ExpectedLogic)
                {
                    const auto* Prepared = Structured.FindByPredicate([&](const auto& Edit){ return Edit.Graph == Pair.Key; });
                    const auto Actual = Prepared ? DescribeNativeLogic(BP,*Prepared) : nullptr;
                    if (!Actual || (Pair.Value && !FJsonValue::CompareEqual(FJsonValueObject(Pair.Value), FJsonValueObject(Actual))))
                    {
                        FString Before, After;
                        if (Pair.Value) FJsonSerializer::Serialize(Pair.Value.ToSharedRef(),TJsonWriterFactory<>::Create(&Before));
                        if (Actual) FJsonSerializer::Serialize(Actual.ToSharedRef(),TJsonWriterFactory<>::Create(&After));
                        UE_LOG(LogTemp,Verbose,TEXT("BlueprintScript: reconstructed graph %s differs. Expected %s; restored %s"),*Pair.Key->GetName(),*Before,*After);
                        Mismatch = Pair.Key;
                        break;
                    }
                }
            if (!bCompiled || Mismatch)
            {
                for (const FPendingGraph& Restore : Pending) ImportGraphNodes(*Restore.Graph, Restore.Before, Restore.OldNodeCount);
                for (const auto& Edit : Structured)
                    if (Edit.bLogicChanged)
                    {
                        Edit.Graph->Nodes = Edit.OriginalNodes;
                        Edit.Graph->SubGraphs = Edit.OriginalSubGraphs;
                    }
                RestoreTimelines();
                FKismetEditorUtilities::CompileBlueprint(&BP, EBlueprintCompileOptions::SkipSave);
                Transaction.Cancel();
                BP.GetOutermost()->SetDirtyFlag(bWasDirty);
                Problem = FText::FromString(Mismatch ? TEXT("Could not verify native graph after reconstruction: ") + Mismatch->GetName() :
                    TEXT("Blueprint compilation failed after graph import."));
                return false;
            }
        }

        for (const auto& Edit : Structured) FinishStructuredGraph(Edit);
        for (const FPendingGraph& Item : Pending) Item.Graph->NotifyGraphChanged();
        BP.MarkPackageDirty();
        bComplete = true;
        return true;
    }
}
