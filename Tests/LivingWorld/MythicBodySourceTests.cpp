#if WITH_DEV_AUTOMATION_TESTS && !UE_SERVER
#include "Misc/AutomationTest.h"

#include "Tests/Combat/MythicMassHit.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "PrimaryGameLayout.h"
#include "Widgets/CommonActivatableWidgetContainer.h"
#include "UI/Widgets/MythicVendorMenuWidget.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/LivingWorld/Acquaintance/MythicAcquaintanceComponent.h"
#include "World/LivingWorld/Spawn/DesignerSpawnerRegistry.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Input/MythicControlsComponent.h"
#include "Input/MythicPlayerInput.h"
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
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicPopulationSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "System/MythicAssetManager.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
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
#include "Itemization/Inventory/MythicResidentGear.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "World/Sites/MythicWorldSites.h"

namespace {
class FWaitForIslandPlayer : public IAutomationLatentCommand {
public:
    explicit FWaitForIslandPlayer(FAutomationTestBase& InTest) : Test(InTest) {}

    bool Update() override {
        if (FPlatformTime::Seconds() >= Deadline) {
            Test.AddError(FString::Printf(TEXT("Timed out waiting for %s on the island"), Waiting));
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

protected:
    FAutomationTestBase& Test;
    const double Deadline = FPlatformTime::Seconds() + 90.;
    const TCHAR* Waiting = TEXT("a grounded visitor");
    virtual bool Check(UWorld& World, UMythicLivingWorldSubsystem& Living, AMythicPlayerController& Player, APawn& Pawn) = 0;

    static UMythicVendorMenuWidget* ActiveTradeMenu(AMythicPlayerController& Visitor) {
        auto* Layout = UPrimaryGameLayout::GetPrimaryGameLayout(&Visitor);
        auto* Layer = Layout ? Layout->GetLayerWidget(FGameplayTag::RequestGameplayTag(TEXT("UI.Layer.Menu"))) : nullptr;
        auto* Menu = Layer ? Cast<UMythicVendorMenuWidget>(Layer->GetActiveWidget()) : nullptr;
        return Menu && Menu->IsActivated() ? Menu : nullptr;
    }

    static bool Approach(AMythicVendor& Vendor, APawn& Pawn) {
        const auto Counter = Vendor.GetActorLocation() + Vendor.GetActorForwardVector() * 155.
            + FVector::UpVector * Pawn.GetSimpleCollisionHalfHeight();
        return Pawn.TeleportTo(Counter, (Vendor.GetActorLocation() - Counter).Rotation(), false, true);
    }
};

class FWaitForIslandSwing final : public FWaitForIslandPlayer {
public:
    using FWaitForIslandPlayer::FWaitForIslandPlayer;

private:
    FMythicEntityPresentationInstance Target;
    uint8 Before = 0;
    double ReadyAt = 0.;
    bool bClicked = false;

    bool Check(UWorld& World, UMythicLivingWorldSubsystem& Living, AMythicPlayerController& Player, APawn& Pawn) override {
        const auto* Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
        auto* Input = Cast<UMythicPlayerInput>(Player.PlayerInput);
        const auto* Controls = Player.FindComponentByClass<UMythicControlsComponent>();
        if (!Views || !Input || !Controls) return false;
        const double Now = World.GetTimeSeconds();
        if (!Target.IsValid()) {
            Waiting = TEXT("a Mass practice target");
            for (const auto& [Entity, View] : Views->GetViews()) {
                const auto& Frame = View.Frame;
                if (Frame.Presentation != EMythicMassPresentation::Target || !Frame.Vitality) continue;
                const auto Facing = Player.GetControlRotation().GetNormalized();
                const FRotator Yaw(0., Facing.Yaw, 0.);
                const float Reach = Frame.ContactRadius + Pawn.GetSimpleCollisionRadius() + 15.f;
                const FVector Origin = Frame.Motion.Location - Yaw.Vector() * Reach;
                FHitResult Hit;
                const auto Lift = FVector::UpVector * Pawn.GetSimpleCollisionHalfHeight();
                if (!World.LineTraceSingleByObjectType(Hit, Origin + Lift, Origin - Lift, FCollisionObjectQueryParams(ECC_WorldStatic))
                    || !Pawn.TeleportTo(Hit.ImpactPoint + Lift + FVector::UpVector * 3., Yaw, false, true)) continue;
                Target = Frame.Instance;
                Before = Frame.Vitality;
                ReadyAt = Now + .5;
                break;
            }
            return false;
        }
        if (Now < ReadyAt) return false;
        const auto Entity = Views->Resolve(Target);
        const auto* View = Views->Find(Entity);
        if (!Test.TestNotNull(TEXT("The same target remains in the bubble"), View)) return true;
        if (!bClicked) {
            // A short click can deliver both edges before the next input pass.
            Input->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftMouseButton, IE_Pressed, 1.f, 1));
            Input->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftMouseButton, IE_Released, 0.f, 1));
            bClicked = true;
            ReadyAt = Now + 1.;
            Waiting = TEXT("a hit through mapped primary input");
            return false;
        }
        Test.AddInfo(FString::Printf(TEXT("Practice target %s, route %s, public health %u to %u"),
            *Target.ToDebugString(), *Controls->GetLastPrimaryInputRoute().ToString(), Before, View->Frame.Vitality));
        Test.TestTrue(TEXT("The placed Mass target took damage from the mapped swing"), View->Frame.Vitality < Before);
        return true;
    }
};

class FWaitForSheepfold final : public FWaitForIslandPlayer {
public:
    using FWaitForIslandPlayer::FWaitForIslandPlayer;

private:
    TWeakObjectPtr<AMythicVendor> OpenStall;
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
            if (!Vendor->IsAvailable() || !Stock || !Stock->GetItemCount(&Writ)) return false;
            for (const auto& Entry : UMythicLootSettings::Get().StartingLoadout) {
                if (!Test.TestTrue(TEXT("A new player receives each configured supply once"), Entry.Definition.IsValid() &&
                    Bag.GetAllSlots().ContainsByPredicate([&](const auto& Slot) {
                        const auto* Item = Slot.SlottedItemInstance.Get();
                        return Item && Item->GetItemDefinition() == Entry.Definition.Get() && Item->GetStacks() == Entry.Quantity
                            && (!Entry.Equipment.IsValid() || Slot.GroupTag == Entry.Equipment);
                    }))) return true;
            }
            if (!Approach(*Vendor, Pawn)) return false;
            const auto Trader = Vendor->GetKeeperEntityId();
            const auto Stall = MythicCurrency::ResolveEntityId(Vendor);
            auto* Relations = Keeper.GetPlayerState<AMythicPlayerState>()->GetAcquaintanceComponent();
            if (!Test.TestTrue(TEXT("A merchant and a stall have distinct identities"),
                Relations && Stall.IsValid() && Trader.IsValid() && Trader != Stall)) return true;
            const float Warmth = Relations->GetCurrentWarmth(Trader);
            IMythicInteractable::Execute_OnPrimaryInteract(Vendor, &Pawn);
            const int32 Listing = Stock->GetAllSlots().IndexOfByPredicate([&Writ](const auto& Slot) {
                return Slot.SlottedItemInstance && Slot.SlottedItemInstance->GetItemDefinition() == &Writ;
            });
            const int32 Pocket = Bag.GetAllSlots().IndexOfByPredicate([](const auto& Slot) { return Slot.IsEmptyPickupSlot(); });
            if (!Test.TestTrue(TEXT("The keeper can inspect the goods"), Vendor->Server_IsOpener(&Keeper)
                && Listing != INDEX_NONE && Pocket != INDEX_NONE)) return true;
            Keeper.SubmitInventoryTransfer(Stock->LocateItem(Listing), &Bag);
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
            Test.TestTrue(TEXT("Trade builds rapport with the merchant"), Relations->GetCurrentWarmth(Trader) > Warmth);
            Test.TestEqual(TEXT("Furniture has no rapport"), Relations->GetCurrentWarmth(Stall), 0.f);
            OpenStall = Vendor;
            bBought = true;
        }
        if (auto* Vendor = OpenStall.Get()) {
            Waiting = TEXT("the shipped trade menu");
            auto* Panel = ActiveTradeMenu(Keeper);
            if (!Panel) return false;
            IMythicInteractable::Execute_OnPrimaryInteract(Vendor, &Pawn);
            Test.TestTrue(TEXT("Repeated input keeps the same visit"), ActiveTradeMenu(Keeper) == Panel && Vendor->Server_IsOpener(&Keeper));
            Panel->DeactivateWidget();
            Test.TestFalse(TEXT("Closing removes stock access"), Vendor->Server_IsOpener(&Keeper));
            OpenStall.Reset();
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

    bool Check(UWorld& World, UMythicLivingWorldSubsystem& Living, AMythicPlayerController& Keeper, APawn& Pawn) override {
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
        const auto* View = Views->Find(World.GetSubsystem<UMythicLivingWorldSubsystem>()->GetSites()->FindView(Site.Id));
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
            Test.TestEqual(TEXT("Grazing uses no pawn"), MythicTestIdentity::CountNpcPawns(World), 0);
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

class FWaitForStall final : public FWaitForIslandPlayer {
public:
    using FWaitForIslandPlayer::FWaitForIslandPlayer;

private:
    enum class EStage { Opening, Night, Morning, Death };
    EStage Stage = EStage::Opening;
    FMythicEntityId Merchant;
    int32 Slot = INDEX_NONE;
    int32 Quantity = 0;

    bool Check(UWorld& World, UMythicLivingWorldSubsystem& Living, AMythicPlayerController& Visitor, APawn& Pawn) override {
        TActorIterator<AMythicVendor> Stalls(&World);
        if (!Stalls) {
            Waiting = TEXT("the village stall");
            return false;
        }
        auto& Stall = **Stalls;
        auto* Registry = Living.GetDesignerSpawnerRegistry();
        auto* Clock = World.GetSubsystem<UMythicClockSubsystem>();
        auto* Stock = Stall.GetContainerInventory();
        if (Stage == EStage::Opening) {
            const auto& Manager = World.GetSubsystem<UMassEntitySubsystem>()->GetEntityManager();
            Waiting = TEXT("an open, stocked stall");
            if (!Stall.IsAvailable() || Stall.IsEmpty() || !Approach(Stall, Pawn)) return false;
            Merchant = Stall.GetKeeperEntityId();
            const auto Entity = Registry->FindEntity(Merchant);
            if (!Test.TestTrue(TEXT("A resident staffs the stall without a pawn"), Manager.IsEntityActive(Entity)
                && Living.GetPersistentNPCRegistry()->FindResident(Merchant) && MythicTestIdentity::CountNpcPawns(World) == 0)) return true;
            const auto& Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
            const auto* Role = Living.GetRoleCatalog().Find(Identity.GetRoleTag());
            Test.TestTrue(TEXT("The resident supplies merchandise"), Role && Role->TradeStock.IsValid());
            Test.TestTrue(TEXT("The stall and shared faction resolver agree with the resident"), Identity.GetFaction().IsValid()
                && Stall.GetVendorFaction() == Identity.GetFaction()
                && MythicCurrency::ResolveActorFactionTag(&Stall).IsValid()
                && MythicCurrency::ResolveActorFaction(&Stall, Living.GetFactionDatabase()) == Identity.GetFaction());
            IMythicInteractable::Execute_OnPrimaryInteract(&Stall, &Pawn);
            if (!Test.TestTrue(TEXT("The stall is open to a nearby visitor"), Stall.Server_IsOpener(&Visitor))) return true;
            Slot = Stock->GetAllSlots().IndexOfByPredicate([](const auto& Entry) { return Entry.SlottedItemInstance != nullptr; });
            Quantity = Stock->GetItem(Slot)->GetStacks();
            Stage = EStage::Night;
            Waiting = TEXT("the merchant's shift to end");
            Clock->SetTimespan(FTimespan::FromDays(Clock->GetTimespan().GetDays() + 1));
            return false;
        }
        if (Stage == EStage::Night) {
            if (Stall.IsAvailable()) return false;
            FMythicInteractionData Prompt;
            Test.TestTrue(TEXT("Closed hours have a reason"), IMythicInteractable::Execute_GetInteractionData(&Stall, &Pawn, Prompt)
                && !Prompt.PrimaryAction.bAvailable && !Prompt.PrimaryAction.UnavailableReason.IsEmpty());
            IMythicInteractable::Execute_OnPrimaryInteract(&Stall, &Pawn);
            Test.TestNull(TEXT("The night shift closes the menu"), ActiveTradeMenu(Visitor));
            Test.TestFalse(TEXT("A visitor cannot reopen after hours"), Stall.Server_IsOpener(&Visitor));
            Test.TestTrue(TEXT("Stale orders and stocking are blocked overnight"),
                Stall.Server_ExecuteBuy(&Visitor, Slot, 1).Result == EMythicTradeResult::InvalidRequest && Stall.ServerStock() == 0);
            Stage = EStage::Morning;
            Waiting = TEXT("the next shift");
            Clock->SetTimespan(FTimespan::FromDays(Clock->GetTimespan().GetDays()) + FTimespan::FromHours(9));
            return false;
        }
        if (Stage == EStage::Morning) {
            if (!Stall.IsAvailable()) return false;
            Test.TestFalse(TEXT("Yesterday's access expired"), Stall.Server_IsOpener(&Visitor));
            Test.TestTrue(TEXT("Same resident and stock after reopening"), Stall.GetKeeperEntityId() == Merchant
                && Stock->GetItem(Slot) && Stock->GetItem(Slot)->GetStacks() == Quantity);
            Waiting = TEXT("the merchant to be in reach");
            const auto Keeper = Registry->FindEntity(Merchant);
            if (!Living.MassCombat().CanReceive(World.GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager(),
                {Keeper, Merchant})) return false;
            IMythicInteractable::Execute_OnPrimaryInteract(&Stall, &Pawn);
            Test.TestTrue(TEXT("A fresh order could be placed"), Stall.Server_IsOpener(&Visitor));
            // The first wound stores the merchant's health.
            MythicMassHit::NpcHitsNpc(Living, Keeper, Keeper, GetDefault<UMythicCombatSettings>()->MinChipDamage);
            FMythicCondition Body;
            Test.TestTrue(TEXT("The merchant can be killed"), Living.ReadBodyCondition(Keeper, Merchant, Body)
                && MythicMassHit::NpcHitsNpc(Living, Keeper, Keeper, Body.MaxHealth * 100.f).bKilled);
            Stage = EStage::Death;
            Waiting = TEXT("the merchant's death");
            return false;
        }
        if (Registry->Owns(Merchant) || !Living.GetPersistentNPCRegistry()->IsPermaDead(Merchant)) return false;
        Test.TestNull(TEXT("Death dismisses the menu"), ActiveTradeMenu(Visitor));
        Test.TestTrue(TEXT("Death closes the stall and voids the outstanding session"),
            !Stall.IsAvailable() && !Stall.Server_IsOpener(&Visitor) && Stall.Server_ExecuteBuy(&Visitor, Slot, 1).Quantity == 0);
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
                const auto Arrival = Director->RequestEncounter({Raid.RaidAssignment, Target->GetActorLocation(),
                    Raid.MinSpawnDistance, Raid.MaxSpawnDistance, Target.Get(), 1, Attempts++});
                if (!Arrival.Lead.IsSet()) return false;
                FMythicPlacementParams Placement;
                Living->GetRoleKind()->Body.SetDimensions(Placement);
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
                    && Record.GetAssignment().MatchesTag(Raid.RaidAssignment) && Record.GetAssignment() == Identity->Origin.Assignment
                    && Record.GetFaction().IsValid() && Manager.DoesEntityHaveElement<FMythicEncounterEntityTag>(Member));
                Test.TestTrue(TEXT("One ordered attacker, one public body and no pawn"),
                    Fight && Fight->Focus == Player->GetAuthorityEntityId() && Fight->bOrdered && Fight->Reach > 0.f
                    && Views->Find(Member) && MythicTestIdentity::CountNpcPawns(World) == 0
                    && Director->CountPursuers(Raid.RaidAssignment, Target.Get()) == 1);
                return false;
            }
            return false;
        }
        if (!Controller.IsValid()) {
            WaitingFor = TEXT("the raider's first Mass attack");
            if (!Test.TestTrue(TEXT("The dispatch survives until contact"), Manager.IsEntityActive(Member) && Target.IsValid())) return Finish();
            auto* Player = Target->FindComponentByClass<UMythicEntityPresentationComponent>();
            if (!Player) return false;
            const FMythicEntityInstanceHandle Instance(Player->GetPresentationInstance(), Player);
            auto& Combat = Living->MassCombat();
            if (!Combat.IsStriking(Member, Id, FMythicStrikeTarget(Instance))) return false;
            MythicMassCombat::FEventTarget Attacker;
            Test.TestTrue(TEXT("The attacking raider needs no pawn"), Views->Find(Member) && MythicTestIdentity::CountNpcPawns(World) == 0);
            const auto* Registry = Living->GetPersistentNPCRegistry();
            const auto* Inventory = Registry->FindNpcInventory(Id);
            Test.TestTrue(TEXT("The dispatched raider carries its own equipment outside the settlement population"),
                !Registry->FindResident(Id) && Inventory && Inventory->Gear && Inventory->Gear->WeaponId.IsValid()
                && Inventory->InventorySnapshot.IsEmpty() && !Inventory->Possessions.IsEmpty()
                && !Inventory->Possessions.ContainsByPredicate([](const auto &Item) { return !Item.Issued; }));
            const auto& Active = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Member);
            const auto* Job = Living->GetRoleCatalog().FindAssignment(Active.GetAssignment());
            Test.TestTrue(TEXT("The Mass attacker carries the assignment, tier and bestiary page"), Job
                && Combat.Describe(Manager, {Member, Id}, Attacker) && Attacker.Entity == Member && Attacker.Tags.HasAll(Job->Traits)
                && Attacker.Tags.HasTag(Job->Tier) && Attacker.Tags.HasTag(Job->Bestiary));
            Test.AddInfo(FString::Printf(TEXT("Raid attack %s"), *Id.ToDebugString()));
            Controller = Cast<APlayerController>(Target->GetController());
            if (!Test.TestTrue(TEXT("The target is a possessed player"), Controller.IsValid())) return Finish();
            Controller->UnPossess();
            return false;
        }
        WaitingFor = TEXT("retirement after losing the target");
        if (Director->CountPursuers(Raid.RaidAssignment) || Living->HasCombatAction(Member) || Views->Find(Member)
            || (Manager.IsEntityActive(Member) && Manager.DoesEntityHaveElement<FMythicEncounterEntityTag>(Member))) return false;
        Test.TestFalse(TEXT("The player lost a pursuer without killing it"), Living->GetPersistentNPCRegistry()->IsPermaDead(Id));
        if (!Manager.IsEntityActive(Member)) {
            Test.TestNull(TEXT("Retirement released the raider's equipment"), Living->GetPersistentNPCRegistry()->FindNpcInventory(Id));
        }
        return Finish();
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicIslandSwing, "Mythic.Mass.Contacts.IslandSwing",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FMythicIslandSwing::RunTest(const FString&) {
    ADD_LATENT_AUTOMATION_COMMAND(FWaitForIslandSwing(*this));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicKeeperActions, "Mythic.Mass.Bodies.KeeperActions",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FMythicKeeperActions::RunTest(const FString&) {
    ADD_LATENT_AUTOMATION_COMMAND(FWaitForSheepfold(*this));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStallFollowsKeeper, "Mythic.Mass.Bodies.StallFollowsKeeper",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FMythicStallFollowsKeeper::RunTest(const FString&) {
    ADD_LATENT_AUTOMATION_COMMAND(FWaitForStall(*this));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSurvivorsRelease, "Mythic.Mass.Bodies.SurvivorsRelease",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FMythicSurvivorsRelease::RunTest(const FString&) {
    ADD_LATENT_AUTOMATION_COMMAND(FWaitForRaidRetirement(*this));
    return true;
}
#endif
