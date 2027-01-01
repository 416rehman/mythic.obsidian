// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Itemization/Inventory/ViewModels/MythicItemComparisonTypes.h"

enum class EMythicItemLine : uint8 {
    Measure,
    Attack,
    Attribute,
    Modifier,
    Power,
    Talent,
    Socket,
    Description
};

/** One pair always refers to the same property, including the talent identity and socket position. */
struct MYTHIC_API FMythicItemFact {
    FText Label;
    FText EquippedLabel;
    FText Inspected;
    FText Equipped;
    FText InspectedNote;
    FText EquippedNote;
    FText Difference;
    EMythicComparisonVerdict Verdict = EMythicComparisonVerdict::Neutral;
    TSoftObjectPtr<class UTexture2D> InspectedIcon;
    TSoftObjectPtr<class UTexture2D> EquippedIcon;
    EMythicItemLine Kind = EMythicItemLine::Attribute;
    int32 ComparisonRow = INDEX_NONE;
    bool bSocketBonus = false;
    bool bInspectedSuppressed = false;
    bool bEquippedSuppressed = false;
    int32 SocketIndex = INDEX_NONE;
    FText InspectedGem;
    FText EquippedGem;
    FText Destination;
    bool HasInspected() const { return !(Kind == EMythicItemLine::Talent ? Label : Inspected).IsEmpty(); }
    bool HasEquipped() const { return !(Kind == EMythicItemLine::Talent ? EquippedLabel : Equipped).IsEmpty(); }
    bool IsShared() const { return HasInspected() && HasEquipped(); }
    bool bInspectedPerfect = false;
    bool bEquippedPerfect = false;
};

struct MYTHIC_API FMythicItemFacts {
    static FText FittingName(const class USocketsFragment &Sockets, int32 Index);
    static FText SlotLabel(const class UMythicInventoryComponent &Inventory, int32 SlotIndex);

    /** Keep authored emphasis and suppress optional roll ranges in every reading. */
    static FText FormatEffect(const FText &Description, bool bShowRanges);

    /** The inspection card and the quick-use wheel both show the rolled batch. */
    static FText ReadConsumable(const class UConsumableEffectFragment &Use,
                                const class UMythicItemizationDataRegistrySubsystem *Registry, bool bShowRanges);

    /** Both weapons use the attack fragment's own projection, including the complete damage range. */
    static void AppendAttacks(const FMythicWeaponAttackViewData &Inspected, const FMythicWeaponAttackViewData &Equipped,
                              TArray<FMythicItemFact> &Out);

    /** Pair like contributions once. Keep conditional effects out of permanent-stat arithmetic. */
    static void AppendAffixes(TConstArrayView<FAffixDisplayData> Inspected, TConstArrayView<FAffixDisplayData> Equipped,
                              bool bShowRanges, bool bCompareAll, TArray<FMythicItemFact> &Out);

    static void AppendDetails(const UMythicItemInstance &Inspected, const UMythicItemInstance *Equipped,
                              bool bShowRanges, TArray<FMythicItemFact> &Out,
                              const class UMythicItemizationDataRegistrySubsystem *Registry = nullptr,
                              bool bCompareAll = false, const UMythicItemInstance *FittingHost = nullptr);

    /** Place the stone name beside its first grant on each card, keeping sockets independent. */
    static void JoinSocketLabels(TArray<FMythicItemFact> &Rows);
    static void OrderForComparison(TArray<FMythicItemFact> &Rows);
};

struct MYTHIC_API FMythicItemComparisonPresentation {
    /** True when a diff has a player-visible comparison token. */
    static bool HasVisibleDelta(const FAttributeDiff &Diff);

    /** Signed difference between two comparable values. */
    static FText BuildDeltaToken(const FAttributeDiff &Diff);

    /**
     * Retained for Blueprint binding compatibility. Signed numbers already disclose direction, so the compact
     * presentation deliberately emits no separate movement glyph.
     */
    static FText BuildMovementGlyph(const FAttributeDiff &Diff);

    /** Resolves the comparison-only green/red/neutral palette from benefit verdict, including lower-is-better stats. */
    static FLinearColor ResolveOutcomeColor(EMythicComparisonVerdict Verdict);

    /** Resolves one honest color for a multi-channel row; mixed outcomes remain neutral. */
    static FLinearColor ResolveCombinedOutcomeColor(
        TConstArrayView<const FAttributeDiff *> Diffs);
};
