#pragma once

#include "Components/SceneComponent.h"
#include "ScriptNestedComponent.generated.h"

UCLASS(DefaultToInstanced, EditInlineNew)
class UScriptNestedComponentData : public UObject
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, Category="Test")
    int32 Threshold = 2;

    UPROPERTY(EditAnywhere, Instanced, Category="Test")
    TObjectPtr<UScriptNestedComponentData> Child;

    UPROPERTY(EditAnywhere, Category="Test")
    TObjectPtr<UObject> Link;
};

UCLASS()
class UScriptNestedDerivedData : public UScriptNestedComponentData
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, Category="Test")
    int32 Extra = 3;
};

UCLASS(meta=(BlueprintSpawnableComponent))
class UScriptNestedComponent : public USceneComponent
{
    GENERATED_BODY()
public:
    UScriptNestedComponent()
    {
        Settings = CreateDefaultSubobject<UScriptNestedComponentData>(TEXT("Settings"));
    }

    UPROPERTY(EditAnywhere, Instanced, Category="Test")
    TObjectPtr<UScriptNestedComponentData> Settings;

    UPROPERTY(EditAnywhere, Instanced, Category="Test")
    TObjectPtr<UScriptNestedComponentData> DynamicData;
};
