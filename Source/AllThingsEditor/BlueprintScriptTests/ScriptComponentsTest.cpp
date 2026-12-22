#if WITH_DEV_AUTOMATION_TESTS
#include "ActorScript.h"
#include "BlueprintScriptSettings.h"
#include "ScriptBinding.h"
#include "ScriptDocument.h"
#include "ScriptNestedComponent.h"
#include "Components/BoxComponent.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/SCS_Node.h"
#include "GameFramework/Character.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScriptComponentsTest,"BlueprintScript.P4.Components",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FScriptComponentsTest::RunTest(const FString&)
{
    using namespace BlueprintScript;
    TGuardValue<FString> Root(GetMutableDefault<UBlueprintScriptSettings>()->ScriptRoot.Path,TEXT("Saved/BlueprintScriptTests"));
    TArray<UBlueprint*> Assets;
    ON_SCOPE_EXIT
    {
        for (auto* BP : Assets)
        {
            IFileManager::Get().Delete(*(FPaths::ProjectDir() / DefaultPath(*BP)));
            BP->GetOutermost()->SetDirtyFlag(false);
        }
    };
    auto Make = [&](UClass* Parent,FScriptDocument& Doc)->UBlueprint*
    {
        FString Name = TEXT("BP_SC_")+FGuid::NewGuid().ToString(EGuidFormats::Digits);
        auto* BP = FKismetEditorUtilities::CreateBlueprint(Parent,CreatePackage(*(TEXT("/Game/")+Name)),*Name,
            BPTYPE_Normal,UBlueprint::StaticClass(),UBlueprintGeneratedClass::StaticClass());
        if (!BP) return nullptr;
        Assets.Add(BP);
        FText Error;
        if (BoundPath(*BP).IsEmpty() && !CreateScript(*BP,Error)) return nullptr;
        Doc.Open(BoundPath(*BP));
        return BP;
    };
    auto Apply = [&](UBlueprint* BP,FScriptDocument& Doc)
    {
        if (!Doc.Save() || !SyncActor(*BP,Doc,EActorTransfer::Load) || !SyncActor(*BP,Doc,EActorTransfer::Export))
        {
            AddError(TEXT("Component sync: ")+Doc.Problem.ToString());
            return false;
        }
        FScriptDocument Reload;
        Reload.Open(Doc.Path);
        if (!SyncActor(*BP,Reload,EActorTransfer::PreviewExport) || Reload.Dirty())
        {
            AddError(TEXT("Unstable export: ")+Reload.Problem.ToString());
            return false;
        }
        return true;
    };
    FScriptDocument D;
    auto* BP = Make(AActor::StaticClass(),D);
    if (!BP) return false;
    const FString Empty = D.Text;
    D.Text.InsertAt(D.Text.Len()-2,TEXT("  @BS.RootComponent() Pivot!: UE.SceneComponent;\n")
        TEXT("  @BS.Component({attachTo:'Pivot'}) Arm!: UE.SceneComponent;\n")
        TEXT("  // keep this\n  @BS.Component({attachTo:'Arm'}) Shape!: UE.BoxComponent;\n"));
    if (!Apply(BP,D)) return false;
    auto* SCS = BP->SimpleConstructionScript.Get();
    D.Text.ReplaceInline(TEXT("Arm!"),TEXT("ArmNew!"));
    if (!Apply(BP,D)) return false;
    TestTrue(TEXT("Parent rename updates attachTo"),D.Text.Contains(TEXT("attachTo:'ArmNew'")));
    D.Text.ReplaceInline(TEXT("ArmNew!"),TEXT("Arm!"));
    if (!Apply(BP,D)) return false;
    auto* Shape = SCS->FindSCSNode(TEXT("Shape"));
    if (!TestNotNull(TEXT("Add component"),Shape)) return false;
    const auto Id = Shape->VariableGuid;
    CastChecked<USceneComponent>(Shape->ComponentTemplate)->SetRelativeLocation(FVector(1,2,3));
    CastChecked<USceneComponent>(SCS->FindSCSNode(TEXT("Arm"))->ComponentTemplate)->SetHiddenInGame(true);
    if (!TestTrue(TEXT("Export relative location"),SyncActor(*BP,D,EActorTransfer::Export) &&
        D.Text.Contains(TEXT("\n\t\t\t\"Shape\": {\n\t\t\t\t\"RelativeLocation\": {")) &&
        D.Text.Contains(TEXT("\n\t\t\t\t\t\"X\": 1")) &&
        D.Text.Contains(TEXT("\n\t\t\t\t\t\"Y\": 2")) &&
        D.Text.Contains(TEXT("\n\t\t\t\t\t\"Z\": 3")) &&
        D.Text.Contains(TEXT("\n\t\t\t\"Arm\": {\n\t\t\t\t\"bHiddenInGame\": true")))) return false;
    D.Text.ReplaceInline(TEXT("\"Y\": 2"),TEXT("\"Y\": 6"));
    if (!Apply(BP,D)) return false;
    TestTrue(TEXT("Changing one axis preserves the others"),
        CastChecked<USceneComponent>(Shape->ComponentTemplate)->GetRelativeLocation()==FVector(1,6,3));
    D.Text.ReplaceInline(TEXT("Shape!"),TEXT("Sensor!"));
    if (!Apply(BP,D)) return false;
    TestTrue(TEXT("Rename keeps GUID"),SCS->FindSCSNode(TEXT("Sensor"))==Shape && Shape->VariableGuid==Id);
    D.Text.ReplaceInline(TEXT("BoxComponent"),TEXT("SphereComponent"));
    D.Text.ReplaceInline(TEXT("attachTo:'Arm'"),TEXT("attachTo:'Pivot', socket:'Grip'"));
    if (!Apply(BP,D)) return false;
    TestTrue(TEXT("Retype, preserve transform and reparent"),Shape->ComponentClass==USphereComponent::StaticClass() &&
        Shape->VariableGuid==Id && Shape->AttachToName==TEXT("Grip") &&
        SCS->FindSCSNode(TEXT("Pivot"))->GetChildNodes().Contains(Shape) &&
        CastChecked<USceneComponent>(Shape->ComponentTemplate)->GetRelativeLocation()==FVector(1,6,3));
    const FString Valid = D.Text;
    D.Text.ReplaceInline(TEXT("attachTo:'Pivot'"),TEXT("attachTo:'Arm'"));
    TestTrue(TEXT("Cycle rejected"),D.Save() && !SyncActor(*BP,D,EActorTransfer::Load) &&
        SCS->FindSCSNode(TEXT("Pivot"))->GetChildNodes().Contains(Shape));
    D.Text = Valid;
    if (!D.Save()) return false;
    FBlueprintEditorUtils::RenameComponentMemberVariable(BP,Shape,TEXT("Volume"));
    SCS->FindSCSNode(TEXT("Pivot"))->RemoveChildNode(Shape,false);
    SCS->FindSCSNode(TEXT("Arm"))->AddChildNode(Shape,false);
    Shape->AttachToName = NAME_None;
    FKismetEditorUtilities::CompileBlueprint(BP);
    if (!TestTrue(TEXT("Export renamed node and edge"),SyncActor(*BP,D,EActorTransfer::Export) &&
        D.Text.Contains(TEXT("Volume!: UE.SphereComponent")) && D.Text.Contains(TEXT("attachTo: \"Arm\"")) &&
        D.Text.Contains(TEXT("// keep this")) && !D.Text.Contains(TEXT("Grip")))) return false;
    D.Text = Empty;
    if (!Apply(BP,D)) return false;
    TestTrue(TEXT("Delete tree restores default root"),!SCS->FindSCSNode(TEXT("Volume")) &&
        SCS->GetRootNodes().Contains(SCS->GetDefaultSceneRootNode()));

    FScriptDocument ComponentDoc;
    auto* ComponentBP = Make(USceneComponent::StaticClass(),ComponentDoc);
    if (!ComponentBP || !ComponentBP->GeneratedClass) return false;
    const FString ComponentPath = ComponentBP->GeneratedClass->GetPathName();
    D.Text.InsertAt(D.Text.Len()-2,TEXT("  @BS.RootComponent({classPath:'")+ComponentPath+
        TEXT("'}) BPAnchor!: UE.")+ComponentBP->GeneratedClass->GetName()+TEXT(";\n"));
    if (!Apply(BP,D)) return false;
    auto* Anchor = SCS->FindSCSNode(TEXT("BPAnchor"));
    TestTrue(TEXT("Blueprint-defined component path"),Anchor && Anchor->ComponentClass==ComponentBP->GeneratedClass &&
        ActorSource(*BP,TEXT("Example")).Contains(ComponentPath));

    FScriptDocument Native, Child;
    auto* Base = Make(ACharacter::StaticClass(),Native);
    if (!Base) return false;
    const FString RootName = Base->ParentClass->GetDefaultObject<AActor>()->GetRootComponent()->GetName();
    Native.Text.InsertAt(Native.Text.Len()-2,TEXT("  @BS.Component({attachTo:'")+RootName+TEXT("'}) Boom!: UE.SceneComponent;\n"));
    if (!Apply(Base,Native)) return false;
    auto* Boom = Base->SimpleConstructionScript->FindSCSNode(TEXT("Boom"));
    if (!TestTrue(TEXT("Native parent"),Boom && Boom->bIsParentComponentNative && Boom->ParentComponentOrVariableName==FName(*RootName))) return false;
    auto* Derived = Make(Base->GeneratedClass,Child);
    if (!Derived) return false;
    Child.Text.InsertAt(Child.Text.Len()-2,TEXT("  @BS.Component({attachTo:'Boom'}) Handle!: UE.SceneComponent;\n"));
    if (!Apply(Derived,Child)) return false;
    const FString NoOverrides = Child.Text;
    Child.Text.ReplaceInline(TEXT("@BS.Blueprint()"),TEXT("@BS.Blueprint({overrides:{components:{Boom:{RelativeRotation:{Yaw:30},RelativeScale3D:{Z:2}}}}})"));
    if (!Apply(Derived,Child)) return false;
    TestTrue(TEXT("Legacy single-line overrides expand on export"),
        Child.Text.Contains(TEXT("\n\t\t\t\"Boom\": {")) &&
        Child.Text.Contains(TEXT("\n\t\t\t\t\"RelativeRotation\": {\n\t\t\t\t\t\"Yaw\": 30")) &&
        Child.Text.Contains(TEXT("\n\t\t\t\t\"RelativeScale3D\": {\n\t\t\t\t\t\"Z\": 2")));
    auto* Override = CastChecked<USceneComponent>(Boom->GetActualComponentTemplate(CastChecked<UBlueprintGeneratedClass>(Derived->GeneratedClass)));
    TestTrue(TEXT("Inherited transform is isolated"),Override!=Boom->ComponentTemplate &&
        Override->GetRelativeRotation().Yaw==30 && Override->GetRelativeScale3D()==FVector(1,1,2) &&
        CastChecked<USceneComponent>(Boom->ComponentTemplate)->GetRelativeScale3D()==FVector::OneVector);
    Override->SetRelativeRotation(FRotator(0, 45, 0));
    if (!TestTrue(TEXT("Reverse inherited component edit"), SyncActor(*Derived, Child, EActorTransfer::Export) &&
        Child.Text.Contains(TEXT("45")))) return false;
    Derived->GetOutermost()->SetDirtyFlag(false);
    if (!SyncActor(*Derived, Child, EActorTransfer::Load)) return false;
    TestFalse(TEXT("Reloading the exported inherited component keeps the asset clean"), Derived->GetOutermost()->IsDirty());
    Child.Text = NoOverrides;
    if (!Apply(Derived,Child)) return false;
    TestFalse(TEXT("Remove inherited transform"),Child.Text.Contains(TEXT("RelativeScale3D")));
    auto* Handle = Derived->SimpleConstructionScript->FindSCSNode(TEXT("Handle"));
    if (!TestTrue(TEXT("Parent Blueprint attachment"),Handle && !Handle->bIsParentComponentNative &&
        Handle->ParentComponentOwnerClassName==Base->GeneratedClass->GetFName() &&
        Handle->ParentComponentOrVariableName==TEXT("Boom") && !Child.Text.Contains(TEXT("Boom!:")))) return false;
    const FString BeforeDelete = Native.Text;
    Native.Text.RemoveAt(Native.Text.Find(TEXT("  @BS.Component")),Native.Text.Len()-2-Native.Text.Find(TEXT("  @BS.Component")));
    TestTrue(TEXT("Protect attached descendant"),Native.Save() && !SyncActor(*Base,Native,EActorTransfer::Load) &&
        Base->SimpleConstructionScript->FindSCSNode(TEXT("Boom"))==Boom);
    Native.Text = BeforeDelete.Replace(TEXT("Boom!"),TEXT("Mast!"));
    if (!Apply(Base,Native)) return false;
    TestTrue(TEXT("Update child edge on parent rename"),Handle->ParentComponentOrVariableName==TEXT("Mast") &&
        SyncActor(*Derived,Child,EActorTransfer::Export) && Child.Text.Contains(TEXT("'Mast'")));
    Child.Text.ReplaceInline(TEXT("'Mast'"),*(TEXT("'")+RootName+TEXT("'")));
    if (!Apply(Derived,Child)) return false;
    TestTrue(TEXT("Inherited to native"),Handle->bIsParentComponentNative && Handle->ParentComponentOrVariableName==FName(*RootName));
    auto* RootComponent = Base->GeneratedClass->GetDefaultObject<AActor>()->GetRootComponent();
    const bool OriginalVisibility = RootComponent->bHiddenInGame;
    RootComponent->SetHiddenInGame(!OriginalVisibility);
    if (!TestTrue(TEXT("Export native component defaults"),SyncActor(*Base,Native,EActorTransfer::Export) &&
        Native.Text.Contains(TEXT("bHiddenInGame")))) return false;
    RootComponent->SetHiddenInGame(OriginalVisibility);
    if (!TestTrue(TEXT("Import native component defaults"),SyncActor(*Base,Native,EActorTransfer::Load) &&
        RootComponent->bHiddenInGame != OriginalVisibility)) return false;

    FScriptDocument MeshSource;
    auto* MeshBP = Make(AActor::StaticClass(),MeshSource);
    if (!MeshBP) return false;
    MeshSource.Text.InsertAt(MeshSource.Text.Len()-2,TEXT("  @BS.RootComponent() MeshRoot = {Type:UE.StaticMeshComponent};\n"));
    if (!Apply(MeshBP,MeshSource)) return false;
    auto* Mesh = CastChecked<UStaticMeshComponent>(MeshBP->SimpleConstructionScript->FindSCSNode(TEXT("MeshRoot"))->ComponentTemplate);
    auto* Cube = LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (!TestNotNull(TEXT("Static mesh asset"),Cube)) return false;
    Mesh->SetStaticMesh(Cube);
    Mesh->SetRelativeRotation(FRotator(0,35,0));
    Mesh->SetRelativeScale3D(FVector(1,2,3));
    Mesh->LightingChannels.bChannel1 = true;
    if (!TestTrue(TEXT("Export mesh reference, rotation, scale and complex settings"),
        SyncActor(*MeshBP,MeshSource,EActorTransfer::Export) &&
        MeshSource.Text.Contains(Cube->GetPathName()) && MeshSource.Text.Contains(TEXT("RelativeRotation")) &&
        MeshSource.Text.Contains(TEXT("RelativeScale3D")) && MeshSource.Text.Contains(TEXT("LightingChannels")))) return false;
    Mesh->SetStaticMesh(nullptr);
    Mesh->SetRelativeRotation(FRotator::ZeroRotator);
    Mesh->SetRelativeScale3D(FVector::OneVector);
    Mesh->LightingChannels.bChannel1 = false;
    if (!TestTrue(TEXT("Import mesh reference, rotation, scale and complex settings"),
        SyncActor(*MeshBP,MeshSource,EActorTransfer::Load) && Mesh->GetStaticMesh()==Cube &&
        FMath::IsNearlyEqual(Mesh->GetRelativeRotation().Yaw,35) &&
        Mesh->GetRelativeScale3D()==FVector(1,2,3) && Mesh->LightingChannels.bChannel1)) return false;
    FScriptDocument NestedSource;
    auto* NestedBP = Make(AActor::StaticClass(),NestedSource);
    if (!NestedBP) return false;
    NestedSource.Text.InsertAt(NestedSource.Text.Len()-2,
        TEXT("  @BS.RootComponent() SettingsRoot = {Type:UE.ScriptNestedComponent};\n"));
    if (!Apply(NestedBP,NestedSource)) return false;
    auto* Nested = CastChecked<UScriptNestedComponent>(
        NestedBP->SimpleConstructionScript->FindSCSNode(TEXT("SettingsRoot"))->ComponentTemplate);
    auto* Settings = Nested->Settings.Get();
    Settings->Threshold = 42;
    if (!TestTrue(TEXT("Export nested native subobject field"),
        SyncActor(*NestedBP,NestedSource,EActorTransfer::Export) &&
        NestedSource.Text.Contains(TEXT("Settings")) && NestedSource.Text.Contains(TEXT("Threshold")) &&
        NestedSource.Text.Contains(TEXT("42")))) return false;
    Settings->Threshold = 2;
    if (!TestTrue(TEXT("Reload nested value without replacing the subobject"),
        SyncActor(*NestedBP,NestedSource,EActorTransfer::Load) &&
        Nested->Settings == Settings && Settings->Threshold == 42 &&
        GetDefault<UScriptNestedComponent>()->Settings->Threshold == 2)) return false;
    auto Transfer = [&](EActorTransfer Direction)
    {
        return SyncActor(*NestedBP,NestedSource,Direction);
    };
    auto* Data = NewObject<UScriptNestedComponentData>(Nested);
    Nested->DynamicData = Data;
    Data->Child = NewObject<UScriptNestedComponentData>(Data);
    Data->Child->Child = NewObject<UScriptNestedDerivedData>(Data->Child);
    Data->Link = Data->Child->Child;
    Data->Child->Child->Link = Data;
    Data->Child->Threshold = 17;
    if (!TestTrue(TEXT("Export owned graph with forward and back references"),
        Transfer(EActorTransfer::Export) && NestedSource.Text.Contains(TEXT("DynamicData.Child.Child")))) return false;
    const FString GraphSource = NestedSource.Text;
    Nested->DynamicData = nullptr;
    if (!TestTrue(TEXT("Recreate dynamic root and children"),Transfer(EActorTransfer::Load) &&
        Nested->DynamicData && Nested->DynamicData->Child && Nested->DynamicData->Child->Child)) return false;
    auto* Restored = Nested->DynamicData.Get();
    auto* Leaf = Restored->Child->Child.Get();
    TestTrue(TEXT("Restore ownership, subclass and cyclic links"),Restored!=Data && Restored->GetOuter()==Nested &&
        Restored->Child->GetOuter()==Restored && Leaf->GetOuter()==Restored->Child &&
        Leaf->IsA<UScriptNestedDerivedData>() && Restored->Link==Leaf && Leaf->Link==Restored &&
        Restored->Child->Threshold==17);
    TestTrue(TEXT("No change retains identity"),Transfer(EActorTransfer::Load) && Nested->DynamicData==Restored);
    NestedSource.Text.ReplaceInline(TEXT("DynamicData.Child.Child"),TEXT("DynamicData.Missing"));
    TestTrue(TEXT("Dangling link rejected before replacement"),!Transfer(EActorTransfer::Load) &&
        Nested->DynamicData==Restored && Restored->Link==Leaf);
    NestedSource.Text = GraphSource;
    auto* Replacement = NewObject<UScriptNestedDerivedData>(Nested);
    Replacement->Extra = 69;
    Nested->DynamicData = Replacement;
    if (!TestTrue(TEXT("Export dynamic retype"),Transfer(EActorTransfer::Export) &&
        NestedSource.Text.Contains(TEXT("Extra")) && !NestedSource.Text.Contains(TEXT("DynamicData.Child.Child")))) return false;
    Nested->DynamicData = Restored;
    if (!TestTrue(TEXT("Import dynamic retype"),Transfer(EActorTransfer::Load) &&
        Cast<UScriptNestedDerivedData>(Nested->DynamicData) &&
        CastChecked<UScriptNestedDerivedData>(Nested->DynamicData)->Extra==69)) return false;
    Nested->DynamicData = nullptr;
    if (!TestTrue(TEXT("Export removal by omission"),Transfer(EActorTransfer::Export) &&
        !NestedSource.Text.Contains(TEXT("DynamicData")))) return false;
    Nested->DynamicData = Replacement;
    TestTrue(TEXT("Import removal without touching fixed sibling"),Transfer(EActorTransfer::Load) &&
        !Nested->DynamicData && Nested->Settings==Settings && Settings->Threshold==42);
    Child.Text.InsertAt(Child.Text.Len()-2,TEXT("  @BS.RootComponent() Mast!: UE.SceneComponent;\n"));
    TestTrue(TEXT("Cannot shadow inherited node"),Child.Save() && !SyncActor(*Derived,Child,EActorTransfer::Load) &&
        Base->SimpleConstructionScript->FindSCSNode(TEXT("Mast"))==Boom && !Derived->SimpleConstructionScript->FindSCSNode(TEXT("Mast")));
    return true;
}
#endif
