#include "World/LivingWorld/Spawn/MythicSpawnPointComponent.h"

#include "Engine/World.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicTagComponent.h"
#include "GameFramework/Pawn.h"
#include "Replication/MythicMassViewers.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Spawn/DesignerSpawnerRegistry.h"
#include "World/Sites/MythicWorldSites.h"
#include "WorldPartition/ActorInstanceGuids.h"
#if WITH_EDITOR
#include "Misc/DataValidation.h"
#include "World/Props/MythicPropCellTransformer.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicSpawnPointComponent)

UMythicSpawnPointComponent::UMythicSpawnPointComponent() {
    SetMobility(EComponentMobility::Static);
#if WITH_EDITORONLY_DATA
    // Shows an icon in the level that designers can click.
    bVisualizeComponent = true;
#endif
}

void UMythicSpawnPointComponent::BeginPlay() {
    Super::BeginPlay();
    const auto Id = UMythicWorldSites::MakeId(FActorInstanceGuid::GetActorInstanceGuid(*GetOwner()));
    if (auto* Spawners = UMythicDesignerSpawnerRegistry::Find(GetWorld())) Spawners->AddPoint(Id, *this, GetComponentTransform());
}

void UMythicSpawnPointComponent::EndPlay(const EEndPlayReason::Type Reason) {
    const auto Id = UMythicWorldSites::MakeId(FActorInstanceGuid::GetActorInstanceGuid(*GetOwner()));
    if (auto* Spawners = UMythicDesignerSpawnerRegistry::Find(GetWorld())) Spawners->RemovePoint(Id);
    Super::EndPlay(Reason);
}

bool UMythicSpawnPointComponent::AreConditionsMet(const UMythicLivingWorldSubsystem& Living, const FVector& Place) const {
    const auto& World = *Living.GetWorld();
    FMythicDesignerConditionInputs Inputs;
    Inputs.GameHour = World.GetSubsystem<UMythicClockSubsystem>()->GetGameHour();
    if (Conditions.bRequireAnyPlayerInRange || !Conditions.RequiredPlayerTags.IsEmpty()) {
        Inputs.bAnyPlayerSatisfiesTags = HasPlayer(World, Place);
    }
    const auto* Factions = Living.GetFactionDatabase();
    if (Factions && Conditions.FactionState != EMythicDesignerFactionStatePredicate::Any) {
        FMythicFactionData Data;
        if (Factions->FindFactionByTag(Conditions.GatingFactionTag, Data)) {
            Inputs.GatingFactionStatus = Data.Status;
            Inputs.bGatingFactionResolved = true;
        }
    }
    if (Factions && Conditions.Relation != EMythicDesignerRelationPredicate::Ignore) {
        const auto First = Factions->FindFactionId(Conditions.RelationFactionA);
        const auto Second = Factions->FindFactionId(Conditions.RelationFactionB);
        if (First.IsValid() && Second.IsValid()) {
            Inputs.RelationAB = Factions->GetRelationship(First, Second);
            Inputs.bRelationResolved = true;
        }
    }
    return MythicDesignerSpawner::EvaluateConditions(Conditions, Inputs);
}

bool UMythicSpawnPointComponent::HasPlayer(const UWorld& World, const FVector& Place) const {
    for (const auto& Viewer : FMythicMassViewers::Read(World).All()) {
        const auto* Pawn = Viewer.Pawn.Get();
        if (!Pawn || FVector::DistSquared(Viewer.Location, Place) > FMath::Square(Conditions.PlayerRangeCm)) continue;
        const auto* Combat = UMythicCombatComponent::Find(Pawn);
        if (Conditions.RequiredPlayerTags.IsEmpty() || (Combat && UMythicTagComponent::Read(Combat).HasAll(Conditions.RequiredPlayerTags))) return true;
    }
    return false;
}

#if WITH_EDITOR
EDataValidationResult UMythicSpawnPointComponent::IsDataValid(FDataValidationContext& Context) const {
    TArray<FText> Problems;
    // A Blueprint is only the start of a spawn point. Each copy in a level says who stands there.
    if (!IsTemplate() && !Assignment.IsValid() && (!ResidentRole.IsValid() || !Faction.IsValid())) {
        Problems.Add(NSLOCTEXT("MythicSpawnPoint", "Nobody", "Choose an Assignment, or a Resident Role and a Faction, or nobody appears here."));
    }
    if (Conditions.FactionState != EMythicDesignerFactionStatePredicate::Any && !Conditions.GatingFactionTag.IsValid()) {
        Problems.Add(NSLOCTEXT("MythicSpawnPoint", "NoFaction", "Choose the Gating Faction that Faction State asks about, or set Faction State to Any."));
    }
    if (Conditions.Relation != EMythicDesignerRelationPredicate::Ignore
        && (!Conditions.RelationFactionA.IsValid() || !Conditions.RelationFactionB.IsValid())) {
        Problems.Add(NSLOCTEXT("MythicSpawnPoint", "NoRelation", "Choose both factions that Relation asks about, or set Relation to Ignore."));
    }
    const TInlineComponentArray<const UMythicSpawnPointComponent*> Points(GetOwner());
    if (Points.Num() > 1) {
        Problems.Add(NSLOCTEXT("MythicSpawnPoint", "Several", "Keep one spawn point on each actor. Only the first one on this actor works."));
    }
    UMythicPropCellTransformer::FindProblems(*this, Problems);
    for (const auto& Problem : Problems) Context.AddError(Problem);
    return CombineDataValidationResults(Super::IsDataValid(Context),
        Problems.IsEmpty() ? EDataValidationResult::Valid : EDataValidationResult::Invalid);
}
#endif
