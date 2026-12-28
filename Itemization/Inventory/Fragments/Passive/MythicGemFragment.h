#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Itemization/Affixes/MythicAffixProfile.h"
#include "Itemization/Affixes/MythicAffixTypes.h"
#include "Itemization/Inventory/Fragments/ItemFragment.h"
#include "Itemization/Inventory/Fragments/Passive/TalentFragment.h"
#include "MythicGemFragment.generated.h"

class UMythicItemizationDataRegistrySubsystem;
struct FMythicAffixGrantContext;

class UInventorySlotDefinition;

/** The first match supplies the whole outcome. A more specific fit can precede a general one. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicGemUse {
    GENERATED_BODY()

    /** Optional equipment position. In the bag a host must fit its whitelist. On the body it must occupy this position. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Fit")
    TObjectPtr<UInventorySlotDefinition> EquipmentSlot;

    /** Optional host type, including descendants. Together with a position this narrows the choices further. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Fit", meta = (Categories = "Itemization.Type"))
    FGameplayTag ItemType;

    /** Short player-facing name of the destination when the loose item has alternative uses. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Fit")
    FText Destination;

    /** Select the stone's existing rolls by definition. Only these affixes apply in this position. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Grants")
    TArray<FMythicAffixDefinitionHandle> Affixes;

    /** Additional named effects rolled once when the object is created. They leave with this socket. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Grants")
    TArray<TObjectPtr<UTalentDefinition>> Talents;

    bool Matches(const UMythicItemInstance &Host) const;
};

/** A conditional stone selects its grants from the same rolls in every position. */
UCLASS(BlueprintType, Blueprintable, EditInlineNew, DefaultToInstanced)
class MYTHIC_API UMythicGemFragment : public UItemFragment, public IMythicAffixSnapshotOwner {
    GENERATED_BODY()

public:
    DECLARE_FRAGMENT(MythicGem)

    /** Identity, socket compatibility colour and runeword element. */
    UPROPERTY(Replicated, EditDefaultsOnly, BlueprintReadOnly, SaveGame, Category = "Gem",
              meta = (Categories = "Itemization.Gem"))
    FGameplayTag GemType;

    /** Exact Affix Definition and tier-rank selections; no raw stats, ranges, or host scaling are authored here. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Gem|Affixes")
    TArray<FMythicAffixGrantSpec> GrantSpecs;

    /** Optional ordered outcomes. With no entries all affixes apply to every compatible socket. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Gem", meta = (TitleProperty = "Destination"))
    TArray<FMythicGemUse> Uses;

    UPROPERTY(ReplicatedUsing = OnRep_ParentItemInstance, SaveGame)
    TArray<FTalentSpec> RolledPowers;

    const UMythicGemFragment &Recipe() const;
    bool FindUse(const UMythicItemInstance &Host, const FMythicGemUse *&Out) const;
    bool ReadUse(const FMythicGemUse *Use, TArray<FRolledAffix> &Affixes, TArray<FTalentSpec> &Powers) const;
    void RollPowers(FGuid Id);
    void RestoreProgress(FGuid Well, TConstArrayView<FTalentSpec> Active);

    /** Current immutable runtime/save state. */
    UPROPERTY(Replicated, SaveGame)
    FMythicReplicatedAffixArray GrantedAffixSnapshots;

    /** Returns true for this canonical gem fragment; useful when presenting heterogeneous item fragments in Blueprint. */
    UFUNCTION(BlueprintPure, Category = "Gem")
    bool IsGem() const;

    /** Returns the authored gem identity used for socket compatibility and runeword sequence matching. */
    UFUNCTION(BlueprintPure, Category = "Gem")
    FGameplayTag GetGemType() const { return GemType; }

    /** Returns the materialized snapshot count, or the authored grant count before authority materializes a new gem. */
    UFUNCTION(BlueprintPure, Category = "Gem|Affixes")
    int32 GetGrantedAffixCount() const;

    /** Copies the current immutable snapshots for socket insertion/presentation. */
    void GetGrantedAffixSnapshots(TArray<FRolledAffix> &OutSnapshots) const;

    /** Idempotently starts the exact typed data closure. It never synchronously loads gameplay assets. */
    void RequestRuntimeData();

    bool MaterializeFreshGrantsForItem(
        UMythicItemInstance &OwningItem,
        const UMythicItemizationDataRegistrySubsystem &ReadyRegistry);

    virtual void Serialize(FArchive &Ar) override;
    virtual void PostLoad() override;
    virtual void OnInstanced(UMythicItemInstance *Instance) override;
    virtual void OnInventorySlotChanged(UMythicInventoryComponent *NewInventory, int32 NewSlot) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override;
    virtual bool CanBeStackedWith(const UItemFragment *Other) const override;
    virtual void OnAffixSnapshotsReplicated() override;

#if WITH_EDITOR
    virtual bool IsValidFragment(FText &OutErrorMessage) const override;
#endif

private:
    friend struct FMythicItemRoll;
    bool RollGrants(FMythicAffixGrantContext &Context, const UMythicItemizationDataRegistrySubsystem &Registry,
        TArray<FRolledAffix> &Candidates) const;
    bool HasServerAuthority() const;
    UMythicItemizationDataRegistrySubsystem *ResolveRegistry() const;
    bool MaterializeFreshGrants();
    void HandleRuntimeDataReady(bool bSuccess, uint32 RequestRevision);
    void RefreshOwningInventoryPresentation() const;
    static uint64 DeriveGrantSeed(const FGuid &ItemInstanceGuid);
    /** True while the asynchronous typed grant closure is loading. */
    UPROPERTY(Transient)
    bool bRuntimeRequestInFlight = false;

    /** True after grant materialization fails closed; prevents repeated mutation attempts. */
    UPROPERTY(Transient)
    bool bRuntimeMaterializationFailed = false;

    /** Monotonic fence that prevents stale asynchronous closures from publishing or materializing data. */
    uint32 RuntimeDataRevision = 0;
};
