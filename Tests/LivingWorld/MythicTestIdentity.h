#pragma once

#include "Mass/Fragments/MythicMassFragments.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"

class UMythicLivingWorldSubsystem;
class UWorld;
struct FMythicActionEvent;
struct FMythicEyewitness;

namespace MythicTestIdentity {
int32 CountNpcPawns(const UWorld& World);
    FMythicIdentityData& Edit(FMythicIdentityFragment& Row);
    FMythicFactionId CivicFaction(const UMythicLivingWorldSubsystem& Living);
    FMassEntityHandle SpawnNpc(UMythicLivingWorldSubsystem& Living, FGameplayTag Role, FMythicFactionId Faction,
                              TOptional<FVector> Position = {});
/** An NPC that makes its own decisions. */
FMassEntityHandle SpawnThinker(UMythicLivingWorldSubsystem& Living, FGameplayTag Role, FMythicFactionId Faction,
                               TOptional<FVector> Position = {});

    /** Moves what a faction thinks of somebody, as deeds for or against it would. */
    void SetStanding(UMythicLivingWorldSubsystem& Living, const FMythicEntityId& Who, FMythicFactionId Faction, float Standing);
    /** The faction hates them from now on. */
    void MakeEnemy(UMythicLivingWorldSubsystem& Living, const FMythicEntityId& Who, FMythicFactionId Faction);

    /** Somebody who is in no register. */
    inline FMythicEntityId MakePerson(uint32 Number) {
        return FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, FGuid(Number, 0, 0, 1));
    }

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
    inline FGameplayTag TravelerRole() { return FGameplayTag::RequestGameplayTag(TEXT("NPC.Role.Traveler")); }
    inline FGameplayTag TrainingAssignment() {
        for (const auto& Job : MythicNpcSpawner::GetRoles().Assignments) {
            if (Job.bPracticeTarget) return Job.Assignment;
        }
        return {};
    }

/** True for somebody whose temper lets them tell of a crime that means nothing else to them. */
bool SpeaksUp(const UMythicLivingWorldSubsystem& Living, const FMythicEntityId& Who);
/** A guard who acts on every crime they see. */
FMassEntityHandle SpawnOfficer(UMythicLivingWorldSubsystem& Living, FMythicFactionId Faction, TOptional<FVector> Position = {});

/** Submits the act and lets these people see it. */
void Witnessed(UWorld& World, const FMythicActionEvent& Act, TConstArrayView<FMythicEyewitness> Seen);
}
