#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "SavedInventory.h"
#include "SavedProficiency.h"
#include "SavedObjective.h"
#include "SavedQuestJournal.h"
#include "SavedFactionStanding.h"
#include "Progression/MythicStatCounterTypes.h"
#include "Progression/Runes/MythicRuneComponent.h"
#include "Progression/Skills/MythicSkillProgressTypes.h"
#include "Knowledge/MythicCodexTypes.h"
#include "GAS/Progression/MythicRenownTypes.h"
#include "GAS/Mounts/MythicMountTypes.h"
#include "World/Trading/MythicTradeContractTypes.h"
#include "World/LivingWorld/Acquaintance/MythicAcquaintanceTypes.h"
#include "World/LivingWorld/Chronicle/MythicDossierComponent.h"
#include "World/Entity/MythicEntityViewerKnowledgeTypes.h"
#include "World/Harvesting/MythicHarvestReceiptTypes.h"
#include "World/Harvesting/MythicHarvestRewardEscrowTypes.h"
#include "Input/MythicQuickUseComponent.h"
#include "Character/Appearance/MythicAppearanceTypes.h"
#include "CharacterData.generated.h"

class AMythicPlayerState;

/**
 * Bump on any change to the character save format. Nothing is migrated: a save of an older version is replaced by a new
 * character, and a newer version is refused and left on disk for the build that wrote it.
 */
constexpr int32 CurrentCharacterSaveVersion = 25;

USTRUCT(BlueprintType)
struct FSerializedCharacterData {
    GENERATED_BODY()

    UPROPERTY(BlueprintReadWrite)
    int32 DataVersion = 0;

    UPROPERTY(BlueprintReadWrite)
    FString CharacterID;

    UPROPERTY(BlueprintReadWrite)
    FString CharacterName;

    /**
     * Private canonical identity of this player character across respawns and sessions. It is generated once at
     * character creation, never derived from CharacterID/name/player index, and never replicated to other clients.
     */
    UPROPERTY()
    FMythicEntityId PlayerEntityId;

    UPROPERTY(BlueprintReadWrite)
    TArray<FSerializedInventoryData> Inventories;
    UPROPERTY(BlueprintReadWrite) FMythicAppearanceRecipe AppearanceRecipe;
    /** False when the player never chose a look; the restore then uses the catalog default. */
    UPROPERTY() bool bHasAppearanceRecipe = false;
    /** In-memory capture receipt, excluded from disk checksums and save content. */
    FMythicAppearanceSaveStamp AppearanceStamp;

    /** Native authority-owned cumulative harvest receipts captured atomically with inventory, progression, and quests. */
    UPROPERTY()
    FMythicHarvestReceiptLedgerSaveV1 HarvestReceiptLedger;

    /** Deterministic item entitlements accepted from the world and waiting on inventory space. */
    UPROPERTY()
    FMythicHarvestItemEscrowSaveV1 HarvestItemEscrow;

    UPROPERTY(BlueprintReadWrite)
    TArray<FSerializedProficiencyData> Proficiencies;

    // Per-player quest/objective progress (definition asset + count + completed). Persists the otherwise session-only
    // UObjectiveTracker so a reload doesn't wipe in-progress and completed quests.
    UPROPERTY(BlueprintReadWrite)
    TArray<FSerializedObjectiveData> Objectives;

    // Per-player faction reputation (faction DB index + standing). Persists the otherwise session-only
    // UMythicFactionStandingComponent::Standings so reputation survives a reload. Only valid, non-neutral entries are
    // stored (FSerializedFactionStandingHelper::ShouldPersist). Empty for pre-FactionStandings saves â†’ no-op on load.
    UPROPERTY(BlueprintReadWrite)
    TArray<FSerializedFactionStandingData> FactionStandings;

    // Per-player narrative story tags (earned Story.*/Choice.*/Outcome.*/Faction.Sided.* tags). Persists the otherwise
    // session-only UMythicNarrativeStateComponent so a reload preserves branching choices. Snapshotted from
    // GetOwnedTags() on save and reapplied via ServerSetStoryTag on load. Empty for pre-StoryTags saves â†’ no-op on load.
    UPROPERTY(BlueprintReadWrite)
    TArray<FGameplayTag> StoryTags;

    // Per-player lifetime meta-progression Stat.* counters. Persists the otherwise session-only
    // UMythicStatLedgerComponent character counters (kills, deaths, gold earned, discoveries, quests, deeds, ...) so a
    // reload preserves progress toward achievements/unlocks. Snapshotted from GetCharacterCounters() on save and
    // restored via RestoreCharacterCounters (which guards bIsRestoring) on load. Empty for pre-StatLedger saves ->
    // no-op on load. Mirrors the StoryTags/SlottedPerks save+restore precedent. Account counters are NOT persisted
    // (account persistence deferred).
    UPROPERTY(BlueprintReadWrite)
    TArray<FMythicStatCounter> StatCounters;

    // Per-player unlocked ACHIEVEMENT tags. Persists UMythicAchievementComponent::UnlockedAchievements so a reload keeps
    // earned achievements (and does NOT re-give their rewards â€” restore is guarded). The mirrored achievement tags also
    // live in StoryTags (they are stamped into the narrative ledger on unlock), so branching keys stay consistent. Empty
    // for pre-achievements saves â†’ no-op on load.
    UPROPERTY(BlueprintReadWrite)
    FGameplayTagContainer UnlockedAchievements;

    // Per-player granted TITLE/COSMETIC tags (the tag-unlock engine's GrantTitle/GrantCosmetic effects). Persists
    // UMythicUnlockComponent::GrantedUnlockTags. Empty for pre-unlocks saves â†’ no-op on load.
    UPROPERTY(BlueprintReadWrite)
    FGameplayTagContainer GrantedUnlockTags;

    // Stable ids of the unlock rules already applied â€” so a rule never re-applies (or re-gives its reward) across a
    // reload. Persists UMythicUnlockComponent::AppliedUnlockRules. Empty for pre-unlocks saves â†’ no-op on load.
    UPROPERTY(BlueprintReadWrite)
    TArray<FGameplayTag> AppliedUnlockRules;

    // The player's selected active title (a subset of GrantedUnlockTags). Persists UMythicUnlockComponent::ActiveTitle.
    // Invalid for pre-unlocks saves â†’ no active title on load.
    UPROPERTY(BlueprintReadWrite)
    FGameplayTag ActiveTitle;

    // Per-player codex bestiary progress (archetype key + kill count + encountered flag). Persists the otherwise
    // session-only UMythicCodexComponent::Bestiary so creature intel tiers survive a reload. Snapshotted from
    // GetAllBestiaryRecords() on save, restored via RestoreCodex (guarded by bIsRestoring â€” no re-toast) on load.
    // Empty for pre-Codex saves â†’ no-op on load. Mirrors the StatCounters save+restore precedent.
    UPROPERTY(BlueprintReadWrite)
    TArray<FMythicBestiaryRecord> CodexBestiary;

    // Per-player discovered glossary terms (Codex.Term.* tags). Same component/precedent as CodexBestiary.
    UPROPERTY(BlueprintReadWrite)
    TArray<FGameplayTag> CodexTerms;

    // Per-player scoped RENOWN values (+ the global aggregate). Persists the otherwise session-only
    // UMythicRenownComponent so long-horizon reputation survives a reload. Keyed on stable scope TAGS (never faction DB
    // indices). Restored by DIRECT assignment (RestoreRenown) â€” no tier re-fires, no reward re-gives; the mirrored
    // Renown.* story tags replay through the StoryTags restore above.
    UPROPERTY(BlueprintReadWrite)
    TArray<FMythicRenownEntry> RenownEntries;

    UPROPERTY(BlueprintReadWrite)
    float GlobalRenown = 0.0f;

    // Per-player MOUNT ROSTER (tamed-mount records) + the active whistle selection. Persists the otherwise
    // session-only UMythicMountRosterComponent so tamed mounts survive a reload. Snapshotted from GetRoster()/
    // GetActiveMountId() on save, restored via RestoreRoster (empty = no-op, so pre-Mounts saves load cleanly; a
    // missing/invalid active id self-heals to the flagged/first record). Mirrors the StatCounters precedent. The
    // live summoned actor is NOT persisted â€” a mount is re-materialized from its record by the whistle (stateless).
    UPROPERTY(BlueprintReadWrite)
    TArray<FMythicMountRecord> MountRoster;

    UPROPERTY(BlueprintReadWrite)
    FGuid ActiveMountId;

    // Per-player NPC acquaintance/grudge ledger (per-NPC warmth relations, LRU-bounded). Persists the otherwise
    // session-only UMythicAcquaintanceComponent so NPCs still remember this player after a reload. Snapshotted from
    // GetRelations() on save, restored via RestoreRelations (empty = no-op, so pre-Acquaintance saves load cleanly).
    // Mirrors the MountRoster/StatCounters precedent.
    UPROPERTY(BlueprintReadWrite)
    TArray<FMythicNpcRelation> NpcRelations;

    // Per-player NPC dossiers (the player-scoped chronicle codex: times met, deeds, warmth, death + killer).
    // Persists the otherwise session-only UMythicDossierComponent. Same save+restore precedent as NpcRelations.
    UPROPERTY(BlueprintReadWrite)
    TArray<FMythicNpcDossier> NpcDossiers;

    /**
     * Durable per-player learned entity knowledge keyed by private FMythicEntityId. This native-only payload is the
     * replacement path for name-hash dossiers and never serializes ephemeral presentation handles.
     */
    UPROPERTY()
    TArray<FMythicEntityLearnedDossier> EntityKnowledgeDossiers;

    // Per-player TRADE CONTRACTS (Wave O: accepted, still-active delivery contracts). Persists the otherwise
    // session-only UMythicTradeContractComponent so a relief run survives a reload. Snapshotted from GetContracts()
    // on save, restored via RestoreContracts (empty = no-op, so pre-Trading saves load cleanly). Mirrors the
    // MountRoster precedent.
    UPROPERTY(BlueprintReadWrite)
    TArray<FMythicTradeContract> TradeContracts;

    // Per-player QUEST JOURNAL â€” every tracked quest (definition soft path + its rolled-up terminal/live state). Persists
    // the otherwise session-only UMythicQuestJournalComponent::Quests so a reload preserves the journal UI, keeps
    // completed arcs completed, and â€” critically â€” restores the terminal-state LATCH so ApplyQuestCompleted (rewards/XP/
    // loot) is NOT re-run for an already-completed quest. Snapshotted via GetSerializableJournal on save, restored via
    // RestoreQuests (empty = no-op, so pre-QuestJournal saves load cleanly). Mirrors the Objectives block above.
    UPROPERTY(BlueprintReadWrite)
    TArray<FSerializedQuestJournalEntry> QuestJournal;

    // Active storyline (arc) soft paths â€” the arcs currently being advanced. The runtime carries no separate per-arc
    // position (arc progress is implicit in each quest's restored State), so the soft path is the whole persistent record.
    UPROPERTY(BlueprintReadWrite)
    TArray<FSoftObjectPath> ActiveStorylines;

    // Completed storyline (arc) soft paths â€” arcs whose arc-completion rewards already fired. Restored so a finished arc
    // stays finished and never re-grants its arc rewards.
    UPROPERTY(BlueprintReadWrite)
    TArray<FSoftObjectPath> CompletedStorylines;

    // Per-player RUNE SOCKETS â€” the rune worn in each socket (definition soft path; a null entry is an empty socket, so
    // the array index is the slot index) plus how many sockets are open. Persists UMythicRuneComponent, whose SaveGame
    // flags are inert here (no component archive targets the PlayerState). Without this a reload strips every rune AND
    // leaves the sockets shut for good, because the GrantPerkSlot rules that opened them are latched in
    // AppliedUnlockRules and never re-fire. Restored via RestoreRunes, which re-grants each rune's passive ability.
    UPROPERTY(BlueprintReadWrite)
    TArray<FSoftObjectPath> EquippedRunes;

    UPROPERTY(BlueprintReadWrite)
    int32 UnlockedRuneSlots = 0;

    // Per-player RUNE ROLLS â€” the numbers rolled for every rune this character has ever socketed, keyed on the
    // definition rather than a socket so a rune keeps its roll while unequipped. Restored through RestoreRuneRolls
    // BEFORE RestoreRunes, because a re-granted rune reads its numbers as it activates.
    UPROPERTY(BlueprintReadWrite)
    TArray<FMythicRuneRollSet> RuneRolls;

    // Per-player SKILL SLOTS â€” the skill bound to each slot (definition soft path; a null entry is an empty slot, so
    // the array index is the slot index) plus how many slots are open. Persists UMythicSkillComponent, whose SaveGame
    // flags are inert here for the same reason the rune ones are. Restored via RestoreSkills, which re-grants each
    // skill's ability under that slot's input tag â€” restoring the array alone would leave filled slots whose keys do
    // nothing.
    UPROPERTY(BlueprintReadWrite)
    TArray<FSoftObjectPath> EquippedSkills;

    UPROPERTY(BlueprintReadWrite)
    int32 UnlockedSkillSlots = 0;

    UPROPERTY(BlueprintReadWrite) FMythicQuickUseKey SelectedHealingItem;
    UPROPERTY(BlueprintReadWrite) FMythicQuickUseKey SelectedUtilityItem;

    // Per-player SKILL GROWTH â€” one row per skill that has been levelled or has a modifier switched on, keyed on the
    // definition rather than a slot so a skill keeps its build while unequipped. Persists UMythicSkillComponent's
    // levels and active modifier IDs. Restored via RestoreSkillProgress, which re-runs the capacity and point
    // gates rather than trusting the file.
    UPROPERTY(BlueprintReadWrite)
    TArray<FMythicSkillProgress> SkillProgress;

    UPROPERTY(BlueprintReadWrite)
    TArray<FMythicAbilityCooldownSave> AbilityCooldowns;

    // How many modifiers one skill may carry at once.
    UPROPERTY(BlueprintReadWrite)
    int32 SkillModifierCapacity = 0;


    // Last world transform of the player's pawn, so a reload restores position and rotation instead of respawning
    // at the default PlayerStart.
    UPROPERTY(BlueprintReadWrite)
    FTransform SavedTransform = FTransform::Identity;

    UPROPERTY(BlueprintReadWrite)
    bool bHasSavedTransform = false;

    /**
     * The player a save or load acts for. Only a PlayerState or its controller qualifies, because those are the only
     * sources the character identity is captured from; a pawn would write a save with no identity.
     */
    static AMythicPlayerState *ResolveCharacterPlayer(AActor *Actor);

    static const AMythicPlayerState *ResolveCharacterPlayer(const AActor *Actor);

    /** Fails without writing OutData when SourceActor resolves to no player. */
    static bool Serialize(AActor *SourceActor, FSerializedCharacterData &OutData);

    /** Fails without touching any actor when TargetActor resolves to no player. */
    static bool Deserialize(AActor *TargetActor, const FSerializedCharacterData &InData);
};

