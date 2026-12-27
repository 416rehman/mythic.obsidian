#include "World/LivingWorld/Senses/MythicEyes.h"

#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicTagComponent.h"
#include "GameFramework/Character.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicNpcAgent.h"
#include "MassCommonFragments.h"
#include "MassEntityView.h"
#include "MassMovementFragments.h"
#include "Settings/MythicDecisionSettings.h"
#include "Stats/MythicTags_Stats.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/Sites/MythicWorldSites.h"
#include "World/Switches/MythicMovingPartSubsystem.h"
#include "World/Switches/MythicSwitchComponent.h"

TOptional<FMythicViewpoint> FMythicEyes::Of(const UMythicLivingWorldSubsystem& Living, const FMassEntityView& Npc, const FMythicEntityId& Id,
    double Now, const FMythicAir& Air) {
    const auto* Identity = Npc.GetFragmentDataPtr<FMythicIdentityFragment>();
    const auto* Fight = Npc.GetFragmentDataPtr<FMythicNpcFightFragment>();
    if (!Identity || !Fight || Fight->Awareness <= 0.f || Identity->GetEntityId() != Id || !Living.CanRespond(Npc, Id, Now)) return {};
    const auto* Job = Living.GetRoleCatalog().FindAssignment(Identity->GetAssignment());
    const auto* Kind = Job ? nullptr : Living.FindKind(Identity->GetKindTag());
    if (!Job && !Kind) return {};
    const auto& Pose = Npc.GetFragmentData<FTransformFragment>().GetTransform();
    FMythicViewpoint View;
    View.Eye = Npc.GetFragmentData<FMythicCombatCapsuleFragment>().EyesAt(Pose.GetLocation());
    View.Facing = Pose.GetRotation().GetForwardVector().GetSafeNormal2D();
    const auto* Agent = Npc.GetFragmentDataPtr<FMythicNpcAgentFragment>();
    // Whoever runs away keeps looking over their shoulder.
    View.Cosine = Agent && Agent->bEscaping ? -1. : Job ? Job->GetViewCosine() : Kind->Body.GetViewCosine();
    View.Sight = Fight->Awareness;
    View.Senses = Job ? &Job->Senses : &Kind->Body.Senses;
    View.Clarity = View.Senses->ReadClarity(Air.Light, Air.Haze);
    return View;
}

bool FMythicEyes::IsWitness(const UMythicLivingWorldSubsystem& Living, const FMythicIdentityFragment& Identity) {
    const auto* Job = Living.GetRoleCatalog().FindAssignment(Identity.GetAssignment());
    const auto* Kind = Job ? nullptr : Living.FindKind(Identity.GetKindTag());
    return Job ? Job->Traits.HasTag(TAG_NPC_WITNESS) : Kind && Kind->Traits.HasTag(TAG_NPC_WITNESS);
}

TOptional<FVector> FMythicEyes::FindFace(const UWorld& World, const FMythicEntityId& Id) {
    if (Id.GetDomain() == EMythicEntityDomain::PlayerCharacter) {
        const auto* Body = Cast<APawn>(MythicCurrency::ResolveActorForEntity(&World, Id));
        return Body && !Body->IsHidden() ? Body->GetPawnViewLocation() : TOptional<FVector>();
    }
    const auto Row = MythicCurrency::ResolveNpc(World, Id);
    const auto* Shape = Row.IsSet() ? Row.GetFragmentDataPtr<FMythicCombatCapsuleFragment>() : nullptr;
    const auto* Pose = Shape ? Row.GetFragmentDataPtr<FTransformFragment>() : nullptr;
    return Pose ? Shape->EyesAt(Pose->GetTransform().GetLocation()) : TOptional<FVector>();
}

FVector FMythicEyes::FindSurface(const UMythicLivingWorldSubsystem& Living, const FMythicEntityId& Id, const FVector& Eye, const FVector& Place) {
    const auto* Site = Living.GetSites()->Find(Id);
    const auto* Settings = Site ? Cast<UMythicSwitchComponent>(Site->Settings.Get()) : nullptr;
    const auto* Parts = Settings ? Living.GetWorld()->GetSubsystem<UMythicMovingPartSubsystem>() : nullptr;
    return Parts ? Parts->FindSurface(Settings->FindKey(Id.GetAuthorityGuid()), Eye, Place) : Place;
}

FMythicPresence FMythicEyes::FindPresence(const UWorld& World, const FMythicEntityId& Id, const FMythicAir& Air) {
    FMythicPresence Presence;
    const auto Face = FindFace(World, Id);
    if (!Face) return Presence;
    bool bBurns = false;
    const auto Row = MythicCurrency::ResolveNpc(World, Id);
    if (const auto* Body = Row.IsSet() ? Row.GetFragmentDataPtr<FMythicConditionFragment>() : nullptr) {
        const auto* Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
        bBurns = Living->ReadBodyVitals(Row.GetEntity(), *Body, UMythicClockSubsystem::Now(World)).bShowsFire;
        const auto* Velocity = Row.GetFragmentDataPtr<FMassVelocityFragment>();
        Presence.Move(Velocity ? Velocity->Value.Size2D() : 0.f, false, Body->Values.Concealment, Body->Values.Noise);
    } else if (const auto* Pawn = Cast<ACharacter>(MythicCurrency::ResolveActorForEntity(&World, Id))) {
        const auto* System = UMythicCombatComponent::Find(Pawn);
        bBurns = System && UMythicTagComponent::Read(System).HasAny(UMythicDecisionSettings::Get().FireSignals);
        Presence.Move(Pawn->GetVelocity().Size2D(), Pawn->bIsCrouched, System ? System->GetStat(STAT_CONCEALMENT) : 0.f,
            System ? System->GetStat(STAT_NOISE) : 0.f);
    }
    Presence.ReadLight(Air, *Face, bBurns);
    return Presence;
}

TArray<FString> FMythicEyes::Explain(const UMythicLivingWorldSubsystem& Living, const FMassEntityView& Npc, const FMythicEntityId& Id, double Now) {
    const auto& World = *Living.GetWorld();
    const auto Air = FMythicAir::Read(World);
    const auto View = Of(Living, Npc, Id, Now, Air);
    if (!View) return {TEXT("Sees and hears nothing, because it sleeps, is down or has no sight")};
    TArray<FString> Lines;
    Lines.Add(FString::Printf(TEXT("Sees %.0f m by day and %.0f m here, hears x%.2f. Daylight %.2f, haze %.2f, noises carry x%.2f"),
        View->Sight / 100., View->Sight * View->Clarity / 100., View->Senses->Hearing, Air.Light, Air.Haze, Air.Quiet));
    FMythicCombatQueryFilter Filter;
    Filter.SourceEntityId = Id;
    TArray<FMythicCombatQueryHit> Nearby;
    FMythicCombatQueryResolver::QuerySphere(World, View->Eye, View->Sight, Filter, Nearby);
    const FMythicCombatSight Sight(World);
    for (const auto& Hit : Nearby) {
        const auto Face = Hit.EntityId.IsValid() ? FindFace(World, Hit.EntityId) : TOptional<FVector>();
        if (!Face) continue;
        const auto Other = FindPresence(World, Hit.EntityId, Air);
        const auto Check = FMythicSightCheck::Make(*View, *Face, Other, Air);
        const bool bClear = Sight.Allows(View->Eye, *Face, Hit.Actor.IsValid() ? Hit.Actor->GetUniqueID() : 0);
        const bool bHeard = Check.Distance <= Other.Steps * Air.Quiet * View->Senses->Hearing * (bClear ? 1.f : FMythicSensesConfig::Get().WallShare);
        const auto What = Check.Judge();
        const TCHAR* Verdict = !bClear ? TEXT("Behind something") : What == EMythicSight::Seen ? TEXT("Seen")
            : What == EMythicSight::Glimpsed ? TEXT("Half seen") : Check.bInView ? TEXT("Not seen") : TEXT("Out of view");
        Lines.Add(FString::Printf(TEXT("%s%s: %s at %.1f m. Seen up to %.1f m: light x%.2f, stealth x%.2f, smoke x%.2f. Steps carry %.1f m"),
            Verdict, bHeard ? TEXT(", heard") : TEXT(""), *Hit.EntityId.ToDebugString(), Check.Distance / 100., Check.GetReach() / 100.,
            Check.Clarity, Check.Presence, Check.Smoke, Other.Steps / 100.));
    }
    return Lines;
}
