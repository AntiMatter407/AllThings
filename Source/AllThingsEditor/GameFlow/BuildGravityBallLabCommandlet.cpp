#include "BuildGravityBallLabCommandlet.h"

#include "AllThings/GravityBall/GravityBallGameMode.h"
#include "AllThings/BuildWorkspace/GravityBallPlayerController.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/DirectionalLightComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/DirectionalLight.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/SavePackage.h"

namespace
{
    bool SaveAsset(UObject& Asset, const FString& Extension = TEXT(".uasset"))
    {
        UPackage* Package = Asset.GetOutermost();
        const FString Filename = FPackageName::LongPackageNameToFilename(Package->GetName(), Extension);
        FSavePackageArgs SaveArgs;
        SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
        return UPackage::SavePackage(Package, &Asset, *Filename, SaveArgs);
    }

    template<typename T, typename FConfigure>
    T* FindOrCreateInput(const TCHAR* Name, FConfigure Configure)
    {
        const FString PackageName = FString(TEXT("/Game/GravityBall/Input/")) + Name;
        const FString ObjectPath = PackageName + TEXT(".") + Name;
        if (FPaths::FileExists(FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension())))
        {
            return LoadObject<T>(nullptr, *ObjectPath);
        }

        T* Asset = NewObject<T>(CreatePackage(*PackageName), Name, RF_Public | RF_Standalone | RF_Transactional);
        Configure(*Asset);
        FAssetRegistryModule::AssetCreated(Asset);
        return SaveAsset(*Asset) ? Asset : nullptr;
    }

    template<typename T, typename FConfigure>
    UClass* FindOrCreateBlueprint(const TCHAR* Name, FConfigure Configure)
    {
        const FString PackageName = FString(TEXT("/Game/GravityBall/")) + Name;
        const FString ObjectPath = PackageName + TEXT(".") + Name;
        if (FPaths::FileExists(FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension())))
        {
            const UBlueprint* Existing = LoadObject<UBlueprint>(nullptr, *ObjectPath);
            return Existing ? Existing->GeneratedClass.Get() : nullptr;
        }

        UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(T::StaticClass(), CreatePackage(*PackageName), Name,
            BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass(), NAME_None);
        if (!Blueprint)
        {
            return nullptr;
        }
        FKismetEditorUtilities::CompileBlueprint(Blueprint);
        T* Defaults = Blueprint->GeneratedClass ? Cast<T>(Blueprint->GeneratedClass->GetDefaultObject()) : nullptr;
        if (!Defaults || Blueprint->Status == BS_Error)
        {
            return nullptr;
        }
        Configure(*Defaults);
        FAssetRegistryModule::AssetCreated(Blueprint);
        return SaveAsset(*Blueprint) ? Blueprint->GeneratedClass.Get() : nullptr;
    }

    UClass* ConfigureLabInput()
    {
        const auto FindOrCreateAction = [](const TCHAR* Name, EInputActionValueType Type)
        {
            return FindOrCreateInput<UInputAction>(Name, [Type](UInputAction& Action) { Action.ValueType = Type; });
        };

        UInputAction* Select = FindOrCreateAction(TEXT("IA_GravityBallSelect"), EInputActionValueType::Boolean);
        UInputAction* Zoom = FindOrCreateAction(TEXT("IA_GravityBallZoom"), EInputActionValueType::Axis1D);
        UInputAction* Orbit = FindOrCreateAction(TEXT("IA_GravityBallOrbitHeld"), EInputActionValueType::Boolean);
        UInputAction* Motion = FindOrCreateAction(TEXT("IA_GravityBallMouseMotion"), EInputActionValueType::Axis2D);
        UInputAction* Height = FindOrCreateAction(TEXT("IA_GravityBallHeightModifier"), EInputActionValueType::Boolean);
        if (!Select || !Zoom || !Orbit || !Motion || !Height)
        {
            return nullptr;
        }
        UInputMappingContext* Mapping = FindOrCreateInput<UInputMappingContext>(TEXT("IMC_GravityBallWorkspace"), [&](UInputMappingContext& Context)
        {
            Context.MapKey(Select, EKeys::LeftMouseButton);
            Context.MapKey(Zoom, EKeys::MouseWheelAxis);
            Context.MapKey(Orbit, EKeys::RightMouseButton);
            Context.MapKey(Motion, EKeys::Mouse2D);
            Context.MapKey(Height, EKeys::LeftShift);
            Context.MapKey(Height, EKeys::RightShift);
        });
        if (!Mapping)
        {
            return nullptr;
        }

        UClass* Controller = FindOrCreateBlueprint<AGravityBallPlayerController>(TEXT("BP_GravityBallPlayerController"),
            [&](AGravityBallPlayerController& Defaults)
            {
                Defaults.WorkspaceInput = Mapping;
                Defaults.Select = Select;
                Defaults.Zoom = Zoom;
                Defaults.OrbitHeld = Orbit;
                Defaults.MouseMotion = Motion;
                Defaults.HeightModifier = Height;
            });
        if (!Controller || !Controller->IsChildOf(AGravityBallPlayerController::StaticClass()))
        {
            return nullptr;
        }
        return FindOrCreateBlueprint<AGravityBallGameMode>(TEXT("BP_GravityBallGameMode"),
            [Controller](AGravityBallGameMode& Defaults) { Defaults.PlayerControllerClass = Controller; });
    }
}

int32 UBuildGravityBallLabCommandlet::Main(const FString& Params)
{
    UClass* LabMode = ConfigureLabInput();
    if (!LabMode || !LabMode->IsChildOf(AGravityBallGameMode::StaticClass()))
    {
        UE_LOG(LogTemp, Error, TEXT("Could not create the gravity ball Blueprint and input assets."));
        return 1;
    }

    const FString PackageName = TEXT("/Game/GravityBall/GravityBallLab");
    const FString Filename = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetMapPackageExtension());
    if (FPaths::FileExists(Filename))
    {
        UPackage* Package = LoadPackage(nullptr, *PackageName, LOAD_None);
        UWorld* World = Package ? UWorld::FindWorldInPackage(Package) : nullptr;
        if (!World)
        {
            return 1;
        }
        AWorldSettings* Settings = World->GetWorldSettings();
        if (Settings->DefaultGameMode == LabMode)
        {
            return 0;
        }
        if (Settings->DefaultGameMode != AGravityBallGameMode::StaticClass())
        {
            UE_LOG(LogTemp, Error, TEXT("GravityBallLab already uses a different GameMode."));
            return 1;
        }
        Settings->DefaultGameMode = LabMode;
        return SaveAsset(*World, FPackageName::GetMapPackageExtension()) ? 0 : 1;
    }

    UPackage* Package = CreatePackage(*PackageName);
    Package->SetPackageFlags(PKG_ContainsMap);
    UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false, TEXT("GravityBallLab"), Package);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    World->SetFlags(RF_Public | RF_Standalone);
    World->GetWorldSettings()->DefaultGameMode = LabMode;

    ADirectionalLight* Key = World->SpawnActor<ADirectionalLight>(FVector::ZeroVector, FRotator(-40.0, -125.0, 0.0));
    ADirectionalLight* Fill = World->SpawnActor<ADirectionalLight>(FVector::ZeroVector, FRotator(-25.0, 65.0, 0.0));
    if (!Key || !Fill)
    {
        return 1;
    }
    Key->GetLightComponent()->SetMobility(EComponentMobility::Movable);
    Key->GetLightComponent()->SetIntensity(4.0f);
    Fill->GetLightComponent()->SetMobility(EComponentMobility::Movable);
    Fill->GetLightComponent()->SetIntensity(1.0f);
    Fill->GetLightComponent()->SetLightColor(FLinearColor(0.65f, 0.78f, 1.0f));

    return SaveAsset(*World, FPackageName::GetMapPackageExtension()) ? 0 : 1;
}
