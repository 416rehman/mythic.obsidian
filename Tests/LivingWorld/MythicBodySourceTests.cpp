#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

#include "AI/NPCs/MythicNpcHusk.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Itemization/Inventory/Fragments/Passive/PlaceableFragment.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Conversion/MythicConversionStation.h"
#include "Itemization/Vendor/MythicVendor.h"
#include "Itemization/Vendor/ViewModels/VendorViewModels.h"
#include "Itemization/MythicLootSettings.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/ItemizationSubsystem.h"
#include "Itemization/Placeable/MythicPlacementPreview.h"
#include "Mass/Processors/MythicHusbandryProcessor.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicPopulationSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "System/MythicAssetManager.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "NavigationSystem.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassEntitySubsystem.h"
#include "Replication/MythicMassViewers.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicDirectorSettings.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/LivingWorld/Encounters/EncounterDirector.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"

namespace {
class FWaitForSheepfold final : public IAutomationLatentCommand {
public:
    explicit FWaitForSheepfold(FAutomationTestBase& InTest) : Test(InTest) {}

    bool Update() override {
        if (FPlatformTime::Seconds() >= Deadline) {
            Test.AddError(FString::Printf(TEXT("Sheepfold timed out waiting for %s"), Waiting));
            return true;
        }
        for (const auto& Context : GEngine->GetWorldContexts()) {
            UWorld* World = Context.World();
            if (Context.WorldType != EWorldType::Game || !World || !World->HasBegunPlay() || !World->IsNetMode(NM_Standalone)) continue;
            auto* Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
            if (!Living || !Living->IsSystemActive()) continue;
            for (const auto& Viewer : FMythicMassViewers::Read(*World).All()) {
                APawn* Pawn = Viewer.Pawn.Get();
                if (!Viewer.bTracksBody || Viewer.bLoading || !Pawn || !Pawn->GetActorEnableCollision()) continue;
                auto* Keeper = Cast<AMythicPlayerController>(Pawn->GetController());
                if (!Keeper || !Keeper->GetPlayerState<AMythicPlayerState>()) continue;
                return Check(*World, *Living, *Keeper, *Pawn);
            }
        }
        return false;
    }

private:
    FAutomationTestBase& Test;
    const double Deadline = FPlatformTime::Seconds() + 90.;
    const TCHAR* Waiting = TEXT("a grounded keeper");
    bool bMoved = false;
    bool bBought = false;
    bool bQueued = false;

    bool ObtainKit(UWorld& World, AMythicPlayerController& Keeper, APawn& Pawn, UMythicInventoryComponent& Bag,
                   UItemDefinition& Writ, UItemDefinition& Oats) {
        if (bQueued) {
            Waiting = TEXT("delivery of the crafted kit");
            return false;
        }
        if (!bBought) {
            Waiting = TEXT("village trade goods");
            TActorIterator<AMythicVendor> Merchant(&World);
            if (!Merchant) return false;
            auto* Vendor = *Merchant;
            auto* Stock = Vendor->GetContainerInventory();
            if (!Stock || !Stock->GetItemCount(&Writ)) return false;
            for (const auto& Entry : UMythicLootSettings::Get().StartingLoadout) {
                if (!Test.TestTrue(TEXT("A new player receives each configured supply once"), Entry.Definition.IsValid() &&
                    Bag.GetAllSlots().ContainsByPredicate([&](const auto& Slot) {
                        const auto* Item = Slot.SlottedItemInstance.Get();
                        return Item && Item->GetItemDefinition() == Entry.Definition.Get() && Item->GetStacks() == Entry.Quantity
                            && (!Entry.Equipment.IsValid() || Slot.GroupTag == Entry.Equipment);
                    }))) return true;
            }
            const auto Counter = Vendor->GetActorLocation() + FVector(155., 45., 95.);
            if (!Pawn.TeleportTo(Counter, (Vendor->GetActorLocation() - Counter).Rotation(), false, true)) return false;
            IMythicInteractable::Execute_OnPrimaryInteract(Vendor, &Pawn);
            const int32 Listing = Stock->GetAllSlots().IndexOfByPredicate([&Writ](const auto& Slot) {
                return Slot.SlottedItemInstance && Slot.SlottedItemInstance->GetItemDefinition() == &Writ;
            });
            const int32 Pocket = Bag.GetAllSlots().IndexOfByPredicate([](const auto& Slot) { return Slot.IsEmptyPickupSlot(); });
            if (!Test.TestTrue(TEXT("The keeper can inspect the goods"), Vendor->Server_IsOpener(&Keeper)
                && Listing != INDEX_NONE && Pocket != INDEX_NONE)) return true;
            Keeper.ServerMoveItemBetweenInventories(Stock, Listing, &Bag, Pocket);
            if (!Test.TestNull(TEXT("Opening a shop never permits a free transfer"), Bag.GetItem(Pocket))) return true;
            auto* Menu = UVendorMenuVM::CreateVendorMenuVM(&Keeper);
            auto Buy = [&](FName Name, int32 Count) {
                Menu->RefreshFromVendor(Vendor, &Keeper);
                for (const auto& Line : Menu->GetStockLines()) {
                    const auto* Item = Stock->GetItem(Line->GetSlotIndex());
                    auto* Definition = Item ? Item->GetItemDefinition() : nullptr;
                    if (!Definition || Definition->GetFName() != Name) continue;
                    const int32 Before = Bag.GetItemCount(Definition);
                    const int32 Cost = Vendor->GetBuyPriceForSlot(Line->GetSlotIndex(), Count, &Keeper);
                    const int32 Wallet = Keeper.GetCarriedCurrency();
                    if (Line->GetQuantity() == Count && Line->GetCanBuyAll()) Line->RequestBuyAll();
                    else for (int32 Unit = 0; Unit < Count; ++Unit) Line->RequestBuy(1);
                    return Bag.GetItemCount(Definition) == Before + Count && Keeper.GetCarriedCurrency() == Wallet - Cost;
                }
                return false;
            };
            if (!Test.TestTrue(TEXT("The starting purse buys building materials, two sheep and feed through the trader"),
                Buy(TEXT("Wood"), 16) && Buy(TEXT("PlantFiber"), 6) && Buy(Writ.GetFName(), 2) && Buy(Oats.GetFName(), 3))) return true;
            Keeper.ServerCloseContainer(Vendor);
            Test.TestFalse(TEXT("Closing removes stock access"), Vendor->Server_IsOpener(&Keeper));
            bBought = true;
        }
        Waiting = TEXT("the village workbench");
        for (TActorIterator<AMythicConversionStation> It(&World); It; ++It) {
            auto* Menu = NewObject<UConversionStationVM>(&Keeper);
            Menu->InitializeForStation(It->GetConversionComponent(), &Keeper);
            const auto Recipe = FGameplayTag::RequestGameplayTag(TEXT("Itemization.Recipe.Sheepfold"));
            const auto* Match = Menu->GetRecipes().FindByPredicate([Recipe](const auto& Row) {
                return Row->GetRecipeId() == Recipe;
            });
            if (!Match) {
                Menu->Close();
                continue;
            }
            if (!Test.TestTrue(TEXT("A new keeper can craft the kit without an unlock"), (*Match)->GetCanCraft())) return true;
            const FVector Bench = It->GetActorLocation() + FVector(-15., 148., 90.);
            if (!Pawn.TeleportTo(Bench, (It->GetActorLocation() - Bench).Rotation(), false, true)) return false;
            Keeper.ServerOpenConversionStation(*It);
            Menu->SelectRecipe(Recipe);
            Menu->RequestStartSelected();
            Menu->Close();
            bQueued = true;
            return false;
        }
        return false;
    }

    bool Check(UWorld& World, UMythicLivingWorldSubsystem& Living, AMythicPlayerController& Keeper, APawn& Pawn) {
        auto* Items = World.GetGameInstance()->GetSubsystem<UItemizationSubsystem>();
        auto* Stock = Living.GetDomesticPopulation();
        Waiting = TEXT("shipped inventory data");
        if (!Items || !Stock) return false;
        auto Definition = [Items](FName Name) {
            return Items->GetItemDefinition(FPrimaryAssetId(UMythicAssetManager::ItemDefinitionType, Name));
        };
        auto* Kit = Definition(TEXT("Sheepfold"));
        auto* Writ = Definition(TEXT("SheepWrit"));
        auto* Oats = Definition(TEXT("FeedOats"));
        auto* Bag = Kit ? Keeper.GetInventoryForItemDefinition(Kit) : nullptr;
        if (!Kit || !Bag || !Writ || !Oats) return false;
        if (!Bag->GetItemCount(Kit)) return ObtainKit(World, Keeper, Pawn, *Bag, *Writ, *Oats);
        if (!Test.TestTrue(TEXT("The bench produced exactly one kit"), bQueued && Bag->GetItemCount(Kit) == 1)) return true;
        // A real grass clearing east of the IslandMap arrival, outside the trading yard.
        const FVector Gate(-5385., -28180., -13567.6);
        const FVector Stand(-5620., -28180., -13486.);
        if (!bMoved) {
            Waiting = TEXT("streaming at the pasture");
            bMoved = Pawn.TeleportTo(Stand, (Gate - Stand).Rotation(), false, true);
            return false;
        }
        FHitResult Ground;
        const FVector Height = FVector::UpVector * 100.;
        if (!World.LineTraceSingleByChannel(Ground, Gate + Height, Gate - Height, ECC_Visibility)) return false;
        const auto* Navigation = FNavigationSystem::GetCurrent<UNavigationSystemV1>(&World);
        FNavLocation Pasture;
        const auto Center = Gate + FVector::ForwardVector * UMythicPopulationSettings::Get().PenRadius;
        if (!Navigation || !Navigation->ProjectPointToNavigation(Center, Pasture, FVector(100.))) return false;
        FVector Eye;
        FRotator Aim;
        Pawn.GetActorEyesViewPoint(Eye, Aim);
        Aim = (Ground.ImpactPoint - Eye).Rotation();
        Keeper.SetControlRotation(Aim);
        const auto* Kind = Living.FindKind(FGameplayTag::RequestGameplayTag(TEXT("Npc.Kind.Sheep")));
        const auto& Policy = UMythicPopulationSettings::Get();
        if (!Test.TestTrue(TEXT("The farm has all four services and a product"), Kind && Kind->Husbandry.Produce
            && Policy.FeedAction.IsValid() && Policy.CollectAction.IsValid() && Policy.StockAction.IsValid()
            && Policy.BreedAction.IsValid())) return true;

        int32 Slot = 0;
        while (Slot < Bag->GetNumSlots() && (!Bag->GetItem(Slot) || Bag->GetItem(Slot)->GetItemDefinition() != Kit)) ++Slot;
        if (!Test.TestTrue(TEXT("The kit has its own slot"), Slot < Bag->GetNumSlots())) return true;
        const auto Owner = Keeper.GetPlayerState<AMythicPlayerState>()->GetPersistentEntityId();
        Keeper.ServerDeployPlaceable(Bag, Slot, FGuid::NewGuid(), Aim.Vector());
        if (!Test.TestTrue(TEXT("A stale confirmation cannot spend a replacement kit"),
            Bag->GetItem(Slot) && Stock->CountSites(Owner) == 0)) return true;
        FMythicPlacementPreview Preview;
        if (!Test.TestTrue(TEXT("Preview starts with a real carried item"), Preview.Begin(Keeper, *Bag, Slot))) return true;
        auto& Manager = World.GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
        {
            const auto Processing = Manager.NewProcessingScope();
            Preview.Update(Keeper, true);
            Test.TestTrue(TEXT("Input during a Mass phase leaves the kit untouched until flush"),
                !Preview.IsActive() && Bag->GetItem(Slot) && Stock->CountSites(Owner) == 0);
        }
        Manager.FlushCommands();
        UMythicDomesticPopulation::FCheckpoint Snapshot;
        if (!Test.TestTrue(TEXT("Confirm spends one kit and registers its gate"),
            !Bag->GetItem(Slot) && Stock->CaptureCheckpoint(Snapshot) && Snapshot.Sites.Num() == 1)) return true;
        const auto& Site = Snapshot.Sites[0];
        auto* Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
        const auto* View = Views->Find(Stock->Presentation(Site.Id));
        if (!Test.TestTrue(TEXT("The keeper owns the visible gate at the preview pose"),
            Site.Owner == Owner && Site.Gate.GetLocation().Equals(Ground.ImpactPoint, 2.) && View && View->Frame.IsSite())) return true;
        const auto Subject = View->Frame.Instance;
        const auto Act = [&](const UMythicContextActionDefinition* Action) {
            TArray<FMythicContextActionOffer> Offers;
            IMythicContextActionProvider::Execute_GatherContextActions(Stock, &Keeper, Subject, Offers);
            const auto* Row = Offers.FindByPredicate([Action](const auto& Offer) {
                return Offer.Definition == Action && Offer.Availability == EMythicContextActionAvailability::Available;
            });
            FGameplayTag Failure;
            if (!Row || !IMythicContextActionProvider::Execute_ExecuteContextAction(Stock, &Keeper, Subject,
                Action->ActionTag, Row->SourceRevision, Failure)) return false;
            return !IMythicContextActionProvider::Execute_CanExecuteContextAction(Stock, &Keeper, Subject,
                Action->ActionTag, Row->SourceRevision, Failure);
        };
        if (!Test.TestTrue(TEXT("Two writs admit two sheep on real navigation"),
            Act(Policy.StockAction.Get()) && Act(Policy.StockAction.Get()) && Stock->Members(Site.Id).Num() == 2)) return true;
        if (!Test.TestTrue(TEXT("Two fed sheep yield one offspring, each consumed offer goes stale"),
            Act(Policy.FeedAction.Get()) && Act(Policy.FeedAction.Get()) && Act(Policy.BreedAction.Get())
            && Stock->Members(Site.Id).Num() == 3 && !Act(Policy.BreedAction.Get()) && Act(Policy.FeedAction.Get()))) return true;
        for (const auto Member : Stock->Members(Site.Id)) {
            Test.TestFalse(TEXT("Grazing uses no pawn"), Living.FindEmbodiedActor(Member) != nullptr);
            auto& Production = Manager.GetFragmentDataChecked<FMythicHusbandryFragment>(Member);
            UMythicHusbandryProcessor::Accrue(Production, Kind->Husbandry, Production.FedUntilTime,
                GetDefault<UMythicWorldSimulationSettings>()->Breeding);
        }
        auto* Fleece = Kind->Husbandry.Produce.Get();
        const auto* Pack = Keeper.GetInventoryForItemDefinition(Fleece);
        Test.TestTrue(TEXT("Fleece reaches the inventory exactly once"), Act(Policy.CollectAction.Get()) && !Act(Policy.CollectAction.Get())
            && Pack && Pack->GetAllSlots().ContainsByPredicate([Fleece](const auto& Entry) {
                return Entry.SlottedItemInstance && Entry.SlottedItemInstance->GetItemDefinition() == Fleece;
            }));
        return true;
    }
};

class FWaitForRaidRetirement final : public IAutomationLatentCommand {
public:
    explicit FWaitForRaidRetirement(FAutomationTestBase& InTest) : Test(InTest) {}

    bool Update() override {
        if (FPlatformTime::Seconds() >= Deadline) {
            Test.AddError(FString::Printf(TEXT("Timed out waiting for %s on the island"), WaitingFor));
            return Finish();
        }
        for (const auto& Context : GEngine->GetWorldContexts()) {
            UWorld* World = Context.World();
            if (Context.WorldType == EWorldType::Game && World && World->HasBegunPlay() && World->IsNetMode(NM_Standalone)) {
                return CheckRaid(*World);
            }
        }
        return false;
    }

private:
    FAutomationTestBase& Test;
    const double Deadline = FPlatformTime::Seconds() + 90.;
    const TCHAR* WaitingFor = TEXT("a standalone world");
    TWeakObjectPtr<APlayerController> Controller;
    TWeakObjectPtr<APawn> Target;
    int32 Attempts = 0;
    FMassEntityHandle Member;
    FMythicEntityId Id;

    bool Finish() {
        if (Controller.IsValid() && Target.IsValid() && !Controller->GetPawn()) Controller->Possess(Target.Get());
        return true;
    }

    bool CheckRaid(UWorld& World) {
        auto* Director = World.GetSubsystem<UMythicEncounterDirector>();
        auto* Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
        auto* Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
        auto* Mass = World.GetSubsystem<UMassEntitySubsystem>();
        WaitingFor = TEXT("the authority and navigation");
        if (!Director || !Living || !Living->IsSystemActive() || !Views || !Mass) return false;
        auto& Manager = Mass->GetMutableEntityManager();
        const auto& Raid = UMythicDirectorSettings::Get().FarmRaids;
        if (!Member.IsSet()) {
            WaitingFor = TEXT("a grounded player");
            for (const auto& Viewer : FMythicMassViewers::Read(World).All()) {
                if (!Viewer.bTracksBody || Viewer.bLoading || !Viewer.Pawn.IsValid() || !Viewer.Pawn->GetActorEnableCollision()) continue;
                Target = Viewer.Pawn;
                const auto* Player = Target->FindComponentByClass<UMythicEntityPresentationComponent>();
                if (!Player || !Player->GetAuthorityEntityId().IsValid()) return false;
                WaitingFor = TEXT("a concealed raid site");
                const auto Arrival = Director->RequestEncounter({Raid.RaidNPCType, Target->GetActorLocation(),
                    Raid.MinSpawnDistance, Raid.MaxSpawnDistance, Target.Get(), 1, Attempts++});
                if (!Arrival.Lead.IsSet()) return false;
                FMythicPlacementParams Placement;
                MythicPlacement::SetCapsuleDimensions(Living->GetRoleBodyClass(), Placement);
                Placement.CellCenterXY = Arrival.Location;
                Placement.ScatterRadius = 0.f;
                Placement.ReachableGoal = Target->GetActorLocation();
                FTransform Site;
                Test.TestTrue(TEXT("The concealed site has a complete route to the report"),
                    MythicPlacement::FindValidSpawn(&World, Placement, Site));
                Placement.ReachableGoal = Placement.CellCenterXY + FVector::UpVector * HALF_WORLD_MAX;
                Test.TestFalse(TEXT("The same site cannot dispatch to an unreachable goal"),
                    MythicPlacement::FindValidSpawn(&World, Placement, Site));
                Member = Arrival.Lead;
                const auto& Record = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Member);
                Id = Record.GetEntityId();
                const auto* Identity = Living->GetPersistentNPCRegistry()->FindIdentityRecord(Id);
                const auto* Fight = Manager.GetFragmentDataPtr<FMythicNpcFightFragment>(Member);
                Test.TestTrue(TEXT("The raider has a Mass record, role, faction and encounter origin"),
                    Identity && Identity->Provenance == EMythicEntityIdentityProvenance::Encounter && Record.GetRoleTag().IsValid()
                    && Record.GetFaction().IsValid() && Manager.DoesEntityHaveElement<FMythicEncounterEntityTag>(Member));
                Test.TestTrue(TEXT("One ordered attacker, one public body and no pawn"),
                    Fight && Fight->Focus == Player->GetAuthorityEntityId() && Fight->bOrdered && Fight->Reach > 0.f
                    && Views->Find(Member) && !Living->FindEmbodiedActor(Member)
                    && Director->CountPursuers(Raid.RaidNPCType, Target.Get()) == 1);
                return false;
            }
            return false;
        }
        if (!Controller.IsValid()) {
            WaitingFor = TEXT("contact with the raider");
            if (!Test.TestTrue(TEXT("The dispatch survives until contact"), Manager.IsEntityActive(Member))) return Finish();
            auto* Host = Living->FindHusk(Member);
            if (!Host) return false;
            Test.TestTrue(TEXT("The combat lease belongs to this raider"),
                Host->GetEntityId() == Id && Host->GetMassSource() == Member && Views->Find(Member) && !Living->FindEmbodiedActor(Member));
            if (!Test.TestTrue(TEXT("The target remains present until contact"), Target.IsValid())) return Finish();
            Controller = Cast<APlayerController>(Target->GetController());
            if (!Test.TestTrue(TEXT("The target is a possessed player"), Controller.IsValid())) return Finish();
            Controller->UnPossess();
            return false;
        }
        WaitingFor = TEXT("retirement after losing the target");
        if (Director->CountPursuers(Raid.RaidNPCType) || Living->HasHuskDemand(Member) || Views->Find(Member)
            || (Manager.IsEntityActive(Member) && Manager.DoesEntityHaveElement<FMythicEncounterEntityTag>(Member))) return false;
        Test.TestFalse(TEXT("The player lost a pursuer without killing it"), Living->GetPersistentNPCRegistry()->IsPermaDead(Id));
        Test.TestFalse(TEXT("No body or reservation remains"), Living->FindEmbodiedActor(Member) || Living->FindHusk(Member));
        return Finish();
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicKeeperActions, "Mythic.Mass.Bodies.KeeperActions",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FMythicKeeperActions::RunTest(const FString&) {
    ADD_LATENT_AUTOMATION_COMMAND(FWaitForSheepfold(*this));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSurvivorsRelease, "Mythic.Mass.Bodies.SurvivorsRelease",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FMythicSurvivorsRelease::RunTest(const FString&) {
    ADD_LATENT_AUTOMATION_COMMAND(FWaitForRaidRetirement(*this));
    return true;
}
#endif
