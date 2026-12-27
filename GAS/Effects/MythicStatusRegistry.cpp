
#include "MythicStatusRegistry.h"
#include "GAS/MythicStatDiminishing.h"
#include "GAS/MythicEffectProjection.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/Life/MythicCondition.h"
#include "Settings/MythicCombatSettings.h"

#include "Mythic.h"
#include "GAS/MythicCombatComponent.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Engine/AssetManager.h"
#include "Engine/GameInstance.h"
#include "Engine/StreamableManager.h"
#include "GAS/Feedback/MythicFXChannelSubsystem.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "GAS/Effects/MythicEffect.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRoll.h"
#include "GAS/Effects/MythicVitalSchedule.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/Life/MythicLifeComponent.h"
#include "GAS/MythicStatContribution.h"
#include "GAS/MythicEffectContext.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "MassEntitySubsystem.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "Knowledge/MythicCodexComponent.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicValuesSettings.h"
#include "GAS/MythicEventComponent.h"
#include "GAS/MythicTagComponent.h"
#include "Knowledge/MythicTags_Knowledge.h"
#include "World/Survival/SurvivalCore.h"
#include "Stats/MythicTags_Stats.h"

UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_SETBYCALLER_STATUS_DAMAGE, "SetByCaller.Status.Damage",
                               "Per-tick damage handed to an authored status effect");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_SETBYCALLER_STATUS_DURATION, "SetByCaller.Status.Duration",
                               "Seconds handed to an authored status effect");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_SETBYCALLER_STATUS_CONTROL_MAGNITUDE, "SetByCaller.Status.ControlMagnitude",
                               "Snapshotted aggregate control strength handed to a control status effect");

void UMythicStatusRegistry::Initialize(
    FSubsystemCollectionBase &Collection) {
    Super::Initialize(Collection);
    BuildIndex();
}

void UMythicStatusRegistry::Deinitialize() {
    if (StatusIcons.IsValid()) {
        StatusIcons->CancelHandle();
        StatusIcons.Reset();
    }
    SurvivalEffects.Reset();
    StatusByType.Reset();
    Recipients.Reset();
    OnHit.Reset();
    for (auto &Definition : StatusByMeter) Definition = nullptr;
    Library = nullptr;
    bIndexed = false;
    Super::Deinitialize();
}

void UMythicStatusRegistry::IndexSurvivalEffects() {
    const auto &Values = UMythicValuesSettings::Get();
    if (!Values.bSurvivalNeedsEnabled) return;
    const auto Add = [this](uint8 Bit, const TSoftClassPtr<UMythicEffect> &Soft, const FText &Name, FGameplayTag Term) {
        FMythicMappedSurvivalStatus Row;
        Row.Bit = Bit;
        Row.Effect = Soft.LoadSynchronous();
        Row.Name = Name;
        Row.TermTag = Term;
        const auto *Effect = Row.Effect.GetDefaultObject();
        if (!Effect) {
            // The player still sees and learns a state that changes no stats.
            if (Soft.IsNull()) SurvivalEffects.Add(MoveTemp(Row));
            else UE_LOG(Myth, Error, TEXT("StatusRegistry: survival effect %s failed to load."), *Soft.ToString());
            return;
        }
        const auto Problem = MythicEffectTranslation::UnsupportedNeed(*Effect);
        if (!ensureMsgf(Problem.IsEmpty(), TEXT("%s: %s"), *Soft.ToString(), *Problem.ToString())) return;

        for (const auto &Modifier : Effect->Modifiers) {
            float Value = 0.f;
            Modifier.Amount.ReadNumber(1.f, Value);
            if (Modifier.Stat == STAT_HEALTH_REGEN_RATE) Row.HealthRegen += Value;
            if (Modifier.Stat == STAT_STAMINA_REGEN_RATE) Row.StaminaRegen += Value;
        }
        SurvivalEffects.Add(MoveTemp(Row));
    };
    Add(ESSB_Starving, Values.SurvivalStarvingEffect, NSLOCTEXT("MythicSurvival", "Starving", "Starving"), CODEX_TERM_STATUS_STARVING);
    Add(ESSB_WellFed, Values.SurvivalWellFedEffect, NSLOCTEXT("MythicSurvival", "WellFed", "Well Fed"), CODEX_TERM_STATUS_WELLFED);
    Add(ESSB_Dehydrated, Values.SurvivalDehydratedEffect, NSLOCTEXT("MythicSurvival", "Dehydrated", "Dehydrated"), CODEX_TERM_STATUS_DEHYDRATED);
    Add(ESSB_Cold, Values.SurvivalColdEffect, NSLOCTEXT("MythicSurvival", "Cold", "Cold"), CODEX_TERM_STATUS_COLD);
}

TConstArrayView<FMythicStatusProc> UMythicStatusRegistry::OnHitFor(const UMythicCombatComponent *ASC) {
    const UWorld *World = ASC ? ASC->GetWorld() : nullptr;
    const UGameInstance *Game = World ? World->GetGameInstance() : nullptr;
    const auto *Registry = Game ? Game->GetSubsystem<UMythicStatusRegistry>() : nullptr;
    return Registry ? Registry->GetOnHit() : TConstArrayView<FMythicStatusProc>{};
}

namespace {
TOptional<FMythicStatusStats> StatusStats;
}

const FMythicStatusStats &UMythicStatusRegistry::GetStats() {
    if (StatusStats) return *StatusStats;
    check(IsInGameThread());
    auto &Stats = StatusStats.Emplace();
    const auto Add = [](TArray<FMythicStat> &List, const FMythicStat &Stat) {
        if (Stat.IsValid()) List.AddUnique(Stat);
    };
    const auto *Statuses = GetDefault<UMythicCombatSettings>()->StatusEffectLibrary.LoadSynchronous();
    if (!Statuses) return Stats;
    for (const auto &Status : Statuses->Statuses) {
        if (!Status) continue;
        Add(Stats.Chances, Status->OnHitChanceAttribute);
        Add(Stats.Resistances, Status->ResistanceAttribute);
        Add(Stats.Scaling, Status->BonusDamageAttribute);
        Add(Stats.Scaling, Status->DurationMultiplierAttribute);
        Add(Stats.Scaling, Status->ControlMagnitudeAttribute);
    }
    return Stats;
}

void UMythicStatusRegistry::BuildIndex() {
    if (bIndexed) {
        return;
    }
    bIndexed = true;
#if WITH_EDITOR
    // A designer may have changed the library since the last play session.
    StatusStats.Reset();
    FMythicDamageApplication::ForgetStatReads();
#endif
    IndexSurvivalEffects();

    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
    if (Settings->StatusEffectLibrary.IsNull()) {
        UE_LOG(Myth, Warning, TEXT("StatusRegistry: no StatusEffectLibrary configured — no status effect can be applied."));
        return;
    }

    Library = Settings->StatusEffectLibrary.Get();
    if (!Library) {
        Library = Settings->StatusEffectLibrary.LoadSynchronous();
    }
    if (!Library) {
        UE_LOG(Myth, Warning, TEXT("StatusRegistry: StatusEffectLibrary failed to load (%s)"), *Settings->StatusEffectLibrary.ToString());
        return;
    }

    TArray<FSoftObjectPath> IconPaths;
    StatusByType.Reserve(Library->Statuses.Num());
    OnHit.Reserve(Library->Statuses.Num());
    IconPaths.Reserve(Library->Statuses.Num());
    for (UMythicStatusEffectDefinition *Definition : Library->Statuses) {
        if (!Definition) {
            continue;
        }
        if (!Definition->StatusType.IsValid()) {
            UE_LOG(Myth, Warning, TEXT("StatusRegistry: %s has no StatusType tag and was skipped."), *Definition->GetName());
            continue;
        }
        if (const TObjectPtr<UMythicStatusEffectDefinition> *Existing = StatusByType.Find(Definition->StatusType)) {
            UE_LOG(Myth, Warning, TEXT("StatusRegistry: %s and %s both claim %s — keeping the first."),
                   *(*Existing)->GetName(), *Definition->GetName(), *Definition->StatusType.ToString());
            continue;
        }
        if (Definition->Meter < EMythicStatusMeter::None) {
            auto &Owner = StatusByMeter[static_cast<int32>(Definition->Meter)];
            if (Owner) {
                UE_LOG(Myth, Error, TEXT("StatusRegistry: %s and %s claim the same buildup meter."), *Owner->GetName(), *Definition->GetName());
                continue;
            }
            Owner = Definition;
            if (Definition->GrantedStateTag.IsValid()
                && Definition->OnHitChanceAttribute.IsValid() && Definition->ResistanceAttribute.IsValid()) {
                auto &Row = OnHit.AddDefaulted_GetRef();
                Row.Type = Definition->StatusType;
                Row.Meter = Definition->Meter;
                Row.Chance = Definition->OnHitChanceAttribute;
                Row.Resistance = Definition->ResistanceAttribute;
                const FNameBuilder Identity(Row.Type.GetTagName());
                Row.RollId = GetTypeHash(Identity.ToView());
            }
        }
        StatusByType.Add(Definition->StatusType, Definition);
        if (const auto *Effect = Definition->EffectToApply.GetDefaultObject(); Effect && !Definition->IsHeldByRune()) {
            const auto Problem = MythicEffectTranslation::UnsupportedStatus(*Effect);
            if (Problem.IsEmpty()) Recipients.Add(Effect, Effect->GetRecipients());
            else UE_LOG(Myth, Error, TEXT("StatusRegistry: %s cannot affect players. Effect To Apply (%s): %s"),
                        *Definition->GetName(), *Effect->GetName(), *Problem.ToString());
        }
        const FSoftObjectPath IconPath = Definition->Icon.ToSoftObjectPath();
        if (IconPath.IsValid()) {
            IconPaths.AddUnique(IconPath);
        }
    }

    if (const auto *World = GetWorld(); World && World->IsNetMode(NM_DedicatedServer)) return;
    if (IconPaths.IsEmpty()) return;
    StatusIcons = UAssetManager::GetStreamableManager().RequestAsyncLoad(MoveTemp(IconPaths), FStreamableDelegate(),
        FStreamableManager::DefaultAsyncLoadPriority, false, false, TEXT("Mythic status icons"));
}

UMythicStatusEffectDefinition *UMythicStatusRegistry::FindStatus(FGameplayTag StatusType) const {
    EnsureIndexed();
    const TObjectPtr<UMythicStatusEffectDefinition> *Found = StatusByType.Find(StatusType);
    return Found ? *Found : nullptr;
}

UMythicStatusEffectDefinition *UMythicStatusRegistry::FindStatusByMeter(EMythicStatusMeter Meter) const {
    EnsureIndexed();
    return Meter < EMythicStatusMeter::None ? StatusByMeter[static_cast<int32>(Meter)].Get() : nullptr;
}

TArray<UMythicStatusEffectDefinition *> UMythicStatusRegistry::GetAllStatuses() const {
    EnsureIndexed();
    TArray<UMythicStatusEffectDefinition *> Out;
    Out.Reserve(StatusByType.Num());
    for (const TPair<FGameplayTag, TObjectPtr<UMythicStatusEffectDefinition>> &Pair : StatusByType) {
        if (Pair.Value) {
            Out.Add(Pair.Value);
        }
    }
    return Out;
}

void UMythicStatusRegistry::VisitStatusEvents(const UMythicStatusEffectDefinition &Status, const FMythicStatusReaction *Reaction,
        TFunctionRef<void(FGameplayTag, FGameplayTag, float)> Emit) {
    if (Reaction) {
        if (Reaction->ReactionEventTag.IsValid() || Reaction->ReactionCueTag.IsValid()) {
            Emit(Reaction->ReactionEventTag, Reaction->ReactionCueTag, 0.f);
        }
        if (Reaction->bSuppressStatusApplication) return;
    }
    Emit(TAG_Event_ApplyStatus, Status.OnsetCueTag, 1.f);
}

void UMythicStatusRegistry::PlayStatusCue(UMythicCombatComponent *TargetASC, const FGameplayTag &CueTag) {
    if (!TargetASC || !CueTag.IsValid()) {
        return;
    }
    FMythicCueParameters CueParams;
    if (const AActor *TargetActor = TargetASC->GetAvatarActor()) {
        CueParams.Location = TargetActor->GetActorLocation();
    }
    TargetASC->ExecuteCue(CueTag, CueParams);
}

bool UMythicStatusRegistry::ShouldTeachStatus(bool bTargetIsPlayer, bool bAlreadyKnown, bool bHasDescription) {
    return bTargetIsPlayer && !bAlreadyKnown && bHasDescription;
}

namespace {
// Names a status the first time it happens to a player, and records it as known. The codex glossary is what
// remembers, so this survives a reload and cannot fire twice for the same character.
void TeachStatusIfNew(const UMythicCombatComponent *TargetASC, const UMythicStatusEffectDefinition *Definition) {
    if (!TargetASC || !Definition || !Definition->StatusType.IsValid()) {
        return;
    }

    APawn *TargetPawn = nullptr;
    AController *TargetController = nullptr;
    APlayerState *TargetPS = nullptr;
    UMythicEffectContextLibrary::ResolveInstigator(TargetASC->GetAvatarActor(), TargetPawn, TargetController, TargetPS);

    AMythicPlayerController *PC = Cast<AMythicPlayerController>(TargetController);
    AMythicPlayerState *MythicPS = Cast<AMythicPlayerState>(TargetPS);
    UMythicCodexComponent *Codex = MythicPS ? MythicPS->GetCodexComponent() : nullptr;
    if (!PC || !Codex) {
        return;
    }

    const bool bKnown = Codex->HasDiscoveredTerm(Definition->StatusType);
    if (!UMythicStatusRegistry::ShouldTeachStatus(true, bKnown, !Definition->Description.IsEmpty())) {
        return;
    }

    Codex->ServerDiscoverTerm(Definition->StatusType);
    PC->ClientNotifyStatusLearned(Definition->DisplayName, Definition->Description, Definition->DisplayColor);
}
}

namespace {
UE::MassAbilities::FRange MagnitudeRange(const FRollDefinition &Range, int32 Level, float Base, float Multiplier) {
    const float Scale = FMath::Max(0.f, Multiplier);
    if (Range.Min > 0.f || Range.Max > 0.f) {
        const float A = Range.GetScaledMin(Level);
        const float B = Range.GetScaledMax(Level);
        return {FMath::Min(A, B), FMath::Max(A, B), Scale};
    }
    const float Value = FMath::Max(0.f, Base);
    return {Value, Value, Scale};
}

float SampleMagnitude(const UE::MassAbilities::FRange &Range, float Unit) {
    return FMath::Max(0.f, Range.Sample(Unit));
}
}

float UMythicStatusRegistry::RollScaledMagnitude(const FRollDefinition &Range, int32 Level, float SourceMultiplier, float Roll01) {
    return SampleMagnitude(MagnitudeRange(Range, Level, 0.f, SourceMultiplier), Roll01);
}

class FMythicStatusApplierStats {
public:
    explicit FMythicStatusApplierStats(const FMythicStrikeStats &Source) : Stats(&Source) {}
    FMythicStatusApplierStats(const AActor *Instigator, const FMythicEffectContextHandle &Context,
                        const UMythicCombatComponent *ResolvedASC = nullptr) {
        const auto *Source = Context.Get();
        if (Source && Source->ActionSnapshot && Source->ActionSnapshot->Source) {
            Snapshot = Source->ActionSnapshot->Source.Get();
            SourceTags = &Snapshot->GetEvaluationTags(Source->ActionFacets, Scratch);
        } else if (Instigator) {
            ASC = ResolvedASC ? ResolvedASC : UMythicCombatComponent::Find(Instigator);
            if (Source && Source->HitBases && ASC && Source->GetSource() == ASC) {
                Hit = Source;
                Scratch = UMythicTagComponent::Read(ASC);
                Scratch.AppendTags(Source->ActionFacets);
            }
        }
        if (Snapshot || Hit) {
            if (const auto *Trace = Context.GetHitResult()) {
                if (const auto *Target = UMythicCombatComponent::Find(Trace->GetActor())) {
                    TargetTags = &UMythicTagComponent::Read(Target);
                }
            }
        }
    }

    bool Read(const FMythicStat &Attribute, float &OutRaw) const {
        OutRaw = 0.0f;
        if (Stats) {
            if (!Attribute.IsValid()) return false;
            OutRaw = Stats->Read(Attribute);
            return true;
        }
        if (Snapshot) {
            return Snapshot->EvaluateStat(Attribute, *SourceTags, TargetTags, OutRaw);
        }
        if (Hit) {
            return Hit->ReadSource(*Hit->GetSource(), Attribute, Scratch,
                TargetTags ? *TargetTags : FGameplayTagContainer::EmptyContainer, OutRaw);
        }
        // A missing multiplier must leave a hazard's authored roll intact.
        if (!ASC || !Attribute.IsValid() || !ASC->HasStat(Attribute)) {
            return false;
        }
        OutRaw = ASC->GetStat(Attribute);
        return true;
    }

    float Multiplier(const FMythicStat &Attribute) const {
        float Raw;
        return Read(Attribute, Raw) ? FMythicStatDiminishingRules::Apply(Settings->StatDiminishing, Attribute, Raw) : 1.0f;
    }

    float Bonus(const FMythicStat &Attribute) const {
        float Raw;
        return Read(Attribute, Raw) ? FMythicStatDiminishingRules::ApplyToBonus(Settings->StatDiminishing, Attribute, Raw) : 1.0f;
    }

    float PowerMultiplier() const {
        const FMythicStat &Power = STAT_POWER;
        float Value;
        if (!Read(Power, Value)) {
            return 1.0f;
        }
        return FMythicStatContributionRules::ApplyToBase(
            Settings->StatContributions.Contributions, STAT_DAMAGE_PER_HIT, 1.0f,
            [&](const FMythicStat &Attribute) {
                if (Attribute == Power) {
                    return Value;
                }
                float Other;
                Read(Attribute, Other);
                return Other;
            });
    }

    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();

private:
    const FMythicStrikeStats *Stats = nullptr;
    const FMythicEffectContext *Hit = nullptr;
    const UMythicCombatComponent *ASC = nullptr;
    const FMythicAbilityActionSource *Snapshot = nullptr;
    FGameplayTagContainer Scratch;
    const FGameplayTagContainer *SourceTags = nullptr;
    const FGameplayTagContainer *TargetTags = &FGameplayTagContainer::EmptyContainer;
};

namespace {
float CombineControlMagnitudes(const UMythicCombatComponent *ASC, const FGameplayTag &StateTag, float FallbackMagnitude, bool bBonus) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_ControlMagnitudes);
    if (!ASC || !StateTag.IsValid()) {
        return 1.0f;
    }
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
    FMythicControlMagnitudes Magnitudes{bBonus, Settings->MaxControlReduction, Settings->MinControlMultiplier};
    if (const auto *Tags = UMythicTagComponent::Find(ASC)) Tags->ReadControl(StateTag, Magnitudes);
    return Magnitudes.Resolve(FallbackMagnitude);
}
}

bool UMythicStatusRegistry::TryReadApplierStat(const AActor *Instigator, const FMythicStat &Attribute,
                                               float &OutRaw, const FMythicEffectContextHandle &SourceContext) {
    const auto *Context = SourceContext.Get();
    if (Context && Context->MassSource) {
        OutRaw = Context->MassSource->Read(Attribute, FGameplayTagContainer::EmptyContainer);
        return FMath::IsFinite(OutRaw);
    }
    return FMythicStatusApplierStats(Instigator, SourceContext).Read(Attribute, OutRaw);
}

float UMythicStatusRegistry::ResolveApplierMultiplier(const AActor *Instigator, const FMythicStat &Attribute,
                                                      const FMythicEffectContextHandle &SourceContext) {
    return FMythicStatusApplierStats(Instigator, SourceContext).Multiplier(Attribute);
}

float UMythicStatusRegistry::ResolveApplierBonus(const AActor *Instigator, const FMythicStat &Attribute,
                                                 const FMythicEffectContextHandle &SourceContext) {
    return FMythicStatusApplierStats(Instigator, SourceContext).Bonus(Attribute);
}

float UMythicStatusRegistry::ResolveApplierPowerMultiplier(const AActor *Instigator, const FMythicEffectContextHandle &SourceContext) {
    return FMythicStatusApplierStats(Instigator, SourceContext).PowerMultiplier();
}

float UMythicStatusRegistry::GetControlReductionMultiplier(const UMythicCombatComponent *TargetASC, FGameplayTag StateTag, float FallbackMagnitude) {
    return CombineControlMagnitudes(TargetASC, StateTag, FallbackMagnitude, false);
}

float UMythicStatusRegistry::GetControlBonusMultiplier(const UMythicCombatComponent *TargetASC, FGameplayTag StateTag, float FallbackMagnitude) {
    return CombineControlMagnitudes(TargetASC, StateTag, FallbackMagnitude, true);
}

float UMythicStatusRegistry::RollMagnitudeOrBase(const FRollDefinition &Range, float BaseWhenUnauthored, float Scale, float Roll01) {
    return SampleMagnitude(MagnitudeRange(Range, 0, BaseWhenUnauthored, Scale), Roll01);
}

float UMythicStatusRegistry::ResolveStackedDamageMagnitude(const float ExistingAggregate, const float NewStackRoll,
                                                            const int32 ExistingStackCount, const int32 StackLimit) {
    return UE::MassAbilities::AddPositiveStack(ExistingAggregate, NewStackRoll, ExistingStackCount, StackLimit);
}

namespace {
float StackControl(float ExistingAggregate, float NewStackRoll, int32 ExistingStackCount, int32 StackLimit,
                   EMythicStatusControlOperation Operation, float MaxReduction) {
    const bool bHasExisting = FMath::IsFinite(ExistingAggregate) && ExistingAggregate >= 0.0f;
    const float SafeExisting = bHasExisting ? ExistingAggregate : 0.0f;
    const float SafeRoll = FMath::IsFinite(NewStackRoll) ? FMath::Max(0.0f, NewStackRoll) : 0.0f;
    if (StackLimit > 0 && ExistingStackCount >= StackLimit) {
        return SafeExisting;
    }

    if (Operation == EMythicStatusControlOperation::Bonus) {
        const double ExistingFactor = bHasExisting ? 1.0 + static_cast<double>(SafeExisting) : 1.0;
        const double Combined = ExistingFactor * (1.0 + static_cast<double>(SafeRoll)) - 1.0;
        return FMath::IsFinite(Combined) && Combined <= static_cast<double>(TNumericLimits<float>::Max())
                   ? static_cast<float>(Combined)
                   : SafeExisting;
    }

    const double ExistingFactor = bHasExisting
                                      ? 1.0 - static_cast<double>(FMath::Clamp(SafeExisting, 0.0f, 1.0f))
                                      : 1.0;
    const double NewFactor = 1.0 - static_cast<double>(FMath::Min(SafeRoll, MaxReduction));
    return static_cast<float>(FMath::Clamp(1.0 - ExistingFactor * NewFactor, 0.0, 1.0));
}
}

float UMythicStatusRegistry::ResolveStackedControlMagnitude(
    const float ExistingAggregate, const float NewStackRoll, const int32 ExistingStackCount,
    const int32 StackLimit, const EMythicStatusControlOperation Operation) {
    return StackControl(ExistingAggregate, NewStackRoll, ExistingStackCount, StackLimit, Operation,
                        GetDefault<UMythicCombatSettings>()->MaxControlReduction);
}

const UMythicStatusEffectDefinition *FMythicSkillStatus::Resolve(const MythicCombat::FHitRollKey &Key, float Share,
        TFunctionRef<float(const FMythicStat &)> Source, TFunctionRef<float(const FMythicStat &)> Target,
        TOptional<float> &Gain) const {
    const auto *Status = Definition.Get();
    if (!Status) return nullptr;
    const auto &Attribute = Status->ResistanceAttribute;
    const float Resistance = Attribute.IsValid() ? Target(Attribute) : 0.f;
    const float Chance = 1.f - MythicCombat::ClampProbability(Resistance, GetDefault<UMythicCombatSettings>()->MaxStatusResistance);
    if (!MythicCombat::RollSucceeds(Chance, MythicCombat::FHitRolls(Key).Roll(MythicCombat::ERollLane::ResistSkillStatus))) return nullptr;
    if (Buildup.IsSet()) {
        const float Multiplier = Source(STAT_STATUS_BUILDUP_MULTIPLIER);
        Gain = FMythicDamageApplication::ComputeBuildupPerProc(Buildup.GetValue(), Multiplier) * Share;
    }
    return Status;
}

FMythicStatusRoll::FMythicStatusRoll(const UMythicStatusEffectDefinition &Definition, const FMythicEffectContextHandle &SourceContext,
                                      float DurationOverride, int32 StackLimit, int32 Stacks, const AActor *Instigator, const UMythicCombatComponent *Source)
    : FMythicStatusRoll(Definition, FMythicStatusApplierStats(Instigator, SourceContext, Source), DurationOverride, StackLimit, Stacks) {}

FMythicStatusRoll::FMythicStatusRoll(const UMythicStatusEffectDefinition &Definition, const FMythicStrikeStats &Source,
                                      float DurationOverride, int32 StackLimit, int32 Stacks)
    : FMythicStatusRoll(Definition, FMythicStatusApplierStats(Source), DurationOverride, StackLimit, Stacks) {}

FMythicStatusRoll::FMythicStatusRoll(const UMythicStatusEffectDefinition &Definition, const FMythicStatusApplierStats &Applier,
                                      float DurationOverride, int32 StackLimit, int32 Stacks)
    : Limit(StackLimit), Operation(Definition.ControlOperation) {
    // The FName index can differ between peers.
    const FNameBuilder StatusName(Definition.StatusType.GetTagName());
    StatusHash = GetTypeHash(StatusName.ToView());
    const auto &Settings = *Applier.Settings;
    MaxReduction = Settings.MaxControlReduction;
    const bool bFull = Limit > 0 && Stacks >= Limit;
    if (!bFull && !Definition.bWorldExposure) {
        const float Scale = Settings.StatusDamageScale * Applier.PowerMultiplier() * Applier.Bonus(Definition.BonusDamageAttribute);
        Damage = MagnitudeRange(Definition.DamagePerTick, 0, Settings.StatusBaseDamagePerTick, Scale);
    }
    if (Definition.bWorldExposure) {
        FixedDuration = DurationOverride;
    } else {
        const float Scale = Settings.StatusDurationScale * Applier.Multiplier(Definition.DurationMultiplierAttribute);
        if (FMath::IsFinite(DurationOverride) && DurationOverride > 0.f) {
            FixedDuration = FMath::Clamp(DurationOverride * Scale, Settings.MinStatusDurationSeconds, Settings.MaxStatusDurationSeconds);
        } else {
            Duration = MagnitudeRange(Definition.DurationSeconds, 0, Settings.StatusBaseDurationSeconds, Scale);
        }
    }
    if (Definition.ControlMagnitude.Min > 0.f || Definition.ControlMagnitude.Max > 0.f) {
        Control = bFull ? UE::MassAbilities::FRange{}
                        : MagnitudeRange(Definition.ControlMagnitude, 0, 0.f, Applier.Bonus(Definition.ControlMagnitudeAttribute));
    }
}

FMythicStatusAmounts FMythicStatusRoll::Resolve(const MythicCombat::FHitRollKey &Key, uint32 ParentBranch, int32 Stacks,
                                                float PreviousDamage, float PreviousControl) const {
    FMythicStatusAmounts Result;
    Result.Branch = HashCombine(ParentBranch, StatusHash);
    const auto Rolls = MythicCombat::FHitRolls(Key).Branch(Result.Branch);
    const bool bFull = Limit > 0 && Stacks >= Limit;
    const float Added = bFull ? 0.f : SampleMagnitude(Damage, Rolls.Roll(MythicCombat::ERollLane::TickDamage));
    Result.Damage = UMythicStatusRegistry::ResolveStackedDamageMagnitude(PreviousDamage, Added, Stacks, Limit);
    Result.Duration = FixedDuration ? *FixedDuration : SampleMagnitude(Duration, Rolls.Roll(MythicCombat::ERollLane::Duration));
    if (Control) {
        const float Magnitude = bFull ? 0.f : SampleMagnitude(*Control, Rolls.Roll(MythicCombat::ERollLane::Control));
        Result.Control = StackControl(PreviousControl, Magnitude, Stacks, Limit, Operation, MaxReduction);
    }
    return Result;
}

bool UMythicStatusRegistry::ComposeMagnitudes(FMythicEffectSpec &Spec, const FMythicEffectSpec *Previous,
                                               const FMythicEffectContextHandle &SourceContext, float DurationOverride,
                                               const AActor *Instigator, const FMythicStrikeStats *MassStats) {
    auto *Mythic = Spec.Context.Get();
    const auto *Definition = Mythic ? Mythic->GetStatusDefinition() : nullptr;
    if (!Definition || !Mythic->SourceRolls.IsValid() || !Spec.Def || Definition->EffectToApply.GetDefaultObject() != Spec.Def
        || (Previous && Previous->Def != Spec.Def)) return false;
    const auto *Parent = SourceContext.Get();
    const int32 Stacks = Previous ? Previous->Stacks : 0;
    const int32 Limit = Spec.Def->StackLimit;
    const auto Roll = MassStats ? FMythicStatusRoll(*Definition, *MassStats, DurationOverride, Limit, Stacks)
        : FMythicStatusRoll(*Definition, SourceContext, DurationOverride, Limit, Stacks,
            Instigator, FMythicEffectContext::FindSource(Spec.Context));
    const auto *Control = Previous ? Previous->Supplied.Find(GAS_SETBYCALLER_STATUS_CONTROL_MAGNITUDE) : nullptr;
    const auto Values = Roll.Resolve(Mythic->SourceRolls, Parent ? Parent->RollBranch : Mythic->RollBranch, Stacks,
        Previous ? Previous->Read(GAS_SETBYCALLER_STATUS_DAMAGE) : 0.f,
        Control ? *Control : -1.f);
    Mythic->RollBranch = Values.Branch;
    if (Values.Damage > 0.f) Spec.Supplied.Add(GAS_SETBYCALLER_STATUS_DAMAGE, Values.Damage);
    if (Values.Duration > 0.f) Spec.Supplied.Add(GAS_SETBYCALLER_STATUS_DURATION, Values.Duration);
    if (Values.Control) Spec.Supplied.Add(GAS_SETBYCALLER_STATUS_CONTROL_MAGNITUDE, *Values.Control);
    return true;
}

bool UMythicStatusRegistry::ApplyWorldExposure(UWorld &World, const FMythicCombatQueryHit &Target,
        const UMythicStatusEffectDefinition *Definition, float Severity, float Duration) {
    if (World.GetNetMode() == NM_Client || !Definition || !Definition->bWorldExposure) return false;
    if (Target.Kind == EMythicCombatQueryHitKind::MassEntity) {
        auto *Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
        auto *Mass = World.GetSubsystem<UMassEntitySubsystem>();
        return Living && Mass && Living->MassCombat().ApplyExposure(Mass->GetMutableEntityManager(),
            {Target.MassEntity, Target.EntityId}, *Definition, Severity, Duration);
    }
    AActor *Actor = Target.Actor.Get();
    auto *ASC = Actor ? UMythicCombatComponent::Find(Actor) : nullptr;
    return ASC && ApplyStatusEffect(ASC, Definition, nullptr, nullptr, Duration, {}, {}, Severity);
}

namespace {
float ReadStatusResistance(const UMythicCombatComponent &ASC, const UMythicStatusEffectDefinition &Definition) {
    const auto &Attribute = Definition.ResistanceAttribute;
    return Attribute.IsValid() && ASC.HasStat(Attribute) ? ASC.GetStat(Attribute) : 0.f;
}
}

float UMythicStatusRegistry::GetStatusResistance(const AActor *Target, FGameplayTag Status) {
    const auto *Game = Target ? Target->GetGameInstance() : nullptr;
    const auto *Registry = Game ? Game->GetSubsystem<UMythicStatusRegistry>() : nullptr;
    const auto *Definition = Registry ? Registry->FindStatus(Status) : nullptr;
    const auto *ASC = Definition ? UMythicCombatComponent::Find(Target) : nullptr;
    return ASC ? ReadStatusResistance(*ASC, *Definition) : 0.f;
}

bool UMythicStatusRegistry::ApplyFromMass(AActor &Target, const MythicMassCombat::FAttack &Source, FGameplayTag Status,
        float Duration, const MythicCombat::FHitRollKey &Key, float ResistRoll) {
    if (!Target.HasAuthority() || !Source.Id.IsValid() || !Key.IsValid()) return false;
    auto *ASC = UMythicCombatComponent::Find(&Target);
    const auto *Game = Target.GetGameInstance();
    const auto *Registry = Game ? Game->GetSubsystem<UMythicStatusRegistry>() : nullptr;
    const auto *Definition = Registry ? Registry->FindStatus(Status) : nullptr;
    if (!ASC || !Definition) return false;
    const float Resistance = ReadStatusResistance(*ASC, *Definition);
    if (!MythicCombat::RollSucceeds(MythicCombat::SurviveChanceFromResistance(Resistance), ResistRoll)) return false;
    return ApplyStatusEffect(ASC, Definition, nullptr, nullptr, Duration, {}, Key, 0.f, &Source);
}

namespace {
TOptional<FTimespan> StatusLifetime(FMythicEffectSpec &Spec) {
    float Seconds = 0.f;
    const bool bRead = MythicEffectTranslation::ReadAmount(Spec.Def->Duration, Spec.Level,
        [&](FGameplayTag Tag) { return Spec.Supplied.Find(Tag); }, Seconds);
    if (!bRead || Seconds <= 0.f || Seconds >= FTimespan::MaxValue().GetTotalSeconds()) return {};
    Spec.Duration = Seconds;
    return FTimespan::FromSeconds(Seconds);
}
}

bool UMythicStatusRegistry::ApplyStatusEffect(UMythicCombatComponent *TargetASC, const UMythicStatusEffectDefinition *Definition, AActor *Instigator,
                                               AActor *Causer, float DurationOverride, const FMythicEffectContextHandle &SourceContext,
                                               const MythicCombat::FHitRollKey &RollKey, float ExposureLevel, const MythicMassCombat::FAttack *MassSource) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_StatusApplication);
    if (!TargetASC || !TargetASC->IsOwnerActorAuthoritative() || !Definition) {
        return false;
    }
    if (!Definition->EffectToApply) return false;

    const bool bExposure = Definition->bWorldExposure;
    if (bExposure && (Instigator || Causer || !FMath::IsFinite(ExposureLevel) || ExposureLevel <= 0.f
        || !FMath::IsFinite(DurationOverride) || DurationOverride <= 0.f)) return false;
    // Physical hazards may own their own stack. An exposure always belongs to the world, even when a body caused it.
    const auto *Parent = SourceContext.Get();
    if (!MassSource && Parent) MassSource = Parent->MassSource;
    const auto &Key = Parent ? Parent->EventRolls() : RollKey;
    AActor *StatusSourceActor = bExposure ? nullptr : (Instigator ? Instigator : Causer);
    if (MassSource) {
        auto *Target = TargetASC->GetAvatarActor();
        if (StatusSourceActor || bExposure || !Target || !Key.IsValid()
            || !FMythicHarmScope::Allows(SourceContext, Target->GetWorld(), MassSource->Id, MythicCombat::FIncidents::Identify(*Target))) return false;
    } else if (!FMythicHarmScope::Allows(SourceContext, StatusSourceActor, TargetASC->GetAvatarActor())) {
        return false;
    }
    auto *TargetWorld = TargetASC->GetWorld();
    if (StatusSourceActor && (!StatusSourceActor->HasAuthority() || StatusSourceActor->GetWorld() != TargetWorld)) return false;
    const auto *Effect = Definition->EffectToApply.GetDefaultObject();
    const auto *Game = TargetWorld ? TargetWorld->GetGameInstance() : nullptr;
    const auto *Registry = Game ? Game->GetSubsystem<UMythicStatusRegistry>() : nullptr;
    const auto *Admits = Registry ? Registry->Recipients.Find(Effect) : nullptr;
    if (!Admits) {
        UE_LOG(Myth, Warning, TEXT("StatusRegistry: %s was not applied. Add it to the status library and fix what Validate Assets reports on it."),
               *Definition->GetName());
        return false;
    }
    const auto Clock = FMythicVitalSchedule::ForStatus(*TargetASC, true);
    if (!Clock) return false;
    auto *SourceASC = MassSource ? nullptr : UMythicCombatComponent::Find(StatusSourceActor);
    AActor *ContextInstigator = StatusSourceActor;
    if (!StatusSourceActor && !MassSource) {
        ContextInstigator = TargetWorld ? TargetWorld->GetGameState() : nullptr;
        if (!ContextInstigator) return false;
    }
    AActor *ContextCauser = Causer ? Causer : Instigator;

    const auto Context = SourceASC ? SourceASC->MakeEffectContext() : FMythicEffectContextHandle::Make();
    auto *Mythic = Context.Get();
    Mythic->DamageOrigin = GAS_HIT_PERIODIC;
    Mythic->SetStatusDefinition(Definition);
    if (StatusSourceActor) Mythic->StatusSource = MythicCombat::FIncidents::Identify(*StatusSourceActor);
    Mythic->SourceRolls = Key;
    if (MassSource) {
        Mythic->StatusSource = MassSource->Id;
        Mythic->SourceActivationId = MassSource->Activation;
        Mythic->SetReactions(MassSource->Reactions);
        Mythic->RollBranch = MassSource->Branch;
    }
    if (Parent) {
        Mythic->SourceActivationId = Parent->SourceActivationId;
        Mythic->SetReactions(Parent->GetReactions());
        Mythic->RollBranch = Parent->RollBranch;
    }
    if (!Mythic->SourceRolls.IsValid()) {
        Mythic->SourceRolls = MythicCombat::ReserveHit(StatusSourceActor, TargetASC->GetAvatarActor());
    }
    Context.AddInstigator(ContextInstigator, ContextCauser);
    Context.AddSourceObject(Definition);

    const auto Spec = MakeShared<FMythicEffectSpec>(*Effect, Context, bExposure ? ExposureLevel : 1.f);
    if (MassSource) Spec->SourceTags = MassSource->Tags;

    auto *Recipient = TargetASC->GetAvatarActor();
    Clock->Drain();
    if (!IsValid(TargetASC) || !IsValid(Recipient) || TargetASC->GetAvatarActor() != Recipient
        || (SourceASC && !IsValid(SourceASC))) return false;
    const auto Previous = Clock->FindStack(*TargetASC, *Spec);
    if (MassSource) {
        const auto &Tags = UMythicTagComponent::Read(TargetASC);
        const auto Read = [&](const FMythicStat &Key) { return MassSource->Read(Key, Tags); };
        const FMythicStrikeStats Stats{MassSource->Tags, Read};
        if (!ComposeMagnitudes(*Spec, Previous.Get(), SourceContext, DurationOverride, nullptr, &Stats)) return false;
    } else if (!ComposeMagnitudes(*Spec, Previous.Get(), SourceContext, DurationOverride, Instigator)) return false;

    // Validate the complete payload before consuming another status or reserving a control trigger.
    if (!Admits->IsEmpty() && !Admits->Matches(UMythicTagComponent::Read(TargetASC))) return false;
    const auto Lifetime = StatusLifetime(*Spec);
    if (!Lifetime) return false;
    TGuardValue<bool> Applying(TargetASC->bApplyingCondition, true);
    TOptional<FMythicCcTrackState> PreviousControl;
    if (Definition->bHardCrowdControl) {
        if (const auto *Track = TargetASC->CcHardTrackStates.Find(Definition->StatusType)) PreviousControl = *Track;
        if (!TargetASC->TryAdmitHardCrowdControl(Definition->StatusType)) return false;
    }
    const auto *SelectedReaction = Definition->SelectReaction(UMythicTagComponent::Read(TargetASC));
    const auto NotifyTarget = [&] {
        if (SelectedReaction && SelectedReaction->bConsumeExistingStatus) {
            RemoveGrantedStatuses(*TargetASC, SelectedReaction->RequiredTargetTag);
        }
        VisitStatusEvents(*Definition, SelectedReaction, [&](FGameplayTag Tag, FGameplayTag Cue, float Magnitude) {
            if (!IsValid(Recipient) || TargetASC->GetAvatarActor() != Recipient) return;
            auto *World = Recipient->GetWorld();
            const auto Position = Recipient->GetActorLocation();
            const auto Id = Cue.IsValid() ? MythicCombat::FIncidents::Identify(*Recipient) : FMythicEntityId{};
            if (Tag.IsValid()) {
                FMythicEventData Event;
                Event.EventTag = Tag;
                Event.Instigator = Instigator;
                Event.Target = Recipient;
                Event.EventMagnitude = Magnitude;
                Event.OptionalObject = Definition;
                Event.ContextHandle = Context;
                Event.InstigatorTags.AddTag(Definition->StatusType);
                UMythicEventComponent::Send(*TargetASC, Event);
            }
            if (World && Cue.IsValid()) UMythicFXChannelSubsystem::SendBurst(*World, Cue, Position, Id, Mythic->StatusSource);
        });
    };
    if (SelectedReaction && SelectedReaction->bSuppressStatusApplication) {
        NotifyTarget();
        return true;
    }
    // The clock times the pulses, and each one is a single payment.
    if (!Clock->ApplyStatus(*TargetASC, Spec, *Lifetime, FTimespan::FromSeconds(Effect->Period))) {
        if (Definition->bHardCrowdControl) {
            if (PreviousControl) TargetASC->CcHardTrackStates.Add(Definition->StatusType, PreviousControl.GetValue());
            else TargetASC->CcHardTrackStates.Remove(Definition->StatusType);
        }
        return false;
    }
    NotifyTarget();
    TeachStatusIfNew(TargetASC, Definition);
    return true;
}

bool UMythicStatusRegistry::ApplyStatusToActor(AActor *Target, FGameplayTag StatusType, AActor *Instigator, float DurationOverride) {
    return ApplyStatusToActorWithContext(Target,StatusType,Instigator,DurationOverride,{});
}

bool UMythicStatusRegistry::ApplyStatusToActorWithContext(AActor *Target, FGameplayTag StatusType, AActor *Instigator, float DurationOverride,
                                                         const FMythicEffectContextHandle &SourceContext, const MythicCombat::FHitRollKey &RollKey) {
    if (!Target || !Target->HasAuthority()) {
        return false;
    }

    UMythicCombatComponent *TargetASC = UMythicCombatComponent::Find(Target);
    if (!TargetASC) {
        return false;
    }
    const UWorld *World = Target ? Target->GetWorld() : nullptr;
    const UGameInstance *GameInstance = World ? World->GetGameInstance() : nullptr;
    const UMythicStatusRegistry *Registry = GameInstance ? GameInstance->GetSubsystem<UMythicStatusRegistry>() : nullptr;
    if (!Registry) {
        return false;
    }
    const UMythicStatusEffectDefinition *Definition = Registry->FindStatus(StatusType);
    return ApplyStatusEffect(TargetASC, Definition, Instigator, Instigator, DurationOverride, SourceContext, RollKey);
}
