#include "World/Ownership/MythicOwnership.h"

#include "AI/Party/PartySubsystem.h"
#include "Engine/World.h"
#include "Itemization/Vendor/MythicVendorComponent.h"
#include "Itemization/Vendor/MythicWorldVendors.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Events/ActionEventTypes.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Settlements/SettlementRegistry.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/Props/MythicPlacedProps.h"
#include "World/Sites/MythicSiteComponent.h"
#include "World/Sites/MythicWorldSites.h"

namespace {
FMythicOwner FindShopOwner(const UMythicLivingWorldSubsystem &Living, const FVector &Place) {
    FMythicOwner Owner;
    double Closest = FMath::Square(UMythicRelationsAndLawSettings::Get().Law.ShopReach);
    Living.GetSites()->VisitNear(Place, FMath::Sqrt(Closest), [&](const FMythicEntityId &Id, const FMythicWorldSite &Site) {
        const double Distance = FVector::DistSquared(Place, Site.Anchor);
        if (Distance <= Closest && Cast<UMythicVendorComponent>(Site.Settings.Get())) {
            Closest = Distance;
            Owner.Person = Living.GetVendors()->GetKeeper(Id);
        }
        return true;
    });
    if (Owner.Person.IsValid()) {
        Owner.Faction = MythicCurrency::ResolveNpcFaction(*Living.GetWorld(), Owner.Person);
    }
    return Owner;
}

FMythicFactionId FindSide(const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &User) {
    const auto *Body = MythicCurrency::ResolveActorForEntity(Living.GetWorld(), User);
    return Body ? MythicCurrency::ResolveActorFaction(Body, Living.GetFactionDatabase()) : MythicCurrency::ResolveNpcFaction(*Living.GetWorld(), User);
}
}

FMythicOwner MythicProperty::FindOwner(const UMythicLivingWorldSubsystem &Living, const FMythicOwnership &Ownership, const FVector &Place) {
    switch (Ownership.BelongsTo) {
    case EMythicPropertyOf::Faction:
        return {Living.GetFactionDatabase()->FindFactionId(Ownership.Faction)};
    case EMythicPropertyOf::Town: {
        const auto *Town = Living.GetSettlementRegistry()->GetSettlementAtCell(Living.GetTerritoryGrid()->WorldToCell(Place));
        return Town ? FMythicOwner{Town->GoverningFaction} : FMythicOwner();
    }
    case EMythicPropertyOf::Shop:
        return FindShopOwner(Living, Place);
    default:
        return {};
    }
}

FMythicOwner MythicProperty::FindOwner(const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Site) {
    if (const auto *Placed = Living.GetPlacedProps()->Find(Site)) return {FMythicFactionId(), Placed->Owner};
    const auto *Spot = Living.GetSites()->Find(Site);
    const auto *Settings = Spot ? Spot->Settings.Get() : nullptr;
    return Settings ? FindOwner(Living, Settings->GetOwnership(), Spot->Anchor) : FMythicOwner();
}

bool MythicProperty::IsShared(const UMythicLivingWorldSubsystem &Living, const FMythicOwner &Owner, const FMythicEntityId &User, FMythicFactionId Side) {
    if (Owner.Person.IsValid()) {
        const auto *Parties = Living.GetWorld()->GetSubsystem<UMythicPartySubsystem>();
        return Owner.Person == User || (Parties && Parties->AreTogether(Owner.Person, User));
    }
    return Owner.Faction.IsValid() && Owner.Faction == Side;
}

bool MythicProperty::IsTheft(const UMythicLivingWorldSubsystem &Living, const FMythicOwner &Owner, const FMythicEntityId &User) {
    return UMythicRelationsAndLawSettings::Get().bOwnershipCrimeEnabled && Owner.IsOwned() && !IsShared(Living, Owner, User, FindSide(Living, User));
}

FGameplayTag MythicProperty::FindStolenMark(const UMythicLivingWorldSubsystem &Living, const FMythicOwner &From, const FMythicOwner &To,
                                            const FMythicEntityId &User, const FGameplayTag &Before) {
    const auto &Factions = *Living.GetFactionDatabase();
    const auto Mark = From.Faction.IsValid() && IsTheft(Living, From, User) ? Factions.FindTag(From.Faction) : FGameplayTag();
    if (Mark.IsValid()) return Mark;
    return Factions.FindTag(To.Faction) == Before ? FGameplayTag() : Before;
}

bool MythicProperty::ReportTheft(UWorld &World, const FMythicEntityId &Thief, const FMythicOwner &Owner, const FVector &Place,
                                 const FMythicEntityId &Subject, AActor *Actor, const FGuid &Incident) {
    auto *Actions = World.GetNetMode() == NM_Client ? nullptr : World.GetSubsystem<UMythicActionEventSubsystem>();
    const auto *Living = Actions ? World.GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
    if (!Living || !Living->GetFactionDatabase() || !Thief.IsValid() || !IsTheft(*Living, Owner, Thief)) return false;

    FMythicActionEvent Theft;
    Theft.Perpetrator = MythicCurrency::ResolveActorForEntity(&World, Thief);
    Theft.PerpetratorId = Thief;
    Theft.Victim = Actor;
    Theft.SubjectEntityId = Subject;
    Theft.IncidentLocation = Place;
    Theft.VictimFactionOverride = Owner.Faction;
    Theft.IncidentId = Incident;
    Theft.ActionTag = TAG_LIVINGWORLD_ACTION_THEFT_STEAL;
    Theft.CategoryFlags = EMythicEventCategory::Crime;
    Actions->SubmitAction(Theft);
    return true;
}

bool MythicProperty::ReportTheft(UWorld &World, const FMythicEntityId &Thief, const FMythicEntityId &Site) {
    const auto *Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    const auto *Spot = Living && Living->GetSites() ? Living->GetSites()->Find(Site) : nullptr;
    return Spot && ReportTheft(World, Thief, FindOwner(*Living, Site), Spot->Anchor, Site);
}

UMythicOwnershipComponent::UMythicOwnershipComponent() {
    PrimaryComponentTick.bCanEverTick = false;
}

FVector UMythicOwnershipComponent::FindPlace() const {
    const FBox Body = GetOwner()->GetComponentsBoundingBox();
    return Body.IsValid ? Body.GetCenter() : GetOwner()->GetActorLocation();
}

FMythicOwner UMythicOwnershipComponent::FindOwner() const {
    const auto *Living = GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    return Living && Living->GetFactionDatabase() ? MythicProperty::FindOwner(*Living, Ownership, FindPlace()) : FMythicOwner();
}

bool UMythicOwnershipComponent::TrySubmitTheft(AActor *Instigator) {
    return MythicProperty::ReportTheft(*GetWorld(), MythicCurrency::ResolveEntityId(Instigator), FindOwner(), FindPlace(), {}, GetOwner());
}
