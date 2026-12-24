#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/GameStateBase.h"
#include "Interaction/Attention/MythicEntityAttentionSubsystem.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Itemization/Loot/MythicWorldItems.h"
#include "Itemization/Loot/MythicWorldItemVisualSubsystem.h"
#include "Itemization/MythicLootSettings.h"
#include "Itemization/Storage/MythicStorageComponent.h"
#include "Replication/MythicNpcReplication.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Tests/Itemization/MythicStorageStudy.h"
#include "World/Clock/MythicClockSubsystem.h"

namespace {
const TCHAR *DroppedAxe = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Tools/Tool_IronAxe.Tool_IronAxe");
const TCHAR *DroppedWood = TEXT("/Game/Mythic/Itemization/ItemDefinitions/Materials/Wood.Wood");

/** A world where players drop items, with a chest as the meeting place. */
struct FDropStudy {
    explicit FDropStudy(FStorageStudy &InStudy) : Study(InStudy) {
        Study.Place(*NewObject<UMythicStorageComponent>(), TEXT("DA_Identity_Chest"), 1);
        Items = Study.Living->GetWorldItems();
        Clock = Study.World->GetSubsystem<UMythicClockSubsystem>();
    }

    UMythicItemInstance *Make(const TCHAR *Path, int32 Quantity = 1) const {
        FMythicCreateItemRequest Request;
        Request.ItemDefinition = FStorageStudy::LoadItem(Path);
        Request.OwningActor = Study.World->GetGameState();
        Request.Quantity = Quantity;
        return Study.Game->GetSubsystem<UMythicItemFactorySubsystem>()->CreateItemReady(Request).Item;
    }

    FMythicEntityId Drop(const TCHAR *Path, int32 Quantity, const FVector &From, const AController *Recipient = nullptr) const {
        auto *Item = Make(Path, Quantity);
        const auto Id = Items->Drop(*Item, From, Recipient);
        Item->Destroy();
        return Id;
    }

    FMythicEntityPresentationInstance FindSubject(const FMythicEntityId &Id) const {
        const auto *Row = Study.World->GetSubsystem<UMythicNpcReplicationSubsystem>()->Find(Study.Living->GetSites()->Find(Id)->View);
        return Row ? Row->Frame.Instance : FMythicEntityPresentationInstance();
    }

    TArray<FMythicContextActionOffer> FindOffers(AController &Viewer, const FMythicEntityId &Id) const {
        TArray<FMythicContextActionOffer> Offers;
        Items->GatherContextActions_Implementation(&Viewer, FindSubject(Id), Offers);
        return Offers;
    }

    /** Lets time pass. The clock runs what is due only as fast as the simulation, on its own thread, keeps up. */
    void Wait(double Seconds) const {
        const double End = Clock->GetWorldTime() + Seconds;
        bool bReached = false;
        Clock->Restore(End);
        uint64 Reached = Clock->ScheduleAt(End, FSimpleDelegate::CreateLambda([&bReached] { bReached = true; }));
        for (int32 Step = 0; Step < 2000 && !bReached; ++Step) {
            Study.World->Tick(LEVELTICK_All, 0.f);
            FPlatformProcess::Sleep(0.f);
        }
        Clock->Cancel(Reached);
        Study.Test.TestTrue(TEXT("the time passes"), bReached);
    }

    FStorageStudy &Study;
    UMythicWorldItems *Items = nullptr;
    UMythicClockSubsystem *Clock = nullptr;
};

void StartDropTest(FAutomationTestBase &Test, TFunction<void(FDropStudy &)> Check) {
    const auto Study = MakeShared<FStorageStudy>(Test);
    if (!Study->Start()) return;
    ADD_LATENT_AUTOMATION_COMMAND(FRunWhenItemsLoad(Study, [Check](FStorageStudy &Ready) {
        FDropStudy Drops(Ready);
        Check(Drops);
    }));
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWorldItemPickupTest, "Mythic.Itemization.WorldItem.Pickup",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWorldItemPickupTest::RunTest(const FString &) {
    StartDropTest(*this, [](FDropStudy &Drops) {
        auto &Test = Drops.Study.Test;
        const auto &Settings = *GetDefault<UMythicLootSettings>();
        auto &Player = *Drops.Study.Join(1);
        auto &Other = *Drops.Study.Join(1);
        const FVector Here = Player.GetPawn()->GetActorLocation();

        auto *Axe = Drops.Make(DroppedAxe);
        const auto AxeGuid = Axe->GetItemInstanceGuid();
        const auto Private = Drops.Items->Drop(*Axe, Here, &Player);
        Axe->Destroy();
        if (!Test.TestTrue(TEXT("an axe is dropped"), Private.IsValid() && Drops.Items->Find(Private))) return;
        const auto Mine = Drops.FindOffers(Player, Private);
        Test.TestTrue(TEXT("its owner can pick it up or dismantle it"), Mine.Num() == 2
            && Mine[0].Definition == Settings.WorldItemPickupAction.Get() && Mine[1].Definition == Settings.WorldItemDismantleAction.Get());
        Test.TestTrue(TEXT("nobody else is offered it"), Drops.FindOffers(Other, Private).IsEmpty());
        Test.TestTrue(TEXT("nor can they take it"),
            Drops.Items->Take(Private, Other, true) == EMythicInventoryActionResult::InvalidRequest && Drops.Items->Find(Private));

        FGameplayTag Failure;
        const auto Pickup = Settings.WorldItemPickupAction->ActionTag;
        Test.TestTrue(TEXT("the owner picks it up"),
            Drops.Items->ExecuteContextAction_Implementation(&Player, Drops.FindSubject(Private), Pickup, 0, Failure));
        auto *Bag = Player.GetInventoryView()[0];
        const auto *Taken = Bag->GetItem(0);
        Test.TestTrue(TEXT("the same axe is in the pack"), Taken && Taken->GetItemInstanceGuid() == AxeGuid);
        Test.TestTrue(TEXT("and gone from the ground"), !Drops.Items->Find(Private) && !Drops.Study.Living->GetSites()->Find(Private));

        const auto Second = Drops.Drop(DroppedAxe, 1, Here);
        Test.TestFalse(TEXT("a full pack takes no second axe"),
            Drops.Items->ExecuteContextAction_Implementation(&Player, Drops.FindSubject(Second), Pickup, 0, Failure));
        Test.TestTrue(TEXT("the reason is the full pack"), Failure == CONTEXT_ACTION_REASON_INVENTORY_FULL && Drops.Items->Find(Second));
        Test.TestFalse(TEXT("the client can tell that there is no room"), Bag->HasRoomFor(*FStorageStudy::LoadItem(DroppedAxe)));
        Test.TestTrue(TEXT("the owner dismantles it"), Drops.Items->ExecuteContextAction_Implementation(&Player, Drops.FindSubject(Second),
            Settings.WorldItemDismantleAction->ActionTag, 0, Failure) && !Drops.Items->Find(Second));

        const int32 Cap = FStorageStudy::LoadItem(DroppedWood)->StackSizeMax;
        auto *Stack = Drops.Study.Give(Other, DroppedWood, Cap - 2);
        const auto Wood = Drops.Drop(DroppedWood, 5, Here);
        if (!Test.TestTrue(TEXT("a stack with room for two more"), Stack && Drops.Items->Find(Wood))) return;
        Test.TestTrue(TEXT("a part of the wood is taken"), Drops.Items->Take(Wood, Other, false) == EMythicInventoryActionResult::Succeeded);
        TStrongObjectPtr<UMythicItemInstance> Rest;
        const auto *Left = Drops.Items->Find(Wood);
        Test.TestTrue(TEXT("the rest stays on the ground"), Left && Left->Item.Stage(&Player, INDEX_NONE, Rest) && Rest->GetStacks() == 3
            && Stack->GetStacks() == Cap);
    });
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWorldItemWalkOverTest, "Mythic.Itemization.WorldItem.WalkOver",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWorldItemWalkOverTest::RunTest(const FString &) {
    StartDropTest(*this, [](FDropStudy &Drops) {
        auto &Test = Drops.Study.Test;
        const auto &Settings = GetDefault<UMythicLootSettings>()->WorldItems;
        auto &Player = *Drops.Study.Join(1);
        auto &Pawn = *Player.GetPawn();
        auto *Bag = Player.GetInventoryView()[0];
        const FVector Here = Pawn.GetActorLocation();
        const auto Wood = Drops.Drop(DroppedWood, 5, Here);
        const auto Axe = Drops.Drop(DroppedAxe, 1, Here);
        const auto *Record = Drops.Items->Find(Wood);
        if (!Test.TestTrue(TEXT("wood and an axe are dropped"), Record && Drops.Items->Find(Axe))) return;
        const FVector Place = Record->Pose.GetLocation();
        Pawn.SetActorLocation(Place);

        Drops.Wait(Settings.ThrowSeconds * 0.5);
        Test.TestTrue(TEXT("nothing is taken while it is in the air"), Drops.Items->Find(Wood) != nullptr);
        for (int32 Step = 0; Step < 4 && Drops.Items->Find(Wood); ++Step) Drops.Wait(Settings.ThrowSeconds);
        Test.TestTrue(TEXT("wood underfoot is taken"), !Drops.Items->Find(Wood) && Bag->GetItem(0) && Bag->GetItem(0)->GetStacks() == 5);
        Test.TestTrue(TEXT("an axe waits for the key"), Drops.Items->Find(Axe) != nullptr);

        const auto *Definition = FStorageStudy::LoadItem(DroppedWood);
        Bag->GetItem(0)->SetStackSize(Definition->StackSizeMax);
        const auto More = Drops.Drop(DroppedWood, 5, Here);
        Pawn.SetActorLocation(Drops.Items->Find(More)->Pose.GetLocation());
        for (int32 Step = 0; Step < 4; ++Step) Drops.Wait(Settings.ThrowSeconds);
        Test.TestTrue(TEXT("a full pack leaves wood on the ground"), Drops.Items->Find(More) != nullptr);
        Bag->GetItem(0)->SetStackSize(1);
        for (int32 Step = 0; Step < 2; ++Step) Drops.Wait(Settings.ThrowSeconds);
        Test.TestTrue(TEXT("a player who stands still is not asked again"), Drops.Items->Find(More) != nullptr);
        Pawn.SetActorLocation(Here + FVector(Settings.WalkOverReach * 10., 0., 0.));
        for (int32 Step = 0; Step < 2; ++Step) Drops.Wait(Settings.ThrowSeconds);
        Pawn.SetActorLocation(Drops.Items->Find(More)->Pose.GetLocation());
        for (int32 Step = 0; Step < 4 && Drops.Items->Find(More); ++Step) Drops.Wait(Settings.ThrowSeconds);
        Test.TestTrue(TEXT("walking back takes it"), !Drops.Items->Find(More) && Bag->GetItem(0)->GetStacks() == 6);
    });
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWorldItemSaveTest, "Mythic.Itemization.WorldItem.Save",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWorldItemSaveTest::RunTest(const FString &) {
    StartDropTest(*this, [](FDropStudy &Drops) {
        auto &Test = Drops.Study.Test;
        auto &Items = *Drops.Items;
        auto &Player = *Drops.Study.Join();
        auto &Other = *Drops.Study.Join();
        const FVector Here = Player.GetPawn()->GetActorLocation();
        const auto Private = Drops.Drop(DroppedAxe, 1, Here, &Player);
        const auto Public = Drops.Drop(DroppedWood, 5, Here + FVector(GetDefault<UMythicLootSettings>()->WorldItems.WalkOverReach * 10., 0., 0.));
        const auto Before = Items.GetRecords();
        if (!Test.TestEqual(TEXT("two items are on the ground"), Before.Num(), 2)) return;

        UMythicWorldItems::FCheckpoint Saved;
        TArray<uint8> Bytes;
        FMemoryWriter Writer(Bytes);
        Test.TestTrue(TEXT("items are captured"), Items.CaptureCheckpoint(Saved));
        UMythicWorldItems::SerializeCheckpoint(Writer, Saved);
        for (const auto &[Id, Record] : Before) Items.Remove(Id);

        UMythicWorldItems::FCheckpoint Loaded;
        FMemoryReader Reader(Bytes);
        UMythicWorldItems::SerializeCheckpoint(Reader, Loaded);
        if (!Test.TestTrue(TEXT("the save reads back whole"), !Reader.IsError() && Reader.AtEnd() && Loaded.Records.Num() == 2)) return;
        Items.InstallCheckpoint(MoveTemp(Loaded));
        for (const auto &[Id, Record] : Before) {
            const auto *After = Items.Find(Id);
            Test.TestTrue(TEXT("each item lies where it was, for the same player"), After && After->Pose.Equals(Record.Pose)
                && After->Kind == Record.Kind && After->Item.ByteData == Record.Item.ByteData && After->Recipient == Record.Recipient
                && After->PublicAt == Record.PublicAt && After->bWalkOver == Record.bWalkOver);
            Test.TestTrue(TEXT("and it has landed"), After && After->LandsAt == 0.);
        }
        Test.TestTrue(TEXT("a private item is still private"), Items.Take(Private, Other, false) == EMythicInventoryActionResult::InvalidRequest);

        Drops.Wait(GetDefault<UMythicLootSettings>()->PrivateDropSeconds);
        Test.TestTrue(TEXT("the saved time opens it to everyone"), !Items.Find(Private)->Recipient.IsValid()
            && Items.Take(Private, Other, false) == EMythicInventoryActionResult::Succeeded);
        Test.TestTrue(TEXT("the public item is untouched"), Items.Find(Public) != nullptr);

        for (const int32 Offset : {0, int32(sizeof(int32))}) {
            auto Damaged = Bytes;
            Damaged[Offset + 3] = 0x7f;
            FMemoryReader Bad(Damaged);
            UMythicWorldItems::FCheckpoint Refused;
            UMythicWorldItems::SerializeCheckpoint(Bad, Refused);
            Test.TestTrue(TEXT("a wrong version or count is refused"), Bad.IsError() && Refused.Records.IsEmpty());
        }
    });
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWorldItemReleaseTest, "Mythic.Itemization.WorldItem.Release",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWorldItemReleaseTest::RunTest(const FString &) {
    StartDropTest(*this, [](FDropStudy &Drops) {
        auto &Test = Drops.Study.Test;
        const FGuid Character = FGuid::NewGuid();
        auto &Player = *Drops.Study.Join(2, Character);
        auto &Other = *Drops.Study.Join();
        const double Wait = GetDefault<UMythicLootSettings>()->PrivateDropSeconds;
        const FVector Here = Player.GetPawn()->GetActorLocation();
        const auto First = Drops.Drop(DroppedAxe, 1, Here, &Player);
        Drops.Wait(Wait * 0.5);
        const auto Second = Drops.Drop(DroppedAxe, 1, Here, &Player);
        const auto *Sites = Drops.Study.Living->GetSites();
        Test.TestTrue(TEXT("both are private"), Sites->Find(First)->OnlyFor.IsValid() && Sites->Find(Second)->OnlyFor.IsValid());

        Player.Destroy();
        auto &Back = *Drops.Study.Join(2, Character);
        Test.TestEqual(TEXT("the owner finds the items again after leaving"), Drops.FindOffers(Back, First).Num(), 2);

        Drops.Wait(Wait * 0.5);
        Test.TestTrue(TEXT("each item opens at its own time"), !Sites->Find(First)->OnlyFor.IsValid() && Sites->Find(Second)->OnlyFor.IsValid());
        Test.TestTrue(TEXT("then others are offered it"),
            Drops.FindOffers(Other, First).Num() == 2 && Drops.FindOffers(Other, Second).IsEmpty());
        Drops.Wait(Wait * 0.5);
        Test.TestEqual(TEXT("the second opens later"), Drops.FindOffers(Other, Second).Num(), 2);
    });
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWorldItemReachTest, "Mythic.Itemization.WorldItem.Reach",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWorldItemReachTest::RunTest(const FString &) {
    StartDropTest(*this, [](FDropStudy &Drops) {
        auto &Test = Drops.Study.Test;
        auto &Game = *Drops.Study.Game;
        // A local player finds its world through its viewport.
        auto *Viewport = NewObject<UGameViewportClient>(GEngine);
        Viewport->Init(*Game.GetWorldContext(), &Game, false);
        Game.GetWorldContext()->GameViewport = Viewport;
        auto *Local = NewObject<ULocalPlayer>(GEngine);
        Game.AddLocalPlayer(Local, FPlatformUserId::CreateFromInternalId(0));
        auto &Player = *Drops.Study.Join();
        Player.SetPlayer(Local);
        auto &Pawn = *Player.GetPawn();

        const auto Near = Drops.Drop(DroppedAxe, 1, Pawn.GetActorLocation());
        const FVector Place = Drops.Items->Find(Near)->Pose.GetLocation();
        const auto Far = Drops.Drop(DroppedAxe, 1, Place + FVector(450., 0., 0.));
        Pawn.SetActorLocation(Place);
        auto &Attention = *Local->GetSubsystem<UMythicEntityAttentionSubsystem>();
        const auto Aim = [&Attention](const FMythicEntityPresentationInstance &Item) {
            FPlatformProcess::Sleep(1.f / Attention.GetAttentionConfiguration().DecisionRateHz);
            Attention.SetInteractionTarget(Item);
            Attention.Tick(0.f);
            return Attention.GetFocusedInstance() == Item;
        };
        Test.TestFalse(TEXT("an item out of reach does not take the focus"), Aim(Drops.FindSubject(Far)));
        Test.TestTrue(TEXT("one at the player's feet does"), Aim(Drops.FindSubject(Near)));
        Game.RemoveLocalPlayer(Local);
        Game.GetWorldContext()->GameViewport = nullptr;
    });
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWorldItemLayDownTest, "Mythic.Itemization.WorldItem.LayDown",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWorldItemLayDownTest::RunTest(const FString &) {
    const FBox Axe(FVector(-5., -20., -10.), FVector(5., 20., 90.));
    const FBox Crate(FVector(0., 0., 0.), FVector(40., 40., 50.));
    const auto Lying = Axe.TransformBy(UMythicWorldItemVisualSubsystem::LayDown(Axe, 2.f));
    TestTrue(TEXT("an axe lies on its broad side"), FMath::IsNearlyEqual(Lying.GetSize().Z, 10., 0.01));
    const auto Standing = Crate.TransformBy(UMythicWorldItemVisualSubsystem::LayDown(Crate, 2.f));
    TestTrue(TEXT("a crate stands"), Standing.GetSize().Equals(Crate.GetSize(), 0.01));
    for (const auto &Box : {Lying, Standing}) {
        TestTrue(TEXT("it touches the ground with its middle over the place"),
            FMath::IsNearlyZero(Box.Min.Z, 0.01) && FVector2D(Box.GetCenter()).IsNearlyZero(0.01));
    }
    return true;
}

#endif
