#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/Crime/CrimeTypes.h"
#include "World/LivingWorld/Relations/MythicReputationTypes.h"
#include "MythicReputation.generated.h"

class UMythicLivingWorldSubsystem;

/** One act on its way to the law of one faction. It counts for nothing before it gets there. */
struct FMythicCrimeReport {
    FMythicVerdict Verdict;
    /** Ties what the law makes of it to the act in the world record. */
    FMythicWitnessClaim Claim;
    /** The act that Claim stands for, only set in a save. */
    uint32 SavedAct = 0;
    /** Everybody who saw it. The report is lost when none of them lives to tell it. */
    TArray<FMythicEntityId, TInlineAllocator<4>> Witnesses;
    /** World time at which one of them has told an officer. */
    double LandsAt = 0.;
    /** True when a witness who has left for good was willing to tell. Their word arrives like any other. */
    bool bWordSent = false;
};

/**
 * What every faction thinks of everybody who did something it knows of, and what they owe it. Players and NPCs are held to
 * the same record, by permanent identity. It is saved with the world. Only UMythicJusticeSubsystem writes to it.
 */
UCLASS()
class MYTHIC_API UMythicReputation : public UObject {
    GENERATED_BODY()

public:
    /** Bump with LivingWorldSaveVersion on any change to the serialized layout. */
    static constexpr int32 SaveVersion = 1;

    using FRows = TArray<FMythicReputationRow>;

    struct FCheckpoint {
        TMap<FMythicEntityId, FRows> People;
        TArray<FMythicCrimeReport> Reports;
    };

    void Initialize(UMythicLivingWorldSubsystem& InLiving) { Living = &InLiving; }
    void Reset();
    /** For somebody who is gone for good. */
    void Remove(const FMythicEntityId& Id) {
        State.People.Remove(Id);
        State.Reports.RemoveAll([&Id](const auto& Report) { return Report.Verdict.Culprit == Id; });
    }

    TConstArrayView<FMythicReputationRow> Read(const FMythicEntityId& Id) const;
    /** Null for somebody the faction knows nothing about. */
    const FMythicReputationRow* Find(const FMythicEntityId& Id, FMythicFactionId Faction) const;
    float GetStanding(const FMythicEntityId& Id, FMythicFactionId Faction) const;

    TConstArrayView<FMythicCrimeReport> GetReports() const { return State.Reports; }
    const TMap<FMythicEntityId, FRows>& GetPeople() const { return State.People; }

    /** Standing, bounty and the latest deeds with every faction in plain words, for a debugging view. */
    TArray<FString> Describe(const FMythicEntityId& Id) const;

    bool CaptureCheckpoint(FCheckpoint& Pending) const {
        Pending = State;
        for (auto& Report : Pending.Reports) Report.SavedAct = Report.Claim.GetAct();
        return true;
    }
    static void SerializeCheckpoint(FArchive& Ar, FCheckpoint& Pending);
    void InstallCheckpoint(FCheckpoint&& Pending);

private:
    friend class UMythicJusticeSubsystem;

    FMythicReputationRow& Edit(const FMythicEntityId& Id, FMythicFactionId Faction);
    /** Moves standing and bounty by what the verdict says, and remembers the deed. */
    FMythicReputationRow& Apply(const FMythicVerdict& Verdict);
    /** Shows a player what changed for them. */
    void Publish(const FMythicEntityId& Id) const;

    UPROPERTY()
    TObjectPtr<UMythicLivingWorldSubsystem> Living;

    FCheckpoint State;
};
