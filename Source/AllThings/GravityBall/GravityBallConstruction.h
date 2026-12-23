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

    bool operator==(const FGravityBallDesign& Other) const = default;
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
    UStaticMesh* GetSphereMesh() const { return SphereMesh; }
    void SetPreviewsVisible(bool bVisible);
    FGuid AddBall();
    bool RemoveBall(FGuid Id);
    bool EditBall(const FGravityBallDesign& Ball);
    void RestoreDesign(const TArray<FGravityBallDesign>& Snapshot);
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
