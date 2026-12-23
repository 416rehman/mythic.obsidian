#include "GAS/MythicAttributeProvenance.h"

#include "AbilitySystemGlobals.h"
#include "CollisionQueryParams.h"
#include "Engine/World.h"
#include "EngineDefines.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameplayEffect.h"
#include "GameplayEffectAggregator.h"
#include "GameplayEffectAttributeCaptureDefinition.h"
#include "GAS/AttributeSets/MythicAttributeSet.h"
#include "GAS/Combat/MythicCombatStats.h"
#include "GAS/Effects/MythicVitalSchedule.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicStatComponent.h"
#include "HAL/IConsoleManager.h"
#include "UI/ViewModels/MythicStatDisplay.h"

namespace {

// One pass over the active effects serves every attribute read in the same frame.
struct FMythicProvenanceEffectIndex {
    TMap<FActiveGameplayEffectHandle, const FActiveGameplayEffect *> ByHandle;
    TArray<const FActiveGameplayEffect *> Inhibited;
    TSet<FGameplayAttribute> Aggregated;
    TSharedPtr<const FMythicCombatStats> Stats;
    TMap<UE::MassAbilities::FEffectHandle, FMythicPlayerEffect> Held;
    float WorldTime = 0.0f;
};

FMythicProvenanceEffectIndex BuildProvenanceEffectIndex(const UAbilitySystemComponent &AbilitySystem) {
    FMythicProvenanceEffectIndex Index;
    const UWorld *World = AbilitySystem.GetWorld();
    Index.WorldTime = World ? World->GetTimeSeconds() : 0.0f;
    for (const FActiveGameplayEffect &Effect : &AbilitySystem.GetActiveGameplayEffects()) {
        Index.ByHandle.Add(Effect.Handle, &Effect);
        const UGameplayEffect *Definition = Effect.Spec.Def;
        // Periodic modifiers execute into the base; only the others live in the aggregator.
        if (!Definition || Effect.Spec.GetPeriod() > UGameplayEffect::NO_PERIOD) {
            continue;
        }
        if (Effect.bIsInhibited) {
            Index.Inhibited.Add(&Effect);
            continue;
        }
        for (const FGameplayModifierInfo &Modifier : Definition->Modifiers) {
            Index.Aggregated.Add(Modifier.Attribute);
        }
    }
    Index.Stats = UMythicAbilitySystemComponent::PlayerStats(AbilitySystem);
    if (const auto Clock = FMythicVitalSchedule::ForStatus(AbilitySystem)) {
        Clock->VisitEffects(AbilitySystem, [&](const FMythicPlayerEffect &Effect) { Index.Held.Add(Effect.Handle, Effect); });
    }
    return Index;
}

void ReadProvenanceEffect(const FActiveGameplayEffect &Effect, const float WorldTime, FMythicAttributeTerm &Term) {
    Term.Handle = Effect.Handle;
    Term.Definition = Effect.Spec.Def;
    Term.StackCount = Effect.Spec.GetStackCount();
    Term.Level = Effect.Spec.GetLevel();
    Term.TimeRemaining = MythicAttributeProvenance::ReadTimeRemaining(Effect, WorldTime);
    Term.Context = Effect.Spec.GetContext();
}

void ReadProvenanceModifier(const FActiveGameplayEffect &Effect, const int32 ModifierIndex, FMythicAttributeTerm &Term) {
    Term.ModifierIndex = ModifierIndex;
    if (Effect.Spec.Modifiers.IsValidIndex(ModifierIndex)) {
        Term.PerStackMagnitude = Effect.Spec.Modifiers[ModifierIndex].GetEvaluatedMagnitude();
    }
}

int32 FindProvenanceModifierIndex(const UGameplayEffect &Definition, const FAggregatorMod &Mod) {
    // The aggregator keeps a pointer to the modifier's own SourceTags, so the address names the modifier exactly.
    for (int32 Index = 0; Index < Definition.Modifiers.Num(); ++Index) {
        if (Mod.SourceTagReqs == &Definition.Modifiers[Index].SourceTags) {
            return Index;
        }
    }
    return INDEX_NONE;
}

void AppendProvenanceHeldTerms(const FMythicProvenanceEffectIndex &Index, const FGameplayAttribute &Attribute,
                               TArray<FMythicAttributeTerm> &OutTerms) {
    if (!Index.Stats) return;
    for (const auto &Row : Index.Stats->GetDerived()) {
        if (!Row.Amount || Row.Effect->Modifiers[Row.Modifier].Attribute != Attribute) continue;
        FMythicAttributeTerm &Term = OutTerms.AddDefaulted_GetRef();
        Term.Op = EGameplayModOp::Type(Row.Op);
        Term.Magnitude = Term.PerStackMagnitude = *Row.Amount;
        Term.StackCount = 1;
        Term.bQualified = true;
        Term.Definition = Row.Effect;
        Term.ModifierIndex = Row.Modifier;
        Term.Level = 1.0f;
    }
    UE::MassAbilities::FEffectHandle Previous;
    int32 ModifierIndex = 0;
    for (const auto &Mod : Index.Stats->GetModifiers()) {
        ModifierIndex = Mod.Effect == Previous ? ModifierIndex + 1 : 0;
        Previous = Mod.Effect;
        if (Mod.Attribute != Attribute) continue;
        FMythicAttributeTerm &Term = OutTerms.AddDefaulted_GetRef();
        Term.Op = EGameplayModOp::Type(Mod.Op);
        Term.Magnitude = Mod.Magnitude;
        Term.bQualified = true;
        Term.ModifierIndex = ModifierIndex;
        if (const auto *Effect = Index.Held.Find(Mod.Effect)) {
            Term.Definition = Effect->Definition;
            Term.StackCount = Effect->Stacks;
            Term.Level = Effect->Level;
            Term.TimeRemaining = static_cast<float>(Effect->Remaining);
            Term.Context = Effect->Context;
            Effect->Definition->Modifiers[ModifierIndex].ModifierMagnitude.GetStaticMagnitudeIfPossible(Effect->Level, Term.PerStackMagnitude);
        }
    }
}

// The first qualified Override in a channel returns before any other modifier.
void SettleProvenanceOverrides(TArrayView<FMythicAttributeTerm> Terms) {
    TMap<uint8, const FMythicAttributeTerm *> Winners;
    for (auto &Term : Terms) {
        if (Term.bQualified && Term.Op == EGameplayModOp::Override && !Winners.Contains(Term.Channel)) {
            Winners.Add(Term.Channel, &Term);
            Term.bOverrideWinner = true;
        }
    }
    for (auto &Term : Terms) Term.bCounts = Term.bQualified && (Term.bOverrideWinner || !Winners.Contains(Term.Channel));
}

void AppendProvenanceChannelTerms(const FMythicProvenanceEffectIndex &Index, const EGameplayModEvaluationChannel Channel,
                                  const TArray<FAggregatorMod> *ModsByOp, TArray<FMythicAttributeTerm> &OutTerms) {
    for (int32 OpIndex = 0; OpIndex < EGameplayModOp::Max; ++OpIndex) {
        for (const FAggregatorMod &Mod : ModsByOp[OpIndex]) {
            FMythicAttributeTerm &Term = OutTerms.AddDefaulted_GetRef();
            Term.Op = static_cast<EGameplayModOp::Type>(OpIndex);
            Term.Channel = static_cast<uint8>(Channel);
            Term.Magnitude = Mod.EvaluatedMagnitude;
            Term.bQualified = Mod.Qualifies();
            Term.bPredicted = Mod.IsPredicted;
            Term.Handle = Mod.ActiveHandle;
            const FActiveGameplayEffect *Effect = Index.ByHandle.FindRef(Mod.ActiveHandle);
            if (Effect && Effect->Spec.Def) {
                ReadProvenanceEffect(*Effect, Index.WorldTime, Term);
                ReadProvenanceModifier(*Effect, FindProvenanceModifierIndex(*Effect->Spec.Def, Mod), Term);
            }
        }
    }
}

void AppendProvenanceInhibitedTerms(const FMythicProvenanceEffectIndex &Index, const FGameplayAttribute &Attribute,
                                    TArray<FMythicAttributeTerm> &OutTerms) {
    for (const FActiveGameplayEffect *Effect : Index.Inhibited) {
        const UGameplayEffect *Definition = Effect->Spec.Def;
        for (int32 ModifierIndex = 0; ModifierIndex < Effect->Spec.Modifiers.Num(); ++ModifierIndex) {
            if (!Definition->Modifiers.IsValidIndex(ModifierIndex)
                || Definition->Modifiers[ModifierIndex].Attribute != Attribute) {
                continue;
            }
            const FGameplayModifierInfo &Modifier = Definition->Modifiers[ModifierIndex];
            FMythicAttributeTerm &Term = OutTerms.AddDefaulted_GetRef();
            Term.Op = Modifier.ModifierOp;
            Term.Channel = static_cast<uint8>(Modifier.EvaluationChannelSettings.GetEvaluationChannel());
            Term.Magnitude = Effect->Spec.GetModifierMagnitude(ModifierIndex);
            Term.bInhibited = true;
            Term.bPredicted = Effect->PredictionKey.WasLocallyGenerated();
            ReadProvenanceEffect(*Effect, Index.WorldTime, Term);
            ReadProvenanceModifier(*Effect, ModifierIndex, Term);
        }
    }
}

EMythicAttributeBaseOrigin ReadProvenanceBaseOrigin(const UMythicAttributeSet &Set, const FGameplayAttribute &Attribute,
                                                    const float Base) {
    if (Set.IsStateAttribute(Attribute)) {
        return EMythicAttributeBaseOrigin::State;
    }
    const UMythicAttributeSet *Defaults = GetDefault<UMythicAttributeSet>(Set.GetClass());
    return Defaults && Attribute.GetNumericValue(Defaults) == Base
        ? EMythicAttributeBaseOrigin::SetDefault
        : EMythicAttributeBaseOrigin::Unexplained;
}

void ReadProvenanceAttribute(UMythicAbilitySystemComponent &AbilitySystem, const FMythicProvenanceEffectIndex &Index,
                             const UMythicAttributeSet &Set, const FGameplayAttribute &Attribute,
                             FMythicAttributeBreakdown &Out) {
    Out = FMythicAttributeBreakdown();
    Out.Attribute = Attribute;
    // A client's own effects can hold an older base than the one the server sent.
    const FGameplayAttributeData *Data = Attribute.GetGameplayAttributeData(&Set);
    Out.Base = Data ? Data->GetBaseValue() : Attribute.GetNumericValue(&Set);
    Out.BaseOrigin = ReadProvenanceBaseOrigin(Set, Attribute, Out.Base);
    const auto *Record = Index.Stats ? Index.Stats->FindBase(Attribute) : nullptr;
    if (Record && Out.BaseOrigin == EMythicAttributeBaseOrigin::Unexplained) {
        Out.BaseOrigin = EMythicAttributeBaseOrigin::Character;
        Out.Start = Record->Start;
        Out.BeforeGear = Record->BeforeGear;
    }
    Out.Evaluated = Out.Base;

    AppendProvenanceHeldTerms(Index, Attribute, Out.Terms);
    const bool bHeld = !Out.Terms.IsEmpty();
    // Capturing creates an aggregator when none exists, so an attribute no active effect modifies stays base only.
    if (Index.Aggregated.Contains(Attribute)) {
        FGameplayEffectAttributeCaptureSpec Capture(FGameplayEffectAttributeCaptureDefinition(
            Attribute, EGameplayEffectAttributeCaptureSource::Target, false));
        AbilitySystem.CaptureAttributeForGameplayEffect(Capture);

        // The parameters FActiveGameplayEffectsContainer::OnAttributeAggregatorDirty evaluates the live value with.
        FAggregatorEvaluateParameters Parameters;
        Parameters.IncludePredictiveMods = AbilitySystem.IsNetSimulating();
        TMap<EGameplayModEvaluationChannel, const TArray<FAggregatorMod> *> ModsByChannel;
        if (Capture.AttemptGatherAttributeMods(Parameters, ModsByChannel)) {
            Capture.AttemptCalculateAttributeMagnitudeWithBase(Parameters, Out.Base, Out.Evaluated);
            ModsByChannel.KeySort(TLess<EGameplayModEvaluationChannel>());
            for (const TPair<EGameplayModEvaluationChannel, const TArray<FAggregatorMod> *> &Channel : ModsByChannel) {
                AppendProvenanceChannelTerms(Index, Channel.Key, Channel.Value, Out.Terms);
            }
        }
    }
    SettleProvenanceOverrides(Out.Terms);
    if (bHeld) UMythicAttributeSet::ReadCombatStat(AbilitySystem, Attribute, {}, {}, Out.Evaluated);
    AppendProvenanceInhibitedTerms(Index, Attribute, Out.Terms);

    // The server does not send the changes it holds on Mass, so a client cannot add them up. It shows the number it received.
    Out.Stored = AbilitySystem.IsOwnerActorAuthoritative()
        ? Set.ClampCurrentValue(Attribute, Out.Evaluated, &Out.ClampReason) : Attribute.GetNumericValue(&Set);
}

bool IsProvenanceModified(const FMythicAttributeBreakdown &Breakdown) {
    return !Breakdown.Terms.IsEmpty()
        || Breakdown.Stored != Breakdown.Evaluated
        || Breakdown.BaseOrigin == EMythicAttributeBaseOrigin::Unexplained
        || Breakdown.BaseOrigin == EMythicAttributeBaseOrigin::Character;
}

AActor *FindBreakdownSubject(UWorld &World, const FString &Who) {
    APlayerController *Controller = World.GetFirstPlayerController();
    APawn *Pawn = Controller ? Controller->GetPawn() : nullptr;
    if (Who.Equals(TEXT("self"), ESearchCase::IgnoreCase)) {
        return Pawn;
    }
    if (Who.Equals(TEXT("target"), ESearchCase::IgnoreCase)) {
        if (!Controller) {
            return nullptr;
        }
        FVector Origin;
        FRotator Rotation;
        Controller->GetPlayerViewPoint(Origin, Rotation);
        FHitResult Hit;
        const FCollisionQueryParams Query(SCENE_QUERY_STAT(MythicStatsBreakdown), true, Pawn);
        return World.LineTraceSingleByChannel(Hit, Origin, Origin + Rotation.Vector() * HALF_WORLD_MAX,
                                              ECC_Visibility, Query)
            ? Hit.GetActor()
            : nullptr;
    }
    for (TActorIterator<AActor> It(&World); It; ++It) {
        if (It->GetName().Equals(Who, ESearchCase::IgnoreCase)
            || It->GetActorNameOrLabel().Equals(Who, ESearchCase::IgnoreCase)) {
            return *It;
        }
    }
    return nullptr;
}

void LogBreakdown(const UAbilitySystemComponent &AbilitySystem, const FMythicAttributeBreakdown &Breakdown) {
    TArray<FString> Lines;
    MythicStatDisplay::AppendBreakdownLines(Breakdown, UMythicStatComponent::Read(&AbilitySystem, Breakdown.Attribute), Lines);
    for (const FString &Line : Lines) {
        UE_LOG(LogTemp, Log, TEXT("%s"), *Line);
    }
}

void MythicStatsBreakdown(const TArray<FString> &Args, UWorld *World) {
    if (!World) {
        UE_LOG(LogTemp, Warning, TEXT("Mythic.Stats.Breakdown: no world"));
        return;
    }
    const FString Who = Args.Num() > 0 ? Args[0] : FString(TEXT("self"));
    AActor *Subject = FindBreakdownSubject(*World, Who);
    UMythicAbilitySystemComponent *AbilitySystem = Cast<UMythicAbilitySystemComponent>(
        UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Subject));
    if (!AbilitySystem) {
        UE_LOG(LogTemp, Warning, TEXT("Mythic.Stats.Breakdown: '%s' resolves to %s, which has no Mythic ability system"),
               *Who, *GetNameSafe(Subject));
        return;
    }

    if (Args.Num() > 1) {
        TArray<FGameplayAttribute> Attributes;
        AbilitySystem->GetAllAttributes(Attributes);
        const FGameplayAttribute *Attribute = Attributes.FindByPredicate([&Args](const FGameplayAttribute &Candidate) {
            return Candidate.GetName().Equals(Args[1], ESearchCase::IgnoreCase);
        });
        FMythicAttributeBreakdown Breakdown;
        if (!Attribute || !AbilitySystem->ReadAttribute(*Attribute, Breakdown)) {
            UE_LOG(LogTemp, Warning, TEXT("Mythic.Stats.Breakdown: %s has no attribute '%s'"),
                   *GetNameSafe(Subject), *Args[1]);
            return;
        }
        LogBreakdown(*AbilitySystem, Breakdown);
        return;
    }

    TArray<FMythicAttributeBreakdown> Modified;
    AbilitySystem->ReadModifiedAttributes(Modified);
    UE_LOG(LogTemp, Log, TEXT("Mythic.Stats.Breakdown: %s, %d modified attributes"), *GetNameSafe(Subject),
           Modified.Num());
    for (const FMythicAttributeBreakdown &Breakdown : Modified) {
        LogBreakdown(*AbilitySystem, Breakdown);
    }
}

FAutoConsoleCommandWithWorldAndArgs GMythicStatsBreakdownCmd(
    TEXT("Mythic.Stats.Breakdown"),
    TEXT("Mythic.Stats.Breakdown <self|target|ActorName> [Attribute]: log how each modified attribute, or the one "
         "named, reaches its live value from its base, every active modifier and the attribute set's clamp."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&MythicStatsBreakdown));

} // namespace

float MythicAttributeProvenance::ReadTimeRemaining(const FActiveGameplayEffect &Effect, const float WorldTime) {
    if (Effect.GetDuration() == FGameplayEffectConstants::INFINITE_DURATION) return -1.f;
    const auto *ASC = Cast<UMythicAbilitySystemComponent>(Effect.Handle.GetOwningAbilitySystemComponent());
    return FMath::Max(0.f, ASC ? ASC->ReadStatusRemaining(Effect, WorldTime) : Effect.GetTimeRemaining(WorldTime));
}

bool UMythicAbilitySystemComponent::ReadAttribute(const FGameplayAttribute &Attribute,
                                                  FMythicAttributeBreakdown &OutBreakdown) {
    const UMythicAttributeSet *Set = Attribute.IsValid()
        ? Cast<UMythicAttributeSet>(GetAttributeSet(Attribute.GetAttributeSetClass()))
        : nullptr;
    if (!Set) {
        OutBreakdown = FMythicAttributeBreakdown();
        return false;
    }
    ReadProvenanceAttribute(*this, BuildProvenanceEffectIndex(*this), *Set, Attribute, OutBreakdown);
    return true;
}

void UMythicAbilitySystemComponent::ReadModifiedAttributes(TArray<FMythicAttributeBreakdown> &OutBreakdowns) {
    OutBreakdowns.Reset();
    const FMythicProvenanceEffectIndex Index = BuildProvenanceEffectIndex(*this);
    TArray<FGameplayAttribute> Attributes;
    for (const UAttributeSet *Spawned : GetSpawnedAttributes()) {
        const UMythicAttributeSet *Set = Cast<UMythicAttributeSet>(Spawned);
        if (!Set) {
            continue;
        }
        Attributes.Reset();
        Set->GetAttributes(Attributes);
        for (const FGameplayAttribute &Attribute : Attributes) {
            FMythicAttributeBreakdown Breakdown;
            ReadProvenanceAttribute(*this, Index, *Set, Attribute, Breakdown);
            if (IsProvenanceModified(Breakdown)) {
                OutBreakdowns.Add(MoveTemp(Breakdown));
            }
        }
    }
}

bool UMythicAttributeReadLibrary::ReadAttribute(AActor *Actor, FGameplayAttribute Attribute,
                                                FMythicAttributeBreakdown &OutBreakdown) {
    OutBreakdown = FMythicAttributeBreakdown();
    UMythicAbilitySystemComponent *AbilitySystem = Cast<UMythicAbilitySystemComponent>(
        UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Actor));
    return AbilitySystem && AbilitySystem->ReadAttribute(Attribute, OutBreakdown);
}
