#include "MythicVitalEffect.h"

#include "GAS/MythicEventData.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/Life/MythicLifeComponent.h"
#include "GAS/MythicEffectProjection.h"
#include "GAS/MythicEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/Effects/MythicVitalSchedule.h"
#include "GAS/MythicTagComponent.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "Stats/MythicTags_Stats.h"
#include "GAS/Effects/MythicEffect.h"

TOptional<FMythicVitalEffect> FMythicVitalEffect::Bind(const UMythicEffect &Effect, float Level,
        TFunctionRef<const float *(FGameplayTag)> Supplied) {
    const bool bTimed = Effect.Lifetime == EMassEffectLifetime::Timed;
    if (!bTimed && (Effect.Lifetime != EMassEffectLifetime::Instant
        || Effect.Stacking != EMassEffectGrouping::Independent || !Effect.GrantedTags.IsEmpty())) return {};
    if (Effect.Modifiers.Num() != 1 || !FMath::IsFinite(Level) || Level <= 0.f) return {};
    const auto &Mod = Effect.Modifiers[0];
    const bool bHeal = Mod.Stat == STAT_HEALING;
    if (!bHeal && Mod.Stat != STAT_NOURISHMENT_CHANGE) return {};
    if (Mod.Operation != EMassAbilityOperation::AddBase || !MythicEffectTranslation::UnsupportedBehavior(Effect, true).IsEmpty()) return {};

    const auto Read = [&](const FMythicEffectAmount &Source, float &Value) {
        return MythicEffectTranslation::ReadAmount(Source, Level, Supplied, Value) && Value > 0.f;
    };

    FMythicVitalEffect Result;
    if (!Read(Mod.Amount, Result.Amount)) return {};
    if (bTimed) {
        float Seconds = 0.f;
        if (!Read(Effect.Duration, Seconds) || !FMassAbilityAmount::ReadTime(Seconds, Result.Duration)
            || !FMassAbilityAmount::ReadTime(Effect.Period, Result.Period) || Result.Period.IsZero()) return {};
    }
    Result.Definition = &Effect;
    Result.Level = Level;
    Result.bHeal = bHeal;
    return Result;
}

bool FMythicVitalEffect::Give(UMythicCombatComponent &Target, const UMythicEffect &Effect, float Level, float Amount,
        const FMythicEffectContextHandle &Context, const FGameplayTagContainer &SourceTags) {
    const auto Grant = Bind(Effect, Level, [&](FGameplayTag Tag) { return Tag == GAS_SETBYCALLER_GENERIC ? &Amount : nullptr; });
    return Grant && Grant->TryApply(Target, Context, SourceTags);
}

bool FMythicVitalEffect::TryApply(UMythicCombatComponent &Target, const FMythicEffectContextHandle &Context,
        const FGameplayTagContainer &SourceTags) const {
    auto *Life = Target.IsOwnerActorAuthoritative() ? UMythicLifeComponent::FindHealthComponent(Target.GetAvatarActor()) : nullptr;
    if (!IsValid(Life) || !Life->IsInitialized()) return false;
    if (!IsTimed()) return Deliver(&Target, Life, Context, SourceTags);
    auto *Living = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(Life->GetWorld());
    return Living && FMythicEffectContext::FindSource(Context) == &Target
        && Living->VitalEffects()->Apply(*Life, Target, *this, Context, SourceTags);
}

bool FMythicVitalEffect::Deliver(UMythicCombatComponent *System, UMythicLifeComponent *Life,
        FMythicEffectContextHandle Context, const FGameplayTagContainer &SourceTags) const {
    auto *Avatar = System->GetAvatarActor();
    if (bHeal) {
        FMythicEventData Event;
        Event.InstigatorTags = SourceTags;
        Event.TargetTags = UMythicTagComponent::Read(System);
        Event.ContextHandle = Context;
        Event.EventMagnitude = Amount;
        Event.Instigator = Context.GetInstigator();
        Event.Target = Avatar;
        Event.OptionalObject = Definition;
        Event.EventTag = GAS_EVENT_HEAL_DELIVERED;
        UMythicCombatComponent::AppendHitTags(Context, Event.InstigatorTags);
        if (!Life->ReceiveHealing(Event)) return false;
    } else if (!Life->AdjustNeeds({Amount})) {
        return false;
    }

    for (const auto &Cue : Definition->Cues) {
        if (!IsValid(System) || System->GetAvatarActor() != Avatar) break;
        System->ExecuteCue(Cue, FMythicCueParameters(Context));
    }
    return true;
}
