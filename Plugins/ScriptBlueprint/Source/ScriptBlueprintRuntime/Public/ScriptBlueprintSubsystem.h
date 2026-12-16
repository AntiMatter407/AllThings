#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "ScriptBlueprintSubsystem.generated.h"

class FScriptBlueprintSession;

UCLASS()
class SCRIPTBLUEPRINTRUNTIME_API UScriptBlueprintSubsystem final : public UGameInstanceSubsystem
{
    GENERATED_BODY()

public:
    // P1 supports one existing Blueprint class per game instance.
    bool Bind(UClass* Class, const FString& EntryFile, const TArray<FName>& Methods);
    virtual void Deinitialize() override;

private:
    TSharedPtr<FScriptBlueprintSession> Session;
};

