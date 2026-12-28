#pragma once

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "AI/Cognition/MythicErrands.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/WorldActions/MythicWorldActions.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/MythicResidentPack.h"
#include "Itemization/Loot/MythicLootManagerSubsystem.h"
#include "Itemization/Loot/MythicWorldItems.h"
#include "Itemization/Storage/MythicContainerInventory.h"
#include "Itemization/Storage/MythicStorageComponent.h"
#include "Itemization/Storage/MythicWorldStorage.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicNpcAgent.h"
#include "MassCommonFragments.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "Rewards/LootReward.h"
#include "Settings/MythicDecisionSettings.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/Itemization/MythicNpcEquipmentFixture.h"
#include "Tests/Itemization/MythicStorageStudy.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/Sites/MythicWorldSites.h"

struct FMythicErrandTestAccess {
    static void Think(UMythicCognitiveBrainSubsystem& Brain) { Brain.RunDue(0.f); }
    static void Choose(UMythicCognitiveBrainSubsystem& Brain) {
        auto& World = *Brain.GetWorld();
        Brain.Errands->LookAround(World.GetSubsystemChecked<UMassEntitySubsystem>()->GetMutableEntityManager(), UMythicClockSubsystem::Now(World), 0.);
    }
    static float FindScore(const UMythicCognitiveBrainSubsystem& Brain, FMassEntityHandle Entity, EMythicDesireType Desire) {
        return Brain.LastScore(Entity, Desire);
    }
};

/** What tests of errands share. */
namespace MythicErrandStudy {
inline constexpr const TCHAR* SwordFile = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Weapons/Sword_Wayfarer.Sword_Wayfarer");
inline constexpr const TCHAR* SickleFile = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Tools/Tool_IronSickle.Tool_IronSickle");
inline constexpr const TCHAR* TimberFile = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Materials/Wood.Wood");
inline constexpr const TCHAR* MetalFile = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Materials/Metal.Metal");
inline constexpr const TCHAR* FoodFile = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Consumables/Apple.Apple");
inline constexpr const TCHAR* PotionFile = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Consumables/HealingPotion/HealingPotion.HealingPotion");
inline constexpr const TCHAR* MeatFile = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Materials/RawGameMeat.RawGameMeat");

inline UMythicContextActionDefinition* LoadErrandAction(const TCHAR* Name) {
    return LoadObject<UMythicContextActionDefinition>(nullptr,
        *FString::Printf(TEXT("/Game/Mythic/Interaction/ContextActions/Definitions/DA_Action_%s.DA_Action_%s"), Name, Name));
}

/** An NPC that decides for itself. A test world has no navigation, so its feet are moved to wherever it is heading. */
struct FThinker {
    FMassEntityHandle Entity;
    FMythicEntityId Id;
};

struct FErrandStudy {
    explicit FErrandStudy(FMythicNpcTestWorld& InFixture)
        : Fixture(InFixture), Tuning(GetMutableDefault<UMythicDecisionSettings>()->Errands),
          Restore(Tuning, Tuning), Brain(*InFixture.World->GetSubsystem<UMythicCognitiveBrainSubsystem>()),
          Faction(MythicTestIdentity::CivicFaction(*InFixture.Living)) {
        // Strong wants, so that the tests check the choices and not the balance of the game.
        Tuning.WearWeight = 1.f;
        Tuning.TemptingCoins = 1.f;
        Tuning.TravelCost = 0.05f;
        Tuning.SearchSeconds = 0.f;
        // What they find must not depend on the speed of this machine.
        Tuning.SearchMicroseconds = MAX_int32;
    }

    /** Somebody with empty pockets, the first one in the middle of the map and the others beside them. */
    TOptional<FThinker> Spawn(FGameplayTag Role = MythicTestIdentity::CivilianRole()) {
        return Spawn(Role, Faction, Middle ? TOptional<FVector>(*Middle + FVector(0., 200. * Everyone.Num(), 0.)) : TOptional<FVector>());
    }

    TOptional<FThinker> Spawn(FGameplayTag Role, FMythicFactionId Side, TOptional<FVector> Place) {
        FThinker Npc;
        Npc.Entity = MythicTestIdentity::SpawnThinker(*Fixture.Living, Role, Side, Place);
        if (!Npc.Entity.IsSet()) return {};
        Fixture.Entities.Add(Npc.Entity);
        Npc.Id = Read<FMythicIdentityFragment>(Npc).GetEntityId();
        Read<FMythicScheduleFragment>(Npc).Phase = EMythicSchedulePhase::Idle;
        if (!Middle) Middle = FindFeet(Npc);
        const bool bEmpty = FMythicResidentInventoryEdit::Apply(*Fixture.Living, Npc.Id, [](auto Slots) {
            for (auto& Slot : Slots) Slot.SlottedItemInstance = nullptr;
            return true;
        });
        // An empty meal writes the needs of a body that nothing has happened to yet.
        if (!bEmpty || !Fixture.Living->MassCombat().Feed(*Fixture.Manager, {Npc.Entity, Npc.Id}, 0.f, 0.f, 0.f)) return {};
        SetHunger(Npc, 0.f);
        Everyone.Add(Npc);
        return Npc;
    }

    template <typename T>
    T& Read(const FThinker& Npc) const { return Fixture.Manager->GetFragmentDataChecked<T>(Npc.Entity); }

    FVector FindFeet(const FThinker& Npc) const { return Read<FTransformFragment>(Npc).GetTransform().GetLocation(); }

    void SetHunger(const FThinker& Npc, float Hunger) const {
        auto& Values = Read<FMythicConditionFragment>(Npc).Values;
        Values.Needs.Nourishment.Value = Values.Needs.MaxNourishment * (1.f - Hunger);
        Values.Needs.Nourishment.PerSecond = 0.f;
    }

    float FindHunger(const FThinker& Npc) const {
        float Hunger = 0.f, Thirst = 0.f;
        Fixture.Living->ReadNpcNeeds(Npc.Entity, Npc.Id, Hunger, Thirst);
        return Hunger;
    }

    /** What their people have in store. False for people without an economy. */
    bool SetFood(float Food, bool bFamine) const {
        auto& Factions = *Fixture.Living->GetFactionDatabase();
        auto* Side = Factions.GetFactionMutable(Faction);
        if (!Side || !Side->bHasEconomy) return false;
        Side->Reserves.Food = Food;
        Side->bFamineActive = bFamine;
        Factions.CommitWrites();
        return true;
    }

    /** How willing somebody is to take what belongs to others. */
    void SetGreed(const FThinker& Npc, float Greed) const {
        Read<FMythicPersonalityFragment>(Npc).VentWeights[static_cast<int32>(EMythicVentChannel::Exploit)] = Greed;
    }

    UMythicItemInstance* Make(const TCHAR* File, int32 Count) const {
        return Fixture.World->GetSubsystemChecked<UMythicLootManagerSubsystem>()->Create(FStorageStudy::LoadItem(File), Count, nullptr, 1);
    }

    FMythicEntityId Drop(const TCHAR* File, int32 Count, const FVector& Offset) const {
        auto* Item = Make(File, Count);
        const auto Id = Item ? Fixture.Living->GetWorldItems()->Drop(*Item, *Middle + Offset, nullptr) : FMythicEntityId();
        if (Item) Item->Destroy();
        return Id;
    }

    FMythicEntityId Place(UMythicSiteComponent& Settings, uint32 Number, const TCHAR* Look, const FVector& Offset) {
        Kept.Emplace(&Settings);
        Settings.Identity = TSoftObjectPtr<UMythicEntityIdentityDefinition>(
            FSoftObjectPath(FString::Printf(TEXT("/Game/Mythic/World/Entity/Identity/%s.%s"), Look, Look)));
        FMythicSiteSpot Spot;
        Spot.Id = FGuid(Number, 0, 0, 176);
        Spot.Pose = FTransform(*Middle + Offset);
        Spot.Anchor = Spot.Pose.GetLocation();
        return Fixture.Living->GetSites()->Add(Settings, Spot) ? UMythicWorldSites::MakeId(Spot.Id) : FMythicEntityId();
    }

    /** A chest that is known to hold food. */
    FMythicEntityId PlaceFood(uint32 Number, const FGameplayTag& Owner, const FVector& Offset) {
        auto* Chest = NewObject<UMythicStorageComponent>();
        auto* Table = NewObject<UMythicLootTable>(Chest);
        Table->DropChance = 1.f;
        auto& Row = Table->Entries.AddDefaulted_GetRef();
        Row.Item = FStorageStudy::LoadItem(FoodFile);
        Row.OverrideDropChance = 1.f;
        Chest->Stock.Tables = {Table};
        Chest->OpenAction = LoadErrandAction(TEXT("Open"));
        Chest->Slots = FStorageStudy::MakeSlots(*Chest, 4);
        if (Owner.IsValid()) Chest->Ownership = {EMythicPropertyOf::Faction, Owner};
        const auto Id = Place(*Chest, Number, TEXT("DA_Identity_Chest"), Offset);
        auto* Goods = Id.IsValid() ? Fixture.Living->GetStorage()->Open(Id) : nullptr;
        if (!Goods || Goods->IsEmpty()) return {};
        Goods->PutAwayIfUnused();
        return Id;
    }

    int32 Count(const FThinker& Npc, const TCHAR* File) const {
        int32 Total = 0;
        for (const auto& Stack : FMythicResidentPack::Read(*Fixture.Living, Npc.Id)) {
            if (Stack.Definition == FStorageStudy::LoadItem(File)) Total += Stack.Quantity;
        }
        return Total;
    }

    /** Lets everybody think and act for a while. Reaches says whether somebody gets to where they are heading. */
    void Live(double Seconds, TFunctionRef<bool(const FThinker&)> Reaches) const {
        const auto& Actions = *Fixture.Living->GetWorldActions();
        for (double Passed = 0.; Passed < Seconds; ++Passed) {
            Fixture.Step(1.);
            Fixture.AdvanceTo(UMythicClockSubsystem::Now(*Fixture.World));
            // They choose once they know what the walls hide.
            FMythicErrandTestAccess::Think(Brain);
            Fixture.FinishSightLines(*Fixture.World);
            FMythicErrandTestAccess::Choose(Brain);
            for (const auto& Npc : Everyone) {
                auto Goal = Actions.FindClaimedPlace(Npc.Id);
                // A place that is only remembered cannot be claimed.
                const auto& Agent = Read<FMythicNpcAgentFragment>(Npc);
                if (!Goal && Agent.bErrand && Agent.bTravel) Goal = Agent.Destination;
                if (Goal && Reaches(Npc)) Read<FTransformFragment>(Npc).GetMutableTransform().SetLocation(*Goal);
            }
        }
    }

    void Live(double Seconds) const {
        Live(Seconds, [](const FThinker&) { return true; });
    }

    FMythicNpcTestWorld& Fixture;
    FMythicErrandTuning& Tuning;
    TGuardValue<FMythicErrandTuning> Restore;
    UMythicCognitiveBrainSubsystem& Brain;
    FMythicFactionId Faction;
    TOptional<FVector> Middle;
    TArray<FThinker> Everyone;
    TArray<TStrongObjectPtr<UMythicSiteComponent>> Kept;
};
}
#endif
