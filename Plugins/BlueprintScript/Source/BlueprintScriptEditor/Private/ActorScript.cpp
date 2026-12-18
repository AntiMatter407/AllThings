#include "ActorScript.h"
#include "ScriptValues.h"
#include "UObject/MetaData.h"
#include "UObject/UObjectIterator.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "ScriptVariables.h"
#include "ScriptFunctions.h"
#include "ScriptGraphs.h"
#include "ScriptComponents.h"
#include <charconv>
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/InheritableComponentHandler.h"
#include "Serialization/JsonSerializer.h"
#include <cstdlib>
#include "ScriptDocument.h"
#include "ScriptLanguage.h"
#include "ScriptBinding.h"
#include "Engine/Blueprint.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/SCS_Node.h"
#include "GameFramework/Actor.h"
#include "Components/SceneComponent.h"
#include "Misc/SecureHash.h"
#include "ScopedTransaction.h"
#include "UObject/UnrealType.h"

namespace BlueprintScript
{
    bool IsActorScript(const UBlueprint& BP)
    {
        return BP.ParentClass && BP.BlueprintType == BPTYPE_Normal;
    }

    namespace ActorFields
    {
        struct FFieldLine
        {
            FProperty* Property;
            FString Prefix;
            FString Unset;
        };

        static double Read(FProperty* P, void* O)
        {
            if (auto* B = CastField<FBoolProperty>(P)) return B->GetPropertyValue_InContainer(O);
            auto* N = CastFieldChecked<FNumericProperty>(P);
            auto* Data = N->ContainerPtrToValuePtr<void>(O);
            return N->IsInteger() ? double(N->GetSignedIntPropertyValue(Data)) : N->GetFloatingPointPropertyValue(Data);
        }

        struct FTarget
        {
            UObject* Object;
            UObject* Base;
            FProperty* P;
            bool Writable;
            USCS_Node* InheritedNode;
            FStructProperty* Transform = nullptr;
            bool Complex = false;
            TSharedPtr<Values::FPending> Pending;
            void* Container(UObject* Owner) const
            {
                return Transform ? Transform->ContainerPtrToValuePtr<void>(Owner) : Owner;
            }
        };
        using FTargets = TMap<FString,TMap<FString,FTarget>>;
        using FUpdates = TMap<FTarget*,double>;

        static FTargets Collect(const UBlueprint& BP)
        {
            FTargets Result;
            auto* Class = Cast<UBlueprintGeneratedClass>(BP.GeneratedClass);
            if (!Class) return Result;
            auto Add = [&](FString Key, UObject* O, UObject* Base, bool Writable, USCS_Node* InheritedNode = nullptr)
            {
                if (!O || !Base || !O->IsA(Base->GetClass()) || Result.Contains(Key)) return;
                auto& Group = Result.Add(Key);
                for (TFieldIterator<FProperty> It(Base->GetClass()); It; ++It)
                {
                    if (!It->HasAnyPropertyFlags(CPF_Edit) || It->ArrayDim != 1 ||
                        It->HasAnyPropertyFlags(CPF_EditConst | CPF_Config | CPF_DisableEditOnTemplate | CPF_Transient)) continue;
                    if (It->IsA<FBoolProperty>() || It->IsA<FIntProperty>() || It->IsA<FFloatProperty>() || It->IsA<FDoubleProperty>())
                        Group.Add(It->GetName(), FTarget{O, Base, *It, Writable, InheritedNode});
                    else if (auto* Struct = CastField<FStructProperty>(*It))
                    {
                        if (Values::TypeOf(Struct).IsEmpty()) continue;
                        for (TFieldIterator<FNumericProperty> Axis(Struct->Struct); Axis; ++Axis)
                            Group.Add(Struct->GetName()+TEXT(".")+Axis->GetName(),
                                FTarget{O, Base, *Axis, Writable, InheritedNode, Struct});
                    }
                    else if (!Values::TypeOf(*It).IsEmpty())
                        Group.Add(It->GetName(),FTarget{O,Base,*It,Writable,InheritedNode,nullptr,true});
                }
            };
            auto* CDO = Class->GetDefaultObject();
            auto* Parent = BP.ParentClass->GetDefaultObject();
            Add(TEXT(""), CDO, Parent, true);
            for (auto* Owner = &BP; Owner; Owner = Cast<UBlueprint>(Owner->ParentClass->ClassGeneratedBy))
            {
                if (!Owner->SimpleConstructionScript) continue;
                for (auto* Node : Owner->SimpleConstructionScript->GetAllNodes())
                {
                    if (!Node || !Node->ComponentClass) continue;
                    auto* O = Node->GetActualComponentTemplate(Class);
                    auto* Base = Owner == &BP ? Node->ComponentClass->GetDefaultObject<UActorComponent>() :
                        Node->GetActualComponentTemplate(CastChecked<UBlueprintGeneratedClass>(BP.ParentClass));
                    Add(Node->GetVariableName().ToString(), O, Base, Owner == &BP ||
                        (Base && Base->IsEditableWhenInherited() && O && (O == Base || O->IsIn(Class))),
                        Owner == &BP ? nullptr : Node);
                }
            }
            TArray<UObject*> Subs;
            Parent->GetDefaultSubobjects(Subs);
            for (auto* Base : Subs)
            {
                auto* C = Cast<UActorComponent>(Base);
                if (!C || !C->HasAnyFlags(RF_DefaultSubObject)) continue;
                auto* O = CDO->GetDefaultSubobjectByName(Base->GetFName());
                if (O && O != Base && O->IsIn(CDO)) Add(Base->GetName(), O, Base, C->IsEditableWhenInherited());
            }
            return Result;
        }

        static FString Decorator(FTargets& Targets, const FUpdates& Updates)
        {
            auto Overrides = MakeShared<FJsonObject>();
            auto Components = MakeShared<FJsonObject>();
            for (auto& Group : Targets)
            {
                auto Values = MakeShared<FJsonObject>();
                for (auto& Item : Group.Value)
                {
                    auto& T = Item.Value;
                    if (T.Complex)
                    {
                        const void* Data=T.Pending ? T.Pending->Data : T.P->ContainerPtrToValuePtr<void>(T.Object);
                        if (!T.P->Identical(Data,T.P->ContainerPtrToValuePtr<void>(T.Base)))
                            Values->SetField(Item.Key,BlueprintScript::Values::Encode(T.P,Data));
                        continue;
                    }
                    const double* Edit = Updates.Find(&T);
                    double V = Edit ? *Edit : Read(T.P,T.Container(T.Object));
                    if (V == Read(T.P,T.Container(T.Base))) continue;
                    if (T.Transform)
                    {
                        const FString Name = T.Transform->GetName();
                        if (!Values->HasField(Name)) Values->SetObjectField(Name,MakeShared<FJsonObject>());
                        Values->GetObjectField(Name)->SetNumberField(T.P->GetName(),V);
                    }
                    else if (T.P->IsA<FBoolProperty>()) Values->SetBoolField(Item.Key,V != 0);
                    else Values->SetNumberField(Item.Key,V);
                }
                if (!Values->Values.Num()) continue;
                if (Group.Key.IsEmpty()) Overrides->SetObjectField(TEXT("properties"),Values);
                else Components->SetObjectField(Group.Key,Values);
            }
            if (Components->Values.Num()) Overrides->SetObjectField(TEXT("components"),Components);
            if (!Overrides->Values.Num()) return TEXT("@BS.Blueprint()");
            FString Json;
            FJsonSerializer::Serialize(Overrides,
                TJsonWriterFactory<TCHAR,TPrettyJsonPrintPolicy<TCHAR>>::Create(&Json));
            TArray<FString> JsonLines;
            Json.ParseIntoArrayLines(JsonLines,false);
            FString Result = TEXT("@BS.Blueprint({\n\toverrides: {");
            for (int32 Index=1; Index<JsonLines.Num(); ++Index)
            {
                Result += TEXT("\n\t") + JsonLines[Index];
                if (JsonLines[Index].EndsWith(TEXT(":")) && JsonLines.IsValidIndex(Index+1) &&
                    JsonLines[Index+1].TrimStartAndEnd() == TEXT("{"))
                {
                    Result += TEXT(" {");
                    ++Index;
                }
            }
            return Result + TEXT("\n})");
        }

        static int32 BlueprintDecoratorLineCount(const TArray<FString>& Lines,int32 Start)
        {
            if (Lines[Start] == TEXT("@BS.Blueprint()")) return 1;
            for (int32 Index=Start+1; Index<Lines.Num(); ++Index)
                if (Lines[Index] == TEXT("})")) return Index-Start+1;
            return 0;
        }

        static FString WithoutGraphData(const FString& Body)
        {
            const int32 Begin = Body.Find(TEXT("\n@BS.GraphData({\n"), ESearchCase::CaseSensitive);
            if (Begin == INDEX_NONE) return Body;
            const int32 End = Body.Find(TEXT("\nexport default class "), ESearchCase::CaseSensitive, ESearchDir::FromStart, Begin);
            return End == INDEX_NONE ? Body : Body.Left(Begin) + Body.Mid(End);
        }

        static FString Describe(const UBlueprint& BP, const FString& Name, TMap<int32, FFieldLine>& Fields)
        {
            TArray<FString> Lines;
            auto Targets = Collect(BP);
            const FString Metadata = Decorator(Targets, {});
            Metadata.ParseIntoArrayLines(Lines,false);
            TArray<FString> GraphLines;
            GraphDataSource(BP).ParseIntoArrayLines(GraphLines,false);
            Lines.Append(GraphLines);
            FString ParentType = TEXT("UE.") + BP.ParentClass->GetName();
            if (auto* ParentBP = Cast<UBlueprint>(BP.ParentClass->ClassGeneratedBy))
            {
                const FString ParentFile = BoundPath(*ParentBP);
                const FString ChildFile = BoundPath(BP).IsEmpty() ? DefaultPath(BP) : BoundPath(BP);
                if (!ParentFile.IsEmpty() && !ChildFile.IsEmpty() && ParentFile != ChildFile)
                {
                    FString Module = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / ParentFile);
                    FString Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / FPaths::GetPath(ChildFile)) + TEXT("/");
                    if (FPaths::MakePathRelativeTo(Module, *Directory))
                    {
                        Module.RemoveFromEnd(TEXT(".ts"));
                        if (!Module.StartsWith(TEXT("."))) Module = TEXT("./") + Module;
                        ParentType = Name == TEXT("BSParent") ? TEXT("BSParentClass") : TEXT("BSParent");
                        Lines.Insert(TEXT("import ") + ParentType + TEXT(" from \"") + Module + TEXT("\";"),0);
                    }
                }
            }
            FString Header = TEXT("export default class ") + Name + TEXT(" extends ") + ParentType;
            TArray<FString> Interfaces;
            for (const auto& Interface : BP.ImplementedInterfaces)
            {
                if (Interface.Interface) Interfaces.Add(TEXT("UE.") + Interface.Interface->GetName());
            }
            if (Interfaces.Num()) Header += TEXT(" implements ") + FString::Join(Interfaces, TEXT(", "));
            Lines.Add(Header + TEXT(" {"));
            bool bHasMember = false;
            auto BeginMember = [&]()
            {
                if (bHasMember) Lines.Add(TEXT(""));
                bHasMember = true;
            };
            if (auto* SCS = BP.SimpleConstructionScript.Get())
            {
                TMap<USCS_Node*, FName> Parents;
                TArray<USCS_Node*> Ordered;
                TSet<USCS_Node*> Seen;
                TFunction<void(USCS_Node*)> Visit = [&](USCS_Node* Node)
                {
                    if (!Node || Seen.Contains(Node)) return;
                    Seen.Add(Node);
                    Ordered.Add(Node);
                    for (auto* Child : Node->GetChildNodes())
                    {
                        Parents.Add(Child, Node->GetVariableName());
                        Visit(Child);
                    }
                };
                for (auto* Node : SCS->GetRootNodes()) Visit(Node);
                for (auto* Node : SCS->GetAllNodes()) Visit(Node);
                for (auto* Node : Ordered)
                {
                    if (!Node || !Node->ComponentClass) continue;
                    FName Parent = Parents.FindRef(Node);
                    if (Node == SCS->GetDefaultSceneRootNode() && !Node->GetChildNodes().Num() &&
                        !Metadata.Contains(TEXT("\"") + Node->GetVariableName().ToString() + TEXT("\""))) continue;
                    BeginMember();
                    if (Parent.IsNone()) Parent = Node->ParentComponentOrVariableName;
                    TArray<FString> Options;
                    if (!Parent.IsNone()) Options.Add(TEXT("attachTo: \"") + Parent.ToString().ReplaceCharWithEscapedChar() + TEXT("\""));
                    if (!Node->AttachToName.IsNone()) Options.Add(TEXT("socket: \"") + Node->AttachToName.ToString().ReplaceCharWithEscapedChar() + TEXT("\""));
                    if (Node->ComponentClass->ClassGeneratedBy)
                        Options.Add(TEXT("classPath: \"") + Node->ComponentClass->GetPathName() + TEXT("\""));
                    const bool Root = Parent.IsNone() && Node->ComponentClass->IsChildOf(USceneComponent::StaticClass());
                    FString Annotation = Root ? TEXT("\t@BS.RootComponent(") : TEXT("\t@BS.Component(");
                    if (Options.Num()) Annotation += TEXT("{ ") + FString::Join(Options,TEXT(", ")) + TEXT(" }");
                    Lines.Add(Annotation + TEXT(")"));
                    Lines.Add(TEXT("\t") + Node->GetVariableName().ToString() + TEXT("!: UE.") + Node->ComponentClass->GetName() + TEXT(";"));
                }
            }
            UObject* Defaults = BP.GeneratedClass ? BP.GeneratedClass->GetDefaultObject() : nullptr;
            for (const auto& Var : BP.NewVariables)
            {
                auto* Prop = Defaults ? BP.GeneratedClass->FindPropertyByName(Var.VarName) : nullptr;
                FString Type, Value;
                bool Complex=false;
                if (auto* Bool = CastField<FBoolProperty>(Prop))
                {
                    Type = TEXT("boolean");
                    Value = Bool->GetPropertyValue_InContainer(Defaults) ? TEXT("true") : TEXT("false");
                }
                else if (Prop && (Prop->IsA<FIntProperty>() || Prop->IsA<FFloatProperty>() || Prop->IsA<FDoubleProperty>()))
                {
                    Type = Prop->IsA<FIntProperty>() ? TEXT("BS.int32") : Prop->IsA<FFloatProperty>() ? TEXT("BS.float") : TEXT("number");
                    auto* Num = CastFieldChecked<FNumericProperty>(Prop);
                    const void* Data = Prop->ContainerPtrToValuePtr<void>(Defaults);
                    Value = Num->IsInteger() ? LexToString(Num->GetSignedIntPropertyValue(Data))
                        : FString::Printf(TEXT("%.17g"), Num->GetFloatingPointPropertyValue(Data));
                    if (!Num->IsInteger())
                    {
                        char Buffer[64];
                        const double V = Num->GetFloatingPointPropertyValue(Data);
                        const auto Result = Prop->IsA<FFloatProperty>() ? std::to_chars(Buffer,Buffer+63,float(V))
                            : std::to_chars(Buffer,Buffer+63,V);
                        if (Result.ec == std::errc{}) { *Result.ptr = 0; Value = UTF8_TO_TCHAR(Buffer); }
                    }
                }
                else if (Prop && !(Type=Values::TypeOf(Prop)).IsEmpty())
                {
                    Complex=true;
                    Values::FPending Empty(Prop);
                    const void* Data=Prop->ContainerPtrToValuePtr<void>(Defaults);
                    if (!Prop->Identical(Data,Empty.Data)) Value=Values::Literal(Values::Encode(Prop,Data));
                }
                else
                {
                    BeginMember();
                    Lines.Add(TEXT("\t// Unsupported: ") + Var.VarName.ToString() + TEXT(" (") + Var.VarType.PinCategory.ToString() + TEXT(")"));
                    continue;
                }
                BeginMember();
                const bool Editable = !(Var.PropertyFlags & CPF_DisableEditOnInstance);
                Lines.Add(Editable ? TEXT("\t@BS.Property({ editable: true })") : TEXT("\t@BS.Property()"));
                FString Prefix = TEXT("\t") + Var.VarName.ToString() + TEXT(": ") + Type + TEXT(" = ");
                FString Unset = TEXT("\t") + Var.VarName.ToString() + TEXT("!: ") + Type + TEXT(";");
                Fields.Add(Lines.Num(), FFieldLine{Prop, Prefix, Unset});
                Lines.Add((Complex ? Value.IsEmpty() : Read(Prop, Defaults)==0) ? Unset : Prefix + Value + TEXT(";"));
            }
            return FString::Join(Lines, TEXT("\n")) + TEXT("\n");
        }

    }

    FString ActorSource(const UBlueprint& BP, const FString& Name)
    {
        TMap<int32, ActorFields::FFieldLine> Fields;
        FString Source = TEXT("import * as UE from \"ue\";\nimport { BS } from \"blueprintscript\";\n\n")
            + ActorFields::Describe(BP, Name, Fields);
        // Signatures affect persistence. Graph IDs and editor ownership do not.
        FJsonObject State;
        AddFunctionState(BP,State);
        for (const auto& Entry : State.GetArrayField(TEXT("functions")))
        {
            const auto& Row = Entry->AsObject();
            const FString Method = Row->GetStringField(TEXT("name"));
            const FString Category = Row->GetStringField(TEXT("category"));
            FString Options;
            if (!Category.IsEmpty())
            {
                FString Quoted;
                auto Writer = TJsonWriterFactory<TCHAR,TCondensedJsonPrintPolicy<TCHAR>>::Create(&Quoted);
                Writer->WriteValue(Category);
                Writer->Close();
                Options = TEXT("{ category: ")+Quoted+TEXT(" }");
            }
            TArray<FString> Args;
            for (const auto& Param : Row->GetArrayField(TEXT("parameters")))
                Args.Add(Param->AsObject()->GetStringField(TEXT("name"))+TEXT(": ")+Param->AsObject()->GetStringField(TEXT("type")));
            Source += TEXT("\n\t@BS.Function(")+Options+TEXT(")\n\t")+Method+TEXT("(")+FString::Join(Args,TEXT(", "))+
                TEXT("): ")+Row->GetStringField(TEXT("returnType"))+TEXT(" {\n\t\tthrow new Error(\"Implement ")+Method+TEXT(" in TypeScript\");\n\t}\n");
        }
        return Source + TEXT("}\n");
    }

    static const FName SourceKey(TEXT("BlueprintScript.SourceV1"));

    bool RebuildSource(UBlueprint& BP, const FString& Name, FString& Source, FText& Problem)
    {
        const FString Stored = BP.GetOutermost()->GetMetaData().GetValue(&BP,SourceKey);
        if (Stored.IsEmpty())
        {
            Source = ActorSource(BP,Name);
            if (Source.Contains(TEXT("@BS.Component(")) || Source.Contains(TEXT("@BS.RootComponent(")) ||
                Source.Contains(TEXT("overrides:")) || Source.Contains(TEXT("@BS.GraphData(")))
            {
                TMap<int32,ActorFields::FFieldLine> Fields;
                TSharedPtr<FJsonObject> Patch;
                if (!PlanSource(BP,ActorFields::Describe(BP,Name,Fields),Source,false,Patch,Problem,true)) return false;
                Source=Patch->GetStringField(TEXT("source"));
            }
            return true;
        }
        TMap<int32,ActorFields::FFieldLine> Fields;
        TSharedPtr<FJsonObject> Patch;
        if (!PlanSource(BP,ActorFields::Describe(BP,Name,Fields),Stored.Mid(2),false,Patch,Problem)) return false;
        Source = Patch->GetStringField(TEXT("source"));
        if (Stored[0]=='1') Source.ReplaceInline(TEXT("\n"),TEXT("\r\n"));
        if (Stored[1]=='1') Source.InsertAt(0,TCHAR(0xfeff));
        return true;
    }

    // Capture inheritance before changing any parent defaults. Never keep property or
    // template pointers across a structural compile. Each level reads its updated parent.
    struct FInheritedDefaults
    {
        UBlueprint* Child;
        int32 Depth;
        TMap<FString,TSet<FString>> Following;

        void Capture()
        {
            for (const auto& Group : ActorFields::Collect(*Child))
                for (const auto& Item : Group.Value)
                {
                    const auto& T=Item.Value;
                    if (T.Object==T.Base || (!Group.Key.IsEmpty() && !T.InheritedNode && !T.Base->HasAnyFlags(RF_DefaultSubObject))) continue;
                    if (T.P->Identical_InContainer(T.Container(T.Object),T.Container(T.Base)))
                        Following.FindOrAdd(Group.Key).Add(Item.Key);
                }
        }

        void Propagate(TSet<UBlueprint*>* Propagated) const
        {
            for (const auto& Group : ActorFields::Collect(*Child))
            {
                const auto* Keys=Following.Find(Group.Key);
                if (!Keys) continue;
                for (const auto& Item : Group.Value)
                {
                    const auto& T=Item.Value;
                    auto* Defaults=Child->GeneratedClass->GetDefaultObject();
                    if (!Keys->Contains(Item.Key) || T.Object==T.Base ||
                        (T.Object!=Defaults && !T.Object->IsIn(Child->GeneratedClass) && !T.Object->IsIn(Defaults))) continue;
                    void* To=T.Container(T.Object);
                    void* From=T.Container(T.Base);
                    if (T.P->Identical_InContainer(To,From)) continue;
                    T.Object->Modify();
                    T.P->CopyCompleteValue_InContainer(To,From);
                    Child->MarkPackageDirty();
                    if (Propagated) Propagated->Add(Child);
                }
            }
        }
    };

    static bool ImportLocal(UBlueprint& BP, FScriptDocument& Doc, const FString& Before, FString& After, bool& Changed)
    {
        if (!SyncActor(BP,Doc,EActorTransfer::Load,Before.IsEmpty())) return false;
        const FString Name = FPaths::GetBaseFilename(Doc.Path);
        After = ActorSource(BP,Name);
        Changed = !Before.Equals(After,ESearchCase::CaseSensitive);
        const FString Previous = BP.GetOutermost()->GetMetaData().GetValue(&BP,SourceKey);
        if (!Changed && Previous.IsEmpty()) return true;
        // Structural writers compile their changes. Reinstancing for a value edit invalidates live CDO references.
        if (Before.IsEmpty() || BP.Status == BS_Dirty) FKismetEditorUtilities::CompileBlueprint(&BP);
        if ((BP.Status != BS_UpToDate && BP.Status != BS_UpToDateWithWarnings) ||
            !After.Equals(ActorSource(BP,Name),ESearchCase::CaseSensitive))
        {
            Doc.Problem = Label(TEXT("蓝图编译失败或编译后描述发生变化。"),TEXT("Compilation failed or changed the imported Blueprint."));
            return false;
        }
        FScriptDocument Projection = Doc;
        if (!SyncActor(BP,Projection,EActorTransfer::PreviewExport)) { Doc.Problem=Projection.Problem; return false; }
        // Two prefix flags preserve CRLF and UTF-8 BOM across a missing-file rebuild.
        const FString Stored = FString::Printf(TEXT("%d%d"),Doc.UsesCRLF(),Doc.UsesBOM()) + Projection.Text;
        if (!Previous.Equals(Stored,ESearchCase::CaseSensitive))
        {
            BP.GetOutermost()->GetMetaData().SetValue(&BP,SourceKey,*Stored);
            BP.MarkPackageDirty();
            Changed = true;
        }
        return true;
    }

    bool ImportActor(UBlueprint& BP, FScriptDocument& Doc, const FString& Before, FString& After, bool& Changed,
        TSet<UBlueprint*>* Propagated)
    {
        TArray<FInheritedDefaults> Children;
        if (BP.GeneratedClass)
        {
            for (TObjectIterator<UBlueprint> It; It; ++It)
            {
                if (*It==&BP || !It->GeneratedClass || !It->ParentClass ||
                    !It->ParentClass->IsChildOf(BP.GeneratedClass) || !IsActorScript(**It)) continue;
                int32 Depth=0;
                for (UClass* C=It->ParentClass; C; C=C->GetSuperClass()) ++Depth;
                Children.Add(FInheritedDefaults{*It,Depth,{}});
                Children.Last().Capture();
            }
        }
        if (!ImportLocal(BP,Doc,Before,After,Changed)) return false;
        if (Changed)
        {
            Children.Sort([](const auto& A,const auto& B){return A.Depth<B.Depth;});
            for (const auto& Child : Children) Child.Propagate(Propagated);
        }
        return true;
    }

    bool ImportActor(UBlueprint& BP, FScriptDocument& Doc)
    {
        FString After;
        bool Changed;
        return ImportActor(BP,Doc,ActorSource(BP,FPaths::GetBaseFilename(Doc.Path)),After,Changed);
    }

    void RelocateSource(FString& Source, const UBlueprint& BP, const FString& Previous, const FString& Next)
    {
        using namespace ActorFields;
        const bool CRLF = Source.Contains(TEXT("\r\n"));
        Source.ReplaceInline(TEXT("\r\n"),TEXT("\n"));
        FString Body = Source;
        const FString Old = TEXT("export default class ") + FPaths::GetBaseFilename(Previous) + TEXT(" ");
        const FString New = TEXT("export default class ") + FPaths::GetBaseFilename(Next) + TEXT(" ");
        const int32 Declaration = Body.Find(Old,ESearchCase::CaseSensitive);
        if (Declaration >= 0 && (Declaration == 0 || Body[Declaration-1] == '\n'))
            Body = Body.Left(Declaration) + New + Body.Mid(Declaration+Old.Len());
        const int32 Parent = Body.Find(TEXT("import BSParent from "),ESearchCase::CaseSensitive);
        if (Parent >= 0 && IsActorScript(BP))
        {
            TMap<int32,FFieldLine> Fields;
            const FString Generated = Describe(BP,FPaths::GetBaseFilename(Next),Fields);
            int32 EndLine = INDEX_NONE, NewEnd = INDEX_NONE;
            if (Generated.StartsWith(TEXT("import BSParent from ")) && Body.Mid(Parent).FindChar('\n',EndLine) &&
                Generated.FindChar('\n',NewEnd))
                Body = Body.Left(Parent) + Generated.Left(NewEnd) + Body.Mid(Parent+EndLine);
        }
        Source = MoveTemp(Body);
        if (CRLF) Source.ReplaceInline(TEXT("\n"),TEXT("\r\n"));
    }

    void PreviewReflection(const UBlueprint& BP, FScriptDocument& Doc)
    {
        using namespace ActorFields;
        if (!IsActorScript(BP) || !Doc.bLoaded || Doc.Dirty() || Doc.bConflict ||
            (BP.Status != BS_UpToDate && BP.Status != BS_UpToDateWithWarnings)) return;
        const FString Name = FPaths::GetBaseFilename(Doc.Path);
        if (Doc.Text.TrimStartAndEnd().Equals(TEXT("export default class ") + Name + TEXT(" {\n}"), ESearchCase::CaseSensitive))
        {
            Doc.Text = ActorSource(BP, Name);
            return;
        }
    }

    bool SyncActor(UBlueprint& BP, FScriptDocument& Doc, EActorTransfer Direction, bool KeepBlueprintGraphs)
    {
        using namespace ActorFields;
        if (!IsActorScript(BP) || !Doc.bLoaded || Doc.bConflict || Doc.Dirty() || Doc.Path != BoundPath(BP)) return false;
        if (BP.Status != BS_UpToDate && BP.Status != BS_UpToDateWithWarnings)
        {
            Doc.Problem = Label(TEXT("请先编译蓝图。"), TEXT("Compile the Blueprint first."));
            return false;
        }
        Doc.Problem = FText::GetEmpty();
        FString Name = FPaths::GetBaseFilename(Doc.Path);
        for (TCHAR& Ch : Name) if (!FChar::IsAlnum(Ch) && Ch != TEXT('_')) Ch = TEXT('_');
        auto Write = [&](FString Source)
        {
            if (Direction == EActorTransfer::Load) return true;
            Doc.Text = MoveTemp(Source);
            if (Direction == EActorTransfer::PreviewExport) return true;
            if (!Doc.Dirty() || Doc.Save()) return true;
            Doc.Text = Doc.Baseline;
            return false;
        };
        const FString Trimmed = Doc.Text.TrimStartAndEnd();
        if (Trimmed.IsEmpty() || Trimmed == TEXT("export default class ") + Name + TEXT(" {\n}"))
        {
            if (Direction == EActorTransfer::Load || !Write(ActorSource(BP, Name))) return false;
            TMap<int32,FFieldLine> Initial;
            Doc.SyncedBody = Describe(BP,Name,Initial);
            return true;
        }

        auto Reject = [&]()
        {
            Doc.Problem = Label(TEXT("同步已取消。请检查双向冲突或不支持的修改。"),
                TEXT("Sync cancelled. Check conflicting edits or unsupported changes."));
            return false;
        };
        TMap<int32,FFieldLine> Fields;
        const FString Current = Describe(BP,Name,Fields);
        const bool Pending = !Doc.RenameInput.IsEmpty() && Doc.RenameInput.Equals(Doc.Text,ESearchCase::CaseSensitive);
        const FString& InputSource = Pending ? Doc.RenameOutput : Doc.Text;
        auto Export = [&](const FString& Body)
        {
            TSharedPtr<FJsonObject> Patch;
            if (!PlanSource(BP,Body,InputSource,false,Patch,Doc.Problem)) return false;
            if (!Write(Patch->GetStringField(TEXT("source")))) return false;
            if (Direction != EActorTransfer::PreviewExport)
            {
                Doc.SyncedBody = Body;
                Doc.RenameInput.Reset();
                Doc.RenameOutput.Reset();
                RememberVariables(BP);
                RememberFunctions(BP,nullptr,nullptr,false,true);
            }
            return true;
        };
        if (Direction == EActorTransfer::Export || Direction == EActorTransfer::PreviewExport) return Export(Current);
        bool bKeepBlueprintGraphs = KeepBlueprintGraphs;
        if (Direction == EActorTransfer::Compare && !Doc.SyncedBody.IsEmpty() &&
            !Current.Equals(Doc.SyncedBody,ESearchCase::CaseSensitive))
        {
            TSharedPtr<FJsonObject> Check;
            if (!PlanSource(BP,Doc.SyncedBody,Doc.Text,true,Check,Doc.Problem) ||
                Check->GetBoolField(TEXT("structure")) || Check->GetBoolField(TEXT("graphChanged")) ||
                Check->GetBoolField(TEXT("graphDataChanges"))) return Reject();
            if (!Check->HasField(TEXT("overrides")) &&
                Check->GetStringField(TEXT("body")).Equals(Doc.SyncedBody,ESearchCase::CaseSensitive)) return Export(Current);
            // Compilation may refresh graph references while the script edits a default value.
            bKeepBlueprintGraphs = WithoutGraphData(Current).Equals(WithoutGraphData(Doc.SyncedBody), ESearchCase::CaseSensitive);
            if (!bKeepBlueprintGraphs) return Reject();
        }
        TSharedPtr<FJsonObject> Plan;
        if (!PlanSource(BP,Current,InputSource,true,Plan,Doc.Problem,false,bKeepBlueprintGraphs)) return false;
        if (Plan->GetBoolField(TEXT("graphChanged")))
        {
            if (!ApplyComponents(BP,Plan->GetArrayField(TEXT("nodes")),Doc.Problem)) return false;
            TMap<int32,FFieldLine> NewFields;
            const FString Next = Describe(BP,Name,NewFields);
            TSharedPtr<FJsonObject> Check;
            const FString Normalized = Plan->GetStringField(TEXT("normalized"));
            if (!PlanSource(BP,Next,Normalized,true,Check,Doc.Problem) || Check->GetBoolField(TEXT("graphChanged")))
                return Reject();
            Doc.RenameInput = Doc.Text;
            Doc.RenameOutput = Normalized;
            RememberVariables(BP);
            if (!SyncActor(BP,Doc,EActorTransfer::Load)) return false;
            return Direction!=EActorTransfer::Compare || SyncActor(BP,Doc,EActorTransfer::Export);
        }
        if (Plan->GetBoolField(TEXT("functionChanges")))
        {
            const auto& FunctionRows = Plan->GetArrayField(TEXT("functions"));
            const auto& RemovedFunctions = Plan->GetArrayField(TEXT("removedFunctions"));
            if (!ApplyScriptFunctions(BP,FunctionRows,RemovedFunctions,
                Doc.SyncedBody.IsEmpty() || Doc.SyncedBody.Equals(Current,ESearchCase::CaseSensitive),Doc.Problem)) return false;
            TMap<int32,FFieldLine> NewFields;
            FString Next = Describe(BP,Name,NewFields);
            TSharedPtr<FJsonObject> Check;
            FString Normalized = Plan->GetStringField(TEXT("normalized"));
            if (Plan->GetBoolField(TEXT("graphDataChanges")))
            {
                if (!PlanSource(BP,Next,Normalized,true,Check,Doc.Problem) ||
                    !Check->GetBoolField(TEXT("graphDataChanges")) ||
                    !ApplyScriptGraphs(BP,Check->GetArrayField(TEXT("graphs")),Doc.Problem)) return Reject();
                Next = Describe(BP,Name,NewFields);
                if (!PlanSource(BP,Next,Normalized,false,Check,Doc.Problem)) return Reject();
                Normalized = Check->GetStringField(TEXT("source"));
            }
            else
            {
                if (!PlanSource(BP,Next,Normalized,false,Check,Doc.Problem)) return Reject();
                Normalized = Check->GetStringField(TEXT("source"));
            }
            Doc.RenameInput = Doc.Text;
            Doc.RenameOutput = Normalized;
            RememberVariables(BP);
            RememberFunctions(BP,&FunctionRows,&RemovedFunctions);
            if (!SyncActor(BP,Doc,EActorTransfer::Load)) return false;
            return Direction!=EActorTransfer::Compare || SyncActor(BP,Doc,EActorTransfer::Export);
        }
        if (Plan->GetBoolField(TEXT("graphDataChanges")))
        {
            const FString Normalized = Plan->GetStringField(TEXT("normalized"));
            if (!ApplyScriptGraphs(BP,Plan->GetArrayField(TEXT("graphs")),Doc.Problem)) return false;
            TMap<int32,FFieldLine> NewFields;
            const FString Next = Describe(BP,Name,NewFields);
            TSharedPtr<FJsonObject> Check;
            if (!PlanSource(BP,Next,Normalized,false,Check,Doc.Problem)) return Reject();
            Doc.RenameInput = Doc.Text;
            Doc.RenameOutput = Check->GetStringField(TEXT("source"));
            RememberVariables(BP);
            RememberFunctions(BP);
            if (!SyncActor(BP,Doc,EActorTransfer::Load)) return false;
            return Direction!=EActorTransfer::Compare || SyncActor(BP,Doc,EActorTransfer::Export);
        }
        if (Plan->GetBoolField(TEXT("structure")))
        {
            if (!ApplyScriptVariables(BP,Plan->GetArrayField(TEXT("rows")),
                Doc.SyncedBody.IsEmpty() || Doc.SyncedBody.Equals(Current,ESearchCase::CaseSensitive),Doc.Problem)) return false;
            TMap<int32,FFieldLine> NewFields;
            Doc.SyncedBody = Describe(BP,Name,NewFields);
            RememberVariables(BP);
            RememberFunctions(BP);
            return Direction == EActorTransfer::Load || Export(Doc.SyncedBody);
        }
        const FString Old = Plan->GetStringField(TEXT("body"));
        const bool bOverridesChanged = Plan->HasField(TEXT("overrides"));
        if (!bOverridesChanged && Current.Equals(Old,ESearchCase::CaseSensitive))
        {
            Doc.SyncedBody = Current;
            const FString Normalized = Plan->GetStringField(TEXT("normalized"));
            if (!Normalized.Equals(Doc.Text,ESearchCase::CaseSensitive))
            {
                Doc.RenameInput = Doc.Text;
                Doc.RenameOutput = Normalized;
            }
            RememberVariables(BP);
            const auto& FunctionRows = Plan->GetArrayField(TEXT("functions"));
            const auto& RemovedFunctions = Plan->GetArrayField(TEXT("removedFunctions"));
            RememberFunctions(BP,&FunctionRows,&RemovedFunctions);
            return true;
        }
        TArray<FString> Before, After;
        Current.ParseIntoArray(Before,TEXT("\n"),false);
        Old.ParseIntoArray(After,TEXT("\n"),false);
        if (Before.IsEmpty() || Before.Num() != After.Num()) return Reject();
        TMap<FProperty*, double> Edits;
        TArray<TSharedPtr<Values::FPending>> ComplexEdits;
        auto Targets = Collect(BP);
        FUpdates Updates;
        if (bOverridesChanged)
        {
            const TSharedPtr<FJsonObject>* Root = nullptr;
            if (!Plan->TryGetObjectField(TEXT("overrides"),Root) || !Root->IsValid()) return Reject();
            TMap<FString,TSharedPtr<FJsonObject>> Groups;
            for (const auto& Pair : (*Root)->Values)
            {
                if (Pair.Value->Type != EJson::Object) return Reject();
                if (Pair.Key == TEXT("properties")) Groups.Add(TEXT(""), Pair.Value->AsObject());
                else if (Pair.Key == TEXT("components"))
                {
                    for (auto& C : Pair.Value->AsObject()->Values)
                    {
                        if (C.Key.IsEmpty() || C.Value->Type != EJson::Object || !Targets.Contains(*C.Key)) return Reject();
                        Groups.Add(*C.Key,C.Value->AsObject());
                    }
                }
                else return Reject();
            }
            for (auto& Group : Targets)
            {
                auto Values = Groups.FindRef(Group.Key);
                TMap<FString,TSharedPtr<FJsonValue>> Inputs;
                if (Values) for (const auto& Pair : Values->Values)
                {
                    const FString FieldName(*Pair.Key);
                    if (FieldName.Contains(TEXT("."))) return Reject();
                    if (Pair.Value->Type == EJson::Object && !Group.Value.Contains(FieldName))
                    {
                        const auto& Axes = Pair.Value->AsObject()->Values;
                        if (Axes.IsEmpty()) return Reject();
                        for (const auto& Axis : Axes)
                        {
                            const FString Key = FieldName+TEXT(".")+*Axis.Key;
                            if (!Group.Value.Contains(Key)) return Reject();
                            Inputs.Add(Key,Axis.Value);
                        }
                    }
                    else
                    {
                        if (!Group.Value.Contains(FieldName)) return Reject();
                        Inputs.Add(FieldName,Pair.Value);
                    }
                }
                for (auto& Item : Group.Value)
                {
                    auto& T = Item.Value;
                    if (T.Complex)
                    {
                        auto Temp=MakeShared<BlueprintScript::Values::FPending>(T.P);
                        if (!Temp->Parse(Inputs.FindRef(Item.Key),T.P->ContainerPtrToValuePtr<void>(T.Base))) return Reject();
                        if (T.P->Identical(Temp->Data,T.P->ContainerPtrToValuePtr<void>(T.Object))) continue;
                        if (!T.Writable || (T.Object==T.Base && !T.InheritedNode)) return Reject();
                        T.Pending=Temp;
                        Updates.Add(&T,0);
                        continue;
                    }
                    double V = Read(T.P,T.Container(T.Base));
                    if (auto Input = Inputs.FindRef(Item.Key))
                    {
                        if (T.P->IsA<FBoolProperty>())
                        {
                            if (Input->Type != EJson::Boolean) return Reject();
                            V = Input->AsBool();
                        }
                        else
                        {
                            if (Input->Type != EJson::Number) return Reject();
                            V = Input->AsNumber();
                            if (!FMath::IsFinite(V)) return Reject();
                            if (T.P->IsA<FIntProperty>() && (V < MIN_int32 || V > MAX_int32 || int32(V) != V)) return Reject();
                            if (T.P->IsA<FFloatProperty>()) { if (FMath::Abs(V) > MAX_flt) return Reject(); V = float(V); }
                        }
                    }
                    if (V == Read(T.P,T.Container(T.Object))) continue;
                    if (!T.Writable || (T.Object == T.Base && !T.InheritedNode)) return Reject();
                    Updates.Add(&T,V);
                }
            }
        }
        for (int32 I = 0; I < Before.Num(); ++I)
        {
            if (Before[I].Equals(After[I], ESearchCase::CaseSensitive)) continue;
            const auto* Field = Fields.Find(I);
            if (Field && !Field->Property->IsA<FNumericProperty>() && !Field->Property->IsA<FBoolProperty>())
            {
                const auto& Rows=Plan->GetArrayField(TEXT("rows"));
                const auto* Row=Rows.FindByPredicate([&](const auto& R){
                    return R->AsObject()->GetStringField(TEXT("name"))==Field->Property->GetName();
                });
                auto Temp=MakeShared<Values::FPending>(Field->Property);
                if (!Row || !Temp->Parse((*Row)->AsObject()->TryGetField(TEXT("value")))) return Reject();
                ComplexEdits.Add(Temp);
                continue;
            }
            if (Field && After[I].Equals(Field->Unset, ESearchCase::CaseSensitive))
            {
                Edits.Add(Field->Property,0);
                continue;
            }
            if (!Field || !After[I].StartsWith(Field->Prefix, ESearchCase::CaseSensitive) || !After[I].EndsWith(TEXT(";"))) return Reject();
            const FString Literal = After[I].Mid(Field->Prefix.Len()).LeftChop(1);
            double Value = 0;
            if (Field->Property->IsA<FBoolProperty>())
            {
                if (Literal.Equals(TEXT("true"), ESearchCase::CaseSensitive)) Value = 1;
                else if (!Literal.Equals(TEXT("false"), ESearchCase::CaseSensitive)) return Reject();
            }
            else
            {
                FTCHARToUTF8 Bytes(*Literal);
                char* Tail = nullptr;
                Value = std::strtod(Bytes.Get(), &Tail);
                if (Literal.IsEmpty() || Tail != Bytes.Get() + Bytes.Length() || !FMath::IsFinite(Value)) return Reject();
                if (Field->Property->IsA<FIntProperty>() && (Value < MIN_int32 || Value > MAX_int32 || int32(Value) != Value)) return Reject();
                if (Field->Property->IsA<FFloatProperty>() && FMath::Abs(Value) > MAX_flt) return Reject();
                if (Field->Property->IsA<FFloatProperty>()) Value = float(Value);
                After[I] = Field->Prefix + (Field->Property->IsA<FIntProperty>() ? LexToString(int32(Value))
                    : FString::Printf(TEXT("%.17g"), Value)) + TEXT(";");
            }
            if (Value == 0) After[I] = Field->Unset;
            Edits.Add(Field->Property, Value);
        }
        if (!Edits.Num() && !Updates.Num() && !ComplexEdits.Num()) return Export(Current);
        if (bOverridesChanged)
        {
            const int32 Start = Before[0].StartsWith(TEXT("import ")) ? 1 : 0;
            if (!Before.IsValidIndex(Start)) return Reject();
            const int32 Count = BlueprintDecoratorLineCount(Before,Start);
            if (Count == 0) return Reject();
            After.RemoveAt(Start,Count,EAllowShrinking::No);
            After.Insert(Decorator(Targets,Updates),Start);
        }
        // Commit the new baseline before touching the CDO. A disk conflict must leave UE unchanged.
        UObject* Defaults = BP.GeneratedClass->GetDefaultObject();
        auto Assign = [](void* Target, FProperty* P, double V)
        {
            if (auto* B = CastField<FBoolProperty>(P)) B->SetPropertyValue_InContainer(Target, V != 0);
            else if (auto* N = CastField<FNumericProperty>(P))
            {
                void* Data = P->ContainerPtrToValuePtr<void>(Target);
                if (N->IsInteger()) N->SetIntPropertyValue(Data, int64(V));
                else N->SetFloatingPointPropertyValue(Data, V);
            }
        };
        FScopedTransaction Transaction(NSLOCTEXT("BlueprintScript", "Defaults", "Sync Actor defaults"));
        BP.Modify(false);
        UInheritableComponentHandler* Handler = nullptr;
        TArray<USCS_Node*> Created;
        TMap<USCS_Node*, FTarget*> Touched;
        auto Cancel = [&]()
        {
            for (auto* Node : Created) Handler->RemoveOverridenComponentTemplate(FComponentKey(Node));
            Transaction.Cancel();
            return false;
        };
        for (auto& Edit : Updates)
        {
            auto& T = *Edit.Key;
            if (!T.InheritedNode) continue;
            if (!Handler)
            {
                BP.GeneratedClass->Modify(false);
                Handler = BP.GetInheritableComponentHandler(true);
                if (!Handler) { Cancel(); return Reject(); }
                Handler->Modify(false);
            }
            const FComponentKey Key(T.InheritedNode);
            auto* Local = Handler->GetOverridenComponentTemplate(Key);
            if (!Local)
            {
                Local = Handler->CreateOverridenComponentTemplate(Key);
                if (Local) Created.Add(T.InheritedNode);
            }
            if (!Local || Local == T.Base || !Local->IsIn(BP.GeneratedClass) || Local->GetClass() != T.Base->GetClass())
            {
                Cancel();
                return Reject();
            }
            T.Object = Local;
            Touched.Add(T.InheritedNode, &T);
        }
        if (Direction == EActorTransfer::Compare && !Export(FString::Join(After, TEXT("\n")))) return Cancel();
        Defaults->Modify();
        Defaults->PreEditChange(static_cast<FProperty*>(nullptr));
        for (auto& Edit : Edits) Assign(Defaults, Edit.Key, Edit.Value);
        for (const auto& Edit : ComplexEdits) Edit->Apply(Defaults);
        for (auto& Edit : Updates)
        {
            Edit.Key->Object->Modify();
            if (Edit.Key->Pending) Edit.Key->Pending->Apply(Edit.Key->Object);
            else Assign(Edit.Key->Container(Edit.Key->Object), Edit.Key->P, Edit.Value);
        }
        // Preserve unrelated overrides, including properties outside the script schema.
        for (const auto& Pair : Touched)
        {
            const auto& T = *Pair.Value;
            bool Equal = true;
            for (TFieldIterator<FProperty> It(T.Object->GetClass()); It && Equal; ++It)
            {
                if (It->HasAnyPropertyFlags(CPF_Transient | CPF_DuplicateTransient)) continue;
                for (int32 I = 0; I < It->ArrayDim && Equal; ++I)
                    Equal = It->Identical_InContainer(T.Object, T.Base, I);
            }
            if (Equal) Handler->RemoveOverridenComponentTemplate(FComponentKey(Pair.Key));
        }
        Defaults->PostEditChange();
        TMap<int32,FFieldLine> FinalFields;
        Doc.SyncedBody = Describe(BP,Name,FinalFields);
        RememberVariables(BP);
        BP.MarkPackageDirty();
        return true;
    }
}
