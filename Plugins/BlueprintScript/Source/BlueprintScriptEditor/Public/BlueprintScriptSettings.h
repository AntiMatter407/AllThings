#pragma once

#include "Engine/DeveloperSettings.h"
#include "UObject/NoExportTypes.h"
#include "BlueprintScriptSettings.generated.h"

UCLASS(Config=Engine, DefaultConfig, meta=(DisplayName="BlueprintScript"))
class BLUEPRINTSCRIPTEDITOR_API UBlueprintScriptSettings final : public UDeveloperSettings
{
    GENERATED_BODY()

public:
    UBlueprintScriptSettings()
    {
        CategoryName = TEXT("Plugins");
        ScriptRoot.Path = TEXT("Scripts");
    }

    /** Generate a script for new Blueprints. Copies follow their source asset. */
    UPROPERTY(Config, EditAnywhere, Category="Scripts")
    bool bAutoCreateScripts = true;

    /** Project-relative search root. Changing it redirects all lookups without moving any files. */
    UPROPERTY(Config, EditAnywhere, Category="Scripts")
    FDirectoryPath ScriptRoot;

    /** Filename suffix without the separator. BP_Pawn becomes BP_Pawn_Script.ts. */
    UPROPERTY(Config, EditAnywhere, Category="Scripts")
    FString ScriptSuffix = TEXT("Script");

    virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
};
