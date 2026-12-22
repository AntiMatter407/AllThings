#pragma once

#include "Components/ActorComponent.h"
#include "GravityBallConstruction.generated.h"

class UStaticMesh;
class AStaticMeshActor;

USTRUCT()
struct FGravityBallDesign
{
    GENERATED_BODY()

    FGuid Id = FGuid::NewGuid();
    FVector Position = FVector::ZeroVector;
    double Radius = 0.5;
    double Mass = 1.0;
    FVector Velocity = FVector::ZeroVector;
};

UCLASS()
class ALLTHINGS_API UGravityBallConstruction : public UActorComponent
{
    GENERATED_BODY()

public:
    UGravityBallConstruction();
    const TArray<FGravityBallDesign>& GetDesign() const { return Design; }
    const TArray<FGravityBallDesign>& GetSubmittedDesign() const { return SubmittedDesign; }
    const FText& GetValidationMessage() const { return ValidationMessage; }
    bool CanEditDesign() const { return !bDesignLocked; }
    FGuid AddBall();
    bool RemoveBall(FGuid Id);
    bool EditBall(const FGravityBallDesign& Ball);
    FGuid FindBallByActor(const AActor* Actor) const;

    bool Submit();
    void OpenDesign();

private:
    void UpdatePreview(const FGravityBallDesign& Ball);

    UPROPERTY()
    TObjectPtr<UStaticMesh> SphereMesh;

    UPROPERTY()
    TMap<FGuid, TObjectPtr<AStaticMeshActor>> Previews;

    TArray<FGravityBallDesign> Design;
    TArray<FGravityBallDesign> SubmittedDesign;
    FText ValidationMessage;
    bool bDesignLocked = true;
};
