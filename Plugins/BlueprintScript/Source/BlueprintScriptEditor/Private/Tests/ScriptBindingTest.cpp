#if WITH_DEV_AUTOMATION_TESTS

#include "ScriptBinding.h"
#include "ActorScript.h"
#include "ScriptDocument.h"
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
    const FString Handwritten = Doc.Text;
    if (!TestTrue(TEXT("Add and round trip"),Apply() && BP->NewVariables.Num()==1)) return false;
    const FGuid Id = BP->NewVariables[0].VarGuid;
    auto* Count = FindFProperty<FFloatProperty>(BP->GeneratedClass,TEXT("Count"));
    TestTrue(TEXT("Float 0.3"),Count && Count->GetPropertyValue_InContainer(BP->GeneratedClass->GetDefaultObject())==0.3f &&
        Doc.Text == Handwritten);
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
    FBlueprintEditorUtils::RemoveMemberVariable(BP,TEXT("EnabledLocal"));
    FKismetEditorUtilities::CompileBlueprint(BP);
    TestTrue(TEXT("Export UE deletion"),SyncActor(*BP,Doc,EActorTransfer::Export) && Doc.Text==Empty);
    return true;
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
    TestTrue(TEXT("Object Blueprint reflection"), ObjectBP && IsActorScript(*ObjectBP) &&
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

#endif
