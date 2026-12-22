#include "BlueprintScriptClass.h"
#include "Components/ActorComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "GameFramework/Actor.h"

bool BlueprintScript::IsSupportedBlueprintClass(const UClass* Class)
{
    for (const UClass* Type = Class; Type; Type = Type->GetSuperClass())
    {
        if (Type->HasAnyClassFlags(CLASS_Native))
        {
            if (Type != UObject::StaticClass() && !Type->IsChildOf(AActor::StaticClass()) &&
                !Type->IsChildOf(UActorComponent::StaticClass()))
                return false;

#if WITH_EDITORONLY_DATA
            static const FName PolicyKey(TEXT("BlueprintScript"));
            // Look at each native class's own metadata, starting with the nearest one.
            for (const UClass* Native = Type; Native; Native = Native->GetSuperClass())
            {
                const FString* Policy = Native->FindMetaData(PolicyKey);
                if (!Policy) continue;
                if (*Policy == TEXT("Enabled")) return true;
                if (*Policy == TEXT("Disabled")) return false;
                UE_LOG(LogTemp, Warning, TEXT("BlueprintScript: invalid class metadata '%s' on %s. Use Enabled or Disabled."),
                    **Policy, *Native->GetPathName());
                return false;
            }
#endif
            return true;
        }

        if (Type->GetClass() != UBlueprintGeneratedClass::StaticClass() ||
            Type->HasAnyClassFlags(CLASS_Interface))
            return false;
#if WITH_EDITORONLY_DATA
        if (const auto* Source = Cast<UBlueprint>(Type->ClassGeneratedBy))
            if (Source->GetClass() != UBlueprint::StaticClass() || Source->BlueprintType != BPTYPE_Normal)
                return false;
#endif
    }
    return false;
}
