#include "BlueprintScriptClass.h"
#include "ActorScript.h"
#include "ScriptClass.h"
#include "Algo/Compare.h"
#include "ScriptBinding.h"
#include "ScriptComponents.h"
#include "Engine/Blueprint.h"
#include "GameFramework/Actor.h"
#include "Engine/SimpleConstructionScript.h"
#include "EdGraph/EdGraph.h"
#include "K2Node_Event.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Serialization/JsonSerializer.h"
#include "ScopedTransaction.h"
#include "AssetRegistry/IAssetRegistry.h"

namespace BlueprintScript
{
    bool CanChangeReferencedClass(const UBlueprint& BP, FText& Error)
    {
        auto& Registry = IAssetRegistry::GetChecked();
        TArray<FName> Packages;
        Registry.GetReferencers(BP.GetOutermost()->GetFName(),Packages);
        for (const auto& Package : Packages)
        {
            if (Package==BP.GetOutermost()->GetFName()) continue;
            TArray<FAssetData> Assets;
            Registry.GetAssetsByPackageName(Package,Assets);
            for (const auto& Asset : Assets)
                if (Asset.IsInstanceOf<UBlueprint>() && !Asset.IsAssetLoaded())
                {
                    Error=FText::FromString(TEXT("Cannot verify unloaded Blueprint reference: ")+Package.ToString());
                    return false;
                }
        }
        return true;
    }

    FString ClassSettingsSource(const UBlueprint& BP, bool HasParentModule)
    {
        auto Settings = MakeShared<FJsonObject>();
        const UBlueprint* Defaults = BP.GetClass()->GetDefaultObject<UBlueprint>();
        if (!BP.BlueprintDisplayName.IsEmpty()) Settings->SetStringField(TEXT("displayName"), BP.BlueprintDisplayName);
        if (!BP.BlueprintNamespace.IsEmpty()) Settings->SetStringField(TEXT("namespace"), BP.BlueprintNamespace);
        if (BP.bRunConstructionScriptOnDrag != Defaults->bRunConstructionScriptOnDrag)
            Settings->SetBoolField(TEXT("runOnDrag"),BP.bRunConstructionScriptOnDrag);
        if (BP.bRunConstructionScriptInSequencer != Defaults->bRunConstructionScriptInSequencer)
            Settings->SetBoolField(TEXT("runInSequencer"),BP.bRunConstructionScriptInSequencer);
        TArray<TSharedPtr<FJsonValue>> Hidden;
        for (const FString& Category : BP.HideCategories) Hidden.Add(MakeShared<FJsonValueString>(Category));
        if (!Hidden.IsEmpty()) Settings->SetArrayField(TEXT("hideCategories"),Hidden);
        TArray<TSharedPtr<FJsonValue>> CategoryOrder;
        for (const FName Category : BP.CategorySorting) CategoryOrder.Add(MakeShared<FJsonValueString>(Category.ToString()));
        if (!CategoryOrder.IsEmpty()) Settings->SetArrayField(TEXT("categoryOrder"),CategoryOrder);
        if (!BP.BlueprintDescription.IsEmpty()) Settings->SetStringField(TEXT("description"), BP.BlueprintDescription);
        if (!BP.BlueprintCategory.IsEmpty()) Settings->SetStringField(TEXT("category"), BP.BlueprintCategory);
        if (BP.bGenerateAbstractClass) Settings->SetBoolField(TEXT("abstract"), true);
        if (BP.bGenerateConstClass) Settings->SetBoolField(TEXT("constant"), true);
        if (BP.bDeprecate) Settings->SetBoolField(TEXT("deprecated"), true);
        if (!HasParentModule && BP.ParentClass->ClassGeneratedBy)
            Settings->SetStringField(TEXT("parentPath"), BP.ParentClass->GetPathName());
        auto Paths = MakeShared<FJsonObject>();
        for (const auto& I : BP.ImplementedInterfaces)
            if (I.Interface && I.Interface->ClassGeneratedBy)
                Paths->SetStringField(I.Interface->GetName(), I.Interface->GetPathName());
        if (Paths->Values.Num()) Settings->SetObjectField(TEXT("interfacePaths"), Paths);
        if (!Settings->Values.Num()) return {};
        FString Json;
        FJsonSerializer::Serialize(Settings,TJsonWriterFactory<TCHAR,TCondensedJsonPrintPolicy<TCHAR>>::Create(&Json));
        return TEXT("@BS.ClassSettings(") + Json + TEXT(")");
    }

    UClass* ResolveScriptClass(const FString& Name, const FJsonObject& Settings, bool Interface)
    {
        FString Path;
        const TSharedPtr<FJsonObject>* Paths = nullptr;
        if (!Interface) Settings.TryGetStringField(TEXT("parentPath"),Path);
        else if (Settings.TryGetObjectField(TEXT("interfacePaths"), Paths))
            (*Paths)->TryGetStringField(Name.RightChop(3), Path);
        if (Path.IsEmpty()) return NativeScriptType(Name);
        UClass* Result = LoadObject<UClass>(nullptr,*Path);
        return Result && Result->GetPathName()==Path && TEXT("UE.")+Result->GetName()==Name ? Result : nullptr;
    }

    bool ApplyClassEdit(UBlueprint& BP, const FJsonObject& Edit, const FString& ScriptPath, FText& Error)
    {
        auto Reject = [&](const FString& Reason){ Error=FText::FromString(Reason); return false; };
        const auto Settings = Edit.GetObjectField(TEXT("settings"));
        const FString Name = Edit.GetStringField(TEXT("parent"));
        UClass* Parent = nullptr;
        if (Name.StartsWith(TEXT("./")) || Name.StartsWith(TEXT("../")))
        {
            const FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()/FPaths::GetPath(ScriptPath)/(Name+TEXT(".ts")));
            const FString Asset = PackageForScript(File);
            if (!Asset.IsEmpty())
                if (auto* Source = LoadObject<UBlueprint>(nullptr,*(Asset+TEXT(".")+FPaths::GetCleanFilename(Asset))))
                    Parent = Source->GeneratedClass;
        }
        else Parent = ResolveScriptClass(Name,*Settings,false);
        if (!IsSupportedBlueprintClass(Parent) || (Parent!=BP.ParentClass && (!FKismetEditorUtilities::CanCreateBlueprintOfClass(Parent) ||
            Parent->IsChildOf(BP.GeneratedClass) || Parent->IsChildOf(AActor::StaticClass())!=BP.ParentClass->IsChildOf(AActor::StaticClass()))))
            return Reject(TEXT("Invalid or cyclic Blueprint parent: ")+Name);
        TArray<UClass*> Wanted, Removed, Added;
        for (auto& V : Edit.GetArrayField(TEXT("interfaces")))
        {
            UClass* I = ResolveScriptClass(V->AsString(),*Settings,true);
            if (!I || !I->HasAnyClassFlags(CLASS_Interface) || Wanted.Contains(I) || Parent->ImplementsInterface(I))
                return Reject(TEXT("Invalid, inherited or duplicate interface: ")+V->AsString());
            Wanted.Add(I);
            if (!BP.ImplementedInterfaces.ContainsByPredicate([I](const auto& D){ return D.Interface==I; })) Added.Add(I);
        }
        for (const auto& D : BP.ImplementedInterfaces)
        {
            if (!D.Interface) return Reject(TEXT("Unresolved Blueprint interface"));
            if (Wanted.Contains(D.Interface)) continue;
            for (UEdGraph* Graph : D.Graphs)
                for (UEdGraphNode* Node : Graph->Nodes)
                    if (Node && !Node->IsA<UK2Node_FunctionEntry>() && !Node->IsA<UK2Node_FunctionResult>())
                        return Reject(TEXT("Cannot remove implemented interface graph: ")+Graph->GetName());
            for (UEdGraph* Graph : BP.UbergraphPages)
                for (UEdGraphNode* Node : Graph->Nodes)
                    if (auto* Event = Cast<UK2Node_Event>(Node))
                        if (Event->EventReference.GetMemberParentClass()==D.Interface)
                            return Reject(TEXT("Cannot remove bound interface event: ")+Event->GetName());
            Removed.Add(D.Interface);
        }
        FString Description,Category,DisplayName,Namespace;
        Settings->TryGetStringField(TEXT("displayName"),DisplayName);
        Settings->TryGetStringField(TEXT("namespace"),Namespace);
        TArray<FString> Hidden;
        Settings->TryGetStringArrayField(TEXT("hideCategories"),Hidden);
        TArray<FString> CategoryNames;
        Settings->TryGetStringArrayField(TEXT("categoryOrder"),CategoryNames);
        TArray<FName> CategoryOrder = Settings->HasField(TEXT("categoryOrder")) ? TArray<FName>{} : BP.CategorySorting;
        for (const FString& CategoryText : CategoryNames)
        {
            const FName CategoryName(*CategoryText);
            // The Editor can store NAME_None as the uncategorized entry in CategorySorting.
            if ((CategoryName.IsNone() && CategoryText != TEXT("None")) || CategoryOrder.Contains(CategoryName))
                return Reject(TEXT("Invalid category order"));
            CategoryOrder.Add(CategoryName);
        }
        const UBlueprint* Defaults = BP.GetClass()->GetDefaultObject<UBlueprint>();
        bool Drag = Defaults->bRunConstructionScriptOnDrag, Sequencer = Defaults->bRunConstructionScriptInSequencer;
        Settings->TryGetBoolField(TEXT("runOnDrag"),Drag);
        Settings->TryGetBoolField(TEXT("runInSequencer"),Sequencer);
        Settings->TryGetStringField(TEXT("description"),Description);
        Settings->TryGetStringField(TEXT("category"),Category);
        auto Flag = [&](const TCHAR* Key){ bool Value=false; Settings->TryGetBoolField(Key,Value); return Value; };
        const bool Abstract=Flag(TEXT("abstract")), Constant=Flag(TEXT("constant")), Deprecated=Flag(TEXT("deprecated"));
        if (Parent==BP.ParentClass && Removed.IsEmpty() && Added.IsEmpty() &&
            BP.BlueprintDisplayName.Equals(DisplayName,ESearchCase::CaseSensitive) &&
            BP.BlueprintNamespace.Equals(Namespace,ESearchCase::CaseSensitive) &&
            BP.HideCategories.Num()==Hidden.Num() && Algo::Compare(BP.HideCategories,Hidden,
                [](const FString& A,const FString& B){ return A.Equals(B,ESearchCase::CaseSensitive); }) &&
            BP.bRunConstructionScriptOnDrag==Drag && BP.bRunConstructionScriptInSequencer==Sequencer &&
            BP.BlueprintDescription.Equals(Description,ESearchCase::CaseSensitive) && BP.BlueprintCategory.Equals(Category,ESearchCase::CaseSensitive) &&
            BP.bGenerateAbstractClass==Abstract && BP.bGenerateConstClass==Constant && BP.bDeprecate==Deprecated)
        {
            if (BP.CategorySorting != CategoryOrder)
            {
                FScopedTransaction Transaction(NSLOCTEXT("BlueprintScript","CategoryOrder","Reorder Blueprint categories"),
                    !BP.HasAnyFlags(RF_Transient));
                BP.Modify();
                BP.CategorySorting = MoveTemp(CategoryOrder);
                BP.MarkPackageDirty();
            }
            return true;
        }
        if ((Parent!=BP.ParentClass || !Removed.IsEmpty()) && !CanChangeReferencedClass(BP,Error)) return false;
        FScopedTransaction Transaction(NSLOCTEXT("BlueprintScript","ClassEdit","Update Blueprint class"),!BP.HasAnyFlags(RF_Transient));
        BP.Modify();
        if (Parent!=BP.ParentClass)
        {
            BP.ParentClass=Parent;
            if (BP.SimpleConstructionScript) BP.SimpleConstructionScript->ValidateSceneRootNodes();
            FBlueprintEditorUtils::RefreshAllNodes(&BP);
        }
        for (auto* I : Removed) FBlueprintEditorUtils::RemoveInterface(&BP,I->GetClassPathName());
        for (auto* I : Added)
            if (!FBlueprintEditorUtils::ImplementNewInterface(&BP,I->GetClassPathName()))
                return Reject(TEXT("Cannot implement interface: ")+I->GetName());
        BP.BlueprintDescription=Description;
        BP.BlueprintDisplayName=DisplayName;
        BP.BlueprintNamespace=Namespace;
        BP.HideCategories=MoveTemp(Hidden);
        BP.CategorySorting=MoveTemp(CategoryOrder);
        BP.bRunConstructionScriptOnDrag=Drag;
        BP.bRunConstructionScriptInSequencer=Sequencer;
        BP.BlueprintCategory=Category;
        BP.bGenerateAbstractClass=Abstract;
        BP.bGenerateConstClass=Constant;
        BP.bDeprecate=Deprecated;
        FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(&BP);
        FKismetEditorUtilities::CompileBlueprint(&BP,EBlueprintCompileOptions::SkipSave);
        return BP.Status==BS_UpToDate || BP.Status==BS_UpToDateWithWarnings || Reject(TEXT("Class compilation failed"));
    }
}
