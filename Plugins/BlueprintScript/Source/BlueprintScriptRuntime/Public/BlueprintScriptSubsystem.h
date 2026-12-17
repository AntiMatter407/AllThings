#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "BlueprintScriptSubsystem.generated.h"

class FBlueprintScriptSession;

UCLASS()
class BLUEPRINTSCRIPTRUNTIME_API UBlueprintScriptSubsystem final : public UGameInstanceSubsystem
{
    GENERATED_BODY()

public:
    // P1 supports one existing Blueprint class per game instance.
    bool Bind(UClass* Class, const FString& EntryFile, const TArray<FName>& Methods);
    virtual void Deinitialize() override;

private:
    TSharedPtr<FBlueprintScriptSession> Session;
};

