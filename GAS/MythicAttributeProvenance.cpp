#include "GAS/MythicAttributeProvenance.h"

#include "GAS/MythicCombatComponent.h"
#include "CollisionQueryParams.h"
#include "Engine/World.h"
#include "EngineDefines.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameplayEffect.h"
#include "GAS/AttributeSets/MythicAttributeSet.h"
#include "GAS/Combat/MythicCombatStats.h"
#include "GAS/Effects/MythicVitalSchedule.h"
#include "GAS/MythicStatComponent.h"
#include "HAL/IConsoleManager.h"
#include "UI/ViewModels/MythicStatDisplay.h"

namespace {

// One pass over the active effects serves every attribute read in the same frame.
struct FMythicProvenanceEffectIndex {
    TSharedPtr<const FMythicCombatStats> Stats;
    TMap<UE::MassAbilities::FEffectHandle, FMythicPlayerEffect> Held;
};

FMythicProvenanceEffectIndex BuildProvenanceEffectIndex(const UMythicCombatComponent &AbilitySystem) {
    FMythicProvenanceEffectIndex Index;
    Index.Stats = AbilitySystem.GetStats();
    if (const auto Clock = FMythicVitalSchedule::ForStatus(AbilitySystem)) {
        Clock->VisitEffects(AbilitySystem, [&](const FMythicPlayerEffect &Effect) { Index.Held.Add(Effect.Handle, Effect); });
    }
    return Index;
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

// The first Override replaces every other modifier.
void SettleProvenanceOverrides(TArray<FMythicAttributeTerm> &Terms) {
    auto *Winner = Terms.FindByPredicate([](const auto &Term) { return Term.Op == EGameplayModOp::Override; });
    if (Winner) Winner->bOverrideWinner = true;
    for (auto &Term : Terms) Term.bCounts = !Winner || &Term == Winner;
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

void ReadProvenanceAttribute(UMythicCombatComponent &AbilitySystem, const FMythicProvenanceEffectIndex &Index,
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
    SettleProvenanceOverrides(Out.Terms);
    if (!Out.Terms.IsEmpty()) UMythicAttributeSet::ReadCombatStat(AbilitySystem, Attribute, {}, {}, Out.Evaluated);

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

void LogBreakdown(const UMythicCombatComponent &AbilitySystem, const FMythicAttributeBreakdown &Breakdown) {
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
    UMythicCombatComponent *AbilitySystem = UMythicCombatComponent::Find(Subject);
    if (!AbilitySystem) {
        UE_LOG(LogTemp, Warning, TEXT("Mythic.Stats.Breakdown: '%s' resolves to %s, which has no combat component"),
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

bool UMythicCombatComponent::ReadAttribute(const FGameplayAttribute &Attribute,
                                                  FMythicAttributeBreakdown &OutBreakdown) {
    const auto *Set = FindSet(Attribute.GetAttributeSetClass());
    if (!Set) {
        OutBreakdown = FMythicAttributeBreakdown();
        return false;
    }
    ReadProvenanceAttribute(*this, BuildProvenanceEffectIndex(*this), *Set, Attribute, OutBreakdown);
    return true;
}

void UMythicCombatComponent::ReadModifiedAttributes(TArray<FMythicAttributeBreakdown> &OutBreakdowns) {
    OutBreakdowns.Reset();
    const FMythicProvenanceEffectIndex Index = BuildProvenanceEffectIndex(*this);
    TArray<FGameplayAttribute> Attributes;
    for (const auto &Set : Sets) {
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
    UMythicCombatComponent *AbilitySystem = UMythicCombatComponent::Find(Actor);
    return AbilitySystem && AbilitySystem->ReadAttribute(Attribute, OutBreakdown);
}
