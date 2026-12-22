#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class UTimelineTemplate;

namespace BlueprintScript
{
    BLUEPRINTSCRIPTEDITOR_API TSharedPtr<FJsonObject> DescribeTimeline(const UTimelineTemplate& Timeline);
    BLUEPRINTSCRIPTEDITOR_API bool ReadTimeline(const FJsonObject& Source, UTimelineTemplate& Timeline);
    BLUEPRINTSCRIPTEDITOR_API void CopyTimelineSettings(UTimelineTemplate& To, const UTimelineTemplate& From);
}
