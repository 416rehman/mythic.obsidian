#include "GAS/Cues/MythicHeldCue.h"

#include "GAS/MythicCombatComponent.h"

void FMythicHeldCue::Show(const UMythicCombatComponent &Character) {
    auto *Next = Character.GetAvatarActor();
    if (!Next || Body == Next) return;
    Body = Next;
    Character.PlayCue(Cue, EGameplayCueEvent::WhileActive, Parameters);
}

void FMythicHeldCue::PostReplicatedAdd(const FMythicHeldCues &List) {
    if (const auto *Character = List.Character.Get()) Show(*Character);
}

void FMythicHeldCue::PreReplicatedRemove(const FMythicHeldCues &List) {
    if (const auto *Character = List.Character.Get()) Character->PlayCue(Cue, EGameplayCueEvent::Removed, Parameters);
}
