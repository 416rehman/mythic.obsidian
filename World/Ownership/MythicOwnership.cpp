
#include "World/Ownership/MythicOwnership.h"

#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Events/ActionEventTypes.h"
#include "World/LivingWorld/Morality/MoralSignature.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "Player/MythicPlayerState.h"
#include "GameFramework/Pawn.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "Engine/World.h"
#include "Net/UnrealNetwork.h"


namespace MythicTheftCrime {
bool ShouldSubmitTheft(const FMythicOwnership &Ownership, const FGameplayTag &ThiefFactionTag, bool bEnabled) {
    if (!bEnabled) {
        return false;
    }
    if (!Ownership.IsOwned()) {
        return false;
    }
    if (ThiefFactionTag.IsValid() && Ownership.OwnerFactionTag.IsValid() && ThiefFactionTag == Ownership.OwnerFactionTag) {
        return false;
    }
    return true;
}

bool IsTheft(const FMythicOwnership &Ownership) {
    return ShouldSubmitTheft(Ownership, FGameplayTag(), GetDefault<UMythicRelationsAndLawSettings>()->bOwnershipCrimeEnabled);
}

bool TrySubmitTheft(UWorld &World, const FMythicEntityId &Thief, const FMythicOwnership &Ownership, const FVector &Place,
                    const FMythicEntityId &OwnedId, AActor *OwnedActor) {
    auto *Actions = World.GetNetMode() == NM_Client ? nullptr : World.GetSubsystem<UMythicActionEventSubsystem>();
    const auto *Living = Actions ? World.GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
    const auto *Factions = Living ? Living->GetFactionDatabase() : nullptr;
    if (!Factions || !Thief.IsValid()) return false;
    auto *Body = MythicCurrency::ResolveActorForEntity(&World, Thief);
    FMythicFactionData Side;
    const auto Faction = Body ? MythicCurrency::ResolveActorFaction(Body, Factions) : MythicCurrency::ResolveNpcFaction(World, Thief);
    if (Faction.IsValid()) Factions->GetFaction(Faction, Side);
    if (!ShouldSubmitTheft(Ownership, Side.FactionTag, GetDefault<UMythicRelationsAndLawSettings>()->bOwnershipCrimeEnabled)) return false;

    FMythicActionEvent Theft;
    Theft.Perpetrator = Body;
    Theft.PerpetratorId = Thief;
    Theft.Victim = OwnedActor;
    Theft.SubjectEntityId = OwnedId;
    Theft.IncidentLocation = Place;
    if (Ownership.OwnerFactionTag.IsValid()) Theft.VictimFactionOverride = Factions->FindFactionId(Ownership.OwnerFactionTag);
    Theft.ActionTag = TAG_LIVINGWORLD_ACTION_THEFT_STEAL;
    Theft.CategoryFlags = EMythicEventCategory::Crime;
    const auto *Pawn = Cast<APawn>(Body);
    const auto *Player = Pawn ? Pawn->GetPlayerState<AMythicPlayerState>() : nullptr;
    if (Player) Theft.PerpPlayerKey = Player->GetCanonicalPlayerKey();
    Actions->SubmitAction(Theft);
    return true;
}
}


UMythicOwnershipComponent::UMythicOwnershipComponent() {
    PrimaryComponentTick.bCanEverTick = false;
    SetIsReplicatedByDefault(true);
}

bool UMythicOwnershipComponent::TrySubmitTheft(AActor *Instigator) {
    // An object's origin rests on the ground, where the terrain hides it from every witness.
    const FBox Body = GetOwner()->GetComponentsBoundingBox();
    const FVector Place = Body.IsValid ? Body.GetCenter() : GetOwner()->GetActorLocation();
    return MythicTheftCrime::TrySubmitTheft(*GetWorld(), MythicCurrency::ResolveEntityId(Instigator), Ownership, Place, {}, GetOwner());
}

void UMythicOwnershipComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UMythicOwnershipComponent, Ownership);
}
