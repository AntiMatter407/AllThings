#include "ActorScript.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/InheritableComponentHandler.h"
#include "Serialization/JsonSerializer.h"
#include "Policies/CondensedJsonPrintPolicy.h"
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

namespace ScriptBlueprint
{
    bool IsActorScript(const UBlueprint& BP)
    {
        return BP.ParentClass && BP.BlueprintType == BPTYPE_Normal;
    }

    namespace ActorFields
    {
        static const FString Begin = TEXT("// <SB.Actor> ");
        static const FString End = TEXT("    // </SB.Actor>\n");

        struct FFieldLine
        {
            FProperty* Property;
            FString Prefix;
            FString Unset;
        };

        static double Read(FProperty* P, UObject* O)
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
                    const double* Edit = Updates.Find(&T);
                    double V = Edit ? *Edit : Read(T.P,T.Object);
                    if (V == Read(T.P,T.Base)) continue;
                    if (T.P->IsA<FBoolProperty>()) Values->SetBoolField(Item.Key,V != 0);
                    else Values->SetNumberField(Item.Key,V);
                }
                if (!Values->Values.Num()) continue;
                if (Group.Key.IsEmpty()) Overrides->SetObjectField(TEXT("properties"),Values);
                else Components->SetObjectField(Group.Key,Values);
            }
            if (Components->Values.Num()) Overrides->SetObjectField(TEXT("components"),Components);
            if (!Overrides->Values.Num()) return TEXT("@SB.Blueprint()");
            FString Json;
            FJsonSerializer::Serialize(Overrides,TJsonWriterFactory<TCHAR,TCondensedJsonPrintPolicy<TCHAR>>::Create(&Json));
            return TEXT("@SB.Blueprint({ overrides: ") + Json + TEXT(" })");
        }

        static FString Describe(const UBlueprint& BP, const FString& Name, TMap<int32, FFieldLine>& Fields)
        {
            TArray<FString> Lines;
            auto Targets = Collect(BP);
            const FString Metadata = Decorator(Targets, {});
            Lines.Add(Metadata);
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
                        ParentType = Name == TEXT("SBParent") ? TEXT("SBParentClass") : TEXT("SBParent");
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
                    if (Parent.IsNone()) Parent = Node->ParentComponentOrVariableName;
                    if (!Parent.IsNone())
                        Lines.Add(TEXT("    @SB.Component({ attachTo: \"") + Parent.ToString() + TEXT("\" })"));
                    else
                        Lines.Add(Node->ComponentClass->IsChildOf(USceneComponent::StaticClass())
                            ? TEXT("    @SB.RootComponent()") : TEXT("    @SB.Component()"));
                    Lines.Add(TEXT("    ") + Node->GetVariableName().ToString() + TEXT("!: UE.") + Node->ComponentClass->GetName() + TEXT(";"));
                }
            }
            UObject* Defaults = BP.GeneratedClass ? BP.GeneratedClass->GetDefaultObject() : nullptr;
            for (const auto& Var : BP.NewVariables)
            {
                auto* Prop = Defaults ? BP.GeneratedClass->FindPropertyByName(Var.VarName) : nullptr;
                FString Type, Value;
                if (auto* Bool = CastField<FBoolProperty>(Prop))
                {
                    Type = TEXT("boolean");
                    Value = Bool->GetPropertyValue_InContainer(Defaults) ? TEXT("true") : TEXT("false");
                }
                else if (Prop && (Prop->IsA<FIntProperty>() || Prop->IsA<FFloatProperty>() || Prop->IsA<FDoubleProperty>()))
                {
                    Type = Prop->IsA<FIntProperty>() ? TEXT("SB.int32") : Prop->IsA<FFloatProperty>() ? TEXT("SB.float") : TEXT("number");
                    auto* Num = CastFieldChecked<FNumericProperty>(Prop);
                    const void* Data = Prop->ContainerPtrToValuePtr<void>(Defaults);
                    Value = Num->IsInteger() ? LexToString(Num->GetSignedIntPropertyValue(Data))
                        : FString::Printf(TEXT("%.17g"), Num->GetFloatingPointPropertyValue(Data));
                }
                else
                {
                    Lines.Add(TEXT("    // Unsupported: ") + Var.VarName.ToString() + TEXT(" (") + Var.VarType.PinCategory.ToString() + TEXT(")"));
                    continue;
                }
                Lines.Add((Var.PropertyFlags & CPF_DisableEditOnInstance) ? TEXT("    @SB.Property()") : TEXT("    @SB.Property({ editable: true })"));
                FString Prefix = TEXT("    ") + Var.VarName.ToString() + TEXT(": ") + Type + TEXT(" = ");
                FString Unset = TEXT("    ") + Var.VarName.ToString() + TEXT("!: ") + Type + TEXT(";");
                Fields.Add(Lines.Num(), FFieldLine{Prop, Prefix, Unset});
                Lines.Add(Read(Prop, Defaults) == 0 ? Unset : Prefix + Value + TEXT(";"));
            }
            return FString::Join(Lines, TEXT("\n")) + TEXT("\n");
        }

        static FString Fingerprint(const FString& Body)
        {
            FTCHARToUTF8 Bytes(*Body);
            return FMD5::HashBytes(reinterpret_cast<const uint8*>(Bytes.Get()), Bytes.Length());
        }

        static FString Block(const FString& Body)
        {
            return Begin + Fingerprint(Body) + TEXT("\n") + Body + End;
        }
    }

    FString ActorSource(const UBlueprint& BP, const FString& Name)
    {
        TMap<int32, ActorFields::FFieldLine> Fields;
        return TEXT("import * as UE from \"ue\";\nimport { SB } from \"scriptblueprint\";\n\n")
            + ActorFields::Block(ActorFields::Describe(BP, Name, Fields)) + TEXT("}\n");
    }

    void RelocateSource(FString& Source, const UBlueprint& BP, const FString& Previous, const FString& Next)
    {
        using namespace ActorFields;
        const bool CRLF = Source.Contains(TEXT("\r\n"));
        Source.ReplaceInline(TEXT("\r\n"),TEXT("\n"));
        const int32 Start = Source.Find(Begin,ESearchCase::CaseSensitive);
        const int32 Stop = Source.Find(End,ESearchCase::CaseSensitive);
        const int32 BodyStart = Start + Begin.Len() + 33;
        const bool Managed = Start >= 0 && Stop >= BodyStart;
        FString Body = Managed ? Source.Mid(BodyStart,Stop-BodyStart) : Source;
        const bool Clean = Managed && Fingerprint(Body) == Source.Mid(Start+Begin.Len(),32);
        const FString Old = TEXT("export default class ") + FPaths::GetBaseFilename(Previous) + TEXT(" ");
        const FString New = TEXT("export default class ") + FPaths::GetBaseFilename(Next) + TEXT(" ");
        const int32 Declaration = Body.Find(Old,ESearchCase::CaseSensitive);
        if (Declaration >= 0 && (Declaration == 0 || Body[Declaration-1] == '\n'))
            Body = Body.Left(Declaration) + New + Body.Mid(Declaration+Old.Len());
        if (Managed && Body.StartsWith(TEXT("import SBParent from ")) && IsActorScript(BP))
        {
            TMap<int32,FFieldLine> Fields;
            const FString Generated = Describe(BP,FPaths::GetBaseFilename(Next),Fields);
            int32 ExistingEnd, NewEnd;
            if (Generated.StartsWith(TEXT("import SBParent from ")) && Body.FindChar('\n',ExistingEnd) && Generated.FindChar('\n',NewEnd))
                Body = Generated.Left(NewEnd) + Body.Mid(ExistingEnd);
        }
        if (Clean) Source = Source.Left(Start) + Block(Body) + Source.Mid(Stop+End.Len());
        else if (Managed) Source = Source.Left(BodyStart) + Body + Source.Mid(Stop);
        else Source = MoveTemp(Body);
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
        const int32 Start = Doc.Text.Find(Begin, ESearchCase::CaseSensitive);
        const int32 Stop = Doc.Text.Find(End, ESearchCase::CaseSensitive);
        const int32 Body = Start + Begin.Len() + 33;
        if (Start < 0 || Stop < Body ||
            Start != Doc.Text.Find(Begin, ESearchCase::CaseSensitive, ESearchDir::FromEnd) ||
            Stop != Doc.Text.Find(End, ESearchCase::CaseSensitive, ESearchDir::FromEnd)) return;
        const FString Old = Doc.Text.Mid(Body, Stop - Body);
        if (!Doc.Text.Mid(Start, Stop + End.Len() - Start).Equals(Block(Old), ESearchCase::CaseSensitive)) return;
        TMap<int32, FFieldLine> Fields;
        const FString Description = Describe(BP, Name, Fields);
        if (Old.Contains(TEXT(" (reflection) ---")) && Description != Old)
            Doc.Text = Doc.Text.Left(Start) + Block(Description) + Doc.Text.Mid(Stop + End.Len());
    }

    bool SyncActor(UBlueprint& BP, FScriptDocument& Doc, EActorTransfer Direction)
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
            if (!Doc.Dirty() || Doc.Save()) return true;
            Doc.Text = Doc.Baseline;
            return false;
        };
        const FString Trimmed = Doc.Text.TrimStartAndEnd();
        if (Trimmed.IsEmpty() || Trimmed == TEXT("export default class ") + Name + TEXT(" {\n}"))
            return Direction != EActorTransfer::Load && Write(ActorSource(BP, Name));

        auto Reject = [&]()
        {
            Doc.Problem = Label(TEXT("同步已取消。请检查结构标记、双向冲突或不支持的修改。"),
                TEXT("Sync cancelled. Check markers, conflicting edits or unsupported changes."));
            return false;
        };
        const int32 Start = Doc.Text.Find(Begin, ESearchCase::CaseSensitive);
        const int32 Stop = Doc.Text.Find(End, ESearchCase::CaseSensitive);
        if (Start < 0 || Stop < Start || Start != Doc.Text.Find(Begin, ESearchCase::CaseSensitive, ESearchDir::FromEnd)
            || Stop != Doc.Text.Find(End, ESearchCase::CaseSensitive, ESearchDir::FromEnd)) return Reject();
        const int32 Offset = Start + Begin.Len();
        const int32 BodyStart = Offset + 33;
        if (Stop < BodyStart || Doc.Text[BodyStart-1] != '\n') return Reject();
        const FString Hash = Doc.Text.Mid(Offset, 32);
        const FString Old = Doc.Text.Mid(BodyStart, Stop - BodyStart);
        TMap<int32, FFieldLine> Fields;
        const FString Current = Describe(BP, Name, Fields);
        auto Replace = [&](const FString& Body)
        {
            return Write(Doc.Text.Left(Start) + Block(Body) + Doc.Text.Mid(Stop + End.Len()));
        };
        if (Direction == EActorTransfer::Export || Current.Equals(Old, ESearchCase::CaseSensitive)) return Replace(Current);
        if (Direction == EActorTransfer::Compare)
        {
            if (Hash == Fingerprint(Old)) return Replace(Current);
            if (Hash != Fingerprint(Current)) return Reject();
        }

        TArray<FString> Before, After;
        Current.ParseIntoArray(Before, TEXT("\n"), false);
        Old.ParseIntoArray(After, TEXT("\n"), false);
        if (Before.IsEmpty() || After.IsEmpty()) return Reject();
        if (Before.Num() != After.Num()) return Reject();
        TMap<FProperty*, double> Edits;
        auto Targets = Collect(BP);
        FUpdates Updates;
        const int32 DecoratorLine = Before[0].StartsWith(TEXT("import ")) ? 1 : 0;
        if (DecoratorLine && !Before[0].Equals(After[0], ESearchCase::CaseSensitive)) return Reject();
        if (!Before[DecoratorLine].Equals(After[DecoratorLine], ESearchCase::CaseSensitive))
        {
            FString Json = After[DecoratorLine];
            if (Json == TEXT("@SB.Blueprint()")) Json = TEXT("{}");
            else if (!Json.RemoveFromStart(TEXT("@SB.Blueprint({ overrides: ")) || !Json.RemoveFromEnd(TEXT(" })"))) return Reject();
            TSharedPtr<FJsonObject> Root;
            if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root) return Reject();
            TMap<FString,TSharedPtr<FJsonObject>> Groups;
            for (auto& Pair : Root->Values)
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
                if (Values) for (auto& Pair : Values->Values) if (!Group.Value.Contains(*Pair.Key)) return Reject();
                for (auto& Item : Group.Value)
                {
                    auto& T = Item.Value;
                    double V = Read(T.P,T.Base);
                    if (auto Input = Values ? Values->TryGetField(Item.Key) : nullptr)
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
                    if (V == Read(T.P,T.Object)) continue;
                    if (!T.Writable || (T.Object == T.Base && !T.InheritedNode)) return Reject();
                    Updates.Add(&T,V);
                }
            }
            After[DecoratorLine] = Decorator(Targets,Updates);
        }
        for (int32 I = DecoratorLine + 1; I < Before.Num(); ++I)
        {
            if (Before[I].Equals(After[I], ESearchCase::CaseSensitive)) continue;
            const auto* Field = Fields.Find(I);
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
        if (!Edits.Num() && !Updates.Num()) return Replace(Current);
        // Commit the new baseline before touching the CDO. A disk conflict must leave UE unchanged.
        UObject* Defaults = BP.GeneratedClass->GetDefaultObject();
        auto Assign = [](UObject* Target, FProperty* P, double V)
        {
            if (auto* B = CastField<FBoolProperty>(P)) B->SetPropertyValue_InContainer(Target, V != 0);
            else if (auto* N = CastField<FNumericProperty>(P))
            {
                void* Data = P->ContainerPtrToValuePtr<void>(Target);
                if (N->IsInteger()) N->SetIntPropertyValue(Data, int64(V));
                else N->SetFloatingPointPropertyValue(Data, V);
            }
        };
        FScopedTransaction Transaction(NSLOCTEXT("ScriptBlueprint", "Defaults", "Sync Actor defaults"));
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
        if (!Replace(FString::Join(After, TEXT("\n")))) return Cancel();
        Defaults->Modify();
        Defaults->PreEditChange(static_cast<FProperty*>(nullptr));
        for (auto& Edit : Edits) Assign(Defaults, Edit.Key, Edit.Value);
        for (auto& Edit : Updates)
        {
            Edit.Key->Object->Modify();
            Assign(Edit.Key->Object, Edit.Key->P, Edit.Value);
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
        BP.MarkPackageDirty();
        return true;
    }
}
