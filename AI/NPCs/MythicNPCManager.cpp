

#include "MythicNPCManager.h"

#include "Mythic.h"
#include "MythicNPCCharacter.h"
#include "Engine/World.h"
#include "GameModes/Attributes/WorldAttributes.h"
#include "GameModes/GameState/MythicGameState.h"
#include "Settings/MythicCombatSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "NPCDefinition.h"

namespace {
UMythicLivingWorldSubsystem *ResolveLivingWorld(const UWorld *World) {
    UMythicLivingWorldSubsystem *LivingWorld = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World);
    return LivingWorld && LivingWorld->IsSystemActive() ? LivingWorld : nullptr;
}

UMythicPersistentNPCRegistry *ResolveIdentityRegistry(const UWorld *World) {
    UMythicLivingWorldSubsystem *LivingWorld = ResolveLivingWorld(World);
    return LivingWorld ? LivingWorld->GetPersistentNPCRegistry() : nullptr;
}

bool AllocateManagerIdentity(
    const UWorld *World,
    FMythicNPCData &Data,
    const EMythicEntityIdentityProvenance Provenance) {
    UMythicPersistentNPCRegistry *Registry = ResolveIdentityRegistry(World);
    if (!Registry) {
        UE_LOG(Myth, Error,
               TEXT("NPCManager rejected a spawn because the LivingWorld identity authority is unavailable."));
        return false;
    }

    Data.EntityId = Registry->AllocateEntityIdentity(GetTypeHash(Data.NPCId), Provenance);
    return Data.EntityId.IsValid();
}
}

AMythicNPCCharacter *UMythicNPCManager::GetFromPool(UClass *NPCClass) {
    if (!NPCClass) {
        return nullptr;
    }

    FMythicNPCPoolBucket *Bucket = NPCCharacterPool.Find(NPCClass);
    if (!Bucket) {
        return nullptr;
    }
    while (Bucket->NPCs.Num() > 0) {
        if (AMythicNPCCharacter *PooledNPC = Bucket->NPCs.Pop()) {
            return PooledNPC;
        }
        UE_LOG(Myth, Warning, TEXT("Dropped a null entry from the NPC pool for class %s."), *NPCClass->GetName());
    }
    return nullptr;
}

bool UMythicNPCManager::IsAuthoritativeWorld() const {
    const UWorld *World = GetWorld();
    return World && World->GetNetMode() != NM_Client;
}

AMythicNPCCharacter *UMythicNPCManager::AcquireNPC(UClass *NPCClass, const FVector &SpawnLocation, const FRotator &SpawnRotation) {
    FMythicPlacementParams Params;
    Params.bRequireOutdoorSpace = false;
    MythicPlacement::SetCapsuleDimensions(NPCClass, Params);
    if (MythicPlacement::CheckSpawn(GetWorld(), Params, SpawnLocation) != EMythicSpawnPlacementResult::Ready) {
        return nullptr;
    }

    if (AMythicNPCCharacter *Pooled = GetFromPool(NPCClass)) {
        Pooled->SetActorLocationAndRotation(SpawnLocation, SpawnRotation);
        return Pooled;
    }

    FActorSpawnParameters SpawnInfo;
    SpawnInfo.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::DontSpawnIfColliding;
    return GetWorld()->SpawnActor<AMythicNPCCharacter>(NPCClass, SpawnLocation, SpawnRotation, SpawnInfo);
}

void UMythicNPCManager::RefreshCombatScalingOnActive() {
    for (const TPair<FGuid, AMythicNPCCharacter *> &Pair : ActiveNPCs) {
        if (AMythicNPCCharacter *NPC = Pair.Value) {
            NPC->RefreshCombatScaling();
        }
    }
}

void UMythicNPCManager::ResetForLivingWorldRestore() {
    check(IsInGameThread());
    for (const TPair<FGuid, AMythicNPCCharacter *> &Pair : ActiveNPCs) {
        if (AMythicNPCCharacter *NPC = Pair.Value; IsValid(NPC)) {
            NPC->ReleaseLinkedBody(true);
            NPC->OnReturnedToPool();
            NPCCharacterPool.FindOrAdd(NPC->GetClass()).NPCs.Add(NPC);
        }
    }
    ActiveNPCs.Reset();
    CachedNPCs.Reset();
    ActiveFamilySpecs.Reset();
    CachedFamilies.Reset();
}

void UMythicNPCManager::ReturnToPool(AMythicNPCCharacter *NPC, bool bShouldCache) {
    if (!NPC) {
        UE_LOG(Myth, Error, TEXT("UMythicNPCManager::ReturnToPool: Attempted to return a null NPC."));
        return;
    }

    if (!NPC->ReleaseLinkedBody(false)) return;
    const FGuid NPCId = NPC->GetNPCId();
    const FMythicEntityId EntityId = NPC->GetNPCDataRef().EntityId;

    if (bShouldCache) {
        auto NPCData = NPC->GetNPCData();
        CacheNPC(NPCData);
    }

    NPC->OnReturnedToPool();
    ActiveNPCs.Remove(NPCId);
    if (!bShouldCache && EntityId.IsValid()) {
        if (UMythicLivingWorldSubsystem *LivingWorld = ResolveLivingWorld(GetWorld())) {
            LivingWorld->TryRetireEntityIdentity(EntityId);
        }
    }
    NPCCharacterPool.FindOrAdd(NPC->GetClass()).NPCs.Add(NPC);

    UE_LOG(Myth, Verbose, TEXT("NPC returned to pool (ID: %s)"), *NPCId.ToString());
}

int32 UMythicNPCManager::CountDefinitionsForType(const FGameplayTag NPCType) {
    return MythicPedFactory::GetRoles().FindCandidates(NPCType).Num();
}

bool UMythicNPCManager::ReclaimNPC(AMythicNPCCharacter *NPC) {
    if (!IsAuthoritativeWorld() || !NPC || !ActiveNPCs.Contains(NPC->GetNPCId())) {
        return false;
    }
    // Emergent NPCs die and are done: no cache, straight back to the pool for the next ambush.
    ReturnToPool(NPC, false);
    return true;
}

AMythicNPCCharacter *UMythicNPCManager::SpawnPredefinedNPC(UNPCDefinition *NPCDef, FVector SpawnLocation, FRotator SpawnRotation) {
    if (!GetWorld() || !IsAuthoritativeWorld()) {
        return nullptr;
    }
    if (!NPCDef) {
        UE_LOG(Myth, Error, TEXT("UMythicNPCManager::SpawnPredefinedNPC: NPCDefinitionAsset is null."));
        return nullptr;
    }
    if (!NPCDef->NPCId.IsValid()) {
        UE_LOG(Myth, Error, TEXT("UMythicNPCManager::SpawnPredefinedNPC: NPCDefinitionAsset has an invalid NPCId. Asset: %s"), *NPCDef->GetName());
        return nullptr;
    }
    if (!NPCDef->NPCType.IsValid()) {
        UE_LOG(Myth, Error, TEXT("UMythicNPCManager::SpawnPredefinedNPC: NPCDefinitionAsset has an invalid NPCType. Asset: %s"), *NPCDef->GetName());
        return nullptr;
    }

    if (CachedNPCs.Contains(NPCDef->NPCId)) {
        UE_LOG(Myth, Log, TEXT("SpawnPredefinedNPC: NPC ID %s found in cache, redirecting to SpawnCachedNPC."), *NPCDef->NPCId.ToString());
        return SpawnCachedNPC(NPCDef->NPCId, SpawnLocation, SpawnRotation);
    }
    if (ActiveNPCs.Contains(NPCDef->NPCId)) {
        UE_LOG(Myth, Error,
               TEXT("SpawnPredefinedNPC: authored NPC %s is already active; refusing to create a second embodiment."),
               *NPCDef->NPCId.ToString());
        return nullptr;
    }

    FMythicNPCData Data(NPCDef);
    UMythicPersistentNPCRegistry *IdentityRegistry = ResolveIdentityRegistry(GetWorld());
    Data.EntityId = IdentityRegistry ? IdentityRegistry->GetOrCreateAuthoredIdentity(Data.NPCId) : FMythicEntityId();
    if (!Data.EntityId.IsValid() || IdentityRegistry->IsPermaDead(Data.EntityId)) {
        return nullptr;
    }

    UClass *ClassToSpawn = NPCDef->NPCClass.Get();
    if (!ClassToSpawn) return nullptr;
    AMythicNPCCharacter *SpawnedNPC = AcquireNPC(ClassToSpawn, SpawnLocation, SpawnRotation);
    if (!SpawnedNPC) {
        UE_LOG(Myth, Error, TEXT("UMythicNPCManager::SpawnPredefinedNPC: Failed to spawn new actor for NPC ID %s, Type %s."), *NPCDef->NPCId.ToString(),
               *NPCDef->NPCType.ToString());
        if (UMythicLivingWorldSubsystem *LivingWorld = ResolveLivingWorld(GetWorld())) {
            LivingWorld->TryRetireEntityIdentity(Data.EntityId);
        }
        return nullptr;
    }

    if (!SpawnedNPC->OnSpawnedFromPool(Data)) {
        SpawnedNPC->OnReturnedToPool();
        NPCCharacterPool.FindOrAdd(SpawnedNPC->GetClass()).NPCs.Add(SpawnedNPC);
        if (UMythicLivingWorldSubsystem *LivingWorld = ResolveLivingWorld(GetWorld())) {
            LivingWorld->TryRetireEntityIdentity(Data.EntityId);
        }
        return nullptr;
    }

    ActiveNPCs.Add(NPCDef->NPCId, SpawnedNPC);
    return SpawnedNPC;
}

AMythicNPCCharacter *UMythicNPCManager::SpawnRandomNPC(FGameplayTag NPCType, FVector SpawnLocation, FRotator SpawnRotation) {
    if (!GetWorld() || !IsAuthoritativeWorld()) {
        return nullptr;
    }
    if (!NPCType.IsValid()) {
        UE_LOG(Myth, Error, TEXT("UMythicNPCManager::SpawnRandomNPC: NPCType is invalid."));
        return nullptr;
    }


    const auto Candidates = MythicPedFactory::GetRoles().FindCandidates(NPCType);
    if (Candidates.Num() == 0) {
        UE_LOG(Myth, Error, TEXT("UMythicNPCManager::SpawnRandomNPC: no NPCDefinition authored for type %s."),
               *NPCType.ToString());
        return nullptr;
    }
    UNPCDefinition *Chosen = Candidates[FMath::RandRange(0, Candidates.Num() - 1)];

    UClass *ClassToSpawn = Chosen->NPCClass.Get();
    if (!ClassToSpawn) return nullptr;
    // Two spawns of the same definition need distinct slots in the active map.
    FMythicNPCData Data(Chosen);
    Data.NPCId = FGuid::NewGuid();
    if (!AllocateManagerIdentity(GetWorld(), Data,
                                 EMythicEntityIdentityProvenance::Runtime)) {
        return nullptr;
    }

    AMythicNPCCharacter *SpawnedNPC = AcquireNPC(ClassToSpawn, SpawnLocation, SpawnRotation);
    if (!SpawnedNPC) {
        UE_LOG(Myth, Error, TEXT("UMythicNPCManager::SpawnRandomNPC: Failed to spawn new actor for NPCType %s."), *NPCType.ToString());
        if (UMythicLivingWorldSubsystem *LivingWorld = ResolveLivingWorld(GetWorld())) {
            LivingWorld->TryRetireEntityIdentity(Data.EntityId);
        }
        return nullptr;
    }
    if (!SpawnedNPC->OnSpawnedFromPool(Data)) {
        SpawnedNPC->OnReturnedToPool();
        NPCCharacterPool.FindOrAdd(SpawnedNPC->GetClass()).NPCs.Add(SpawnedNPC);
        if (UMythicLivingWorldSubsystem *LivingWorld = ResolveLivingWorld(GetWorld())) {
            LivingWorld->TryRetireEntityIdentity(Data.EntityId);
        }
        return nullptr;
    }

    ActiveNPCs.Add(Data.NPCId, SpawnedNPC);
    return SpawnedNPC;
}

AMythicNPCCharacter *UMythicNPCManager::SpawnCachedNPC(FGuid NPCId, FVector SpawnLocation, FRotator SpawnRotation) {
    if (!GetWorld() || !IsAuthoritativeWorld()) {
        return nullptr;
    }

    if (!NPCId.IsValid()) {
        UE_LOG(Myth, Error, TEXT("UMythicNPCManager::SpawnCachedNPC: NPCId is invalid."));
        return nullptr;
    }

    const FMythicCachedNPCData *CachedData = CachedNPCs.Find(NPCId);
    if (!CachedData) {
        UE_LOG(Myth, Error, TEXT("UMythicNPCManager::SpawnCachedNPC: No cached data found for NPC ID %s."), *NPCId.ToString());
        return nullptr;
    }

    FGameplayTag NPCType = CachedData->NPCData.NPCType;
    if (!NPCType.IsValid()) {
        UE_LOG(Myth, Error, TEXT("UMythicNPCManager::SpawnCachedNPC: NPCType in cached data for ID %s is invalid. Cannot determine pool category."),
               *NPCId.ToString());
        return nullptr;
    }

    UMythicPersistentNPCRegistry *IdentityRegistry = ResolveIdentityRegistry(GetWorld());
    if (!IdentityRegistry
        || !IdentityRegistry->ContainsEntityIdentity(CachedData->NPCData.EntityId)) {
        UE_LOG(Myth, Error,
               TEXT("UMythicNPCManager::SpawnCachedNPC: cached NPC %s has no registered canonical identity."),
               *NPCId.ToString());
        return nullptr;
    }

    UClass *ClassToSpawn = CachedData->NPCData.NPCClass.Get();
    if (!ClassToSpawn) return nullptr;
    AMythicNPCCharacter *SpawnedNPC = AcquireNPC(ClassToSpawn, SpawnLocation, SpawnRotation);
    if (!SpawnedNPC) {
        UE_LOG(Myth, Error, TEXT("UMythicNPCManager::SpawnCachedNPC: Failed to spawn new actor for NPC ID %s, Type %s."), *NPCId.ToString(),
               *NPCType.ToString());
        return nullptr;
    }

    // Level reflects where the NPC stands NOW, not where it was cached.
    FMythicNPCData Data = CachedData->NPCData;
    if (!SpawnedNPC->OnSpawnedFromPool(Data)) {
        SpawnedNPC->OnReturnedToPool();
        NPCCharacterPool.FindOrAdd(SpawnedNPC->GetClass()).NPCs.Add(SpawnedNPC);
        return nullptr;
    }

    ActiveNPCs.Add(NPCId, SpawnedNPC);
    CachedNPCs.Remove(NPCId);

    return SpawnedNPC;
}

bool UMythicNPCManager::GetCachedNPCData(const FGuid NPCId, FMythicNPCData &NPCData) {
    NPCData = CachedNPCs.FindRef(NPCId).NPCData;
    return NPCData.NPCId == NPCId;
}

bool UMythicNPCManager::GetCachedFamily(FGuid FamilyId, FFamilySpec &FamilySpec) {
    FamilySpec = CachedFamilies.FindRef(FamilyId);
    return FamilySpec.FamilyId == FamilyId;
}

void UMythicNPCManager::CacheNPC(FMythicNPCData NPCData) {
    auto CachedData = FMythicCachedNPCData(NPCData);
    CachedNPCs.Add(NPCData.NPCId, CachedData);

    if (NPCData.NPCFamilyId.IsValid()) {
        auto FamilySpec = this->ActiveFamilySpecs.FindRef(NPCData.NPCFamilyId);
        if (FamilySpec.FamilyId.IsValid()) {
            CachedFamilies.Add(FamilySpec.FamilyId, FamilySpec);

            auto FatherNPC = ActiveNPCs.FindRef(FamilySpec.FatherId);
            if (FatherNPC) {
                CachedNPCs.Add(FamilySpec.FatherId, FatherNPC->GetNPCData());
            }

            auto MotherNPC = ActiveNPCs.FindRef(FamilySpec.MotherId);
            if (MotherNPC) {
                CachedNPCs.Add(FamilySpec.MotherId, MotherNPC->GetNPCData());
            }

            for (auto ChildId : FamilySpec.ChildrenIds) {
                auto ChildNPC = ActiveNPCs.FindRef(ChildId);
                if (ChildNPC) {
                    CachedNPCs.Add(ChildId, ChildNPC->GetNPCData());
                }
            }
        }
    }
}

void UMythicNPCManager::RemoveCachedNPC(FGuid NPCId) {
    auto CachedData = CachedNPCs.FindRef(NPCId);

    if (CachedData.NPCData.NPCFamilyId.IsValid()) {
        auto FamilySpec = CachedFamilies.FindRef(CachedData.NPCData.NPCFamilyId);
        if (FamilySpec.FamilyId.IsValid()) {
            bool AllFamilyMembersUncached = true;
            if (FamilySpec.FatherId.IsValid()) {
                auto FatherData = CachedNPCs.FindRef(FamilySpec.FatherId);
                if (FatherData.NPCData.NPCId.IsValid() && FatherData.NPCData.NPCId != NPCId) {
                    AllFamilyMembersUncached = false;
                    UE_LOG(Myth, Log, TEXT("Removed NPC %s from family but family will remain cached because Father is still cached."), *NPCId.ToString());
                }
            }
            else if (FamilySpec.MotherId.IsValid()) {
                auto MotherData = CachedNPCs.FindRef(FamilySpec.MotherId);
                if (MotherData.NPCData.NPCId.IsValid() && MotherData.NPCData.NPCId != NPCId) {
                    AllFamilyMembersUncached = false;
                    UE_LOG(Myth, Log, TEXT("Removed NPC %s from family but family will remain cached because Mother is still cached."), *NPCId.ToString());
                }
            }
            else if (FamilySpec.ChildrenIds.Num() > 0) {
                for (auto ChildId : FamilySpec.ChildrenIds) {
                    auto ChildData = CachedNPCs.FindRef(ChildId);
                    if (ChildData.NPCData.NPCId.IsValid() && ChildData.NPCData.NPCId != NPCId) {
                        AllFamilyMembersUncached = false;
                        UE_LOG(Myth, Log, TEXT("Removed NPC %s from family but family will remain cached because Child is still cached."), *NPCId.ToString());
                        break;
                    }
                }
            }

            if (AllFamilyMembersUncached) {
                CachedFamilies.Remove(FamilySpec.FamilyId);
                UE_LOG(Myth, Log, TEXT("NPC %s was the last member of family %s, removing family."), *NPCId.ToString(), *FamilySpec.FamilyId.ToString());
            }
        }
    }

    CachedNPCs.Remove(NPCId);
    UE_LOG(Myth, Log, TEXT("Removed NPC: %s"), *NPCId.ToString());
}
