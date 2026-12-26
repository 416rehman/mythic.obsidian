#pragma once

#include "GameplayTagContainer.h"
#include "World/Entity/MythicEntityId.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "MythicTownLife.generated.h"

class UMythicLivingWorldSubsystem;

/** What happened to somebody in a town. */
UENUM()
enum class EMythicTownChange : uint8 { Settled, Born, Garrisoned, MovedIn, MovedAway, ChangedSides, Resisting, Died, COUNT UMETA(Hidden) };

/** What awaits somebody whose town was taken. */
enum class EMythicConquestFate : uint8 { Die, Resist, Flee, ChangeSides, COUNT };

/**
 * Births, deaths and moves of the people in towns, near players or not. Each one happens to a resident with a name, and the
 * population of the factions follows from the list of residents.
 */
UCLASS()
class MYTHIC_API UMythicTownLife final : public UObject {
    GENERATED_BODY()

public:
    static constexpr int32 SaveVersion = 1;

    /** What the town adds up until it makes a whole person. */
    enum class EFlow : uint8 { Birth, Aging, OldAge, Hunger, Leaving, Settling, COUNT };

    struct FEntry {
        double Time = 0.;
        FString Name;
        EMythicTownChange Change = EMythicTownChange::Settled;
        /** Why, such as hunger. Unset for the victims of a fight. */
        FGameplayTag Cause;
        /** The town they came from or went to. */
        FString Town;
    };

    struct FTown {
        /** False until its first residents were chosen. */
        bool bFounded = false;
        /** Whom the people have come to terms with. After a conquest it differs from the governor until their fates are decided. */
        FMythicFactionId Governor;
        /** First residents and garrison still to arrive. */
        int32 Founders = 0;
        int32 Garrison = 0;
        double Owed[static_cast<int32>(EFlow::COUNT)] = {};
        TMap<FMythicEntityId, EMythicConquestFate> Fates;
        uint32 Totals[static_cast<int32>(EMythicTownChange::COUNT)] = {};
        /** The latest changes by name, oldest first. */
        TArray<FEntry> Book;
        FRandomStream Random;
    };

    /** Runtime IDs of settlements change between sessions. */
    struct FKey {
        FMythicCellCoord Center;
        FGameplayTag Settlement;

        bool operator==(const FKey& Other) const { return Center == Other.Center && Settlement == Other.Settlement; }
        friend uint32 GetTypeHash(const FKey& Key) { return HashCombineFast(GetTypeHash(Key.Center), GetTypeHash(Key.Settlement)); }
    };

    struct FCheckpoint {
        TMap<FKey, FTown> Towns;
        /** The raid victims of each faction whom its towns have already buried. */
        TMap<FMythicFactionId, uint32> AnsweredRaids;
        double LastStep = -1.;
    };

    void Initialize(UMythicLivingWorldSubsystem& InLiving) { Living = &InLiving; }
    void Reset() { State = {}; }

    /** Lets everything happen that is due at Now, to at most Budget people. The rest follows in the next steps. */
    void Step(int32 Budget, double Now);

    void NoteDeath(const FMythicEntityId& Id, FGameplayTag Cause, double Now);

    const FTown* Find(int32 SettlementId) const;
    /** Who lives in a town, and who came, left and died and why, in plain words, for a debugging view. */
    TArray<FString> Describe(int32 SettlementId) const;

    bool CaptureCheckpoint(FCheckpoint& Pending) const {
        Pending = State;
        return true;
    }
    static void SerializeCheckpoint(FArchive& Ar, FCheckpoint& Pending);
    void InstallCheckpoint(FCheckpoint&& Pending) { State = MoveTemp(Pending); }

private:
    struct FStep;
    static void Write(FTown& Town, FEntry Entry);

    UPROPERTY()
    TObjectPtr<UMythicLivingWorldSubsystem> Living;

    FCheckpoint State;
};
