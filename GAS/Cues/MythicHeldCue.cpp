#include "GAS/Cues/MythicHeldCue.h"

#include "GAS/MythicCombatComponent.h"
#include "NiagaraComponent.h"
#include "System/MythicAssetManager.h"

void FMythicHeldCue::Show(const UMythicCombatComponent &Character) {
    auto *Next = Character.GetAvatarActor();
    if (!Next || Body == Next) return;
    Hide();
    Body = Next;
    Particles = UMythicCueDefinition::Play(Cue, *Next, Parameters, true);
}

void FMythicHeldCue::Hide() {
    auto *Shown = Particles.Get();
    Particles.Reset();
    if (!Shown) return;
    if (const auto *Definition = UMythicAssetManager::Get().FindCue(Cue)) Definition->Stop(*Shown);
}

void FMythicHeldCue::PostReplicatedAdd(const FMythicHeldCues &List) {
    if (const auto *Character = List.Character.Get()) Show(*Character);
}

void FMythicHeldCue::PreReplicatedRemove(const FMythicHeldCues &) {
    Hide();
}
