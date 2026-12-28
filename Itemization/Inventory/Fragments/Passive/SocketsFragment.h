#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Itemization/Inventory/Fragments/ItemFragment.h"
#include "Itemization/Sockets/MythicSocketTypes.h"
#include "Subsystem/SaveSystem/Character/SavedInventory.h"
#include "SocketsFragment.generated.h"

struct FTalentSpec;
class UMythicAffixApplicationComponent;
class UItemDefinition;
class UMythicItemizationDataRegistrySubsystem;

class UInventorySlotDefinition;

/** Visible identity and position of the fitted item. Only the server retains the private item payload. */
USTRUCT()
struct FMythicInlaidStone {
    GENERATED_BODY()

    UPROPERTY(SaveGame)
    FGuid Identity;

    UPROPERTY(SaveGame)
    TSoftObjectPtr<UItemDefinition> Definition;

    UPROPERTY(SaveGame)
    TSoftObjectPtr<UInventorySlotDefinition> Position;

    FSerializedItemData Item;

    bool Serialize(FArchive &Ar) {
        if (!Ar.IsSaveGame()) return false;
        Ar << Identity << Definition << Position;
        if (!Identity.IsValid() || Definition.IsNull()) Ar.SetError();
        if (!Ar.IsError()) Item.Visit(Ar);
        return true;
    }
};

template <>
struct TStructOpsTypeTraits<FMythicInlaidStone> : TStructOpsTypeTraitsBase2<FMythicInlaidStone> {
    enum { WithSerializer = true };
};

class USocketsFragment;
class UTalentDefinition;

/** A public combination on one piece of gear. Ordered, undiscovered runewords have a separate reveal rule. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicSocketCombination {
    GENERATED_BODY()

    /** One family per ingredient. Repeated families require distinct filled wells. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Sockets", meta = (Categories = "Itemization.Gem"))
    TArray<FGameplayTag> Ingredients;

    /** Extra power while every required stone is present, once per piece of equipment. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Sockets")
    TObjectPtr<UTalentDefinition> Effect;

    int32 Missing(const USocketsFragment &Host, FGameplayTag Preview = {}) const;
    FTalentSpec Roll(FGuid Host) const;
};

/** SocketStates owns the occupancy and active rolls. A recoverable gem also has one private saved item. */
UCLASS(BlueprintType, Blueprintable, EditInlineNew, DefaultToInstanced)
class MYTHIC_API USocketsFragment : public UItemFragment {
    GENERATED_BODY()

public:
    DECLARE_FRAGMENT(Sockets)

    UPROPERTY(Replicated, SaveGame)
    FMythicReplicatedSocketArray SocketStates;

    /** Per-item socket-count policy override. Empty uses the code-default table. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Sockets")
    FMythicSocketCountTable CountTableOverride;

    /** Optional colour assigned to every newly rolled socket; empty means universal. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Sockets",
              meta = (Categories = "Itemization.Gem"))
    FGameplayTag RolledSocketColor;

    /** Extra powers granted by this item's socket contents. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Sockets")
    TArray<FMythicSocketCombination> Combinations;

    TConstArrayView<FMythicSocketCombination> GetCombinations() const;

    /** Returns the authoritative number of sockets currently owned by the host item. */
    UFUNCTION(BlueprintPure, Category = "Sockets")
    int32 GetSocketCount() const;

    /** Returns how many authoritative host sockets currently contain a gem. */
    UFUNCTION(BlueprintPure, Category = "Sockets")
    int32 GetFilledSocketCount() const;

    const FMythicReplicatedSocketItem *GetSocketState(int32 SocketIndex) const;
    FGameplayTag GetSocketColor(int32 SocketIndex) const;
    FGameplayTag GetSocketedGemType(int32 SocketIndex) const;
    bool IsSocketFilled(int32 SocketIndex) const;
    /** True once every socketed roll resolves through the resident typed Affix Definition closure. */
    bool IsRuntimeDataReady() const { return bRuntimeDataReady; }

    /**
     * Canonical authority-only insertion. Source snapshots are copied, host-rekeyed, and committed only after the
     * equipped permanent-stat ledger accepts the complete transaction.
     */
    bool ServerSocketGem(int32 SocketIndex, const FGameplayTag &GemType, const FGuid &SourceGemItemGuid,
                         TConstArrayView<FRolledAffix> GemAffixSnapshots, TConstArrayView<FTalentSpec> Powers = {});

    FGameplayTag ServerUnsocketGem(int32 SocketIndex);
    const FMythicInlaidStone *GetStone(int32 SocketIndex) const;
    bool CanWearIn(const UInventorySlotDefinition *EquipmentSlot) const;
    bool HasStoredGems() const { return !InlaidStones.IsEmpty(); }
    bool ServerAddSocket();

    /** Idempotent async typed-definition closure request for restored or replicated socket snapshots. */
    void RequestRuntimeData();

    virtual void Serialize(FArchive &Ar) override;
    virtual void PostLoad() override;
    virtual void OnInstanced(UMythicItemInstance *Instance) override;
    virtual void OnInventorySlotChanged(UMythicInventoryComponent *NewInventory, int32 NewSlot) override;
    virtual bool CanBeStackedWith(const UItemFragment *Other) const override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override;

    /** Fast Array callback target; restores ownership and coalesces owning-slot presentation. */
    void OnSocketStatesReplicated();

    /** Derives a stable host-local roll identity from physical item, socket, gem, and source-roll identities. */
    static FGuid DeriveSocketAffixRollGuid(const FGuid &HostItemGuid, const FGuid &SocketGuid,
                                           const FGuid &SourceGemItemGuid, const FGuid &SourceRollGuid);

#if WITH_EDITOR
    virtual bool IsValidFragment(FText &OutErrorMessage) const override;
#endif

private:
    friend class UMythicItemInstance;
    friend class UMythicSocketComponent;

    UPROPERTY(ReplicatedUsing = OnRep_ParentItemInstance, SaveGame)
    TArray<FMythicInlaidStone> InlaidStones;
    friend struct FMythicItemRoll;
    bool RollSockets(const UItemDefinition &Definition, int32 Level, float Draw, TArray<FMythicReplicatedSocketItem> &Out) const;
    void InstallSockets(TArray<FMythicReplicatedSocketItem> &&Rolled);
    bool HasServerAuthority() const;
    UMythicItemizationDataRegistrySubsystem *ResolveRegistry() const;
    bool BuildSocketCandidates(const FGuid &SocketGuid, const FGuid &SourceGemItemGuid,
                               TConstArrayView<FRolledAffix> GemSnapshots,
                               TArray<FRolledAffix> &OutCandidates) const;
    bool HasHostRollGuidCollision(const TSet<FGuid> &CandidateRollGuids) const;
    bool ApplySnapshotsCommitLast(TConstArrayView<FRolledAffix> Snapshots,
                                  UMythicAffixApplicationComponent &Application);
    bool RemoveSnapshotsCommitLast(TConstArrayView<FRolledAffix> Snapshots,
                                   UMythicAffixApplicationComponent &Application);
    void RequestCanonicalSnapshotClosure(uint32 RequestRevision);
    void HandleCanonicalClosureReady(bool bSuccess, uint32 RequestRevision);
    void RefreshOwningInventoryPresentation(bool bReconcileAffixes = true) const;

    /** True while the typed definition closure for restored or replicated snapshots is loading. */
    UPROPERTY(Transient)
    bool bRuntimeRequestInFlight = false;

    /** True after invalid socket state or closure failure quarantines this fragment. */
    UPROPERTY(Transient)
    bool bRuntimeDataFailed = false;

    /** True once every socket snapshot has a resident typed Affix Definition. */
    UPROPERTY(Transient)
    bool bRuntimeDataReady = false;

    /** Monotonic fence that prevents stale asynchronous closures from publishing readiness. */
    uint32 RuntimeDataRevision = 0;
};
