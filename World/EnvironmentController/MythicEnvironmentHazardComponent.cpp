#include "World/EnvironmentController/MythicEnvironmentHazardComponent.h"

#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemInterface.h"
#include "GameplayEffect.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Player/MythicPlayerController.h"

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
    const UGameInstance *GI = World->GetGameInstance();
    if (UMythicLivingWorldSubsystem *Simulation = GI ? GI->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr) {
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
    if (UMythicLivingWorldSubsystem *Simulation = LivingWorld.Get()) {
        Simulation->OnWeatherChanged.RemoveAll(this);
    }
    LivingWorld.Reset();

    // Removing an effect can change a suppression tag and reapply the hazard during teardown.
    UnbindSuppressionTags();
    if (UAbilitySystemComponent *ASC = HandlesOwnerASC.Get()) {
        for (const TPair<int32, FActiveGameplayEffectHandle> &Pair : ActiveHazardHandles) {
            ASC->RemoveActiveGameplayEffect(Pair.Value);
        }
    }
    ActiveHazardHandles.Empty();
    HandlesOwnerASC.Reset();
    NotifiedConditions.Empty();

    Super::EndPlay(EndPlayReason);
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
    UAbilitySystemComponent *ASC = ResolvePlayerASC();
    const UMythicClockSubsystem *Clock = GetWorld() ? GetWorld()->GetSubsystem<UMythicClockSubsystem>() : nullptr;
    if (!ASC || !Clock) {
        return;
    }

    if (HandlesOwnerASC.Get() != ASC) {
        ActiveHazardHandles.Empty();
        HandlesOwnerASC = ASC;
    }

    RebindSuppressionTags(ASC);

    FGameplayTagContainer OwnedTags;
    ASC->GetOwnedGameplayTags(OwnedTags);
    const UMythicLivingWorldSubsystem *Simulation = LivingWorld.Get();
    const FGameplayTag LiveWeather = Simulation ? Simulation->Weather.Tag : FGameplayTag();
    const EDayTime DayPhase = Clock->GetDayPhase();
    const ESeason Season = Clock->GetSeason();

    for (int32 i = 0; i < Conditions.Num(); ++i) {
        const FEnvironmentHazardCondition &Condition = Conditions[i];
        const bool bNowActive = EvaluateCondition(Condition, OwnedTags, LiveWeather, DayPhase, Season);
        const bool bWasActive = ActiveHazardHandles.Contains(i);

        if (bNowActive && !bWasActive) {
            if (Condition.HazardEffect) {
                FGameplayEffectContextHandle Ctx = ASC->MakeEffectContext();
                Ctx.AddSourceObject(GetOwner());
                const FGameplayEffectSpecHandle Spec = ASC->MakeOutgoingSpec(Condition.HazardEffect, Condition.EffectLevel, Ctx);
                if (Spec.IsValid()) {
                    const FActiveGameplayEffectHandle Handle = ASC->ApplyGameplayEffectSpecToSelf(*Spec.Data.Get());
                    ActiveHazardHandles.Add(i, Handle);
                }
            }
        }
        else if (!bNowActive && bWasActive) {
            ASC->RemoveActiveGameplayEffect(ActiveHazardHandles[i]);
            ActiveHazardHandles.Remove(i);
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

UAbilitySystemComponent *UMythicEnvironmentHazardComponent::ResolvePlayerASC() const {
    if (IAbilitySystemInterface *ASI = Cast<IAbilitySystemInterface>(GetOwner())) {
        return ASI->GetAbilitySystemComponent();
    }
    return nullptr;
}
