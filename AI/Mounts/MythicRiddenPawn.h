#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "Mass/EntityHandle.h"
#include "World/Entity/MythicEntityPresentationTypes.h"
#include "MythicRiddenPawn.generated.h"

class AMythicCharacter_Player;
class UMythicNpcKindDefinition;
struct FStreamableHandle;

USTRUCT()
struct FMythicOccupiedSeat {
    GENERATED_BODY()

    UPROPERTY() TObjectPtr<AMythicCharacter_Player> Rider;
    UPROPERTY() TObjectPtr<const UMythicNpcKindDefinition> Kind;
    UPROPERTY() FMythicEntityPresentationInstance Instance;
    UPROPERTY() float Speed = 0.f;
    UPROPERTY() FVector_NetQuantize100 Landing = FVector::ZeroVector;
    UPROPERTY() bool bReleased = false;
};

// Only Character Movement and its prediction move to the pawn. The animal keeps its Mass identity and combat target.
UCLASS(NotBlueprintable)
class MYTHIC_API AMythicRiddenPawn final : public ACharacter {
    GENERATED_BODY()

public:
    AMythicRiddenPawn();
    static bool CanRide(const AMythicCharacter_Player& Rider, FText* Reason = nullptr);
    const FMythicOccupiedSeat& GetOccupant() const { return Seat; }
    FTransform GroundPose() const;
    bool Enter(FMassEntityHandle Entity, const FMythicOccupiedSeat& Occupied);
    void ApplySpeed(float TopSpeed);
    void ReleaseRider();

    UFUNCTION(Server, Reliable)
    void ServerDismount();

    virtual void PawnClientRestart() override;
    virtual void CalcCamera(float DeltaTime, FMinimalViewInfo& OutResult) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;

private:
    UPROPERTY(ReplicatedUsing=OnRep_Seat)
    FMythicOccupiedSeat Seat;

    UFUNCTION()
    void OnRep_Seat(const FMythicOccupiedSeat& Previous);

    UFUNCTION()
    void UpdateGait(float DeltaSeconds, FVector OldLocation, FVector OldVelocity);

    void StartAnimation();
    void ClearSeat();
    void OnRiderFell(AActor* Rider);
    void Leave(bool bForced);

    UPROPERTY(Transient)
    TSubclassOf<UAnimInstance> Walking;
    TSharedPtr<FStreamableHandle> Motion;
    FMassEntityHandle Animal;
    bool bLeaving = false;
};
