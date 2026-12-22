#include "ScriptNetworkProbe.h"
#include "Net/UnrealNetwork.h"

AScriptNetworkProbe::AScriptNetworkProbe()
{
    bReplicates = true;
    bAlwaysRelevant = true;
}

void AScriptNetworkProbe::BeginPlay()
{
    Super::BeginPlay();
    TryRequestScore();
}

void AScriptNetworkProbe::OnRep_Owner()
{
    Super::OnRep_Owner();
    if (HasActorBegunPlay()) TryRequestScore();
}

void AScriptNetworkProbe::TryRequestScore()
{
    // A remote player must submit from its own replica. Unowned level actors run on authority.
    if (bRequested || (GetOwner() ? !HasLocalNetOwner() : !HasAuthority())) return;
    bRequested = true;
    UE_LOG(LogTemp, Display, TEXT("Probe RequestScore(50) authority=%d owner=%s"), HasAuthority(), *GetNameSafe(GetOwner()));
    RequestScore(50);
}

void AScriptNetworkProbe::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AScriptNetworkProbe, Score);
}

int32 AScriptNetworkProbe::Calculate_Implementation(int32 Value) const
{
    return DoubleValue(Value);
}

void AScriptNetworkProbe::OnRep_Score()
{
    ++Notifications;
    ScoreChanged(Score);
}

void AScriptNetworkProbe::ServerSubmit_Implementation(int32 Value)
{
    UE_LOG(LogTemp, Display, TEXT("Probe ServerSubmit_Implementation(%d) authority=%d"), Value, HasAuthority());
    if (Value < 1 || Value > 100 || Requests) return;
    ++Requests;
    Score = Calculate(Value);
    ScoreChanged(Score);
    ClientConfirm(Score);
    MulticastResult(Score);
    ForceNetUpdate();
}

void AScriptNetworkProbe::ClientConfirm_Implementation(int32 Value)
{
    Confirmed = Value;
}

void AScriptNetworkProbe::MulticastResult_Implementation(int32 Value)
{
    Broadcast = Value;
}
