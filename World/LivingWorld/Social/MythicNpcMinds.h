#pragma once

#include "Containers/RingBuffer.h"
#include "CoreMinimal.h"
#include "World/LivingWorld/Social/MythicNpcMind.h"
#include "MythicNpcMinds.generated.h"

class UMythicLivingWorldSubsystem;
struct FMythicVerdict;

/**
 * What each person remembers and feels. It belongs to the permanent person, so it holds while they are far away, travel with
 * a player or sleep through a restart of the server. Somebody with nothing on their mind has no row.
 * Only the game thread changes it. Other threads may read it while the game thread waits.
 */
UCLASS()
class MYTHIC_API UMythicNpcMinds : public UObject {
    GENERATED_BODY()

public:
    static constexpr int32 SaveVersion = 3;
    using FCheckpoint = TArray<TPair<FMythicEntityId, FMythicMind>>;

    void Initialize(UMythicLivingWorldSubsystem& InLiving) { Living = &InLiving; }

    const FMythicMind* Find(const FMythicEntityId& Id) const { return Minds.Find(Id); }
    int32 Num() const { return Minds.Num(); }

    /** How strong each feeling still is at Now. */
    FMythicFeelings ReadFeelings(const FMythicEntityId& Id, double Now) const;
    void Feel(const FMythicEntityId& Id, const FMythicFeelings& Added, double Now);
    /** Lets go of part of one feeling, such as grief at a grave. */
    void Relieve(const FMythicEntityId& Id, EMythicPressureChannel Feeling, float Kept, double Now);
    /** How dear somebody dead was to Id, from zero to one. Zero for a stranger and for the living. */
    float FindLoss(const FMythicEntityId& Id, const FMythicEntityId& Dead, double Now) const;
    /** True when anybody likes Id. */
    bool IsDear(const FMythicEntityId& Id, double Now) const;

    /** Takes in something that Id saw or was told. Whoever hurt somebody that Id cares about becomes a rival. */
    void Learn(const FMythicEntityId& Id, FMythicBelief Fact, double Now);
    /** False when Fact would tell Id something new. A fact without a subject and a record tells nobody anything. */
    bool Knows(const FMythicEntityId& Id, const FMythicBelief& Fact) const;

    /** What Id remembers of the act that Case is about. Null when they do not know who did it. */
    const FMythicBelief* FindFact(const FMythicEntityId& Id, const FMythicVerdict& Case) const;
    /** Id took Coins to keep to themself what Case is about. */
    void Promise(const FMythicEntityId& Id, const FMythicVerdict& Case, int32 Coins);

    /** Replaces what Id remembered of the same subject, unless that is more recent. */
    void RememberPlace(const FMythicEntityId& Id, const FMythicKnownPlace& Place);
    void ForgetPlace(const FMythicEntityId& Id, const FMythicEntityId& Subject);

    /** Teller passes on what Listener does not know yet, except what they would rather nobody heard. Returns how many things were new. */
    int32 Tell(const FMythicEntityId& Teller, const FMythicEntityId& Listener, double Now);
    /** Lets up to Speakers people tell those they know in the same place, near a player or not, and clears away what has faded. */
    void SpreadNews(int32 Speakers, double Now);

    /** Name, work and whether they are dead, for a debugging view. */
    FString NamePerson(const FMythicEntityId& Id) const;

    /** Whom Id knows, what they feel and what they remember, in plain words, for a debugging view. */
    TArray<FString> Describe(const FMythicEntityId& Id, double Now) const;

    /** Everybody with a tie to Victim grieves. The tie itself fades from then on. */
    void Mourn(const FMythicEntityId& Victim, const FMythicBelief& Death, double Now);
    /** For somebody who is gone for good. */
    void Remove(const FMythicEntityId& Id) { Minds.Remove(Id); }
    void Reset();

    bool CaptureCheckpoint(FCheckpoint& Pending) const;
    static void SerializeCheckpoint(FArchive& Ar, FCheckpoint& Pending);
    void InstallCheckpoint(FCheckpoint&& Pending);

private:
    void AddTeller(const FMythicEntityId& Id, FMythicMind& Mind);
    /** Clears away what a few people have forgotten. Everybody has their turn. */
    void Fade(double Now);

    UPROPERTY()
    TObjectPtr<UMythicLivingWorldSubsystem> Living;

    TMap<FMythicEntityId, FMythicMind> Minds;
    /** Everybody with news, in the order in which they get to speak. */
    TRingBuffer<FMythicEntityId> Tellers;
    int32 NextFaded = 0;
};
