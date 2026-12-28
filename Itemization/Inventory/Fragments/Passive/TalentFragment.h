
#pragma once

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"
#include "Itemization/Inventory/Fragments/FragmentTypes.h"
#include "Itemization/Inventory/Fragments/ItemFragment.h"
#include "TalentFragment.generated.h"

class UMythicLootSettings;
class UMythicCombatComponent;
class USocketsFragment;
struct FMythicEventData;
struct FMythicTriggerState;
struct FMythicTalentBurst;

UCLASS(Blueprintable, BlueprintType)
class UTalentPool : public UDataAsset {
    GENERATED_BODY()

public:
    UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "TalentDefs")
    TArray<UTalentDefinition *> TalentDefs;
};

USTRUCT()
struct FMythicTalentProgress {
    GENERATED_BODY()
    UPROPERTY(SaveGame)
    FGameplayTag Event;
    UPROPERTY(SaveGame)
    uint64 Count = 0;
    UPROPERTY(SaveGame)
    FTimespan ReadyAt = FTimespan::Zero();
};

/** Save the result of a draw alongside its progress. Re-equipping must never reroll it. */
USTRUCT(BlueprintType)
struct FMythicTalentMeter {
    GENERATED_BODY()

    UPROPERTY(SaveGame, BlueprintReadOnly)
    int64 Kills = 0;

    UPROPERTY(SaveGame, BlueprintReadOnly)
    TSoftObjectPtr<UTalentDefinition> Borrowed;

    UPROPERTY(SaveGame, BlueprintReadOnly)
    FAbilityRollSpec Draw;

    UPROPERTY(SaveGame, BlueprintReadOnly)
    float Stored = 0.f;
};

USTRUCT(Blueprintable, BlueprintType)
struct FTalentSpec : public FAbilityRollSpec {
    GENERATED_BODY()

    // The Talent Definition used to roll this talent spec
    UPROPERTY(BlueprintReadOnly, SaveGame)
    TSoftObjectPtr<UTalentDefinition> TalentDef = nullptr;

    // Whether this Talent can be swapped by another;
    UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "TalentDefs", SaveGame)
    bool bIsLocked = false;

    /** A fitted power owns only its own well. Empty for the item's original talents. */
    UPROPERTY(SaveGame, BlueprintReadOnly)
    FGuid SourceSocketGuid;

    /** This power comes from the combination as a whole. No individual well owns it. */
    UPROPERTY(SaveGame, BlueprintReadOnly)
    bool bCombination = false;

    bool IsIntrinsic() const { return !bCombination && !SourceSocketGuid.IsValid(); }

    UPROPERTY(SaveGame, BlueprintReadOnly)
    bool bSuppressed = false;

    UPROPERTY(SaveGame, BlueprintReadOnly)
    bool bDisplacesFirst = false;

    UPROPERTY(SaveGame, BlueprintReadOnly)
    FMythicTalentMeter Meter;

    static bool ContainsSocket(TConstArrayView<FTalentSpec> Talents, FGuid Well) {
        return Well.IsValid() && Talents.ContainsByPredicate([Well](const auto &Power) {
            return Power.SourceSocketGuid == Well && Power.bIsLocked && !Power.TalentDef.IsNull();
        });
    }

    UPROPERTY(SaveGame, NotReplicated)
    TArray<FMythicTalentProgress> Progress;

    FTalentSpec() = default;
    FTalentSpec(UTalentDefinition &Definition, FRandomStream &Random)
        : FAbilityRollSpec(Definition.AbilityDef, Random), TalentDef(&Definition), bDisplacesFirst(Definition.Draw.bDisplacesFirst) {}

    bool Describe(FText &Out) const {
        const auto *Definition = TalentDef.Get();
        return Definition && Definition->AbilityDef.GetRichText(Out, RolledAttributes);
    }
};

USTRUCT(BlueprintType)
struct FTalentRuntimeReplicatedData {
    GENERATED_BODY()

    // The rolled talents
    UPROPERTY(BlueprintReadOnly, Blueprintable, SaveGame)
    TArray<FTalentSpec> RolledTalents;
};

USTRUCT(BlueprintType)
struct FTalentRuntimeClientOnlyData {
    GENERATED_BODY()
};

USTRUCT(BlueprintType)
struct FTalentRuntimeServerOnlyData {
    GENERATED_BODY()
};

USTRUCT(Blueprintable, BlueprintType)
struct FTalentConfig {
    GENERATED_BODY()
};

USTRUCT(BlueprintType, meta=(ShowOnlyInnerProperties))
struct FTalentBuildData {
    GENERATED_BODY()

    /** Native talent pool for Legendary and Mythic drops. */
    UPROPERTY(BlueprintReadWrite, EditAnywhere, meta=(ShowOnlyInnerProperties))
    TSoftObjectPtr<UTalentPool> TalentPool;
};

UCLASS(BlueprintType, Blueprintable, EditInlineNew, DefaultToInstanced)
class MYTHIC_API UTalentFragment : public UItemFragment {
    GENERATED_BODY()

public:
    DECLARE_FRAGMENT(Talent)

    /** Designer friendly configuration data that defines this fragment. */
    /** REPLICATED and fields should be BlueprintReadOnly */
    UPROPERTY(Replicated, EditAnywhere, BlueprintReadWrite, meta=(ShowOnlyInnerProperties), SaveGame)
    FTalentConfig TalentConfig;

    /** This is used in the OnInstanced method to calculate/fill the rest of the data. */
    /** This should not be replicated or blueprint accessible and safely discarded after being used in the OnInstanced method. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ShowOnlyInnerProperties))
    FTalentBuildData TalentBuildData;

    /** Contains the runtime state of the fragment (replicated to client) */
    /** REPLICATED */
    UPROPERTY(ReplicatedUsing=OnRep_ParentItemInstance, BlueprintReadOnly, SaveGame)
    FTalentRuntimeReplicatedData TalentRuntimeReplicatedData;

    /** Contains the runtime client side state of the fragment for use in methods like OnActiveItemClient */
    /** Shouldn't be accessed on server side methods like OnActiveItem. */
    UPROPERTY(BlueprintReadOnly)
    FTalentRuntimeClientOnlyData TalentRuntimeClientOnlyData;

    /** Contains the runtime server-only state of the fragment for use in methods like OnActiveItem */
    /** Shouldn't be accessed on client side methods like OnActiveItemClient. */
    UPROPERTY(BlueprintReadOnly)
    FTalentRuntimeServerOnlyData TalentRuntimeServerOnlyData;

#if WITH_EDITOR
    virtual bool IsValidFragment(FText &OutErrorMessage) const override;
#endif
    virtual void OnInstanced(UMythicItemInstance *ItemInstance) override;
    virtual void OnItemActivated(UMythicItemInstance *ItemInstance) override;
    virtual void OnItemDeactivated(UMythicItemInstance *ItemInstance) override;

    virtual bool CanBeStackedWith(const UItemFragment *Other) const override;

    static int32 ResolveTalentCount(int32 Rarity, const UMythicLootSettings *LootSettings);

    /** Native powers require Legendary or higher. Socket powers can appear at any rarity. */
    static void ReconcileRarity(EItemRarity Rarity, TArray<FTalentSpec> &Powers);

    static bool IsTalentEligible(EItemRarity ItemRarity, EItemRarity MinRarity) {
        return ItemRarity >= Legendary && ItemRarity >= MinRarity;
    }

    static bool IsTalentAllowedOnItem(const FGameplayTagQuery &AllowedItemTypes, const FGameplayTagContainer &TypeProbe) {
        return AllowedItemTypes.IsEmpty() || AllowedItemTypes.Matches(TypeProbe);
    }

    static TArray<int32> SampleWithoutReplacement(const TArray<int32> &EligibleIndexes, int32 NumToPick, FRandomStream &Rng);

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override {
        Super::GetLifetimeReplicatedProps(OutLifetimeProps);
        REP_FRAGMENT_DATA(Talent)
    }

    void RefreshWornTalents();
    void ChangeSocketTalents(const USocketsFragment &Sockets, FGuid Well, TConstArrayView<FTalentSpec> Grants);
    void ReconcileCombinations(const USocketsFragment &Sockets);
    int32 CountListeners(const UMythicCombatComponent &Owner) const;
    bool StoreDamage(float &Wound, TArray<FMythicTalentBurst> &Bursts);
    bool CanArchiveTalents() const;
    void NotifyMeterChanged();

    // Helper function to get the talent for a specific TalentDefinition
    UFUNCTION(BlueprintCallable, Category = "Talent")
    bool GetTalentSpec(const UTalentDefinition *TalentDef, FTalentSpec &OutTalentSpec) {
        for (const auto &TalentSpec : TalentRuntimeReplicatedData.RolledTalents) {
            if (TalentSpec.TalentDef == TalentDef) {
                OutTalentSpec = TalentSpec;
                return true;
            }
        }

        return false;
    }

private:
    friend struct FMythicItemRoll;
    bool RollTalents(EItemRarity Rarity, const FGameplayTagContainer &TypeProbe, FRandomStream &Rng, TArray<FTalentSpec> &Out) const;
    void ReconcileTalents(bool bWorn);
    void Listen(UMythicCombatComponent &Owner, FGuid ItemId);
    void StopListening();
    void OnTalentEvent(const FMythicEventData *Payload, FGameplayTag Event, uint64 Version);

    struct FListener {
        int32 Index;
        TStrongObjectPtr<UTalentDefinition> Definition;
        TSharedPtr<FMythicTriggerState> State;
    };
    TArray<FListener> Listeners;
    TMap<FGameplayTag, FDelegateHandle> Events;
    TWeakObjectPtr<UMythicCombatComponent> ListeningTo;
    uint64 ListenerVersion = 0;
    bool bLoadingDefinitions = false;
};
