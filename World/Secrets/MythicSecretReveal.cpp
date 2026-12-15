
#include "World/Secrets/MythicSecretReveal.h"

#include "World/Secrets/MythicSecretTypes.h"
#include "Settings/MythicKnowledgeSettings.h"
#include "World/Secrets/MythicTags_Secrets.h"
#include "Player/MythicPlayerState.h"
#include "Narrative/MythicNarrativeStateComponent.h"
#include "Knowledge/MythicCodexComponent.h"
#include "Progression/MythicStatLedgerComponent.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"

bool FMythicSecretReveal::CanRevealSecret(const APlayerController *PC, const FMythicSecretDef &Def) {
    if (!PC || !GetDefault<UMythicKnowledgeSettings>()->bSecretsEnabled) return false;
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

    if (UMythicAbilitySystemComponent *ASC = PS->GetMythicAbilitySystemComponent()) {
        FGameplayCueParameters CueParams;
        CueParams.Location = RevealLocation.IsZero() && PC->GetPawn() ? PC->GetPawn()->GetActorLocation() : RevealLocation;
        CueParams.Instigator = PC->GetPawn();
        const FGameplayTag CueTag = Def.RevealCueTag.IsValid() ? Def.RevealCueTag : TAG_GameplayCue_World_SecretRevealed;
        ASC->ExecuteGameplayCueMulticast(CueTag, CueParams);
    }

    return true;
}
