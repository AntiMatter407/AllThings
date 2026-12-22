#if WITH_DEV_AUTOMATION_TESTS

#include "ScriptBinding.h"
#include "BlueprintScriptClass.h"
#include "ScriptClassPolicyProbe.h"
#include "BlueprintScriptSubsystem.h"
#include "Engine/GameInstance.h"
#include "Interfaces/IPluginManager.h"
#include "ActorScript.h"
#include "ScriptDocument.h"
#include "ScriptValues.h"
#include "Kismet2/StructureEditorUtils.h"
#include "Kismet2/EnumEditorUtils.h"
#include "Engine/UserDefinedEnum.h"
#include "StructUtils/UserDefinedStruct.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "EdGraphSchema_K2.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/SCS_Node.h"
#include "Components/StaticMeshComponent.h"
#include "BlueprintScriptSettings.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "GameFramework/Pawn.h"
#include "Animation/AnimInstance.h"
#include "Engine/DataAsset.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintScriptVariableTest, "BlueprintScript.P4.Variables",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBlueprintScriptVariableTest::RunTest(const FString&)
{
    using namespace BlueprintScript;
    auto* Settings = GetMutableDefault<UBlueprintScriptSettings>();
    TGuardValue<FString> Root(Settings->ScriptRoot.Path,TEXT("Saved/BlueprintScriptTests"));
    const FString Name = TEXT("BP_Vars_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    auto* Package = CreatePackage(*(TEXT("/Game/") + Name));
    auto* BP = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(),Package,*Name,
        BPTYPE_Normal,UBlueprint::StaticClass(),UBlueprintGeneratedClass::StaticClass());
    if (!BP) return false;
    const FString Path = DefaultPath(*BP);
    ON_SCOPE_EXIT
    {
        Package->SetDirtyFlag(false);
        IFileManager::Get().Delete(*(FPaths::ProjectDir() / Path));
    };
    FText Error;
    if (BoundPath(*BP).IsEmpty() && !CreateScript(*BP,Error)) return false;
    FScriptDocument Doc;
    Doc.Open(Path);
    auto Apply = [&]()
    {
        if (!Doc.Save() || !SyncActor(*BP,Doc,EActorTransfer::Load))
        {
            AddError(TEXT("Variable load: ") + Doc.Problem.ToString());
            return false;
        }
        FKismetEditorUtilities::CompileBlueprint(BP);
        if (!SyncActor(*BP,Doc,EActorTransfer::Export)) return false;
        const FString Stable = Doc.Text;
        for (int32 I=0; I<3; ++I)
            if (!SyncActor(*BP,Doc,EActorTransfer::Load) || !SyncActor(*BP,Doc,EActorTransfer::Export) ||
                !Doc.Text.Equals(Stable,ESearchCase::CaseSensitive)) return false;
        return true;
    };
    const FString Empty = Doc.Text;
    Doc.Text.InsertAt(Doc.Text.Len()-2,TEXT("    // handwritten Count\n    @BS.Property() Count: BS.float = 0.30; // units\n"));
    if (!TestTrue(TEXT("Add and round trip"),Apply() && BP->NewVariables.Num()==1)) return false;
    const FGuid Id = BP->NewVariables[0].VarGuid;
    auto* Count = FindFProperty<FFloatProperty>(BP->GeneratedClass,TEXT("Count"));
    TestTrue(TEXT("Float 0.3"), Count &&
        Count->GetPropertyValue_InContainer(BP->GeneratedClass->GetDefaultObject()) == 0.3f);
    TestTrue(TEXT("Export keeps the handwritten value and comments while grouping members"),
        Doc.Text.Contains(TEXT("Count: BS.float = 0.30; // units")) &&
        Doc.Text.Contains(TEXT("// handwritten Count")) && Doc.Text.Contains(TEXT("// #region Variables")));
    const FString Handwritten = Doc.Text;
    Doc.Text.ReplaceInline(TEXT("Count:"),TEXT("Amount:"));
    if (!TestTrue(TEXT("Rename retains guid"),Apply() && BP->NewVariables[0].VarGuid==Id &&
        !BP->GeneratedClass->FindPropertyByName(TEXT("Count")) && BP->GeneratedClass->FindPropertyByName(TEXT("Amount")))) return false;
    FBlueprintEditorUtils::RenameMemberVariable(BP,TEXT("Amount"),TEXT("Count"));
    FKismetEditorUtilities::CompileBlueprint(BP);
    TestTrue(TEXT("Count reverse rename preserves exact source"),SyncActor(*BP,Doc,EActorTransfer::Export) &&
        BP->NewVariables[0].VarGuid==Id && Doc.Text.Equals(Handwritten,ESearchCase::CaseSensitive));
    Doc.Text.ReplaceInline(TEXT("@BS.Property() Count: BS.float = 0.30"),
        TEXT("@BS.Property({ renameFrom: \"Count\" }) Amount: BS.int32 = 12"));
    if (!TestTrue(TEXT("Retype retains guid"),Apply() && BP->NewVariables[0].VarGuid==Id)) return false;
    auto* Amount = FindFProperty<FIntProperty>(BP->GeneratedClass,TEXT("Amount"));
    TestTrue(TEXT("Integer 12"),Amount && Amount->GetPropertyValue_InContainer(BP->GeneratedClass->GetDefaultObject())==12);
    FBlueprintEditorUtils::RenameMemberVariable(BP,TEXT("Amount"),TEXT("FromEditor"));
    FKismetEditorUtilities::CompileBlueprint(BP);
    TestTrue(TEXT("UE rename exported"),SyncActor(*BP,Doc,EActorTransfer::Export) &&
        Doc.Text.Contains(TEXT("FromEditor: BS.int32 = 12;")) && !Doc.Text.Contains(Id.ToString(EGuidFormats::Digits)));
    Doc.Text.ReplaceInline(TEXT(" = 12;"),TEXT(" = 0.3;"));
    TestTrue(TEXT("Invalid default rejected"),Doc.Save() && !SyncActor(*BP,Doc,EActorTransfer::Load) &&
        BP->NewVariables.Num()==1 && BP->NewVariables[0].VarGuid==Id);
    Doc.Text = Empty;
    TestTrue(TEXT("Delete restores initial source"),Apply() && BP->NewVariables.IsEmpty() &&
        !BP->GeneratedClass->FindPropertyByName(TEXT("FromEditor")) && Doc.Text==Empty);
    FEdGraphPinType Pin;
    Pin.PinCategory = UEdGraphSchema_K2::PC_Boolean;
    if (!FBlueprintEditorUtils::AddMemberVariable(BP,TEXT("EnabledLocal"),Pin)) return false;
    FKismetEditorUtilities::CompileBlueprint(BP);
    const FGuid NativeId = BP->NewVariables.Last().VarGuid;
    TestTrue(TEXT("Export new bool"),SyncActor(*BP,Doc,EActorTransfer::Export) &&
        Doc.Text.Contains(TEXT("EnabledLocal!: boolean;")) && BP->NewVariables.Last().VarGuid == NativeId && !Doc.Text.Contains(NativeId.ToString(EGuidFormats::Digits)));
    Pin.PinCategory = UEdGraphSchema_K2::PC_Real;
    Pin.PinSubCategory = UEdGraphSchema_K2::PC_Double;
    FBlueprintEditorUtils::ChangeMemberVariableType(BP,TEXT("EnabledLocal"),Pin);
    FKismetEditorUtilities::CompileBlueprint(BP);
    TestTrue(TEXT("Export retyped double"),SyncActor(*BP,Doc,EActorTransfer::Export) &&
        Doc.Text.Contains(TEXT("EnabledLocal!: number;")) && BP->NewVariables.Last().VarGuid == NativeId && !Doc.Text.Contains(NativeId.ToString(EGuidFormats::Digits)));
    auto& Variable = BP->NewVariables.Last();
    Variable.PropertyFlags &= ~CPF_DisableEditOnInstance;
    Variable.Category = FText::FromString(TEXT("Settings"));
    Variable.SetMetaData(TEXT("Tooltip"),TEXT("Measured value"));
    Variable.SetMetaData(TEXT("ClampMin"),TEXT("0"));
    Variable.SetMetaData(TEXT("ExposeOnSpawn"),TEXT("true"));
    FKismetEditorUtilities::CompileBlueprint(BP);
    if (!TestTrue(TEXT("Export editable, category, tooltip and numeric clamp"),SyncActor(*BP,Doc,EActorTransfer::Export) &&
        Doc.Text.Contains(TEXT("editable")) && Doc.Text.Contains(TEXT("Settings")) &&
        Doc.Text.Contains(TEXT("Measured value")) && Doc.Text.Contains(TEXT("clampMin")) &&
        Doc.Text.Contains(TEXT("exposeOnSpawn")))) return false;
    const FString MetadataSource = Doc.Text;
    const int32 Decorator = Doc.Text.Find(TEXT("@BS.Property("));
    const int32 End = Doc.Text.Find(TEXT(")"),ESearchCase::CaseSensitive,ESearchDir::FromStart,Decorator);
    Doc.Text.RemoveAt(Decorator,End-Decorator+1);
    Doc.Text.InsertAt(Decorator,TEXT("@BS.Property({ readOnly: true })"));
    if (!TestTrue(TEXT("Script removes instance editing and applies read-only"),Apply() &&
        (BP->NewVariables.Last().PropertyFlags & CPF_DisableEditOnInstance) &&
        (BP->NewVariables.Last().PropertyFlags & CPF_BlueprintReadOnly) &&
        !BP->NewVariables.Last().HasMetaData(TEXT("Tooltip")) &&
        !BP->GeneratedClass->FindPropertyByName(TEXT("EnabledLocal"))->GetBoolMetaData(TEXT("ExposeOnSpawn")))) return false;
    Doc.Text = MetadataSource;
    if (!TestTrue(TEXT("Script restores editor variable settings"),Apply() &&
        !(BP->NewVariables.Last().PropertyFlags & (CPF_DisableEditOnInstance | CPF_BlueprintReadOnly)) &&
        BP->NewVariables.Last().Category.ToString()==TEXT("Settings") &&
        BP->NewVariables.Last().GetMetaData(TEXT("Tooltip"))==TEXT("Measured value") &&
        BP->GeneratedClass->FindPropertyByName(TEXT("EnabledLocal"))->GetBoolMetaData(TEXT("ExposeOnSpawn")))) return false;
    FBlueprintEditorUtils::RemoveMemberVariable(BP,TEXT("EnabledLocal"));
    FKismetEditorUtilities::CompileBlueprint(BP);
    TestTrue(TEXT("Export UE deletion"),SyncActor(*BP,Doc,EActorTransfer::Export) && Doc.Text==Empty);
    Doc.Text.InsertAt(Doc.Text.Len()-2,
        TEXT("  @BS.Property() ByName: BS.Map<BS.int32, BS.Name> = {Alpha: 4};\n")
        TEXT("  @BS.Property() ByNumber: BS.Map<string, BS.int32> = {\"-2\": \"second\"};\n"));
    if (!Apply()) return false;
    auto* NameMap = FindFProperty<FMapProperty>(BP->GeneratedClass,TEXT("ByName"));
    auto* NumberMap = FindFProperty<FMapProperty>(BP->GeneratedClass,TEXT("ByNumber"));
    if (!TestTrue(TEXT("Both maps have typed keys"),NameMap && NameMap->KeyProp->IsA<FNameProperty>() &&
        NumberMap && NumberMap->KeyProp->IsA<FIntProperty>())) return false;
    auto* Defaults = BP->GeneratedClass->GetDefaultObject();
    FScriptMapHelper Names(NameMap,NameMap->ContainerPtrToValuePtr<void>(Defaults));
    FScriptMapHelper Numbers(NumberMap,NumberMap->ContainerPtrToValuePtr<void>(Defaults));
    const FName Alpha(TEXT("Alpha"));
    const int32 Index = -2;
    const int32 Score = 8;
    const FString Label = TEXT("updated");
    TestTrue(TEXT("Map values imported"),Names.FindValueFromHash(&Alpha) && Numbers.FindValueFromHash(&Index));
    Names.AddPair(&Alpha,&Score);
    Numbers.AddPair(&Index,&Label);
    TestTrue(TEXT("Typed Map values export"),SyncActor(*BP,Doc,EActorTransfer::Export) &&
        Doc.Text.Contains(TEXT("8")) && Doc.Text.Contains(TEXT("updated")));
    const FString ValidMaps = Doc.Text;
    Doc.Text.ReplaceInline(TEXT("\"-2\""),TEXT("\"-02\""));
    TestTrue(TEXT("Reject noncanonical integer key"),Doc.Save() && !SyncActor(*BP,Doc,EActorTransfer::Load));
    Doc.Text = ValidMaps;
    if (!Apply()) return false;
    Doc.Text.InsertAt(Doc.Text.Len()-2,
        TEXT("  @BS.Property() BoundsValue: BS.Struct<\"/Script/CoreUObject.Box\"> = \"(Min=(X=1,Y=2,Z=3),Max=(X=4,Y=5,Z=6),IsValid=1)\";\n")
        TEXT("  @BS.Property() DormancyValue: BS.Enum<\"/Script/Engine.ENetDormancy\"> = \"DORM_Initial\";\n")
        TEXT("  @BS.Property() TextureValue: BS.Object<\"/Script/Engine.Texture\"> = \"/Engine/EngineResources/DefaultTexture.DefaultTexture\";\n")
        TEXT("  @BS.Property() ActorType: BS.Class<\"/Script/Engine.Actor\"> = \"/Script/Engine.Pawn\";\n"));
    if (!TestTrue(TEXT("Import asset-typed variable defaults"),Apply())) return false;
    auto* Generated = BP->GeneratedClass.Get();
    Defaults = Generated->GetDefaultObject();
    auto* Bounds = FindFProperty<FStructProperty>(Generated,TEXT("BoundsValue"));
    auto* Texture = FindFProperty<FObjectProperty>(Generated,TEXT("TextureValue"));
    auto* ActorType = FindFProperty<FClassProperty>(Generated,TEXT("ActorType"));
    auto* Dormancy = Generated->FindPropertyByName(TEXT("DormancyValue"));
    if (!TestTrue(TEXT("Reflected asset-based types"),Bounds && Texture && ActorType && Dormancy)) return false;
    auto* Box = Bounds->ContainerPtrToValuePtr<FBox>(Defaults);
    TestEqual(TEXT("Struct value"),Box->Min,FVector(1,2,3));
    TestEqual(TEXT("Enum value"),Values::Encode(Dormancy,Dormancy->ContainerPtrToValuePtr<void>(Defaults))->AsString(), FString(TEXT("DORM_Initial")));
    TestNotNull(TEXT("Hard object loaded"),Texture->GetObjectPropertyValue_InContainer(Defaults));
    TestEqual(TEXT("Hard class loaded"),ActorType->GetObjectPropertyValue_InContainer(Defaults), static_cast<UObject*>(APawn::StaticClass()));
    Box->Min.X=2;
    ActorType->SetObjectPropertyValue_InContainer(Defaults,AActor::StaticClass());
    Texture->SetObjectPropertyValue_InContainer(Defaults,nullptr);
    if (auto* Byte=CastField<FByteProperty>(Dormancy))
        Byte->SetPropertyValue_InContainer(Defaults,DORM_DormantAll);
    else if (auto* Enum=CastField<FEnumProperty>(Dormancy))
        Enum->GetUnderlyingProperty()->SetIntPropertyValue(Enum->ContainerPtrToValuePtr<void>(Defaults),int64(DORM_DormantAll));
    TestTrue(TEXT("Export edited struct, enum, object and class defaults"),SyncActor(*BP,Doc,EActorTransfer::Export) &&
        Doc.Text.Contains(TEXT("X=2")) && Doc.Text.Contains(TEXT("DORM_DormantAll")) &&
        !Doc.Text.Contains(TEXT("DefaultTexture.DefaultTexture")) && Doc.Text.Contains(TEXT("= \"/Script/Engine.Actor\"")));

    const FString TypePrefix = BP->GetOutermost()->GetName();
    auto* StructurePackage = CreatePackage(*(TypePrefix+TEXT("_Record")));
    auto* EnumPackage = CreatePackage(*(TypePrefix+TEXT("_Choice")));
    auto* Record = FStructureEditorUtils::CreateUserDefinedStruct(StructurePackage,TEXT("Record"),RF_Public|RF_Standalone);
    auto* Choice = Cast<UUserDefinedEnum>(FEnumEditorUtils::CreateUserDefinedEnum(EnumPackage,TEXT("Choice"),RF_Public|RF_Standalone));
    if (!Record || !Choice) return false;
    ON_SCOPE_EXIT
    {
        StructurePackage->SetDirtyFlag(false);
        EnumPackage->SetDirtyFlag(false);
    };
    FEnumEditorUtils::AddNewEnumeratorForUserDefinedEnum(Choice);
    FEnumEditorUtils::AddNewEnumeratorForUserDefinedEnum(Choice);
    auto* BoolField = CastField<FBoolProperty>(*TFieldIterator<FProperty>(Record));
    if (!TestNotNull(TEXT("User-defined struct has initial bool field"),BoolField)) return false;
    const FString MemberName = Record->GetAuthoredNameForField(BoolField);
    const FString FirstChoice = Choice->GetDisplayNameTextByIndex(0).ToString();
    const FString SecondChoice = Choice->GetDisplayNameTextByIndex(1).ToString();
    Doc.Text.InsertAt(Doc.Text.Len()-2,FString::Printf(
        TEXT("  @BS.Property() BlueprintRecord: BS.Struct<\"%s\"> = {\"%s\": true};\n")
        TEXT("  @BS.Property() BlueprintChoice: BS.Enum<\"%s\"> = \"%s\";\n"),
        *Record->GetPathName(),*MemberName,*Choice->GetPathName(),*SecondChoice));
    if (!TestTrue(TEXT("Import user-defined asset declarations"),Apply())) return false;
    Generated = BP->GeneratedClass.Get();
    Defaults = Generated->GetDefaultObject();
    auto* RecordProperty = FindFProperty<FStructProperty>(Generated,TEXT("BlueprintRecord"));
    auto* ChoiceProperty = Generated->FindPropertyByName(TEXT("BlueprintChoice"));
    if (!TestTrue(TEXT("User-defined assets resolve"),RecordProperty && RecordProperty->Struct==Record &&
        Values::DefaultEnum(ChoiceProperty)==Choice)) return false;
    auto* RecordData = RecordProperty->ContainerPtrToValuePtr<void>(Defaults);
    TestTrue(TEXT("Authored field name decodes into struct"),BoolField->GetPropertyValue_InContainer(RecordData));
    BoolField->SetPropertyValue_InContainer(RecordData,false);
    {
        Values::FPending NewChoice(ChoiceProperty);
        if (!NewChoice.Parse(MakeShared<FJsonValueString>(FirstChoice))) return false;
        NewChoice.Apply(Defaults);
    }
    TestTrue(TEXT("Reverse export of user-defined assets"),SyncActor(*BP,Doc,EActorTransfer::Export) &&
        Doc.Text.Contains(Record->GetPathName()) && Doc.Text.Contains(Choice->GetPathName()) &&
        !Doc.Text.Contains(BoolField->GetName()));

    const FName NotifyName(TEXT("OnRep_BlueprintChoice"));
    auto* NotifyGraph = FBlueprintEditorUtils::CreateNewGraph(BP,NotifyName,UEdGraph::StaticClass(),UEdGraphSchema_K2::StaticClass());
    FBlueprintEditorUtils::AddFunctionGraph<UClass>(BP,NotifyGraph,true,nullptr);
    const int32 VariableIndex = FBlueprintEditorUtils::FindNewVariableIndex(BP,TEXT("BlueprintChoice"));
    if (VariableIndex == INDEX_NONE) return false;
    auto& Replicated = BP->NewVariables[VariableIndex];
    Replicated.PropertyFlags |= CPF_Net|CPF_RepNotify;
    Replicated.RepNotifyFunc = NotifyName;
    Replicated.ReplicationCondition = COND_OwnerOnly;
    Replicated.SetMetaData(FBlueprintMetadata::MD_Private,TEXT("true"));
    BP->CategorySorting = {TEXT("Network"),TEXT("Other")};
    FKismetEditorUtilities::CompileBlueprint(BP);
    if (!TestTrue(TEXT("Export RepNotify, privacy and category order"),SyncActor(*BP,Doc,EActorTransfer::Export) &&
        Doc.Text.Contains(TEXT("repNotify")) && Doc.Text.Contains(TEXT("COND_OwnerOnly")) &&
        Doc.Text.Contains(TEXT("categoryOrder")) && Doc.Text.Contains(TEXT("private")))) return false;
    const FString ReplicatedSource = Doc.Text;
    const FString MissingCallback = ReplicatedSource.Replace(TEXT("\"OnRep_BlueprintChoice\""),TEXT("\"MissingCallback\""));
    Doc.Text = MissingCallback;
    TestFalse(TEXT("Missing RepNotify rejected by preview"),CheckScriptDraft(*BP,Doc));
    const int32 RepEnd = ReplicatedSource.Find(TEXT(" BlueprintChoice"));
    if (!TestTrue(TEXT("Found replicated declaration"),RepEnd != INDEX_NONE)) return false;
    const int32 RepTag = ReplicatedSource.Left(RepEnd).Find(TEXT("@BS.Property("),ESearchCase::CaseSensitive,ESearchDir::FromEnd);
    if (!TestTrue(TEXT("Found replicated decorator"),RepTag != INDEX_NONE)) return false;
    Doc.Text = ReplicatedSource.Left(RepTag) + TEXT("@BS.Property({ replicated: true, readOnly: true })") + ReplicatedSource.Mid(RepEnd);
    Doc.Text.ReplaceInline(TEXT("[\"Network\",\"Other\"]"),TEXT("[\"Other\",\"Network\"]"));
    if (!TestTrue(TEXT("Script switches to replication and reverses category order"),Apply() &&
        BP->CategorySorting == TArray<FName>{TEXT("Other"),TEXT("Network")} &&
        BP->NewVariables[VariableIndex].RepNotifyFunc.IsNone() &&
        (BP->NewVariables[VariableIndex].PropertyFlags & CPF_BlueprintReadOnly))) return false;
    Doc.Text = ReplicatedSource;
    if (!TestTrue(TEXT("Script restores replication callback, condition and privacy"),Apply() &&
        BP->CategorySorting == TArray<FName>{TEXT("Network"),TEXT("Other")} &&
        BP->NewVariables[VariableIndex].RepNotifyFunc == NotifyName &&
        BP->NewVariables[VariableIndex].ReplicationCondition == COND_OwnerOnly &&
        BP->NewVariables[VariableIndex].HasMetaData(FBlueprintMetadata::MD_Private))) return false;
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScriptBindingTest, "BlueprintScript.P2.DefaultBinding",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FScriptBindingTest::RunTest(const FString&)
{
    using namespace BlueprintScript;
    auto* Settings = GetMutableDefault<UBlueprintScriptSettings>();
    const FString Folder = TEXT("Saved/BlueprintScriptTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    TGuardValue<bool> Auto(Settings->bAutoCreateScripts, true);
    TGuardValue<FString> Root(Settings->ScriptRoot.Path, Folder);
    TGuardValue<FString> Suffix(Settings->ScriptSuffix,TEXT("Script"));

    const FString Name = TEXT("BP_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    UPackage* Package = CreatePackage(*(TEXT("/Game/Character/") + Name));
    auto* BP = FKismetEditorUtilities::CreateBlueprint(APawn::StaticClass(), Package, *Name,
        BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    if (!TestNotNull(TEXT("Pawn Blueprint"), BP)) return false;
    ON_SCOPE_EXIT
    {
        FAssetRegistryModule::AssetDeleted(BP);
        Package->SetDirtyFlag(false);
    };
    const FString Expected = Folder / TEXT("Character") / (Name + TEXT("_Script.ts"));
    const FString DefaultFile = FPaths::ProjectDir() / Expected;
    const FString Manual = Folder / (Name + TEXT("_Child_Script.ts"));
    const FString ManualFile = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / Manual);
    ON_SCOPE_EXIT
    {
        IFileManager::Get().Delete(*ManualFile);
        IFileManager::Get().Delete(*DefaultFile);
        IFileManager::Get().DeleteDirectory(*FPaths::GetPath(DefaultFile));
        IFileManager::Get().DeleteDirectory(*FPaths::GetPath(ManualFile));
    };
    TestEqual(TEXT("Mirrored name"), DefaultPath(*BP), Expected);
    Settings->bAutoCreateScripts = false;
    OnAssetCreated(BP);
    TestTrue(TEXT("Auto create disabled"), BoundPath(*BP).IsEmpty() && !FPaths::FileExists(DefaultFile));
    Settings->bAutoCreateScripts = true;
    TestEqual(TEXT("Dotted module"),ModuleName(*BP),TEXT("Character.")+Name+TEXT("_Script"));
    FAssetRegistryModule::AssetCreated(BP);
    TestEqual(TEXT("Auto binding"), BoundPath(*BP), Expected);
    FString Text;
    TestTrue(TEXT("Generated class"), FFileHelper::LoadFileToString(Text, *DefaultFile) &&
        Text.Contains(TEXT("export default class ") + Name + TEXT("_Script")));
    FText Error;
    TestTrue(TEXT("Pawn parent reflected"), Text.Contains(TEXT("extends UE.Pawn")));
    auto* ObjectBP = FKismetEditorUtilities::CreateBlueprint(UObject::StaticClass(), GetTransientPackage(),
        *Name, BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    TestTrue(TEXT("Object Blueprint reflection"), ObjectBP && IsSupportedBlueprint(*ObjectBP) &&
        ActorSource(*ObjectBP, Name).Contains(TEXT("extends UE.Object")));
    TestTrue(TEXT("Omit inherited inventory"), !Text.Contains(TEXT("(reflection)")) && !Text.Contains(TEXT("DefaultSceneRoot!")));
    auto* SCS = BP->SimpleConstructionScript.Get();
    if (!TestNotNull(TEXT("Construction script"), SCS)) return false;
    auto* Pivot = SCS->CreateNode(USceneComponent::StaticClass(), TEXT("Pivot"));
    SCS->AddNode(Pivot);
    Pivot->AddChildNode(SCS->CreateNode(UStaticMeshComponent::StaticClass(), TEXT("BallMesh")));
    FEdGraphPinType Pin;
    Pin.PinCategory = UEdGraphSchema_K2::PC_Int;
    if (!TestTrue(TEXT("Create Speed"), FBlueprintEditorUtils::AddMemberVariable(BP, TEXT("Speed"), Pin))) return false;
    FKismetEditorUtilities::CompileBlueprint(BP);
    FScriptDocument Doc;
    Doc.Open(Expected);
    Doc.Text = TEXT("export default class ") + Name + TEXT("_Script {\n}\n");
    if (!Doc.Save()) return false;
    PreviewReflection(*BP, Doc);
    TestTrue(TEXT("Preview keeps disk baseline"), Doc.Dirty() && Doc.Text.Contains(TEXT("Speed!: BS.int32;")) &&
        !Doc.Baseline.Contains(TEXT("ReceiveBeginPlay(")));
    if (!Doc.Reload() || !TestTrue(TEXT("Upgrade empty template"), SyncActor(*BP, Doc))) return false;
    TestTrue(TEXT("Component hierarchy"), Doc.Text.Contains(TEXT("@BS.RootComponent()")) &&
        Doc.Text.Contains(TEXT("attachTo: \"Pivot\"")) && Doc.Text.Contains(TEXT("BallMesh!: UE.StaticMeshComponent;")));
    TestTrue(TEXT("Tab indentation and spaced members"),
        Doc.Text.Contains(TEXT("\n\t@BS.RootComponent()\n\tPivot!: UE.SceneComponent;\n\n\t@BS.Component")) &&
        Doc.Text.Contains(TEXT(";\n\n\t@BS.Property()\n\tSpeed!: BS.int32;")) &&
        !Doc.Text.Contains(TEXT("\n    @BS.")));
    auto* Speed = FindFProperty<FIntProperty>(BP->GeneratedClass, TEXT("Speed"));
    if (!TestNotNull(TEXT("Speed field"), Speed)) return false;
    UObject* CDO = BP->GeneratedClass->GetDefaultObject();
    Speed->SetPropertyValue_InContainer(CDO, 200);
    TestTrue(TEXT("Export defaults"), SyncActor(*BP, Doc) && Doc.Text.Contains(TEXT("Speed: BS.int32 = 200;")));
    Doc.Text.ReplaceInline(TEXT(" = 200;"), TEXT(" = 300;"));
    Doc.Text.InsertAt(Doc.Text.Len()-2, TEXT("\n\ttick() {}\n"));
    TestTrue(TEXT("Apply defaults"), Doc.Save() && SyncActor(*BP, Doc) && Speed->GetPropertyValue_InContainer(CDO) == 300);
    FKismetEditorUtilities::CompileBlueprint(BP);
    Speed = FindFProperty<FIntProperty>(BP->GeneratedClass, TEXT("Speed"));
    CDO = BP->GeneratedClass->GetDefaultObject();
    const FString Stable = Doc.Text;
    for (int32 I = 0; I < 3; ++I)
        TestTrue(TEXT("Stable after compilation"), SyncActor(*BP, Doc) && Doc.Text == Stable && Doc.Text.Contains(TEXT("tick()")));
    Doc.Text.ReplaceInline(TEXT("Speed: BS.int32 = 300;"), TEXT("Speed!: BS.int32;"));
    TestTrue(TEXT("Reset local"), Doc.Save() && SyncActor(*BP,Doc) && Speed->GetPropertyValue_InContainer(CDO) == 0);
    Doc.Text.ReplaceInline(TEXT("Speed!: BS.int32;"), TEXT("Speed: BS.int32 = 300;"));
    TestTrue(TEXT("Restore local"), Doc.Save() && SyncActor(*BP,Doc) && Speed->GetPropertyValue_InContainer(CDO) == 300);
    auto* Template = CastChecked<USceneComponent>(Pivot->ComponentTemplate);
    Template->SetHiddenInGame(true);
    TestTrue(TEXT("Export component change"), SyncActor(*BP,Doc) &&
        Doc.Text.Contains(TEXT("\n\toverrides: {")) && Doc.Text.Contains(TEXT("\n\t\t\"components\": {")) &&
        Doc.Text.Contains(TEXT("\n\t\t\t\"Pivot\": {\n\t\t\t\t\"bHiddenInGame\": true")));
    Doc.Text.ReplaceInline(TEXT(" = 300;"), TEXT(" = 310;"));
    Doc.Text.ReplaceInline(TEXT("\"bHiddenInGame\": true"), TEXT("\"bHiddenInGame\": false"));
    TestTrue(TEXT("Apply local default and reset component in one edit"), Doc.Save() && SyncActor(*BP,Doc) &&
        Speed->GetPropertyValue_InContainer(CDO) == 310 &&
        !Template->bHiddenInGame && !Doc.Text.Contains(TEXT("\"bHiddenInGame\"")));
    Doc.Text.ReplaceInline(TEXT(" = 310;"), TEXT(" = 300;"));
    if (!Doc.Save() || !SyncActor(*BP,Doc)) return false;
    auto* Child = FKismetEditorUtilities::CreateBlueprint(BP->GeneratedClass, CreatePackage(*(TEXT("/Game/")+Name+TEXT("_Child"))),
        *(Name + TEXT("_Child")), BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    if (!TestNotNull(TEXT("Child Blueprint"),Child)) return false;
    auto* ChildDefaults = Child->GeneratedClass->GetDefaultObject();
    TestEqual(TEXT("Inherited Speed"), Speed->GetPropertyValue_InContainer(ChildDefaults), 300);
    auto* ActorLife = FindFProperty<FFloatProperty>(AActor::StaticClass(),TEXT("InitialLifeSpan"));
    if (!TestNotNull(TEXT("Inherited C++ property"),ActorLife)) return false;
    ActorLife->SetPropertyValue_InContainer(ChildDefaults,12.5f);
    auto* Sibling = FKismetEditorUtilities::CreateBlueprint(BP->GeneratedClass, GetTransientPackage(),
        *(Name + TEXT("_Sibling")), BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    if (!Sibling) return false;
    auto Effective = [&](UBlueprint* Asset)
    {
        return CastChecked<USceneComponent>(Pivot->GetActualComponentTemplate(CastChecked<UBlueprintGeneratedClass>(Asset->GeneratedClass)));
    };
    Speed->SetPropertyValue_InContainer(ChildDefaults,0);
    const FString ChildSource = ActorSource(*Child,FPaths::GetBaseFilename(Manual));
    TestTrue(TEXT("Import parent script"),ChildSource.Contains(TEXT("import BSParent from \"./Character/")) &&
        ChildSource.Contains(TEXT("extends BSParent")) && !ChildSource.Contains(TEXT("BallMesh!:")));
    TestTrue(TEXT("Each inherited property override has its own line"),
        ChildSource.Contains(TEXT("\n\t\t\t\"InitialLifeSpan\": 12.5")) &&
        ChildSource.Contains(TEXT("\n\t\t\t\"Speed\": 0")));
    if (!FFileHelper::SaveStringToFile(ChildSource,*ManualFile) || BoundPath(*Child)!=Manual) return false;
    FScriptDocument ChildDoc;
    ChildDoc.Open(Manual);
    auto ResetBlueprintDecorator = [](FString& Source)
    {
        const int32 Start = Source.Find(TEXT("@BS.Blueprint("),ESearchCase::CaseSensitive);
        if (Start == INDEX_NONE) return false;
        const int32 Close = Source.Find(TEXT("\n})"),ESearchCase::CaseSensitive,ESearchDir::FromStart,Start);
        if (Close == INDEX_NONE) return false;
        Source = Source.Left(Start)+TEXT("@BS.Blueprint()")+Source.Mid(Close+3);
        return true;
    };
    if (!TestTrue(TEXT("Find formatted override block"),ResetBlueprintDecorator(ChildDoc.Text))) return false;
    TestTrue(TEXT("Reset to parent"),ChildDoc.Save() && SyncActor(*Child,ChildDoc) &&
        ActorLife->GetPropertyValue_InContainer(ChildDefaults) == ActorLife->GetPropertyValue_InContainer(CDO) &&
        Speed->GetPropertyValue_InContainer(ChildDefaults) == 300 && Speed->GetPropertyValue_InContainer(CDO) == 300);
    ChildDoc.Text.ReplaceInline(TEXT("@BS.Blueprint()"),
        TEXT("@BS.Blueprint({\n\toverrides: {\n\t\t\"components\": {\n\t\t\t\"Pivot\": {\n\t\t\t\t\"bHiddenInGame\": true,\n\t\t\t\t\"bVisible\": false\n\t\t\t}\n\t\t}\n\t}\n})"));
    if (!TestTrue(TEXT("First child component override"), ChildDoc.Save() && SyncActor(*Child,ChildDoc))) return false;
    TestTrue(TEXT("Private template"), Effective(Child) != Template && Effective(Child)->bHiddenInGame &&
        !Effective(Child)->IsVisible() && !Template->bHiddenInGame && Effective(Sibling) == Template);
    FKismetEditorUtilities::CompileBlueprint(Child);
    TestTrue(TEXT("Override survives compile"), Effective(Child)->bHiddenInGame);
    ChildDoc.Text.ReplaceInline(TEXT("\"bHiddenInGame\": true"), TEXT("\"bHiddenInGame\": false"));
    TestTrue(TEXT("Partial reset keeps other field"), ChildDoc.Save() && SyncActor(*Child,ChildDoc) &&
        !Effective(Child)->bHiddenInGame && !Effective(Child)->IsVisible());
    ChildDoc.Text.ReplaceInline(TEXT("\"bVisible\": false"), TEXT("\"bVisible\": true"));
    TestTrue(TEXT("Last reset restores inherited template"), ChildDoc.Save() && SyncActor(*Child,ChildDoc) &&
        Effective(Child) == Template && Effective(Sibling) == Template);
    Speed->SetPropertyValue_InContainer(CDO, 400);
    Doc.Text.ReplaceInline(TEXT(" = 300;"), TEXT(" = 500;"));
    TestTrue(TEXT("Refuse competing changes"), Doc.Save() && !SyncActor(*BP, Doc) &&
        Speed->GetPropertyValue_InContainer(CDO) == 400 && Doc.Text.Contains(TEXT(" = 500;")));
    Settings->ScriptRoot.Path = Folder / TEXT("Other");
    TestTrue(TEXT("New root detaches"),BoundPath(*BP).IsEmpty());
    Settings->ScriptRoot.Path = Folder;
    TestEqual(TEXT("Old root rediscovers"),BoundPath(*BP),Expected);
    Settings->ScriptSuffix = TEXT("Other");
    TestTrue(TEXT("Suffix switches lookup"),BoundPath(*BP).IsEmpty() && DefaultPath(*BP).EndsWith(TEXT("_Other.ts")));
    Settings->ScriptSuffix = TEXT("Script");
    TestEqual(TEXT("Suffix rediscovers"),BoundPath(*BP),Expected);
    const FString CopyName = Name + TEXT("_Copy");
    auto* CopyPkg = CreatePackage(*(TEXT("/Game/Character/")+CopyName));
    auto* Copy = DuplicateObject<UBlueprint>(BP,CopyPkg,*CopyName);
    Settings->bAutoCreateScripts = false;
    FAssetRegistryModule::AssetCreated(Copy);
    const FString CopyFile = FPaths::ProjectDir() / DefaultPath(*Copy);
    ON_SCOPE_EXIT { FAssetRegistryModule::AssetDeleted(Copy); CopyPkg->SetDirtyFlag(false); IFileManager::Get().Delete(*CopyFile); };
    TestTrue(TEXT("Copy has independent script with source edits"), FFileHelper::LoadFileToString(Text,*CopyFile) &&
        Text.Contains(TEXT("class ")+CopyName+TEXT("_Script")) && Text.Contains(TEXT("tick()")) && Text.Contains(TEXT(" = 500;")));
    const FString OriginalObjectPath = Copy->GetPathName();
    const FString MovedName = CopyName + TEXT("_Moved");
    auto* MovedPackage = CreatePackage(*(TEXT("/Game/Moved/")+MovedName));
    if (!Copy->Rename(*MovedName,MovedPackage,REN_DontCreateRedirectors | REN_NonTransactional)) return false;
    FAssetRegistryModule::AssetRenamed(Copy,OriginalObjectPath);
    const FString MovedFile = FPaths::ProjectDir() / DefaultPath(*Copy);
    ON_SCOPE_EXIT { MovedPackage->SetDirtyFlag(false); IFileManager::Get().Delete(*MovedFile); IFileManager::Get().DeleteDirectory(*FPaths::GetPath(MovedFile)); };
    TestTrue(TEXT("Move and rename preserve hand-written code"),!FPaths::FileExists(CopyFile) &&
        FFileHelper::LoadFileToString(Text,*MovedFile) && Text.Contains(TEXT("class ")+MovedName+TEXT("_Script")) && Text.Contains(TEXT("tick()")));
    const FString Existing = Text;
    OnAssetRenamed(FAssetData(Copy),BP->GetPathName());
    TestTrue(TEXT("Collision preserves both files"),FPaths::FileExists(DefaultFile) &&
        FFileHelper::LoadFileToString(Text,*MovedFile) && Text == Existing);
    IFileManager::Get().Delete(*MovedFile);
    auto* NoScript = DuplicateObject<UBlueprint>(Copy,CreatePackage(*(TEXT("/Game/")+Name+TEXT("_Bare"))),*(Name+TEXT("_Bare")));
    Settings->bAutoCreateScripts = true;
    IFileManager::Get().Delete(*CopyFile);
    auto* BareCopy = DuplicateObject<UBlueprint>(NoScript,CreatePackage(*(TEXT("/Game/")+Name+TEXT("_BareCopy"))),*(Name+TEXT("_BareCopy")));
    OnAssetCreated(BareCopy);
    TestTrue(TEXT("Unscripted duplicate stays optional"),BoundPath(*BareCopy).IsEmpty());
    IFileManager::Get().Delete(*(FPaths::ProjectDir()/DefaultPath(*BareCopy)));
    Settings->ScriptRoot.Path = TEXT("../NotInProject");
    TestTrue(TEXT("Reject outside root"), DefaultPath(*BP).IsEmpty());
    return !HasAnyErrors();
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNonActorBlueprintRoundTrip, "BlueprintScript.P4.NonActorClasses",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNonActorBlueprintRoundTrip::RunTest(const FString&)
{
    using namespace BlueprintScript;
    FEditorScriptExecutionGuard AllowExecution;
    auto* Settings = GetMutableDefault<UBlueprintScriptSettings>();
    TGuardValue<bool> Auto(Settings->bAutoCreateScripts, false);
    TGuardValue<FString> Root(Settings->ScriptRoot.Path, TEXT("Saved/BlueprintScriptTests"));
    TGuardValue<FString> Suffix(Settings->ScriptSuffix, TEXT("Script"));
    const FString Compiler = FPaths::ConvertRelativePathToFull(
        IPluginManager::Get().FindPlugin(TEXT("BlueprintScript"))->GetBaseDir() / TEXT("Tools/TypeScript/compiler.cjs"));
    for (UClass* Parent : {UObject::StaticClass(), UActorComponent::StaticClass(), USceneComponent::StaticClass()})
    {
        const FString Name = TEXT("BP_ClassCheck_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
        UPackage* Package = CreatePackage(*(TEXT("/Game/") + Name));
        auto Make = [&](UPackage* Outer, const FString& BlueprintName)
        {
            return FKismetEditorUtilities::CreateBlueprint(Parent, Outer, *BlueprintName,
                BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
        };
        auto* BP = Make(Package, Name);
        if (!TestTrue(TEXT("Supported ordinary Blueprint"), BP && IsSupportedBlueprint(*BP))) return false;
        FScriptDocument Doc;
        Doc.Path = DefaultPath(*BP);
        ON_SCOPE_EXIT
        {
            IFileManager::Get().Delete(*(FPaths::ProjectDir() / Doc.Path));
            Package->SetDirtyFlag(false);
        };
        const FString AddSource = TEXT("\n\t@BS.Function() Add(delta: BS.int32): BS.int32 { return this.Count + delta; }");
        auto Import = [&](UBlueprint& Asset, FScriptDocument& Document, const FString& Source)
        {
            const FString Path = Document.Path;
            if (!TestTrue(TEXT("Write fixture"), FFileHelper::SaveStringToFile(Source, *(FPaths::ProjectDir() / Path)))) return false;
            Document.Open(Path);
            if (SyncActor(Asset, Document, EActorTransfer::Load)) return true;
            AddError(Document.Problem.ToString());
            return false;
        };
        auto AddDefault = [](FString Source, int32 Value)
        {
            Source.InsertAt(Source.Find(TEXT("\n}"), ESearchCase::CaseSensitive, ESearchDir::FromEnd),
                FString::Printf(TEXT("\n\t@BS.Property() Count: BS.int32 = %d;"), Value));
            return Source;
        };
        const FString Defaults = AddDefault(ActorSource(*BP, Name + TEXT("_Script")), 3);
        if (!Import(*BP, Doc, Defaults)) return false;
        FString Logic = Defaults;
        Logic.InsertAt(Logic.Find(TEXT("\n}"), ESearchCase::CaseSensitive, ESearchDir::FromEnd), AddSource);
        if (!Import(*BP, Doc, Logic)) return false;

        auto* Count = FindFProperty<FIntProperty>(BP->GeneratedClass, TEXT("Count"));
        if (!TestNotNull(TEXT("Count reflected"), Count)) return false;
        Count->SetPropertyValue_InContainer(BP->GeneratedClass->GetDefaultObject(), 12);
        if (!SyncActor(*BP, Doc, EActorTransfer::Export)) { AddError(Doc.Problem.ToString()); return false; }
        TestTrue(TEXT("Edited default exported"), Doc.Text.Contains(TEXT("= 12")));
        TestFalse(TEXT("No raw graph metadata"), Doc.Text.Contains(TEXT("BS.GraphData")) || Doc.Text.Contains(TEXT("BS.nodes")));

        const FString CopyName = Name + TEXT("_Copy");
        UPackage* CopyPackage = CreatePackage(*(TEXT("/Game/") + CopyName));
        ON_SCOPE_EXIT { CopyPackage->SetDirtyFlag(false); };
        auto* Copy = Make(CopyPackage, CopyName);
        if (!TestNotNull(TEXT("Independent Blueprint"), Copy)) return false;
        FScriptDocument Rebuilt;
        Rebuilt.Path = DefaultPath(*Copy);
        ON_SCOPE_EXIT { IFileManager::Get().Delete(*(FPaths::ProjectDir() / Rebuilt.Path)); };
        const FString RebuiltDefaults = AddDefault(ActorSource(*Copy, CopyName + TEXT("_Script")), 12);
        if (!Import(*Copy, Rebuilt, RebuiltDefaults) || !Import(*Copy, Rebuilt, Doc.Text.Replace(*Name, *CopyName))) return false;
        UObject* Instance = NewObject<UObject>(GetTransientPackage(), Copy->GeneratedClass);
        UFunction* Add = Instance->FindFunction(TEXT("Add"));
        if (!TestNotNull(TEXT("Rebuilt Blueprint function"), Add)) return false;
        struct { int32 Delta = 5; int32 Result = 0; } Params;
        Instance->ProcessEvent(Add, &Params);
        TestEqual(TEXT("Rebuilt function reads edited default"), Params.Result, 17);

        const FString Stem = CopyName + TEXT("_Runtime");
        const FString Script = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() /
            TEXT("BlueprintScriptTests") / (Stem + TEXT(".ts")));
        const FString Base = Parent == UObject::StaticClass() ? TEXT("Object") : Parent->GetName();
        const FString Source = FString::Printf(TEXT(
            "import * as UE from \"ue\";\n"
            "import { BS } from \"blueprintscript\";\n"
            "declare module \"ue\" { interface %s { Count: BS.int32; Add(delta: BS.int32): BS.int32; } }\n"
            "@BS.Blueprint() export default class %s extends UE.%s {\n"
            "    @BS.Field() private calls = 0;\n"
            "    @BS.Method() override Add(delta: BS.int32): BS.int32 { return this.Count + delta + ++this.calls; }\n"
            "}\n"), *Base, *Stem, *Base);
        if (!TestTrue(TEXT("Write runtime fixture"), FFileHelper::SaveStringToFile(Source, *Script))) return false;
        ON_SCOPE_EXIT { IFileManager::Get().Delete(*Script); };
        const FString Args = FString::Printf(TEXT("\"%s\" \"%s\""), *Compiler, *Script);
        FString Output, Error;
        int32 Code = -1;
        if (!FPlatformProcess::ExecProcess(TEXT("node"), *Args, &Code, &Output, &Error) || Code != 0)
        {
            AddError(FString::Printf(TEXT("%s TypeScript compile failed (%d): %s%s"), *Base, Code, *Output, *Error));
            return false;
        }
        auto* Runtime = NewObject<UBlueprintScriptSubsystem>(NewObject<UGameInstance>());
        if (!TestTrue(TEXT("Bind compiled TS override"), Runtime->BindCompiled(Copy->GeneratedClass,
            Output.TrimStartAndEnd() / (Stem + TEXT(".bindings.json"))))) return false;
        UObject* Second = NewObject<UObject>(GetTransientPackage(), Copy->GeneratedClass);
        const auto CallAdd = [](UObject* Target)
        {
            struct { int32 Delta = 5; int32 Result = 0; } Call;
            Target->ProcessEvent(Target->FindFunctionChecked(TEXT("Add")), &Call);
            return Call.Result;
        };
        TestEqual(TEXT("TS override reads the UE property"), CallAdd(Instance), 18);
        TestEqual(TEXT("TS private field persists"), CallAdd(Instance), 19);
        TestEqual(TEXT("TS private field is isolated per instance"), CallAdd(Second), 18);
        Runtime->Deinitialize();
        TestEqual(TEXT("Blueprint function restored after unbind"), CallAdd(Instance), 17);
    }

    auto* Unsupported = NewObject<UBlueprint>();
    Unsupported->BlueprintType = BPTYPE_FunctionLibrary;
    Unsupported->ParentClass = UObject::StaticClass();
    TestFalse(TEXT("Special Blueprint type is excluded"), IsSupportedBlueprint(*Unsupported));
    TestTrue(TEXT("Special Blueprint has no binding path"), DefaultPath(*Unsupported).IsEmpty());
    Unsupported->BlueprintType = BPTYPE_Normal;
    for (UClass* Parent : {UAnimInstance::StaticClass(), UDataAsset::StaticClass()})
    {
        Unsupported->ParentClass = Parent;
        TestFalse(TEXT("Framework-specific UObject class is excluded"), IsSupportedBlueprint(*Unsupported));
    }
    return !HasAnyErrors();
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintScriptClassPolicyTest, "BlueprintScript.P4.ClassPolicy",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBlueprintScriptClassPolicyTest::RunTest(const FString&)
{
    using namespace BlueprintScript;
    TestTrue(TEXT("Engine Actor uses the default"), IsSupportedBlueprintClass(AActor::StaticClass()));
    TestTrue(TEXT("Engine component uses the default"), IsSupportedBlueprintClass(USceneComponent::StaticClass()));
    TestTrue(TEXT("Plain Object uses the default"), IsSupportedBlueprintClass(UObject::StaticClass()));
    TestFalse(TEXT("Native class explicitly disabled"), IsSupportedBlueprintClass(AScriptPolicyDisabled::StaticClass()));
    TestFalse(TEXT("Unmarked native descendant inherits disabled"), IsSupportedBlueprintClass(AScriptPolicyInherited::StaticClass()));
    TestTrue(TEXT("Nearest native declaration enables support"), IsSupportedBlueprintClass(AScriptPolicyEnabled::StaticClass()));
    TestFalse(TEXT("Metadata cannot enable a specialized asset"), IsSupportedBlueprintClass(UScriptPolicySpecialAsset::StaticClass()));

    TGuardValue<bool> Auto(GetMutableDefault<UBlueprintScriptSettings>()->bAutoCreateScripts, false);
    const auto CheckBlueprint = [&](UClass* Parent, bool bExpected)
    {
        const FString Name = TEXT("BP_Policy_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
        UPackage* Package = CreatePackage(*(TEXT("/Game/") + Name));
        ON_SCOPE_EXIT { Package->SetDirtyFlag(false); };
        UBlueprint* BP = FKismetEditorUtilities::CreateBlueprint(Parent, Package, *Name,
            BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
        if (!TestNotNull(TEXT("Policy Blueprint"), BP)) return;
        TestEqual(TEXT("Editor policy"), IsSupportedBlueprint(*BP), bExpected);
        TestEqual(TEXT("Script path availability"), !DefaultPath(*BP).IsEmpty(), bExpected);
        TestEqual(TEXT("Generated class policy"), IsSupportedBlueprintClass(BP->GeneratedClass), bExpected);
    };
    CheckBlueprint(AScriptPolicyInherited::StaticClass(), false);
    CheckBlueprint(AScriptPolicyEnabled::StaticClass(), true);
    return !HasAnyErrors();
}

#endif
