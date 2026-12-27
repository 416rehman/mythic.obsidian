#include "GAS/MythicEffectContext.h"

#include "GAS/MythicTags_GAS.h"

#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicTagComponent.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "Progression/Runes/MythicRuneDefinition.h"
#include "Progression/Skills/MythicSkillDefinition.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "Itemization/Inventory/Fragments/Passive/TalentFragment.h"
#include "World/Entity/MythicEntityPresentationComponent.h"

#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicEffectContext)

FMythicTerminalKill FMythicTerminalKill::Capture(AActor *Source, AActor *Victim) {
    FMythicTerminalKill Kill;
    Kill.Source = Source;
    Kill.Victim = Victim;
    if (Victim) {
        Kill.Location = Victim->GetActorLocation();
        Kill.VictimId = UMythicCombatRelationshipLibrary::ResolveEntityId(Victim);
        if (auto *Presentation = Victim->FindComponentByClass<UMythicEntityPresentationComponent>()) {
            Kill.Presentation = Presentation;
            Kill.Instance = Presentation->GetPresentationInstance();
        }
    }
    Kill.bHostile = UMythicCombatRelationshipLibrary::IsHostileForAbilityEffects(Source, Victim);
    return Kill;
}

bool FMythicTerminalKill::IsSameVictim(const AActor *Target) const {
    if (!IsValid(Target) || Victim.Get() != Target) {
        return false;
    }
    const auto *Current = Target->FindComponentByClass<UMythicEntityPresentationComponent>();
    if (!Current) {
        return Presentation.IsExplicitlyNull();
    }
    if (Current != Presentation.Get()) {
        return false;
    }
    const FMythicEntityPresentationInstance CurrentInstance = Current->GetPublicIdentitySnapshot().Instance;
    return !CurrentInstance.IsValid() || CurrentInstance == Instance;
}

FMythicEffectContextHandle FMythicEffectContextHandle::Make() {
    return FMythicEffectContextHandle(MakeShared<FMythicEffectContext>());
}

FMythicEffectContextHandle FMythicEffectContextHandle::Duplicate() const {
    if (!Data) return {};
    const auto Copy = MakeShared<FMythicEffectContext>(*Data);
    // These belong to the one hit that is running now.
    Copy->MassParticipant = nullptr;
    Copy->MassSource = nullptr;
    Copy->MassTarget.Reset();
    Copy->PendingBuildups.Reset();
    Copy->TerminalKill = nullptr;
    Copy->TerminalKillEvent = nullptr;
    if (const auto *Hit = Data->GetHitResult()) Copy->AddHitResult(*Hit);
    return FMythicEffectContextHandle(Copy);
}

void FMythicEffectContextHandle::AddInstigator(AActor *Instigator, AActor *Causer) const {
    if (Data) Data->AddInstigator(Instigator, Causer);
}

void FMythicEffectContextHandle::AddSourceObject(const UObject *Source) const {
    if (Data) Data->AddSourceObject(Source);
}

void FMythicEffectContextHandle::AddHitResult(const FHitResult &Hit) const {
    if (Data) Data->AddHitResult(Hit);
}

AActor *FMythicEffectContextHandle::GetInstigator() const { return Data ? Data->GetInstigator() : nullptr; }
AActor *FMythicEffectContextHandle::GetEffectCauser() const { return Data ? Data->GetEffectCauser() : nullptr; }
UObject *FMythicEffectContextHandle::GetSourceObject() const { return Data ? Data->GetSourceObject() : nullptr; }
const FHitResult *FMythicEffectContextHandle::GetHitResult() const { return Data ? Data->GetHitResult() : nullptr; }

UMythicCombatComponent *FMythicEffectContext::FindSource(const FMythicEffectContextHandle &Handle) {
    const auto *Context = Handle.Get();
    return Context ? Context->GetSource() : nullptr;
}

void FMythicEffectContext::AddInstigator(AActor *InInstigator, AActor *InEffectCauser) {
    Instigator = InInstigator;
    EffectCauser = InEffectCauser;
    Character = UMythicCombatComponent::Find(InInstigator);
}

bool FMythicEffectContext::ReadSource(UMythicCombatComponent &Source, const FMythicStat &Stat,
        const FGameplayTagContainer &SourceTags, const FGameplayTagContainer &TargetTags, float &Value) const {
    return Source.ReadStat(Stat, SourceTags, TargetTags, Value, HitBases ? HitBases->Find(Stat) : nullptr);
}

const UPhysicalMaterial *FMythicEffectContext::GetPhysicalMaterial() const {
    if (const FHitResult *HitResultPtr = GetHitResult()) {
        return HitResultPtr->PhysMaterial.Get();
    }
    return nullptr;
}

bool FMythicEffectContext::IsSameSource(const FMythicEffectContext &A, const FMythicEffectContext &B) {
    const UObject *Source = A.GetSourceObject();
    return Source && Source == B.GetSourceObject();
}

void FMythicEffectContext::SetCause(const FMythicEffectContext &Cause, const uint8 InTriggerClause) {
    bHasCause = true;
    CauseOrigin = Cause.DamageOrigin;
    TriggerClause = InTriggerClause;
    bCauseSameSource = IsSameSource(*this, Cause);
    CauseSourceObject = bCauseSameSource ? nullptr : Cause.GetSourceObject();
}

const UObject *FMythicEffectContext::GetCauseSourceObject() const {
    if (!bHasCause) {
        return nullptr;
    }
    return bCauseSameSource ? GetSourceObject() : CauseSourceObject.Get();
}

const UMythicStatusEffectDefinition *FMythicEffectContext::GetStatusDefinition() const {
    return StatusDefinition.Get();
}

void FMythicEffectContext::SetStatusDefinition(const UMythicStatusEffectDefinition *InStatusDefinition) {
    StatusDefinition = InStatusDefinition;
}

FGameplayTag MythicEffectOrigin::Classify(const UObject *Source) {
    if (Source && Source->IsA<UMythicSkillDefinition>()) {
        return GAS_HIT_SKILL;
    }
    if (Source && Source->IsA<UMythicRuneDefinition>()) {
        return GAS_HIT_RUNE;
    }
    if (const UAttackFragment *Attack = Cast<UAttackFragment>(Source); Attack && Attack->GetOwningItemInstance()) {
        return GAS_HIT_DIRECTWEAPON;
    }
    if (Source && Source->IsA<UTalentFragment>()) {
        return GAS_HIT_TALENT;
    }
    return FGameplayTag{};
}

void UMythicEffectContextLibrary::ResolveInstigator(AActor *Instigator, APawn *&OutPawn, AController *&OutController,
                                                            APlayerState *&OutPlayerState) {
    OutPawn = nullptr;
    OutController = nullptr;
    OutPlayerState = nullptr;

    if (!Instigator) {
        return;
    }

    if (APawn *AsPawn = Cast<APawn>(Instigator)) {
        OutPawn = AsPawn;
        OutController = AsPawn->GetController();
    }
    else if (AController *AsController = Cast<AController>(Instigator)) {
        OutController = AsController;
        OutPawn = AsController->GetPawn();
    }
    else if (APlayerState *AsPlayerState = Cast<APlayerState>(Instigator)) {
        OutPlayerState = AsPlayerState;
        OutController = AsPlayerState->GetOwningController();
        if (OutController) {
            OutPawn = OutController->GetPawn();
        }
        else {
            OutPawn = AsPlayerState->GetPawn();
        }
    }

    if (!OutPlayerState) {
        if (OutController) {
            OutPlayerState = OutController->PlayerState;
        }
        else if (OutPawn) {
            OutPlayerState = OutPawn->GetPlayerState();
        }
    }
}
