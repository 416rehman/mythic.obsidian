#include "World/LivingWorld/Spawn/MythicDesignerSpawner.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Replication/MythicMassViewers.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicIdentitySettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/LivingWorld/Spawn/DesignerSpawnerRegistry.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "GAS/MythicTagComponent.h"

AMythicDesignerSpawner::AMythicDesignerSpawner() {
    PrimaryActorTick.bCanEverTick = false;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Anchor")));
}

void AMythicDesignerSpawner::BeginPlay() {
    Super::BeginPlay();
    if (!HasAuthority()) return;
    if (DesignerId.IsNone() || (!Assignment.IsValid() && (!ResidentRole.IsValid() || !Faction.IsValid()))) {
        UE_LOG(LogMythLivingWorld, Warning, TEXT("Designer spawner %s needs a stable key and either an NPC type or a job and faction."), *GetPathName());
        return;
    }
    CompleteLivingWorldRestore();
}

void AMythicDesignerSpawner::EndPlay(const EEndPlayReason::Type Reason) {
    StopEvaluation();
    Super::EndPlay(Reason);
}

UMythicLivingWorldSubsystem* AMythicDesignerSpawner::GetLWS() const {
    return UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(GetWorld());
}

const FMythicDesignerSpawnerState* AMythicDesignerSpawner::GetState() const {
    const auto* Living = GetLWS();
    const auto* Registry = Living ? Living->GetDesignerSpawnerRegistry() : nullptr;
    return Registry ? Registry->Find(DesignerId) : nullptr;
}

int32 AMythicDesignerSpawner::GetLiveCount() const {
    const auto* State = GetState();
    return State ? State->Alive.Num() : 0;
}

int32 AMythicDesignerSpawner::GetSpawnsEver() const {
    const auto* State = GetState();
    return State ? State->SpawnsEver : 0;
}

bool AMythicDesignerSpawner::IsPermaDead() const {
    const auto* State = GetState();
    return State && State->bPermaDead;
}

void AMythicDesignerSpawner::BeginLivingWorldRestore() {
    StopEvaluation();
}

void AMythicDesignerSpawner::CompleteLivingWorldRestore() {
    if (!HasAuthority() || DesignerId.IsNone()) return;
    StopEvaluation();
    const auto* Clock = GetDefault<UMythicClockSettings>();
    EvalCadenceHandle = UMythicClockSubsystem::RegisterWorldCadence(GetWorld(), Clock->DesignerSpawnerCadenceId,
        TOptional<uint32>(GetTypeHash(DesignerId)), FSimpleDelegate::CreateUObject(this, &ThisClass::TickEvaluate));
}

void AMythicDesignerSpawner::StopEvaluation() {
    UMythicClockSubsystem::CancelHandle(GetWorld(), EvalCadenceHandle);
}

void AMythicDesignerSpawner::TickEvaluate() {
    if (!HasAuthority() || DesignerId.IsNone()) return;
    auto* Living = GetLWS();
    if (!Living || !Living->IsSystemActive()) return;
    auto* Registry = Living->GetDesignerSpawnerRegistry();
    if (!Registry) return;
    const auto* State = Registry->Find(DesignerId);
    const int32 Limit = AuthoredWorldIdentityGuid.IsValid() ? FMath::Min(1, MaxSpawnsEver) : MaxSpawnsEver;
    const int32 Lives = State ? State->SpawnsEver : 0;
    if (Lives >= Limit || (State && State->bPermaDead)) {
        StopEvaluation();
        return;
    }
    if (State && (State->Alive.Num() >= MaxConcurrent || (State->LastDeathTime > 0.
        && UMythicClockSubsystem::Now(*GetWorld()) - State->LastDeathTime < RespawnCooldownSeconds))) return;
    if (!AreConditionsMet()) return;

    FMythicPlacementParams Params;
    Params.IdentitySeed = HashCombineFast(GetTypeHash(DesignerId), GetTypeHash(Lives));
    Params.CellCenterXY = GetActorLocation();
    Living->GetRoleKind()->Body.SetDimensions(Params);
    FTransform Placement = GetActorTransform();
    if (bUseExactPlacedTransform) {
        Params.bRequireOutdoorSpace = false;
        Params.bRequireConcealment = false;
        if (MythicPlacement::CheckSpawn(GetWorld(), Params, GetActorLocation()) != EMythicSpawnPlacementResult::Ready) return;
    } else if (!MythicPlacement::FindValidSpawn(GetWorld(), Params, Placement)) {
        return;
    }
    Placement.AddToTranslation(-FVector::UpVector * (Params.CapsuleHalfHeight + UMythicIdentitySettings::Get().GroundClearance));
    FMythicNpcSpawnRequest Request;
    Request.Purpose = EMythicNpcPurpose::Designer;
    Request.Assignment = Assignment;
    if (!Assignment.IsValid()) {
        Request.Role = ResidentRole;
        Request.Faction = Faction;
    }
    Request.Location = Placement.GetLocation();
    Request.Cell = Living->GetTerritoryGrid()->WorldToCell(Request.Location);
    Request.AuthoredGuid = AuthoredWorldIdentityGuid;
    const bool bLast = Lives + 1 == Limit;
    if (Registry->Spawn(DesignerId, Request, Placement, bStationary, bLast && bMarkPermaDeadOnDeath) && bLast) StopEvaluation();
}

bool AMythicDesignerSpawner::AreConditionsMet() const {
    FMythicDesignerConditionInputs Inputs;
    return GatherInputs(Inputs) && MythicDesignerSpawner::EvaluateConditions(Conditions, Inputs);
}

bool AMythicDesignerSpawner::AnyPlayerSatisfiesPlayerGate() const {
    const UWorld *World = GetWorld();
    if (!World) {
        return false;
    }

    const bool bTagGate = !Conditions.RequiredPlayerTags.IsEmpty();
    const float RangeSq = Conditions.PlayerRangeCm * Conditions.PlayerRangeCm;
    const FVector MyLoc = GetActorLocation();

    for (const auto &Viewer : FMythicMassViewers::Read(*World).All()) {
        auto *Pawn = Viewer.Pawn.Get();
        if (!Pawn || FVector::DistSquared(Viewer.Location, MyLoc) > RangeSq) continue;
        if (bTagGate) {
            const auto *ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Pawn);
            if (!ASC || !UMythicTagComponent::Read(ASC).HasAll(Conditions.RequiredPlayerTags)) continue;
        }
        return true;
    }

    return false;
}

bool AMythicDesignerSpawner::GatherInputs(FMythicDesignerConditionInputs &OutInputs) const {
    const UMythicClockSubsystem *Clock = GetWorld() ? GetWorld()->GetSubsystem<UMythicClockSubsystem>() : nullptr;
    if (!Clock) {
        return false;
    }
    OutInputs.GameHour = Clock->GetGameHour();

    if (Conditions.bRequireAnyPlayerInRange || !Conditions.RequiredPlayerTags.IsEmpty()) {
        OutInputs.bAnyPlayerSatisfiesTags = AnyPlayerSatisfiesPlayerGate();
    }

    UMythicLivingWorldSubsystem *LWS = GetLWS();
    UMythicFactionDatabase *DB = LWS ? LWS->GetFactionDatabase() : nullptr;

    if (DB && Conditions.GatingFactionTag.IsValid() &&
        Conditions.FactionState != EMythicDesignerFactionStatePredicate::Any) {
        FMythicFactionData Data;
        FMythicFactionId Id;
        if (DB->FindFactionByTag(Conditions.GatingFactionTag, Data, &Id) && Id.IsValid()) {
            OutInputs.GatingFactionStatus = Data.Status;
            OutInputs.bGatingFactionResolved = true;
        }
    }

    if (DB && Conditions.Relation != EMythicDesignerRelationPredicate::Ignore &&
        Conditions.RelationFactionA.IsValid() && Conditions.RelationFactionB.IsValid()) {
        const FMythicFactionId A = DB->FindFactionId(Conditions.RelationFactionA);
        const FMythicFactionId B = DB->FindFactionId(Conditions.RelationFactionB);
        if (A.IsValid() && B.IsValid()) {
            OutInputs.RelationAB = DB->GetRelationship(A, B);
            OutInputs.bRelationResolved = true;
        }
    }

    return true;
}
