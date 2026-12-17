#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "BlueprintScriptProbe.generated.h"

UINTERFACE(BlueprintType)
class BLUEPRINTSCRIPTRUNTIME_API UBlueprintScriptProbe : public UInterface
{
    GENERATED_BODY()
};

class BLUEPRINTSCRIPTRUNTIME_API IBlueprintScriptProbe
{
    GENERATED_BODY()

public:
    UFUNCTION(BlueprintImplementableEvent, BlueprintCallable, Category="BlueprintScript|Probe")
    int32 ProbeInteract(int32 Delta);
};

#if WITH_DEV_AUTOMATION_TESTS
namespace BlueprintScriptProbe
{
    inline constexpr TCHAR Asset[] = TEXT("/Game/BlueprintScriptTests/BP_P1");
    BLUEPRINTSCRIPTRUNTIME_API bool Run(UWorld* World, FAutomationTestBase& Test);
    BLUEPRINTSCRIPTRUNTIME_API bool VerifyReleased(FAutomationTestBase& Test);
}
#endif
