#include "World/EnvironmentController/MythicEnvironmentHazardComponent.h"

#include "World/Clock/MythicClockSubsystem.h"
#include "World/EnvironmentController/MythicWeatherViewSubsystem.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemInterface.h"
#include "GAS/Effects/MythicVitalSchedule.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicEffectProjection.h"
#include "GameplayEffect.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Mythic.h"
#include "Player/MythicPlayerController.h"

#if WITH_EDITOR
#include "Misc/DataValidation.h"
#endif

UMythicEnvironmentHazardComponent::UMythicEnvironmentHazardComponent() {
    PrimaryComponentTick.bCanEverTick = false;
}

void UMythicEnvironmentHazardComponent::BeginPlay() {
    Super::BeginPlay();

    UWorld *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client || !GetOwner() || !GetOwner()->HasAuthority()) {
        return;
    }

    if (UMythicClockSubsystem *Clock = World->GetSubsystem<UMythicClockSubsystem>()) {
        Clock->OnDayPhaseChanged.AddUObject(this, &ThisClass::HandleDaytimeChanged);
        Clock->OnSeasonChanged.AddUObject(this, &ThisClass::HandleSeasonChanged);
    }
    if (UMythicWeatherViewSubsystem *Simulation = UWorld::GetSubsystem<UMythicWeatherViewSubsystem>(GetWorld())) {
        LivingWorld = Simulation;
        Simulation->OnWeatherChanged.AddUObject(this, &ThisClass::ReevaluateAll);
    }
    ReevaluateAll();
}

void UMythicEnvironmentHazardComponent::EndPlay(const EEndPlayReason::Type EndPlayReason) {
    if (UMythicClockSubsystem *Clock = GetWorld() ? GetWorld()->GetSubsystem<UMythicClockSubsystem>() : nullptr) {
        Clock->OnDayPhaseChanged.RemoveAll(this);
        Clock->OnSeasonChanged.RemoveAll(this);
    }
    if (UMythicWeatherViewSubsystem *Simulation = LivingWorld.Get()) {
        Simulation->OnWeatherChanged.RemoveAll(this);
    }
    LivingWorld.Reset();

    // Removing an effect can change a suppression tag and reapply the hazard during teardown.
    UnbindSuppressionTags();
    DropHazards();
    NotifiedConditions.Empty();

    Super::EndPlay(EndPlayReason);
}

void UMythicEnvironmentHazardComponent::DropHazards() {
    for (auto &Pair : ActiveHazards) FMythicVitalSchedule::Drop(GetWorld(), Pair.Value);
    ActiveHazards.Reset();
}

void UMythicEnvironmentHazardComponent::HandleDaytimeChanged(EDayTime, EDayTime) { ReevaluateAll(); }
void UMythicEnvironmentHazardComponent::HandleSeasonChanged(ESeason, ESeason) { ReevaluateAll(); }

void UMythicEnvironmentHazardComponent::ReevaluateAll() {
    if (Conditions.IsEmpty() || !GetOwner() || !GetOwner()->HasAuthority()) {
        return;
    }
    if (bReevaluating) {
        bReevaluatePending = true;
        return;
    }
    bReevaluating = true;
    int32 PassGuard = 0;
    do {
        bReevaluatePending = false;
        ReevaluateAllOnce();
    } while (bReevaluatePending && ++PassGuard < 8);
    bReevaluating = false;
}

void UMythicEnvironmentHazardComponent::ReevaluateAllOnce() {
    auto *ASC = ResolvePlayerASC();
    const UMythicClockSubsystem *Clock = GetWorld() ? GetWorld()->GetSubsystem<UMythicClockSubsystem>() : nullptr;
    const auto Effects = ASC ? FMythicVitalSchedule::ForPlayer(*ASC) : nullptr;
    if (!Effects || !Clock) {
        return;
    }

    if (SuppressionBoundASC.Get() != ASC) DropHazards();
    RebindSuppressionTags(ASC);

    FGameplayTagContainer OwnedTags;
    ASC->GetOwnedGameplayTags(OwnedTags);
    const UMythicWeatherViewSubsystem *Simulation = LivingWorld.Get();
    const FGameplayTag LiveWeather = Simulation ? Simulation->GetWeather().Tag : FGameplayTag();
    const EDayTime DayPhase = Clock->GetDayPhase();
    const ESeason Season = Clock->GetSeason();

    for (int32 i = 0; i < Conditions.Num(); ++i) {
        const FEnvironmentHazardCondition &Condition = Conditions[i];
        const bool bNowActive = EvaluateCondition(Condition, OwnedTags, LiveWeather, DayPhase, Season);
        const bool bWasActive = ActiveHazards.Contains(i);

        if (bNowActive && !bWasActive) {
            if (Condition.HazardEffect) {
                auto Offer = FMythicHeldEffect::Bind(*Condition.HazardEffect.GetDefaultObject(), Condition.EffectLevel,
                    [](FGameplayTag) -> const float * { return nullptr; }, true);
                UE::MassAbilities::FEffectHandle Handle;
                if (Offer) {
                    Offer->Context = ASC->MakeEffectContext();
                    Offer->Context.AddSourceObject(GetOwner());
                    Handle = Effects->Hold(*ASC, *Offer);
                } else {
                    UE_LOG(Myth, Warning, TEXT("%s, hazard %d: a player cannot hold %s at level %g. Validate the Blueprint for the cause."),
                        *GetPathName(), i, *Condition.HazardEffect->GetName(), Condition.EffectLevel);
                }
                ActiveHazards.Add(i, Handle);
            }
        }
        else if (!bNowActive && bWasActive) {
            UE::MassAbilities::FEffectHandle Handle;
            ActiveHazards.RemoveAndCopyValue(i, Handle);
            FMythicVitalSchedule::Drop(GetWorld(), Handle);
        }

        const bool bNotified = NotifiedConditions.Contains(i);
        if (bNowActive && !bNotified) {
            NotifiedConditions.Add(i);
            NotifyHazard(Condition,true);
        }
        else if (!bNowActive && bNotified) {
            NotifiedConditions.Remove(i);
            NotifyHazard(Condition,false);
        }
    }
}

void UMythicEnvironmentHazardComponent::NotifyHazard(const FEnvironmentHazardCondition &Condition, bool bOnset) const {
    if (Condition.DisplayName.IsEmpty()) {
        return;
    }
    if (AMythicPlayerController *PC = Cast<AMythicPlayerController>(GetOwner())) {
        PC->ClientNotifyEnvironmentHazard(Condition.DisplayName, bOnset);
    }
}

bool UMythicEnvironmentHazardComponent::EvaluateCondition(const FEnvironmentHazardCondition &Condition,
                                                          const FGameplayTagContainer &PlayerOwnedTags,
                                                          FGameplayTag LiveWeather, EDayTime LiveDayTime, ESeason LiveSeason) {
    if (Condition.WeatherTags.Num() > 0) {
        bool bMatch = false;
        for (const FGameplayTag &Tag : Condition.WeatherTags) {
            if (FMythicWeatherState::MatchesWeather(LiveWeather, Tag)) {
                bMatch = true;
                break;
            }
        }
        if (!bMatch) {
            return false;
        }
    }

    if (Condition.Seasons.Num() > 0 && !Condition.Seasons.Contains(TEnumAsByte<ESeason>(LiveSeason))) {
        return false;
    }

    if (Condition.DayTimes.Num() > 0 && !Condition.DayTimes.Contains(TEnumAsByte<EDayTime>(LiveDayTime))) {
        return false;
    }

    if (Condition.SuppressionTags.Num() > 0 && IsHazardSuppressed(PlayerOwnedTags, Condition.SuppressionTags)) {
        return false;
    }

    return true;
}

bool UMythicEnvironmentHazardComponent::IsHazardSuppressed(const FGameplayTagContainer &PlayerOwnedTags,
                                                          const TArray<FGameplayTag> &SuppressionTags) {
    for (const FGameplayTag &Tag : SuppressionTags) {
        if (Tag.IsValid() && PlayerOwnedTags.HasTag(Tag)) {
            return true;
        }
    }
    return false;
}

void UMythicEnvironmentHazardComponent::OnSuppressionTagChanged(const FGameplayTag, int32) {
    ReevaluateAll();
}

void UMythicEnvironmentHazardComponent::RebindSuppressionTags(UAbilitySystemComponent *ASC) {
    if (SuppressionBoundASC.Get() == ASC) {
        return;
    }
    UnbindSuppressionTags();

    if (!ASC) {
        return;
    }
    for (const FEnvironmentHazardCondition &Condition : Conditions) {
        for (const FGameplayTag &Tag : Condition.SuppressionTags) {
            if (Tag.IsValid() && !BoundSuppressionTags.Contains(Tag)) {
                ASC->RegisterGameplayTagEvent(Tag, EGameplayTagEventType::NewOrRemoved)
                   .AddUObject(this, &UMythicEnvironmentHazardComponent::OnSuppressionTagChanged);
                BoundSuppressionTags.Add(Tag);
            }
        }
    }
    SuppressionBoundASC = ASC;
}

void UMythicEnvironmentHazardComponent::UnbindSuppressionTags() {
    if (UAbilitySystemComponent *ASC = SuppressionBoundASC.Get()) {
        for (const FGameplayTag &Tag : BoundSuppressionTags) {
            ASC->RegisterGameplayTagEvent(Tag, EGameplayTagEventType::NewOrRemoved).RemoveAll(this);
        }
    }
    BoundSuppressionTags.Reset();
    SuppressionBoundASC.Reset();
}

UMythicAbilitySystemComponent *UMythicEnvironmentHazardComponent::ResolvePlayerASC() const {
    const auto *Player = Cast<IAbilitySystemInterface>(GetOwner());
    return Player ? Cast<UMythicAbilitySystemComponent>(Player->GetAbilitySystemComponent()) : nullptr;
}

#if WITH_EDITOR
EDataValidationResult UMythicEnvironmentHazardComponent::IsDataValid(FDataValidationContext &Context) const {
    auto Result = CombineDataValidationResults(Super::IsDataValid(Context), EDataValidationResult::Valid);
    for (int32 I = 0; I < Conditions.Num(); ++I) {
        const auto *Effect = Conditions[I].HazardEffect.GetDefaultObject();
        if (!Effect) continue;
        auto Problem = MythicEffectTranslation::UnsupportedHold(*Effect, true);
        if (Problem.IsEmpty() && !FMythicHeldEffect::Bind(*Effect, Conditions[I].EffectLevel,
                [](FGameplayTag) -> const float * { return nullptr; }, true)) {
            Problem = NSLOCTEXT("MythicHazard", "Amount", "Use Scalable Float magnitudes that have a value at a positive Effect Level. A hazard has no amount to pass in.");
        }
        if (Problem.IsEmpty()) continue;
        Context.AddError(FText::Format(NSLOCTEXT("MythicHazard", "Problem", "Hazard {0} ({1}): {2}"), I,
            FText::FromString(Effect->GetClass()->GetName()), Problem));
        Result = EDataValidationResult::Invalid;
    }
    return Result;
}
#endif
