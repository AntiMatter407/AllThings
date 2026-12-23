#pragma once

#include "CoreMinimal.h"

class UAnimBlueprint;
class UAnimationGraph;
class UBlueprint;
class UPackage;
class USkeleton;

namespace BlueprintScript
{
    BLUEPRINTSCRIPTEDITOR_API bool IsSupportedAnimationBlueprint(const UBlueprint& Blueprint);
    BLUEPRINTSCRIPTEDITOR_API UAnimationGraph* FindMainAnimationGraph(const UAnimBlueprint& Blueprint);

    BLUEPRINTSCRIPTEDITOR_API UAnimBlueprint* BuildAnimationFromScript(const FString& Source, FText& Problem);
    BLUEPRINTSCRIPTEDITOR_API UAnimBlueprint* BuildAnimationFromScript(const FString& Source, FText& Problem,
        UPackage& Package, FName Name);
    BLUEPRINTSCRIPTEDITOR_API bool ExportAnimationSource(const UAnimBlueprint& Blueprint, const FString& Name,
        FString& Source, FText& Problem);

    // Build and compile a scratch asset. Publication belongs to the conversion caller.
    BLUEPRINTSCRIPTEDITOR_API UAnimBlueprint* CreateScratchAnimationBlueprint(USkeleton& Skeleton, FText& Problem);
    BLUEPRINTSCRIPTEDITOR_API bool CompileAnimationBlueprint(UAnimBlueprint& Blueprint, FText& Problem);
}
