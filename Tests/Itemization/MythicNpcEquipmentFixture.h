#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/Itemization/MythicTestItemCatalog.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"

class AMythicPlayerState;
enum class EMythicInventorySlotDomain : uint8;
class UMythicInventoryComponent;
class UMythicItemInstance;
struct FMythicInventorySlotEntry;

/** Rewrites what an NPC owns, as a saved game would hold it. */
struct FMythicResidentInventoryEdit {
    static bool Apply(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id,
        TFunctionRef<bool(TArrayView<FMythicInventorySlotEntry>)> Edit);
};

namespace MythicNpcPossessionTests {

AMythicPlayerState *CreateWearer(FAutomationTestBase &Test, UWorld *World);
int32 FindSlot(const UMythicInventoryComponent &Inventory, UMythicItemInstance &Item, EMythicInventorySlotDomain Domain);

UMythicItemInstance *CreateGift(UGameInstance &Game, AActor &Owner, uint64 Seed = 0);

struct FGuard {
    FMythicNpcSpawn NpcRow;
    FMassEntityHandle Entity;

    bool Spawn(UMythicLivingWorldSubsystem &Living, const FVector &Location);
    /** The item becomes the guard's only belonging and leaves its previous owner. */
    bool Carry(UMythicLivingWorldSubsystem &Living, UMythicItemInstance &Item) const;
    bool Die(UMythicLivingWorldSubsystem &Living, FGuid Incident) const;
};

class FWaitForCatalog final : public IAutomationLatentCommand {
    using FExercise = void (*)(FAutomationTestBase &, UGameInstance &);
    FAutomationTestBase &Test;
    TStrongObjectPtr<UGameInstance> Game;
    FMythicTestItemCatalog Catalog;
    FExercise Exercise;
public:
    FWaitForCatalog(FAutomationTestBase &InTest, FExercise InExercise)
        : Test(InTest), Game(NewObject<UGameInstance>(GEngine)), Exercise(InExercise) {
        Game->InitializeStandalone();
    }
    virtual bool Update() override {
        if (!Catalog.RunWhenReady(Test, *Game, [&] { Exercise(Test, *Game); })) return false;
        DestroyOwnedAbilityTestWorld(Game.Get());
        return true;
    }
};
}
#endif
