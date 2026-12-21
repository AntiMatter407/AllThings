#include "ScriptComponents.h"
#include "ScriptClass.h"
#include "Components/SceneComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/InheritableComponentHandler.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/SCS_Node.h"
#include "GameFramework/Actor.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "ScopedTransaction.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"

namespace BlueprintScript
{
    namespace Components
    {
        struct FSpec
        {
            FName Name, Parent, Socket;
            UClass* Type = nullptr;
            USCS_Node* Node = nullptr;
            bool Root = false;
        };

        static void Retire(UActorComponent* Template)
        {
            Template->Modify();
            const FName TempName = MakeUniqueObjectName(GetTransientPackage(),Template->GetClass());
            Template->Rename(*TempName.ToString(),GetTransientPackage(),REN_DontCreateRedirectors | REN_AllowPackageLinkerMismatch);
        }

        static void Retype(USCS_Node& Node,UClass* Type)
        {
            auto* Old = Node.ComponentTemplate.Get();
            UObject* Outer = Old->GetOuter();
            FName Name = Old->GetFName();
            Retire(Old);
            auto* Next = NewObject<UActorComponent>(Outer,Type,Name,RF_ArchetypeObject|RF_Public|RF_Transactional);
            // Copy only shared editable properties. Never copy attachment pointers or instanced subobjects.
            UClass* Shared = Old->GetClass();
            while (!Type->IsChildOf(Shared)) Shared = Shared->GetSuperClass();
            for (TFieldIterator<FProperty> It(Shared); It; ++It)
            {
                if (!It->HasAnyPropertyFlags(CPF_Edit) || It->HasAnyPropertyFlags(CPF_Transient|CPF_EditConst|
                    CPF_InstancedReference|CPF_ContainsInstancedReference|CPF_DisableEditOnTemplate)) continue;
                if (!It->Identical_InContainer(Old,Old->GetClass()->GetDefaultObject()))
                    It->CopyCompleteValue_InContainer(Next,Old);
            }
            Node.ComponentClass = Type;
            Node.ComponentTemplate = Next;
        }
    }

    bool ApplyComponents(UBlueprint& BP,const TArray<TSharedPtr<FJsonValue>>& Rows,FText& Problem)
    {
        using namespace Components;
        using Utils = FBlueprintEditorUtils;
        auto Fail = [&](const FString& Reason)
        {
            Problem = FText::FromString(Reason);
            return false;
        };
        auto* SCS = BP.SimpleConstructionScript.Get();
        if (!SCS || !BP.ParentClass->IsChildOf(AActor::StaticClass())) return Fail(TEXT("Components require an Actor Blueprint"));
        TMap<FName,USCS_Node*> Local, Inherited;
        TMap<FName,USceneComponent*> Native;
        TSet<FName> Reserved;
        auto* Default = SCS->GetDefaultSceneRootNode();
        for (auto* Node : SCS->GetAllNodes()) if (Node) Local.Add(Node->GetVariableName(),Node);
        bool ExternalRoot = false;
        for (auto* Owner = Cast<UBlueprint>(BP.ParentClass->ClassGeneratedBy); Owner;
            Owner = Cast<UBlueprint>(Owner->ParentClass->ClassGeneratedBy))
        {
            if (!Owner->SimpleConstructionScript) continue;
            for (auto* Node : Owner->SimpleConstructionScript->GetAllNodes())
            {
                if (!Node || !Node->ComponentClass) continue;
                Reserved.Add(Node->GetVariableName());
                if (!Node->ComponentClass->IsChildOf(USceneComponent::StaticClass())) continue;
                Inherited.Add(Node->GetVariableName(),Node);
                ExternalRoot = true;
            }
        }
        TArray<UObject*> Subs;
        BP.ParentClass->GetDefaultObject()->GetDefaultSubobjects(Subs);
        for (auto* Sub : Subs)
        {
            if (!Sub->IsA<UActorComponent>() || !Sub->HasAnyFlags(RF_DefaultSubObject)) continue;
            Reserved.Add(Sub->GetFName());
            if (auto* Scene = Cast<USceneComponent>(Sub))
            {
                Native.Add(Sub->GetFName(),Scene);
                ExternalRoot = true;
            }
        }
        TArray<UBlueprint*> Children;
        for (TObjectIterator<UBlueprint> It; It; ++It)
            if (*It!=&BP && It->ParentClass && It->ParentClass->IsChildOf(BP.GeneratedClass)) Children.Add(*It);
        auto Referenced = [&](USCS_Node* Node)
        {
            const FName Name = Node->GetVariableName();
            if (Utils::IsVariableUsed(&BP,Name)) return true;
            for (auto* Child : Children)
            {
                if (Utils::IsVariableUsed(Child,Name)) return true;
                if (auto* H = Child->GetInheritableComponentHandler(false))
                    if (H->GetOverridenComponentTemplate(FComponentKey(Node))) return true;
                if (Child->SimpleConstructionScript)
                    for (auto* N : Child->SimpleConstructionScript->GetRootNodes())
                        if (N && N->ParentComponentOrVariableName==Name) return true;
            }
            return false;
        };
        TArray<FSpec> Specs;
        TMap<FName,int32> Index;
        TSet<USCS_Node*> Kept;
        int32 Roots = 0;
        for (const auto& Row : Rows)
        {
            const auto O = Row->AsObject();
            const FString Name = O->GetStringField(TEXT("name")), Old = O->GetStringField(TEXT("old"));
            const FString Parent = O->GetStringField(TEXT("attach")), Socket = O->GetStringField(TEXT("socket"));
            const FString Path = O->GetStringField(TEXT("classPath")), Type = O->GetStringField(TEXT("type"));
            if (Name.Len()>=NAME_SIZE || Parent.Len()>=NAME_SIZE || Socket.Len()>=NAME_SIZE || Old.Len()>=NAME_SIZE)
                return Fail(TEXT("Invalid component name"));
            FSpec& S = Specs.AddDefaulted_GetRef();
            S.Name = *Name;
            S.Parent = *Parent;
            S.Socket = *Socket;
            S.Root = O->GetBoolField(TEXT("root"));
            S.Node = Local.FindRef(*Old);
            if (Default && Old.IsEmpty() && S.Name==Default->GetVariableName() && Local.Contains(S.Name))
                S.Node = Default;
            if (S.Name.IsNone() || Index.Contains(S.Name) || Reserved.Contains(S.Name) || (!Old.IsEmpty() && !S.Node) ||
                (S.Node && Kept.Contains(S.Node))) return Fail(TEXT("Duplicate or inherited component: ") + Name);
            if (!Path.IsEmpty() && (!Path.StartsWith(TEXT("/Game/")) || !Path.EndsWith(TEXT("_C"))))
                return Fail(TEXT("Expected a /Game component class path: ") + Path);
            S.Type = Path.IsEmpty() ? NativeScriptType(Type) : FindObject<UClass>(nullptr,*Path);
            if (!S.Type && !Path.IsEmpty()) S.Type = LoadObject<UClass>(nullptr,*Path);
            if (!S.Type || !S.Type->IsChildOf(UActorComponent::StaticClass()) ||
                S.Type->HasAnyClassFlags(CLASS_Abstract|CLASS_Deprecated|CLASS_NewerVersionExists) ||
                !Type.Equals(TEXT("UE.")+S.Type->GetName(),ESearchCase::CaseSensitive))
                return Fail(TEXT("Invalid component class: ") + Type);
            const bool Scene = S.Type->IsChildOf(USceneComponent::StaticClass());
            if ((Scene && S.Root!=S.Parent.IsNone()) || (!Scene && (S.Root || !S.Parent.IsNone())) ||
                (!S.Socket.IsNone() && S.Parent.IsNone())) return Fail(TEXT("Invalid scene attachment: ")+Name);
            if (S.Root && (ExternalRoot || ++Roots>1)) return Fail(TEXT("Cannot replace inherited root or create multiple roots"));
            if (S.Node)
            {
                if (S.Node==Default && (!S.Root || S.Node->ComponentClass!=S.Type || S.Name!=S.Node->GetVariableName()))
                    return Fail(TEXT("DefaultSceneRoot is managed by UE"));
                if (S.Type!=S.Node->ComponentClass)
                {
                    if (Referenced(S.Node)) return Fail(TEXT("Referenced component: ")+Old);
                    const auto* Template = S.Node->ComponentTemplate.Get();
                    const auto* Defaults = Template->GetClass()->GetDefaultObject();
                    for (TFieldIterator<FObjectProperty> Field(Template->GetClass()); Field; ++Field)
                        if (Field->HasAnyPropertyFlags(CPF_InstancedReference) &&
                            !Field->Identical_InContainer(Template,Defaults,0,PPF_DeepComparison))
                            return Fail(TEXT("Cannot replace a component with customized subobjects: ")+Old);
                    if (!CanChangeReferencedClass(BP,Problem)) return false;
                }
                if (S.Name!=S.Node->GetVariableName() && !CanChangeReferencedClass(BP,Problem)) return false;
                Kept.Add(S.Node);
            }
            if (!S.Node || S.Node->GetVariableName()!=S.Name)
            {
                if (Local.Contains(S.Name) || Utils::FindUniqueKismetName(&BP,Name)!=S.Name)
                    return Fail(TEXT("Component name conflict: ")+Name);
                for (auto* Child : Children)
                    if (Child->GeneratedClass && Child->GeneratedClass->FindPropertyByName(S.Name))
                        return Fail(TEXT("Child name conflict: ")+Name);
            }
            Index.Add(S.Name,Specs.Num()-1);
        }
        for (const auto& Pair : Local)
            if (Pair.Value!=Default && !Kept.Contains(Pair.Value))
            {
                if (Referenced(Pair.Value)) return Fail(TEXT("Cannot delete referenced component: ")+Pair.Key.ToString());
                if (!CanChangeReferencedClass(BP,Problem)) return false;
            }
        // Resolve all edges before changing anything, independently of declaration order.
        TArray<int32> Order;
        TSet<FName> Done;
        while (Order.Num()<Specs.Num())
        {
            const int32 Count = Order.Num();
            for (int32 I=0; I<Specs.Num(); ++I)
            {
                const auto& S = Specs[I];
                if (Done.Contains(S.Name)) continue;
                if (const auto* P = Index.Find(S.Parent))
                {
                    if (!Specs[*P].Type->IsChildOf(USceneComponent::StaticClass())) return Fail(TEXT("Non-scene parent"));
                    if (!Done.Contains(S.Parent)) continue;
                }
                else if (!S.Parent.IsNone() && !Native.Contains(S.Parent) && !Inherited.Contains(S.Parent))
                    return Fail(TEXT("Unknown attachment target: ")+S.Parent.ToString());
                Order.Add(I);
                Done.Add(S.Name);
            }
            if (Count==Order.Num()) return Fail(TEXT("Component attachment cycle"));
        }
        const FScopedTransaction Transaction(NSLOCTEXT("BlueprintScript","Components","Sync Blueprint components"));
        BP.Modify();
        SCS->Modify();
        for (auto& S : Specs)
        {
            if (!S.Node || S.Node->GetVariableName()==S.Name) continue;
            const FName Old = S.Node->GetVariableName();
            const FName Owner = BP.GeneratedClass->GetFName();
            TArray<USCS_Node*> Edges;
            for (auto* Child : Children)
                if (Child->SimpleConstructionScript)
                    for (auto* N : Child->SimpleConstructionScript->GetRootNodes())
                        if (N && !N->bIsParentComponentNative && N->ParentComponentOwnerClassName==Owner &&
                            N->ParentComponentOrVariableName==Old)
                        {
                            Child->Modify();
                            N->Modify();
                            // RenameComponentMemberVariable recompiles descendants immediately.
                            N->ParentComponentOrVariableName = S.Name;
                            Edges.Add(N);
                        }
            Utils::RenameComponentMemberVariable(&BP,S.Node,S.Name);
            for (auto* Edge : Edges) Edge->SetParent(S.Node);
        }
        for (auto& S : Specs)
        {
            if (!S.Node)
            {
                S.Node = SCS->CreateNode(S.Type,S.Name);
                if (!S.Node || S.Node->GetVariableName()!=S.Name) return Fail(TEXT("Cannot create ")+S.Name.ToString());
                const FString Stable = BP.GetPathName()+TEXT(":component:")+S.Name.ToString();
                uint64 Seed = 0;
                do { S.Node->VariableGuid = FGuid::NewDeterministicGuid(Stable,Seed++); }
                while (SCS->FindSCSNodeByGuid(S.Node->VariableGuid));
            }
            S.Node->Modify();
        }
        // Detach children first so RemoveNode can still locate their parent.
        for (const auto& Pair : Local)
        {
            auto* Node = Pair.Value;
            while (Node->GetChildNodes().Num()) Node->RemoveChildNodeAt(Node->GetChildNodes().Num()-1);
        }
        for (const auto& Pair : Local)
        {
            auto* Node = Pair.Value;
            if (Node==Default) continue;
            SCS->RemoveNode(Node,false);
            if (!Kept.Contains(Node)) Retire(Node->ComponentTemplate);
        }
        for (int32 I : Order)
        {
            auto& S = Specs[I];
            if (S.Type!=S.Node->ComponentClass) Retype(*S.Node,S.Type);
            S.Node->AttachToName = S.Socket;
            if (const auto* P = Index.Find(S.Parent)) Specs[*P].Node->AddChildNode(S.Node);
            else
            {
                if (auto* Base = Inherited.FindRef(S.Parent)) S.Node->SetParent(Base);
                else if (auto* NativeParent = Native.FindRef(S.Parent)) S.Node->SetParent(NativeParent);
                SCS->AddNode(S.Node);
            }
        }
        SCS->ValidateSceneRootNodes();
        Utils::MarkBlueprintAsStructurallyModified(&BP);
        FKismetEditorUtilities::CompileBlueprint(&BP);
        if (BP.Status!=BS_UpToDate && BP.Status!=BS_UpToDateWithWarnings)
            return Fail(TEXT("Component compilation failed"));
        BP.MarkPackageDirty();
        return true;
    }
}
