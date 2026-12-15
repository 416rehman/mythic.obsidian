#pragma once

#include "CoreMinimal.h"
#include "AbilitySystemInterface.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GameFramework/PlayerState.h"
#include "Itemization/InventoryProviderInterface.h"
#include "World/Entity/MythicEntityId.h"
#include "MythicPlayerState.generated.h"

/** Native authority edge fired once a save-backed PlayerCharacter-domain identity is ready for pawn presentation. */
DECLARE_MULTICAST_DELEGATE_OneParam(FOnMythicPlayerEntityIdentityReady,
                                    const FMythicEntityId &);

/** Fires wherever the admin bit lands: on authority in the stamp, on the owning client in the rep notify. */
DECLARE_MULTICAST_DELEGATE_OneParam(FOnMythicSessionAdminChanged, bool /*bSessionAdmin*/);

class UMythicAttributeSet_Life;
class UMythicAttributeSet_Offense;
class UMythicAttributeSet_Proficiencies;

class UMythicAttributeSet_Utility;
class UMythicAttributeSet_Defense;
class UMythicAttributeSet_Survival;
class UMythicSurvivalComponent;
class UMythicFactionStandingComponent;
class UMythicNarrativeStateComponent;
class UMythicQuestJournalComponent;
class UMythicStatLedgerComponent;
class UMythicAchievementComponent;
class UMythicUnlockComponent;
class UMythicRuneComponent;
class UMythicSkillComponent;
class UMythicCodexComponent;
class UMythicRenownComponent;
class UMythicMountRosterComponent;
class UMythicDialogueComponent;
class UMythicAcquaintanceComponent;
class UMythicDossierComponent;
class UMythicTradeContractComponent;
class UMythicAffixApplicationComponent;
class UMythicHarvestReceiptLedgerComponent;
class UMythicHarvestRewardEscrowComponent;
class UMythicEntityActionGrantComponent;
class UMythicEntityCombatPresentationComponent;
class UMythicEntityViewerKnowledgeComponent; // Owner-private presentation knowledge boundary.
UCLASS()
class MYTHIC_API AMythicPlayerState : public APlayerState, public IAbilitySystemInterface, public IInventoryProviderInterface {
    GENERATED_BODY()

protected:
    /** Authoritative player Ability System Component that owns attributes, abilities, effects, and gameplay tags. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Replicated, Category = "Ability System")
    TObjectPtr<UMythicAbilitySystemComponent> MythicAbilitySystemComponent;

    /**
     * Authoritative permanent equipment-affix composer and cross-item stacking owner. Clients receive GAS values
     * plus the owner-only base/equipment split required by the data-driven stat sheet.
     */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Ability System|Affixes")
    TObjectPtr<UMythicAffixApplicationComponent> AffixApplicationComponent;

    // Default Gameplay Effects - Can also be used to initialize attributes.
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Effects")
    TArray<TSubclassOf<UGameplayEffect>> DefaultGameplayEffects;

    // Life attributes
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Replicated, Category = "Ability System", Replicated)
    UMythicAttributeSet_Life *LifeAttributes;

    // Offense attributes
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Replicated, Category = "Ability System", Replicated)
    UMythicAttributeSet_Offense *OffenseAttributes;

    // Defense attributes
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Replicated, Category = "Ability System", Replicated)
    UMythicAttributeSet_Defense *DefenseAttributes;

    // Utility attributes
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Replicated, Category = "Ability System", Replicated)
    UMythicAttributeSet_Utility *UtilityAttributes;


    // Proficiency attributes
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Replicated, Category = "Ability System", Replicated)
    UMythicAttributeSet_Proficiencies *ProficiencyAttributes;

    // Survival attributes (Nourishment/Hydration/Warmth/Wetness). Auto-registered on the ASC like the other sets;
    // replicated COND_OwnerOnly (only the owning player needs their own survival needs — co-op perf-safe).
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Replicated, Category = "Ability System")
    UMythicAttributeSet_Survival *SurvivalAttributes;

    // Per-player survival-needs driver (server-authoritative; ONE repeating timer, no Tick). Reads the existing weather/
    // hazard tags; applies threshold GEs. Whole tick early-outs when the master switch is off (default = today's behaviour).
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Survival")
    TObjectPtr<UMythicSurvivalComponent> SurvivalComponent;

    // Per-player faction standing (replicated component; drives NPC attitude toward this player).
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Faction")
    TObjectPtr<UMythicFactionStandingComponent> FactionStanding;

    // Per-player narrative ledger (replicated component; earned story tags driving tag-gated branching). Mirrors the
    // FactionStanding component — server-authoritative, replicated COND_OwnerOnly.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Narrative")
    TObjectPtr<UMythicNarrativeStateComponent> NarrativeState;

    // Per-player quest journal (replicated component) — the Storyline>Quest>Task aggregation/state machine. Reads task
    // states from the ObjectiveTracker (on the controller), rolls them into per-quest states, grants quest/outcome/arc
    // rewards + tags. Server-authoritative, replicated COND_OwnerOnly (mirrors the ledger).
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Narrative")
    TObjectPtr<UMythicQuestJournalComponent> QuestJournal;


    // Per-player META-PROGRESSION stat ledger (replicated COND_OwnerOnly component; server-authoritative lifetime
    // Stat.* counters). Mirrors the FactionStanding/Narrative components — created in the ctor, persisted via
    // FSerializedCharacterData::StatCounters. Achievements + the tag-unlock engine ride on it.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Progression")
    TObjectPtr<UMythicStatLedgerComponent> StatLedger;

    // Per-player ACHIEVEMENTS (replicated COND_OwnerOnly component; server-authoritative unlocked-achievement tag set).
    // Rides on the stat ledger + narrative ledger — created in the ctor beside StatLedger, persisted via
    // FSerializedCharacterData::UnlockedAchievements. Event-driven; unlocks mirror into the narrative ledger + feed the
    // unlock engine.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Progression")
    TObjectPtr<UMythicAchievementComponent> Achievements;

    // Per-player TAG-UNLOCK ENGINE (replicated component; server-authoritative granted title/cosmetic tags + applied
    // rules + active title). Created in the ctor beside StatLedger, persisted via FSerializedCharacterData
    // (GrantedUnlockTags / AppliedUnlockRules / ActiveTitle). Turns earned tags/achievements into concrete unlocks.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Progression")
    TObjectPtr<UMythicUnlockComponent> Unlocks;

    // Per-player RUNE SOCKETS (replicated COND_OwnerOnly component; server-authoritative equipped runes + unlocked
    // slot count, and the ability grant/clear that rides each socket). Created in the ctor beside Unlocks, whose
    // GrantPerkSlot effect opens sockets two through four.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Progression")
    TObjectPtr<UMythicRuneComponent> Runes;

    // Per-player SKILL SLOTS (replicated COND_OwnerOnly component; server-authoritative equipped skills + unlocked
    // slot count, and the ability grant/clear that binds each slot to its input tag). Created in the ctor beside
    // Runes, whose sibling GrantSkillSlot effect on the unlock engine opens slot two.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Progression")
    TObjectPtr<UMythicSkillComponent> Skills;

    // Per-player CODEX (replicated COND_OwnerOnly component; server-authoritative bestiary kill/encounter records +
    // discovered glossary terms). Mirrors the StatLedger/Narrative components — created in the ctor, persisted via
    // FSerializedCharacterData::CodexBestiary/CodexTerms. Content (lore/art/thresholds) resolves client-side through
    // UMythicCodexRegistry; only PROGRESS lives here.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Knowledge")
    TObjectPtr<UMythicCodexComponent> Codex;

    // Per-player RENOWN (replicated COND_OwnerOnly component; server-authoritative scoped-reputation values + the
    // global aggregate). Mirrors the StatLedger/Narrative components — created in the ctor, persisted via
    // FSerializedCharacterData::RenownEntries/GlobalRenown. Tier crossings mirror Renown.* story tags into the
    // narrative ledger (feeding the unlock rules) and grant authored tier payloads.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Progression")
    TObjectPtr<UMythicRenownComponent> Renown;

    // Per-player MOUNT ROSTER (replicated COND_OwnerOnly component; server-authoritative tamed-mount records + active
    // selection + whistle-summon/stash verbs). Mirrors the StatLedger/Perk components — created in the ctor, persisted
    // via FSerializedCharacterData::MountRoster/ActiveMountId. Lives on the PlayerState (not the do-not-edit PC) so the
    // whistle RPC rides an owned, replicated component.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Mounts")
    TObjectPtr<UMythicMountRosterComponent> MountRoster;

    // Per-player DIALOGUE SESSION (replicated COND_OwnerOnly component; server-authoritative branching-conversation
    // state — resolves an NPC's authored graph, gates nodes/choices on the narrative ledger's story tags, applies
    // choice consequences: tags/rewards/quest offers). Created in the ctor like every sibling component — the ROBUST
    // replication path (a runtime AddComponent'd replicated component was the recon fallback; the ctor is editable, so
    // the default-subobject path that all 15 other components already prove out is the right one). Session-only state:
    // nothing persists (story CONSEQUENCES persist via the narrative ledger).
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Narrative")
    TObjectPtr<UMythicDialogueComponent> DialogueComponent;

    // Per-player ACQUAINTANCE/GRUDGE ledger (replicated COND_OwnerOnly component; server-authoritative per-NPC warmth
    // relations, LRU-bounded). NPCs remember THIS player: fed by dialogue opens / kills (vendor trades documented),
    // read by the dialogue warmth pseudo-tags + the dossier. Created in the ctor like every sibling; persisted via
    // FSerializedCharacterData::NpcRelations.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Acquaintance")
    TObjectPtr<UMythicAcquaintanceComponent> Acquaintance;

    // Per-player NPC DOSSIER codex (replicated COND_OwnerOnly component; server-authoritative per-notable-NPC records:
    // times met, deeds, last warmth, death + killer). The player-scoped Chronicle counterpart — created in the ctor
    // beside Acquaintance (whose relation feed it rides), persisted via FSerializedCharacterData::NpcDossiers.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Acquaintance")
    TObjectPtr<UMythicDossierComponent> Dossier;

    // Per-player TRADE CONTRACTS (WAVE O; replicated COND_OwnerOnly component; server-authoritative accepted delivery
    // contracts + the Accept/Abandon/Deliver RPCs). Lives on the PlayerState — deliberately NOT the do-not-edit PC —
    // like the MountRoster sibling; persisted via FSerializedCharacterData::TradeContracts.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Trading")
    TObjectPtr<UMythicTradeContractComponent> TradeContracts;

    /** Native authority-only receipt ledger persisted with this exact character; it is never replicated or BP-owned. */
    UPROPERTY()
    TObjectPtr<UMythicHarvestReceiptLedgerComponent> HarvestReceiptLedger;

    /** Native authority-only deterministic item mailbox persisted atomically with this character and inventory. */
    UPROPERTY()
    TObjectPtr<UMythicHarvestRewardEscrowComponent> HarvestRewardEscrow;

    /**
     * Owner-only contextual entity action grants projected from authoritative dialogue, quest, service, rescue, and
     * LivingWorld rules. Subjects never replicate viewer-private opportunities globally.
     */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "World Presentation|Context Actions")
    TObjectPtr<UMythicEntityActionGrantComponent> EntityActionGrants;

    /**
     * Ephemeral owner-only combat reads classified by authority for exact presentation embodiments. This contains only
     * viewer-safe threat bands and separately permissioned combat metadata; it is never written to character saves.
     */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "World Presentation|Combat")
    TObjectPtr<UMythicEntityCombatPresentationComponent> EntityCombatPresentation;

    /**
     * Owner-only recognition and learned entity knowledge. Durable dossiers use private typed identities while
     * Blueprint receives only immutable, viewer-safe snapshots for exact presentation embodiments.
     */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "World Presentation|Entity Knowledge")
    TObjectPtr<UMythicEntityViewerKnowledgeComponent> EntityViewerKnowledge;

    /**
     * Canonical save-slot CharacterID loaded for this player. It replicates only to its owning connection; unrelated
     * clients must never receive a stable cross-session correlation key. Empty means persistence is not ready.
     */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Replicated, Category = "Identity")
    FString PersistentCharacterId;

    uint32 CharacterKeyRevision = 0;

    /**
     * Whether this player may change session rules. Presentation only: the settings page dims rows on it, while the
     * rule RPC re-reads the server copy, so a client that flips its own bit still gets refused.
     */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, ReplicatedUsing = OnRep_SessionAdmin, Category = "Identity")
    bool bSessionAdmin = false;

    UFUNCTION()
    void OnRep_SessionAdmin();

    /** Private save-backed typed identity; no reflection or replication may expose it to clients or Blueprint. */
    FMythicEntityId PersistentEntityId;

    AMythicPlayerState();

public:
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Appearance")
    TObjectPtr<class UMythicAppearanceComponent> AppearanceComponent;

    /** Only the owning player can request a wake hour. The server chooses if and when the world moves. */
    UFUNCTION(Server, Reliable)
    void ServerSleepUntil(int32 WakeHour);

    UFUNCTION(Server, Reliable)
    void ServerWakeUp();

    virtual UAbilitySystemComponent *GetAbilitySystemComponent() const override;
    UMythicAbilitySystemComponent *GetMythicAbilitySystemComponent() const;

    /** Returns the authoritative component that owns persistent item-affix effects and stacking winners. */
    UFUNCTION(BlueprintPure, Category = "Ability System|Affixes")
    UMythicAffixApplicationComponent *GetAffixApplicationComponent() const { return AffixApplicationComponent; }

    // Per-player faction standing store (server-authoritative; replicated to owner).
    UFUNCTION(BlueprintPure, Category = "Faction")
    UMythicFactionStandingComponent *GetFactionStanding() const { return FactionStanding; }

    // Per-player narrative ledger (server-authoritative; replicated to owner). Earned story tags; feeds tag-gated
    // objective/dialogue branching and persists via the character save (FSerializedCharacterData::StoryTags).
    UFUNCTION(BlueprintPure, Category = "Narrative")
    UMythicNarrativeStateComponent *GetNarrativeState() const { return NarrativeState; }

    // Per-player quest journal (server-authoritative; replicated to owner). The quest/storyline state machine.
    UFUNCTION(BlueprintPure, Category = "Narrative")
    UMythicQuestJournalComponent *GetQuestJournal() const { return QuestJournal; }


    // Per-player survival-needs driver (server-authoritative). The survival attribute set it drives lives on the ASC.
    UFUNCTION(BlueprintPure, Category = "Survival")
    UMythicSurvivalComponent *GetSurvivalComponent() const { return SurvivalComponent; }

    // Per-player meta-progression stat ledger (server-authoritative; replicated to owner). Lifetime Stat.* counters;
    // persists via the character save (FSerializedCharacterData::StatCounters).
    UFUNCTION(BlueprintPure, Category = "Progression")
    UMythicStatLedgerComponent *GetStatLedgerComponent() const { return StatLedger; }

    // Per-player achievements (server-authoritative; replicated to owner). Unlocked-achievement tags; persists via the
    // character save (FSerializedCharacterData::UnlockedAchievements).
    UFUNCTION(BlueprintPure, Category = "Progression")
    UMythicAchievementComponent *GetAchievementComponent() const { return Achievements; }

    // Per-player tag-unlock engine (server-authoritative; granted set replicated to owner, active title to all peers).
    // Persists via the character save (GrantedUnlockTags / AppliedUnlockRules / ActiveTitle).
    UFUNCTION(BlueprintPure, Category = "Progression")
    UMythicUnlockComponent *GetUnlockComponent() const { return Unlocks; }

    // Per-player rune sockets (server-authoritative; replicated to owner). Equipped runes + the unlocked slot count;
    // the unlock engine's GrantPerkSlot effect calls GrantSlot() on it.
    UFUNCTION(BlueprintPure, Category = "Progression")
    UMythicRuneComponent *GetRuneComponent() const { return Runes; }

    // Per-player skill slots (server-authoritative; replicated to owner). Equipped skills + the unlocked slot count;
    // the unlock engine's GrantSkillSlot effect calls GrantSlot() on it.
    UFUNCTION(BlueprintPure, Category = "Progression")
    UMythicSkillComponent *GetSkillComponent() const { return Skills; }

    // Per-player codex (server-authoritative; replicated to owner). Bestiary kill/encounter records + discovered
    // glossary terms; persists via the character save (CodexBestiary / CodexTerms).
    UFUNCTION(BlueprintPure, Category = "Knowledge")
    UMythicCodexComponent *GetCodexComponent() const { return Codex; }

    // Per-player renown (server-authoritative; replicated to owner). Scoped reputation + global aggregate; persists
    // via the character save (RenownEntries / GlobalRenown).
    UFUNCTION(BlueprintPure, Category = "Progression")
    UMythicRenownComponent *GetRenownComponent() const { return Renown; }

    // Per-player mount roster (server-authoritative; replicated to owner). Tamed-mount records + the active selection;
    // persists via the character save (MountRoster / ActiveMountId).
    UFUNCTION(BlueprintPure, Category = "Mounts")
    UMythicMountRosterComponent *GetMountRosterComponent() const { return MountRoster; }

    // Per-player dialogue session (server-authoritative; current node replicated to owner). The NPC BP's interact hook
    // calls GetDialogueComponent()->ServerStartDialogue(NPC); the dialogue WBP binds its OnDialogueNodeChanged/Ended.
    UFUNCTION(BlueprintPure, Category = "Narrative")
    UMythicDialogueComponent *GetDialogueComponent() const { return DialogueComponent; }

    // Per-player acquaintance/grudge ledger (server-authoritative; replicated to owner). Per-NPC warmth relations;
    // persists via the character save (NpcRelations).
    UFUNCTION(BlueprintPure, Category = "Acquaintance")
    UMythicAcquaintanceComponent *GetAcquaintanceComponent() const { return Acquaintance; }

    // Per-player NPC dossier codex (server-authoritative; replicated to owner). Persists via the character save
    // (NpcDossiers). A dossier UI binds GetDossiers()/OnDossiersChanged.
    UFUNCTION(BlueprintPure, Category = "Acquaintance")
    UMythicDossierComponent *GetDossierComponent() const { return Dossier; }

    // Per-player trade contracts (WAVE O; server-authoritative; replicated to owner). Accepted delivery contracts +
    // the Accept/Abandon/Deliver RPCs; persists via the character save (TradeContracts).
    UFUNCTION(BlueprintPure, Category = "Trading")
    UMythicTradeContractComponent *GetTradeContractComponent() const { return TradeContracts; }

    UMythicHarvestReceiptLedgerComponent *GetHarvestReceiptLedger() const {
        return HarvestReceiptLedger;
    }

    UMythicHarvestRewardEscrowComponent *GetHarvestRewardEscrow() const {
        return HarvestRewardEscrow;
    }

    /** Returns the owner-only contextual action grant transport used by the local nameplate and interaction surfaces. */
    UFUNCTION(BlueprintPure, Category = "World Presentation|Context Actions")
    UMythicEntityActionGrantComponent *GetEntityActionGrantComponent() const { return EntityActionGrants; }

    /** Returns the ephemeral owner-private combat presentation channel used by the local contextual nameplate. */
    UFUNCTION(BlueprintPure, Category = "World Presentation|Combat")
    UMythicEntityCombatPresentationComponent *GetEntityCombatPresentationComponent() const {
        return EntityCombatPresentation;
    }

    /** Returns the owner-only recognition and learned-knowledge boundary used by contextual nameplates and Inspect. */
    UFUNCTION(BlueprintPure, Category = "World Presentation|Entity Knowledge")
    UMythicEntityViewerKnowledgeComponent *GetEntityViewerKnowledgeComponent() const {
        return EntityViewerKnowledge;
    }

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override;

    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

    void SetPersistentCharacterId(const FString &InCharacterId);

    /**
     * Installs the save-backed canonical PlayerCharacter identity on authority. Conflicting replacements fail closed;
     * the value is never derived from CharacterID, player index, display name, or an actor/object name.
     */
    bool AuthoritySetPersistentEntityId(const FMythicEntityId &InEntityId, const FTransform *SavedLocation = nullptr);

    const FTransform *GetLoginTransform() const { return LoginTransform.Get(); }
    void FinishArrival() { LoginTransform.Reset(); }

    /** Returns the private typed player identity to native authority systems; invalid means character load is pending. */
    const FMythicEntityId &GetPersistentEntityId() const {
        return PersistentEntityId;
    }

    /** Native readiness edge used by the possessed pawn to prepare one fresh public presentation embodiment. */
    FOnMythicPlayerEntityIdentityReady &OnPersistentEntityIdentityReady() {
        return PersistentEntityIdentityReady;
    }

    /** Returns the stable character identifier used by persistence; empty until character data has been assigned. */
    UFUNCTION(BlueprintPure, Category = "Identity")
    const FString &GetPersistentCharacterId() const { return PersistentCharacterId; }
    uint32 GetCharacterKeyRevision() const { return CharacterKeyRevision; }

    /**
     * Returns the live registry key: the persistent character id after load, otherwise a session-only fallback.
     * Persistent gameplay transactions must separately require GetPersistentCharacterId to be non-empty.
     */
    UFUNCTION(BlueprintPure, Category = "Identity")
    FString GetCanonicalPlayerKey() const;

    static FString ResolveCanonicalPlayerKey(const FString &PersistentId, int32 SessionPlayerId);

    UFUNCTION(BlueprintPure, Category = "Identity")
    bool IsSessionAdmin() const { return bSessionAdmin; }

    /** Authority stamp from the GameMode resolver; recomputed on every login and travel, never cached elsewhere. */
    void AuthoritySetSessionAdmin(bool bInSessionAdmin);

    FOnMythicSessionAdminChanged OnSessionAdminChangedNative;

    virtual TConstArrayView<UMythicInventoryComponent *> GetInventoryView() const override;
    virtual UMythicInventoryComponent *GetEquipmentInventory() const override;
    virtual UAbilitySystemComponent *GetSchematicsASC() const override;
    virtual UMythicInventoryComponent *GetInventoryForItemType(const FGameplayTag &ItemType) const override;

private:
    friend struct FSerializedCharacterData;
    // A character may be loaded and saved between connections without ever having an inventory.
    bool bAwaitingStarterInventory = false;
    TUniquePtr<FTransform> LoginTransform;
    FOnMythicPlayerEntityIdentityReady PersistentEntityIdentityReady;
};
