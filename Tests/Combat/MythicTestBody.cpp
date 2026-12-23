#include "Tests/Combat/MythicTestBody.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/World.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/MythicEventComponent.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicStatComponent.h"
#include "GAS/MythicTagComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "GameplayEffect.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "MassEntityBuilder.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

UMythicCombatComponent &FMythicTestBody::AddComponents(AActor &Actor) {
    // The others look for the combat component when they register.
    auto &Combat = *NewObject<UMythicCombatComponent>(&Actor);
    for (UActorComponent *Part : TArray<UActorComponent *>{&Combat, NewObject<UMythicTagComponent>(&Actor),
             NewObject<UMythicEventComponent>(&Actor), NewObject<UMythicStatComponent>(&Actor)}) {
        Actor.AddInstanceComponent(Part);
        Part->RegisterComponent();
    }
    return Combat;
}

UMythicLifeComponent *FMythicTestBody::Join(UMythicCombatComponent &System) {
    auto *Actor = System.GetAvatarActor();
    auto *Life = UMythicLifeComponent::FindHealthComponent(Actor);
    if (!Life) {
        Life = NewObject<UMythicLifeComponent>(Actor);
        Actor->AddInstanceComponent(Life);
        Life->RegisterComponent();
        Life->InitializeWithAbilitySystem(&System);
    }
    auto Builder = Actor->GetWorld()->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager().MakeEntityBuilder();
    auto &Values = Builder.Add_GetRef<FMythicPlayerValuesFragment>();
    Values.Health = Life->HealthSample;
    Values.Stamina = Life->Stamina;
    Values.Shield = Life->Shield;
    Values.Meters = Life->Meters;
    Values.Survival = Life->Survival;
    Life->SetPlayerStats(&Values);
    Life->PlayerValuesEntity = Builder.Commit();
    Life->ResumeEffects();
    return Life;
}

UE::MassAbilities::FEffectHandle FMythicTestBody::ChangeStat(UMythicCombatComponent &System,
        const FGameplayAttribute &Attribute, float Amount, EGameplayModOp::Type Op) {
    auto *Effect = NewObject<UGameplayEffect>();
    Effect->DurationPolicy = EGameplayEffectDurationType::Infinite;
    auto &Change = Effect->Modifiers.AddDefaulted_GetRef();
    Change.Attribute = Attribute;
    Change.ModifierOp = Op;
    Change.ModifierMagnitude = FGameplayEffectModifierMagnitude(FScalableFloat(Amount));
    return FMythicVitalSchedule::ForPlayer(System)->Hold(System, FMythicHeldEffect(*Effect));
}

TArray<FMythicTimedStatus> FMythicTestBody::FindStatuses(const UMythicCombatComponent &System,
        const UMythicStatusEffectDefinition &Status) {
    TArray<FMythicTimedStatus> Found;
    if (const auto Clock = FMythicVitalSchedule::ForStatus(System)) {
        Clock->VisitStatuses(System, [&](const FMythicTimedStatus &Active) {
            if (Active.Spec.Data->Def->GetClass() == Status.EffectToApply) Found.Add(Active);
        });
    }
    return Found;
}

void FMythicTestBody::Advance(const UWorld &World, double Seconds) {
    auto *Clock = World.GetSubsystem<UMythicClockSubsystem>();
    Clock->Restore(Clock->GetWorldTime() + Seconds);
    World.GetSubsystem<UMythicLivingWorldSubsystem>()->VitalEffects()->Drain();
}

bool FMythicTestBody::Expire(const UMythicCombatComponent &System, const UMythicStatusEffectDefinition &Status) {
    const auto Active = FindStatuses(System, Status);
    if (Active.Num() != 1) return false;
    const auto &World = *System.GetWorld();
    const double Now = World.GetSubsystem<UMythicClockSubsystem>()->GetWorldTime();
    Advance(World, Active[0].Remaining(FTimespan::FromSeconds(Now)) + UE_KINDA_SMALL_NUMBER);
    return FindStatuses(System, Status).IsEmpty();
}

void FMythicTestBody::ClearStatuses(UMythicCombatComponent &System) {
    UMythicStatusRegistry::RemoveMatching(System, [](const FGameplayEffectSpec &) { return true; });
}

bool FMythicTestBody::Hurt(UMythicCombatComponent &System, float Amount) {
    auto *Effect = NewObject<UGameplayEffect>();
    Effect->DurationPolicy = EGameplayEffectDurationType::Instant;
    const auto Handle = System.MakeEffectContext();
    FMythicGameplayEffectContext::ExtractEffectContext(Handle)->DamageOrigin = GAS_HIT_SELF;
    FGameplayEffectSpec Spec(Effect, Handle);
    Spec.SetSetByCallerMagnitude(GAS_SETBYCALLER_GENERIC, Amount);
    return UMythicDamageApplication::ExecuteTargetDamage(Spec, &System, GAS_SETBYCALLER_GENERIC);
}
#endif
