#include "CharacterData.h"
#include "Character/Appearance/MythicAppearanceComponent.h"
#include "Misc/ScopeExit.h"
#include "Input/MythicQuickUseComponent.h"
#include "Input/MythicControlsComponent.h"
#include "Input/MythicTraversalComponent.h"
#include "Mythic/Mythic.h"
#include "Mythic/Player/MythicPlayerState.h"
#include "Mythic/Itemization/InventoryProviderInterface.h"
#include "Mythic/Itemization/Inventory/MythicInventoryComponent.h"
#include "Mythic/Itemization/Inventory/MythicItemInstance.h"
#include "Mythic/Player/Proficiency/ProficiencyComponent.h"
#include "Mythic/Player/MythicPlayerController.h"
#include "Mythic/Player/MythicFactionStandingComponent.h"
#include "Mythic/Narrative/MythicNarrativeStateComponent.h"
#include "Mythic/Narrative/MythicQuestJournalComponent.h"
#include "Progression/MythicStatLedgerComponent.h"
#include "Progression/MythicAchievementComponent.h"
#include "Progression/MythicUnlockComponent.h"
#include "Progression/Runes/MythicRuneComponent.h"
#include "Progression/Skills/MythicSkillComponent.h"
#include "Knowledge/MythicCodexComponent.h"
#include "Mythic/GAS/Progression/MythicRenownComponent.h"
#include "Mythic/GAS/Mounts/MythicMountRosterComponent.h"
#include "Mythic/World/LivingWorld/Acquaintance/MythicAcquaintanceComponent.h"
#include "Mythic/World/LivingWorld/Chronicle/MythicDossierComponent.h"
#include "Mythic/World/Entity/MythicEntityViewerKnowledgeComponent.h"
#include "Mythic/World/Trading/MythicTradeContractComponent.h"
#include "Mythic/World/LivingWorld/LivingWorldTypes.h"
#include "Mythic/Objectives/ObjectiveTracker.h"
#include "Mythic/World/Harvesting/MythicHarvestReceiptLedgerComponent.h"
#include "Mythic/World/Harvesting/MythicHarvestRewardEscrowComponent.h"
#include "Mythic/World/Harvesting/MythicHarvestRewardOutboxSubsystem.h"
#include "Mythic/World/Harvesting/MythicHarvestWorldSubsystem.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"

AMythicPlayerState *FSerializedCharacterData::ResolveCharacterPlayer(AActor *Actor) {
    if (const APlayerController *Controller = Cast<APlayerController>(Actor)) {
        return Controller->GetPlayerState<AMythicPlayerState>();
    }
    return Cast<AMythicPlayerState>(Actor);
}

const AMythicPlayerState *FSerializedCharacterData::ResolveCharacterPlayer(const AActor *Actor) {
    return ResolveCharacterPlayer(const_cast<AActor *>(Actor));
}

namespace {
    void ResolveCharacterActors(AActor *InActor, APlayerState *&OutPS, APlayerController *&OutPC) {
        OutPS = FSerializedCharacterData::ResolveCharacterPlayer(InActor);
        OutPC = Cast<APlayerController>(InActor);
        if (OutPS && !OutPC) {
            OutPC = OutPS->GetPlayerController();
        }
    }
}

bool FSerializedCharacterData::CaptureInventories(AActor *InventoryOwner) {
    Inventories.Reset();
    if (IInventoryProviderInterface *InvProvider = Cast<IInventoryProviderInterface>(InventoryOwner)) {
        const auto InventoryComponents = InvProvider->GetInventorySnapshot();
        UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Serialize: Found %d inventory components"), InventoryComponents.Num());

        const FGuid InventorySaveGuid = FGuid::NewGuid();
        for (int32 InventoryIndex = 0; InventoryIndex < InventoryComponents.Num(); ++InventoryIndex) {
            UMythicInventoryComponent *InventoryComp = InventoryComponents[InventoryIndex];
            if (IsValid(InventoryComp)) {
                FSerializedInventoryData InvData;
                FMythicInventoryRestoreContext SaveContext;
                SaveContext.SaveGameGuid = InventorySaveGuid;
                SaveContext.StableContainerId = FString::Printf(
                    TEXT("character/inventory/%d"), InventoryIndex);
                if (!FSerializedInventoryData::Serialize(InventoryComp, InvData, SaveContext)) {
                    UE_LOG(MythSaveLoad, Error,
                           TEXT("SerializedCharacterData::Serialize: inventory %d failed atomically"),
                           InventoryIndex);
                    return false;
                }
                Inventories.Add(MoveTemp(InvData));
            }
        }
    }
    else {
        UE_LOG(MythSaveLoad, Warning, TEXT("SerializedCharacterData::Serialize: SourceActor does not implement IInventoryProviderInterface!"));
    }

    bStartingLoadoutPending = false;
    return true;
}

bool FSerializedCharacterData::Serialize(AActor *SourceActor, FSerializedCharacterData &OutData) {
    if (!SourceActor) {
        UE_LOG(MythSaveLoad, Error, TEXT("SerializedCharacterData::Serialize: Invalid SourceActor"));
        return false;
    }

    APlayerState *PS = nullptr;
    APlayerController *PC = nullptr;
    ResolveCharacterActors(SourceActor, PS, PC);
    if (!PS) {
        UE_LOG(MythSaveLoad, Error,
               TEXT("SerializedCharacterData::Serialize: %s resolves to no player, so its save would have no identity"),
               *GetNameSafe(SourceActor));
        return false;
    }
    OutData.AppearanceStamp={}; OutData.AppearanceRecipe={}; OutData.bHasAppearanceRecipe=false;
    if (PS) if (auto* Appearance=PS->FindComponentByClass<UMythicAppearanceComponent>()) {
        if (!Appearance->CanCaptureSave()) return false;
        OutData.bHasAppearanceRecipe=Appearance->HasPersonalRecipe();
        OutData.AppearanceRecipe=Appearance->GetState().Recipe;
        OutData.AppearanceStamp=Appearance->CaptureSaveStamp();
    }
    if (UMythicInventoryComponent::IsOwnerUseInProgress(PC ? static_cast<AActor*>(PC):SourceActor)) return false;
    if (PC) if (auto* Quick=PC->FindComponentByClass<UMythicQuickUseComponent>()) { OutData.SelectedHealingItem=Quick->GetSelected(true); OutData.SelectedUtilityItem=Quick->GetSelected(false); }
    AActor *ProfHost = PC ? static_cast<AActor *>(PC) : SourceActor;
    AActor *InvHost = PC ? static_cast<AActor *>(PC) : SourceActor;

    if (PS) {
        OutData.CharacterName = PS->GetPlayerName();
    }

    if (PC) {
        if (const APawn *Pawn = PC->GetPawn()) {
            OutData.SavedTransform = Pawn->GetActorTransform();
            OutData.bHasSavedTransform = true;
        }
    }

    UProficiencyComponent *ProfComp = nullptr;
    UObjectiveTracker *Tracker = nullptr;
    if (AMythicPlayerController *MythicPC = Cast<AMythicPlayerController>(PC)) {
        ProfComp = MythicPC->GetProficiencyComponent();
        Tracker = MythicPC->GetObjectiveTracker();
    }
    else {
        ProfComp = ProfHost->FindComponentByClass<UProficiencyComponent>();
        Tracker = ProfHost->FindComponentByClass<UObjectiveTracker>();
    }

    if (ProfComp) {
        UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Serialize: Found ProficiencyComponent, serializing %d proficiencies..."),
               ProfComp->Proficiencies.Num());
        if (!FSerializedProficiencyHelper::Serialize(ProfComp, OutData.Proficiencies)) {
            UE_LOG(MythSaveLoad, Error,
                   TEXT("SerializedCharacterData::Serialize: proficiency graph rejected the save transaction."));
            return false;
        }
        UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Serialize: Serialized %d proficiencies"), OutData.Proficiencies.Num());
    }
    else {
        UE_LOG(MythSaveLoad, Warning, TEXT("SerializedCharacterData::Serialize: No ProficiencyComponent found!"));
    }

    if (Tracker) {
        Tracker->SaveObjectives(OutData.Objectives);
        UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Serialize: Serialized %d objectives"), OutData.Objectives.Num());
    }

    if (const AMythicPlayerState *MythPS = Cast<AMythicPlayerState>(PS)) {
        const FMythicEntityId &PlayerEntityId =
            MythPS->GetPersistentEntityId();
        if (!PlayerEntityId.IsValid()
            || PlayerEntityId.GetDomain()
                   != EMythicEntityDomain::PlayerCharacter) {
            UE_LOG(MythSaveLoad, Error,
                   TEXT("SerializedCharacterData::Serialize: canonical player entity identity is not ready"));
            return false;
        }
        OutData.PlayerEntityId = PlayerEntityId;

        if (const UMythicFactionStandingComponent *Faction = MythPS->GetFactionStanding()) {
            for (const FMythicFactionStandingEntry &Entry : Faction->GetStandings()) {
                if (FSerializedFactionStandingHelper::ShouldPersist(Entry.Faction.Index, Entry.Value)) {
                    FSerializedFactionStandingData &Out = OutData.FactionStandings.AddDefaulted_GetRef();
                    Out.FactionIndex = Entry.Faction.Index;
                    Out.Value = Entry.Value;
                }
            }
            UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Serialize: Serialized %d faction standings"),
                   OutData.FactionStandings.Num());
        }

        if (const UMythicNarrativeStateComponent *Narrative = MythPS->GetNarrativeState()) {
            OutData.StoryTags = Narrative->GetOwnedTags().GetGameplayTagArray();
            UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Serialize: Serialized %d story tags"),
                   OutData.StoryTags.Num());
        }

        if (const UMythicStatLedgerComponent *Ledger = MythPS->GetStatLedgerComponent()) {
            OutData.StatCounters = Ledger->GetCharacterCounters();
            UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Serialize: Serialized %d stat counters"),
                   OutData.StatCounters.Num());
        }

        if (const UMythicAchievementComponent *Achievements = MythPS->GetAchievementComponent()) {
            OutData.UnlockedAchievements = Achievements->GetUnlockedAchievements();
            UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Serialize: Serialized %d unlocked achievements"),
                   OutData.UnlockedAchievements.Num());
        }

        if (const UMythicUnlockComponent *Unlocks = MythPS->GetUnlockComponent()) {
            OutData.GrantedUnlockTags = Unlocks->GetGrantedUnlockTags();
            OutData.AppliedUnlockRules = Unlocks->GetAppliedUnlockRules();
            OutData.ActiveTitle = Unlocks->GetActiveTitleTag();
            UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Serialize: Serialized %d unlock tags (%d applied rules)"),
                   OutData.GrantedUnlockTags.Num(), OutData.AppliedUnlockRules.Num());
        }

        if (const UMythicRuneComponent *RuneComp = MythPS->GetRuneComponent()) {
            for (const TSoftObjectPtr<UMythicRuneDefinition> &Rune : RuneComp->GetEquippedRunes()) {
                OutData.EquippedRunes.Add(Rune.ToSoftObjectPath());
            }
            OutData.UnlockedRuneSlots = RuneComp->GetUnlockedSlots();
            OutData.RuneRolls = RuneComp->GetRuneRolls();
            UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Serialize: Serialized %d rune sockets (%d open, %d roll sets)"),
                   OutData.EquippedRunes.Num(), OutData.UnlockedRuneSlots, OutData.RuneRolls.Num());
        }

        if (const UMythicSkillComponent *SkillComp = MythPS->GetSkillComponent()) {
            for (const TSoftObjectPtr<UMythicSkillDefinition> &Skill : SkillComp->GetEquippedSkillsForSave()) {
                OutData.EquippedSkills.Add(Skill.ToSoftObjectPath());
            }
            OutData.SkillProgress = SkillComp->GetSkillProgress();
            OutData.AbilityCooldowns = SkillComp->CaptureAbilityCooldowns();
            OutData.SkillModifierCapacity = SkillComp->GetModifierCapacity();
            UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Serialize: Serialized %d skill slots, %d levelled skills (%d modifiers at once)"),
                   OutData.EquippedSkills.Num(), OutData.SkillProgress.Num(),
                   OutData.SkillModifierCapacity);
        }

        if (const UMythicCodexComponent *CodexComp = MythPS->GetCodexComponent()) {
            OutData.CodexBestiary = CodexComp->GetAllBestiaryRecords();
            OutData.CodexTerms = CodexComp->GetDiscoveredTerms().GetGameplayTagArray();
            UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Serialize: Serialized %d bestiary records, %d codex terms"),
                   OutData.CodexBestiary.Num(), OutData.CodexTerms.Num());
        }

        if (const UMythicRenownComponent *RenownComp = MythPS->GetRenownComponent()) {
            OutData.RenownEntries = RenownComp->GetRenownEntries();
            OutData.GlobalRenown = RenownComp->GetGlobalRenown();
            UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Serialize: Serialized %d renown scopes (global %.1f)"),
                   OutData.RenownEntries.Num(), OutData.GlobalRenown);
        }

        if (const UMythicMountRosterComponent *Mounts = MythPS->GetMountRosterComponent()) {
            OutData.MountRoster = Mounts->GetRoster();
            OutData.ActiveMountId = Mounts->GetActiveMountId();
            UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Serialize: Serialized %d mounts (active %s)"),
                   OutData.MountRoster.Num(), *OutData.ActiveMountId.ToString(EGuidFormats::Short));
        }

        if (const UMythicAcquaintanceComponent *Acquaintance = MythPS->GetAcquaintanceComponent()) {
            OutData.NpcRelations = Acquaintance->GetRelations();
        }
        if (const UMythicDossierComponent *DossierComp = MythPS->GetDossierComponent()) {
            OutData.NpcDossiers = DossierComp->GetDossiers();
        }
        if (const UMythicEntityViewerKnowledgeComponent *ViewerKnowledge =
                MythPS->GetEntityViewerKnowledgeComponent()) {
            OutData.EntityKnowledgeDossiers =
                ViewerKnowledge->GetLearnedDossiersForSave();
        }
        if (OutData.NpcRelations.Num() > 0 || OutData.NpcDossiers.Num() > 0) {
            UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Serialize: Serialized %d NPC relations, %d dossiers"),
                   OutData.NpcRelations.Num(), OutData.NpcDossiers.Num());
        }

        if (const UMythicTradeContractComponent *Trade = MythPS->GetTradeContractComponent()) {
            OutData.TradeContracts = Trade->GetContracts();
            if (OutData.TradeContracts.Num() > 0) {
                UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Serialize: Serialized %d trade contracts"),
                       OutData.TradeContracts.Num());
            }
        }

        if (const UMythicQuestJournalComponent *Journal = MythPS->GetQuestJournal()) {
            Journal->GetSerializableJournal(OutData.QuestJournal, OutData.ActiveStorylines, OutData.CompletedStorylines);
            if (OutData.QuestJournal.Num() > 0 || OutData.ActiveStorylines.Num() > 0 || OutData.CompletedStorylines.Num() > 0) {
                UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Serialize: Serialized %d journal quests, %d active / %d completed storylines"),
                       OutData.QuestJournal.Num(), OutData.ActiveStorylines.Num(), OutData.CompletedStorylines.Num());
            }
        }
    }

    if (!OutData.CaptureInventories(InvHost)) return false;
    if (const auto *Player = Cast<AMythicPlayerState>(PS); Player && Player->bAwaitingStarterInventory) {
        if (!OutData.Inventories.IsEmpty()) return false;
        OutData.bStartingLoadoutPending = true;
    }

    if (const AMythicPlayerState *MythPS =
            Cast<AMythicPlayerState>(PS)) {
        const UMythicHarvestReceiptLedgerComponent *ReceiptLedger =
            MythPS->GetHarvestReceiptLedger();
        FName ReceiptDiagnostic;
        if (!ReceiptLedger
            || !ReceiptLedger->BuildSaveSnapshot(
                OutData.HarvestReceiptLedger, ReceiptDiagnostic)) {
            UE_LOG(MythSaveLoad, Error,
                   TEXT("SerializedCharacterData::Serialize: harvest receipt ledger rejected snapshot (%s)"),
                   *ReceiptDiagnostic.ToString());
            return false;
        }
        const UMythicHarvestRewardEscrowComponent *RewardEscrow =
            MythPS->GetHarvestRewardEscrow();
        FName EscrowDiagnostic;
        if (!RewardEscrow
            || !RewardEscrow->BuildSaveSnapshot(
                OutData.HarvestItemEscrow, EscrowDiagnostic)
            || !FMythicHarvestItemEscrowSaveV1::ValidateReceiptBinding(
                OutData.HarvestItemEscrow,
                OutData.HarvestReceiptLedger, EscrowDiagnostic)) {
            UE_LOG(MythSaveLoad, Error,
                   TEXT("SerializedCharacterData::Serialize: harvest item escrow rejected snapshot (%s)"),
                   *EscrowDiagnostic.ToString());
            return false;
        }
    }


    OutData.DataVersion = CurrentCharacterSaveVersion;
    for (const auto& Inventory:OutData.Inventories) OutData.AppearanceStamp.Items.Append(Inventory.AppearanceStamps);

    UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Serialize: Serialized character '%s'"), *OutData.CharacterName);
    return true;
}

bool FSerializedCharacterData::Deserialize(AActor *TargetActor, const FSerializedCharacterData &InData) {
    if (!TargetActor) {
        UE_LOG(MythSaveLoad, Error, TEXT("SerializedCharacterData::Deserialize: Invalid TargetActor"));
        return false;
    }

    if (!TargetActor->HasAuthority()) {
        UE_LOG(MythSaveLoad, Warning, TEXT("SerializedCharacterData::Deserialize: ignored on non-authority actor [%s]"),
               *GetNameSafe(TargetActor));
        return false;
    }

    APlayerState *PS = nullptr;
    APlayerController *PC = nullptr;
    ResolveCharacterActors(TargetActor, PS, PC);
    if (!PS) {
        UE_LOG(MythSaveLoad, Error,
               TEXT("SerializedCharacterData::Deserialize: %s resolves to no player to restore the character onto"),
               *GetNameSafe(TargetActor));
        return false;
    }
    const TWeakObjectPtr<UMythicAppearanceComponent> Appearance=PS?PS->FindComponentByClass<UMythicAppearanceComponent>():nullptr;
    bool bAppearanceRestored=false;
    if (Appearance.IsValid()) Appearance->BeginRestore();
    ON_SCOPE_EXIT { if (!bAppearanceRestored && Appearance.IsValid()) Appearance->FinishRestore(nullptr,false); };
    if (UMythicInventoryComponent::IsOwnerUseInProgress(PC ? static_cast<AActor*>(PC):TargetActor)) return false;

    if (!InData.HarvestReceiptLedger.WorldWatermarks.IsEmpty()) {
        UWorld *World = TargetActor->GetWorld();
        UMythicHarvestWorldSubsystem *HarvestWorld = World
            ? World->GetSubsystem<UMythicHarvestWorldSubsystem>() : nullptr;
        UMythicHarvestRewardOutboxSubsystem *HarvestOutbox = World
            ? World->GetSubsystem<
                UMythicHarvestRewardOutboxSubsystem>() : nullptr;
        const FGuid ActiveEpoch = HarvestWorld
            ? HarvestWorld->GetWorldEpoch() : FGuid();
        for (const FMythicSavedHarvestReceiptWorldWatermarkV1 &Watermark :
             InData.HarvestReceiptLedger.WorldWatermarks) {
            if (Watermark.WorldEpoch == ActiveEpoch
                && (!HarvestOutbox
                    || HarvestOutbox->GetLastIssuedWorldSnapshotSequence()
                        < Watermark.MinimumAcceptedSnapshotSequence)) {
                UE_LOG(MythSaveLoad, Error,
                       TEXT("SerializedCharacterData::Deserialize: active world snapshot predates compacted harvest receipts"));
                return false;
            }
        }
    }
    // Transient movement belongs to the pre-restore pawn, never to the saved
    // transform. Cancel only that owner's native traversal before identity/pose
    // mutation; a released jump key may still have an admitted mantle in flight.
    const TWeakObjectPtr<AActor> RestoreTarget(TargetActor);
    const TWeakObjectPtr<APlayerController> RestoreController(PC);
    const TWeakObjectPtr<APlayerState> RestoreState(PS);
    const TWeakObjectPtr<APawn> RestorePawn(PC ? PC->GetPawn() : nullptr);
    const bool bHadRestorePawn = RestorePawn.IsValid();
    const auto* InitialMythPS = Cast<AMythicPlayerState>(PS);
    const FMythicEntityId InitialEntity = InitialMythPS
        ? InitialMythPS->GetPersistentEntityId() : FMythicEntityId();
    const auto StillOwnsRestore = [&]() {
        if (!RestoreTarget.IsValid() || (PS && !RestoreState.IsValid())) return false;
        if (PC && (!RestoreController.IsValid() || (bHadRestorePawn && !RestorePawn.IsValid()) || PC->PlayerState != RestoreState.Get()
            || PC->GetPawn() != RestorePawn.Get()
            || (RestorePawn.IsValid() && RestorePawn->GetController() != PC))) return false;
        const auto* CurrentMythPS = Cast<AMythicPlayerState>(RestoreState.Get());
        return !InitialMythPS || (CurrentMythPS && CurrentMythPS->GetPersistentEntityId() == InitialEntity);
    };
    if (PC && PC->IsLocalController()) {
        if (auto* Controls = PC->FindComponentByClass<UMythicControlsComponent>()) Controls->CancelHeldInput();
    }
    if (!StillOwnsRestore()) return false;
    if (auto* Pawn = RestorePawn.Get()) {
        if (auto* Traversal = Pawn->FindComponentByClass<UMythicTraversalComponent>()) Traversal->CancelTraversal();
    }
    // Closing local UI or ending a montage can synchronously change possession
    // or persistent identity. Do not apply this payload to the replacement owner.
    if (!StillOwnsRestore()) return false;

    AActor *ProfHost = PC ? static_cast<AActor *>(PC) : TargetActor;
    AActor *InvHost = PC ? static_cast<AActor *>(PC) : TargetActor;

    if (AMythicPlayerState *MythPS = Cast<AMythicPlayerState>(PS)) {
        const FTransform *Login = InData.bHasSavedTransform && !bHadRestorePawn && PC ? &InData.SavedTransform : nullptr;
        if (!MythPS->AuthoritySetPersistentEntityId(InData.PlayerEntityId, Login)) {
            UE_LOG(MythSaveLoad, Error,
                   TEXT("SerializedCharacterData::Deserialize: invalid or conflicting canonical player entity identity"));
            return false;
        }
    }

    // SetPlayerName forces a network update, even if the manifest already supplied the same name.
    if (!InData.CharacterName.IsEmpty() && !PS->GetPlayerName().Equals(InData.CharacterName, ESearchCase::CaseSensitive)) {
        PS->SetPlayerName(InData.CharacterName);
    }

    if (InData.bHasSavedTransform && RestorePawn.IsValid() && PC->GetPawn() == RestorePawn.Get()) {
        RestorePawn->SetActorTransform(InData.SavedTransform, false, nullptr, ETeleportType::TeleportPhysics);
    }

    UProficiencyComponent *ProfComp = nullptr;
    UObjectiveTracker *Tracker = nullptr;
    if (AMythicPlayerController *MythicPC = Cast<AMythicPlayerController>(PC)) {
        ProfComp = MythicPC->GetProficiencyComponent();
        Tracker = MythicPC->GetObjectiveTracker();
    }
    else {
        ProfComp = ProfHost->FindComponentByClass<UProficiencyComponent>();
        Tracker = ProfHost->FindComponentByClass<UObjectiveTracker>();
    }

    if (ProfComp) {
        if (!FSerializedProficiencyHelper::Deserialize(ProfComp, InData.Proficiencies)) {
            UE_LOG(MythSaveLoad, Error,
                   TEXT("SerializedCharacterData::Deserialize: proficiency payload rejected atomically."));
            return false;
        }
        ProfComp->ApplyLoadedProficiencies();
        UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Deserialize: Restored %d proficiencies"), ProfComp->Proficiencies.Num());
    }

    if (Tracker) {
        Tracker->RestoreObjectives(InData.Objectives);
    }

    if (AMythicPlayerState *MythPS = Cast<AMythicPlayerState>(PS)) {
        UMythicAchievementComponent *AchievementsToRestore = MythPS->GetAchievementComponent();
        UMythicUnlockComponent *UnlocksToRestore = MythPS->GetUnlockComponent();
        if (UMythicSkillComponent* Skills = MythPS->GetSkillComponent()) Skills->SetRestoring(true);
        if (AchievementsToRestore) {
            AchievementsToRestore->SetRestoring(true);
        }
        if (UnlocksToRestore) {
            UnlocksToRestore->SetRestoring(true);
        }

        if (UMythicFactionStandingComponent *Faction = MythPS->GetFactionStanding()) {
            for (const FSerializedFactionStandingData &Data : InData.FactionStandings) {
                FMythicFactionId Id;
                Id.Index = Data.FactionIndex;
                Faction->SetStanding(Id, Data.Value);
            }
            UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Deserialize: Restored %d faction standings"),
                   InData.FactionStandings.Num());
        }

        if (UMythicNarrativeStateComponent *Narrative = MythPS->GetNarrativeState()) {
            for (const FGameplayTag &Tag : InData.StoryTags) {
                Narrative->ServerSetStoryTag(Tag);
            }
            UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Deserialize: Restored %d story tags"),
                   InData.StoryTags.Num());
        }

        if (UMythicStatLedgerComponent *Ledger = MythPS->GetStatLedgerComponent()) {
            Ledger->RestoreCharacterCounters(InData.StatCounters);
            UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Deserialize: Restored %d stat counters"),
                   InData.StatCounters.Num());
        }

        if (UMythicCodexComponent *CodexComp = MythPS->GetCodexComponent()) {
            CodexComp->RestoreCodex(InData.CodexBestiary, InData.CodexTerms);
            UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Deserialize: Restored %d bestiary records, %d codex terms"),
                   InData.CodexBestiary.Num(), InData.CodexTerms.Num());
        }

        if (UMythicRenownComponent *RenownComp = MythPS->GetRenownComponent()) {
            RenownComp->RestoreRenown(InData.RenownEntries, InData.GlobalRenown);
            UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Deserialize: Restored %d renown scopes (global %.1f)"),
                   InData.RenownEntries.Num(), InData.GlobalRenown);
        }

        if (UMythicMountRosterComponent *Mounts = MythPS->GetMountRosterComponent()) {
            Mounts->RestoreRoster(InData.MountRoster, InData.ActiveMountId);
            UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Deserialize: Restored %d mounts"),
                   InData.MountRoster.Num());
        }

        if (UMythicAcquaintanceComponent *Acquaintance = MythPS->GetAcquaintanceComponent()) {
            Acquaintance->RestoreRelations(InData.NpcRelations);
        }
        if (UMythicDossierComponent *DossierComp = MythPS->GetDossierComponent()) {
            DossierComp->RestoreDossiers(InData.NpcDossiers);
        }
        if (UMythicEntityViewerKnowledgeComponent *ViewerKnowledge =
                MythPS->GetEntityViewerKnowledgeComponent()) {
            ViewerKnowledge->AuthorityRestoreLearnedDossiers(
                InData.EntityKnowledgeDossiers);
        }
        if (InData.NpcRelations.Num() > 0 || InData.NpcDossiers.Num() > 0) {
            UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Deserialize: Restored %d NPC relations, %d dossiers"),
                   InData.NpcRelations.Num(), InData.NpcDossiers.Num());
        }

        if (UMythicTradeContractComponent *Trade = MythPS->GetTradeContractComponent()) {
            Trade->RestoreContracts(InData.TradeContracts);
            if (InData.TradeContracts.Num() > 0) {
                UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Deserialize: Restored %d trade contracts"),
                       InData.TradeContracts.Num());
            }
        }

        if (UMythicQuestJournalComponent *Journal = MythPS->GetQuestJournal()) {
            Journal->RestoreQuests(InData.QuestJournal, InData.ActiveStorylines, InData.CompletedStorylines);
            if (InData.QuestJournal.Num() > 0 || InData.ActiveStorylines.Num() > 0 || InData.CompletedStorylines.Num() > 0) {
                UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Deserialize: Restored %d journal quests, %d active / %d completed storylines"),
                       InData.QuestJournal.Num(), InData.ActiveStorylines.Num(), InData.CompletedStorylines.Num());
            }
        }

        if (AchievementsToRestore) {
            AchievementsToRestore->RestoreUnlockedAchievements(InData.UnlockedAchievements);
            AchievementsToRestore->SetRestoring(false);
            UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Deserialize: Restored %d unlocked achievements"),
                   InData.UnlockedAchievements.Num());
        }
        if (UnlocksToRestore) {
            UnlocksToRestore->RestoreUnlockState(InData.GrantedUnlockTags, InData.AppliedUnlockRules, InData.ActiveTitle);
            UnlocksToRestore->SetRestoring(false);
            UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Deserialize: Restored %d unlock tags (%d applied rules)"),
                   InData.GrantedUnlockTags.Num(), InData.AppliedUnlockRules.Num());
        }

        // Last, after the story/achievement/unlock ledgers above: IsRuneUnlocked reads all three, so a rune gated on a
        // deed the player has actually earned would otherwise be dropped as unearned.
        UMythicRuneComponent *RuneComp = MythPS->GetRuneComponent();
        if (RuneComp) {
            // Before the sockets: a re-granted rune reads its numbers as it activates.
            RuneComp->RestoreRuneRolls(InData.RuneRolls);
            UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Deserialize: Restored %d rune roll sets"), InData.RuneRolls.Num());
        }
        if (RuneComp && InData.UnlockedRuneSlots > 0) {
            TArray<TSoftObjectPtr<UMythicRuneDefinition>> SavedRunes;
            SavedRunes.Reserve(InData.EquippedRunes.Num());
            for (const FSoftObjectPath &RunePath : InData.EquippedRunes) {
                SavedRunes.Emplace(RunePath);
            }
            RuneComp->RestoreRunes(SavedRunes, InData.UnlockedRuneSlots);
            UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Deserialize: Restored %d rune sockets (%d open)"),
                   InData.EquippedRunes.Num(), InData.UnlockedRuneSlots);
        }

        // Beside the runes, and for the same reason: IsSkillUnlocked reads the achievement, unlock and story ledgers
        // restored above, so a skill gated on an earned deed would otherwise be dropped as unearned.
        UMythicSkillComponent *SkillComp = MythPS->GetSkillComponent();
        if (SkillComp) {
            SkillComp->RestoreSkillProgress(InData.SkillProgress, FMath::Max(1,InData.SkillModifierCapacity));
            SkillComp->RestoreAbilityCooldowns(InData.AbilityCooldowns);
        }
        if (SkillComp) {
            TArray<TSoftObjectPtr<UMythicSkillDefinition>> SavedSkills;
            SavedSkills.Reserve(InData.EquippedSkills.Num());
            for (const FSoftObjectPath &SkillPath : InData.EquippedSkills) {
                SavedSkills.Emplace(SkillPath);
            }
            SkillComp->RestoreSkills(MoveTemp(SavedSkills));
        }

        if (SkillComp) SkillComp->SetRestoring(false);
    }

    UMythicStatLedgerComponent *LedgerToGuard = nullptr;
    if (AMythicPlayerState *LedgerPS = Cast<AMythicPlayerState>(PS)) {
        LedgerToGuard = LedgerPS->GetStatLedgerComponent();
    }
    if (LedgerToGuard) {
        LedgerToGuard->SetRestoring(true);
    }

    bool bInventoriesRestored = true;
    auto *Player = CastChecked<AMythicPlayerState>(PS);
    auto *Inventory = Player->GetEquipmentInventory();
    Player->bAwaitingStarterInventory = InData.bStartingLoadoutPending && !Inventory;
    if (InData.bStartingLoadoutPending) {
        bInventoriesRestored = InData.Inventories.IsEmpty()
            && (!Inventory || Inventory->TryGrantStartingLoadout(GetTypeHash(InData.PlayerEntityId)));
    } else if (IInventoryProviderInterface *InvProvider = Cast<IInventoryProviderInterface>(InvHost)) {
        const auto InventoryComponents = InvProvider->GetInventorySnapshot();
        for (int32 i = 0; i < InventoryComponents.Num() && i < InData.Inventories.Num(); ++i) {
            if (IsValid(InventoryComponents[i])) {
                bInventoriesRestored &= FSerializedInventoryData::Deserialize(
                    InventoryComponents[i], InData.Inventories[i]);
            }
        }
    }

    if (LedgerToGuard) {
        LedgerToGuard->SetRestoring(false);
        LedgerToGuard->ResyncCurrencyBaseline();
    }

    if (!bInventoriesRestored) {
        UE_LOG(MythSaveLoad, Error,
               TEXT("Could not restore the saved inventory or issue the starting loadout"));
        return false;
    }

    if (AMythicPlayerState *MythPS = Cast<AMythicPlayerState>(PS)) {
        UMythicHarvestReceiptLedgerComponent *ReceiptLedger =
            MythPS->GetHarvestReceiptLedger();
        FName ReceiptDiagnostic;
        if (!ReceiptLedger
            || !ReceiptLedger->RestoreSaveSnapshot(
                InData.HarvestReceiptLedger, ReceiptDiagnostic)) {
            UE_LOG(MythSaveLoad, Error,
                   TEXT("SerializedCharacterData::Deserialize: harvest receipt ledger rejected restore (%s)"),
                   *ReceiptDiagnostic.ToString());
            return false;
        }
        UMythicHarvestRewardEscrowComponent *RewardEscrow =
            MythPS->GetHarvestRewardEscrow();
        FName EscrowDiagnostic;
        if (!RewardEscrow
            || !RewardEscrow->RestoreSaveSnapshot(
                InData.HarvestItemEscrow, EscrowDiagnostic)) {
            UE_LOG(MythSaveLoad, Error,
                   TEXT("SerializedCharacterData::Deserialize: harvest item escrow rejected restore (%s)"),
                   *EscrowDiagnostic.ToString());
            return false;
        }
    }


    // New deeds can already be satisfied by a mature save. Reconcile only after
    // every reward-bearing store has loaded, so rewards are not overwritten by
    // the remaining restore. Persisted deed identities prevent reward replay.
    if (AMythicPlayerState* MythPS=Cast<AMythicPlayerState>(PS)) {
        if (auto* Achievements=MythPS->GetAchievementComponent()) Achievements->ReconcileSatisfiedAchievements();
        if (auto* Skills=MythPS->GetSkillComponent()) Skills->ReconcilePrerequisites();
    }
    UE_LOG(MythSaveLoad, Log, TEXT("SerializedCharacterData::Deserialize: Applied character '%s'"), *InData.CharacterName);
    if (PC) if (auto* Quick=PC->FindComponentByClass<UMythicQuickUseComponent>()) Quick->RestoreSelections(InData.SelectedHealingItem,InData.SelectedUtilityItem);
    if (Appearance.IsValid()) Appearance->FinishRestore(InData.bHasAppearanceRecipe?&InData.AppearanceRecipe:nullptr,true);
    bAppearanceRestored=true;
    return true;
}
