#include "ScriptGraphs.h"
#include "StructuredGraphs.h"
#include "ScriptComponents.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphUtilities.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Factories.h"
#include "K2Node_Composite.h"
#include "K2Node_FunctionEntry.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "ScopedTransaction.h"
#include "Serialization/JsonSerializer.h"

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
            if (Kind == TEXT("macro") || Kind == TEXT("subgraph") || !CaptureStructuredGraph(BP, Graph, *Data))
            {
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
                if (Child) CaptureGraphTree(BP, *Child, ChildPath, Result, Seen);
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
        for (const TSharedPtr<FJsonValue>& Value : Graphs)
        {
            if (!Value.IsValid() || Value->Type != EJson::Object)
            {
                Problem = FText::FromString(TEXT("Invalid Blueprint graph data."));
                return false;
            }
            const FJsonObject& Data = *Value->AsObject();
            const FString Kind = Data.GetStringField(TEXT("kind"));
            const FString Name = Data.GetStringField(TEXT("name"));
            FString Desired;
            const TSharedPtr<FJsonObject>* Nodes = nullptr;
            const bool bStructured = Data.TryGetObjectField(TEXT("nodes"), Nodes);
            if (Name.IsEmpty() || (!bStructured && !Data.TryGetStringField(TEXT("nodes"), Desired)))
            {
                Problem = FText::FromString(TEXT("Blueprint graph data requires a name and nodes."));
                return false;
            }

            UEdGraph* Graph = FindGraph(BP, Data);
            if (!Graph && CreatingBlueprint && Kind == TEXT("event") && !Data.HasField(TEXT("parent")) &&
                !FindObject<UEdGraph>(&BP, *Name))
            {
                Graph = FBlueprintEditorUtils::CreateNewGraph(&BP, *Name, UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
                if (Graph) FBlueprintEditorUtils::AddUbergraphPage(&BP, Graph);
            }
            if (!Graph && CreatingBlueprint) Graph = CreateInheritedFunctionGraph(BP, Data, Name, Kind);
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
                if (!ActualOwner || ActualOwner != GraphOwner(Owner))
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
        if (!bChanged) return true;

        FScopedTransaction Transaction(NSLOCTEXT("BlueprintScript", "Graphs", "Sync Blueprint graphs"));
        const bool bWasDirty = BP.GetOutermost()->IsDirty();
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
            FKismetEditorUtilities::CompileBlueprint(&BP, EBlueprintCompileOptions::SkipGarbageCollection | EBlueprintCompileOptions::SkipSave);
            if (!BP.GeneratedClass || (BP.Status != BS_UpToDate && BP.Status != BS_UpToDateWithWarnings))
            {
                for (const FPendingGraph& Restore : Pending) ImportGraphNodes(*Restore.Graph, Restore.Before, Restore.OldNodeCount);
                for (const auto& Edit : Structured)
                    if (Edit.bLogicChanged) Edit.Graph->Nodes = Edit.OriginalNodes;
                FKismetEditorUtilities::CompileBlueprint(&BP, EBlueprintCompileOptions::SkipSave);
                Transaction.Cancel();
                BP.GetOutermost()->SetDirtyFlag(bWasDirty);
                Problem = FText::FromString(TEXT("Blueprint compilation failed after graph import."));
                return false;
            }
        }

        for (const auto& Edit : Structured) FinishStructuredGraph(Edit);
        for (const FPendingGraph& Item : Pending) Item.Graph->NotifyGraphChanged();
        BP.MarkPackageDirty();
        return true;
    }
}
