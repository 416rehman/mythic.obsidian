#pragma once

#include "Mass/Fragments/MythicMassFragments.h"

namespace MythicTestIdentity {
    FMythicIdentityData& Edit(FMythicIdentityFragment& Row);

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
    inline FGameplayTag TrainingTargetType() { return FGameplayTag::RequestGameplayTag(TEXT("NPC.Type.TrainingDummy")); }
    inline FGameplayTag BanditType() { return FGameplayTag::RequestGameplayTag(TEXT("NPC.Type.Bandit")); }
}
