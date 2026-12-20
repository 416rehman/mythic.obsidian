#include "GAS/Combat/MythicStrikeTarget.h"

#include "AI/NPCs/MythicNpcHusk.h"
#include "GameFramework/Character.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassEntitySubsystem.h"
#include "Settings/MythicCombatSettings.h"
#include "World/Entity/MythicEntityPresentationComponent.h"

FMythicStrikeTarget::FMythicStrikeTarget(const FMythicEntityInstanceHandle& Player) : Presentation(Player) {
    if (Player.IsValid()) Id = Player.Component->GetAuthorityEntityId();
}

AActor* FMythicStrikeTarget::GetActor() const {
    return Presentation.IsValid() && Presentation.Component->GetAuthorityEntityId() == Id ? Presentation.Component->GetOwner() : nullptr;
}

bool FMythicStrikeTarget::Resolve(const UWorld& World, FMythicCombatCapsule& Out) const {
    if (!Id.IsValid()) return false;
    if (!Entity.IsSet()) {
        const auto* Actor = GetActor();
        const auto* Life = Actor ? UMythicLifeComponent::FindHealthComponent(Actor) : nullptr;
        if (!Life || Life->IsDead() || Actor->GetWorld() != &World || !Actor->GetActorEnableCollision()) return false;
        Out = FMythicCombatCapsule::ResolveForActor(*Actor);
        return Out.IsValid();
    }
    const auto* Mass = World.GetSubsystem<UMassEntitySubsystem>();
    if (!Mass) return false;
    const auto& Manager = Mass->GetEntityManager();
    if (!Manager.IsEntityActive(Entity) || Manager.DoesEntityHaveElement<FMythicDeadTag>(Entity)) return false;
    const auto* Record = Manager.GetFragmentDataPtr<FMythicIdentityFragment>(Entity);
    if (!Record || Record->GetEntityId() != Id) return false;
    Out = FMythicCombatCapsule::ResolveForMassEntity(Manager, Entity, GetDefault<UMythicCombatSettings>()->CombatQuery);
    return Out.IsValid();
}

bool FMythicStrikeTarget::WeaponContact(const UWorld &World, const FMythicWeaponHitSample &Shape,
        FMythicCombatQueryFilter Filter, FMythicCombatQueryHit &Out) const {
    const auto *Actor = GetActor();
    if (!Entity.IsSet() && !Actor) return false;
    Filter.bFilterByHarm = true;
    Filter.bIncludeMassEntities = Entity.IsSet() || !Actor->IsA<ACharacter>();
    TArray<FMythicCombatQueryHit> Hits, Resources;
    FMythicCombatQueryResolver::QueryWeaponHitSample(World, Shape, Filter, Hits, Resources);
    const auto *Found = Hits.FindByPredicate([&](const auto &Candidate) {
        return Entity.IsSet() ? Candidate.MassEntity == Entity && Candidate.EntityId == Id : Candidate.Actor.Get() == Actor;
    });
    if (!Found) return false;
    Out = *Found;
    return true;
}

bool FMythicStrikeTarget::NaturalContact(const FTransform& Frame, const FMythicCombatCapsule& Target, float Reach, FMythicCombatQueryHit& Hit) {
    const FVector Start = Frame.GetLocation();
    const FVector Direction = (Target.Center - Start).GetSafeNormal2D();
    return FVector::DotProduct(Frame.GetRotation().GetForwardVector(), Direction)
            > GetDefault<UMythicCombatSettings>()->NpcStrikeMinFacingDot
        && FMythicCombatCapsule::IntersectSphere(Start, Reach, Target, Hit.ImpactPoint, Hit.ImpactNormal, Hit.Distance);
}

bool FMythicStrikeTarget::Matches(const AActor* Victim) const {
    if (!Entity.IsSet()) return Victim && GetActor() == Victim;
    const auto* Body = Cast<AMythicNpcHusk>(Victim);
    return Body && Body->GetMassSource() == Entity && Body->GetEntityId() == Id && !Body->Health().IsDead();
}
