#include "GravityBallConstruction.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "UObject/ConstructorHelpers.h"

#define LOCTEXT_NAMESPACE "GravityBall"

UGravityBallConstruction::UGravityBallConstruction()
{
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    SphereMesh = Sphere.Object;
}

FGuid UGravityBallConstruction::AddBall()
{
    if (!CanEditDesign())
    {
        return FGuid();
    }

    FGravityBallDesign Ball;
    double RightEdge = -2.0;
    for (const FGravityBallDesign& Existing : Design)
    {
        RightEdge = FMath::Max(RightEdge, Existing.Position.X + Existing.Radius);
    }
    Ball.Position = FVector(RightEdge + Ball.Radius + 1.0, 0.0, 0.0);
    Design.Add(Ball);
    UpdatePreview(Ball);
    ValidationMessage = FText::GetEmpty();
    return Ball.Id;
}

bool UGravityBallConstruction::RemoveBall(FGuid Id)
{
    if (!CanEditDesign() || Design.RemoveAll([Id](const FGravityBallDesign& Ball) { return Ball.Id == Id; }) == 0)
    {
        return false;
    }
    TObjectPtr<AStaticMeshActor> Preview;
    if (Previews.RemoveAndCopyValue(Id, Preview) && IsValid(Preview))
    {
        Preview->Destroy();
    }
    ValidationMessage = FText::GetEmpty();
    return true;
}

bool UGravityBallConstruction::EditBall(const FGravityBallDesign& Ball)
{
    if (!CanEditDesign())
    {
        return false;
    }
    FGravityBallDesign* Existing = Design.FindByPredicate([&Ball](const FGravityBallDesign& Item) { return Item.Id == Ball.Id; });
    if (!Existing || Ball.Position.ContainsNaN() || Ball.Velocity.ContainsNaN()
        || !FMath::IsFinite(Ball.Radius) || !FMath::IsFinite(Ball.Mass) || Ball.Radius <= 0.0 || Ball.Mass <= 0.0)
    {
        ValidationMessage = LOCTEXT("InvalidParameters", "位置和速度必须为有限数值，半径和质量必须大于零。");
        return false;
    }

    *Existing = Ball;
    UpdatePreview(Ball);
    ValidationMessage = FText::GetEmpty();
    return true;
}

void UGravityBallConstruction::RestoreDesign(const TArray<FGravityBallDesign>& Snapshot)
{
    check(CanEditDesign());
    for (auto It = Previews.CreateIterator(); It; ++It)
    {
        if (!Snapshot.ContainsByPredicate([Id = It.Key()](const FGravityBallDesign& Ball) { return Ball.Id == Id; }))
        {
            if (IsValid(It.Value()))
            {
                It.Value()->Destroy();
            }
            It.RemoveCurrent();
        }
    }
    Design = Snapshot;
    for (const FGravityBallDesign& Ball : Design)
    {
        UpdatePreview(Ball);
    }
    ValidationMessage = FText::GetEmpty();
}

FGuid UGravityBallConstruction::FindBallByActor(const AActor* Actor) const
{
    for (const auto& Pair : Previews)
    {
        if (Pair.Value == Actor)
        {
            return Pair.Key;
        }
    }
    return FGuid();
}

bool UGravityBallConstruction::Submit()
{
    if (!CanEditDesign())
    {
        return false;
    }
    if (Design.Num() < 2)
    {
        ValidationMessage = LOCTEXT("TooFewBalls", "至少放置两个引力球。");
        return false;
    }
    for (int32 A = 0; A < Design.Num(); ++A)
    {
        for (int32 B = A + 1; B < Design.Num(); ++B)
        {
            if (FVector::Distance(Design[A].Position, Design[B].Position) < Design[A].Radius + Design[B].Radius)
            {
                ValidationMessage = FText::Format(LOCTEXT("Overlap", "球体 {0} 和 {1} 重叠，请调整位置或半径。"), A + 1, B + 1);
                return false;
            }
        }
    }

    SubmittedDesign = Design;
    ValidationMessage = FText::GetEmpty();
    bDesignLocked = true;
    return true;
}

void UGravityBallConstruction::OpenDesign()
{
    bDesignLocked = false;
    ValidationMessage = FText::GetEmpty();
    if (!SubmittedDesign.IsEmpty())
    {
        Design = SubmittedDesign;
        for (const FGravityBallDesign& Ball : Design)
        {
            UpdatePreview(Ball);
        }
        return;
    }

    AddBall();
    AddBall();
}

void UGravityBallConstruction::SetPreviewsVisible(bool bVisible)
{
    for (const auto& Pair : Previews)
    {
        if (IsValid(Pair.Value))
        {
            Pair.Value->SetActorHiddenInGame(!bVisible);
            Pair.Value->SetActorEnableCollision(bVisible);
        }
    }
}

void UGravityBallConstruction::UpdatePreview(const FGravityBallDesign& Ball)
{
    TObjectPtr<AStaticMeshActor>& Preview = Previews.FindOrAdd(Ball.Id);
    if (!IsValid(Preview))
    {
        Preview = GetWorld()->SpawnActor<AStaticMeshActor>();
        if (!Preview)
        {
            return;
        }
        UStaticMeshComponent* Mesh = Preview->GetStaticMeshComponent();
        Mesh->SetMobility(EComponentMobility::Movable);
        Mesh->SetStaticMesh(SphereMesh);
        Mesh->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Mesh->SetCollisionResponseToAllChannels(ECR_Ignore);
        Mesh->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    }
    // The engine sphere has a radius of 50 cm. Design values are in SI units.
    Preview->SetActorLocation(Ball.Position * 100.0);
    Preview->SetActorScale3D(FVector(Ball.Radius * 2.0));
}

#undef LOCTEXT_NAMESPACE
