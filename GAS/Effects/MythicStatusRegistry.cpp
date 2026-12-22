
#include "MythicStatusRegistry.h"
#include "GAS/MythicStatDiminishing.h"
#include "GAS/MythicEffectProjection.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/AttributeSets/Shared/MythicCondition.h"
#include "Settings/MythicCombatSettings.h"

#include "Mythic.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Engine/AssetManager.h"
#include "Engine/GameInstance.h"
#include "UObject/UnrealType.h"
#include "Engine/StreamableManager.h"
#include "NiagaraSystem.h"
#include "GAS/Feedback/MythicFXChannelSubsystem.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "GameplayEffect.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRoll.h"
#include "GAS/Effects/MythicVitalSchedule.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/MythicStatContribution.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "AI/NPCs/MythicNpcHusk.h"
#include "MassEntitySubsystem.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "Knowledge/MythicCodexComponent.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicValuesSettings.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "Knowledge/MythicTags_Knowledge.h"
#include "World/Survival/SurvivalCore.h"

UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_SETBYCALLER_STATUS_DAMAGE, "SetByCaller.Status.Damage",
                               "Per-tick damage handed to an authored status effect");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_SETBYCALLER_STATUS_DURATION, "SetByCaller.Status.Duration",
                               "Seconds handed to an authored status effect");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_SETBYCALLER_STATUS_CONTROL_MAGNITUDE, "SetByCaller.Status.ControlMagnitude",
                               "Snapshotted aggregate control strength handed to a control status effect");

namespace {
const FActiveGameplayEffect *FindActiveStatusStack(const UAbilitySystemComponent &TargetASC,
                                                  const UMythicStatusEffectDefinition *Definition,
                                                  const UGameplayEffect &EffectCDO,
                                                  const FMythicGameplayEffectContext &Application) {
    const EGameplayEffectStackingType StackingType = EffectCDO.GetStackingType();
    if (StackingType == EGameplayEffectStackingType::None) {
        return nullptr;
    }

    const auto *SourceASC = Application.GetOriginalInstigatorAbilitySystemComponent();
    const auto *LocalSource = Application.GetOriginalInstigator();
    if (!SourceASC && StackingType == EGameplayEffectStackingType::AggregateBySource
        && EffectCDO.DurationPolicy == EGameplayEffectDurationType::HasDuration
        && EffectCDO.GetStackExpirationPolicy() == EGameplayEffectStackingExpirationPolicy::ClearEntireStack) {
        const auto *Target = Cast<UMythicAbilitySystemComponent>(&TargetASC);
        if (Target && !Target->IsConditionTransitionActive()) {
            return Target->FindSourceStatus(*Definition, Application.StatusSource, LocalSource);
        }
    }

    for (const FActiveGameplayEffect &Effect : &TargetASC.GetActiveGameplayEffects()) {
        if (Effect.Spec.Def != &EffectCDO || Effect.Spec.GetEffectContext().GetSourceObject() != Definition) {
            continue;
        }
        if (StackingType != EGameplayEffectStackingType::AggregateBySource) return &Effect;
        const auto &Context = Effect.Spec.GetEffectContext();
        if (!SourceASC) {
            const auto *Applied = FMythicGameplayEffectContext::ExtractEffectContext(Context);
            if (!Applied || Applied->StatusSource != Application.StatusSource) continue;
            if (Application.StatusSource.IsValid() || (LocalSource && Applied->GetOriginalInstigator() == LocalSource)) return &Effect;
        } else {
            if (const auto *World = TargetASC.GetWorld()) UMythicStatusRegistry::RefreshSource(Effect.Spec, *World);
            if (Context.GetOriginalInstigatorAbilitySystemComponent() == SourceASC) return &Effect;
        }
    }
    return nullptr;
}
}

void UMythicStatusRegistry::Initialize(
    FSubsystemCollectionBase &Collection) {
    Super::Initialize(Collection);
    BuildIndex();
}

void UMythicStatusRegistry::Deinitialize() {
    if (StatusPresentation.IsValid()) {
        StatusPresentation->CancelHandle();
        StatusPresentation.Reset();
    }
    SurvivalEffects.Reset();
    StatusByType.Reset();
    StatusDelivery.Reset();
    OnHit.Reset();
    for (auto &Definition : StatusByMeter) Definition = nullptr;
    Library = nullptr;
    bIndexed = false;
    Super::Deinitialize();
}

void UMythicStatusRegistry::IndexSurvivalEffects() {
    const auto &Values = UMythicValuesSettings::Get();
    if (!Values.bSurvivalNeedsEnabled) return;
    const auto Add = [this](uint8 Bit, const TSoftClassPtr<UGameplayEffect> &Soft, const FText &Name, FGameplayTag Term) {
        FMythicMappedSurvivalStatus Row;
        Row.Bit = Bit;
        Row.Effect = Soft.LoadSynchronous();
        Row.Name = Name;
        Row.TermTag = Term;
        const auto *Effect = Row.Effect.GetDefaultObject();
        if (!ensureMsgf(Effect && Effect->DurationPolicy == EGameplayEffectDurationType::Infinite
            && Effect->Period.GetValueAtLevel(1.f) == 0.f && Effect->Executions.IsEmpty() && Effect->GetGrantedTags().IsEmpty(),
            TEXT("A survival state needs a persistent modifier-only effect: %s"), *Soft.ToString())) return;

        for (const auto &Modifier : Effect->Modifiers) {
            float Value = 0.f;
            if (!ensureMsgf(Modifier.ModifierOp == EGameplayModOp::Additive
                && Modifier.EvaluationChannelSettings.GetEvaluationChannel() == EGameplayModEvaluationChannel::Channel0
                && Modifier.SourceTags.IsEmpty() && Modifier.TargetTags.IsEmpty()
                && Modifier.ModifierMagnitude.GetStaticMagnitudeIfPossible(1.f, Value) && FMath::IsFinite(Value),
                TEXT("A survival state needs unconditional AddBase modifiers: %s"), *Soft.ToString())) return;
            if (Modifier.Attribute == UMythicAttributeSet_Defense::GetHealthRegenRateAttribute()) Row.HealthRegen += Value;
            if (Modifier.Attribute == UMythicAttributeSet_Utility::GetStaminaRegenRateAttribute()) Row.StaminaRegen += Value;
        }
        SurvivalEffects.Add(MoveTemp(Row));
    };
    Add(ESSB_Starving, Values.SurvivalStarvingEffect, NSLOCTEXT("MythicSurvival", "Starving", "Starving"), CODEX_TERM_STATUS_STARVING);
    Add(ESSB_WellFed, Values.SurvivalWellFedEffect, NSLOCTEXT("MythicSurvival", "WellFed", "Well Fed"), CODEX_TERM_STATUS_WELLFED);
    Add(ESSB_Dehydrated, Values.SurvivalDehydratedEffect, NSLOCTEXT("MythicSurvival", "Dehydrated", "Dehydrated"), CODEX_TERM_STATUS_DEHYDRATED);
    Add(ESSB_Cold, Values.SurvivalColdEffect, NSLOCTEXT("MythicSurvival", "Cold", "Cold"), CODEX_TERM_STATUS_COLD);
}

TConstArrayView<FMythicStatusProc> UMythicStatusRegistry::OnHitFor(const UAbilitySystemComponent *ASC) {
    const UWorld *World = ASC ? ASC->GetWorld() : nullptr;
    const UGameInstance *Game = World ? World->GetGameInstance() : nullptr;
    const auto *Registry = Game ? Game->GetSubsystem<UMythicStatusRegistry>() : nullptr;
    return Registry ? Registry->GetOnHit() : TConstArrayView<FMythicStatusProc>{};
}

namespace {
// Execution CDOs predate the game instance. Discover the GAS families here and bind actual pairs in BuildIndex.
struct FStatusFields {
    TArray<FGameplayAttribute> Chances;
    TArray<FGameplayAttribute> Resistances;
    TArray<FGameplayAttribute> Scaling;

    FStatusFields() {
        for (TFieldIterator<FStructProperty> It(UMythicAttributeSet_Offense::StaticClass(), EFieldIterationFlags::None); It; ++It) {
            if (It->Struct != FGameplayAttributeData::StaticStruct()) continue;
            const FString Name = It->GetName();
            if (Name.StartsWith(TEXT("Apply")) && Name.EndsWith(TEXT("OnHitChance"))) Chances.Emplace(*It);
            if (Name.EndsWith(TEXT("BonusDamage")) || Name.EndsWith(TEXT("DurationMultiplier"))) Scaling.Emplace(*It);
        }
        for (TFieldIterator<FStructProperty> It(UMythicAttributeSet_Defense::StaticClass(), EFieldIterationFlags::None); It; ++It) {
            if (It->Struct != FGameplayAttributeData::StaticStruct()) continue;
            const FString Name = It->GetName();
            if (Name.EndsWith(TEXT("Resistance"))) Resistances.Emplace(*It);
        }
    }
};

const FStatusFields &StatusFields() {
    static const FStatusFields Fields;
    return Fields;
}
}

TConstArrayView<FGameplayAttribute> UMythicStatusRegistry::ProcAttributes(EGameplayEffectAttributeCaptureSource Side) {
    const auto &Fields = StatusFields();
    return Side == EGameplayEffectAttributeCaptureSource::Source ? Fields.Chances : Fields.Resistances;
}

TConstArrayView<FGameplayAttribute> UMythicStatusRegistry::ScalingAttributes() { return StatusFields().Scaling; }

void UMythicStatusRegistry::AppendCaptures(TArray<FGameplayEffectAttributeCaptureDefinition> &Out,
                                            EGameplayEffectAttributeCaptureSource Side) {
    for (const auto &Attribute : ProcAttributes(Side)) Out.Emplace(Attribute, Side, false);
}

namespace {
bool IsDamagePulse(const UGameplayEffect &Effect) {
    return Effect.Executions.Num() == 1 && Effect.Executions[0].CalculationClass == UMythicStatusDamage::StaticClass();
}
}

UMythicStatusRegistry::EStatusDelivery UMythicStatusRegistry::Classify(const UGameplayEffect &Effect) {
    if (!Effect.Modifiers.IsEmpty() || !Effect.GameplayCues.IsEmpty()) return EStatusDelivery::Engine;
    const bool bPulse = IsDamagePulse(Effect);
    if (bPulse) {
        const auto &Execution = Effect.Executions[0];
        if (!Execution.CalculationModifiers.IsEmpty() || !Execution.ConditionalGameplayEffects.IsEmpty()
            || !Execution.PassedInTags.IsEmpty()) return EStatusDelivery::Engine;
    } else if (!Effect.Executions.IsEmpty() || Effect.Period.GetValueAtLevel(1.f) != UGameplayEffect::NO_PERIOD) {
        return EStatusDelivery::Engine;
    }
    FMassEffectSpec Grant;
    if (!MythicEffectTranslation::ReadTagGrant(Effect, Grant)) return EStatusDelivery::Engine;
    float MaxDuration = 0.f;
    const auto Stacking = Effect.GetStackingType();
    const bool bGrouped = Stacking == EGameplayEffectStackingType::AggregateBySource
        || (!bPulse && Stacking == EGameplayEffectStackingType::AggregateByTarget);
    const bool bTimed = bGrouped && Effect.DurationPolicy == EGameplayEffectDurationType::HasDuration
        && Effect.GetStackExpirationPolicy() == EGameplayEffectStackingExpirationPolicy::ClearEntireStack
        && Effect.GetClass()->GetSuperClass() == UGameplayEffect::StaticClass()
        && Effect.OverflowEffects.IsEmpty() && Effect.GetBlockedAbilityTags().IsEmpty()
        && Grant.Ongoing.IsEmpty() && Grant.RemoveWhen.IsEmpty()
        && Effect.MaxDurationMagnitude.GetMagnitudeCalculationType() == EGameplayEffectMagnitudeCalculation::ScalableFloat
        && Effect.MaxDurationMagnitude.GetStaticMagnitudeIfPossible(1.f, MaxDuration) && MaxDuration <= 0.f;
    if (bPulse) return bTimed ? EStatusDelivery::TimedPulse : EStatusDelivery::DirectPulse;
    return bTimed ? EStatusDelivery::TimedTags : EStatusDelivery::Engine;
}

bool UMythicStatusRegistry::PaysDamageDirectly(const UGameplayEffect *Effect) const {
    const auto Delivery = StatusDelivery.FindRef(FObjectKey(Effect));
    return Delivery == EStatusDelivery::TimedPulse || Delivery == EStatusDelivery::DirectPulse;
}

void UMythicStatusRegistry::BuildIndex() {
    if (bIndexed) {
        return;
    }
    bIndexed = true;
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

    TArray<FSoftObjectPath> PresentationPaths;
    StatusByType.Reserve(Library->Statuses.Num());
    OnHit.Reserve(Library->Statuses.Num());
    PresentationPaths.Reserve(Library->Statuses.Num());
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
                Row.Chance = FGameplayEffectAttributeCaptureDefinition(Definition->OnHitChanceAttribute,
                    EGameplayEffectAttributeCaptureSource::Source, false);
                Row.Resistance = FGameplayEffectAttributeCaptureDefinition(Definition->ResistanceAttribute,
                    EGameplayEffectAttributeCaptureSource::Target, false);
                const FNameBuilder Identity(Row.Type.GetTagName());
                Row.RollId = GetTypeHash(Identity.ToView());
            }
        }
        StatusByType.Add(Definition->StatusType, Definition);
        const auto *Effect = Definition->EffectToApply.GetDefaultObject();
        if (Effect) StatusDelivery.Add(FObjectKey(Effect), Classify(*Effect));
        const FSoftObjectPath IconPath = Definition->Icon.ToSoftObjectPath();
        if (IconPath.IsValid()) {
            PresentationPaths.AddUnique(IconPath);
        }
    }

    if (const auto *World = GetWorld(); World && World->IsNetMode(NM_DedicatedServer)) return;
    for (const auto &Pair : Library->Bursts) {
        const auto &Burst = Pair.Value;
        for (const auto &Path : {Burst.Particles.ToSoftObjectPath(), Burst.Sound.ToSoftObjectPath(),
                Burst.Shake.ToSoftObjectPath(), Burst.Rumble.ToSoftObjectPath()}) {
            if (Path.IsValid()) PresentationPaths.AddUnique(Path);
        }
    }
    if (!PresentationPaths.IsEmpty()) {
        FStreamableDelegateWithHandle Ready;
#if WITH_EDITOR
        // Editor builds otherwise compile deferred Niagara scripts on the first hit.
        Ready.BindLambda([](TSharedPtr<FStreamableHandle> Handle) {
            Handle->ForEachLoadedAsset([](UObject *Asset) {
                if (auto *System = Cast<UNiagaraSystem>(Asset); System && System->NeedsRequestCompile()) {
                    System->RequestCompile(false);
                }
            });
        });
#endif
        StatusPresentation =
            UAssetManager::GetStreamableManager().RequestAsyncLoad(
                MoveTemp(PresentationPaths), MoveTemp(Ready),
                FStreamableManager::DefaultAsyncLoadPriority, false, false,
                TEXT("Mythic status icons and bursts"));
    }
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

void UMythicStatusRegistry::PlayStatusCue(UAbilitySystemComponent *TargetASC, const FGameplayTag &CueTag) {
    if (!TargetASC || !CueTag.IsValid()) {
        return;
    }
    UMythicAbilitySystemComponent *MythicASC = Cast<UMythicAbilitySystemComponent>(TargetASC);
    if (!MythicASC) {
        return;
    }
    FGameplayCueParameters CueParams;
    if (const AActor *TargetActor = TargetASC->GetAvatarActor()) {
        CueParams.Location = TargetActor->GetActorLocation();
    }
    MythicASC->ExecuteGameplayCueMulticast(CueTag, CueParams);
}

bool UMythicStatusRegistry::ShouldTeachStatus(bool bTargetIsPlayer, bool bAlreadyKnown, bool bHasDescription) {
    return bTargetIsPlayer && !bAlreadyKnown && bHasDescription;
}

namespace {
// Names a status the first time it happens to a player, and records it as known. The codex glossary is what
// remembers, so this survives a reload and cannot fire twice for the same character.
void TeachStatusIfNew(const UAbilitySystemComponent *TargetASC, const UMythicStatusEffectDefinition *Definition) {
    if (!TargetASC || !Definition || !Definition->StatusType.IsValid()) {
        return;
    }

    APawn *TargetPawn = nullptr;
    AController *TargetController = nullptr;
    APlayerState *TargetPS = nullptr;
    UMythicGameplayEffectContextLibrary::ResolveInstigator(TargetASC->GetAvatarActor(), TargetPawn, TargetController, TargetPS);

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
    FMythicStatusApplierStats(const AActor *Instigator, const FGameplayEffectContextHandle &Context,
                        const UAbilitySystemComponent *ResolvedASC = nullptr) {
        const auto *Source = FMythicGameplayEffectContext::ExtractEffectContext(Context);
        if (Source && Source->ActionSnapshot && Source->ActionSnapshot->Source) {
            Snapshot = Source->ActionSnapshot->Source.Get();
            SourceTags = &Snapshot->GetEvaluationTags(Source->ActionFacets, Scratch);
        } else if (Instigator) {
            ASC = ResolvedASC ? ResolvedASC : UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Instigator);
            if (Source && Source->HitBases && ASC && Source->GetInstigatorAbilitySystemComponent() == ASC) {
                Hit = Source;
                Scratch = ASC->GetOwnedGameplayTags();
                Scratch.AppendTags(Source->ActionFacets);
            }
        }
        if (Snapshot || Hit) {
            if (const auto *Trace = Context.GetHitResult()) {
                if (const auto *Target = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Trace->GetActor())) {
                    TargetTags = &Target->GetOwnedGameplayTags();
                }
            }
        }
    }

    bool Read(const FGameplayAttribute &Attribute, float &OutRaw) const {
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
            FAggregatorEvaluateParameters Evaluation;
            Evaluation.SourceTags = &Scratch;
            Evaluation.TargetTags = TargetTags;
            return Hit->ReadSource(*Hit->GetInstigatorAbilitySystemComponent(), Attribute, Evaluation, OutRaw);
        }
        // A missing multiplier must leave a hazard's authored roll intact.
        if (!ASC || !Attribute.IsValid() || !ASC->HasAttributeSetForAttribute(Attribute)) {
            return false;
        }
        OutRaw = ASC->GetNumericAttribute(Attribute);
        return true;
    }

    float Multiplier(const FGameplayAttribute &Attribute) const {
        float Raw;
        return Read(Attribute, Raw) ? FMythicStatDiminishingRules::Apply(Settings->StatDiminishing, Attribute, Raw) : 1.0f;
    }

    float Bonus(const FGameplayAttribute &Attribute) const {
        float Raw;
        return Read(Attribute, Raw) ? FMythicStatDiminishingRules::ApplyToBonus(Settings->StatDiminishing, Attribute, Raw) : 1.0f;
    }

    float PowerMultiplier() const {
        const FGameplayAttribute &Power = UMythicAttributeSet_Offense::GetPowerAttribute();
        float Value;
        if (!Read(Power, Value)) {
            return 1.0f;
        }
        return FMythicStatContributionRules::ApplyToBase(
            Settings->StatContributions.Contributions, UMythicAttributeSet_Offense::GetDamagePerHitAttribute(), 1.0f,
            [&](const FGameplayAttribute &Attribute) {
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
    const FMythicGameplayEffectContext *Hit = nullptr;
    const UAbilitySystemComponent *ASC = nullptr;
    const FMythicAbilityActionSource *Snapshot = nullptr;
    FGameplayTagContainer Scratch;
    const FGameplayTagContainer *SourceTags = nullptr;
    const FGameplayTagContainer *TargetTags = &FGameplayTagContainer::EmptyContainer;
};

namespace {
float CombineControlMagnitudes(const UAbilitySystemComponent *ASC, const FGameplayTag &StateTag, float FallbackMagnitude, bool bBonus) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_ControlMagnitudes);
    if (!ASC || !StateTag.IsValid()) {
        return 1.0f;
    }
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
    FMythicControlMagnitudes Magnitudes{bBonus, Settings->MaxControlReduction, Settings->MinControlMultiplier};
    if (const auto *Life = UMythicLifeComponent::FindHealthComponent(ASC->GetAvatarActor())) {
        Life->ReadTimedControl(StateTag, Magnitudes);
    }
    for (const FActiveGameplayEffect &Effect : &ASC->GetActiveGameplayEffects()) {
        const FGameplayEffectSpec &Spec = Effect.Spec;
        // GAS owning-tag queries include both asset and granted tags, including runtime additions.
        if (!Spec.Def || !(Spec.Def->GetGrantedTags().HasTag(StateTag) || Spec.DynamicGrantedTags.HasTag(StateTag)
            || Spec.Def->GetAssetTags().HasTag(StateTag) || Spec.GetDynamicAssetTags().HasTag(StateTag))) {
            continue;
        }
        if (!Effect.IsPendingRemove && !Effect.bIsInhibited) {
            Magnitudes.Add(Spec.GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_CONTROL_MAGNITUDE, false, -1.f));
        }
    }
    return Magnitudes.Resolve(FallbackMagnitude);
}
}

bool UMythicStatusRegistry::TryReadApplierStat(const AActor *Instigator, const FGameplayAttribute &Attribute,
                                               float &OutRaw, const FGameplayEffectContextHandle &SourceContext) {
    const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(SourceContext);
    if (Context && Context->MassSource) {
        OutRaw = Context->MassSource->Read(Attribute, FGameplayTagContainer::EmptyContainer);
        return FMath::IsFinite(OutRaw);
    }
    return FMythicStatusApplierStats(Instigator, SourceContext).Read(Attribute, OutRaw);
}

float UMythicStatusRegistry::ResolveApplierMultiplier(const AActor *Instigator, const FGameplayAttribute &Attribute,
                                                      const FGameplayEffectContextHandle &SourceContext) {
    return FMythicStatusApplierStats(Instigator, SourceContext).Multiplier(Attribute);
}

float UMythicStatusRegistry::ResolveApplierBonus(const AActor *Instigator, const FGameplayAttribute &Attribute,
                                                 const FGameplayEffectContextHandle &SourceContext) {
    return FMythicStatusApplierStats(Instigator, SourceContext).Bonus(Attribute);
}

float UMythicStatusRegistry::ResolveApplierPowerMultiplier(const AActor *Instigator, const FGameplayEffectContextHandle &SourceContext) {
    return FMythicStatusApplierStats(Instigator, SourceContext).PowerMultiplier();
}

float UMythicStatusRegistry::GetControlReductionMultiplier(const UAbilitySystemComponent *TargetASC, FGameplayTag StateTag, float FallbackMagnitude) {
    return CombineControlMagnitudes(TargetASC, StateTag, FallbackMagnitude, false);
}

float UMythicStatusRegistry::GetControlBonusMultiplier(const UAbilitySystemComponent *TargetASC, FGameplayTag StateTag, float FallbackMagnitude) {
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

UAbilitySystemComponent *UMythicStatusRegistry::ResolveStatusEffectSourceASC(AActor *Instigator, UAbilitySystemComponent *TargetASC) {
    if (!Instigator && TargetASC && TargetASC->GetWorld()) Instigator = TargetASC->GetWorld()->GetGameState();
    return Instigator ? UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Instigator) : nullptr;
}

bool UMythicStatusRegistry::PrepareStatusPeriod(FGameplayEffectSpec &Spec, UAbilitySystemComponent &Target, float &Period) {
    const UGameplayEffect *Effect = Spec.Def.Get();
    Period = Spec.GetPeriod();
    if (!Effect || !FMath::IsFinite(Period) || Period < 0.f) return false;
    const bool bPulse = IsDamagePulse(*Effect);
    if (Period == UGameplayEffect::NO_PERIOD) {
        return !bPulse && !Effect->Modifiers.ContainsByPredicate([](const FGameplayModifierInfo &Modifier) {
            return Modifier.Attribute == UMythicAttributeSet_Life::GetDamageAttribute();
        });
    }

    // With no GAS period, a Damage modifier would change the target continuously.
    if (!bPulse || !Effect->Modifiers.IsEmpty() || Effect->DurationPolicy != EGameplayEffectDurationType::HasDuration
        || Effect->GetStackExpirationPolicy() != EGameplayEffectStackingExpirationPolicy::ClearEntireStack
        || Effect->bExecutePeriodicEffectOnApplication || Effect->StackPeriodResetPolicy != EGameplayEffectStackingPeriodPolicy::NeverReset
        || Effect->PeriodicInhibitionPolicy != EGameplayEffectPeriodInhibitionRemovedPolicy::NeverReset
        || !Target.IsA<UMythicAbilitySystemComponent>() || !UWorld::GetSubsystem<UMythicClockSubsystem>(Target.GetWorld())) {
        UE_LOG(Myth, Error, TEXT("StatusRegistry: %s needs a finite, deferred MythicStatusDamage execution on a Mythic ASC."), *Effect->GetName());
        return false;
    }
    Spec.Period = UGameplayEffect::NO_PERIOD;
    return true;
}

const UMythicStatusEffectDefinition *FMythicSkillStatus::Resolve(const MythicCombat::FHitRollKey &Key, float Share,
        TFunctionRef<float(const FGameplayAttribute &)> Source, TFunctionRef<float(const FGameplayAttribute &)> Target,
        TOptional<float> &Gain) const {
    const auto *Status = Definition.Get();
    if (!Status) return nullptr;
    const auto &Attribute = Status->ResistanceAttribute;
    const float Resistance = Attribute.IsValid() ? Target(Attribute) : 0.f;
    const float Chance = 1.f - MythicCombat::ClampProbability(Resistance, GetDefault<UMythicCombatSettings>()->MaxStatusResistance);
    if (!MythicCombat::RollSucceeds(Chance, MythicCombat::FHitRolls(Key).Roll(MythicCombat::ERollLane::ResistSkillStatus))) return nullptr;
    if (Buildup.IsSet()) {
        const float Multiplier = Source(UMythicAttributeSet_Offense::GetStatusBuildupMultiplierAttribute());
        Gain = UMythicDamageApplication::ComputeBuildupPerProc(Buildup.GetValue(), Multiplier) * Share;
    }
    return Status;
}

FMythicStatusRoll::FMythicStatusRoll(const UMythicStatusEffectDefinition &Definition, const FGameplayEffectContextHandle &SourceContext,
                                      float DurationOverride, int32 StackLimit, int32 Stacks, const AActor *Instigator, const UAbilitySystemComponent *Source)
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

bool UMythicStatusRegistry::ComposeMagnitudes(FGameplayEffectSpec &Spec, const FGameplayEffectSpec *Previous,
                                               const FGameplayEffectContextHandle &SourceContext, float DurationOverride,
                                               const AActor *Instigator, const FMythicStrikeStats *MassStats) {
    auto *Mythic = FMythicGameplayEffectContext::ExtractEffectContext(Spec.GetContext());
    const auto *Definition = Mythic ? Mythic->GetStatusDefinition() : nullptr;
    if (!Definition || !Mythic->SourceRolls.IsValid() || !Spec.Def || Definition->EffectToApply.GetDefaultObject() != Spec.Def
        || (Previous && Previous->Def != Spec.Def)) return false;
    const auto *Parent = FMythicGameplayEffectContext::ExtractEffectContext(SourceContext);
    const int32 Stacks = Previous ? Previous->GetStackCount() : 0;
    const int32 Limit = Spec.Def->GetStackLimitCount();
    const auto Roll = MassStats ? FMythicStatusRoll(*Definition, *MassStats, DurationOverride, Limit, Stacks)
        : FMythicStatusRoll(*Definition, SourceContext, DurationOverride, Limit, Stacks,
            Instigator, Spec.GetContext().GetOriginalInstigatorAbilitySystemComponent());
    const auto Values = Roll.Resolve(Mythic->SourceRolls, Parent ? Parent->RollBranch : Mythic->RollBranch, Stacks,
        Previous ? Previous->GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_DAMAGE, false, 0.f) : 0.f,
        Previous && Roll.Control ? Previous->GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_CONTROL_MAGNITUDE, false, -1.f) : -1.f);
    Mythic->RollBranch = Values.Branch;
    if (Values.Damage > 0.f) Spec.SetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_DAMAGE, Values.Damage);
    if (Values.Duration > 0.f) Spec.SetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_DURATION, Values.Duration);
    if (Values.Control) Spec.SetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_CONTROL_MAGNITUDE, *Values.Control);
    return true;
}

bool UMythicStatusRegistry::ApplyWorldExposure(const FMythicCombatQueryHit &Target,
        const UMythicStatusEffectDefinition *Definition, AActor &Causer, float Severity, float Duration) {
    auto *World = Causer.GetWorld();
    if (!World || !Causer.HasAuthority() || !Definition || !Definition->bWorldExposure) return false;
    AActor *Actor = Target.Actor.Get();
    if (Target.Kind == EMythicCombatQueryHitKind::MassEntity) {
        auto *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
        auto *Mass = World->GetSubsystem<UMassEntitySubsystem>();
        if (!Living || !Mass) return false;
        auto *Body = Living->FindHusk(Target.MassEntity);
        if (!Body) {
            return Living->MassCombat().ApplyExposure(Mass->GetMutableEntityManager(),
                {Target.MassEntity, Target.EntityId}, *Definition, Severity, Duration);
        }
        if (Body->GetEntityId() != Target.EntityId) return false;
        Actor = Body;
    }
    auto *ASC = Actor ? UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Actor) : nullptr;
    return ASC && ApplyWorldExposure(*ASC, Definition, Causer, Severity, Duration);
}

bool UMythicStatusRegistry::ApplyWorldExposure(UAbilitySystemComponent &Target, const UMythicStatusEffectDefinition *Definition,
                                               AActor &Causer, float Severity, float Duration) {
    if (!Definition || !Definition->bWorldExposure || !Causer.HasAuthority() || Target.GetWorld() != Causer.GetWorld()) return false;
    return ApplyStatusEffect(&Target, Definition, nullptr, &Causer, Duration, {}, nullptr, {}, Severity);
}

namespace {
float ReadStatusResistance(const UAbilitySystemComponent &ASC, const UMythicStatusEffectDefinition &Definition) {
    const auto &Attribute = Definition.ResistanceAttribute;
    return Attribute.IsValid() && ASC.HasAttributeSetForAttribute(Attribute) ? ASC.GetNumericAttribute(Attribute) : 0.f;
}
}

float UMythicStatusRegistry::GetStatusResistance(const AActor *Target, FGameplayTag Status) {
    const auto *Game = Target ? Target->GetGameInstance() : nullptr;
    const auto *Registry = Game ? Game->GetSubsystem<UMythicStatusRegistry>() : nullptr;
    const auto *Definition = Registry ? Registry->FindStatus(Status) : nullptr;
    const auto *ASC = Definition ? UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Target) : nullptr;
    return ASC ? ReadStatusResistance(*ASC, *Definition) : 0.f;
}

bool UMythicStatusRegistry::ApplyFromMass(AActor &Target, const MythicMassCombat::FAttack &Source, FGameplayTag Status,
        float Duration, const MythicCombat::FHitRollKey &Key, float ResistRoll) {
    if (!Target.HasAuthority() || !Source.Id.IsValid() || !Key.IsValid()) return false;
    auto *ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(&Target);
    const auto *Game = Target.GetGameInstance();
    const auto *Registry = Game ? Game->GetSubsystem<UMythicStatusRegistry>() : nullptr;
    const auto *Definition = Registry ? Registry->FindStatus(Status) : nullptr;
    if (!ASC || !Definition) return false;
    const float Resistance = ReadStatusResistance(*ASC, *Definition);
    if (!MythicCombat::RollSucceeds(MythicCombat::SurviveChanceFromResistance(Resistance), ResistRoll)) return false;
    return ApplyStatusEffect(ASC, Definition, nullptr, nullptr, Duration, {}, nullptr, Key, 0.f, &Source);
}

TSharedPtr<FMythicVitalSchedule> UMythicStatusRegistry::StatusClock(UMythicAbilitySystemComponent &System,
        const FGameplayEffectSpec &Spec) const {
    const auto Delivery = StatusDelivery.FindRef(FObjectKey(Spec.Def.Get()));
    if ((Delivery != EStatusDelivery::TimedPulse && Delivery != EStatusDelivery::TimedTags)
        || !Spec.DynamicGrantedTags.IsEmpty() || !Spec.GetDynamicAssetTags().IsEmpty()) return {};
    return FMythicVitalSchedule::ForStatus(System, true);
}

bool UMythicStatusRegistry::ObservesApplication(const UAbilitySystemComponent &Target, const UAbilitySystemComponent *Source) {
    return Target.OnGameplayEffectAppliedDelegateToSelf.IsBound() || Target.OnPeriodicGameplayEffectExecuteDelegateOnSelf.IsBound()
        || (Source && (Source->OnGameplayEffectAppliedDelegateToTarget.IsBound()
            || Source->OnPeriodicGameplayEffectExecuteDelegateOnTarget.IsBound()));
}

namespace {
TOptional<FTimespan> StatusLifetime(FGameplayEffectSpec &Spec) {
    float Base = 0.f;
    if (!Spec.AttemptCalculateDurationFromDef(Base)
        && !Spec.Def->DurationMagnitude.AttemptCalculateMagnitude(Spec, Base)) return {};
    if (!FMath::IsFinite(Base) || Base <= 0.f) return {};
    Spec.SetDuration(Base, false);
    const float Duration = Spec.CalculateModifiedDuration();
    if (!FMath::IsFinite(Duration) || Duration <= 0.f || Duration >= FTimespan::MaxValue().GetTotalSeconds()) return {};
    Spec.SetDuration(Duration, true);
    return FTimespan::FromSeconds(Duration);
}
}

bool UMythicStatusRegistry::ApplyStatusEffect(UAbilitySystemComponent *TargetASC, const UMythicStatusEffectDefinition *Definition, AActor *Instigator,
                                               AActor *Causer, float DurationOverride, const FGameplayEffectContextHandle &SourceContext,
                                               const UMythicGameplayAbility *Ability, const MythicCombat::FHitRollKey &RollKey,
                                               float ExposureLevel, const MythicMassCombat::FAttack *MassSource) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_StatusApplication);
    if (!TargetASC || !TargetASC->IsOwnerActorAuthoritative() || !Definition) {
        return false;
    }
    if (!Definition->EffectToApply) return false;

    const bool bExposure = Definition->bWorldExposure;
    if (bExposure && (Instigator || !Causer || !FMath::IsFinite(ExposureLevel) || ExposureLevel <= 0.f
        || !FMath::IsFinite(DurationOverride) || DurationOverride <= 0.f)) return false;
    // Physical hazards may own their own stack. An exposure always belongs to the world, even when a corpse caused it.
    const auto *Parent = FMythicGameplayEffectContext::ExtractEffectContext(SourceContext);
    if (!MassSource && Parent) MassSource = Parent->MassSource;
    const auto &Key = Parent ? Parent->EventRolls() : RollKey;
    AActor *StatusSourceActor = bExposure ? nullptr : (Instigator ? Instigator : Causer);
    if (MassSource) {
        auto *Target = TargetASC->GetAvatarActor();
        if (StatusSourceActor || bExposure || !Target || !Key.IsValid()
            || !FMythicHarmScope::Allows(SourceContext, Target->GetWorld(), MassSource->Id, MythicCombat::FIncidents::Identify(*Target))) return false;
    } else {
        const bool bAllowed = Ability ? FMythicHarmScope::Admit(*Ability, StatusSourceActor, TargetASC->GetAvatarActor())
            : FMythicHarmScope::Allows(SourceContext, StatusSourceActor, TargetASC->GetAvatarActor());
        if (!bAllowed) return false;
    }
    auto *TargetWorld = TargetASC->GetWorld();
    if (StatusSourceActor && (!StatusSourceActor->HasAuthority() || StatusSourceActor->GetWorld() != TargetWorld)) return false;
    auto *SourceASC = MassSource ? nullptr : ResolveStatusEffectSourceASC(StatusSourceActor, TargetASC);
    AActor *ContextInstigator = StatusSourceActor;
    if (!StatusSourceActor && !MassSource) {
        ContextInstigator = SourceASC ? SourceASC->GetOwnerActor() : nullptr;
        if (!ContextInstigator && TargetWorld) ContextInstigator = TargetWorld->GetGameState();
        if (!ContextInstigator) return false;
    }
    AActor *ContextCauser = Causer ? Causer : Instigator;

    FGameplayEffectContextHandle Context = SourceASC ? SourceASC->MakeEffectContext()
        : FGameplayEffectContextHandle(UAbilitySystemGlobals::Get().AllocGameplayEffectContext());
    auto *Mythic = FMythicGameplayEffectContext::ExtractEffectContext(Context);
    if (!Mythic) {
        return false;
    }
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
    Mythic->SetInstigatorAbilitySystemComponentForStacking(SourceASC);
    Context.AddSourceObject(Definition);

    const FGameplayEffectSpecHandle Spec = SourceASC
        ? SourceASC->MakeOutgoingSpec(Definition->EffectToApply, bExposure ? ExposureLevel : 1.f, Context)
        : FGameplayEffectSpecHandle(new FGameplayEffectSpec(Definition->EffectToApply.GetDefaultObject(), Context, 1.f));
    if (!Spec.IsValid()) return false;
    if (MassSource) Spec.Data->CapturedSourceTags.GetActorTags() = MassSource->Tags;

    const UGameplayEffect *EffectCDO = Spec.Data->Def.Get();
    float Period = 0.f;
    if (!PrepareStatusPeriod(*Spec.Data, *TargetASC, Period)) return false;
    if (EffectCDO->GetStackingType() == EGameplayEffectStackingType::AggregateBySource
        && EffectCDO->bFactorInStackCount) {
        UE_LOG(Myth, Error,
               TEXT("StatusRegistry: %s aggregates rolled damage itself, but %s also factors StackCount. "
                    "Disable bFactorInStackCount to prevent double multiplication."),
               *Definition->GetName(), *EffectCDO->GetName());
        return false;
    }
    auto *StatusTarget = Cast<UMythicAbilitySystemComponent>(TargetASC);
    TSharedPtr<FMythicVitalSchedule> Native;
    FGameplayEffectSpecHandle Active;
    if (StatusTarget && !bExposure && TargetWorld && TargetWorld->GetGameInstance()) {
        const auto *Registry = TargetWorld->GetGameInstance()->GetSubsystem<UMythicStatusRegistry>();
        if (Registry) Native = Registry->StatusClock(*StatusTarget, *Spec.Data);
        if (Native) {
            const auto *Body = StatusTarget->GetAvatarActor();
            Native->Drain();
            if (!IsValid(StatusTarget) || !IsValid(Body) || StatusTarget->GetAvatarActor() != Body
                || (SourceASC && !IsValid(SourceASC))) return false;
            Active = Native->FindStack(*StatusTarget, *Spec.Data);
            if (!Active.IsValid() && ObservesApplication(*StatusTarget, SourceASC)) Native.Reset();
        }
    }
    const auto *ExistingStack = Active.IsValid() ? nullptr : FindActiveStatusStack(*TargetASC, Definition, *EffectCDO, *Mythic);
    if (ExistingStack) Native.Reset();
    const auto PreviousHandle = ExistingStack ? ExistingStack->Handle : FActiveGameplayEffectHandle{};
    const auto *PreviousSpec = ExistingStack ? &ExistingStack->Spec : Active.Data.Get();
    const bool bRefreshedExposureLevel = bExposure && PreviousSpec && EffectCDO->GetStackLimitCount() > 0
        && PreviousSpec->GetStackCount() >= EffectCDO->GetStackLimitCount() && PreviousSpec->GetLevel() != ExposureLevel;
    if (MassSource) {
        const auto &Tags = TargetASC->GetOwnedGameplayTags();
        const auto Read = [&](const FGameplayAttribute &Key) { return MassSource->Read(Key, Tags); };
        const FMythicStrikeStats Stats{MassSource->Tags, Read};
        if (!ComposeMagnitudes(*Spec.Data, PreviousSpec, SourceContext, DurationOverride, nullptr, &Stats)) return false;
    } else if (!ComposeMagnitudes(*Spec.Data, PreviousSpec, SourceContext, DurationOverride, Instigator)) return false;

    // Validate the complete payload before consuming another status or reserving a control trigger.
    Spec.Data->CaptureAttributeDataFromTarget(TargetASC);
    if (!EffectCDO->CanApply(TargetASC->GetActiveGameplayEffects(),*Spec.Data.Get())) return false;
    TOptional<FTimespan> Lifetime;
    if (Native) {
        for (const auto &Query : StatusTarget->GameplayEffectApplicationQueries) {
            if (!Query.Execute(StatusTarget->GetActiveGameplayEffects(), *Spec.Data)) return false;
        }
        Lifetime = StatusLifetime(*Spec.Data);
        if (!Lifetime) return false;
    }
    FActiveGameplayEffectHandle Replaced;
    double NextPulse = Period;
    // GAS cannot merge a stack without a source component. Replace just this source's group.
    if (!SourceASC && ExistingStack && EffectCDO->GetStackingType() == EGameplayEffectStackingType::AggregateBySource) {
        using namespace UE::MassAbilities;
        Replaced = PreviousHandle;
        const auto Policy = MythicEffectTranslation::LifetimeOf(*EffectCDO);
        int32 Stacks;
        const auto Result = Policy.Stack(PreviousSpec->GetStackCount(), 1, Stacks);
        if (Result != EApplyResult::Accepted) {
            if (Result == EApplyResult::Cleared) TargetASC->RemoveActiveGameplayEffect(Replaced);
            return false;
        }
        FMythicStatusSpill Phase;
        auto &World = *TargetASC->GetWorld();
        if (!StatusTarget || !StatusTarget->CaptureStatusPhase(Replaced, UMythicClockSubsystem::Now(World), Phase)) return false;
        if (!Policy.bResetPeriod) NextPulse = Phase.FirstPulse;
        Spec.Data->SetStackCount(Stacks);
        if (Policy.Reapply == EReapply::Keep || Policy.Reapply == EReapply::Extend) {
            float Remaining = Phase.Remaining > 0. ? static_cast<float>(Phase.Remaining)
                : ExistingStack->GetTimeRemaining(World.GetTimeSeconds());
            if (Policy.Reapply == EReapply::Extend) Remaining += Spec.Data->GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_DURATION);
            if (Remaining <= 0.f) return false;
            Spec.Data->SetDuration(Remaining, true);
        }
    }
    TOptional<TGuardValue<bool>> Applying;
    if (StatusTarget) Applying.Emplace(StatusTarget->bApplyingCondition, true);
    UMythicAttributeSet_Defense *Defense = nullptr;
    TOptional<FMythicCcTrackState> PreviousControl;
    if (Definition->bHardCrowdControl) {
        Defense = const_cast<UMythicAttributeSet_Defense *>(TargetASC->GetSet<UMythicAttributeSet_Defense>());
        if (!Defense) return false;
        if (const auto* Previous=Defense->CcHardTrackStates.Find(Definition->StatusType)) PreviousControl=*Previous;
        if (!Defense->TryAdmitHardCrowdControl(Definition->StatusType,Instigator,Causer)) return false;
    }
    const auto *SelectedReaction = Definition->SelectReaction(TargetASC->GetOwnedGameplayTags());
    auto *Recipient = TargetASC->GetAvatarActor();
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
                FGameplayEventData Event;
                Event.EventTag = Tag;
                Event.Instigator = Instigator;
                Event.Target = Recipient;
                Event.EventMagnitude = Magnitude;
                Event.OptionalObject = Definition;
                Event.ContextHandle = Context;
                Event.InstigatorTags.AddTag(Definition->StatusType);
                TargetASC->HandleGameplayEvent(Tag, &Event);
            }
            if (World && Cue.IsValid()) UMythicFXChannelSubsystem::SendBurst(*World, Cue, Position, Id, Mythic->StatusSource);
        });
    };
    if (SelectedReaction && SelectedReaction->bSuppressStatusApplication) {
        NotifyTarget();
        return true;
    }
    const auto Store = [&] {
        if (Native) {
            TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_StorePlayerStatus);
            return Native->ApplyStatus(*StatusTarget, Spec, Lifetime.GetValue(), FTimespan::FromSeconds(Period));
        }
        if (StatusTarget && PreviousHandle.IsValid()) StatusTarget->OnStatusGroupWillRefresh.Broadcast(PreviousHandle);
        const auto Handle = !SourceASC || SourceASC == TargetASC
            ? TargetASC->ApplyGameplayEffectSpecToSelf(*Spec.Data)
            : SourceASC->ApplyGameplayEffectSpecToTarget(*Spec.Data, TargetASC);
        if (!Handle.IsValid()) return false;
        // A severity refresh can change the value without changing the number of stacks.
        if (bRefreshedExposureLevel) TargetASC->UpdateActiveGameplayEffectSetByCallerMagnitudes(Handle, {});
        if (Replaced.IsValid() && Replaced != Handle) TargetASC->RemoveActiveGameplayEffect(Replaced);
        if (StatusTarget) StatusTarget->TrackStatusPulse(Handle, Period, NextPulse);
        return true;
    };
    if (!Store()) {
        if (Defense) {
            if (PreviousControl) Defense->CcHardTrackStates.Add(Definition->StatusType, PreviousControl.GetValue());
            else Defense->CcHardTrackStates.Remove(Definition->StatusType);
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
                                                         const FGameplayEffectContextHandle &SourceContext, const UMythicGameplayAbility *Ability, const MythicCombat::FHitRollKey &RollKey) {
    if (!Target || !Target->HasAuthority()) {
        return false;
    }

    UAbilitySystemComponent *TargetASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Target);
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
    return ApplyStatusEffect(TargetASC, Definition, Instigator, Instigator, DurationOverride, SourceContext, Ability, RollKey);
}
