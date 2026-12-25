#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "EngineUtils.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Itemization/Inventory/Fragments/Passive/YieldQualityFragment.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Storage/MythicContainerInventory.h"
#include "Itemization/Storage/MythicWorldStorage.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Replication/MythicNpcReplication.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Settings/MythicCombatSettings.h"
#include "Tests/Combat/MythicMassHit.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/Interaction/MythicLocalViewer.h"
#include "Tests/Itemization/MythicNpcEquipmentFixture.h"
#include "World/Death/MythicCorpseConfig.h"
#include "World/Death/MythicCorpseIdentity.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/Sites/MythicWorldSites.h"

namespace {
constexpr double ArmsLength = 150.;

/** A guard who carried one stack of wood and died to the player's hand at arm's length. */
struct FSlainGuard {
    FMythicEntityPresentationInstance Instance;
    FMythicEntityId Id;
    FMassEntityHandle Entity;

    bool Slay(FMythicNpcTestWorld &Fixture) {
        const TGuardValue<float> NoDodge(GetMutableDefault<UMythicCombatSettings>()->MaxDodgeChance, 0.f);
        MythicNpcPossessionTests::FGuard Guard;
        if (!Guard.Spawn(*Fixture.Living, Fixture.Pawn->GetActorLocation() + FVector(ArmsLength, 0., 0.))) return false;
        Entity = Guard.Entity;
        FMythicCreateItemRequest Request;
        Request.ItemDefinition = LoadObject<UItemDefinition>(nullptr, TEXT("/Game/Mythic/Itemization/ItemDefinitions/Materials/Wood.Wood"));
        Request.OwningActor = Fixture.Controller;
        const auto Wood = Fixture.Game->GetSubsystem<UMythicItemFactorySubsystem>()->CreateItemReady(Request);
        if (!Wood.IsSuccess() || !Guard.Carry(*Fixture.Living, *Wood.Item)) return false;
        const auto *Alive = Fixture.World->GetSubsystem<UMythicNpcReplicationSubsystem>()->Find(Entity);
        if (!Alive) return false;
        Instance = Alive->Frame.Instance;
        Id = Guard.NpcRow.Identity.GetEntityId();
        return MythicMassHit::PlayerHitsNpc(*Fixture.Living, *Fixture.Player->GetCombatComponent(), Entity, 1000000.f).bKilled;
    }
};

bool ExerciseTakeover(FAutomationTestBase &Test, FMythicNpcTestWorld &Fixture) {
    if (!Fixture.SpawnPlayer()) return false;
    const auto CountActors = [&Fixture] {
        int32 Count = 0;
        for (TActorIterator<AActor> It(Fixture.World); It; ++It) ++Count;
        return Count;
    };
    const int32 Actors = CountActors();
    FSlainGuard Guard;
    if (!Test.TestTrue(TEXT("The player kills a guard"), Guard.Slay(Fixture))) return false;

    const auto &Views = *Fixture.World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    FMassEntityHandle Row;
    const auto *Body = Views.FindView(Guard.Instance, &Row);
    if (!Test.TestTrue(TEXT("The row that players saw die becomes the body"), Body && Body->Frame.IsBody()
        && Row != Guard.Entity && Row == Fixture.Living->GetSites()->FindView(Guard.Id))) return false;
    Test.TestNull(TEXT("The dead NPC keeps no row of its own"), Views.Find(Guard.Entity));
    Test.TestTrue(TEXT("Everyone sees the same death"), Body->Frame.Events.HasKind(EMythicMassRowEventKind::Death)
        && Body->Frame.Fall && !Body->Frame.Vitality);
    return Test.TestEqual(TEXT("A body adds no actor"), CountActors(), Actors);
}

bool ExerciseSearch(FAutomationTestBase &Test, FMythicNpcTestWorld &Fixture) {
    if (!Fixture.SpawnWearer(Test)) return false;
    FSlainGuard Guard;
    if (!Test.TestTrue(TEXT("The player kills a guard"), Guard.Slay(Fixture))) return false;
    auto &Bodies = *Fixture.Living->GetCorpses();
    auto &Player = *Fixture.Controller;
    const auto Offered = [&] {
        TArray<FMythicContextActionOffer> Offers;
        IMythicContextActionProvider::Execute_GatherContextActions(&Bodies, &Player, Guard.Instance, Offers);
        return Offers.IsEmpty() ? FGameplayTag() : Offers[0].GetActionTag();
    };
    const auto Incident = Bodies.Find(Guard.Id)->Incident;
    const auto Search = Offered();
    if (!Test.TestTrue(TEXT("A body with goods can be searched"), Search.IsValid() && Bodies.HasGoods(Guard.Id))) return false;
    Test.TestTrue(TEXT("Goods stay lines in the record until somebody looks"),
        Fixture.Living->GetPersistentNPCRegistry()->HasPendingPossessions(Guard.Id, Incident));

    FGameplayTag Failure;
    const bool bOpened = IMythicContextActionProvider::Execute_ExecuteContextAction(&Bodies, &Player, Guard.Instance, Search, 0, Failure);
    auto *Goods = Player.GetOpenContainer();
    if (!Test.TestTrue(TEXT("Searching shows the goods"), bOpened && Goods && !Goods->IsEmpty())) return false;

    const auto &Rules = FMythicCorpseConfig::Get();
    Fixture.Step(FMythicCorpseRules::DecayLifetimeForTier(Bodies.Find(Guard.Id)->Tier, Rules.LifetimeSeconds, Rules.LifetimePerTierSeconds)
        + Rules.WatchedSeconds);
    if (!Test.TestNotNull(TEXT("A body stays while somebody searches it"), Bodies.Find(Guard.Id))) return false;

    // The window shows as much as it has slots, so a rich body takes several rounds.
    for (int32 Round = 0; Player.GetOpenContainer() && Round < Goods->GetNumSlots(); ++Round) {
        for (int32 Slot = 0; Slot < Goods->GetNumSlots(); ++Slot) {
            if (auto *Item = Goods->GetItem(Slot)) Goods->ServerRemoveItem(Item, Item->GetStacks());
        }
        Fixture.Step(0.);
    }
    Test.TestTrue(TEXT("The window closes on an empty body"), !Player.GetOpenContainer() && !Bodies.HasGoods(Guard.Id));
    Test.TestFalse(TEXT("A person has no hide to offer"), Offered().IsValid());
    Fixture.Step(Rules.RetrySeconds);
    return Test.TestTrue(TEXT("An old body goes once nobody searches it"),
        !Bodies.Find(Guard.Id) && !Fixture.Living->GetSites()->Find(Guard.Id));
}

bool ExerciseFocus(FAutomationTestBase &Test, FMythicNpcTestWorld &Fixture) {
    if (!Fixture.SpawnWearer(Test)) return false;
    FSlainGuard Guard;
    if (!Test.TestTrue(TEXT("The player kills a guard"), Guard.Slay(Fixture))) return false;
    const FMythicLocalViewer Viewer(*Fixture.Game, *Fixture.Controller);
    const FVector Beside = Fixture.Pawn->GetActorLocation();
    Fixture.Pawn->SetActorLocation(Beside - FVector::ForwardVector * FMythicCorpseConfig::Get().Reach);
    Test.TestFalse(TEXT("A body out of reach does not take the focus"), Viewer.Focuses(Guard.Instance));
    Fixture.Pawn->SetActorLocation(Beside);
    Test.TestTrue(TEXT("One with goods within reach does"), Viewer.Focuses(Guard.Instance));

    const auto Look = [&Fixture, &Guard] {
        const auto *Views = Fixture.World->GetSubsystem<UMythicNpcReplicationSubsystem>();
        return Views->Find(Fixture.Living->GetSites()->FindView(Guard.Id))->Frame;
    };
    FMythicNpcSnapshot Sent;
    Sent.Publish(Look(), 0);

    auto *Goods = Fixture.Living->GetStorage()->Open(Guard.Id);
    if (!Test.TestTrue(TEXT("The body opens"), Goods && !Goods->IsEmpty())) return false;
    for (int32 Round = 0; !Goods->IsEmpty() && Round < Goods->GetNumSlots(); ++Round) {
        for (int32 Slot = 0; Slot < Goods->GetNumSlots(); ++Slot) {
            if (auto *Item = Goods->GetItem(Slot)) Goods->ServerRemoveItem(Item, Item->GetStacks());
        }
        Goods->CatchUp();
    }
    Goods->PutAwayIfUnused();
    Sent.Publish(Look(), 1);
    Test.TestTrue(TEXT("Joined players learn that it is empty"), Sent.Read().bEmpty);
    return Test.TestFalse(TEXT("An empty body does not take the focus"), Viewer.Focuses(Guard.Instance));
}

bool ExerciseSkinning(FAutomationTestBase &Test, FMythicNpcTestWorld &Fixture) {
    if (!Fixture.SpawnWearer(Test)) return false;
    auto &Living = *Fixture.Living;
    const auto *Quarry = Algo::FindByPredicate(Living.GetKindDefinitions(), [](const auto &Kind) {
        return Kind->Profile.Habitat == EMythicNpcHabitat::Wild && !Kind->Profile.HarvestYields.IsEmpty();
    });
    if (!Test.TestTrue(TEXT("The shipped catalog has quarry"), Quarry != nullptr)) return false;
    FMythicNpcSpawnRequest Request;
    Request.Purpose = EMythicNpcPurpose::Ecology;
    Request.Kind = (*Quarry)->Profile.KindTag;
    Request.Location = Fixture.Pawn->GetActorLocation() + FVector(ArmsLength, 0., 0.);
    Request.Cell = Living.GetTerritoryGrid()->WorldToCell(Request.Location);
    FMythicNpcSpawn Row;
    if (!MythicNpcSpawner::PrepareSpawn(Living, Request, Row)) return false;
    const auto Group = MythicNpcSpawner::CreateNpcs(*Fixture.Manager, {Row});
    if (Group.Num() != 1) return false;
    MythicNpcSpawner::ActivateAgents(*Fixture.Manager, Living, {{Group[0], Request.Location}});

    auto &Bodies = *Living.GetCorpses();
    const auto Id = Row.Identity.GetEntityId();
    FMythicCorpseIdentity Death;
    Death.SourceEntityId = Id;
    Death.SourceKind = Request.Kind;
    Death.SourceTier = 1;
    Death.DeathIncidentId = FGuid::NewGuid();
    if (!Test.TestTrue(TEXT("The quarry leaves a body"),
        Bodies.Lay(Death, Group[0], FTransform(Request.Location), FVector::ZeroVector, {}))) return false;
    Fixture.Manager->DestroyEntity(Group[0]);

    // One more unit than the window can hold, so the last one needs a second batch.
    const int32 Slots = Living.GetStorage()->Open(Id)->GetNumSlots();
    auto &Shipped = const_cast<UMythicNpcKindDefinition *>(Quarry->Get())->Profile.HarvestYields;
    auto Yield = Shipped[0];
    Yield.Quantity = Slots * Yield.Item->StackSizeMax + 1;
    Yield.LevelsPerUnit = 0;
    const TGuardValue<TArray<FMythicNpcHarvestYield>> OneYield(Shipped, {Yield});

    auto &Player = *Fixture.Controller;
    const auto Subject = Fixture.World->GetSubsystem<UMythicNpcReplicationSubsystem>()->Find(Living.GetSites()->FindView(Id))->Frame.Instance;
    const auto Skin = [&] {
        TArray<FMythicContextActionOffer> Offers;
        IMythicContextActionProvider::Execute_GatherContextActions(&Bodies, &Player, Subject, Offers);
        FGameplayTag Failure;
        return Offers.Num() == 1 && IMythicContextActionProvider::Execute_ExecuteContextAction(&Bodies, &Player, Subject,
            Offers[0].GetActionTag(), 0, Failure);
    };
    const FVector Beside = Fixture.Pawn->GetActorLocation();
    Fixture.Pawn->SetActorLocation(Beside - FVector::ForwardVector * FMythicCorpseConfig::Get().Reach);
    Test.TestTrue(TEXT("Trying from afar leaves the hide on the body"), !Skin() && !Player.GetOpenContainer() && Bodies.CanSkin(Id));
    Fixture.Pawn->SetActorLocation(Beside);
    auto *Goods = Skin() ? Player.GetOpenContainer() : nullptr;
    if (!Test.TestTrue(TEXT("Skinning shows the first batch"), Goods && Bodies.Find(Id)->bSkinned && !Goods->IsEmpty())) return false;
    TOptional<EMythicYieldQuality> Grade;
    TSet<FGuid> Items;
    for (const int32 Expected : {Yield.Quantity - 1, 1}) {
        int32 Units = 0;
        for (int32 Slot = 0; Slot < Goods->GetNumSlots(); ++Slot) {
            auto *Item = Goods->GetItem(Slot);
            if (!Item) continue;
            const auto Quality = UYieldQualityFragment::GetTierOfInstance(Item);
            if (!Grade) Grade = Quality;
            Test.TestTrue(TEXT("Each batch has fresh stacks of the first grade"), !Items.Contains(Item->GetItemInstanceGuid())
                && *Grade == Quality && Item->GetItemDefinition() == Yield.Item);
            Items.Add(Item->GetItemInstanceGuid());
            Units += Item->GetStacks();
            Goods->ServerRemoveItem(Item, Item->GetStacks());
        }
        Test.TestEqual(TEXT("The batch pays its precise balance"), Units, Expected);
        Fixture.Step(0.);
    }
    return Test.TestTrue(TEXT("A second try cannot copy the last stack"), !Skin() && !Bodies.HasGoods(Id) && !Bodies.CanSkin(Id));
}

bool ExerciseReload(FAutomationTestBase &Test, FMythicNpcTestWorld &Fixture) {
    auto &Bodies = *Fixture.Living->GetCorpses();
    const auto Id = Fixture.LayBody(FVector(400., 300., 20.));
    if (!Test.TestTrue(TEXT("A body lies in the world"), Id.IsValid())) return false;
    const auto Before = *Bodies.Find(Id);

    TArray<uint8> Bytes;
    UMythicCorpses::FCheckpoint Saved;
    FMemoryWriter Writer(Bytes, true);
    if (!Bodies.CaptureCheckpoint(Saved)) return false;
    UMythicCorpses::SerializeCheckpoint(Writer, Saved);
    Bodies.Remove(Id);
    if (!Test.TestTrue(TEXT("The record is written and the body is gone"), !Writer.IsError() && !Bodies.Find(Id))) return false;

    UMythicCorpses::FCheckpoint Loaded;
    FMemoryReader Reader(Bytes, true);
    UMythicCorpses::SerializeCheckpoint(Reader, Loaded);
    if (!Test.TestTrue(TEXT("The record reads back whole"), !Reader.IsError() && Reader.AtEnd())) return false;
    Bodies.InstallCheckpoint(MoveTemp(Loaded));
    const auto *After = Bodies.Find(Id);
    if (!Test.TestTrue(TEXT("The body is back"), After && Fixture.Living->GetSites()->Find(Id))) return false;
    Test.TestTrue(TEXT("It is the same death"), After->Incident == Before.Incident && After->Kind == Before.Kind
        && After->Tier == Before.Tier && After->DiedAt == Before.DiedAt);
    Test.TestTrue(TEXT("It lies where it lay"), After->GetLocation().Equals(Before.GetLocation(), 0.1)
        && After->Look->Motion.Yaw == Before.Look->Motion.Yaw && After->Look->AnchorHeight == Before.Look->AnchorHeight);
    Test.TestTrue(TEXT("It wears the same clothes"), After->Look->Outfit.Frame == Before.Look->Outfit.Frame
        && After->Look->Outfit.Parts.Num() == Before.Look->Outfit.Parts.Num() && After->Look->Phase == Before.Look->Phase);
    Test.TestTrue(TEXT("It does not fall a second time"), After->Look->IsBody() && !After->Look->Fall);
    Test.TestTrue(TEXT("It is still empty"), Bodies.IsEmpty(Id) && Fixture.Living->GetSites()->Find(Id)->bEmpty);

    FMemoryReader Cut(Bytes, true);
    Bytes.SetNum(Bytes.Num() - 1);
    UMythicCorpses::FCheckpoint Broken;
    UMythicCorpses::SerializeCheckpoint(Cut, Broken);
    return Test.TestTrue(TEXT("A cut save is refused"), Cut.IsError());
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicBodyTakeoverTest, "Mythic.Death.Body.Takeover",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicBodyTakeoverTest::RunTest(const FString &) {
    return RunNpcTest(*this, ExerciseTakeover);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicBodySearchTest, "Mythic.Death.Body.Search",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicBodySearchTest::RunTest(const FString &) {
    return RunNpcTest(*this, ExerciseSearch);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicBodyFocusTest, "Mythic.Death.Body.Focus",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicBodyFocusTest::RunTest(const FString &) {
    return RunNpcTest(*this, ExerciseFocus);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicHarvestBatches, "Mythic.Hunting.HarvestBatches",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicHarvestBatches::RunTest(const FString &) {
    return RunNpcTest(*this, ExerciseSkinning);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicBodyReloadTest, "Mythic.Death.Body.Reload",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicBodyReloadTest::RunTest(const FString &) {
    return RunNpcTest(*this, ExerciseReload);
}
#endif
