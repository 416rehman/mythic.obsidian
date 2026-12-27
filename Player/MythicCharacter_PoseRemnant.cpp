#include "MythicCharacter.h"
#include "Engine/World.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/Cues/MythicCue.h"

void AMythicCharacter::PublishAbilityPoseRemnant(const FMythicAbilityPoseRemnantEvent& Event,bool bCancel) {
    if (HasAuthority() && Event.HasValidKey() && Event.Avatar==this) MulticastAbilityPoseRemnant(Event,bCancel);
}

void AMythicCharacter::MulticastAbilityPoseRemnant_Implementation(FMythicAbilityPoseRemnantEvent Event,bool bCancel) {
    if (Event.Avatar!=this) return;
    if (auto* World=GetWorld(); World && World->GetNetMode()!=NM_DedicatedServer)
        if (auto* Remnants=World->GetSubsystem<UMythicAbilityPoseRemnantSubsystem>()) Remnants->Receive(Event,bCancel);
}

void AMythicCharacter::PublishAbilityCue(FGameplayTag Cue,const FMythicCueParameters& Parameters) {
    if (HasAuthority() && Cue.IsValid()) MulticastAbilityCue(Cue,Parameters);
}

void AMythicCharacter::MulticastAbilityCue_Implementation(FGameplayTag Cue,FMythicCueParameters Parameters) {
    if (GetNetMode()!=NM_DedicatedServer && Cue.IsValid())
        UMythicCueDefinition::Play(Cue,*this,Parameters);
}
