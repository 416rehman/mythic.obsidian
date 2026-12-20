#include "GAS/Combat/MythicMassCombat.h"

#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "AI/MythicTags_AI.h"
#include "AI/NPCs/MythicNPCData.h"
#include "AI/NPCs/MythicNpcCombat.h"
#include "AI/NpcAffixes/MythicNpcAffixPool.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GAS/Abilities/MythicGameplayAbility.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Survival.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/AttributeSets/Shared/MythicCondition.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Combat/MythicCombatPresentationProjection.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/Effects/MythicEnemyScaling.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/Executions/MythicDeathRecord.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/MythicEffectProjection.h"
#include "GAS/MythicStatContribution.h"
#include "GAS/MythicTags_GAS.h"
#include "GameplayEffect.h"
#include "Itemization/Affixes/MythicItemizationDataRegistrySubsystem.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicMassRowEvents.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommonFragments.h"
#include "MassEntityManager.h"
#include "MassEntityView.h"
#include "Mythic.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicDecisionSettings.h"
#include "Settings/MythicValuesSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Death/MythicCorpseTypes.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/Survival/SurvivalCore.h"

namespace MythicMassCombat {
using namespace MythicEffectTranslation;
using FLife = UMythicAttributeSet_Life;
using FDefense = UMythicAttributeSet_Defense;
using FOffense = UMythicAttributeSet_Offense;
using FUtility = UMythicAttributeSet_Utility;

static FParticipant Participant(FMassEntityHandle Entity) {
    return {uint32(Entity.Index) + 1, uint32(Entity.SerialNumber)};
}

struct FCombatant {
    FMythicCondition State;
    FMythicStrikeTarget Key;
    FTransform Transform;
    const UMythicNpcKindDefinition *Kind = nullptr;
    FMythicTierScaling Scale;
    FGameplayTag Assignment;
    FGameplayTagContainer Tags;
    FGameplayTagContainer Passives;
    FProfile *Profile = nullptr;
    TArray<FModifierValue> Attributes;
    int32 Level = 0;
    bool bPractice = false;
    bool bTrained = false;

    float Read(const FGameplayAttribute &KeyToRead, float Fallback = 0.f) const;
};

namespace {
bool Operation(EGameplayModOp::Type Mode, EModifierOp &Out) {
    switch (Mode) {
    case EGameplayModOp::AddBase: Out = EModifierOp::AddBase; break;
    case EGameplayModOp::MultiplyAdditive: Out = EModifierOp::MultiplyAdditive; break;
    case EGameplayModOp::DivideAdditive: Out = EModifierOp::DivideAdditive; break;
    case EGameplayModOp::MultiplyCompound: Out = EModifierOp::MultiplyCompound; break;
    case EGameplayModOp::AddFinal: Out = EModifierOp::AddFinal; break;
    case EGameplayModOp::Override: Out = EModifierOp::Override; break;
    default: return false;
    }
    return true;
}
}

struct FProfile {
    enum ESlot { Maximum, Shield, Armor, Incoming, Damage, ShieldCap, HealthRate, ShieldRate, Stamina, StaminaCap, StaminaRate, Movement };
    struct FConditional {
        int32 Slot;
        uint8 Mask;
    };
    struct FPassive {
        FGameplayTag Tag;
        FGameplayTagContainer Grants;
        int32 First;
        int32 Count;
    };
    struct FSeed {
        int32 Slot;
        float Value;
    };

    const UWorld *World = nullptr;
    TArray<TSubclassOf<UGameplayEffect>> Effects;
    TArray<FGameplayAttribute> Keys{FLife::GetMaxHealthAttribute(), FDefense::GetShieldAttribute(),
        FDefense::GetArmorAttribute(), FDefense::GetIncomingDamageMultiplierAttribute(), FOffense::GetDamagePerHitAttribute(),
        FDefense::GetMaxShieldAttribute(), FDefense::GetHealthRegenRateAttribute(), FDefense::GetShieldRegenRateAttribute(),
        FUtility::GetCurrentStaminaAttribute(), FUtility::GetMaxStaminaAttribute(), FUtility::GetStaminaRegenRateAttribute(),
        FUtility::GetMovementSpeedMultiplierAttribute(), FOffense::GetAttackSpeedAttribute(), FOffense::GetCriticalHitChanceAttribute(),
        FOffense::GetCriticalHitDamageAttribute(), FOffense::GetOutgoingDamageMultiplierAttribute(), FDefense::GetDodgeChanceAttribute()};
    TArray<FModifierValue> Defaults;
    TArray<FModifierValue> ForecastValues;
    TArray<FModifierInput> Inputs;
    TArray<FConditional> Conditions;
    TConstArrayView<FMythicMappedSurvivalStatus> Survival;
    FModifierPlan Plan;
    FModifierWorkspace Work;
    TMap<FGameplayAttribute, int32> Slots;
    uint8 Supported = 0;
    int32 HealthScale = INDEX_NONE;
    int32 DamageScale = INDEX_NONE;

    const UMythicNpcAffixPool *Pool = nullptr;
    TArray<FPassive> Passives;
    FGameplayTagContainer Unsupported;
    TMap<FGameplayTag, TArray<FSeed>> Seeds;

    bool BindPassive(const FMythicNpcAffixDef &Def, TArray<FModifierRule> &Rules) {
        if (Def.GrantedAbility) return false;
        if (!Def.GrantedGE) return true;
        const auto &Effect = *Def.GrantedGE.GetDefaultObject();
        FMassEffectSpec Grant;
        const auto &Tags = Effect.GetGrantedTags();
        if (Effect.DurationPolicy != EGameplayEffectDurationType::Infinite || Effect.Period.GetValueAtLevel(1.f) != 0.f
            || Effect.GetStackingType() != EGameplayEffectStackingType::None
            || !UnsupportedBehavior(Effect, Tags.IsEmpty() ? nullptr : &Grant).IsEmpty()
            || !Grant.Target.IsEmpty() || !Grant.Ongoing.IsEmpty() || !Grant.RemoveWhen.IsEmpty()) return false;
        TArray<TPair<EModifierOp, float>, TInlineAllocator<4>> Terms;
        for (const auto &Mod : Effect.Modifiers) {
            auto &Term = Terms.AddDefaulted_GetRef();
            if (!UnsupportedModifier(Mod).IsEmpty() || !Operation(Mod.ModifierOp, Term.Key)
                || Mod.Attribute.GetAttributeSetClass()->IsChildOf(UMythicAttributeSet_Survival::StaticClass())
                || !Mod.ModifierMagnitude.GetStaticMagnitudeIfPossible(1.f, Term.Value) || !FMath::IsFinite(Term.Value)) return false;
        }
        const FGuid Id = FGuid::NewDeterministicGuid(Def.AffixTag.ToString());
        Passives.Add({Def.AffixTag, Tags, Inputs.Num(), Terms.Num()});
        for (int32 I = 0; I < Terms.Num(); ++I) {
            Rules.Add({Id, I, Keys.AddUnique(Effect.Modifiers[I].Attribute), INDEX_NONE, 0, 0, Terms[I].Key});
            Inputs.Add({Terms[I].Value, true, false});
        }
        return true;
    }

    bool Accepts(const FMythicNpcCombatSpec &Spec, const FVector &Position) const {
        if (Unsupported.IsEmpty()) return true;
        for (const auto &Tag : Spec.SelectAffixes(*World, Position)) {
            if (Unsupported.HasTagExact(Tag)) return false;
        }
        return true;
    }

    void ReadPassives(const FMythicNpcCombatSpec &Spec, FCombatant &Row) const {
        Row.Passives.Reset();
        if (Passives.IsEmpty()) return;
        const auto Selected = Spec.SelectAffixes(*World, Row.Transform.GetLocation());
        for (const auto &Passive : Passives) {
            if (!Selected.Contains(Passive.Tag)) continue;
            Row.Passives.AddTag(Passive.Tag);
            Row.Tags.AppendTags(Passive.Grants);
        }
    }

    bool CompileSeeds(TConstArrayView<FMythicNpcAssignment> Assignments) {
        for (const auto &Job : Assignments) {
            if (Job.Proficiencies.IsEmpty()) continue;
            auto &Changes = Seeds.Add(Job.Assignment);
            for (const auto &Roll : Job.Proficiencies) {
                EModifierOp Op;
                const int32 *Slot = Slots.Find(Roll.Attribute);
                if (!Slot || !Operation(Roll.Definition.Modifier, Op)) return false;
                auto *Seed = Changes.FindByPredicate([&](const auto &Entry) { return Entry.Slot == *Slot; });
                if (!Seed) Seed = &Changes.Add_GetRef({*Slot, Defaults[*Slot].Base});
                // An assignment changes the base in roll order, before derived stat contributions.
                FModifierChannel Channel;
                if (!Channel.Add(Op, Roll.Value) || !Channel.Evaluate(Seed->Value, Seed->Value)) return false;
            }
        }
        return true;
    }

    bool Compile(const UWorld &SourceWorld, TConstArrayView<TSubclassOf<UGameplayEffect>> Classes,
            TConstArrayView<FMythicNpcAssignment> Assignments, FString &Error) {
        World = &SourceWorld;
        const auto *Game = World->GetGameInstance();
        const auto *Registry = Game ? Game->GetSubsystem<UMythicStatusRegistry>() : nullptr;
        if (!Registry) return false;
        Effects.Append(Classes.GetData(), Classes.Num());
        TMap<FGameplayAttribute, float> Bases;
        TArray<FModifierRule> Rules;
        TArray<FModifierCalculation> Calculations;
        for (const auto Class : Effects) {
            const auto *Effect = Class.GetDefaultObject();
            if (!Effect || !UnsupportedBehavior(*Effect).IsEmpty() || Effect->Period.GetValueAtLevel(1.f) != 0.f
                || Effect->GetStackingType() != EGameplayEffectStackingType::None) return false;
            const bool bBase = Effect->DurationPolicy == EGameplayEffectDurationType::Instant;
            if (!bBase && Effect->DurationPolicy != EGameplayEffectDurationType::Infinite) return false;
            const auto Id = FGuid::NewDeterministicGuid(Effect->GetPathName());
            for (int32 I = 0; I < Effect->Modifiers.Num(); ++I) {
                const auto &Mod = Effect->Modifiers[I];
                if (!UnsupportedModifier(Mod).IsEmpty()) return false;
                const int32 Slot = Keys.AddUnique(Mod.Attribute);
                if (bBase) {
                    float Base;
                    if (Mod.ModifierOp != EGameplayModOp::Override || Bases.Contains(Mod.Attribute)
                        || !Mod.ModifierMagnitude.GetStaticMagnitudeIfPossible(1.f, Base) || !FMath::IsFinite(Base)) return false;
                    Bases.Add(Mod.Attribute, Base);
                } else {
                    if (!BindContribution(Mod, Keys, Calculations.AddDefaulted_GetRef())) return false;
                    Rules.Add({Id, I, Slot, INDEX_NONE, 0, 0, EModifierOp::MultiplyAdditive, Calculations.Num() - 1});
                }
            }
        }
        const auto *Scale = GetDefault<UMythicGE_CombatScaling>();
        const auto Source = FGuid::NewDeterministicGuid(Scale->GetPathName());
        for (int32 I = 0; I < Scale->Modifiers.Num(); ++I) {
            const auto &Mod = Scale->Modifiers[I];
            const auto &Caller = Mod.ModifierMagnitude.GetSetByCallerFloat();
            if (!UnsupportedModifier(Mod).IsEmpty() || Mod.ModifierOp != EGameplayModOp::MultiplyCompound
                || !(Mod.ModifierMagnitude == FGameplayEffectModifierMagnitude(Caller))) return false;
            const int32 Slot = Keys.IndexOfByKey(Mod.Attribute);
            if (Slot == Maximum && Caller.DataTag == GAS_SETBYCALLER_SCALING_HEALTH && HealthScale == INDEX_NONE) HealthScale = Rules.Num();
            else if (Slot == Damage && Caller.DataTag == GAS_SETBYCALLER_SCALING_DAMAGE && DamageScale == INDEX_NONE) DamageScale = Rules.Num();
            else return false;
            Rules.Add({Source, I, Slot, INDEX_NONE, 0, 0, EModifierOp::MultiplyCompound});
        }
        if (HealthScale == INDEX_NONE || DamageScale == INDEX_NONE) return false;
        Inputs.SetNum(Rules.Num());
        Survival = Registry->GetSurvivalEffects();
        for (const auto &Row : Survival) {
            const auto *Effect = Row.Effect.GetDefaultObject();
            if (!Row.Bit || (Supported & Row.Bit) || !Effect || !UnsupportedBehavior(*Effect).IsEmpty()
                || Effect->DurationPolicy != EGameplayEffectDurationType::Infinite || Effect->Period.GetValueAtLevel(1.f) != 0.f) return false;
            Supported |= Row.Bit;
            const auto Id = FGuid::NewDeterministicGuid(Effect->GetPathName());
            for (int32 I = 0; I < Effect->Modifiers.Num(); ++I) {
                const auto &Mod = Effect->Modifiers[I];
                float Value;
                if (Mod.ModifierOp != EGameplayModOp::Additive || !UnsupportedModifier(Mod).IsEmpty()
                    || !Mod.ModifierMagnitude.GetStaticMagnitudeIfPossible(1.f, Value) || !FMath::IsFinite(Value)) return false;
                Conditions.Add({Rules.Num(), Row.Bit});
                Inputs.Add({Value});
                Rules.Add({Id, I, Keys.AddUnique(Mod.Attribute), INDEX_NONE, 0, 0, EModifierOp::AddBase});
            }
        }
        for (const auto &Def : UMythicNpcAffixPool::Resolve(Pool)) {
            if (!BindPassive(Def, Rules)) Unsupported.AddTag(Def.AffixTag);
        }
        const auto &Ruleset = *GetDefault<UMythicCombatSettings>();
        Keys.AddUnique(FDefense::GetPoiseAttribute());
        Keys.AddUnique(FDefense::GetStrengthAttribute());
        Keys.AddUnique(FOffense::GetPowerAttribute());
        Keys.AddUnique(FOffense::GetBonusDamageToSuperiorEnemiesAttribute());
        Keys.AddUnique(FOffense::GetIncreasedDamageToEnemiesUnderStatusEffectsAttribute());
        Keys.AddUnique(FDefense::GetDecreasedDamageFromEnemiesUnderStatusEffectsAttribute());
        for (const auto &Row : Ruleset.StatContributions.Contributions) {
            if (Row.TargetAttribute == FOffense::GetDamagePerHitAttribute() && Row.SourceStat.IsValid()) Keys.AddUnique(Row.SourceStat);
        }
        for (const auto &Key : Ruleset.DamageCompose.IncreasedBucketAttributes) if (Key.IsValid()) Keys.AddUnique(Key);
        for (const auto &Key : Ruleset.DamageCompose.MoreBucketAttributes) if (Key.IsValid()) Keys.AddUnique(Key);
        for (const auto &Job : Assignments) {
            for (const auto &Roll : Job.Proficiencies) Keys.AddUnique(Roll.Attribute);
        }
        TArray<FValueRange> Limits;
        for (int32 I = 0; I < Keys.Num(); ++I) {
            const FGameplayAttribute Key = Keys[I];
            if (!Key.IsValid() || !Key.GetAttributeSetClass()->IsChildOf(UMythicAttributeSet::StaticClass())
                || Key.GetAttributeSetClass()->IsChildOf(UMythicAttributeSet_Survival::StaticClass())) return false;
            const auto *Base = Bases.Find(Key);
            const float Default = Base ? *Base : Key.GetNumericValueChecked(Key.GetAttributeSetClass()->GetDefaultObject<UAttributeSet>());
            if (!FMath::IsFinite(Default)) return false;
            Defaults.Add({Default, Default});
            Slots.Add(Key, I);
            FValueRange Range{I};
            if (const auto *Pair = BindLimits(Key, Range)) Range.Maximum.Slot = Keys.AddUnique(Pair->MaximumAttribute);
            if (Range.Minimum.Fixed > -MAX_flt || Range.Maximum.Fixed < MAX_flt || Range.Maximum.Slot != INDEX_NONE) Limits.Add(Range);
        }
        return CompileSeeds(Assignments) && Plan.Compile(Keys.Num(), Rules, Error, nullptr, Calculations, Limits);
    }

    void Begin(const FCombatant &Row, TArray<FModifierValue> &Values) {
        Values.Reset(Defaults.Num());
        Values.Append(Defaults);
        if (Row.Assignment.IsValid()) {
            if (const auto *Changes = Seeds.Find(Row.Assignment)) {
                for (const auto &Seed : *Changes) Values[Seed.Slot] = {Seed.Value, Seed.Value};
            }
        }
        for (const auto &Input : Conditions) Inputs[Input.Slot].bPresent = (Input.Mask & Row.State.Needs.StatusMask) != 0;
        for (const auto &Passive : Passives) {
            const bool bSelected = Row.Passives.HasTagExact(Passive.Tag);
            for (int32 I = 0; I < Passive.Count; ++I) Inputs[Passive.First + I].bPresent = bSelected;
        }
        Inputs[HealthScale].Magnitude = Row.Scale.HealthMult;
        Inputs[DamageScale].Magnitude = Row.Scale.DamageMult;
    }

    bool Evaluate(FCombatant &Row, bool bInitialize = true) {
        auto &Out = Row.State;
        if (Out.Needs.StatusMask & ~Supported) return false;
        auto &Values = Row.Attributes;
        Begin(Row, Values);
        if (!Plan.Evaluate(Values, Inputs, Work)) return false;
        // A new life starts full only after tier, level and party scaling.
        Out.MaxHealth = Values[Maximum].Current;
        Out.Health = {bInitialize ? Out.MaxHealth : FMath::Min(Out.Health.Value, Out.MaxHealth), FMath::Max(0.f, Values[HealthRate].Current)};
        Out.MaxShield = Values[ShieldCap].Current;
        Out.Shield = {bInitialize ? Values[Shield].Current : FMath::Min(Out.Shield.Value, Out.MaxShield), FMath::Max(0.f, Values[ShieldRate].Current)};
        Out.MaxStamina = Values[StaminaCap].Current;
        Out.Stamina = {bInitialize ? Values[Stamina].Current : FMath::Min(Out.Stamina.Value, Out.MaxStamina), FMath::Max(0.f, Values[StaminaRate].Current)};
        Out.MovementMultiplier = FMath::Max(0.f, Values[Movement].Current);
        Out.EffectivePressure = static_cast<float>(FMythicCombatPresentationProjectionRules::NaturalPressure(
            World, Row.bTrained, [&](const FGameplayAttribute &Key, float Fallback) {
                return Row.Read(Key, Fallback);
            }));
        return Out.MaxHealth > 0.f && Out.Shield.Value >= 0.f && Values[Armor].Current >= 0.f && Values[Incoming].Current >= 0.f;
    }

    bool Forecast(FCombatant &Row) {
        const auto &Initial = Row.State;
        auto &Recovery = Row.State.Recovery;
        Recovery.Changes.Reset();
        const auto &Needs = Initial.Needs;
        const FMythicRecovery::FDrain Food{Needs.Nourishment, Needs.MaxNourishment, Initial.WrittenAt};
        const FMythicRecovery::FDrain Water{Needs.Hydration, Needs.MaxHydration, Initial.WrittenAt};
        const FSurvivalThresholds Thresholds;
        const auto Due = [&](const FMythicRecovery::FDrain &Drain, bool bFood) {
            const float Boundary = Thresholds.NextDrainBoundary(bFood, Drain.Gauge.Value, Drain.Maximum);
            return Drain.Gauge.Value > Boundary && Drain.Gauge.PerSecond < 0.f ? Drain.Due(Boundary) : MAX_dbl;
        };
        const double Full = Initial.WrittenAt + FMath::Max(Initial.Health.SecondsToFull(Initial.MaxHealth),
            Initial.Stamina.SecondsToFull(Initial.MaxStamina));
        if (FMath::Min(Due(Food, true), Due(Water, false)) >= Full) return true;
        Recovery.AppendSurvivalChanges(Food, Water, Needs.StatusMask, Initial.WrittenAt, MAX_dbl,
            Survival, [](const FMythicMappedSurvivalStatus &, bool) { return true; });
        if (Recovery.Changes.IsEmpty()) return true;
        Recovery.Changes.Sort([](const auto &A, const auto &B) { return A.At < B.At; });
        auto &Values = ForecastValues;
        Begin(Row, Values);
        float Regen = Values[HealthRate].Base;
        float Restore = Values[StaminaRate].Base;
        for (auto &Change : Recovery.Changes) {
            Regen += Change.Health;
            Restore += Change.Stamina;
            Values[HealthRate].Base = Regen;
            Values[StaminaRate].Base = Restore;
            if (!Plan.Evaluate(Values, Inputs, Work)) return false;
            Change.Health = FMath::Max(0.f, Values[HealthRate].Current);
            Change.Stamina = FMath::Max(0.f, Values[StaminaRate].Current);
        }
        return true;
    }
};

float FCombatant::Read(const FGameplayAttribute &KeyToRead, float Fallback) const {
    const int32 *Slot = Profile->Slots.Find(KeyToRead);
    return Slot ? Attributes[*Slot].Current : Fallback;
}

bool FCombat::Prepare() {
    if (!Living.IsSystemActive() || Living.GetWorld()->GetNetMode() == NM_Client) return false;
    if (bReady) return true;
    if (bRejected) return false;
    UWorld &World = *Living.GetWorld();
    auto *Game = World.GetGameInstance();
    auto *Registry = Game ? Game->GetSubsystem<UMythicItemizationDataRegistrySubsystem>() : nullptr;
    if (!Registry || !Registry->IsCoreSemanticReady()) return false;
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicMassCombatCompile);
    FText Error;
    if (!Impacts.Compile(*Registry, Error)) {
        UE_LOG(Myth, Error, TEXT("Cannot compile NPC damage: %s"), *Error.ToString());
        bRejected = true;
        return false;
    }
    for (const auto &Kind : Living.GetKindDefinitions()) {
        const auto &Body = Kind->Body;
        const auto &Tag = Kind->Profile.KindTag;
        int32 Index = Profiles.IndexOfByPredicate([&](const auto &Entry) {
            return Entry->Pool == Body.Affixes.Get() && Entry->Effects == Body.Effects;
        });
        if (Index == INDEX_NONE) {
            auto Profile = MakePimpl<FProfile>();
            Profile->Pool = Body.Affixes.Get();
            FString Why;
            const auto *RoleKind = MythicNpcSpawner::GetKinds().RoleKind;
            TConstArrayView<FMythicNpcAssignment> Assignments;
            if (RoleKind && RoleKind->Body.Effects == Body.Effects) Assignments = Living.GetRoleCatalog().Assignments;
            if (!Profile->Compile(World, Body.Effects, Assignments, Why)) {
                UE_LOG(Myth, Error, TEXT("Cannot compile attributes for %s. %s"), *Tag.ToString(),
                    Why.IsEmpty() ? TEXT("Review the kind's effects and proficiency rolls.") : *Why);
                continue;
            }
            Index = Profiles.Add(MoveTemp(Profile));
        }
        auto &Binding = Kinds.Add(Tag);
        Binding.Profile = Index;
        if (!Body.Strike || !Body.Attack) continue;
        FMassAbilityActionSpec Spec;
        Spec.Tags = Body.Attack.GetDefaultObject()->GetAssetTags();
        Spec.Windup.Fixed = Body.Windup;
        Spec.Duration.Fixed = FMath::Max(Body.StrikeDuration() - Body.Windup,
            GetDefault<UMythicCombatSettings>()->NpcStrikeMinRecoverySeconds);
        Binding.Strike = Actions.Define(Spec, Error);
        if (Binding.Strike == INDEX_NONE) {
            UE_LOG(Myth, Error, TEXT("Cannot compile attack for %s. %s"), *Tag.ToString(), *Error.ToString());
        }
    }
    Attacking = MakePimpl<FCombatant>();
    Defending = MakePimpl<FCombatant>();
    bReady = true;
    return true;
}

namespace {
bool SupportsGroups(UWorld &World, TConstArrayView<FMythicStatusSpill> Groups) {
    if (Groups.IsEmpty()) return true;
    const auto *Registry = World.GetGameInstance()->GetSubsystem<UMythicStatusRegistry>();
    const auto *Break = Registry->FindStatusByBuildupAttribute(FDefense::GetStaggerBuildupAttribute());
    for (const auto &Group : Groups) {
        if (Group.Period != 0. || Group.Damage != 0.f
            || (Group.Status != GAS_STATUS_POISE_GRACE && (!Break || Group.Status != Break->StatusType))) return false;
    }
    return true;
}
}

bool FCombat::CanUse(FMassEntityManager &Manager, const FMythicStrikeTarget &Subject, bool bAttack) const {
    if (!Subject.Entity.IsSet() || !Subject.Id.IsValid() || !Manager.IsEntityActive(Subject.Entity)
        || Living.FindHusk(Subject.Entity)) return false;
    const FMassEntityView View(Manager, Subject.Entity);
    const auto *Identity = View.GetFragmentDataPtr<FMythicIdentityFragment>();
    const auto *Condition = View.GetFragmentDataPtr<FMythicConditionFragment>();
    if (!Identity || Identity->GetEntityId() != Subject.Id || !Condition || !Condition->Values.Life.IsAlive()
        || View.HasTag<FMythicDeadTag>() || View.GetFragmentDataPtr<FMythicEncounterRetirementFragment>()) return false;
    const auto &Stored = Condition->Values;
    if (Stored.Subject.IsValid() && (Stored.Subject != Subject.Id || !Stored.IsSet())) return false;
    if (Condition->StatusSpill != INDEX_NONE) {
        if (!Living.BodyStatusSpills.IsValidIndex(Condition->StatusSpill)) return false;
        const auto &Spill = Living.BodyStatusSpills[Condition->StatusSpill];
        if (Spill.Entity != Subject.Entity || !SupportsGroups(*Living.GetWorld(), Spill.Groups)) return false;
    }
    const auto *Kind = Kinds.Find(Identity->GetKindTag());
    if (!Kind || (bAttack && (Kind->Strike == INDEX_NONE || !View.GetFragmentDataPtr<FMythicNpcFightFragment>()
        || !View.GetFragmentDataPtr<FMythicCombatCapsuleFragment>()))) return false;
    const auto *Origin = MythicNpcSpawner::ResolveOrigin(Living, *Identity);
    const auto *Definition = Living.FindKind(Identity->GetKindTag());
    const auto *Pose = View.GetFragmentDataPtr<FTransformFragment>();
    if (!Origin || !Definition || !Pose) return false;
    const auto Data = FMythicNPCData::ForCombat(*Identity, Origin->CombatLevel);
    const auto *Role = Living.GetRoleCatalog().Find(Data.Role);
    const auto Spec = Definition->MakeCombatSpec(Data, Role && !Role->CanFight());
    if (bAttack && !Spec.Attack) return false;
    if (Data.Assignment.IsValid() && !Spec.Job) return false;
    if (Role && Role->CanFight()) {
        const auto *Registry = Living.GetPersistentNPCRegistry();
        const auto *Owner = Registry ? Registry->FindNpcInventory(Subject.Id) : nullptr;
        if (View.HasTag<FMythicDebugNpcTag>() || (Owner && !Owner->bPossessionsClaimed
            && (!Owner->Possessions.IsEmpty() || !Owner->InventorySnapshot.IsEmpty()))) return false;
    }
    return Profiles[Kind->Profile]->Accepts(Spec, Pose->GetTransform().GetLocation());
}

namespace {
void RefreshNeeds(FMythicMetabolism &Needs) {
    const auto &Rules = UMythicValuesSettings::Get();
    if (FMythicSurvivalCore::IsSurvivalActive(Rules.bSurvivalNeedsEnabled, true, false)) {
        Needs.StatusMask = FMythicSurvivalCore::ResolveGauges(Needs.Nourishment.Value, Needs.MaxNourishment,
            Needs.Hydration.Value, Needs.MaxHydration, Needs.Warmth, Rules.WarmthCapacity,
            Needs.Wetness, Rules.WetnessCapacity, FSurvivalThresholds(Rules), Needs.StatusMask);
    } else {
        Needs.StatusMask = 0;
    }
}
}

bool FCombat::Read(FMassEntityManager &Manager, const FMythicStrikeTarget &Subject, double Now, FCombatant &Row) {
    const FMassEntityView View(Manager, Subject.Entity);
    const auto &Identity = View.GetFragmentData<FMythicIdentityFragment>();
    const auto *Origin = MythicNpcSpawner::ResolveOrigin(Living, Identity);
    Row.Profile = Profiles[Kinds.FindChecked(Identity.GetKindTag()).Profile].Get();
    Row.Kind = Living.FindKind(Identity.GetKindTag());
    Row.Key = Subject;
    Row.Level = Origin->CombatLevel;
    Row.Transform = View.GetFragmentData<FTransformFragment>().GetTransform();
    const auto Data = FMythicNPCData::ForCombat(Identity, Origin->CombatLevel);
    const auto *Role = Living.GetRoleCatalog().Find(Data.Role);
    const auto Spec = Row.Kind->MakeCombatSpec(Data, Role && !Role->CanFight());
    Row.bPractice = Spec.Job && Spec.Job->bPracticeTarget;
    Row.bTrained = !!Spec.Attack;
    Row.Assignment = Data.Assignment;
    Row.Scale = Spec.ScalingFor(*Living.GetWorld());
    Row.Tags.Reset();
    Row.Profile->ReadPassives(Spec, Row);
    Row.Tags.AppendTags(Spec.Job ? Spec.Job->Traits : Row.Kind->Traits);
    for (const auto &Tag : {Spec.Kind, Spec.Tier, Spec.Bestiary}) if (Tag.IsValid()) Row.Tags.AddTag(Tag);

    auto &Condition = View.GetFragmentData<FMythicConditionFragment>();
    Living.AttachBodyCondition(Subject.Entity, Subject.Id, Condition);
    const auto &Saved = Condition.Values;
    if ((Saved.Subject.IsValid() && Saved.Subject != Subject.Id) || !Saved.Life.IsAlive() || Saved.WrittenAt > Now) return false;
    const FMythicRecovery Empty;
    const auto *Recovery = &Empty;
    TConstArrayView<FMythicStatusSpill> Groups;
    if (Condition.StatusSpill != INDEX_NONE) {
        if (!Living.BodyStatusSpills.IsValidIndex(Condition.StatusSpill)) return false;
        const auto &Spill = Living.BodyStatusSpills[Condition.StatusSpill];
        if (Spill.Entity != Subject.Entity || !SupportsGroups(*Living.GetWorld(), Spill.Groups)) return false;
        Groups = Spill.Groups;
        Recovery = &Spill.Recovery;
    }
    const double Elapsed = Now - Saved.WrittenAt;
    auto &Current = Row.State;
    static_cast<FMythicConditionValues &>(Current) = Saved;
    Current.WrittenAt = Now;
    Current.Subject = Subject.Id;
    Current.Statuses.Reset();
    for (const auto &Group : Groups) {
        if (Group.Remaining <= Elapsed) continue;
        auto &Active = Current.Statuses.Add_GetRef(Group);
        Active.Remaining -= Elapsed;
        if (!Active.bInhibited && Active.GrantedState.IsValid()) Row.Tags.AddTag(Active.GrantedState);
    }
    Current.Recovery.Changes.Reset();
    auto &Needs = Current.Needs;
    if (!Saved.IsSet()) {
        const auto &Relations = Living.GetKindRelations();
        Needs = FMythicMetabolism::Initial(Subject.Id, Relations.Hunts(Relations.Find(Identity.GetKindTag())));
        Needs.StatusMask = FSurvivalThresholds().InitialFoodState(Needs.Nourishment.Value, Needs.MaxNourishment);
    }
    Needs.Nourishment.Value = Needs.Nourishment.Read(Elapsed, Needs.MaxNourishment);
    Needs.Hydration.Value = Needs.Hydration.Read(Elapsed, Needs.MaxHydration);
    RefreshNeeds(Needs);
    if (!Row.Profile->Evaluate(Row)) return false;
    if (!Saved.IsSet()) return true;
    if (Current.Life.InCombatUntil > Now) Row.Tags.AddTag(GAS_STATE_INCOMBAT);
    // Resolve elapsed time under the old rates before applying current party and survival bonuses.
    const FMythicStatusProjection Projection(Saved, Groups, *Recovery, Elapsed);
    if (Projection.LethalGroup != INDEX_NONE) return false;
    Current.Health.Value = FMath::Min(Projection.Health, Current.MaxHealth);
    Current.Shield.Value = FMath::Min(Projection.Shield, Current.MaxShield);
    Current.Stamina.Value = FMath::Min(Current.MaxStamina, Recovery->Read(Saved.Stamina, Elapsed,
        Saved.MaxStamina, &FMythicRecovery::FChange::Stamina));
    Current.Strain = MythicEncounter::DecayStrain(Saved.Strain, Elapsed, MythicEncounter::GetTuning());
    const float Decay = GetDefault<UMythicCombatSettings>()->StatusBuildupDecayPerSecond;
    for (float &Value : Current.Buildups) Value = FDefense::ComputeBuildupAfterDecay(Value, Decay, static_cast<float>(Elapsed));
    return Current.Health.Value > 0.f;
}

bool FCombat::IsStriking(FMassEntityHandle Entity, const FMythicEntityId &Id, const FMythicStrikeTarget &Victim) const {
    const auto *Strike = Strikes.Find(Participant(Entity));
    return Strike && Strike->Attacker.Id == Id && Strike->Victim.Id == Victim.Id && Strike->Victim.Entity == Victim.Entity;
}

bool FCombat::CanStrike(FMassEntityManager &Manager, FMassEntityHandle Entity, const FMythicStrikeTarget &Victim) const {
    if (!bReady || !Victim.Entity.IsSet() || Victim.Entity == Entity || !Manager.IsEntityActive(Entity)) return false;
    const auto *Identity = Manager.GetFragmentDataPtr<FMythicIdentityFragment>(Entity);
    return Identity && CanUse(Manager, {Entity, Identity->GetEntityId()}, true) && CanUse(Manager, Victim, false);
}

namespace {
FTransform FrameAtContact(const FMassEntityView &View) {
    auto Frame = View.GetFragmentData<FTransformFragment>().GetTransform();
    Frame.SetLocation(View.GetFragmentData<FMythicCombatCapsuleFragment>().CenterAt(Frame.GetLocation()));
    return Frame;
}
}

bool FCombat::Start(FMassEntityManager &Manager, FMassEntityHandle Entity, const FMythicStrikeTarget &Victim) {
    const auto Source = Participant(Entity);
    if (Strikes.Contains(Source) || !CanStrike(Manager, Entity, Victim)) return false;
    const FMassEntityView View(Manager, Entity);
    const auto &Identity = View.GetFragmentData<FMythicIdentityFragment>();
    const auto &Fight = View.GetFragmentData<FMythicNpcFightFragment>();
    UWorld &World = *Living.GetWorld();
    FMythicCombatCapsule Bounds;
    FMythicCombatQueryHit Hit;
    const auto *Brain = World.GetSubsystem<UMythicCognitiveBrainSubsystem>();
    if (!Brain || !Brain->GetEngagements().Holds(Identity.GetEntityId(), Victim.Id)
        || !Living.CanRespond(View, Identity.GetEntityId(), UMythicClockSubsystem::Now(World))
        || !Victim.Resolve(World, Bounds) || !FMythicStrikeTarget::NaturalContact(FrameAtContact(View), Bounds, Fight.Reach, Hit)) return false;

    const auto Tag = Identity.GetKindTag();
    const auto Grant = Actions.Give(Source, Kinds.FindChecked(Tag).Strike);
    if (!Grant.IsValid()) return false;
    FActionHandle Handle;
    FBalance Balances{};
    const FActionRequest Request{Source, Participant(Victim.Entity), Grant, ++Sequence};
    if (Actions.Request(Request, {Balances.Values, {}}, {}, Handle) != EActionResult::Accepted) {
        Actions.Revoke(Grant);
        return false;
    }
    Strikes.Add(Source, FStrike{{Entity, Identity.GetEntityId()}, Victim, Handle, Fight.Reach});
    MythicMassRowEvents::RecordForEntity(World, Entity, EMythicMassRowEventKind::Swing, 0, Living.FindKind(Tag)->Body.StrikeDuration());
    return true;
}

void FCombat::Cancel(FMassEntityHandle Entity) {
    FStrike Strike;
    if (Strikes.RemoveAndCopyValue(Participant(Entity), Strike)) Actions.Revoke(Strike.Handle.Grant);
}

void FCombat::Advance(FMassEntityManager &Manager, UMythicCognitiveBrainSubsystem &Brain, double Now) {
    if (!Prepare()) return;
    const auto Through = FTimespan::FromSeconds(Now);
    FActionEvent Event;
    while (Actions.Poll(Through, Event)) {
        const auto *Active = Strikes.Find(Event.Source);
        if (!Active || Active->Handle != Event.Handle || Participant(Active->Victim.Entity) != Event.Target) continue;
        const auto Strike = *Active;
        const bool bOwnsTurn = Brain.GetEngagements().Holds(Strike.Attacker.Id, Strike.Victim.Id);
        if (Event.Stage == EActionStage::Ready && bOwnsTurn) Contact(Manager, Strike, Now);
        if (Event.Stage == EActionStage::Cancelled || Event.Stage == EActionStage::Completed || !bOwnsTurn) {
            Cancel(Strike.Attacker.Entity);
            if (bOwnsTurn) Brain.ReleaseStrike(Strike.Attacker.Id);
        }
    }
}

void FCombat::Contact(FMassEntityManager &Manager, const FStrike &Strike, double Now) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicMassCombatContact);
    if (!CanUse(Manager, Strike.Attacker, true) || !CanUse(Manager, Strike.Victim, false)) return;
    const FMassEntityView Attacker(Manager, Strike.Attacker.Entity);
    if (!Living.CanRespond(Attacker, Strike.Attacker.Id, Now)) return;
    UWorld &World = *Living.GetWorld();
    const auto Frame = FrameAtContact(Attacker);
    FMythicCombatCapsule Bounds;
    FMythicCombatQueryHit Touch;
    if (!Strike.Victim.Resolve(World, Bounds) || !FMythicStrikeTarget::NaturalContact(Frame, Bounds, Strike.Reach, Touch)
        || !FMythicCombatQueryResolver::HasLineOfSight(World, Frame.GetLocation(), Touch.ImpactPoint, nullptr, nullptr)) return;
    if (!Read(Manager, Strike.Attacker, Now, *Attacking) || !Read(Manager, Strike.Victim, Now, *Defending)) return;
    Resolve(Manager, *Attacking, *Defending, Touch.ToHitResult(Frame.GetLocation()));
}

namespace {
void ReactToForce(UWorld &World, FCombatant &Target, const FCombatant &Source, const MythicCombat::FHitRollKey &Key, float Force) {
    if (Force <= 0.f || !Target.State.Life.IsAlive()) return;
    auto &State = Target.State;
    const auto &Rules = GetDefault<UMythicCombatSettings>()->Poise;
    auto &Meter = State.Buildups[static_cast<int32>(FMythicConditionValues::EBuildup::Stagger)];
    Meter += Force;
    float Threshold = Target.Read(FDefense::GetPoiseAttribute()) + Target.Read(FDefense::GetStrengthAttribute()) * Rules.PerStrength
        + Target.Read(FDefense::GetArmorAttribute()) * Rules.PerArmor;
    Threshold *= 1.f - State.Strain * Rules.StrainWeight;
    for (const auto &Tag : Target.Tags) if (const auto *Scale = Rules.StanceScale.Find(Tag)) Threshold *= *Scale;
    if (Meter < Threshold) {
        MythicMassRowEvents::RecordForEntity(World, Target.Key.Entity, EMythicMassRowEventKind::Flinch);
        return;
    }
    Meter = 0.f;
    if (Target.Tags.HasTag(GAS_IMMUNE_HARDCC)) return;
    const auto *Registry = World.GetGameInstance()->GetSubsystem<UMythicStatusRegistry>();
    const auto *Grace = Registry->FindStatus(GAS_STATUS_POISE_GRACE);
    const auto *Break = Registry->FindStatusByBuildupAttribute(FDefense::GetStaggerBuildupAttribute());
    if (!Grace || !Break || !Break->bHardCrowdControl) return;
    const bool bHeavy = UMythicDecisionSettings::Get().Utility.BucklesOnBreak(true, Target.Tags.HasTag(GAS_STATE_EXHAUSTED),
        Force, Threshold, Rules.HeavyBand);
    const float Duration = bHeavy ? Rules.HeavySeconds : Rules.BriefSeconds;
    const auto Grant = [&](const UMythicStatusEffectDefinition &Status, float Seconds) {
        auto &Group = State.Statuses.AddDefaulted_GetRef();
        Group.Status = Status.StatusType;
        Group.GrantedState = Status.GrantedStateTag;
        Group.Source = Source.Key.Id;
        Group.SourceTags = Source.Tags;
        Group.Rolls = Key;
        Group.Stacks = 1;
        Group.Remaining = Seconds;
    };
    Grant(*Grace, Duration + Rules.GraceSeconds);
    Grant(*Break, Duration);
    State.Strain = FMath::Min(1.f, State.Strain + Rules.BreakStrain);
    MythicMassRowEvents::RecordForEntity(World, Target.Key.Entity, EMythicMassRowEventKind::Stagger, bHeavy ? 1 : 0, Duration);
}
}

void FCombat::Write(FMassEntityManager &Manager, FCombatant &Subject) {
    auto &Saved = Subject.State;
    const auto Entity = Subject.Key.Entity;
    auto &Row = Manager.GetFragmentDataChecked<FMythicConditionFragment>(Entity);
    if (Row.StatusSpill != INDEX_NONE) {
        verify(Living.FreeBodyStatusSpill(Entity, Row.StatusSpill));
        Row.StatusSpill = INDEX_NONE;
    }
    if (!Saved.Life.IsAlive()) {
        Saved.Statuses.Reset();
        Saved.Recovery.Changes.Reset();
    }
    Living.StoreBodyCondition(Entity, Row, MoveTemp(Saved));
    auto &World = *Living.GetWorld();
    if (auto *Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>()) {
        Views->SetVitality(Entity, Row.Values.Health.Value / Row.Values.MaxHealth);
    }
    if (auto *Events = World.GetSubsystem<UMythicActionEventSubsystem>()) {
        Events->GetCombatLifeStates().Upsert(Subject.Key.Id, Row.Values.Life, Entity);
    }
}

void FCombat::Resolve(FMassEntityManager &Manager, FCombatant &Source, FCombatant &Target, const FHitResult &Hit) {
    auto &World = *Living.GetWorld();
    auto *Events = World.GetSubsystem<UMythicActionEventSubsystem>();
    if (!Events || !UMythicCombatRelationshipLibrary::CanHarm(&World, Source.Key.Id, Target.Key.Id)) return;
    const auto &Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Target.Key.Entity);
    const MythicCombat::FMassVictim Victim{Target.Key.Id, Target.Key.Entity, Target.Transform.GetLocation(),
        Identity.GetFaction(), Identity.GetRoleTag(), Target.Tags.HasTag(TAG_NPC_HUNTABLE), Target.bPractice};
    auto &Incidents = Events->GetCombatIncidents();
    const auto Key = Incidents.Reserve(World, Source.Key.Id, Victim);
    const auto ReadSource = [&](const FGameplayAttribute &Attribute) { return Source.Read(Attribute); };
    const auto ReadTarget = [&](const FGameplayAttribute &Attribute) { return Target.Read(Attribute); };
    const FMythicStrikeStats From{Source.Tags, ReadSource};
    const FMythicStrikeStats To{Target.Tags, ReadTarget};
    const FGameplayTagContainer Weapon;
    const auto &Facets = Source.Kind->Body.Attack.GetDefaultObject()->GetAssetTags();
    auto &Defender = Target.State;
    auto &Attacker = Source.State;
    const FMythicWeaponStrike Strike{From, To, Weapon, Facets, Key, Hit, Target.Transform.GetRotation().GetForwardVector(),
        GAS_HIT_NATURALATTACK, Defender.Shield.Value};
    FMythicStrikeResult Impact;
    if (!UMythicDamageApplication::ResolveMassStrike(World, Strike, Impact) || Impact.bDodged || Impact.Payment.Total <= 0.f) return;
    const auto &Rules = GetDefault<UMythicCombatSettings>()->DamageOrigins.FindChecked(Strike.Origin);
    FBalance Balances;
    Balances.Values[FBalance::Shield] = {Defender.Shield.Value, Defender.Shield.Value};
    Balances.Values[FBalance::Health] = {Defender.Health.Value, Defender.Health.Value};
    if (!Impacts.Pay(Balances, Participant(Source.Key.Entity), Participant(Target.Key.Entity), ++Sequence,
            Rules.bShield, Impact.Payment.Total)) return;

    const float Lost = FLife::ResolveAppliedHealthDamage(Defender.Health.Value, Balances.GetHealth());
    const bool bLethal = Balances.GetHealth() <= 0.f && !Target.bPractice;
    Defender.Health.Value = Balances.GetHealth() <= 0.f && Target.bPractice ? Defender.MaxHealth : Balances.GetHealth();
    Defender.Shield.Value = Balances.GetShield();
    const MythicEncounter::FWound Wound(Lost, Defender.MaxHealth, Rules.EncounterStrainWeight, bLethal);
    if (Lost > 0.f && !Target.bPractice) {
        if (Rules.bCountStrike && Defender.StrikesTaken < MAX_int32) ++Defender.StrikesTaken;
        Attacker.Strain = FMath::Min(1.f, Attacker.Strain + Wound.Attacker);
        Defender.Strain = FMath::Min(1.f, Defender.Strain + Wound.Victim);
    }
    const double CombatEnd = Defender.WrittenAt + GetDefault<UMythicLifeComponent>()->CombatTagDuration;
    Attacker.Life.InCombatUntil = CombatEnd;
    Defender.Life.InCombatUntil = CombatEnd;
    if (bLethal) {
        Defender.Life.Phase = EMythicLifePhase::Dead;
        Defender.Life.InCombatUntil = 0.;
        const auto &Relations = Living.GetKindRelations();
        if (Relations.Get(Relations.Find(Source.Kind->Profile.KindTag), Relations.Find(Target.Kind->Profile.KindTag)).Predation > 0.f) {
            auto &Needs = Attacker.Needs;
            const float Meal = UMythicValuesSettings::Get().PredationMealFraction * Needs.MaxNourishment;
            Needs.Nourishment.Value = FMath::Min(Needs.MaxNourishment, Needs.Nourishment.Value + Meal);
            const uint8 Before = Needs.StatusMask;
            RefreshNeeds(Needs);
            if (Before != Needs.StatusMask && !Source.Profile->Evaluate(Source, false)) return;
        }
    }
    if (!Source.Profile->Forecast(Source) || (!bLethal && !Target.Profile->Forecast(Target))) return;

    if (Lost > 0.f && !Target.bPractice) {
        if (auto *Fight = Manager.GetFragmentDataPtr<FMythicNpcFightFragment>(Target.Key.Entity)) {
            Fight->RememberWound(Target.Key.Id, Source.Key.Id, Rules, Lost, Defender.WrittenAt);
        }
        if (auto *Member = Manager.GetFragmentDataPtr<FMythicHabitatFragment>(Target.Key.Entity)) {
            Member->RememberWound(Wound.HerdThreat);
        }
        const auto Category = UMythicCombatSettings::ResolveActionCategory(Strike.Origin, {}, Facets, &Source.Tags);
        Incidents.Accept(Key, Victim, Lost * Rules.ViolenceWeight, bLethal, Category, nullptr);
    }
    ReactToForce(World, Target, Source, Key, Impact.Force);
    const int32 HitsTaken = Defender.StrikesTaken;
    const float Maximum = FMath::Max(1.f, Defender.MaxHealth);
    Write(Manager, Source);
    Write(Manager, Target);
    if (!bLethal) return;

    FMythicDeathRecord Death;
    Death.Pose = Target.Transform;
    Death.Origin = Strike.Origin;
    Death.KillContext.bCriticalKill = Impact.bCritical;
    Death.KillContext.HitsTaken = HitsTaken;
    Death.KillContext.OverkillFraction = FMath::Max(0.f, Impact.Payment.Health() - Lost) / Maximum;
    Death.KillContext.CauseTags.AppendTags(Facets);
    Death.KillContext.CauseTags.AddTag(Strike.Origin);
    if (Impact.bCritical) Death.KillContext.CauseTags.AddTag(GAS_HIT_CRITICAL);
    FMythicLethalBodyImpact Motion;
    Motion.Direction = (Target.Transform.GetLocation() - Source.Transform.GetLocation()).GetSafeNormal();
    Motion.Source = EMythicCorpseImpactSource::AttackerBearing;
    Motion.DamageFraction = Impact.Payment.Health() / Maximum;
    Motion.bCritical = Impact.bCritical;
    const FMythicMassDeath Kill{Victim, *Target.Kind, Target.Tags, Motion, Source.Key.Id, Target.Level,
        Target.Kind->Body.Reward * Target.Scale.XpMult, Target.bTrained};
    if (!Death.ResolveMass(World, Kill, nullptr)) {
        UE_LOG(Myth, Error, TEXT("Could not record death of %s"), *Target.Key.Id.ToDebugString());
    }
}
}
