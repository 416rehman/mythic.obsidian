#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/Combat/MythicShieldGrants.h"
#include "GAS/Abilities/MythicSkillActions.h"

#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "AI/MythicTags_AI.h"
#include "AI/NPCs/MythicNPCData.h"
#include "Algo/AnyOf.h"
#include "Animation/AnimMontage.h"
#include "AI/NPCs/MythicNpcCombat.h"
#include "AI/NpcAffixes/MythicNpcAffixPool.h"
#include "Engine/GameInstance.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "GAS/Abilities/MythicAnimNotify_SphereOverlap.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "Itemization/Inventory/Fragments/Actionable/WeaponBlockFragment.h"
#include "Itemization/Inventory/Fragments/FragmentTypes.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/Life/MythicCondition.h"
#include "GAS/Life/MythicLifeComponent.h"
#include "GAS/Life/MythicLifeState.h"
#include "GameModes/GameState/MythicGameState.h"
#include "GAS/Combat/MythicCombatDispatchTrace.h"
#include "GAS/Combat/MythicCombatPresentationProjection.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/Combat/MythicStartingStats.h"
#include "GAS/Effects/MythicCrowdControl.h"
#include "GAS/Effects/MythicEnemyScaling.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicStatusRoll.h"
#include "GAS/Feedback/MythicFXChannelSubsystem.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/Executions/MythicDeathRecord.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/MythicEffectProjection.h"
#include "GAS/MythicStatContribution.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/Effects/MythicEffect.h"
#include "Itemization/Affixes/MythicItemizationDataRegistrySubsystem.h"
#include "Itemization/Inventory/MythicResidentGear.h"
#include "Itemization/Inventory/MythicResidentPack.h"
#include "Itemization/ItemizationSubsystem.h"
#include "Stats/MythicStatDefinition.h"
#include "Misc/ScopeExit.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicMassRowEvents.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommonFragments.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "MassEntityView.h"
#include "Mythic.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicDecisionSettings.h"
#include "Settings/MythicPopulationSettings.h"
#include "Settings/MythicValuesSettings.h"
#include "Stats/MythicStatRules.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Death/MythicCorpseTypes.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/Survival/SurvivalCore.h"
#include "Stats/MythicTags_Stats.h"
#include "World/Death/MythicCorpses.h"
#include "World/LivingWorld/Senses/MythicSigns.h"
#include "World/LivingWorld/Senses/MythicTags_Senses.h"
#include "World/LivingWorld/Social/MythicPeople.h"

namespace MythicMassCombat {
using namespace MythicEffectTranslation;

FParticipant Participant(const AActor *Actor) {
    if (const auto *Life = UMythicLifeComponent::FindHealthComponent(Actor)) {
        const auto Id = MythicMassCombat::Participant(Life->GetMassEntity());
        if (Id.IsValid()) return Id;
    }
#if WITH_DEV_AUTOMATION_TESTS
    // Isolated ability fixtures can have no Mass world.
    if (Actor && Actor->GetWorld() && !Actor->GetWorld()->HasBegunPlay()) return {Actor->GetUniqueID() + 1, MAX_uint32};
#endif
    return {};
}

void FEventTarget::Describe(const FMythicEntityId &Id, FMythicTriggerParty &Out) const {
    Out.Contact.Kind = EMythicCombatQueryHitKind::MassEntity;
    Out.Contact.EntityId = Id;
    Out.Contact.MassEntity = Entity;
    Out.Contact.ImpactPoint = Location;
    Out.Forward = Forward;
    Out.Tags = Tags;
    Out.Health = HealthFraction;
}

struct FPulse {
    bool bLive;
    FMythicStatusSpill Group;
    FMythicDamagePayment Payment;
};

struct FShieldNotification {
    FShieldPayment Notify;
    FGuid Grant;
    float Amount;
};

struct FStatusEvent {
    FGameplayTag Tag;
    FGameplayTag Status;
    FGameplayTag Cue;
    FMythicEntityId Source;
    MythicCombat::FHitRollKey Key;
    FGuid Activation;
    uint32 Branch;
    FMythicReactionPath Reactions;
};

struct FCombatant {
    FMythicCondition State;
    FMythicStrikeTarget Key;
    float WardCapacity = 0.f;
    float PermanentShield = 0.f;
    FTransform Transform;
    const UMythicNpcKindDefinition *Kind = nullptr;
    FMythicTierScaling Scale;
    FGameplayTag Assignment;
    int32 Tier = INDEX_NONE;
    FGameplayTagContainer Tags;
    FMythicStatusSpill::FStates StatusOnly;
    TArray<FStatusEvent> StatusEvents;
    FGameplayTagContainer Passives;
    FProfile *Profile = nullptr;
    TSharedPtr<FMythicResidentGear> Gear;
    TArray<FModifierValue> Attributes;
    int32 Level = 0;
    bool bPractice = false;
    bool bTrained = false;

    float Read(const FMythicStat &KeyToRead, float Fallback = 0.f) const;

    bool ListensFor(FGameplayTag Tag) const {
        return Gear && Tag.IsValid() && Gear->Talents.ContainsByPredicate([Tag](const auto &Talent) {
            return !Talent.bBroken && Talent.State.ListensFor(Tag);
        });
    }

    void AddBodyTag(FGameplayTag Tag) {
        StatusOnly.RemoveSingleSwap(Tag, EAllowShrinking::No);
        Tags.AddTag(Tag);
    }

    void AddStatusTags(const FMythicStatusSpill &Group) {
        if (Group.bInhibited) return;
        for (const auto Tag : Group.GrantedTags) {
            if (Tags.HasTagExact(Tag)) continue;
            Tags.AddTag(Tag);
            StatusOnly.Add(Tag);
        }
    }

    void RebuildStatusTags() {
        // A surviving status or an innate trait may still grant the same tag.
        for (const auto Tag : StatusOnly) Tags.RemoveTag(Tag);
        StatusOnly.Reset();
        for (const auto &Group : State.Statuses) AddStatusTags(Group);
    }

    void Describe(FEventTarget &Out) const {
        Out.Entity = Key.Entity;
        Out.Location = Transform.GetLocation();
        Out.Forward = Transform.GetUnitAxis(EAxis::X);
        Out.HealthFraction = FMath::Clamp(State.Health.Value / FMath::Max(State.MaxHealth, 1.f), 0.f, 1.f);
        Out.Tags = Tags;
    }

    void Describe(FMythicTriggerParty &Out) const {
        Out.Contact.Kind = EMythicCombatQueryHitKind::MassEntity;
        Out.Contact.EntityId = Key.Id;
        Out.Contact.MassEntity = Key.Entity;
        Out.Contact.ImpactPoint = Transform.GetLocation();
        Out.Forward = Transform.GetUnitAxis(EAxis::X);
        Out.Tags = Tags;
        Out.Health = FMath::Clamp(State.Health.Value / FMath::Max(State.MaxHealth, 1.f), 0.f, 1.f);
    }

    float Control(FGameplayTag StateTag, bool bBonus, float Fallback) const {
        if (!Tags.HasTag(StateTag)) return 1.f;
        const auto *Rules = GetDefault<UMythicCombatSettings>();
        FMythicControlMagnitudes Values{bBonus, Rules->MaxControlReduction, Rules->MinControlMultiplier};
        for (const auto &Group : State.Statuses) {
            if (!Group.bInhibited && Group.Grants(StateTag)) Values.Add(Group.Control.Get(-1.f));
        }
        return Values.Resolve(Fallback);
    }
};

namespace {
// A status or kill can cause another hit before this one returns. Only the outer hit uses the cached buffers.
template <typename F>
bool WithDefender(TPimplPtr<FCombatant> &Cached, F &&Visit) {
    if (!Cached) {
        FCombatant Nested;
        return Visit(Nested);
    }
    auto Row = MoveTemp(Cached);
    const bool bApplied = Visit(*Row);
    Row->Gear.Reset();
    Cached = MoveTemp(Row);
    return bApplied;
}

}

struct FProfile {
    enum ESlot {
        Maximum, Armor, Incoming, Damage, ShieldCap, HealthRate, ShieldRate,
        StaminaCap, StaminaRate, Movement, LifePerHit, LifePerKill
    };
    struct FConditional {
        int32 Slot;
        uint8 Mask;
    };
    struct FExposure {
        FGameplayTag Status;
        TConstArrayView<FMythicEffectModifier> Modifiers;
        int32 First;
    };
    struct FPassive {
        FGameplayTag Tag;
        FGameplayTagContainer Grants;
        int32 First;
        int32 Count;
    };
    using FSeed = FMythicResidentGear::FSeed;

    const UWorld *World = nullptr;
    TArray<TSubclassOf<UMythicEffect>> Effects;
    TArray<FMythicStat> Keys{STAT_MAX_HEALTH,
        STAT_ARMOR, STAT_INCOMING_DAMAGE_MULTIPLIER, STAT_DAMAGE_PER_HIT,
        STAT_MAX_SHIELD, STAT_HEALTH_REGEN_RATE, STAT_SHIELD_REGEN_RATE,
        STAT_MAX_STAMINA, STAT_STAMINA_REGEN_RATE,
        STAT_MOVEMENT_SPEED_MULTIPLIER, STAT_LIFE_PER_HIT, STAT_LIFE_PER_KILL,
        STAT_ATTACK_SPEED, STAT_CRITICAL_HIT_CHANCE,
        STAT_CRITICAL_HIT_DAMAGE, STAT_OUTGOING_DAMAGE_MULTIPLIER, STAT_DODGE_CHANCE};
    TArray<FModifierValue> Defaults;
    TArray<FModifierValue> ForecastValues;
    TArray<FModifierInput> Inputs;
    TArray<FConditional> Conditions;
    const UMythicStatusRegistry *Registry = nullptr;
    TArray<FExposure> Exposures;
    TConstArrayView<FMythicMappedSurvivalStatus> Survival;
    FModifierPlan Plan;
    FModifierWorkspace Work;
    TMap<FMythicStat, int32> Slots;
    uint8 Supported = 0;
    int32 HealthScale = INDEX_NONE;
    int32 DamageScale = INDEX_NONE;

    const UMythicNpcAffixPool *Pool = nullptr;
    TArray<FPassive> Passives;
    FGameplayTagContainer Unsupported;
    TMap<FGameplayTag, TArray<FSeed>> Seeds;

    bool BindExposure(const UMythicStatusEffectDefinition &Definition, TArray<FModifierRule> &Rules) {
        const auto *Effect = Definition.EffectToApply.GetDefaultObject();
        if (!Effect || !UnsupportedExposure(*Effect).IsEmpty()) return false;
        const auto Id = FGuid::NewDeterministicGuid(Effect->GetPathName());
        Exposures.Add({Definition.StatusType, Effect->Modifiers, Inputs.Num()});
        for (int32 I = 0; I < Effect->Modifiers.Num(); ++I) {
            Rules.Add({Id, I, Keys.AddUnique(Effect->Modifiers[I].Stat), INDEX_NONE, 0, 0, EModifierOp::AddBase});
            Inputs.Add({0.f, true, false});
        }
        return true;
    }

    bool SupportsExposure(FGameplayTag Status) const {
        return Exposures.ContainsByPredicate([Status](const auto &Item) { return Item.Status == Status; });
    }

    bool SupportsGroups(TConstArrayView<FMythicStatusSpill> Groups) const {
        for (const auto &Group : Groups) {
            if (Group.Source.IsValid()) continue;
            // An environmental hit can have a damage schedule without a character to credit.
            const auto *Definition = Registry->FindStatus(Group.Status);
            if (!Definition || (Definition->bWorldExposure && (!Group.bWorldSource || !SupportsExposure(Group.Status)))) return false;
        }
        return true;
    }

    bool BindPassive(const FMythicNpcAffixDef &Def, TArray<FModifierRule> &Rules) {
        if (!Def.GrantedGE) return true;
        const auto &Effect = *Def.GrantedGE.GetDefaultObject();
        if (Effect.Lifetime != EMassEffectLifetime::Infinite || !UnsupportedHold(Effect, true).IsEmpty()) return false;
        TArray<float, TInlineAllocator<4>> Amounts;
        if (!ReadAmounts(Effect, 1.f, NothingSupplied, Amounts)) return false;
        const FGuid Id = FGuid::NewDeterministicGuid(Def.AffixTag.ToString());
        Passives.Add({Def.AffixTag, Effect.GrantedTags, Inputs.Num(), Amounts.Num()});
        for (int32 I = 0; I < Amounts.Num(); ++I) {
            const auto &Mod = Effect.Modifiers[I];
            Rules.Add({Id, I, Keys.AddUnique(Mod.Stat), INDEX_NONE, 0, 0, EModifierOp(Mod.Operation)});
            Inputs.Add({Amounts[I], true, false});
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
            for (const auto &[Stat, Xp] : Job.Proficiencies) {
                const int32 *Slot = Slots.Find(Stat);
                if (!Slot) return false;
                Changes.Add({*Slot, Defaults[*Slot].Base + Xp});
            }
        }
        return true;
    }

    bool Compile(const UWorld &SourceWorld, TConstArrayView<TSubclassOf<UMythicEffect>> Classes,
            TConstArrayView<FMythicNpcAssignment> Assignments, FString &Error) {
        World = &SourceWorld;
        const auto *Game = World->GetGameInstance();
        Registry = Game ? Game->GetSubsystem<UMythicStatusRegistry>() : nullptr;
        if (!Registry) return false;
        Effects.Append(Classes.GetData(), Classes.Num());
        FMythicStartingStats Start;
        TArray<FText> Problems;
        Start.Read(Effects, Keys, Problems);
        if (!Problems.IsEmpty()) {
            Error = FText::Join(FText::FromString(TEXT("\n")), Problems).ToString();
            return false;
        }
        TArray<FModifierRule> Rules;
        TArray<FModifierCalculation> Calculations;
        for (auto &Row : Start.Derived) {
            Rules.Add({FGuid::NewDeterministicGuid(Row.Effect->GetPathName()), Row.Modifier, Row.Slot, INDEX_NONE, 0, 0, Row.Op, Calculations.Num()});
            Calculations.Add(MoveTemp(Row.Calculation));
        }
        const auto *Scale = GetDefault<UMythicGE_CombatScaling>();
        const auto Source = FGuid::NewDeterministicGuid(Scale->GetPathName());
        for (int32 I = 0; I < Scale->Modifiers.Num(); ++I) {
            const auto &Mod = Scale->Modifiers[I];
            const auto Caller = Mod.Amount.GetSuppliedTag();
            if (Mod.Operation != EMassAbilityOperation::MultiplyCompound) return false;
            const int32 Slot = Keys.IndexOfByKey(Mod.Stat);
            if (Slot == Maximum && Caller == GAS_SETBYCALLER_SCALING_HEALTH && HealthScale == INDEX_NONE) HealthScale = Rules.Num();
            else if (Slot == Damage && Caller == GAS_SETBYCALLER_SCALING_DAMAGE && DamageScale == INDEX_NONE) DamageScale = Rules.Num();
            else return false;
            Rules.Add({Source, I, Slot, INDEX_NONE, 0, 0, EModifierOp::MultiplyCompound});
        }
        if (HealthScale == INDEX_NONE || DamageScale == INDEX_NONE) return false;
        Inputs.SetNum(Rules.Num());
        Survival = Registry->GetSurvivalEffects();
        for (const auto &Row : Survival) {
            if (!Row.Bit || (Supported & Row.Bit)) return false;
            Supported |= Row.Bit;
            const auto *Effect = Row.Effect.GetDefaultObject();
            if (!Effect) continue;
            const auto Id = FGuid::NewDeterministicGuid(Effect->GetPathName());
            for (int32 I = 0; I < Effect->Modifiers.Num(); ++I) {
                const auto &Mod = Effect->Modifiers[I];
                float Value = 0.f;
                if (!Mod.Amount.ReadNumber(1.f, Value)) return false;
                Conditions.Add({Rules.Num(), Row.Bit});
                Inputs.Add({Value});
                Rules.Add({Id, I, Keys.AddUnique(Mod.Stat), INDEX_NONE, 0, 0, EModifierOp::AddBase});
            }
        }
        for (const auto *Definition : Registry->GetAllStatuses()) {
            if (Definition->IncomingBuildupMultiplier.IsValid()) Keys.AddUnique(Definition->IncomingBuildupMultiplier);
            if (Definition->bWorldExposure && !BindExposure(*Definition, Rules)) {
                UE_LOG(Myth, Error, TEXT("Unsupported Mass world exposure %s"), *Definition->GetName());
            }
        }
        for (const auto &Def : UMythicNpcAffixPool::Resolve(Pool)) {
            if (!BindPassive(Def, Rules)) {
                Unsupported.AddTag(Def.AffixTag);
                UE_LOG(Myth, Error, TEXT("Cannot compile NPC affix %s in %s for Mass combat."),
                    *Def.AffixTag.ToString(), *GetNameSafe(Pool));
            }
        }
        const auto &Ruleset = *GetDefault<UMythicCombatSettings>();
        Keys.AddUnique(STAT_STATUS_THRESHOLD_REDUCTION);
        Keys.AddUnique(STAT_STATUS_BUILDUP_MULTIPLIER);
        const auto &Named = UMythicStatusRegistry::GetStats();
        for (const auto *List : {&Named.Chances, &Named.Resistances, &Named.Scaling}) {
            for (const auto &Key : *List) Keys.AddUnique(Key);
        }
        Keys.AddUnique(STAT_POISE);
        Keys.AddUnique(STAT_STRENGTH);
        Keys.AddUnique(STAT_POWER);
        Keys.AddUnique(STAT_BONUS_DAMAGE_TO_SUPERIOR_ENEMIES);
        Keys.AddUnique(STAT_INCREASED_DAMAGE_TO_ENEMIES_UNDER_STATUS_EFFECTS);
        Keys.AddUnique(STAT_DECREASED_DAMAGE_FROM_ENEMIES_UNDER_STATUS_EFFECTS);
        Keys.AddUnique(STAT_ELEMENTAL_DAMAGE_REDUCTION);
        for (const auto &Row : Ruleset.StatContributions.Contributions) {
            if (Row.TargetAttribute == STAT_DAMAGE_PER_HIT && Row.SourceStat.IsValid()) Keys.AddUnique(Row.SourceStat);
        }
        for (const auto &Key : Ruleset.DamageCompose.IncreasedBucketAttributes) if (Key.IsValid()) Keys.AddUnique(Key);
        for (const auto &Key : Ruleset.DamageCompose.MoreBucketAttributes) if (Key.IsValid()) Keys.AddUnique(Key);
        if (!Assignments.IsEmpty()) {
            TArray<const UMythicStatDefinition *> Stats;
            Game->GetSubsystem<UMythicItemizationDataRegistrySubsystem>()->GetAllStatDefinitions(Stats);
            for (const auto *Stat : Stats) {
                if (Stat && Stat->bCanBeAffixTarget && !UMythicCombatComponent::IsNeed(Stat->StatTag)) {
                    Keys.AddUnique(Stat->StatTag);
                }
            }
        }
        for (const auto &Job : Assignments) {
            for (const auto &Skill : Job.Proficiencies) Keys.AddUnique(Skill.Key);
        }
        TArray<FValueRange> Limits;
        for (int32 I = 0; I < Keys.Num(); ++I) {
            const FMythicStat Key = Keys[I];
            const auto *Rule = FMythicStatRules::Get().Find(Key);
            if (!Rule || UMythicCombatComponent::IsNeed(Key)) {
                Error = FString::Printf(TEXT("%s has no stat definition, or is a need that NPC combat does not have."), *Key.GetName());
                return false;
            }
            const auto *Base = Start.Bases.Find(Key);
            const float Default = Base ? *Base : Rule->Default;
            if (!FMath::IsFinite(Default)) return false;
            Defaults.Add({Default, Default});
            Slots.Add(Key, I);
            FValueRange Range{I, {Rule->Minimum, INDEX_NONE, Rule->bLimitBase}, {Rule->Maximum, INDEX_NONE, Rule->bLimitBase}};
            if (Rule->LimitedBy.IsValid()) Range.Maximum.Slot = Keys.AddUnique(Rule->LimitedBy);
            if (Range.Minimum.Fixed > -MAX_flt || Range.Maximum.Fixed < MAX_flt || Range.Maximum.Slot != INDEX_NONE) Limits.Add(Range);
        }
        return CompileSeeds(Assignments) && Plan.Compile(Keys.Num(), Rules, Error, nullptr, Calculations, Limits);
    }

    bool Fit(FMythicResidentGear &Gear, FGameplayTag Kind, FGameplayTag Assignment) const {
        if (Gear.Kind == Kind && Gear.Job == Assignment) return true;
        auto &Stats = Gear.Stats;
        Stats.NonEquipmentBases.Reset();
        Gear.Equipped.Reset();
        const auto *Job = Seeds.Find(Assignment);
        for (const auto &Pair : Stats.Candidates) {
            const auto &Key = Pair.Value.TargetStatTag;
            if (Stats.NonEquipmentBases.Contains(Key)) continue;
            // Found gear can carry a stat that NPC combat never reads. It does nothing here.
            const auto *Slot = Slots.Find(Key);
            const auto *Override = Job && Slot ? Job->FindByPredicate([&](const auto &Seed) { return Seed.Slot == *Slot; }) : nullptr;
            Stats.NonEquipmentBases.Add(Key, Override ? Override->Value : Slot ? Defaults[*Slot].Base : 0.f);
        }
        TSet<FGuid> Winners;
        TMap<FMythicStat, float> Bases;
        if (!FMythicActionAffixSnapshot::SelectPermanent(Stats.Candidates, Winners)
            || !Stats.Compose(Winners, Bases)) return false;
        for (const auto &Base : Bases) {
            if (const auto *Slot = Slots.Find(Base.Key)) Gear.Equipped.Add({*Slot, Base.Value});
        }
        Gear.Kind = Kind;
        Gear.Job = Assignment;
        return true;
    }

    bool Begin(const FCombatant &Row, TArray<FModifierValue> &Values) {
        Values.Reset(Defaults.Num());
        Values.Append(Defaults);
        if (Row.Assignment.IsValid()) {
            if (const auto *Changes = Seeds.Find(Row.Assignment)) {
                for (const auto &Seed : *Changes) Values[Seed.Slot] = {Seed.Value, Seed.Value};
            }
        }
        if (Row.Gear) {
            if (!Fit(*Row.Gear, Row.Kind->Profile.KindTag, Row.Assignment)) return false;
            for (const auto &Seed : Row.Gear->Equipped) Values[Seed.Slot] = {Seed.Value, Seed.Value};
        }
        for (const auto &Input : Conditions) Inputs[Input.Slot].bPresent = (Input.Mask & Row.State.Needs.StatusMask) != 0;
        for (const auto &Exposure : Exposures) {
            const auto *Active = Row.State.Statuses.FindByPredicate([&](const auto &Group) {
                return Group.bWorldSource && !Group.bInhibited && Group.Status == Exposure.Status;
            });
            const auto Mods = Exposure.Modifiers;
            for (int32 I = 0; I < Mods.Num(); ++I) {
                auto &Input = Inputs[Exposure.First + I];
                Input.bPresent = Active != nullptr;
                if (Active && (!Mods[I].Amount.ReadNumber(Active->Level, Input.Magnitude)
                    || !FMath::IsFinite(Input.Magnitude))) return false;
            }
        }
        for (const auto &Passive : Passives) {
            const bool bSelected = Row.Passives.HasTagExact(Passive.Tag);
            for (int32 I = 0; I < Passive.Count; ++I) Inputs[Passive.First + I].bPresent = bSelected;
        }
        Inputs[HealthScale].Magnitude = Row.Scale.HealthMult;
        Inputs[DamageScale].Magnitude = Row.Scale.DamageMult;
        return true;
    }

    bool Evaluate(FCombatant &Row, bool bInitialize = true) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicMassCombatEvaluate);
        auto &Out = Row.State;
        if (Out.Needs.StatusMask & ~Supported) return false;
        auto &Values = Row.Attributes;
        if (!Begin(Row, Values) || !Plan.Evaluate(Values, Inputs, Work)) return false;
        if (Row.WardCapacity > 0.f) {
            // Percentage bonuses can change the size of the grant. Save the limit without it.
            Row.PermanentShield = Values[ShieldCap].Current;
            Values[ShieldCap].Base += Row.WardCapacity;
            const int32 Changed[] = {ShieldCap};
            if (!Plan.Evaluate(Values, Inputs, Work, Changed)) return false;
        }
        // A new life starts full only after tier, level and party scaling.
        Out.MaxHealth = Values[Maximum].Current;
        Out.Health = {bInitialize ? Out.MaxHealth : FMath::Min(Out.Health.Value, Out.MaxHealth), FMath::Max(0.f, Values[HealthRate].Current)};
        Out.MaxShield = Values[ShieldCap].Current;
        Out.Shield = {bInitialize ? 0.f : FMath::Min(Out.Shield.Value, Out.MaxShield), FMath::Max(0.f, Values[ShieldRate].Current)};
        Out.MaxStamina = Values[StaminaCap].Current;
        Out.Stamina = {bInitialize ? Out.MaxStamina : FMath::Min(Out.Stamina.Value, Out.MaxStamina), FMath::Max(0.f, Values[StaminaRate].Current)};
        Out.MovementMultiplier = FMath::Max(0.f, Values[Movement].Current);
        Out.Concealment = Row.Read(STAT_CONCEALMENT);
        Out.Noise = Row.Read(STAT_NOISE);
        Out.EffectivePressure = static_cast<float>(FMythicCombatPresentationProjectionRules::NaturalPressure(
            World, Row.bTrained, [&](const FMythicStat &Key, float Fallback) {
                return Row.Read(Key, Fallback);
            }));
        return Out.MaxHealth > 0.f && Out.Shield.Value >= 0.f && Values[Armor].Current >= 0.f && Values[Incoming].Current >= 0.f;
    }

    bool ApplyAction(FCombatant &Row, const FGameplayTagContainer &Facets,
            const FGameplayTagContainer &AbilityTags = FGameplayTagContainer::EmptyContainer) {
        if (!Row.Gear || !Row.Gear->bHasActions) return true;
        TMap<FMythicStat, float> Bases;
        if (!Row.Gear->Stats.Resolve(Facets,
                AbilityTags, Row.Tags, Bases) || !Begin(Row, Row.Attributes)) return false;
        for (const auto &Pair : Bases) {
            const auto *Slot = Slots.Find(Pair.Key);
            if (!Slot) return false;
            Row.Attributes[*Slot] = {Pair.Value, Pair.Value};
        }
        Row.Attributes[ShieldCap].Base += Row.WardCapacity;
        return Plan.Evaluate(Row.Attributes, Inputs, Work);
    }

    bool Forecast(FCombatant &Row) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicMassCombatForecast);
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
        if (FMath::Min(Due(Food, true), Due(Water, false)) < Full) {
            Recovery.AppendSurvivalChanges(Food, Water, Needs.StatusMask, Initial.WrittenAt, MAX_dbl,
                Survival, [](const FMythicMappedSurvivalStatus &, bool) { return true; });
        }
        // A change in hunger or thirst can push full recovery past the next penalty's expiry.
        const double Horizon = Recovery.Changes.IsEmpty() ? Full - Initial.WrittenAt : MAX_dbl;
        if (!Recovery.AppendExposureChanges(*Registry, Initial.Statuses, Horizon)) return false;
        if (Recovery.Changes.IsEmpty()) return true;
        Recovery.Changes.Sort([](const auto &A, const auto &B) { return A.At < B.At; });
        auto &Values = ForecastValues;
        if (!Begin(Row, Values)) return false;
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

struct FHitRecovery {
    float OnHit;
    float OnKill;

    explicit FHitRecovery(const FCombatant &From)
        : OnHit(From.Attributes[FProfile::LifePerHit].Current), OnKill(From.Attributes[FProfile::LifePerKill].Current) {}

    void Apply(FMythicCondition &State, bool bKilled) const {
        float &Health = State.Health.Value;
        Health = FMythicLifeRules::HealthAfterGain(Health, State.MaxHealth, OnHit);
        if (bKilled) Health = FMythicLifeRules::HealthAfterGain(Health, State.MaxHealth, OnKill);
    }
};

float FCombatant::Read(const FMythicStat &KeyToRead, float Fallback) const {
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
    if (!Actions.Prepare(*Registry, Error)) {
        UE_LOG(Myth, Error, TEXT("Cannot compile attack timing. %s"), *Error.ToString());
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
        if (!Body.Strike) continue;
        FMassAbilityActionSpec Spec;
        Spec.Tags = Body.StrikeTags;
        Spec.Windup.Fixed = Body.Windup;
        Spec.Duration.Fixed = FMath::Max(Body.StrikeDuration() - Body.Windup,
            GetDefault<UMythicCombatSettings>()->NpcStrikeMinRecoverySeconds);
        Binding.Strike = Actions.Runtime.Define(Spec, Error);
        if (Binding.Strike == INDEX_NONE) {
            UE_LOG(Myth, Error, TEXT("Cannot compile attack for %s. %s"), *Tag.ToString(), *Error.ToString());
        }
    }
    UE_LOG(Myth, Log, TEXT("Mass combat compiled %d NPC kinds with %d shared stat profiles."), Kinds.Num(), Profiles.Num());
    Attacking = MakePimpl<FCombatant>();
    Defending = MakePimpl<FCombatant>();
    bReady = true;
    return true;
}

bool FCombat::CanUse(FMassEntityManager &Manager, const FMythicStrikeTarget &Subject, bool bAttack, FTransform *Ongoing) const {
    if (!Subject.Entity.IsSet() || !Subject.Id.IsValid() || !Manager.IsEntityActive(Subject.Entity)) return false;
    const FMassEntityView View(Manager, Subject.Entity);
    const auto *Identity = View.GetFragmentDataPtr<FMythicIdentityFragment>();
    const auto *Condition = View.GetFragmentDataPtr<FMythicConditionFragment>();
    if (!Identity || Identity->GetEntityId() != Subject.Id || !Condition || !Condition->Values.Life.IsAlive()
        || View.HasTag<FMythicDeadTag>() || View.GetFragmentDataPtr<FMythicEncounterRetirementFragment>()) return false;
    const auto &Stored = Condition->Values;
    if (Stored.Subject.IsValid() && (Stored.Subject != Subject.Id || !Stored.IsSet())) return false;
    const auto *Kind = Kinds.Find(Identity->GetKindTag());
    if (!Kind || (bAttack && (!View.GetFragmentDataPtr<FMythicNpcFightFragment>()
        || !View.GetFragmentDataPtr<FMythicCombatCapsuleFragment>()))) return false;
    if (Condition->StatusSpill != INDEX_NONE) {
        if (!Living.BodyStatusSpills.IsValidIndex(Condition->StatusSpill)) return false;
        const auto &Spill = Living.BodyStatusSpills[Condition->StatusSpill];
        if (Spill.Entity != Subject.Entity || !Profiles[Kind->Profile]->SupportsGroups(Spill.Groups)) return false;
    }
    const auto *Origin = MythicNpcSpawner::ResolveOrigin(Living, *Identity);
    const auto *Definition = Living.FindKind(Identity->GetKindTag());
    const auto *Pose = View.GetFragmentDataPtr<FTransformFragment>();
    if (!Origin || !Definition) return false;
    if (Ongoing) {
        // Existing effects follow both participants into simulation. New attacks still need a body in reach.
        const auto *Grid = Living.GetTerritoryGrid();
        if (!Pose && !Grid) return false;
        *Ongoing = Pose ? Pose->GetTransform() : FTransform(Identity->GetSimulatedPosition(*Grid));
    } else if (!Pose) return false;
    const auto Data = FMythicNPCData::ForCombat(*Identity, Origin->CombatLevel);
    UMythicLivingWorldSubsystem::FCombatRole Role;
    if (!Living.ResolveCombatRole(View, Role)) return false;
    const auto Spec = Definition->MakeCombatSpec(Data, Role.bUnarmed);
    if (bAttack && (!Spec.bTrained || (Definition->Body.Strike && Kind->Strike == INDEX_NONE))) return false;
    if (Data.Assignment.IsValid() && !Spec.Job) return false;
    const auto &Profile = *Profiles[Kind->Profile];
    if (!Profile.Accepts(Spec, (Ongoing ? *Ongoing : Pose->GetTransform()).GetLocation())) return false;
    const bool bNeedsWeapon = bAttack && Definition->Body.bUseEquippedWeapon;
    if (!Role.bEquip) return !bNeedsWeapon;
    TSharedPtr<FMythicResidentGear> Gear;
    auto *Registry = Living.GetPersistentNPCRegistry();
    if (!Registry || !FMythicResidentGear::Acquire(*Living.GetWorld(), *Registry, Subject.Entity, *Identity, Gear)) return false;
    if (bNeedsWeapon && (!Gear || !Gear->Weapon.IsValid())) return false;
    return !Gear || Profile.Fit(*Gear, Identity->GetKindTag(), Data.Assignment);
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

bool FCombat::Read(FMassEntityManager &Manager, const FMythicStrikeTarget &Subject, double Now, FCombatant &Row,
        const FTransform *Ongoing, FPulse *Pulse, float Withdrawn) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicMassCombatRead);
    const FMassEntityView View(Manager, Subject.Entity);
    const auto &Identity = View.GetFragmentData<FMythicIdentityFragment>();
    const auto *Origin = MythicNpcSpawner::ResolveOrigin(Living, Identity);
    Row.Profile = Profiles[Kinds.FindChecked(Identity.GetKindTag()).Profile].Get();
    Row.Kind = Living.FindKind(Identity.GetKindTag());
    Row.Key = Subject;
    Row.Level = Origin->CombatLevel;
    Row.Transform = Ongoing ? *Ongoing : View.GetFragmentData<FTransformFragment>().GetTransform();
    const auto Data = FMythicNPCData::ForCombat(Identity, Origin->CombatLevel);
    UMythicLivingWorldSubsystem::FCombatRole Role;
    if (!Living.ResolveCombatRole(View, Role)) return false;
    const auto *Resident = Role.bEquip ? Living.GetPersistentNPCRegistry()->FindNpcInventory(Subject.Id) : nullptr;
    Row.Gear = Resident ? Resident->Gear : nullptr;
    const auto Spec = Row.Kind->MakeCombatSpec(Data, Role.bUnarmed);
    Row.bPractice = Spec.Job && Spec.Job->bPracticeTarget;
    Row.bTrained = Spec.bTrained;
    Row.Assignment = Data.Assignment;
    Row.Tier = Spec.Tier.IsValid() ? GetAITierInt(Spec.Tier) : INDEX_NONE;
    Row.Scale = Spec.ScalingFor(*Living.GetWorld());
    Row.Tags.Reset();
    Row.StatusOnly.Reset();
    Row.StatusEvents.Reset();
    const auto Owner = Participant(Subject.Entity);
    Row.WardCapacity = Shields ? Shields->ExtraCapacity(Owner) : 0.f;
    if (const auto Held = Actions.HeldItem(Owner); Held.IsValid()) {
        if (Row.Gear && Row.Gear->WeaponId == Held && Row.Gear->Defense.IsValid()) {
            Actions.Runtime.AppendTags(Owner, Row.Tags);
        } else {
            Actions.Release(Owner, true);
        }
    }
    Row.Profile->ReadPassives(Spec, Row);
    Row.Tags.AppendTags(Spec.Job ? Spec.Job->Traits : Row.Kind->Traits);
    for (const auto &Tag : {Spec.Kind, Spec.Tier, Spec.Bestiary}) if (Tag.IsValid()) Row.Tags.AddTag(Tag);
    if (const auto *Mind = View.GetFragmentDataPtr<FMythicSocialFragment>(); Mind && Mind->Emotions) {
        MythicBrain::VisitEmotions(Mind->Emotions, [&](uint8, FGameplayTag Tag) { Row.Tags.AddTag(Tag); });
    }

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
        if (Spill.Entity != Subject.Entity || !Row.Profile->SupportsGroups(Spill.Groups)) return false;
        Groups = Spill.Groups;
        Recovery = &Spill.Recovery;
    }
    // Resolve old rates before applying the current party and survival bonuses.
    double Until = Now - Saved.WrittenAt;
    if (Pulse) {
        // Subtracting a large world time may round the exact scheduled pulse down.
        for (const auto &Group : Groups) {
            if (Saved.WrittenAt + Group.FirstPulse <= Now) Until = FMath::Max(Until, Group.FirstPulse);
        }
    }
    const FMythicStatusProjection Projection(Saved, Groups, *Recovery, Until, Pulse && Pulse->bLive);
    if (Pulse) {
        if (Projection.DueGroup == INDEX_NONE) return false;
        Pulse->Group = Groups[Projection.DueGroup];
        Pulse->Payment = Projection.Payment;
    } else if (Projection.LethalGroup != INDEX_NONE) return false;
    const double Elapsed = Projection.Elapsed;
    auto &Current = Row.State;
    static_cast<FMythicConditionValues &>(Current) = Saved;
    Current.WrittenAt = Pulse ? Saved.WrittenAt + Elapsed : Now;
    Current.Subject = Subject.Id;
    Current.Statuses.Reset();
    for (int32 Index = 0; Index < Groups.Num(); ++Index) {
        const auto &Group = Groups[Index];
        const double Next = Projection.Next[Index] + (Index == Projection.DueGroup ? Group.Period : 0.);
        if (Group.Remaining <= Elapsed && (Group.Period == 0. || Next > Group.Remaining)) continue;
        auto &Active = Current.Statuses.Add_GetRef(Group);
        Active.Remaining -= Elapsed;
        Active.FirstPulse = FMath::Clamp(Next - Elapsed, 0., Group.Period);
        Row.AddStatusTags(Active);
    }
    Current.Recovery.Changes.Reset();
    Current.Recovery.ImmuneUntil = 0.;
    Current.Recovery.Controls.Reset();
    if (Recovery->ImmuneUntil > Current.WrittenAt) {
        Current.Recovery.ImmuneUntil = Recovery->ImmuneUntil;
        Row.AddBodyTag(GAS_IMMUNE_HARDCC);
    }
    if (!Recovery->Controls.IsEmpty()) {
        const auto Tier = FMythicCrowdControlRules::ConfigForTier(GetDefault<UMythicCombatSettings>()->CcEscalationByTier, Row.Tier);
        for (const auto &Control : Recovery->Controls) {
            if (Control.Track.ActiveAt(Current.WrittenAt, Tier)) Current.Recovery.Controls.Add(Control);
        }
    }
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
    if (Current.Life.InCombatUntil > Current.WrittenAt) Row.AddBodyTag(GAS_STATE_INCOMBAT);
    Current.Health.Value = FMath::Min(Projection.Health, Current.MaxHealth);
    Current.Shield.Value = FMath::Clamp(Projection.Shield - Withdrawn, 0.f, Current.MaxShield);
    Current.Stamina.Value = FMath::Min(Current.MaxStamina, Recovery->Read(Saved.Stamina, Elapsed,
        Saved.MaxStamina, &FMythicRecovery::FChange::Stamina));
    Current.Strain = MythicEncounter::DecayStrain(Saved.Strain, Elapsed, MythicEncounter::GetTuning());
    const float Decay = GetDefault<UMythicCombatSettings>()->StatusBuildupDecayPerSecond;
    for (float &Value : Current.Buildups) Value = UMythicCombatComponent::ComputeBuildupAfterDecay(Value, Decay, static_cast<float>(Elapsed));
    return Current.Health.Value > 0.f;
}

bool FCombat::Read(FMassEntityManager &Manager, const FMythicStrikeTarget &Subject, FCombatant &Row) {
    return Read(Manager, Subject, UMythicClockSubsystem::Now(*Living.GetWorld()), Row);
}

bool FCombat::HasAction(FMassEntityHandle Entity) const {
    const auto Owner = Participant(Entity);
    return Strikes.Contains(Owner) || Actions.HeldItem(Owner).IsValid();
}

bool FCombat::IsStriking(FMassEntityHandle Entity, const FMythicEntityId &Id, const FMythicStrikeTarget &Victim) const {
    const auto *Strike = Strikes.Find(Participant(Entity));
    return Strike && Strike->Attacker.Id == Id && Strike->Victim.Id == Victim.Id && Strike->Victim.Entity == Victim.Entity;
}

bool FCombat::CanStrike(FMassEntityManager &Manager, FMassEntityHandle Entity, const FMythicStrikeTarget &Victim) const {
    if (!bReady || !Victim.IsSet() || Victim.Entity == Entity || !Manager.IsEntityActive(Entity)) return false;
    const auto *Identity = Manager.GetFragmentDataPtr<FMythicIdentityFragment>(Entity);
    return Identity && CanUse(Manager, {Entity, Identity->GetEntityId()}, true)
        && (Victim.Entity.IsSet() ? CanUse(Manager, Victim, false) : Victim.GetActor() != nullptr);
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
    const auto Now = UMythicClockSubsystem::Now(World);
    if (!Brain || !Brain->GetEngagements().Holds(Identity.GetEntityId(), Victim.Id)
        || !Living.CanRespond(View, Identity.GetEntityId(), Now) || !Victim.Resolve(World, Bounds)) return false;

    const auto Tag = Identity.GetKindTag();
    const auto &Body = Living.FindKind(Tag)->Body;
    int32 Action = Kinds.FindChecked(Tag).Strike;
    FStrike Strike{{Entity, Identity.GetEntityId()}, Victim, {}, Fight.Reach};
    int32 Variant = 0;
    float Rate = 1.f;
    float Duration = Body.StrikeDuration();
    if (Body.Strike) {
        if (!FMythicStrikeTarget::NaturalContact(FrameAtContact(View), Bounds, Fight.Reach, Hit)) return false;
    } else {
        ON_SCOPE_EXIT { Attacking->Gear.Reset(); };
        if (!Read(Manager, Strike.Attacker, Now, *Attacking) || !Attacking->Gear) return false;
        const auto &Gear = *Attacking->Gear;
        const auto *Weapon = Gear.Weapon.Get();
        const auto *Montage = Weapon ? Weapon->AttackConfig.AttackMontage.Get() : nullptr;
        if (!Montage || Montage->GetNumSections() <= 0) return false;
        FRandomStream Choice(HashCombine(GetTypeHash(Gear.WeaponId), GetTypeHash(Sequence + 1)));
        Variant = Choice.RandHelper(Montage->GetNumSections());
        Strike.Weapon = Gear.WeaponId;
        Action = Actions.BindWeapon(*Weapon, *Montage, Variant);
        if (Action == INDEX_NONE || !Attacking->Profile->ApplyAction(*Attacking, Gear.WeaponTags)) return false;
        Rate = GetDefault<UMythicCombatSettings>()->AttackPlayRate(Attacking->Read(STAT_ATTACK_SPEED));
        Duration = Montage->GetSectionLength(Variant) / Rate;
    }
    Strike.Action = Action;
    if (!Actions.Start(Source, Participant(Victim.Entity), Action, ++Sequence, Rate, Strike.Handle)) return false;
    Strikes.Add(Source, Strike);
    Living.GetSigns()->MakeNoise(Identity.GetEntityId(), TAG_Sign_Noise_Fight, Bounds.Center);
    MythicMassRowEvents::RecordForEntity(World, Entity, EMythicMassRowEventKind::Swing, static_cast<uint8>(Variant), Duration);
    return true;
}

void FCombat::Defend(FMassEntityManager &Manager, const FMythicStrikeTarget &Subject, bool bHold) {
    const auto Owner = Participant(Subject.Entity);
    const auto Held = Actions.HeldItem(Owner);
    if (!bHold) {
        if (Held.IsValid()) Actions.Release(Owner, false);
        return;
    }
    if (!bReady || Strikes.Contains(Owner)) return;
    auto *Registry = Living.GetPersistentNPCRegistry();
    const auto *Resident = Registry ? Registry->FindNpcInventory(Subject.Id) : nullptr;
    const auto *Gear = Resident ? Resident->Gear.Get() : nullptr;
    if (Held.IsValid()) {
        if (Gear && Gear->WeaponId == Held && Gear->Defense.IsValid()) return;
        Actions.Release(Owner, true);
    }
    if (!Resident || (Gear && !Gear->Defense.IsValid())
        || (!Gear && Resident->Possessions.IsEmpty() && Resident->InventorySnapshot.IsEmpty())
        || !CanUse(Manager, Subject, true)
        || !Living.CanRespond(FMassEntityView(Manager, Subject.Entity), Subject.Id, UMythicClockSubsystem::Now(*Living.GetWorld()))) return;
    Resident = Registry->FindNpcInventory(Subject.Id);
    Gear = Resident ? Resident->Gear.Get() : nullptr;
    const auto *Defense = Gear ? Gear->Defense.Get() : nullptr;
    if (Defense) Actions.Hold(Owner, Gear->WeaponId, *Defense);
}

void FCombat::Cancel(FMassEntityHandle Entity) {
    CancelStrike(Entity);
    Actions.Release(Participant(Entity), true);
}

void FCombat::CancelStrike(FMassEntityHandle Entity) {
    FStrike Strike;
    if (Strikes.RemoveAndCopyValue(Participant(Entity), Strike)) Actions.Runtime.Revoke(Strike.Handle.Grant);
}

void FCombat::PrepareEquipment(FMassEntityManager &Manager) {
    if (PendingEquipment.IsEmpty()) return;
    const auto *Items = UGameInstance::GetSubsystem<UItemizationSubsystem>(Living.GetWorld()->GetGameInstance());
    if (!Items || !Items->AreItemCreationClosuresPrewarmed()) return;
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcPrepareEquipment);
    int32 Remaining = UMythicPopulationSettings::Get().Agents.EquipmentPerFrame;
    while (Remaining-- > 0 && !PendingEquipment.IsEmpty()) {
        const auto Entity = PendingEquipment.PopFrontValue();
        if (!Manager.IsEntityActive(Entity) || !Manager.DoesEntityHaveElement<FMythicNpcAgentFragment>(Entity)) continue;
        const auto &Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
        // A strike before this turn prepares the same rolls on demand.
        const FMythicStrikeTarget Self{Entity, Identity.GetEntityId()};
        const bool bCanTakePart = CanUse(Manager, Self, false);
        const auto *Kind = Living.FindKind(Identity.GetKindTag());
        auto *Fight = Manager.GetFragmentDataPtr<FMythicNpcFightFragment>(Entity);
        if (!Kind || !Kind->Body.bUseEquippedWeapon || !Fight) continue;
        const bool bArmed = FMythicResidentPack::IsArmed(Living, Self.Id);
        Fight->Reach = bArmed ? UMythicDecisionSettings::Get().MeleeAttackRange : 0.f;
        if (!bCanTakePart || (!bArmed && Fight->StartingPressure <= 0.f)) continue;
        // The estimate from their template leaves out what they wear and carry.
        WithDefender(Defending, [&](FCombatant &Row) {
            if (!Read(Manager, Self, Row)) return false;
            Fight->StartingPressure = Row.State.EffectivePressure;
            auto &Body = Manager.GetFragmentDataChecked<FMythicConditionFragment>(Entity).Values;
            if (Body.IsSet()) Body.EffectivePressure = Row.State.EffectivePressure;
            return true;
        });
    }
}

void FCombat::Advance(FMassEntityManager &Manager, UMythicCognitiveBrainSubsystem &Brain, double Now) {
    if (!Prepare()) return;
    AdvancePulses(Manager, Now);
    const auto Through = FTimespan::FromSeconds(Now);
    FActionEvent Event;
    while (Actions.Runtime.Poll(Through, Event)) {
        auto *Active = Strikes.Find(Event.Source);
        if (!Active || Active->Handle != Event.Handle || Participant(Active->Victim.Entity) != Event.Target) continue;
        const auto Strike = *Active;
        const bool bOwnsTurn = Brain.GetEngagements().Holds(Strike.Attacker.Id, Strike.Victim.Id);
        if (bOwnsTurn && Active->NextSample != INDEX_NONE) {
            const auto AtContact = Strike.Weapon.IsValid() ? EActionStage::Signal : EActionStage::Ready;
            if (Event.Stage == AtContact) {
                ++Active->NextSample;
                Contact(Manager, Strike, Now);
            }
        }
        if (Event.Stage == EActionStage::Cancelled || Event.Stage == EActionStage::Completed || !bOwnsTurn) {
            Cancel(Strike.Attacker.Entity);
            if (bOwnsTurn) Brain.ReleaseStrike(Strike.Attacker.Id);
        }
    }
    PrepareEquipment(Manager);
}

void FCombat::Contact(FMassEntityManager &Manager, const FStrike &Strike, double Now) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicMassCombatContact);
    if (!CanUse(Manager, Strike.Attacker, true)
        || (Strike.Victim.Entity.IsSet() && !CanUse(Manager, Strike.Victim, false))) return;
    const FMassEntityView Attacker(Manager, Strike.Attacker.Entity);
    if (!Living.CanRespond(Attacker, Strike.Attacker.Id, Now)) return;
    UWorld &World = *Living.GetWorld();
    const auto Frame = FrameAtContact(Attacker);
    FMythicCombatCapsule Bounds;
    FMythicCombatQueryHit Touch;
    if (!Strike.Victim.Resolve(World, Bounds)) return;
    auto *Player = Strike.Victim.GetActor();
    FGameplayTagContainer WeaponTags;
    const bool bArmed = Strike.Weapon.IsValid();
    if (!bArmed) {
        if (!FMythicStrikeTarget::NaturalContact(Frame, Bounds, Strike.Reach, Touch)
            || !FMythicCombatQueryResolver::HasLineOfSight(World, Frame.GetLocation(), Touch.ImpactPoint, nullptr, Player)) return;
        if (Player) {
            Touch.Actor = Player;
            Touch.Component = Cast<UPrimitiveComponent>(Player->GetRootComponent());
        }
    } else {
        const auto *Resident = Living.GetPersistentNPCRegistry()->FindNpcInventory(Strike.Attacker.Id);
        const auto Gear = Resident ? Resident->Gear : nullptr;
        if (!Gear || !Gear->Weapon.IsValid() || Gear->WeaponId != Strike.Weapon) return;
        const auto *Notify = Actions.Sample(Strike.Action, Strike.NextSample);
        const auto *Previous = Actions.Sample(Strike.Action, Strike.NextSample - 1);
        if (!Notify || !FMythicCombatQueryResolver::HasLineOfSight(World, Frame.GetLocation(), Bounds.Center, nullptr, Player)) return;
        FMythicCombatQueryFilter Filter;
        Filter.SourceEntityId = Strike.Attacker.Id;
        if (!Strike.Victim.WeaponContact(World, Notify->Sweep(Frame, Previous), Filter, Touch)) return;
        auto *Active = Strikes.Find(Participant(Strike.Attacker.Entity));
        if (!Active || Active->Handle != Strike.Handle) return;
        Active->NextSample = INDEX_NONE;
        WeaponTags = Gear->WeaponTags;
        Gear->Wear(true, GetDefault<UMythicCombatSettings>()->WeaponWearPerHit);
    }
    ON_SCOPE_EXIT { Attacking->Gear.Reset(); };
    if (!Read(Manager, Strike.Attacker, Now, *Attacking)) return;
    auto &Body = *Attacking;
    const auto ReadStat = [&](const FMythicStat &Key, const FGameplayTagContainer &) { return Body.Read(Key); };
    const auto &Facets = bArmed ? WeaponTags : Body.Kind->Body.StrikeTags;
    if (!Body.Profile->ApplyAction(Body, Facets, bArmed ? FGameplayTagContainer::EmptyContainer : Facets)) return;
    const auto Origin = bArmed ? GAS_HIT_DIRECTWEAPON.GetTag() : GAS_HIT_NATURALATTACK.GetTag();
    FAttack Attack{Body.Key.Id, Body.Transform.GetLocation(), Body.Tags, WeaponTags, Facets, Origin, ReadStat};
    Attack.Control = Body.Control(GAS_DEBUFF_WEAKENED, false, GetDefault<UMythicCombatSettings>()->WeakenedDamagePenalty);
    if (const auto *Weapon = bArmed ? Body.Gear->Weapon.Get() : nullptr) Attack.DeathImpact = Weapon->GetDeathImpactScale();
    const auto Hit = Touch.ToHitResult(Frame.GetLocation());
    if (Player) {
        HitPlayer(Manager, Body, *Player, Attack, Hit, Now);
    } else {
        WithDefender(Defending, [&](FCombatant &Target) {
            return Read(Manager, Strike.Victim, Now, Target)
                && Resolve(Manager, &Attack, Attacking.Get(), Target, Hit, {}, nullptr);
        });
    }
}

namespace {
void React(FCombatant &Owner, const FMythicTriggerEvent &Event, FGuid Activation) {
    const auto &Empty = FGameplayTagContainer::EmptyContainer;
    const auto ReadStat = [&](const FMythicStat &Attribute, const FGameplayTagContainer &) { return Owner.Read(Attribute); };
    FAttack Source{Owner.Key.Id, Event.Owner.Contact.ImpactPoint, Event.Owner.Tags, Empty, Empty, GAS_HIT_TALENT, ReadStat};
    Source.Activation = Activation;
    for (auto &Talent : Owner.Gear->Talents) {
        const auto *Definition = Talent.Definition.Get();
        if (Talent.bBroken || !Definition || !Talent.State.ListensFor(Event.Tag)) continue;
        const auto InUse = [&](const UTalentDefinition *Candidate) {
            return Owner.Gear->Talents.ContainsByPredicate([Candidate](const auto &Other) {
                return !Other.bBroken && (Other.Definition.Get() == Candidate || Other.State.Borrowed() == Candidate);
            });
        };
        Talent.State.React(*Definition, Event, Source, [&] { return !Talent.bBroken; }, InUse);
    }
}

/** A wound makes people think again, and whoever cannot bear the pain cries out. */
void NoteWound(UWorld &World, const UMythicLivingWorldSubsystem &Living, const FMythicStrikeTarget &Victim, const FMythicNpcFightFragment &Fight,
        const FVector &Place, float Before, float After, double Now) {
    const auto &Rules = UMythicDecisionSettings::Get().Behavior;
    const auto CountSteps = [&Rules](float Health) { return FMath::CeilToInt32(Health / Rules.WoundShare); };
    auto *Brain = World.GetSubsystem<UMythicCognitiveBrainSubsystem>();
    if (Brain && CountSteps(Before) != CountSteps(After)) Brain->LookInto(Victim.Entity, Victim.Id, Now);
    if (Before - After >= FMath::Lerp(Rules.CryShare, 1.f, Fight.FindCourage())) {
        Living.GetSigns()->MakeNoise(Victim.Id, TAG_Sign_Noise_Shout, Place);
    }
}

struct FApplication {
    UWorld &World;
    FCombatant &Target;
    const FAttack *Source;
    const MythicCombat::FHitRollKey &Key;
    const UMythicStatusRegistry &Registry;
    const UMythicCombatSettings &Settings;

    /** True when somebody is brave enough to ignore a blow with this share of the force that would stagger them. */
    bool ShrugsOff(float Force) const {
        const auto &Manager = World.GetSubsystem<UMassEntitySubsystem>()->GetEntityManager();
        const auto *Fight = Manager.GetFragmentDataPtr<FMythicNpcFightFragment>(Target.Key.Entity);
        return Fight && Force < UMythicDecisionSettings::Get().Behavior.SteadyShare * FMath::Max(0.f, Fight->Nerve);
    }

    void Respond(const UMythicStatusEffectDefinition &Definition, const FMythicStatusReaction *Reaction, uint32 Branch) const {
        if (Reaction && Reaction->bConsumeExistingStatus) Consume(Reaction->RequiredTargetTag);
        UMythicStatusRegistry::VisitStatusEvents(Definition, Reaction, [&](FGameplayTag Event, FGameplayTag Cue, float) {
            const bool bListens = Target.ListensFor(Event);
            if (!bListens && !Cue.IsValid()) return;
            Target.StatusEvents.Add({bListens ? Event : FGameplayTag{}, Definition.StatusType, Cue,
                Source ? Source->Id : FMythicEntityId{}, Key, Source ? Source->Activation : FGuid{}, Branch,
                Source && bListens ? Source->Reactions : FMythicReactionPath{}});
        });
    }

    void Consume(FGameplayTag State) const {
        const auto Removed = Target.State.Statuses.RemoveAll([State](const FMythicStatusSpill &Group) {
            return Group.Grants(State);
        });
        if (Removed) Target.RebuildStatusTags();
    }

    bool Grant(const UMythicStatusEffectDefinition &Definition, float Duration, float Level = 1.f) const {
        const auto *Effect = Definition.EffectToApply.GetDefaultObject();
        if (!Effect || Definition.bWorldExposure != (Source == nullptr)) return false;
        const auto Owner = Source ? Source->Id : FMythicEntityId{};
        auto &Groups = Target.State.Statuses;
        const auto Policy = MythicEffectTranslation::LifetimeOf(*Effect);
        const int32 Index = Policy.Group == EGroupBy::Independent ? INDEX_NONE : Groups.IndexOfByPredicate([&](const auto &Group) {
            return Group.Status == Definition.StatusType && (Policy.Group != EGroupBy::Source || Group.Source == Owner);
        });
        auto *Previous = Index == INDEX_NONE ? nullptr : &Groups[Index];
        const int32 Count = Previous ? Previous->Stacks : 0;
        int32 Stacks;
        const auto Result = Policy.Stack(Count, 1, Stacks);
        if (Result != EApplyResult::Accepted) {
            if (Result == EApplyResult::Cleared) {
                Groups.RemoveAt(Index, 1, EAllowShrinking::No);
                Target.RebuildStatusTags();
            }
            return false;
        }
        const auto &Tags = Source ? Source->Tags : FGameplayTagContainer::EmptyContainer;
        const auto Read = [&](const FMythicStat &Attribute) { return Source ? Source->Read(Attribute, Target.Tags) : 0.f; };
        const FMythicStrikeStats Stats{Tags, Read};
        const auto Roll = Source ? FMythicStatusRoll(Definition, Stats, Duration, Policy.Limit, Count)
            : FMythicStatusRoll(Definition, FMythicEffectContextHandle{}, Duration, Policy.Limit);
        const auto Values = Roll.Resolve(Key, Source ? Source->Branch : 0, Count, Previous ? Previous->Damage : 0.f,
            Previous ? Previous->Control.Get(-1.f) : -1.f);
        if (!(Values.Duration > 0.f) || !FMath::IsFinite(Values.Duration)) return false;
        const auto *Reaction = Definition.SelectReaction(Target.Tags);
        if (Reaction && Reaction->bSuppressStatusApplication) {
            Respond(Definition, Reaction, Values.Branch);
            return true;
        }
        const double OldDuration = Previous ? Previous->Remaining : 0.;
        auto &Group = Previous ? *Previous : Groups.AddDefaulted_GetRef();
        Group.Status = Definition.StatusType;
        Group.GrantedState = Definition.GrantedStateTag;
        if (!Previous) Group.GrantedTags = Effect->GrantedTags.GetGameplayTagArray();
        Group.Source = Owner;
        Group.bWorldSource = Definition.bWorldExposure;
        Group.Level = Level;
        Group.SourceTags = Tags;
        Group.Rolls = Key;
        Group.Activation = Source ? Source->Activation : FGuid{};
        Group.Branch = Values.Branch;
        Group.Reactions = Source ? Source->Reactions : FMythicReactionPath{};
        Group.Stacks = Stacks;
        Group.Damage = Values.Damage;
        Group.Control = Values.Control;
        Group.Remaining = Values.Duration;
        if (Previous && Policy.Reapply == EReapply::Keep) Group.Remaining = OldDuration;
        if (Previous && Policy.Reapply == EReapply::Extend) Group.Remaining += OldDuration;
        Group.Period = Effect->Period;
        if (!Previous || Policy.bResetPeriod) {
            Group.FirstPulse = Policy.bExecuteOnApply ? 0. : Group.Period;
        }
        if (!Previous) Group.PulseOrder = Groups.Num() > 1 ? Groups[Groups.Num() - 2].PulseOrder + 1 : 0;
        if (Group.Period > 0. && Group.Damage > 0.f) {
            const auto &Rules = Settings.DamageOrigins.FindChecked(GAS_HIT_PERIODIC);
            if (Rules.bTargetModifiers) {
                Group.Incoming = Target.Read(STAT_INCOMING_DAMAGE_MULTIPLIER, 1.f);
                if (Settings.DealsElementalDamage(Group.Status)) {
                    Group.Incoming *= FMythicTargetDamageRules{Rules}.ElementalMultiplier(Target.Read(STAT_ELEMENTAL_DAMAGE_REDUCTION));
                }
            }
            if (Rules.bArmor) {
                const auto *State = World.GetGameState<AMythicGameState>();
                if (State) Group.ArmorMitigation = State->GetArmorMitigation(Target.Read(STAT_ARMOR));
            }
        }
        if (!Previous) Target.AddStatusTags(Group);
        Respond(Definition, Reaction, Values.Branch);
        return true;
    }

    bool Apply(const UMythicStatusEffectDefinition &Definition, float Duration,
            TOptional<float> Gain = {}, bool bPoise = false) const {
        if (!Source) return false;
        auto &State = Target.State;
        const auto &Poise = Settings.Poise;
        auto &History = State.Recovery.Controls;
        const bool bImmune = Definition.bHardCrowdControl && Target.Tags.HasTag(GAS_IMMUNE_HARDCC);
        FMythicCcResolution Trigger;
        FMythicCcEscalationConfig Tier;
        int32 Prior = INDEX_NONE;
        if (Definition.bHardCrowdControl && !bImmune) {
            Tier = FMythicCrowdControlRules::ConfigForTier(Settings.CcEscalationByTier, Target.Tier);
            Prior = History.IndexOfByPredicate([&](const auto &Entry) { return Entry.Status == Definition.StatusType; });
            Trigger = FMythicCrowdControlRules::ResolveCcTrigger(Prior == INDEX_NONE ? FMythicCcTrackState{} : History[Prior].Track,
                Tier, State.WrittenAt);
        }
        bool bHeavy = false;
        if (Gain.IsSet()) {
            if (Definition.Meter >= EMythicStatusMeter::None || (Definition.Meter == EMythicStatusMeter::Stagger) != bPoise) return false;
            auto &Meter = State.Buildups[static_cast<int32>(Definition.Meter)];
            const auto &Scale = Definition.IncomingBuildupMultiplier;
            float Threshold = bPoise
                ? Poise.Threshold(Target.Read(STAT_POISE), Target.Read(STAT_STRENGTH),
                    Target.Read(STAT_ARMOR), State.Strain, Target.Tags)
                : UMythicCombatComponent::ComputeBuildupThreshold(Source->Read(STAT_STATUS_THRESHOLD_REDUCTION, Target.Tags));
            if (Definition.bHardCrowdControl && !bImmune) Threshold *= Trigger.EffectiveThresholdMultiplier;
            const auto Result = FMythicStatusMeters::Accumulate(Meter, Gain.GetValue(),
                Scale.IsValid() ? Target.Read(Scale, 1.f) : 1.f, Threshold, bPoise);
            if (Result == FMythicStatusMeters::EResult::Ignored) return false;
            if (Result == FMythicStatusMeters::EResult::Building) {
                if (bPoise && !ShrugsOff(Gain.GetValue() / Threshold)) {
                    MythicMassRowEvents::RecordForEntity(World, Target.Key.Entity, EMythicMassRowEventKind::Flinch);
                }
                return false;
            }
            if (bPoise) {
                bHeavy = UMythicDecisionSettings::Get().Utility.BucklesOnBreak(true, Target.Tags.HasTag(GAS_STATE_EXHAUSTED),
                    Gain.GetValue(), Threshold, Poise.HeavyBand);
            }
        }
        if (bImmune) return false;
        if (Trigger.bGrantImmunity) {
            if (Prior != INDEX_NONE) History.RemoveAtSwap(Prior, 1, EAllowShrinking::No);
            if (Tier.ImmuneSeconds > 0.f) {
                State.Recovery.ImmuneUntil = State.WrittenAt + Tier.ImmuneSeconds;
                Target.AddBodyTag(GAS_IMMUNE_HARDCC);
            }
            return false;
        }
        if (bPoise) {
            const auto *Grace = Registry.FindStatus(GAS_STATUS_POISE_GRACE);
            if (!Grace || !Definition.bHardCrowdControl) return false;
            Duration = bHeavy ? Poise.HeavySeconds : Poise.BriefSeconds;
            if (!Grant(*Grace, Duration + Poise.GraceSeconds)) return false;
        }
        if (!Grant(Definition, Duration)) return false;
        if (Definition.bHardCrowdControl) {
            if (Prior != INDEX_NONE) History[Prior].Track = Trigger.NextState;
            else History.Add({Definition.StatusType, Trigger.NextState});
        }
        if (bPoise) {
            State.Strain = MythicEncounter::AddStrain(State.Strain, Poise.BreakStrain);
            MythicMassRowEvents::RecordForEntity(World, Target.Key.Entity, EMythicMassRowEventKind::Stagger, bHeavy ? 1 : 0, Duration);
        }
        return true;
    }
};

bool ApplyStatuses(UWorld &World, FCombatant &Target, const FAttack &Source, const MythicCombat::FHitRollKey &Key,
        const FMythicStrikeResult &Impact) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicMassCombatStatuses);
    const auto *Skill = Source.Action ? Source.Action->SkillStatus : nullptr;
    const bool bHasBuildup = Impact.Force > 0.f || !Impact.Buildups.IsEmpty();
    if (!bHasBuildup && !Skill) return false;
    const auto &Registry = *World.GetGameInstance()->GetSubsystem<UMythicStatusRegistry>();
    const FApplication Statuses{World, Target, &Source, Key, Registry, *GetDefault<UMythicCombatSettings>()};
    if (Impact.Force > 0.f) {
        if (const auto *Break = Registry.FindStatusByMeter(EMythicStatusMeter::Stagger)) {
            Statuses.Apply(*Break, 0.f, Impact.Force, true);
        }
    }
    for (const auto &Gain : Impact.Buildups) {
        if (const auto *Status = Registry.FindStatusByMeter(Gain.Meter)) Statuses.Apply(*Status, 0.f, Gain.Amount);
    }
    if (Skill) {
        const auto ReadSource = [&](const FMythicStat &Attribute) { return Source.Read(Attribute, Target.Tags); };
        const auto ReadTarget = [&](const FMythicStat &Attribute) { return Target.Read(Attribute); };
        TOptional<float> Gain;
        const auto *Status = Skill->Resolve(Key, Source.Action->Share, ReadSource, ReadTarget, Gain);
        if (!Status) return bHasBuildup;
        Statuses.Apply(*Status, Skill->Duration, Gain);
    }
    return true;
}
}

void FCombat::Write(FMassEntityManager &Manager, FCombatant &Subject) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicMassCombatWrite);
    auto &Saved = Subject.State;
    const auto Entity = Subject.Key.Entity;
    auto &Row = Manager.GetFragmentDataChecked<FMythicConditionFragment>(Entity);
    if (Row.StatusSpill != INDEX_NONE) {
        verify(Living.FreeBodyStatusSpill(Entity, Row.StatusSpill));
        Row.StatusSpill = INDEX_NONE;
    }
    if (!Saved.Life.IsAlive()) {
        Saved.Statuses.Reset();
        Saved.Recovery = {};
    }
    if (Subject.WardCapacity > 0.f) {
        const auto Owner = Participant(Entity);
        PermanentShieldLimits.Add(Owner, Subject.PermanentShield);
        Shields->Settle(Owner, Shields->Total(Owner), Saved.Shield.Value, false, [](FGuid, float) {});
        if (!Saved.Life.IsAlive()) {
            KeepPermanentShield(Entity, Saved);
            ClearShields(Entity);
        }
    }
    Living.StoreBodyCondition(Entity, Row, MoveTemp(Saved), true);
    if (Actions.HeldItem(Participant(Entity)).IsValid()
        && !Living.CanRespond(FMassEntityView(Manager, Entity), Subject.Key.Id, Row.Values.WrittenAt)) {
        Actions.Release(Participant(Entity), true);
    }
    auto &World = *Living.GetWorld();
    if (auto *Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>()) {
        Views->SetVitality(Entity, Row.Values.Health.Value / Row.Values.MaxHealth);
    }
    if (auto *Events = World.GetSubsystem<UMythicActionEventSubsystem>()) {
        Events->GetCombatLifeStates().Upsert(Subject.Key.Id, Row.Values.Life, Entity);
    }
    if (Subject.StatusEvents.IsEmpty()) return;
    const auto Bounds = FMythicCombatCapsule::ResolveForMassEntity(Manager, Entity, GetDefault<UMythicCombatSettings>()->CombatQuery);
    // A talent can change either participant on the same call. Deliver its events after the hit is committed.
    TOptional<FMythicTriggerParty> Wearer;
    for (const auto &Status : Subject.StatusEvents) {
        if (Status.Tag.IsValid()) {
            if (!Wearer) Subject.Describe(Wearer.Emplace());
            FMythicTriggerParty Other;
            Other.ReadSource(World, Status.Source);
            const FMythicTriggerEvent Event{World, Status.Tag, Status.Status.GetSingleTagContainer(), *Wearer, Other,
                Status.Key, Status.Branch, true, Status.Reactions};
            React(Subject, Event, Status.Activation);
        }
        if (Status.Cue.IsValid()) {
            UMythicFXChannelSubsystem::SendBurst(World, Status.Cue, Bounds.Center, Subject.Key.Id, Status.Source);
        }
    }
    Subject.StatusEvents.Reset();
}

FEffectHandle FCombat::Schedule(int32 Slot, double From, TConstArrayView<FMythicStatusSpill> Groups) {
    double First = MAX_dbl;
    for (const auto &Group : Groups) {
        if (Group.Period > 0. && Group.FirstPulse <= Group.Remaining) First = FMath::Min(First, Group.FirstPulse);
    }
    if (First == MAX_dbl) return {};
    const auto At = FTimespan::FromSeconds(From + First);
    return Pulses.Schedule(Slot, FTimespan::Zero(), {FMath::Max(At, FTimespan(1)), FTimespan::Zero()});
}

void FCombat::AdvancePulses(FMassEntityManager &Manager, double Now) {
    if (!Pulses.Num() || bAdvancingPulses) return;
    TGuardValue<bool> Advancing(bAdvancingPulses, true);
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicMassCombatPulses);
    FDue Due;
    const auto Through = FTimespan::FromSeconds(Now);
    while (Pulses.PopDue(Through, Due)) Living.ResolveBodyPulse(Manager, Due, Now);
}

bool FCombat::SettleDue(FMassEntityManager &Manager, const FMythicStrikeTarget &Target, double Now, bool bLive) {
    FTransform Pose;
    if (!Prepare() || !CanUse(Manager, Target, false, &Pose)) return false;
    FPulse Pulse{bLive};
    return WithDefender(Defending, [&](FCombatant &Row) {
        return Read(Manager, Target, Now, Row, &Pose, &Pulse)
            && Resolve(Manager, nullptr, nullptr, Row, {}, {}, nullptr, &Pulse);
    });
}

bool FCombat::CanReceive(FMassEntityManager &Manager, const FMythicStrikeTarget &Target) {
    return Prepare() && CanUse(Manager, Target, false);
}

bool FCombat::Describe(FMassEntityManager &Manager, const FMythicStrikeTarget &Target, FEventTarget &Out) {
    if (!CanReceive(Manager, Target)) return false;
    return WithDefender(Defending, [&](FCombatant &Row) {
        if (!Read(Manager, Target, Row)) return false;
        Row.Describe(Out);
        return true;
    });
}

MythicCombat::FHitRollKey FCombat::Reserve(FMassEntityManager &Manager, const FMythicEntityId &Source,
        const FMythicStrikeTarget &Target) {
    auto &World = *Living.GetWorld();
    auto *Events = World.GetSubsystem<UMythicActionEventSubsystem>();
    if (!Events || !CanReceive(Manager, Target) || !UMythicCombatRelationshipLibrary::CanHarm(&World, Source, Target.Id)) return {};
    const FVector Location = Manager.GetFragmentDataChecked<FTransformFragment>(Target.Entity).GetTransform().GetLocation();
    return Events->GetCombatIncidents().Reserve(World, Source, {Target.Id, Target.Entity, Location});
}

void FCombat::Receive(FMassEntityManager &Manager, const FAttack &Source, const FMythicMassContact &Hit,
        const MythicCombat::FHitRollKey &Reserved, FReceipt &Receipt) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicMassCombatReceive);
    AdvancePulses(Manager, UMythicClockSubsystem::Now(*Living.GetWorld()));
    if (!Source.Id.IsValid() || !CanReceive(Manager, Hit.Target)) return;
    const bool bResolved = WithDefender(Defending, [&](FCombatant &Target) {
        return Read(Manager, Hit.Target, Target)
            && Resolve(Manager, &Source, nullptr, Target, Hit.Trace, Reserved, &Receipt);
    });
    if (!bResolved) Receipt = {};
}

FGuid FCombat::GrantShield(FMassEntityManager &Manager, const FMythicStrikeTarget &Target, FParticipant Source,
        FGuid Activation, FName Key, float Amount, float Duration, FShieldPayment Payment) {
    if (!Source.IsValid() || !Activation.IsValid() || Key.IsNone() || !FMath::IsFinite(Amount) || Amount < 0.f
        || !FMath::IsFinite(Duration) || Duration <= 0.f) return {};
    auto &World = *Living.GetWorld();
    auto *Clock = World.GetSubsystem<UMythicClockSubsystem>();
    if (!Clock || World.GetNetMode() == NM_Client) return {};
    AdvancePulses(Manager, UMythicClockSubsystem::Now(World));
    if (!CanReceive(Manager, Target)) return {};
    auto Grants = Clock->SkillActions()->ShieldGrants(World, Duration);
    if (!Grants) return {};
    Shields = Grants;
    const auto Owner = Participant(Target.Entity);
    const FGuid Previous = Grants->Find(Owner, Source, Activation, Key);
    if (Previous.IsValid() && (!Grants->Remove(Owner, Previous) || !CanReceive(Manager, Target))) return {};
    if (Amount == 0.f) return {};

    FGuid Id;
    WithDefender(Defending, [&](FCombatant &Row) {
        if (!Read(Manager, Target, Row)) return false;
        Row.WardCapacity += Amount;
        if (!Row.Profile->Evaluate(Row, false) || !Row.Profile->Forecast(Row)) return false;
        const float Added = FMath::Min(Amount, Row.State.MaxShield - Row.State.Shield.Value);
        Id = Grants->Grant(Owner, Source, Activation, Key, Amount, Added, Duration,
            FShieldGrants::FRemoved::CreateWeakLambda(&Living, [Home = &Living, Target](FGuid Handle, float Remaining) {
                if (Home->Combat) Home->Combat->OnShieldRemoved(Handle, Remaining, Target);
            }));
        if (!Id.IsValid()) return false;
        if (Payment.IsBound()) ShieldPayments.Add(Id, MoveTemp(Payment));
        Row.State.Shield.Value += Added;
        Write(Manager, Row);
        return true;
    });
    return Id;
}

void FCombat::OnShieldRemoved(FGuid Id, float Remaining, const FMythicStrikeTarget &Target) {
    ShieldPayments.Remove(Id);
    const auto Owner = Participant(Target.Entity);
    if (!PermanentShieldLimits.Contains(Owner)) return;
    if (Shields->ExtraCapacity(Owner) == 0.f) PermanentShieldLimits.Remove(Owner);
    auto &World = *Living.GetWorld();
    auto *Mass = World.GetSubsystem<UMassEntitySubsystem>();
    if (!Mass) return;
    auto &Manager = Mass->GetMutableEntityManager();
    FTransform Pose;
    if (!CanUse(Manager, Target, false, &Pose)) return;

    WithDefender(Defending, [&](FCombatant &Row) {
        if (!Read(Manager, Target, UMythicClockSubsystem::Now(World), Row, &Pose, nullptr, Remaining)
            || !Row.Profile->Forecast(Row)) return false;
        Write(Manager, Row);
        return true;
    });
}

void FCombat::KeepPermanentShield(FMassEntityHandle Entity, FMythicConditionValues &Saved) const {
    const auto Owner = Participant(Entity);
    if (const auto *Limit = PermanentShieldLimits.Find(Owner)) {
        Saved.MaxShield = *Limit;
        Saved.Shield.Value = FMath::Clamp(Saved.Shield.Value - Shields->Total(Owner), 0.f, *Limit);
    }
}

void FCombat::ClearShields(FMassEntityHandle Entity) {
    const auto Owner = Participant(Entity);
    if (PermanentShieldLimits.Remove(Owner)) Shields->Clear(Owner);
}

bool FCombat::ApplyExposure(FMassEntityManager &Manager, const FMythicStrikeTarget &Target,
        const UMythicStatusEffectDefinition &Definition, float Severity, float Duration) {
    if (!Definition.bWorldExposure || !FMath::IsFinite(Severity) || Severity <= 0.f
        || !FMath::IsFinite(Duration) || Duration <= 0.f) return false;
    auto &World = *Living.GetWorld();
    auto *Events = World.GetSubsystem<UMythicActionEventSubsystem>();
    if (!Events) return false;
    AdvancePulses(Manager, UMythicClockSubsystem::Now(World));
    if (!CanReceive(Manager, Target)) return false;
    return WithDefender(Defending, [&](FCombatant &Row) {
        if (!Read(Manager, Target, Row) || !Row.Profile->SupportsExposure(Definition.StatusType)) return false;
        const auto Key = Events->GetCombatIncidents().Reserve(World, {}, {Target.Id, Target.Entity, Row.Transform.GetLocation()});
        const FApplication Effects{World, Row, nullptr, Key, *Row.Profile->Registry, *GetDefault<UMythicCombatSettings>()};
        if (!Effects.Grant(Definition, Duration, Severity) || !Row.Profile->Evaluate(Row, false)
            || !Row.Profile->Forecast(Row)) return false;
        Write(Manager, Row);
        return true;
    });
}

bool FCombat::Feed(FMassEntityManager &Manager, const FMythicStrikeTarget &Target, float Health, float Nourishment, float Hydration) {
    const float Gains[] = {Health, Nourishment, Hydration};
    if (Algo::AnyOf(Gains, [](float Gain) { return !FMath::IsFinite(Gain) || Gain < 0.f; })) return false;
    AdvancePulses(Manager, UMythicClockSubsystem::Now(*Living.GetWorld()));
    if (!CanReceive(Manager, Target)) return false;
    return WithDefender(Defending, [&](FCombatant &Row) {
        if (!Read(Manager, Target, Row)) return false;
        auto &State = Row.State;
        auto &Needs = State.Needs;
        State.Health.Value = FMythicLifeRules::HealthAfterGain(State.Health.Value, State.MaxHealth, Health);
        const uint8 Before = Needs.StatusMask;
        if (Nourishment > 0.f && !Needs.Nourishment.Adjust(Nourishment, Needs.MaxNourishment)) return false;
        if (Hydration > 0.f && !Needs.Hydration.Adjust(Hydration, Needs.MaxHydration)) return false;
        RefreshNeeds(Needs);
        if (Before != Needs.StatusMask && !Row.Profile->Evaluate(Row, false)) return false;
        if (!Row.Profile->Forecast(Row)) return false;
        Write(Manager, Row);
        return true;
    });
}

bool FCombat::ApplyStatus(FMassEntityManager &Manager, const FAttack &Source, const FMythicStrikeTarget &Target,
        FGameplayTag Status, float Duration, const MythicCombat::FHitRollKey &Key, float ResistRoll) {
    auto &World = *Living.GetWorld();
    const auto *Registry = World.GetGameInstance()->GetSubsystem<UMythicStatusRegistry>();
    const auto *Definition = Registry ? Registry->FindStatus(Status) : nullptr;
    if (!Definition || !Key.IsValid() || !Source.Id.IsValid()) return false;
    AdvancePulses(Manager, UMythicClockSubsystem::Now(World));
    if (!CanReceive(Manager, Target) || !UMythicCombatRelationshipLibrary::CanHarm(&World, Source.Id, Target.Id)) return false;
    return WithDefender(Defending, [&](FCombatant &Row) {
        if (!Read(Manager, Target, Row)) return false;
        const float Resistance = Definition->ResistanceAttribute.IsValid() ? Row.Read(Definition->ResistanceAttribute) : 0.f;
        if (!MythicCombat::RollSucceeds(MythicCombat::SurviveChanceFromResistance(Resistance), ResistRoll)) return false;
        const FApplication Effects{World, Row, &Source, Key, *Registry, *GetDefault<UMythicCombatSettings>()};
        const bool bGranted = Effects.Apply(*Definition, Duration);
        // A blocked control can grant immunity and a full stack can be cleared on overflow.
        if (!Row.Profile->Forecast(Row)) return false;
        Write(Manager, Row);
        return bGranted;
    });
}

void FCombat::ReportStatusKill(const FStatusKill &Kill, const FMythicTriggerParty &Victim) {
    if (!Kill.Source.IsValid() || Kill.Source == Victim.Contact.EntityId) return;
    auto &World = *Living.GetWorld();
    const auto Owner = MythicCurrency::ResolveNpc(World, Kill.Source);
    if (!Owner.IsSet() || !Prepare()) return;
    auto &Manager = World.GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
    const FMythicStrikeTarget Source{Owner.GetEntity(), Kill.Source};
    FTransform Pose;
    if (!CanUse(Manager, Source, false, &Pose)) return;

    // A periodic kill grants the kill event alone. Its original contact already earned any life on hit.
    FCombatant Killer;
    if (!Read(Manager, Source, UMythicClockSubsystem::Now(World), Killer, &Pose)) return;
    auto &State = Killer.State;
    const float Gain = Killer.Attributes[FProfile::LifePerKill].Current;
    const float Health = FMythicLifeRules::HealthAfterGain(State.Health.Value, State.MaxHealth, Gain);
    const bool bRestore = Health > State.Health.Value;
    const bool bTrigger = Kill.Key.IsValid() && Killer.ListensFor(GAS_EVENT_KILL);
    if (!bRestore && !bTrigger) return;
    State.Health.Value = Health;
    FMythicTriggerParty From;
    if (bTrigger) Killer.Describe(From);
    if (bRestore && Killer.Profile->Forecast(Killer)) Write(Manager, Killer);
    if (bTrigger) {
        auto Tags = GAS_HIT_PERIODIC.GetTag().GetSingleTagContainer();
        Tags.AddTag(Kill.Status);
        const FMythicTriggerEvent Event{World, GAS_EVENT_KILL, Tags, From, Victim, Kill.Key, Kill.Branch, true, Kill.Reactions};
        React(Killer, Event, Kill.Activation);
    }
}

void FCombat::Release(FMassEntityManager &Manager, const FMythicStrikeTarget &Wearer, const FMythicTalentBurst &Burst) {
    const auto Now = UMythicClockSubsystem::Now(*Living.GetWorld());
    FCombatant From;
    if (!CanUse(Manager, Wearer, false) || !Read(Manager, Wearer, Now, From)) return;
    FMythicTriggerParty Origin;
    From.Describe(Origin);
    TArray<FMythicCombatQueryHit> Hits;
    Burst.Gather(*Living.GetWorld(), Origin, Hits);
    const auto &Empty = FGameplayTagContainer::EmptyContainer;
    const auto ReadStat = [&](const FMythicStat &Attribute, const FGameplayTagContainer &) { return From.Read(Attribute); };
    const FAction Action{Origin.Tags, Burst.Roll, Burst.Damage, 1.f, false};
    FAttack Counter{Wearer.Id, Origin.Contact.ImpactPoint, Origin.Tags, Empty, Empty, GAS_HIT_TALENT, ReadStat};
    Counter.Control = From.Control(GAS_DEBUFF_WEAKENED, false, GetDefault<UMythicCombatSettings>()->WeakenedDamagePenalty);
    Counter.Action = &Action;
    Counter.Activation = Burst.Roll.IncidentId;
    for (const auto &Other : Hits) {
        if (!CanUse(Manager, Wearer, false)) break;
        const auto Trace = Other.ToHitResult(Counter.Location);
        if (Other.Kind == EMythicCombatQueryHitKind::MassEntity) {
            const FMythicStrikeTarget Recipient{Other.MassEntity, Other.EntityId};
            if (!CanReceive(Manager, Recipient)) continue;
            WithDefender(Defending, [&](FCombatant &Row) {
                return Read(Manager, Recipient, Now, Row) && Resolve(Manager, &Counter, &From, Row, Trace, {}, nullptr);
            });
        } else if (auto *Actor = Other.Actor.Get()) {
            HitPlayer(Manager, From, *Actor, Counter, Trace, Now);
        }
    }
}

void FCombat::HitPlayer(FMassEntityManager &Manager, FCombatant &Body, AActor &Target, const FAttack &Attack, const FHitResult &Hit, double Now) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_MassHitPlayer);
#if WITH_DEV_AUTOMATION_TESTS && UE_MEMORY_TAGS_TRACE_ENABLED && UE_TRACE_ENABLED
    const auto Sample = FMythicCombatDispatchTrace::Begin();
#endif
    auto &World = *Living.GetWorld();
    auto *Events = World.GetSubsystem<UMythicActionEventSubsystem>();
    const auto *Life = UMythicLifeComponent::FindHealthComponent(&Target);
    if (!Events || !Life) return;
    const float Maximum = Life->GetMaxHealth();
    FReceipt From, Result;
    From.Key = Events->GetCombatIncidents().Reserve(nullptr, Target, Attack.Id);
    Body.Describe(From);
    const FHitRecovery Recovery(Body);
    if (!FMythicDamageApplication::ApplyFromMass(Target, Attack, Hit, From, Result) || Result.Dealt <= 0.f) return;

    // A hit can trigger an immediate counterattack. Preserve any wounds or statuses it left on this row.
    const auto Key = Body.Key;
    if (!CanUse(Manager, Key, false) || !Read(Manager, Key, Now, Body)) return;
    const auto &Rules = GetDefault<UMythicCombatSettings>()->DamageOrigins.FindChecked(Attack.Origin);
    const MythicEncounter::FWound Wound(Result.Lost, Maximum, Rules.EncounterStrainWeight, Result.bKilled);
    Recovery.Apply(Body.State, Result.bKilled);
    Body.State.Strain = MythicEncounter::AddStrain(Body.State.Strain, Wound.Attacker);
    Body.State.Life.InCombatUntil = Now + GetDefault<UMythicLifeComponent>()->CombatTagDuration;
    if (!Body.Profile->Forecast(Body)) return;
    CommitHit(Manager, &Body, nullptr, &Target, &Attack, nullptr, Result.Intents, Result.Key, Result.bKilled);
}

void FCombat::CommitHit(FMassEntityManager &Manager, FCombatant *Body, FCombatant *Target, AActor *Other,
        const FAttack *Attack, const FPulse *Pulse, const FGameplayTagContainer &Intents,
        const MythicCombat::FHitRollKey &Key, bool bLethal) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicMassCombatCommit);
    const bool bDelivered = Body && (Body->ListensFor(GAS_EVENT_DMG_DELIVERED) || (bLethal && Body->ListensFor(GAS_EVENT_KILL)));
    const bool bReceived = Target && (Target->ListensFor(GAS_EVENT_DMG_RECEIVED) || (bLethal && Target->ListensFor(GAS_EVENT_DEATH_POST)));
    FMythicTriggerParty Attacker, Victim;
    if (bDelivered || bReceived) {
        if (Body) Body->Describe(Attacker);
        else if (IsValid(Other)) Attacker.ReadActor(*Other);
        if (Target) Target->Describe(Victim);
        else if (IsValid(Other)) Victim.ReadActor(*Other);
    }
    // Commit the hit first. A reaction can immediately modify either of these same rows.
    if (Body) Write(Manager, *Body);
    if (Target) Write(Manager, *Target);
    if (!bDelivered && !bReceived) return;

    FGameplayTagContainer HitTags = Intents;
    if (Attack) {
        HitTags.AppendTags(Attack->Facets);
        HitTags.AddTag(Attack->Origin);
    } else {
        HitTags.AddTag(GAS_HIT_PERIODIC);
        HitTags.AddTag(Pulse->Group.Status);
    }
    const auto Branch = Attack ? Attack->Branch : Pulse->Group.Branch;
    const auto Activation = Attack ? Attack->Activation : Pulse->Group.Activation;
    const auto &Reactions = Attack ? Attack->Reactions : Pulse->Group.Reactions;
    const auto Notify = [&](FCombatant &Owner, const FMythicTriggerParty &From, const FMythicTriggerParty &To,
            FGameplayTag Damaged, FGameplayTag Killed) {
        FMythicTriggerEvent Event{*Living.GetWorld(), Damaged, HitTags, From, To, Key, Branch, Pulse != nullptr, Reactions};
        React(Owner, Event, Activation);
        if (bLethal) {
            Event.Tag = Killed;
            React(Owner, Event, Activation);
        }
    };
    if (bDelivered) Notify(*Body, Attacker, Victim, GAS_EVENT_DMG_DELIVERED, GAS_EVENT_KILL);
    if (bReceived) Notify(*Target, Victim, Attacker, GAS_EVENT_DMG_RECEIVED, GAS_EVENT_DEATH_POST);
}

bool FCombat::Resolve(FMassEntityManager &Manager, const FAttack *Attack, FCombatant *Body, FCombatant &Target,
        const FHitResult &Hit, const MythicCombat::FHitRollKey &Reserved, FReceipt *Receipt, const FPulse *Pulse) {
    auto &World = *Living.GetWorld();
    auto *Events = World.GetSubsystem<UMythicActionEventSubsystem>();
    if (!Events || (!!Attack == !!Pulse)) return false;
    const auto &SourceId = Attack ? Attack->Id : Pulse->Group.Source;
    if (!UMythicCombatRelationshipLibrary::CanHarm(&World, SourceId, Target.Key.Id)) {
        if (!Pulse || !Target.Profile->Forecast(Target)) return false;
        // A change of allegiance can block a scheduled tick. Consume its time without paying damage.
        Write(Manager, Target);
        return true;
    }
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicMassCombatResolve);
    const auto &Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Target.Key.Entity);
    const MythicCombat::FMassVictim Victim{Target.Key.Id, Target.Key.Entity, Target.Transform.GetLocation(),
        Identity.GetFaction(), Identity.GetRoleTag(), Target.Tags.HasTag(TAG_NPC_HUNTABLE), Target.bPractice};
    auto &Incidents = Events->GetCombatIncidents();
    const auto Key = Reserved.IsValid() ? Reserved : Incidents.Reserve(World, SourceId, Victim);
    const auto &Tags = Attack ? Attack->Tags : Pulse->Group.SourceTags;
    const auto &Facets = Attack ? Attack->Facets : FGameplayTagContainer::EmptyContainer;
    const FGameplayTag Origin = Attack ? Attack->Origin : GAS_HIT_PERIODIC.GetTag();
    const auto Status = Pulse ? Pulse->Group.Status : FGameplayTag{};
    auto &Defender = Target.State;
    FMythicStrikeResult Impact;
    FReceipt Periodic;
    if (Attack) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicMassCombatStrike);
        const auto ReadTarget = [&](const FMythicStat &Attribute) { return Target.Read(Attribute); };
        const FMythicStrikeStats To{Target.Tags, ReadTarget};
        const FMythicWeaponStrike Strike{*Attack, To, Key, Hit, Target.Key.Id, Target.Transform, Defender.Shield.Value,
            Target.Control(GAS_DEBUFF_TERRIFIED, true, GetDefault<UMythicCombatSettings>()->TerrifiedDamageBonus)};
        if (!FMythicDamageApplication::ResolveMassStrike(World, Strike, Impact)) return false;
        if (Attack->bOneShot && Impact.Payment.Total > 0.f) {
            Impact.Payment = {Defender.Shield.Value + Defender.Health.Value, Defender.Shield.Value};
            Impact.Attempted = FMath::Max(Impact.Attempted, Impact.Payment.Total);
        }
    } else {
        Impact.Attempted = Pulse->Group.Damage;
        Impact.Payment = Pulse->Payment;
        Receipt = &Periodic;
    }
    if (Receipt) {
        Receipt->Key = Key;
        Receipt->Intents = Impact.Intents;
        Receipt->bCritical = Impact.bCritical;
        Receipt->bDodged = Impact.bDodged;
        Receipt->Attempted = Impact.Attempted;
        Receipt->Force = Impact.Force;
    }
    if (Impact.bDodged) {
        if (Receipt) Target.Describe(*Receipt);
        return true;
    }
    TArray<FMythicTalentBurst> Bursts;
    if (Target.Gear && Impact.Payment.Health() > 0.f && FMythicTriggerState::CanStore(Origin)
        && !(Attack && Attack->bOneShot)) {
        float Wound = Impact.Payment.Health();
        for (auto &Talent : Target.Gear->Talents) {
            const auto *Power = Talent.Definition.Get();
            if (Talent.bBroken || !Power || !Power->Reservoir.IsValid()) continue;
            if (Talent.State.Absorb(*Power, Wound)) Bursts.Emplace(*Power);
        }
        Impact.Payment.Total = Impact.Payment.Shield + Wound;
    }
    if (Impact.Payment.Total <= 0.f) {
        const bool bChanged = Pulse || (Attack && ApplyStatuses(World, Target, *Attack, Key, Impact));
        if (Receipt) Target.Describe(*Receipt);
        if (bChanged) {
            if (!Target.Profile->Forecast(Target)) return false;
            Write(Manager, Target);
        }
        for (const auto &Burst : Bursts) Release(Manager, Target.Key, Burst);
        return true;
    }
    const auto &Rules = GetDefault<UMythicCombatSettings>()->DamageOrigins.FindChecked(Origin);
    FBalance Balances;
    Balances.Values[FBalance::Shield] = {Defender.Shield.Value, Defender.Shield.Value};
    Balances.Values[FBalance::Health] = {Defender.Health.Value, Defender.Health.Value};
    const uint64 Payment = ++Sequence;
    // Pay consumes this source within the call. Credit stays with SourceId even if the attacker has left the world.
    const auto FromKey = Body ? Participant(Body->Key.Entity) : FParticipant{MAX_uint32, uint32((Payment - 1) % MAX_uint32) + 1};
    if (!Impacts.Pay(Balances, FromKey, Participant(Target.Key.Entity), Payment, Rules.bShield, Impact.Payment.Total)) return false;

    const float Lost = UMythicCombatComponent::ResolveAppliedHealthDamage(Defender.Health.Value, Balances.GetHealth());
    const bool bLethal = Balances.GetHealth() <= 0.f && !Target.bPractice;
    Defender.Health.Value = Balances.GetHealth() <= 0.f && Target.bPractice ? Defender.MaxHealth : Balances.GetHealth();
    const float ShieldBefore = Defender.Shield.Value;
    Defender.Shield.Value = Balances.GetShield();
    const MythicEncounter::FWound Wound(Lost, Defender.MaxHealth, Rules.EncounterStrainWeight, bLethal);
    if (Lost > 0.f && !Target.bPractice) {
        if (Rules.bCountStrike && Defender.StrikesTaken < MAX_int32) ++Defender.StrikesTaken;
        if (Body) Body->State.Strain = MythicEncounter::AddStrain(Body->State.Strain, Wound.Attacker);
        if (Receipt) Receipt->Strain = Wound.Attacker;
        Defender.Strain = MythicEncounter::AddStrain(Defender.Strain, Wound.Victim);
    }
    const double CombatEnd = Defender.WrittenAt + GetDefault<UMythicLifeComponent>()->CombatTagDuration;
    if (Body) {
        Body->State.Life.InCombatUntil = CombatEnd;
        FHitRecovery(*Body).Apply(Body->State, bLethal);
    }
    Defender.Life.InCombatUntil = CombatEnd;
    float Meal = 0.f;
    if (bLethal) {
        if (Receipt) {
            Receipt->Faction = Victim.Faction;
            Receipt->Role = Victim.Role;
            Receipt->bHostile = UMythicCombatRelationshipLibrary::IsHostileForAbilityEffects(&World, SourceId, Target.Key.Id);
        }
        Defender.Life.Phase = EMythicLifePhase::Dead;
        Defender.Life.InCombatUntil = 0.;
        const auto &Relations = Living.GetKindRelations();
        if (Body && Relations.Get(Relations.Find(Body->Kind->Profile.KindTag), Relations.Find(Target.Kind->Profile.KindTag)).Predation > 0.f) {
            auto &Needs = Body->State.Needs;
            Meal = FMythicMetabolism::PredationMeal(Needs.MaxNourishment);
            if (!Needs.Nourishment.Adjust(Meal, Needs.MaxNourishment)) return false;
            const uint8 Before = Needs.StatusMask;
            RefreshNeeds(Needs);
            if (Before != Needs.StatusMask && !Body->Profile->Evaluate(*Body, false)) return false;
        }
    }
    if (Target.Gear && Rules.bWearArmor && Target.Gear->Wear(false, GetDefault<UMythicCombatSettings>()->ArmorWearPerHit)
        && !bLethal && !Target.Profile->Evaluate(Target, false)) return false;
    if (Attack && !bLethal) ApplyStatuses(World, Target, *Attack, Key, Impact);
    if ((Body && !Body->Profile->Forecast(*Body)) || (!bLethal && !Target.Profile->Forecast(Target))) return false;
    if (Receipt) {
        Target.Describe(*Receipt);
        Receipt->Dealt = Impact.Payment.Total;
        Receipt->Lost = Lost;
        Receipt->Absorbed = Impact.Payment.Shield;
    }
    AActor *Credit = Body ? nullptr : MythicCombat::FIncidents::ResolveSource(World, SourceId);

    if (Lost > 0.f && !Target.bPractice) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicMassCombatWound);
        if (auto *Fight = Manager.GetFragmentDataPtr<FMythicNpcFightFragment>(Target.Key.Entity)) {
            Fight->RememberWound(Target.Key.Id, SourceId, Rules, Lost, Defender.WrittenAt);
            if (!bLethal && Target.Kind->HasHands()) {
                const float Whole = FMath::Max(1.f, Defender.MaxHealth);
                NoteWound(World, Living, Target.Key, *Fight, Victim.Location, (Defender.Health.Value + Lost) / Whole,
                    Defender.Health.Value / Whole, Defender.WrittenAt);
            }
        }
        if (auto *Member = Manager.GetFragmentDataPtr<FMythicHabitatFragment>(Target.Key.Entity)) {
            Member->RememberWound(Wound.HerdThreat);
        }
        const auto Category = UMythicCombatSettings::ResolveActionCategory(Origin, Status, Facets, &Tags);
        Incidents.Accept(Key, Victim, Lost * Rules.ViolenceWeight, bLethal, Category, Credit);
        if (Attack) Living.GetPeople()->NoteBlow(SourceId, Target.Key.Id);
    }
    const int32 HitsTaken = Defender.StrikesTaken;
    const float Maximum = FMath::Max(1.f, Defender.MaxHealth);
    TArray<FShieldNotification, TInlineAllocator<1>> Payments;
    if (Target.WardCapacity > 0.f && ShieldBefore > Balances.GetShield()) {
        Shields->Settle(Participant(Target.Key.Entity), ShieldBefore, Balances.GetShield(), true, [&](FGuid Id, float Amount) {
            if (!Attack) return;
            if (const auto *Listener = ShieldPayments.Find(Id)) Payments.Add({*Listener, Id, Amount});
        });
    }
    CommitHit(Manager, Body, &Target, Credit, Attack, Pulse, Impact.Intents, Key, bLethal);
    if (!bLethal) {
        for (const auto &Burst : Bursts) Release(Manager, Target.Key, Burst);
    }
    for (const auto &Item : Payments) Item.Notify.ExecuteIfBound(Item.Grant, Item.Amount, *Attack);
    if (bLethal) {
        FMythicDeathRecord Death;
        Death.Pose = Target.Transform;
        Death.Origin = Origin;
        Death.Status = Status;
        Death.KillContext.bCriticalKill = Impact.bCritical;
        Death.KillContext.HitsTaken = HitsTaken;
        Death.KillContext.OverkillFraction = FMath::Max(0.f, Impact.Payment.Health() - Lost) / Maximum;
        Death.KillContext.CauseTags = FMythicDeathRecord::CauseTags(Origin, Status,
            Pulse ? Pulse->Group.GrantedState : FGameplayTag{}, Impact.bCritical, Facets);
        FMythicLethalBodyImpact Motion;
        if (Attack) {
            Motion.Direction = (Victim.Location - Attack->Location).GetSafeNormal();
            Motion.Source = EMythicCorpseImpactSource::AttackerBearing;
            Motion.WeaponImpactScale = Attack->DeathImpact;
            const auto *Shape = Manager.GetFragmentDataPtr<FMythicCombatCapsuleFragment>(Target.Key.Entity);
            if (Shape && Hit.bBlockingHit) {
                const FVector Offset = Hit.ImpactPoint - Shape->CenterAt(Victim.Location);
                Motion.Contact.X = FVector::DotProduct(Offset, Target.Transform.GetUnitAxis(EAxis::Y)) / FMath::Max(1.f, Shape->Radius);
                Motion.Contact.Y = Offset.Z / FMath::Max(1.f, Shape->HalfHeight);
                Motion.Source = EMythicCorpseImpactSource::HitContact;
            }
        }
        Motion.DamageFraction = Impact.Payment.Health() / Maximum;
        Motion.bCritical = Impact.bCritical;
        const FMythicMassDeath Kill{Victim, *Target.Kind, Target.Tags, Motion, SourceId, Target.Level,
            Target.Kind->Body.Reward * Target.Scale.XpMult, Target.bTrained};
        if (Death.ResolveMass(World, Kill, Credit)) {
            if (Receipt) Receipt->bKilled = true;
            if (Meal > 0.f) Living.GetCorpses()->Eat(Target.Key.Id, Meal);
        } else {
            UE_LOG(Myth, Error, TEXT("Could not record death of %s"), *Target.Key.Id.ToDebugString());
        }
    }
    if (Pulse && IsValid(Credit)) {
        UMythicCombatComponent::ReportMassPulse(*Credit, Target.Key, Periodic, Pulse->Group);
    } else if (Pulse && Periodic.bKilled && SourceId.IsValid()) {
        FMythicTriggerParty Other;
        Periodic.Describe(Target.Key.Id, Other);
        const auto &Group = Pulse->Group;
        ReportStatusKill({SourceId, Status, Key, Group.Activation, Group.Branch, Group.Reactions}, Other);
    }
    return true;
}
}
