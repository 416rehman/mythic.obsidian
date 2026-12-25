#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "GameFramework/Pawn.h"
#include "Itemization/Conversion/ConversionSubsystem.h"
#include "Itemization/Inventory/InventoryProfile.h"
#include "Itemization/Inventory/InventorySlotDefinition.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/ItemizationSubsystem.h"
#include "Itemization/Storage/MythicContainerComponent.h"
#include "Itemization/Storage/MythicContainerInventory.h"
#include "Itemization/Storage/MythicWorldStorage.h"
#include "Misc/AutomationTest.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/Sites/MythicWorldSites.h"

/** A world with one container that has no actor, and players standing beside it. */
class FStorageStudy {
public:
    explicit FStorageStudy(FAutomationTestBase &InTest) : Test(InTest) {}

    ~FStorageStudy() {
        if (Game.IsValid()) DestroyOwnedAbilityTestWorld(Game.Get());
    }

    bool Start() {
        Game.Reset(NewObject<UGameInstance>(GEngine));
        Game->InitializeStandalone();
        World = Game->GetWorld();
        if (!Test.TestTrue(TEXT("an authoritative world"), World && World->SetGameMode(FURL()))) return false;
        World->InitializeActorsForPlay(FURL());
        Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
        return Test.TestTrue(TEXT("a running Living World"), Living && Living->IsSystemActive());
    }

    bool IsReady() const {
        return Game->GetSubsystem<UItemizationSubsystem>()->AreItemCreationClosuresPrewarmed()
            && Game->GetSubsystem<UConversionSubsystem>()->AreRecipesReady();
    }

    /** Lets time pass. The clock runs what is due only as fast as the simulation, on its own thread, keeps up. */
    void Wait(double Seconds) const {
        auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
        const double End = Clock->GetWorldTime() + Seconds;
        bool bReached = false;
        Clock->Restore(End);
        uint64 Reached = Clock->ScheduleAt(End, FSimpleDelegate::CreateLambda([&bReached] { bReached = true; }));
        for (int32 Step = 0; Step < 2000 && !bReached; ++Step) {
            World->Tick(LEVELTICK_All, 0.f);
            FPlatformProcess::Sleep(0.f);
        }
        Clock->Cancel(Reached);
        Test.TestTrue(TEXT("the time passes"), bReached);
    }

    /** Puts a container into the world. Name is its public identity. */
    bool Place(UMythicContainerComponent &Container, const TCHAR *Name, int32 SlotCount) {
        World->BeginPlay();
        Settings.Reset(&Container);
        Container.Identity = TSoftObjectPtr<UMythicEntityIdentityDefinition>(
            FSoftObjectPath(FString::Printf(TEXT("/Game/Mythic/World/Entity/Identity/%s.%s"), Name, Name)));
        Container.Slots = MakeSlots(Container, SlotCount);
        FMythicSiteSpot Spot;
        Spot.Id = FGuid::NewGuid();
        Spot.Pose = FTransform(FVector(35000., 42000., 15000.));
        Spot.Anchor = Spot.Pose.GetLocation() + FVector(0., 0., 80.);
        Id = UMythicWorldSites::MakeId(Spot.Id);
        return Test.TestTrue(TEXT("the container is a site"), Living->GetSites()->Add(Container, Spot));
    }

    AMythicPlayerController *Join(int32 BagSlots = 2, const FGuid &Character = FGuid::NewGuid()) const {
        auto *Player = World->SpawnActor<AMythicPlayerController>();
        auto *State = Player->GetPlayerState<AMythicPlayerState>();
        State->SetPersistentCharacterId(Character.ToString());
        State->AuthoritySetPersistentEntityId(FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::PlayerCharacter, Character));
        auto *Pawn = World->SpawnActor<APawn>();
        auto *Body = NewObject<USceneComponent>(Pawn);
        Pawn->SetRootComponent(Body);
        Body->RegisterComponent();
        Pawn->SetActorLocation(Living->GetSites()->Find(Id)->Pose.GetLocation() + FVector(100., 0., 0.));
        Player->Possess(Pawn);
        auto *Bag = Player->GetInventoryView()[0];
        Bag->InventoryProfile = MakeSlots(*Bag, BagSlots);
        Bag->InitializeSlots();
        return Player;
    }

    UMythicContainerInventory *Open(AMythicPlayerController &Player) const {
        auto *Goods = Living->GetStorage()->Open(Id, Player.GetPlayerState<AMythicPlayerState>()->GetPersistentEntityId());
        return Goods && Player.OpenContainer(*Goods) ? Goods : nullptr;
    }

    /** Puts a stack in the player's bag. */
    UMythicItemInstance *Give(AMythicPlayerController &Player, const TCHAR *Path, int32 Quantity = 1) const {
        auto *Bag = Player.GetInventoryView()[0];
        FMythicCreateItemRequest Request;
        Request.ItemDefinition = LoadItem(Path);
        Request.OwningActor = Bag->GetOwner();
        Request.Quantity = Quantity;
        const auto Created = Game->GetSubsystem<UMythicItemFactorySubsystem>()->CreateItemReady(Request);
        auto *Item = Created.IsSuccess() ? Created.Item.Get() : nullptr;
        return Item && Bag->AddToAnySlot(Item) > 0 ? Item : nullptr;
    }

    const UMythicWorldStorage::FRecord *Record() const { return Living->GetStorage()->FindRecord({Id}); }

    static UInventoryProfile *MakeSlots(UObject &Outer, int32 Count) {
        auto *Profile = NewObject<UInventoryProfile>(&Outer);
        FInventoryProfileEntry Entry;
        Entry.SlotDefinition = NewObject<UInventorySlotDefinition>(Profile);
        Entry.Count = Count;
        FInventorySlotGroup Group;
        Group.Slots.Add(Entry);
        Profile->SlotGroups.Add(FGameplayTag::RequestGameplayTag(TEXT("Inventory.Group.Inv.Equipment")), Group);
        return Profile;
    }

    static UItemDefinition *LoadItem(const TCHAR *Path) { return LoadObject<UItemDefinition>(nullptr, Path); }

    FAutomationTestBase &Test;
    TStrongObjectPtr<UGameInstance> Game;
    TStrongObjectPtr<UMythicContainerComponent> Settings;
    UWorld *World = nullptr;
    UMythicLivingWorldSubsystem *Living = nullptr;
    FMythicEntityId Id;
};

/** Runs a check once items can be created. */
class FRunWhenItemsLoad final : public IAutomationLatentCommand {
public:
    FRunWhenItemsLoad(TSharedRef<FStorageStudy> InStudy, TFunction<void(FStorageStudy &)> InCheck)
        : Study(InStudy), Check(MoveTemp(InCheck)) {}

    virtual bool Update() override {
        if (Study->IsReady()) {
            Check(*Study);
            return true;
        }
        const bool bLate = GetCurrentRunTime() > 60.;
        if (bLate) Study->Test.AddError(TEXT("the items never became ready"));
        return bLate;
    }

private:
    TSharedRef<FStorageStudy> Study;
    TFunction<void(FStorageStudy &)> Check;
};

#endif
