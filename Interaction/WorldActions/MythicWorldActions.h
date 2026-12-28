#pragma once

#include "Interaction/WorldActions/MythicWorldActionProvider.h"
#include "MythicWorldActions.generated.h"

class UMythicLivingWorldSubsystem;

/**
 * The only way to use something in the world. Input and Decision both ask it with two identities and an action, so
 * players and NPCs get the same offers, costs, results and refusals.
 */
UCLASS()
class MYTHIC_API UMythicWorldActions final : public UObject {
    GENERATED_BODY()

public:
    void Initialize(UMythicLivingWorldSubsystem& InLiving);

    /** Everything that User could do with Subject once there, with the reason for each thing that is refused. */
    void Gather(const FMythicEntityId& User, const FMythicEntityId& Subject, TArray<FMythicWorldActionOffer>& Offers) const;
    void Gather(const FMythicParticipant& User, const FMythicEntityId& Subject, TArray<FMythicWorldActionOffer>& Offers) const;
    /** Everything that User could choose between with an action on Subject. */
    void GatherChoices(const FMythicParticipant& User, const FMythicEntityId& Subject, TArray<FMythicWorldActionOffer>& Offers) const;
    /** Both in one go, for somebody who compares everything around them. */
    void GatherAll(const FMythicParticipant& User, const FMythicEntityId& Subject, TArray<FMythicWorldActionOffer>& Offers) const;

    /**
     * Checks the action again and carries it out once. A claim on the subject ends whether or not it works, unless the action
     * takes a place or needs another go.
     */
    bool Perform(const FMythicEntityId& User, const FMythicEntityId& Subject, FGameplayTag Action, uint32 Revision,
        FGameplayTag& Failure, const FMythicActionChoice& Choice = {});

    /** Keeps others from setting out for the same place. False when every place is taken. A user holds one claim at a time. */
    bool Claim(const FMythicEntityId& User, const FMythicEntityId& Subject, bool bForMany = false);
    /** Where the user's claim leads to, or nothing without a claim. */
    TOptional<FVector> FindClaimedPlace(const FMythicEntityId& User) const;
    const FMythicEntityId* FindClaim(const FMythicEntityId& User) const { return SubjectByUser.Find(User); }
    void Release(const FMythicEntityId& User);
    /** True while User is at a place that it uses. */
    bool IsUsing(const FMythicEntityId& User, const FMythicEntityId& Subject) const;

    /** True when nobody else can set out for the subject. */
    bool IsTaken(const FMythicEntityId& Subject, const FMythicEntityId& User) const { return IsFull(Subject, User, false); }
    int32 CountClaims() const { return SubjectByUser.Num(); }
    /** Ends every claim to something that is gone. */
    void ForgetSubject(const FMythicEntityId& Subject);

    /** Lets whatever stands for the subject tell By what there is to see. */
    void NoteSeen(const FMythicParticipant& By, const FMythicEntityId& Subject) const;

private:
    struct FClaim {
        FMythicEntityId User;
        int32 Place = 0;
        /** How far a user who is there can move before the place is free again, in centimeters. Zero while still on the way. */
        float Reach = 0.f;
        /** True when it leaves room for everybody else. */
        bool bForMany = false;
    };
    using FClaims = TArray<FClaim, TInlineAllocator<1>>;

    void VisitProviders(const FMythicEntityId& Subject, TFunctionRef<void(IMythicWorldActionProvider&)> Visit) const;
    void CheckPlaces(const FMythicParticipant& User, const FMythicEntityId& Subject, TArrayView<FMythicWorldActionOffer> Offers) const;
    TArray<FVector> FindPlaces(const FMythicEntityId& Subject) const;
    TOptional<FVector> FindLocation(const FMythicEntityId& Subject) const;
    /** True for a user who died, left the world or walked away. */
    bool HasLeft(const FMythicEntityId& Subject, const FClaim& Claim) const;
    bool IsFull(const FMythicEntityId& Subject, const FMythicEntityId& User, bool bOnlyInUse) const;
    FClaim& AddClaim(const FMythicEntityId& User, const FMythicEntityId& Subject);
    void Occupy(const FMythicEntityId& User, const FMythicEntityId& Subject, float Reach);

    UPROPERTY(Transient)
    TObjectPtr<UMythicLivingWorldSubsystem> Living;

    /** By subject. Claims are not saved, because whoever held one decides again after a load. */
    TMap<FMythicEntityId, FClaims> Claims;
    TMap<FMythicEntityId, FMythicEntityId> SubjectByUser;
};
