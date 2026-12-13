#include "World/POI/MythicPOIDiscoverySubsystem.h"

#include "World/POI/MythicPOIReplicator.h"
#include "Player/FastTravel/MythicFastTravelRules.h"
#include "World/POI/MythicPOIDiscoveryRules.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/Feedback/MythicTags_FeedbackCues.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystemInterface.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/Controller.h"
#include "Engine/World.h"

bool FMythicPOIRegistry::Add(FSerializedPOIUnlock Row) {
    if (Row.POIId < 0 || Row.Anchor.ContainsNaN() || !FMath::IsFinite(Row.Radius)
        || Row.Radius < 0.0f || IndexById.Contains(Row.POIId)) {
        return false;
    }
    IndexById.Add(Row.POIId, Rows.Num());
    Rows.Add(MoveTemp(Row));
    return true;
}

bool FMythicPOIRegistry::Load(TConstArrayView<FSerializedPOIUnlock> Saved) {
    FMythicPOIRegistry Candidate;
    Candidate.Rows.Reserve(Saved.Num());
    Candidate.IndexById.Reserve(Saved.Num());
    for (const auto &Row : Saved) {
        if (!Candidate.Add(Row)) {
            return false;
        }
    }
    *this = MoveTemp(Candidate);
    return true;
}

bool UMythicPOIDiscoverySubsystem::EnsureReplicator() {
    if (Replicator.IsValid()) {
        return true;
    }
    UWorld *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client || World->bIsTearingDown) {
        return false;
    }
    Replicator = World->SpawnActor<AMythicPOIReplicator>();
    return Replicator.IsValid();
}

bool UMythicPOIDiscoverySubsystem::Restore(FMythicPOIRegistry &&Loaded) {
    if (!Loaded.Rows.IsEmpty() && !EnsureReplicator()) {
        return false;
    }
    Registry = MoveTemp(Loaded);
    if (auto *Projection = Replicator.Get()) {
        Projection->ReplaceProjection(Registry.Rows);
    }
    return true;
}

bool UMythicPOIDiscoverySubsystem::ServerUnlockPOI(
    int32 Id, const FVector &Anchor, FGameplayTag Tag, const FText &Name, float Radius) {
    FSerializedPOIUnlock Row;
    Row.POIId = Id;
    Row.Anchor = Anchor;
    Row.POITag = Tag;
    Row.DisplayName = Name;
    Row.Radius = Radius;
    const bool bRebuild = !Replicator.IsValid();
    if (!EnsureReplicator() || !Registry.Add(MoveTemp(Row))) {
        return false;
    }
    if (bRebuild) {
        Replicator->ReplaceProjection(Registry.Rows);
    } else {
        Replicator->AddProjection(Registry.Rows.Last());
        Replicator->NotifyChanged();
    }
    return true;
}

bool UMythicPOIDiscoverySubsystem::ResolvePOIAnchor(int32 Id, FVector &OutAnchor) const {
    const int32 *Index = Registry.IndexById.Find(Id);
    if (!Index) {
        return false;
    }
    OutAnchor = Registry.Rows[*Index].Anchor;
    return true;
}

int32 UMythicPOIDiscoverySubsystem::ResolveCurrentPOI(const FVector &Location) const {
    int32 Best = INDEX_NONE;
    double BestDistSq = TNumericLimits<double>::Max();
    for (const auto &Row : Registry.Rows) {
        const double DistSq = FVector::DistSquared(Location, Row.Anchor);
        if (DistSq < BestDistSq && MythicPOIDiscovery::IsWithinDiscoveryRadius(DistSq, FMath::Square(Row.Radius))) {
            Best = Row.POIId;
            BestDistSq = DistSq;
        }
    }
    return Best;
}

void UMythicPOIDiscoverySubsystem::ServerFastTravelToPOI(APawn *TravelingPawn, int32 DestPOIId) {
    const UWorld *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client || !IsValid(TravelingPawn) || TravelingPawn->GetWorld() != World) {
        return;
    }

    bool bBlocked = false;
    if (const IAbilitySystemInterface *ASI = Cast<IAbilitySystemInterface>(TravelingPawn->GetController())) {
        if (const UAbilitySystemComponent *ASC = ASI->GetAbilitySystemComponent()) {
            bBlocked = ASC->HasMatchingGameplayTag(GAS_STATE_INCOMBAT);
        }
    }

    const int32 SourcePOI = ResolveCurrentPOI(TravelingPawn->GetActorLocation());

    if (!MythicFastTravel::CanFastTravelBetween(Registry.IndexById, SourcePOI, DestPOIId, bBlocked)) {
        return;
    }

    FVector Anchor = FVector::ZeroVector;
    if (!ResolvePOIAnchor(DestPOIId, Anchor)) {
        return;
    }

    UMythicAbilitySystemComponent *TravelerASC = nullptr;
    if (IAbilitySystemInterface *ASI = Cast<IAbilitySystemInterface>(TravelingPawn->GetController())) {
        TravelerASC = Cast<UMythicAbilitySystemComponent>(ASI->GetAbilitySystemComponent());
    }
    if (TravelerASC) {
        FGameplayCueParameters DepartParams;
        DepartParams.Location = TravelingPawn->GetActorLocation();
        DepartParams.Instigator = TravelingPawn;
        TravelerASC->ExecuteGameplayCueMulticast(TAG_GameplayCue_World_FastTravel_Depart, DepartParams);
    }

    Anchor.Z += 100.0f;
    TravelingPawn->TeleportTo(Anchor, TravelingPawn->GetActorRotation());

    if (TravelerASC) {
        FGameplayCueParameters ArriveParams;
        ArriveParams.Location = Anchor;
        ArriveParams.Instigator = TravelingPawn;
        TravelerASC->ExecuteGameplayCueMulticast(TAG_GameplayCue_World_FastTravel_Arrive, ArriveParams);
    }
}
