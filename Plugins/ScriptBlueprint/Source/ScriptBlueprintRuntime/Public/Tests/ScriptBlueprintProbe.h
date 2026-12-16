#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "ScriptBlueprintProbe.generated.h"

UINTERFACE(BlueprintType)
class SCRIPTBLUEPRINTRUNTIME_API UScriptBlueprintProbe : public UInterface
{
    GENERATED_BODY()
};

class SCRIPTBLUEPRINTRUNTIME_API IScriptBlueprintProbe
{
    GENERATED_BODY()

public:
    UFUNCTION(BlueprintImplementableEvent, BlueprintCallable, Category="ScriptBlueprint|Probe")
    int32 ProbeInteract(int32 Delta);
};

#if WITH_DEV_AUTOMATION_TESTS
namespace ScriptBlueprintProbe
{
    inline constexpr TCHAR Asset[] = TEXT("/Game/ScriptBlueprintTests/BP_P1");
    SCRIPTBLUEPRINTRUNTIME_API bool Run(UWorld* World, FAutomationTestBase& Test);
    SCRIPTBLUEPRINTRUNTIME_API bool VerifyReleased(FAutomationTestBase& Test);
}
#endif
