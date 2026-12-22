#include "MythicCamaraderieComponent.h"

#include "MythicCamaraderieCore.h"

#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "GAS/Effects/MythicVitalSchedule.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "GameplayEffect.h"
#include "Mythic.h"
#include "Net/UnrealNetwork.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicValuesSettings.h"
#include "World/Clock/MythicClockSubsystem.h"

UMythicCamaraderieComponent::UMythicCamaraderieComponent() {
    PrimaryComponentTick.bCanEverTick = false;
    SetIsReplicatedByDefault(true);
}

void UMythicCamaraderieComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(UMythicCamaraderieComponent, CurrentStacks, COND_OwnerOnly);
}

void UMythicCamaraderieComponent::BeginPlay() {
    Super::BeginPlay();
    const auto &Settings = UMythicValuesSettings::Get();
    if (!GetOwner() || !GetOwner()->HasAuthority() || !Settings.bCamaraderieEnabled) return;
    Effect = Settings.CamaraderieEffect.LoadSynchronous();
    if (!Effect) return;
    SampleCadenceHandle = UMythicClockSubsystem::RegisterWorldCadence(
        GetWorld(), GetDefault<UMythicClockSettings>()->PlayerFeedbackCadenceId, TOptional<uint32>(GetTypeHash(GetOwner())),
        FSimpleDelegate::CreateUObject(this, &UMythicCamaraderieComponent::Sample));
}

void UMythicCamaraderieComponent::EndPlay(const EEndPlayReason::Type EndPlayReason) {
    UMythicClockSubsystem::CancelHandle(GetWorld(), SampleCadenceHandle);
    FMythicVitalSchedule::Drop(GetWorld(), Held);
    Super::EndPlay(EndPlayReason);
}

void UMythicCamaraderieComponent::Sample() {
    const auto *Player = GetOwner<AMythicPlayerState>();
    const auto *Pawn = Player ? Player->GetPawn() : nullptr;
    auto *System = Player ? Cast<UMythicAbilitySystemComponent>(Player->GetMythicAbilitySystemComponent()) : nullptr;
    const auto *Game = GetWorld()->GetGameState();
    if (!Pawn || !System || !Game) return;

    TArray<FVector, TInlineAllocator<8>> Allies;
    for (const APlayerState *Other : Game->PlayerArray) {
        const APawn *Ally = Other && Other != Player ? Other->GetPawn() : nullptr;
        if (Ally) Allies.Add(Ally->GetActorLocation());
    }
    const auto &Settings = UMythicValuesSettings::Get();
    const int32 Near = MythicCamaraderie::CountAlliesInRadius(Pawn->GetActorLocation(), Allies,
        FMath::Square(static_cast<double>(Settings.CamaraderieRadius)), Settings.MaxAllyStacks);
    if (Near == SampledAllies) return;
    SampledAllies = Near;

    FMythicVitalSchedule::Drop(GetWorld(), Held);
    if (Near > 0) {
        const float Bonus = MythicCamaraderie::EffectiveBonus(Near, Settings.PerAllyBonus);
        auto Offer = FMythicHeldEffect::Bind(*Effect.GetDefaultObject(), 1.f,
            [&](FGameplayTag Tag) { return Tag == GAS_SETBYCALLER_GENERIC ? &Bonus : nullptr; }, true);
        const auto Clock = Offer ? FMythicVitalSchedule::ForPlayer(*System) : nullptr;
        if (Clock) {
            Offer->Context = System->MakeEffectContext();
            Offer->Context.AddSourceObject(GetOwner());
            Held = Clock->Hold(*System, *Offer);
        } else if (!Offer) {
            UE_LOG(Myth, Warning, TEXT("Camaraderie Effect %s cannot be held by a player. Run Validate Assets on the effect's settings."),
                *Effect->GetName());
        }
    }
    const int32 Active = Held.IsValid() ? Near : 0;
    if (CurrentStacks == Active) return;
    CurrentStacks = Active;
    OnCamaraderieChanged.Broadcast(CurrentStacks);
}

void UMythicCamaraderieComponent::OnRep_Stacks() { OnCamaraderieChanged.Broadcast(CurrentStacks); }
