// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/NetSerialization.h"
#include "Player/Proficiency/ProficiencyAward.h"
#include "MythicHudNotice.generated.h"

class UItemDefinition;
class UProficiencyDefinition;
class UDataAsset;

UENUM(BlueprintType)
enum class EMythicNoticeKind : uint8 {
    Loot,
    Objective,
    Progression,
    Combat,
    Warning,
    Celebration,
    // First time a status is inflicted on the player. Read once, then never again — so it is the only kind whose
    // job is to be READ rather than glanced at.
    Status,
    Dialogue,
    Receipt,
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicHudNotice {
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Mythic|HUD")
    EMythicNoticeKind Kind = EMythicNoticeKind::Loot;

    /** The line itself, already formatted and localised by whoever raised it. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|HUD")
    FText Text;

    /** Second line, used where a beat has a payoff worth naming (the milestone behind a level-up). */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|HUD")
    FText Detail;

    /** The owning client reads the level and reward names from its copy of the track. */
    UPROPERTY(NotReplicated)
    TObjectPtr<UProficiencyDefinition> Proficiency;

    /** Identifies a single level or grant even if several arrive together. */
    UPROPERTY(NotReplicated)
    FProficiencyAward Award;

    /** A rule, achievement or learned recipe. */
    UPROPERTY(NotReplicated)
    TObjectPtr<const UDataAsset> Discovery;

    /** A nearby drop must stay separate from items delivered into the pack. */
    UPROPERTY(NotReplicated)
    bool bDroppedNearby = false;

    bool IsAward() const { return Kind == EMythicNoticeKind::Celebration; }

    /** A receipt or till balance, or a signed change on a pickup or spend. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|HUD")
    int32 Gold = 0;

    /** Receipts keep the actual item so the local player sees their own colours and language. */
    UPROPERTY(NotReplicated)
    TObjectPtr<const UItemDefinition> Pickup;

    static FMythicHudNotice ForPickup(const UItemDefinition &Item, int32 Quantity, bool bGold);

    /** Objective state or the tint of a warning. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|HUD")
    FLinearColor Accent = FLinearColor::White;

    /**
     * Identity for STACKING. Two notices raised close together with the same key merge instead of pushing a second
     * row, which is what stops "+1 Wood" nine times from becoming nine rows.
     */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|HUD")
    FName StackKey;

    /** Private tracker identity. Wording can change on completion or be shared by several tasks. */
    UPROPERTY()
    uint32 ObjectiveId = 0;

    /** How many this notice represents after any merging. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|HUD")
    int32 Count = 1;

    /** For counted beats: the target `Count` is measured against ("2 / 5"). 0 = not a counted beat. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|HUD")
    int32 Total = 0;

    /**
     * This beat CONCLUDES its subject: the objective finished, the hazard passed, the item was repaired. Presenters
     * that hold a row open until it resolves (the objective tracker) use this to know when to let it go. Never infer
     * this from the accent colour.
     */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|HUD")
    bool bTerminal = false;

    /** An incidental encounter can be recorded quietly. Upgrades to the page still announce themselves. */
    UPROPERTY(BlueprintReadOnly, Category = "Mythic|HUD")
    bool bFirstSighting = false;

    /** A report about work elsewhere expires as soon as the owner sees that tray. */
    UPROPERTY()
    bool bUntilVisit = false;

    /** Same precision as the owning player's visit, including a bench at the world origin. */
    UPROPERTY()
    FVector_NetQuantize10 VisitPoint = FVector::ZeroVector;

    bool EndsAt(const FVector &Place) const { return bUntilVisit && VisitPoint == Place; }
};

/** The owner can earn rewards before the HUD is ready. Drain one at a time in delivery order. */
USTRUCT()
struct MYTHIC_API FMythicAwardQueue {
    GENERATED_BODY()

    void Add(const FMythicHudNotice &Award);
    bool Take(FMythicHudNotice &Out);
    void Restore(FMythicHudNotice &&Interrupted);

private:
    UPROPERTY(Transient)
    TArray<FMythicHudNotice> Pending;
    int32 Next = 0;
};

struct MYTHIC_API FMythicHudNoticeRules {
    static float LifetimeFor(EMythicNoticeKind Kind) {
        switch (Kind) {
            case EMythicNoticeKind::Dialogue:
            case EMythicNoticeKind::Status:
                // A sentence to read mid-fight, not a number to glance at.
                return 6.0f;
            case EMythicNoticeKind::Celebration:
                return 2.65f;
            case EMythicNoticeKind::Receipt:
            case EMythicNoticeKind::Progression:
                return 3.5f;
            case EMythicNoticeKind::Warning:
                return 3.0f;
            case EMythicNoticeKind::Objective:
                return 3.0f;
            case EMythicNoticeKind::Combat:
                return 1.2f;
            case EMythicNoticeKind::Loot:
            default:
                return 2.5f;
        }
    }

    static bool CanMerge(const FMythicHudNotice &Existing, const FMythicHudNotice &Incoming) {
        return Existing.Kind == Incoming.Kind
            && !Incoming.StackKey.IsNone()
            && Existing.StackKey == Incoming.StackKey
            && Existing.Pickup == Incoming.Pickup
            && (Existing.Gold == 0) == (Incoming.Gold == 0);
    }

    static void QueueBanner(TArray<FMythicHudNotice> &Waiting, const FMythicHudNotice &Notice, int32 Capacity) {
        if (Notice.bUntilVisit) {
            for (auto &Earlier : Waiting) {
                if (Earlier.EndsAt(Notice.VisitPoint)) {
                    Earlier = Notice;
                    return;
                }
            }
        }
        // An incidental sighting can yield its place to a message the player needs to read.
        if (Waiting.Num() >= Capacity && !Notice.bFirstSighting) {
            const int32 Quiet = Waiting.IndexOfByPredicate([](const auto &Entry) { return Entry.bFirstSighting; });
            if (Quiet != INDEX_NONE) Waiting.RemoveAt(Quiet);
        }
        if (Waiting.Num() < Capacity) Waiting.Add(Notice);
    }

    static bool GoesToFeed(EMythicNoticeKind Kind) {
        return Kind == EMythicNoticeKind::Loot
               || Kind == EMythicNoticeKind::Receipt
               || Kind == EMythicNoticeKind::Combat
               || Kind == EMythicNoticeKind::Warning;
    }

    static bool GoesToBanner(EMythicNoticeKind Kind) {
        return Kind == EMythicNoticeKind::Progression
               || Kind == EMythicNoticeKind::Celebration
               || Kind == EMythicNoticeKind::Status
               || Kind == EMythicNoticeKind::Dialogue;
    }

    // The objective tracker is the persistent home for objective beats, so they take neither the feed nor the banner.
    static bool GoesToObjectiveTracker(EMythicNoticeKind Kind) {
        return Kind == EMythicNoticeKind::Objective;
    }

    // Every raised notice must land on exactly one surface. Kept here so a new kind cannot be added without a home.
    static bool ReachesSurface(EMythicNoticeKind Kind) {
        return GoesToFeed(Kind) || GoesToBanner(Kind) || GoesToObjectiveTracker(Kind);
    }
};
