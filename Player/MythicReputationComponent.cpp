#include "Player/MythicReputationComponent.h"

#include "Net/Core/PushModel/PushModel.h"
#include "Net/UnrealNetwork.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Relations/MythicReputation.h"

UMythicReputationComponent::UMythicReputationComponent() {
    PrimaryComponentTick.bCanEverTick = false;
    SetIsReplicatedByDefault(true);
}

void UMythicReputationComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    FDoRepLifetimeParams Owner;
    Owner.bIsPushBased = true;
    Owner.Condition = COND_OwnerOnly;
    DOREPLIFETIME_WITH_PARAMS_FAST(UMythicReputationComponent, Rows, Owner);
}

const FMythicReputationRow* UMythicReputationComponent::Find(FMythicFactionId Faction) const {
    return Rows.FindByPredicate([Faction](const auto& Row) { return Row.Faction == Faction; });
}

float UMythicReputationComponent::GetStanding(FMythicFactionId Faction) const {
    const auto* Row = Find(Faction);
    return Row ? Row->Standing : 0.f;
}

const FMythicStandingWord& UMythicReputationComponent::GetWord(FMythicFactionId Faction) const {
    return UMythicRelationsAndLawSettings::Get().GetWord(GetStanding(Faction));
}

void UMythicReputationComponent::Mirror(TConstArrayView<FMythicReputationRow> Record) {
    Rows = Record;
    MARK_PROPERTY_DIRTY_FROM_NAME(UMythicReputationComponent, Rows, this);
    OnChanged.Broadcast();
}

void UMythicReputationComponent::Refresh() {
    const auto* Player = Cast<AMythicPlayerState>(GetOwner());
    const auto* Living = GetWorld() ? GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
    const auto* Record = Living ? Living->GetReputation() : nullptr;
    if (Player && Record) Mirror(Record->Read(Player->GetPersistentEntityId()));
}

void UMythicReputationComponent::OnRep_Rows() {
    OnChanged.Broadcast();
}
