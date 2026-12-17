#pragma once

#include "Mass/Fragments/MythicMassFragments.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"

class AMythicNpcHusk;
class UMythicLivingWorldSubsystem;
class UWorld;

namespace MythicTestIdentity {
int32 CountNpcPawns(const UWorld& World);
    FMythicIdentityData& Edit(FMythicIdentityFragment& Row);
    FMythicFactionId CivicFaction(const UMythicLivingWorldSubsystem& Living);
    FMassEntityHandle SpawnNpc(UMythicLivingWorldSubsystem& Living, FGameplayTag Role, FMythicFactionId Faction,
                              TOptional<FVector> Position = {});
FMassEntityHandle SpawnThinkingGuard(UMythicLivingWorldSubsystem& Living, FMythicFactionId Faction);
    AMythicNpcHusk* SpawnCombatant(UMythicLivingWorldSubsystem& Living, FGameplayTag Role, FMythicFactionId Faction,
                                  TOptional<FVector> Position = {});
AMythicNpcHusk* StartWorldWithGuard(UWorld& World);
    AMythicNpcHusk* BorrowForEffect(UMythicLivingWorldSubsystem& Living, FMassEntityHandle Entity);
    bool ReleaseEffectHost(UMythicLivingWorldSubsystem& Living, FMassEntityHandle Entity);

    inline FGameplayTag WildHunter() {
        const auto& Catalog = MythicNpcSpawner::GetKinds();
        for (const auto& Kind : Catalog.Definitions) {
            const auto& Profile = Kind->Profile;
            if (Profile.Habitat == EMythicNpcHabitat::Wild && Catalog.KindRelations.Hunts(Catalog.KindRelations.Find(Profile.KindTag))) {
                return Profile.KindTag;
            }
        }
        return {};
    }

    inline void SetRole(FMythicIdentityFragment& Row, FGameplayTag Role, FMythicFactionId Faction) {
        auto& Data = Edit(Row);
        Data.RoleTag = Role;
        Data.Faction = Data.TrueFaction = Faction;
    }

    inline FGameplayTag BarterActivity() { return FGameplayTag::RequestGameplayTag(TEXT("NPC.Activity.Barter")); }
    inline FGameplayTag FishActivity() { return FGameplayTag::RequestGameplayTag(TEXT("NPC.Activity.Fish")); }
    inline FGameplayTag PatrolActivity() { return FGameplayTag::RequestGameplayTag(TEXT("NPC.Activity.Patrol")); }
    inline FGameplayTag RestActivity() { return FGameplayTag::RequestGameplayTag(TEXT("NPC.Activity.Rest")); }
    inline FGameplayTag WanderActivity() { return FGameplayTag::RequestGameplayTag(TEXT("NPC.Activity.Wander")); }
    inline FGameplayTag WorkActivity() { return FGameplayTag::RequestGameplayTag(TEXT("NPC.Activity.Work")); }
    inline FGameplayTag BarterGroup() { return FGameplayTag::RequestGameplayTag(TEXT("NPC.Group.Barter")); }
    inline FGameplayTag RetinueGroup() { return FGameplayTag::RequestGameplayTag(TEXT("NPC.Group.Retinue")); }
    inline FGameplayTag SocialGroup() { return FGameplayTag::RequestGameplayTag(TEXT("NPC.Group.Social")); }
    inline FGameplayTag BanditRole() { return FGameplayTag::RequestGameplayTag(TEXT("NPC.Role.Bandit")); }
    inline FGameplayTag BeggarRole() { return FGameplayTag::RequestGameplayTag(TEXT("NPC.Role.Beggar")); }
    inline FGameplayTag CivilianRole() { return FGameplayTag::RequestGameplayTag(TEXT("NPC.Role.Civilian")); }
    inline FGameplayTag FarmerRole() { return FGameplayTag::RequestGameplayTag(TEXT("NPC.Role.Farmer")); }
    inline FGameplayTag FisherRole() { return FGameplayTag::RequestGameplayTag(TEXT("NPC.Role.Fisher")); }
    inline FGameplayTag GuardRole() { return FGameplayTag::RequestGameplayTag(TEXT("NPC.Role.Guard")); }
    inline FGameplayTag MerchantRole() { return FGameplayTag::RequestGameplayTag(TEXT("NPC.Role.Merchant")); }
    inline FGameplayTag NobleRole() { return FGameplayTag::RequestGameplayTag(TEXT("NPC.Role.Noble")); }
    inline FGameplayTag SocialiteRole() { return FGameplayTag::RequestGameplayTag(TEXT("NPC.Role.Socialite")); }
    inline FGameplayTag SoldierRole() { return FGameplayTag::RequestGameplayTag(TEXT("NPC.Role.Soldier")); }
    inline FGameplayTag TrainingAssignment() {
        for (const auto& Job : MythicNpcSpawner::GetRoles().Assignments) {
            if (Job.bPracticeTarget) return Job.Assignment;
        }
        return {};
    }
}
