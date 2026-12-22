#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "ScriptNetworkProbe.generated.h"

UCLASS(Blueprintable)
class ALLTHINGS_API AScriptNetworkProbe : public AActor
{
    GENERATED_BODY()

public:
    AScriptNetworkProbe();

    virtual void BeginPlay() override;
    virtual void OnRep_Owner() override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    UPROPERTY(ReplicatedUsing=OnRep_Score, BlueprintReadWrite, Category="Probe")
    int32 Score = 0;

    UPROPERTY(BlueprintReadWrite, Category="Probe")
    int32 ScriptValue = 0;

    UFUNCTION(BlueprintPure, Category="Probe")
    int32 DoubleValue(int32 Value) const { return Value * 2; }

    UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category="Probe")
    int32 Calculate(int32 Value) const;
    virtual int32 Calculate_Implementation(int32 Value) const;

    UFUNCTION(BlueprintImplementableEvent, Category="Probe")
    void RequestScore(int32 Value);

    UFUNCTION(BlueprintImplementableEvent, Category="Probe")
    void ScoreChanged(int32 Value);

    UFUNCTION(Server, Reliable, BlueprintCallable, Category="Probe")
    void ServerSubmit(int32 Value);

    UFUNCTION(Client, Reliable)
    void ClientConfirm(int32 Value);

    UFUNCTION(NetMulticast, Reliable)
    void MulticastResult(int32 Value);

    int32 Requests = 0;
    int32 Confirmed = 0;
    int32 Broadcast = 0;
    int32 Notifications = 0;

private:
    bool bRequested = false;
    void TryRequestScore();

    UFUNCTION()
    void OnRep_Score();
};
