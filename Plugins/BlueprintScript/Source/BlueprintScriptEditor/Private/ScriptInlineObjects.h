#pragma once

#include "ActorScript.h"
#include "ScriptValues.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

namespace BlueprintScript::InlineObjects
{
    using Values::Json;

    inline bool Slot(FProperty* P)
    {
        return P->IsA<FObjectProperty>() && P->HasAnyPropertyFlags(CPF_InstancedReference);
    }

    inline bool Supported(UObject* Defaults, FProperty* P)
    {
        return P->ArrayDim == 1 && IsScriptFieldEditable(*Defaults,*P) &&
            (Slot(P) || (!P->HasAnyPropertyFlags(CPF_ContainsInstancedReference) && !Values::TypeOf(P).IsEmpty()));
    }

    // Paths are local to the owning property. Resolve links only after discovering every owner.
    struct FWriter
    {
        TMap<UObject*,FString> Paths;
        struct FLink { TSharedPtr<FJsonObject> Table; FString Key; UObject* Object; };
        TArray<FLink> Links;

        Json Visit(UObject* Object, const FString& Path)
        {
            Paths.Add(Object,Path);
            auto Table = MakeShared<FJsonObject>();
            Table->SetStringField(TEXT("$class"),Object->GetClass()->GetPathName());
            auto* Defaults = Object->GetClass()->GetDefaultObject();
            for (TFieldIterator<FProperty> It(Object->GetClass()); It; ++It)
            {
                auto* P = *It;
                if (!Supported(Defaults,P)) continue;
                const FString Key = P->GetName();
                if (auto* Ref = CastField<FObjectProperty>(P))
                {
                    auto* Other = Ref->GetObjectPropertyValue_InContainer(Object);
                    if (Other && Slot(P) && Other->GetOuter()==Object && !Paths.Contains(Other))
                    {
                        Table->SetField(Key,Visit(Other,Path+TEXT(".")+Key));
                        continue;
                    }
                    if (Other && !Other->IsAsset() && !Other->IsA<UClass>())
                    {
                        Links.Add({Table,Key,Other});
                        continue;
                    }
                }
                if (!P->Identical_InContainer(Object,Defaults))
                    Table->SetField(Key,Values::Encode(P,P->ContainerPtrToValuePtr<void>(Object)));
            }
            return MakeShared<FJsonValueObject>(Table);
        }

        Json Read(UObject* Owner,FObjectProperty* P)
        {
            auto* Object = P->GetObjectPropertyValue_InContainer(Owner);
            if (!Object) return MakeShared<FJsonValueNull>();
            if (Object->GetOuter()!=Owner) return nullptr;
            auto Result = Visit(Object,P->GetName());
            for (const auto& Link : Links)
            {
                auto* Path = Paths.Find(Link.Object);
                if (!Path) return nullptr;
                auto Ref = MakeShared<FJsonObject>();
                Ref->SetStringField(TEXT("$ref"),*Path);
                Link.Table->SetObjectField(Link.Key,Ref);
            }
            return Result;
        }
    };

    struct FPlan
    {
        struct FNode
        {
            int32 Parent;
            FObjectProperty* Property;
            UClass* Class;
            TArray<TSharedPtr<Values::FPending>> Fields;
        };
        struct FLink { int32 Owner; FObjectProperty* Property; FString Path; };
        TArray<FNode> Nodes;
        TArray<FLink> Links;
        TMap<FString,int32> Paths;
        Json Source;

        bool Visit(int32 Parent,FObjectProperty* Property,const FString& Path,const Json& Input)
        {
            if (!Input || Input->Type!=EJson::Object || Nodes.Num()>=1024) return false;
            const auto Table = Input->AsObject();
            FString Name;
            if (!Table->TryGetStringField(TEXT("$class"),Name) || !Name.StartsWith(TEXT("/"))) return false;
            auto* Class = LoadObject<UClass>(nullptr,*Name);
            if (!Class || !Class->IsChildOf(Property->PropertyClass) || !Class->HasAnyClassFlags(CLASS_EditInlineNew) ||
                Class->HasAnyClassFlags(CLASS_Abstract|CLASS_Deprecated|CLASS_NewerVersionExists) ||
                Class->IsChildOf(AActor::StaticClass()) || (Parent!=INDEX_NONE && !Nodes[Parent].Class->IsChildOf(Class->ClassWithin)))
                return false;
            const int32 Index = Nodes.Add(FNode{Parent,Property,Class,{}});
            Paths.Add(Path,Index);
            auto* Defaults = Class->GetDefaultObject();
            for (const auto& Pair : Table->Values)
            {
                const FString Key(*Pair.Key);
                if (Key==TEXT("$class")) continue;
                auto* P = Class->FindPropertyByName(*Key);
                if (!P || P->GetName()!=Key || !Supported(Defaults,P) || !Defaults->CanEditChange(P)) return false;
                auto* Ref = CastField<FObjectProperty>(P);
                if (Ref && Pair.Value->Type==EJson::Object)
                {
                    FString Target;
                    auto Child = Pair.Value->AsObject();
                    if (Child->TryGetStringField(TEXT("$ref"),Target))
                    {
                        if (Child->Values.Num()!=1) return false;
                        Links.Add({Index,Ref,Target});
                    }
                    else if (!Slot(P) || !Visit(Index,Ref,Path+TEXT(".")+Key,Pair.Value)) return false;
                    continue;
                }
                if (Slot(P) && !Pair.Value->IsNull()) return false;
                auto Value = MakeShared<Values::FPending>(P);
                if (!Value->Parse(Pair.Value,P->ContainerPtrToValuePtr<void>(Defaults))) return false;
                Nodes[Index].Fields.Add(Value);
            }
            return true;
        }

        bool Prepare(UObject* Owner,FObjectProperty* P,const Json& Input)
        {
            Source = Input;
            if (!Input) return false;
            if (Input->IsNull()) return true;
            if (!Visit(INDEX_NONE,P,P->GetName(),Input) || !Owner->IsA(Nodes[0].Class->ClassWithin)) return false;
            for (const auto& Link : Links)
            {
                auto* Index = Paths.Find(Link.Path);
                if (!Index || !Nodes[*Index].Class->IsChildOf(Link.Property->PropertyClass)) return false;
            }
            return true;
        }

        void Apply(UObject* Owner,FObjectProperty* Root) const
        {
            if (Nodes.IsEmpty()) { Root->SetObjectPropertyValue_InContainer(Owner,nullptr); return; }
            TArray<UObject*> Objects;
            for (const auto& Node : Nodes)
            {
                auto* Outer = Node.Parent==INDEX_NONE ? Owner : Objects[Node.Parent];
                auto* Object = NewObject<UObject>(Outer,Node.Class,NAME_None,RF_Transactional);
                Objects.Add(Object);
                Node.Property->SetObjectPropertyValue_InContainer(Outer,Object);
                for (const auto& Value : Node.Fields) Value->Apply(Object);
            }
            for (const auto& Link : Links)
                Link.Property->SetObjectPropertyValue_InContainer(Objects[Link.Owner],Objects[Paths.FindChecked(Link.Path)]);
        }
    };
}
