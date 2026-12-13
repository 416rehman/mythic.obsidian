#include "MythicPlayerRegistrySubsystem.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Player/MythicCharacter.h"
#include "MythicPlayerState.h"
#include "MythicPlayerController.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Pawn.h"
#include "Engine/World.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "MassCommandBuffer.h"
#include "MassCommonFragments.h"
#include "MassEntityBuilder.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "MassMovementFragments.h"
#include "MassNavigationFragments.h"
#include "Translators/MassCharacterMovementTranslators.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"

bool UMythicPlayerRegistrySubsystem::ShouldCreateSubsystem(UObject *Outer) const {
    if (const UWorld *World = Cast<UWorld>(Outer)) {
        return World->IsGameWorld();
    }
    return false;
}

void UMythicPlayerRegistrySubsystem::Initialize(FSubsystemCollectionBase &Collection) {
    Super::Initialize(Collection);
    if (GetWorld()->GetNetMode() == NM_Client) {
        return;
    }
    Collection.InitializeDependency<UMassEntitySubsystem>();
    auto *Registry = Collection.InitializeDependency<UMythicEntityPresentationRegistry>();
    Registry->OnPresentationRegistered.AddUObject(this, &ThisClass::RegisterPlayerEntity);
    Registry->OnPresentationUnregistered.AddUObject(this, &ThisClass::UnregisterPlayerEntity);
}

void UMythicPlayerRegistrySubsystem::PreDeinitialize() {
    StopGroundingPass();
    Arrivals.Reset();
    GroundingPass.Reset();
    // The presentation registry can broadcast its last releases after Mass has destroyed the world manager.
    if (auto *Registry = GetWorld()->GetSubsystem<UMythicEntityPresentationRegistry>()) {
        Registry->OnPresentationRegistered.RemoveAll(this);
        Registry->OnPresentationUnregistered.RemoveAll(this);
    }
    PlayerEntities.Reset();
    Super::PreDeinitialize();
}

void UMythicPlayerRegistrySubsystem::TrackGrounding(AMythicCharacter &Pawn) {
    if (Arrivals.IsEmpty()) {
        auto *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>();
        if (!Clock || GetWorld()->bIsTearingDown) return;
        Clock->OnGroundingDue.AddUObject(this, &ThisClass::CheckArrivals);
    }
    Arrivals.AddUnique(&Pawn);
}

void UMythicPlayerRegistrySubsystem::StopGroundingPass() {
    if (auto *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>()) Clock->OnGroundingDue.RemoveAll(this);
    NextArrival = 0;
}

void UMythicPlayerRegistrySubsystem::StopGrounding(AMythicCharacter &Pawn) {
    if (Arrivals.RemoveSingleSwap(&Pawn, EAllowShrinking::No) && Arrivals.IsEmpty()) StopGroundingPass();
}

void UMythicPlayerRegistrySubsystem::ReserveArrival(const AMythicCharacter &Pawn) {
    if (Pawn.SpawnGrounding.bPending && !Pawn.SpawnGrounding.bOffered) return;
    const auto *Capsule = Pawn.GetCapsuleComponent();
    float Radius, HalfHeight;
    Capsule->GetScaledCapsuleSize(Radius, HalfHeight);
    Occupied.Add({FObjectKey(&Pawn), Capsule->GetComponentLocation(), Radius, HalfHeight - Radius});
}

bool UMythicPlayerRegistrySubsystem::IsArrivalOccupied(const AMythicCharacter &Pawn, const FVector &Site,
                                                       float Radius, float HalfHeight) const {
    const FObjectKey Subject(&Pawn);
    for (const auto &Other : Occupied) {
        if (Other.Pawn == Subject) continue;
        const double Gap = FMath::Max(0., FMath::Abs(Other.Center.Z - Site.Z) - Other.AxisHalfLength - (HalfHeight - Radius));
        if (FVector::DistSquaredXY(Other.Center, Site) + Gap * Gap < FMath::Square(double(Radius + Other.Radius))) return true;
    }
    return false;
}

void UMythicPlayerRegistrySubsystem::CheckArrivals(double Now, int32 Budget) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicIdentity_CheckArrivals);
    Arrivals.RemoveAllSwap([](const auto &Weak) { return !Weak.IsValid(); }, EAllowShrinking::No);
    if (Arrivals.IsEmpty()) {
        StopGroundingPass();
        return;
    }
    // Teleport and possession callbacks can change the roster during the pass.
    GroundingPass.Reset();
    const int32 Count = FMath::Min(Budget, Arrivals.Num());
    for (int32 Index = 0; Index < Count; ++Index) {
        if (!Arrivals.IsValidIndex(NextArrival)) NextArrival = 0;
        GroundingPass.Add(Arrivals[NextArrival++]);
    }
    // Movement may ignore other players. Reserve each offer before checking the next arrival.
    const bool bAuthority = GetWorld()->GetNetMode() != NM_Client;
    if (bAuthority) {
        // Possession can change after Mass LOD has frozen this frame's cameras.
        for (const auto &Entry : PlayerEntities) {
            const auto *Pawn = Entry.Value.Pawn.Get();
            if (Pawn && !Pawn->SpawnGrounding.bPending) ReserveArrival(*Pawn);
        }
        // A new offer can precede its first Mass frame.
        for (const auto &Weak : Arrivals) {
            if (const auto *Pawn = Weak.Get()) ReserveArrival(*Pawn);
        }
    }
    for (const auto &Weak : GroundingPass) {
        auto *Pawn = Weak.Get();
        if (!Pawn) continue;
        const uint32 Before = Pawn->SpawnGrounding.Revision;
        Pawn->TickSpawnGrounding(Now);
        if (bAuthority && Weak.IsValid() && Before != Pawn->SpawnGrounding.Revision) ReserveArrival(*Pawn);
    }
    Occupied.Reset();
}

FMassEntityHandle UMythicPlayerRegistrySubsystem::FindPlayerEntity(const FMythicEntityPresentationInstance &Instance) const {
    const auto *Player = PlayerEntities.Find(Instance);
    return Player ? Player->Entity : FMassEntityHandle();
}

void UMythicPlayerRegistrySubsystem::RegisterPlayerEntity(const FMythicEntityPresentationInstance &Instance,
                                                        UMythicEntityPresentationComponent *Component) {
    const FMythicEntityId &Id = Component->GetAuthorityEntityId();
    if (Id.GetDomain() != EMythicEntityDomain::PlayerCharacter) {
        return;
    }
    ACharacter *Player = Cast<ACharacter>(Component->GetOwner());
    UMassEntitySubsystem *Mass = GetWorld()->GetSubsystem<UMassEntitySubsystem>();
    if (!Player || !Mass) {
        return;
    }

    UCharacterMovementComponent *Movement = Player->GetCharacterMovement();
    auto Builder = Mass->GetMutableEntityManager().MakeEntityBuilder();
    auto &Identity = Builder.Add_GetRef<FMythicIdentityFragment>();
    Identity.EntityId = Id;
    Identity.KindTag = Component->GetAuthorityKind();
    Builder.Add_GetRef<FCharacterMovementComponentWrapperFragment>().Component = Movement;
    Builder.Add_GetRef<FAgentRadiusFragment>().Radius = Player->GetCapsuleComponent()->GetScaledCapsuleRadius();
    Builder.Add_GetRef<FTransformFragment>().GetMutableTransform() = FTransform(Player->GetActorQuat(), Movement->GetActorNavLocation());
    Builder.Add_GetRef<FMassVelocityFragment>().Value = Movement->Velocity;
    Builder.Add<FMassCharacterMovementCopyToMassTag>();
    Builder.Add<FMassCharacterOrientationCopyToMassTag>();
    Builder.Add<FMassNavigationObstacleGridCellLocationFragment>();
    PlayerEntities.Add(Instance, FPlayerEntity{Builder.Commit(), Cast<AMythicCharacter>(Player)});
}

void UMythicPlayerRegistrySubsystem::UnregisterPlayerEntity(const FMythicEntityPresentationInstance &Instance,
                                                          UMythicEntityPresentationComponent *Component) {
    // A delayed release of the previous pawn must leave the new generation in the grid.
    FPlayerEntity Player;
    if (!PlayerEntities.RemoveAndCopyValue(Instance, Player)) return;
    const FMassEntityHandle Entity = Player.Entity;
    if (UMassEntitySubsystem *Mass = GetWorld()->GetSubsystem<UMassEntitySubsystem>()) {
        FMassEntityManager &Manager = Mass->GetMutableEntityManager();
        if (Manager.RequiresDeferredCommands()) {
            Manager.Defer().DestroyEntity(Entity);
        } else if (Manager.IsEntityValid(Entity)) {
            Manager.DestroyEntity(Entity);
        }
    }
}

void UMythicPlayerRegistrySubsystem::RegisterPlayer(const FString &CanonicalKey, AMythicPlayerState *PlayerState, AMythicPlayerController *PlayerController) {
    if (CanonicalKey.IsEmpty()) {
        return;
    }

    UnregisterPlayer(CanonicalKey);

    if (PlayerState) {
        UnregisterObject(PlayerState);
    }
    if (PlayerController) {
        UnregisterObject(PlayerController);
    }
    APawn *Pawn = PlayerState ? PlayerState->GetPawn() : nullptr;
    if (Pawn) {
        UnregisterObject(Pawn);
    }

    if (PlayerState) {
        RegisteredPlayerStates.Add(CanonicalKey, PlayerState);
        ObjectToKeyMap.Add(FObjectKey(PlayerState), CanonicalKey);
    }
    if (PlayerController) {
        RegisteredPlayerControllers.Add(CanonicalKey, PlayerController);
        ObjectToKeyMap.Add(FObjectKey(PlayerController), CanonicalKey);
    }
    if (Pawn) {
        RegisteredPawns.Add(CanonicalKey, Pawn);
        ObjectToKeyMap.Add(FObjectKey(Pawn), CanonicalKey);
        OnPawnAvailable.Broadcast(CanonicalKey, Pawn);
    }
}

void UMythicPlayerRegistrySubsystem::UnregisterPlayer(const FString &CanonicalKey) {
    if (CanonicalKey.IsEmpty()) {
        return;
    }

    if (const TWeakObjectPtr<AMythicPlayerState> *FoundPS = RegisteredPlayerStates.Find(CanonicalKey)) {
        if (AMythicPlayerState *PS = FoundPS->Get()) {
            ObjectToKeyMap.Remove(FObjectKey(PS));
        }
    }
    if (const TWeakObjectPtr<AMythicPlayerController> *FoundPC = RegisteredPlayerControllers.Find(CanonicalKey)) {
        if (AMythicPlayerController *PC = FoundPC->Get()) {
            ObjectToKeyMap.Remove(FObjectKey(PC));
        }
    }
    if (const TWeakObjectPtr<APawn> *FoundPawn = RegisteredPawns.Find(CanonicalKey)) {
        if (APawn *Pawn = FoundPawn->Get()) {
            ObjectToKeyMap.Remove(FObjectKey(Pawn));
        }
    }

    RegisteredPlayerStates.Remove(CanonicalKey);
    RegisteredPlayerControllers.Remove(CanonicalKey);
    RegisteredPawns.Remove(CanonicalKey);
}

void UMythicPlayerRegistrySubsystem::UnregisterObject(UObject *PlayerObject) {
    if (!PlayerObject) {
        return;
    }

    FString Key;
    if (GetKeyForObject(PlayerObject, Key)) {
        UnregisterPlayer(Key);
    }
}

AMythicPlayerState *UMythicPlayerRegistrySubsystem::GetPlayerStateForKey(const FString &CanonicalKey) const {
    if (const TWeakObjectPtr<AMythicPlayerState> *Found = RegisteredPlayerStates.Find(CanonicalKey)) {
        return Found->Get();
    }
    return nullptr;
}

AMythicPlayerController *UMythicPlayerRegistrySubsystem::GetPlayerControllerForKey(const FString &CanonicalKey) const {
    if (const TWeakObjectPtr<AMythicPlayerController> *Found = RegisteredPlayerControllers.Find(CanonicalKey)) {
        return Found->Get();
    }
    return nullptr;
}

APawn *UMythicPlayerRegistrySubsystem::GetPawnForKey(const FString &CanonicalKey) const {
    if (const TWeakObjectPtr<APawn> *Found = RegisteredPawns.Find(CanonicalKey)) {
        return Found->Get();
    }
    return nullptr;
}

const FString *UMythicPlayerRegistrySubsystem::FindKeyForObject(const UObject *PlayerObject) const {
    return PlayerObject ? ObjectToKeyMap.Find(FObjectKey(PlayerObject)) : nullptr;
}

bool UMythicPlayerRegistrySubsystem::GetKeyForObject(UObject *PlayerObject, FString &OutCanonicalKey) const {
    if (const FString *FoundKey = FindKeyForObject(PlayerObject)) {
        OutCanonicalKey = *FoundKey;
        return true;
    }
    return false;
}

AMythicPlayerState* UMythicPlayerRegistrySubsystem::ResolveRegisteredKey(const TMap<FString, TWeakObjectPtr<AMythicPlayerState>>& Map, const FString& Key) {
    if (Key.IsEmpty()) {
        return nullptr;
    }

    const TWeakObjectPtr<AMythicPlayerState>* Found = Map.Find(Key);
    if (!Found || !Found->IsValid()) {
        return nullptr;
    }

    return Found->Get();
}
