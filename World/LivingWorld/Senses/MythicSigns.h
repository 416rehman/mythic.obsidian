#pragma once

#include "Interaction/WorldActions/MythicWorldActionProvider.h"
#include "Mass/EntityHandle.h"
#include "MythicSigns.generated.h"

class UMythicLivingWorldSubsystem;
struct FMassEntityManager;
struct FMythicSignRule;

/** A noise that nobody has reacted to yet. */
struct FMythicNoise {
    FMythicEntityId Maker;
    FGameplayTag What;
    FVector Place = FVector::ZeroVector;
    /** How far ordinary ears hear it in still air, in centimeters. */
    float Reach = 0.f;
    float Urgency = 0.f;
    /** True when friends of the maker listen too. */
    bool bFromFriends = false;
};

/** Something that people noticed without knowing what it was. */
struct FMythicSign {
    FMythicEntityId Maker;
    FGameplayTag What;
    /** Where it was noticed last. */
    FVector Spot = FVector::ZeroVector;
    float Urgency = 0.f;
    bool bFromFriends = false;
    bool bForMany = false;
    /** World time in seconds. */
    double EndsAt = 0.;
    /** Everybody who wonders about it. */
    TArray<FMythicEntityId, TInlineAllocator<4>> Listeners;
};

/**
 * Noises, half seen figures and opponents who got away. Whoever notices one stops, looks there, and can then go and see for
 * themselves, like with anything else that can be done in the world. The game thread owns this, and nothing in it is saved.
 */
UCLASS()
class MYTHIC_API UMythicSigns final : public UObject, public IMythicWorldActionProvider {
    GENERATED_BODY()

public:
    void Initialize(UMythicLivingWorldSubsystem& InLiving);
    void Reset();

    /** NPCs in earshot react when they look around the next time. What needs a row in the Senses of Mythic Knowledge. */
    void MakeNoise(const FMythicEntityId& Maker, FGameplayTag What, const FVector& Place);
    /** The same for a player where they stand. Nothing hears it outside a living world. */
    static void MakeNoiseAt(const AActor& Maker, FGameplayTag What);
    /** Hands over everything that was made since the last call. */
    TArray<FMythicNoise> TakeNoises();

    /** Lets an NPC turn to Spot and wonder about it, unless it is busy or knows Maker's noises by now. */
    void Notice(const FMassEntityManager& Manager, FMassEntityHandle Entity, const FMythicEntityId& Id, const FMythicEntityId& Maker,
        FGameplayTag What, const FVector& Spot);
    /** Ends the wondering of Id about one sign. For Seconds, nothing that its maker does makes them look again. */
    void Settle(const FMythicEntityId& Id, const FMythicEntityId& Sign, double Seconds);

    const FMythicSign* Find(const FMythicEntityId& Sign) const { return Signs.Find(Sign); }
    /** Everything that Id wonders about. */
    void VisitFor(const FMythicEntityId& Id, TFunctionRef<void(const FMythicEntityId& Sign, const FMythicSign& Row)> Visit) const;

private:
    virtual void GatherActions(const FMythicParticipant& User, const FMythicEntityId& Subject,
        TArray<FMythicWorldActionOffer>& Offers) const override;
    virtual bool Perform(FMythicParticipant& User, const FMythicEntityId& Subject, const FMythicWorldActionOffer& Offer,
        FGameplayTag& Failure) override;

    FMythicSign& Renew(const FMythicEntityId& Maker, FGameplayTag What, const FMythicSignRule& Rule, const FVector& Spot, double Now);
    void Fade(double Now);

    UPROPERTY(Transient)
    TObjectPtr<UMythicLivingWorldSubsystem> Living;

    UPROPERTY(Transient)
    TObjectPtr<UMythicContextActionDefinition> LookAction;

    using FSource = TPair<FMythicEntityId, FGameplayTag>;

    TArray<FMythicNoise> Noises;
    /** When each kind of noise of each maker can be heard again, in world seconds. */
    TMap<FSource, double> QuietUntil;
    TMap<FMythicEntityId, FMythicSign> Signs;
    TMap<FSource, FMythicEntityId> BySource;
    /** Listener and maker, with the world time until which the listener pays no attention. */
    TMap<TPair<FMythicEntityId, FMythicEntityId>, double> Ignored;
    double LastTime = 0.;
};
