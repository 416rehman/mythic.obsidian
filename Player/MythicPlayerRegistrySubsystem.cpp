#include "MythicPlayerRegistrySubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "Player/MythicCharacter.h"
#include "MythicPlayerState.h"
#include "MythicPlayerController.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Pawn.h"
#include "Engine/World.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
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
    RegisteredPlayerStates.Reset();
    RegisteredPlayerControllers.Reset();
    RegisteredPawns.Reset();
    ObjectToKeyMap.Reset();
    RegisteredByEntityId.Reset();
    ObjectToEntityIdMap.Reset();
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
    Builder.Add_GetRef<FMythicIdentityFragment>() = MythicNpcSpawner::LinkPlayer(Id, Component->GetAuthorityKind());
    Builder.Add_GetRef<FCharacterMovementComponentWrapperFragment>().Component = Movement;
    const UCapsuleComponent *Capsule = Player->GetCapsuleComponent();
    const float CapsuleRadius = Capsule ? Capsule->GetScaledCapsuleRadius() : 0.0f;
    const float CapsuleHalfHeight = Capsule ? Capsule->GetScaledCapsuleHalfHeight() : 0.0f;
    Builder.Add_GetRef<FAgentRadiusFragment>().Radius = CapsuleRadius;
    auto &CombatCapsule = Builder.Add_GetRef<FMythicCombatCapsuleFragment>();
    CombatCapsule.Radius = CapsuleRadius;
    CombatCapsule.HalfHeight = CapsuleHalfHeight;
    CombatCapsule.CenterHeightOffset = CapsuleHalfHeight;
    Builder.Add_GetRef<FTransformFragment>().GetMutableTransform() = FTransform(Player->GetActorQuat(), Movement->GetActorNavLocation());
    Builder.Add_GetRef<FMassVelocityFragment>().Value = Movement->Velocity;
    Builder.Add<FMassCharacterMovementCopyToMassTag>();
    Builder.Add<FMassCharacterOrientationCopyToMassTag>();
    Builder.Add<FMassNavigationObstacleGridCellLocationFragment>();
    auto *Life = UMythicLifeComponent::FindHealthComponent(Player);
    if (Life) {
        auto &Values = Builder.Add_GetRef<FMythicPlayerValuesFragment>();
        Values.Health = Life->HealthSample;
        Values.Stamina = Life->Stamina;
        Values.Shield = Life->Shield;
        Values.Meters = Life->Meters;
        Values.Survival = Life->Survival;
        Values.Strain = Life->DetachedStrain;
        Life->SetPlayerStats(&Values);
    }
    const FMassEntityHandle Entity = Builder.Commit();
    if (Life) Life->PlayerValuesEntity = Entity;
    PlayerEntities.Add(Instance, FPlayerEntity{Entity, Cast<AMythicCharacter>(Player)});
    if (Life) Life->ResumeEffects();
}

void UMythicPlayerRegistrySubsystem::UnregisterPlayerEntity(const FMythicEntityPresentationInstance &Instance,
                                                          UMythicEntityPresentationComponent *Component) {
    // A delayed release of the previous pawn must leave the new generation in the grid.
    FPlayerEntity Player;
    if (!PlayerEntities.RemoveAndCopyValue(Instance, Player)) return;
    const FMassEntityHandle Entity = Player.Entity;
    if (auto *Life = UMythicLifeComponent::FindHealthComponent(Player.Pawn.Get()); Life && Life->PlayerValuesEntity == Entity) {
        if (const auto *Values = Life->FindPlayerValues()) Life->DetachedStrain = Values->Strain;
        Life->SetPlayerStats(nullptr);
        Life->PlayerValuesEntity = {};
    }
    if (auto *Living = GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>()) Living->CancelVitalEffects(Entity);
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

    if (PlayerState && PlayerState->GetPersistentEntityId().IsValid()) {
        RegisterPlayerEntityIdentity(PlayerState->GetPersistentEntityId(), PlayerState, PlayerController);
    }
}

void UMythicPlayerRegistrySubsystem::RegisterPlayerEntityIdentity(const FMythicEntityId &EntityId, AMythicPlayerState *PlayerState, AMythicPlayerController *PlayerController) {
    if (!EntityId.IsValid()) {
        return;
    }

    UnregisterPlayerEntityIdentity(EntityId);

    auto UnregisterPriorEntity = [this](const UObject *Obj) {
        if (Obj) {
            if (const FMythicEntityId *Prior = ObjectToEntityIdMap.Find(FObjectKey(Obj))) {
                UnregisterPlayerEntityIdentity(*Prior);
            }
        }
    };
    UnregisterPriorEntity(PlayerState);
    UnregisterPriorEntity(PlayerController);
    APawn *Pawn = PlayerState ? PlayerState->GetPawn() : nullptr;
    UnregisterPriorEntity(Pawn);

    FRegisteredPlayer Entry;
    Entry.PlayerState = PlayerState;
    Entry.PlayerController = PlayerController;
    Entry.Pawn = Pawn;
    RegisteredByEntityId.Add(EntityId, Entry);

    if (PlayerState) {
        ObjectToEntityIdMap.Add(FObjectKey(PlayerState), EntityId);
    }
    if (PlayerController) {
        ObjectToEntityIdMap.Add(FObjectKey(PlayerController), EntityId);
    }
    if (Pawn) {
        ObjectToEntityIdMap.Add(FObjectKey(Pawn), EntityId);
        OnPlayerEntityPawnAvailable.Broadcast(EntityId, Pawn);
    }
}

void UMythicPlayerRegistrySubsystem::UnregisterPlayer(const FString &CanonicalKey) {
    if (CanonicalKey.IsEmpty()) {
        return;
    }

    FMythicEntityId LinkedEntityId;
    auto UnlinkKeyedObject = [this, &LinkedEntityId, &CanonicalKey](const auto &Map) {
        if (const auto *Found = Map.Find(CanonicalKey)) {
            if (UObject *Obj = Found->Get()) {
                ObjectToKeyMap.Remove(FObjectKey(Obj));
                if (!LinkedEntityId.IsValid()) {
                    if (const FMythicEntityId *FoundEntity = ObjectToEntityIdMap.Find(FObjectKey(Obj))) {
                        LinkedEntityId = *FoundEntity;
                    }
                }
            }
        }
    };
    UnlinkKeyedObject(RegisteredPlayerStates);
    UnlinkKeyedObject(RegisteredPlayerControllers);
    UnlinkKeyedObject(RegisteredPawns);

    RegisteredPlayerStates.Remove(CanonicalKey);
    RegisteredPlayerControllers.Remove(CanonicalKey);
    RegisteredPawns.Remove(CanonicalKey);
    if (LinkedEntityId.IsValid()) {
        UnregisterPlayerEntityIdentity(LinkedEntityId);
    }
}

void UMythicPlayerRegistrySubsystem::UnregisterPlayerEntityIdentity(const FMythicEntityId &EntityId) {
    if (!EntityId.IsValid()) {
        return;
    }

    FRegisteredPlayer Removed;
    if (!RegisteredByEntityId.RemoveAndCopyValue(EntityId, Removed)) {
        return;
    }
    if (const AMythicPlayerState *PS = Removed.PlayerState.Get()) {
        ObjectToEntityIdMap.Remove(FObjectKey(PS));
    }
    if (const AMythicPlayerController *PC = Removed.PlayerController.Get()) {
        ObjectToEntityIdMap.Remove(FObjectKey(PC));
    }
    if (const APawn *Pawn = Removed.Pawn.Get()) {
        ObjectToEntityIdMap.Remove(FObjectKey(Pawn));
    }
}

void UMythicPlayerRegistrySubsystem::UnregisterObject(UObject *PlayerObject) {
    if (!PlayerObject) {
        return;
    }

    FString Key;
    if (GetKeyForObject(PlayerObject, Key)) {
        UnregisterPlayer(Key);
    }
    const FMythicEntityId EntityId = FindEntityIdForObject(PlayerObject);
    if (EntityId.IsValid()) {
        UnregisterPlayerEntityIdentity(EntityId);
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

AMythicPlayerState *UMythicPlayerRegistrySubsystem::GetPlayerStateForEntity(const FMythicEntityId &EntityId) const {
    if (const FRegisteredPlayer *Found = EntityId.IsValid() ? RegisteredByEntityId.Find(EntityId) : nullptr) {
        return Found->PlayerState.Get();
    }
    return nullptr;
}

AMythicPlayerController *UMythicPlayerRegistrySubsystem::GetPlayerControllerForEntity(const FMythicEntityId &EntityId) const {
    if (const FRegisteredPlayer *Found = EntityId.IsValid() ? RegisteredByEntityId.Find(EntityId) : nullptr) {
        return Found->PlayerController.Get();
    }
    return nullptr;
}

APawn *UMythicPlayerRegistrySubsystem::GetPawnForEntity(const FMythicEntityId &EntityId) const {
    if (const FRegisteredPlayer *Found = EntityId.IsValid() ? RegisteredByEntityId.Find(EntityId) : nullptr) {
        return Found->Pawn.Get();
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

FMythicEntityId UMythicPlayerRegistrySubsystem::FindEntityIdForObject(const UObject *PlayerObject) const {
    if (const FMythicEntityId *Found = PlayerObject ? ObjectToEntityIdMap.Find(FObjectKey(PlayerObject)) : nullptr) {
        return *Found;
    }
    return {};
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

AMythicPlayerState *UMythicPlayerRegistrySubsystem::ResolveRegisteredEntity(const TMap<FMythicEntityId, TWeakObjectPtr<AMythicPlayerState>> &Map, const FMythicEntityId &EntityId) {
    if (!EntityId.IsValid()) {
        return nullptr;
    }
    const TWeakObjectPtr<AMythicPlayerState> *Found = Map.Find(EntityId);
    return (Found && Found->IsValid()) ? Found->Get() : nullptr;
}
