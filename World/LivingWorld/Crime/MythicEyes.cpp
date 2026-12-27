#include "World/LivingWorld/Crime/MythicEyes.h"

#include "GameFramework/Pawn.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicNpcAgent.h"
#include "MassCommonFragments.h"
#include "MassEntityView.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/Switches/MythicMovingPartSubsystem.h"

TOptional<FMythicEyes> FMythicEyes::Of(const UMythicLivingWorldSubsystem& Living, const FMassEntityView& Npc, const FMythicEntityId& Id, double Now) {
    const auto* Identity = Npc.GetFragmentDataPtr<FMythicIdentityFragment>();
    const auto* Fight = Npc.GetFragmentDataPtr<FMythicNpcFightFragment>();
    if (!Identity || !Fight || Fight->Awareness <= 0.f || Identity->GetEntityId() != Id) return {};
    const auto* Job = Living.GetRoleCatalog().FindAssignment(Identity->GetAssignment());
    const auto* Kind = Job ? nullptr : Living.FindKind(Identity->GetKindTag());
    if (!Job && !Kind) return {};
    if (!(Job ? Job->Traits : Kind->Traits).HasTag(TAG_NPC_WITNESS) || !Living.CanRespond(Npc, Id, Now)) return {};
    const auto& Pose = Npc.GetFragmentData<FTransformFragment>().GetTransform();
    return FMythicEyes{Npc.GetFragmentData<FMythicCombatCapsuleFragment>().EyesAt(Pose.GetLocation()),
        Pose.GetRotation().GetForwardVector().GetSafeNormal2D(),
        Job ? FMath::Cos(FMath::DegreesToRadians(Job->PeripheralVisionAngleDegrees)) : -1., Fight->Awareness};
}

TOptional<FVector> FMythicEyes::FindFace(const UWorld& World, const FMythicEntityId& Id) {
    if (Id.GetDomain() == EMythicEntityDomain::PlayerCharacter) {
        const auto* Players = World.GetSubsystem<UMythicPlayerRegistrySubsystem>();
        const auto* Body = Players ? Players->GetPawnForEntity(Id) : nullptr;
        return Body && !Body->IsHidden() ? Body->GetPawnViewLocation() : TOptional<FVector>();
    }
    const auto Row = MythicCurrency::ResolveNpc(World, Id);
    const auto* Shape = Row.IsSet() ? Row.GetFragmentDataPtr<FMythicCombatCapsuleFragment>() : nullptr;
    const auto* Pose = Shape ? Row.GetFragmentDataPtr<FTransformFragment>() : nullptr;
    return Pose ? Shape->EyesAt(Pose->GetTransform().GetLocation()) : TOptional<FVector>();
}

bool FMythicEyes::See(const UWorld& World, const FVector& Point, const FCollisionQueryParams& Query, bool bAllAround) const {
    const auto Offset = Point - Eye;
    if (Offset.SizeSquared() > FMath::Square(Reach)) return false;
    if (!bAllAround && FVector::DotProduct(Facing, Offset) < Cosine * Offset.Size2D()) return false;
    return !UMythicMovingPartSubsystem::BlocksSight(World, Eye, Point, ECC_Visibility, Query);
}
