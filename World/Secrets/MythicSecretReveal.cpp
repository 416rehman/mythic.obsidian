
#include "World/Secrets/MythicSecretReveal.h"

#include "World/Secrets/MythicSecretTypes.h"
#include "Settings/MythicKnowledgeSettings.h"
#include "World/Secrets/MythicTags_Secrets.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Narrative/MythicNarrativeStateComponent.h"
#include "Knowledge/MythicCodexComponent.h"
#include "Progression/MythicStatLedgerComponent.h"
#include "GAS/MythicCombatComponent.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "GameFramework/Pawn.h"

bool FMythicSecretReveal::CanRevealSecret(const APlayerController *PC, const FMythicSecretDef &Def) {
    if (!PC || !UMythicKnowledgeSettings::Get().bSecretsEnabled) return false;
    const auto *Player = PC->GetPlayerState<AMythicPlayerState>();
    const auto *Narrative = Player ? Player->GetNarrativeState() : nullptr;
    if (!Narrative) return false;
    const auto &Tags = Narrative->GetOwnedTags();
    return FMythicSecretRules::CanReveal(Def.FoundTag.IsValid() && Tags.HasTagExact(Def.FoundTag), Def.RequireCondition, Tags);
}

bool FMythicSecretReveal::TryRevealSecret(APlayerController *PC, const FMythicSecretDef &Def, const FVector &RevealLocation) {
    if (!PC || !PC->HasAuthority() || !CanRevealSecret(PC, Def)) return false;
    auto *PS = PC->GetPlayerState<AMythicPlayerState>();
    auto *Narrative = PS->GetNarrativeState();

    // Reward callbacks can synchronously reach the same interaction.
    if (Def.FoundTag.IsValid()) Narrative->ServerSetStoryTag(Def.FoundTag);
    Def.Rewards.Give(PC, true, 0, RevealLocation);

    if (Def.LoreTermTag.IsValid()) {
        if (UMythicCodexComponent *Codex = PS->GetCodexComponent()) {
            Codex->ServerDiscoverTerm(Def.LoreTermTag);
        }
    }

    if (Def.AchievementStoryTag.IsValid()) {
        Narrative->ServerSetStoryTag(Def.AchievementStoryTag);
    }

    if (UMythicStatLedgerComponent *Ledger = PS->GetStatLedgerComponent()) {
        Ledger->RecordStat(TAG_Stat_Secrets_Found, 1);
    }

    if (UMythicCombatComponent *ASC = PS->GetCombatComponent()) {
        FGameplayCueParameters CueParams;
        CueParams.Location = RevealLocation.IsZero() && PC->GetPawn() ? PC->GetPawn()->GetActorLocation() : RevealLocation;
        CueParams.Instigator = PC->GetPawn();
        const FGameplayTag CueTag = Def.RevealCueTag.IsValid() ? Def.RevealCueTag : TAG_GameplayCue_World_SecretRevealed;
        ASC->ExecuteGameplayCueMulticast(CueTag, CueParams);
    }

    if (auto *Finder = Cast<AMythicPlayerController>(PC)) {
        FMythicHudNotice Notice;
        Notice.Kind = EMythicNoticeKind::Dialogue;
        Notice.Text = Def.FoundText.IsEmpty() ? UMythicKnowledgeSettings::Get().SecretFoundText : Def.FoundText;
        Finder->ClientRaiseHudNotice(Notice);
    }

    auto *Living = PC->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    if (const auto *Grid = Living ? Living->GetTerritoryGrid() : nullptr) {
        FMythicWorldEvent Find;
        Find.EventTag = TAG_LivingWorld_Event_Secret_Found;
        Find.CategoryFlags = EMythicEventCategory::Environment;
        Find.PerpEntityId = PS->GetPersistentEntityId();
        Find.Cell = Grid->WorldToCell(RevealLocation);
        Find.PrimaryFaction = Grid->GetDominantFaction(Find.Cell);
        Living->SubmitWorldEvent(Find);
    }

    return true;
}
