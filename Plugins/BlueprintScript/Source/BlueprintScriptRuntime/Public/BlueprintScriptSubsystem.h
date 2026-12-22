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
    // Editor resolver uses the same root and suffix as Blueprint import/export.
    DECLARE_DELEGATE_RetVal_OneParam(FString, FResolveManifest, const FString&);
    static FResolveManifest& EditorResolver();
    void BindActorClass(UClass* Class);

    bool Bind(UClass* Class, const FString& EntryFile, const TArray<FName>& Methods);
    // Pass the compiler's .bindings.json for a Blueprint generated class.
    bool BindCompiled(UClass* Class, const FString& Manifest);
    virtual void Deinitialize() override;

private:
    TMap<TWeakObjectPtr<UClass>, TSharedPtr<FBlueprintScriptSession>> Sessions;
    TSet<TWeakObjectPtr<UClass>> CheckedClasses;
    bool InstallCompiled(UClass* Class, const FString& Manifest, bool bAutomatic);
};

