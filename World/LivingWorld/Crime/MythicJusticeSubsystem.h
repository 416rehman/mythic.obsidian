#pragma once

#include "CoreMinimal.h"
#include "Interaction/WorldActions/MythicWorldActionProvider.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/Crime/CrimeTypes.h"
#include "World/LivingWorld/Crime/MythicFactionLawTypes.h"
#include "World/LivingWorld/Relations/MythicReputationTypes.h"
#include "World/LivingWorld/Senses/MythicSightLines.h"
#include "MythicJusticeSubsystem.generated.h"

struct FMassEntityView;
struct FMythicBelief;
struct FMythicCrimeReport;
struct FMythicPendingActionEvent;
struct FMythicActionEvent;
class UMythicLivingWorldSubsystem;
class UMythicReputation;

/** Somebody who saw an act and who did it. */
struct FMythicEyewitness {
    FMythicEntityId Id;
    FMythicFactionId Faction;
    FVector Place;
    bool bOfficer = false;
    /** True when their own side finds the act wrong enough to report it to somebody else's law. */
    bool bCondemns = false;
};

/** What became of one verdict. */
UENUM()
enum class EMythicReportOutcome : uint8 {
    AwaitingWitness,
    Unseen,
    OnItsWay,
    /** Nobody who saw it lived to tell it. */
    Silenced,
    Convicted,
    /** The same incident was already charged at least as high. */
    AlreadyCharged
};

/** One act as the law was asked about it, for a debugging view. */
struct FMythicLawReview {
    struct FReport {
        FMythicVerdict Verdict;
        EMythicReportOutcome Outcome = EMythicReportOutcome::AwaitingWitness;
        int32 Witnesses = 0;
    };
    FGuid Incident;
    FMythicEntityId Culprit;
    EMythicViolenceDisposition Disposition = EMythicViolenceDisposition::None;
    FMythicFactionLawDecision Decision;
    TArray<FReport, TInlineAllocator<2>> Reports;
};

/**
 * Brings acts to the law, and carries out what the law makes of them. A verdict waits here until somebody who saw the act has
 * told an officer, and only then costs the culprit anything. What officers and culprits do about it afterwards are world
 * actions, so players and NPCs can be on either side.
 */
UCLASS()
class MYTHIC_API UMythicJusticeSubsystem : public UMythicAuthorityWorldSubsystem, public IMythicWorldActionProvider {
    GENERATED_BODY()

public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void OnWorldBeginPlay(UWorld& InWorld) override;
    virtual void Deinitialize() override;

    /** What each faction that calls an act a crime wants for it. */
    static TArray<FMythicVerdict, TInlineAllocator<1>> ListVerdicts(const FMythicActionEvent& Act);
    /** Keeps what the law made of an act, for a debugging view. */
    void Review(const FMythicActionEvent& Act);
    /** Takes in who saw an act. A verdict that nobody saw is dropped. */
    void Report(const FMythicPendingActionEvent& Act, TConstArrayView<FMythicEyewitness> Witnesses);
    /** News that somebody was told. An officer who hears of a crime saves the witness the walk. */
    void Hear(const FMythicEntityId& Listener, const FMythicBelief& Fact);

    /** For something that somebody did in front of the faction itself, such as a quest for it or an insult to one of its people. */
    void Credit(const FMythicEntityId& Who, FMythicFactionId Faction, FGameplayTag Act, float Standing);

    /** Officers of the faction come to have a word with somebody, although no law was broken. */
    void Accuse(const FMythicEntityId& Who, FMythicFactionId Faction);
    /** Whoever an officer brings down has been arrested. Does nothing when no law of that officer wants them. */
    void TakeIn(const FMythicEntityId& Suspect, const FMythicEntityId& Officer);
    /** What an officer wants from somebody who owes their faction. Empty for everybody else. */
    FText FindDemand(const FMythicEntityId& Suspect, const FMythicEntityId& Officer) const;
    /** True once somebody has told, or is on the way to tell, about an incident. */
    bool HasCase(const FGuid& Incident, const FMythicEntityId& Culprit) const;

    TConstArrayView<FMythicLawReview> GetReviews() const { return Reviews; }
    /** What the law made of the latest acts by Who, in plain words, for a debugging view. */
    TArray<FString> Describe(const FMythicEntityId& Who) const;

    /** Lands reports and looks for suspects. The world clock calls it. */
    void Step();

private:
    virtual void GatherActions(const FMythicParticipant& User, const FMythicEntityId& Subject, TArray<FMythicWorldActionOffer>& Offers) const override;
    virtual bool Perform(FMythicParticipant& User, const FMythicEntityId& Subject, const FMythicWorldActionOffer& Offer, FGameplayTag& Failure) override;
    void OfferSettlement(const FMythicParticipant& User, const FMythicEntityId& Officer, FMythicFactionId Office,
        TArray<FMythicWorldActionOffer>& Offers) const;
    bool Settle(FMythicParticipant& User, const FMythicEntityId& Officer, FMythicFactionId Office, const UMythicContextActionDefinition& Deed);
    /** Hands over stolen goods and what they can pay. The rest has to be earned. Returns what is still owed, in words. */
    FText Surrender(FMythicParticipant& Suspect, FMythicReputationRow& Row);
    bool Sanction(FMythicParticipant& Officer, const FMythicEntityId& Suspect, FMythicFactionId Office);

    void Convict(const FMythicCrimeReport& Report);
    /** Standing is what the wronged faction feels. The others take their share of it. */
    void Spill(const FMythicVerdict& Verdict, float Standing);
    /** The one way into anybody's standing and bounty. */
    void Pass(const FMythicVerdict& Verdict);
    /** Takes Coins off what somebody owes. The law is done with them once nothing is left. */
    void Clear(const FMythicEntityId& Id, FMythicReputationRow& Row, int32 Coins);
    void NoteOffence(FMythicReputationRow& Row) const;
    void StartHunt(const FMythicEntityId& Id, FMythicReputationRow& Row, bool bResisted);
    /** Officers stop fighting somebody whom the law is done with. */
    void StandDown(const FMythicEntityId& Id, FMythicFactionId Faction) const;
    void LandReports(double Time);
    /** Starts a round with everybody whom a faction wants something from, and forgets factions that are gone. */
    void ListSuspects();
    /** Asks which officers have a clear view of a suspect. */
    void SeekSuspect(const FMythicEntityId& Id, FMythicReputationRow& Row, double Time);
    /** Officers who have a clear view act on it. */
    void AnswerLooks(double Time);
    void Resolve(const FMythicVerdict& Verdict, EMythicReportOutcome Outcome, int32 Witnesses = 0);

    /** The rung that the law should climb to next. INDEX_NONE while it waits or has nothing to ask. */
    int32 FindDue(const FMythicReputationRow& Row, double Time) const;
    static FText Word(const FMythicSanctionRung& Rung, const FMythicReputationRow& Row);
    /** The faction that somebody is an officer of. Unset for everybody else. */
    FMythicFactionId FindOffice(const FMythicEntityId& Id) const;
    /** Whose bounty with Office the user can settle: their own, or else that of somebody they travel with. */
    FMythicEntityId FindDebtor(const FMythicEntityId& User, FMythicFactionId Office) const;
    /** Officers of a faction around a place who are able to act, nearest first, until Visit returns false. */
    void VisitOfficers(FMythicFactionId Faction, const FVector& Place, float Range,
        TFunctionRef<bool(const FMassEntityView&, const FMythicEntityId&)> Visit) const;
    /** An act of the law or of somebody who answers it. */
    void Submit(const FMythicParticipant& Doer, const FMythicEntityId& Subject, FGameplayTag Act) const;
    FText NameFaction(FMythicFactionId Faction) const;
    double Now() const;

    UPROPERTY()
    TObjectPtr<UMythicLivingWorldSubsystem> Living;
    UPROPERTY()
    TObjectPtr<UMythicReputation> Record;
    /** One for each rung. Empty for a hunt. */
    UPROPERTY()
    TArray<TObjectPtr<UMythicContextActionDefinition>> Rungs;
    UPROPERTY()
    TObjectPtr<UMythicContextActionDefinition> Pay;
    UPROPERTY()
    TObjectPtr<UMythicContextActionDefinition> Bribe;
    UPROPERTY()
    TObjectPtr<UMythicContextActionDefinition> GiveUp;
    UPROPERTY()
    TObjectPtr<UMythicContextActionDefinition> AskPardon;

    /** Officers who would recognise a suspect, unless something stands in between. */
    struct FLook {
        FMythicEntityId Suspect;
        FMythicFactionId Faction;
        TArray<FMythicEntityId> Officers;
        /** One for each officer. */
        FMythicSightLines Lines;
    };

    TArray<FLook> Looks;
    TArray<FMythicLawReview> Reviews;
    /** Whoever the officers have not looked for yet in this round. */
    TArray<FMythicEntityId> Suspects;
    int32 RoundSize = 0;
    double RoundBegan = 0.;
    double SteppedAt = 0.;
    uint64 Cadence = 0;
};
