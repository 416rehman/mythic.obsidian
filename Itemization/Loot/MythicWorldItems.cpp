#include "Itemization/Loot/MythicWorldItems.h"

#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Interaction/WorldActions/MythicParticipant.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicInventoryActionTypes.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/MythicLootSettings.h"
#include "MassCommandBuffer.h"
#include "MassCommands.h"
#include "MassEntitySubsystem.h"
#include "Mythic.h"
#include "NavigationData.h"
#include "NavigationSystem.h"
#include "Player/MythicPlayerController.h"
#include "Sound/SoundBase.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/Sites/MythicWorldSites.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicWorldItems)

namespace {
bool IsFor(const UMythicWorldItems::FRecord& Record, const FMythicEntityId& User) {
    return !Record.Recipient.IsValid() || Record.Recipient == User;
}

/** The square of ground this place is in, as wide as the reach of a player who walks over items. */
FIntPoint FindSquare(const FVector& Place) {
    const double Width = GetDefault<UMythicLootSettings>()->WorldItems.WalkOverReach;
    return {FMath::FloorToInt32(Place.X / Width), FMath::FloorToInt32(Place.Y / Width)};
}
}

UMythicWorldItems* UMythicWorldItems::Find(const UWorld* World) {
    const auto* Living = World ? World->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
    return Living ? Living->GetWorldItems() : nullptr;
}

void UMythicWorldItems::Initialize(UMythicLivingWorldSubsystem& InLiving) {
    Living = &InLiving;
}

void UMythicWorldItems::Stop() {
    UMythicClockSubsystem::CancelHandle(GetWorld(), WalkOverHandle);
    UMythicClockSubsystem::CancelHandle(GetWorld(), ReleaseHandle);
    Records.Reset();
    WalkOver.Reset();
    Underfoot.Reset();
}

FMythicEntityId UMythicWorldItems::Drop(UMythicItemInstance& Item, const FVector& From, const AController* Recipient,
    bool bWalkOver, const FMythicEntityId& Victim) {
    const auto& Settings = *GetDefault<UMythicLootSettings>();
    const auto* Definition = Item.GetItemDefinition();
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    FRecord Record;
    if (Recipient) {
        Record.Recipient = MythicCurrency::ResolveEntityId(Recipient);
        Record.PublicAt = Now + Settings.PrivateDropSeconds;
    }
    if (!Definition || From.ContainsNaN() || (Recipient && !Record.Recipient.IsValid()) || !Record.Item.Capture(Item)) {
        UE_LOG(Myth, Error, TEXT("%s cannot be dropped at %s for %s"), *GetNameSafe(Definition), *From.ToString(), *GetNameSafe(Recipient));
        return {};
    }
    const auto Id = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::Runtime, FGuid::NewGuid());
    const bool bThrown = !Victim.IsValid();
    Record.Kind = Definition->GetPrimaryAssetId().PrimaryAssetName;
    Record.Count = Item.GetStacks();
    Record.Pose = FindRest(From, bThrown ? Settings.WorldItems.ThrowDistance : 0.f, Id);
    Record.bWalkOver = bWalkOver && Definition->StackSizeMax > 1;
    Record.LandsAt = bThrown ? Now + Settings.WorldItems.ThrowSeconds : Now;
    Record.Victim = Victim;
    Records.Add(Id, MoveTemp(Record));
    if (!AddSite(Id, bThrown ? &From : nullptr)) {
        UE_LOG(Myth, Error, TEXT("%s cannot be dropped: World Items in the Mythic Items settings has no loaded Identity"), *GetNameSafe(Definition));
        Records.Remove(Id);
        return {};
    }
    if (Recipient) ScheduleRelease();
    auto& Manager = GetWorld()->GetSubsystemChecked<UMassEntitySubsystem>()->GetMutableEntityManager();
    if (Manager.RequiresDeferredCommands()) {
        Manager.Defer().PushCommand<FMassDeferredCreateCommand>([Sites = MakeWeakObjectPtr(Living->GetSites()), Id](FMassEntityManager& Rows) {
            if (Sites.IsValid()) Sites->Show(Rows, Id);
        });
    } else {
        Living->GetSites()->Show(Manager, Id);
    }
    return Id;
}

FTransform UMythicWorldItems::FindRest(const FVector& From, float Distance, const FMythicEntityId& Id) const {
    const auto* World = GetWorld();
    FVector Place = From;
    FVector Up = FVector::UpVector;
    // A place that can be walked to never lies behind a wall.
    auto* Navigation = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
    const auto* Ground = Navigation && Distance > 0.f ? Navigation->GetDefaultNavDataInstance() : nullptr;
    FNavLocation Reachable;
    if (Ground && Navigation->GetRandomReachablePointInRadius(From, Distance, Reachable)) {
        Place = Reachable.Location + FVector::UpVector * Ground->GetConfig().AgentHeight;
    }
    FHitResult Hit;
    const FVector Bottom(Place.X, Place.Y, World->GetWorldSettings()->KillZ);
    if (World->LineTraceSingleByObjectType(Hit, Place, Bottom, ECC_WorldStatic, FCollisionQueryParams(SCENE_QUERY_STAT(MythicWorldItemRest)))) {
        Place = Hit.ImpactPoint;
        Up = Hit.ImpactNormal;
    }
    const FVector Facing = FRandomStream(GetTypeHash(Id)).GetUnitVector();
    return FTransform(FRotationMatrix::MakeFromZX(Up, Facing).ToQuat(), Place);
}

bool UMythicWorldItems::AddSite(const FMythicEntityId& Id, const FVector* ThrownFrom) {
    const auto& Settings = GetDefault<UMythicLootSettings>()->WorldItems;
    const auto& Record = Records.FindChecked(Id);
    FMythicWorldSite Site;
    Site.Pose = Record.Pose;
    Site.Identity = UMythicEntityIdentityDefinition::ResolvePrimaryAssetId(Settings.Identity);
    Site.Anchor = Record.Pose.GetLocation() + FVector::UpVector * Settings.PromptHeight;
    Site.Provider = this;
    Site.Item = Record.Kind;
    Site.bLoose = true;
    Site.OnlyFor = Record.Recipient;
    if (ThrownFrom) {
        auto& Throw = Site.Throw.Emplace();
        Throw.Start = *ThrownFrom;
        Throw.End = Record.Pose.GetLocation();
        Throw.Duration = Settings.ThrowSeconds;
        Throw.Takeoff = Record.LandsAt - Throw.Duration;
        // The path rises by a quarter of its lift in the middle.
        Throw.Lift = 4. * Settings.ThrowHeight;
    }
    if (!Living->GetSites()->Add(Id, MoveTemp(Site))) return false;
    if (Record.bWalkOver) TrackWalkOver(Id, Record);
    return true;
}

void UMythicWorldItems::Remove(const FMythicEntityId& Id) {
    FRecord Record;
    if (!Records.RemoveAndCopyValue(Id, Record)) return;
    if (Record.bWalkOver) WalkOver.RemoveSingle(FindSquare(Record.Pose.GetLocation()), Id);
    Living->GetSites()->Remove(Id);
}

EMythicInventoryActionResult UMythicWorldItems::Take(const FMythicEntityId& Id, FMythicParticipant& User, bool bTellWhenFull) {
    const auto* Record = Records.Find(Id);
    if (!Record || !IsFor(*Record, User.GetId())) return EMythicInventoryActionResult::InvalidRequest;
    TStrongObjectPtr<UMythicItemInstance> Item;
    if (!Record->Item.Stage(&User.GetItemOwner(), INDEX_NONE, Item)) {
        UE_LOG(MythSaveLoad, Error, TEXT("Item %s on the ground cannot be read: %s"), *Id.ToDebugString(), *Record->Kind.ToString());
        return EMythicInventoryActionResult::InvalidRequest;
    }
    Item->SetOwner(&User.GetItemOwner());
    const int32 Quantity = Item->GetStacks();
    const int32 Taken = !Record->Victim.IsValid() ? User.Keep(*Item) : Living->CollectNpcPossession(Id, *Item, User) ? Quantity : 0;
    if (Taken < Quantity) {
        // A quest or a perk can drop more goods while the pack changes, so the record is found again.
        if (Taken > 0) {
            auto& Rest = Records.FindChecked(Id);
            Rest.Count = Quantity - Taken;
            if (!Rest.Item.Capture(*Item)) Remove(Id);
        }
        Item->Destroy();
        if (bTellWhenFull || Taken > 0) User.Tell(NSLOCTEXT("MythicInventory", "PickupInventoryFull", "Inventory is full"), EMythicNews::Trouble);
        if (Taken == 0) return EMythicInventoryActionResult::InventoryFull;
    } else {
        Remove(Id);
    }
    if (auto* Sound = GetDefault<UMythicLootSettings>()->WorldItems.PickupSound.Get()) User.Hear(*Sound);
    return EMythicInventoryActionResult::Succeeded;
}

void UMythicWorldItems::Dismantle(const FMythicEntityId& Id, FMythicParticipant& User) {
    Remove(Id);
    const auto& Settings = *GetDefault<UMythicLootSettings>();
    TArray<USoundBase*, TInlineAllocator<4>> Sounds;
    for (const auto& Sound : Settings.WorldItems.DismantleSounds) {
        if (Sound.IsValid()) Sounds.Add(Sound.Get());
    }
    const FRandomStream Pick(GetTypeHash(Id));
    if (Sounds.Num() > 1) Sounds.RemoveSingle(LastDismantleSound.Get());
    if (!Sounds.IsEmpty()) {
        auto* Sound = Sounds[Pick.RandHelper(Sounds.Num())];
        LastDismantleSound = Sound;
        User.Hear(*Sound, Pick.FRandRange(Settings.DismantleSoundVolume.Min, Settings.DismantleSoundVolume.Max),
            Pick.FRandRange(Settings.DismantleSoundPitch.Min, Settings.DismantleSoundPitch.Max));
    }
    User.Tell(NSLOCTEXT("MythicWorldItem", "Dismantled", "Dismantled"), EMythicNews::Progress);
}

void UMythicWorldItems::GatherActions(const FMythicParticipant& User, const FMythicEntityId& Subject,
    TArray<FMythicWorldActionOffer>& Offers) const {
    const auto* Record = Records.Find(Subject);
    if (!Record || !IsFor(*Record, User.GetId())) return;
    const auto& Settings = *GetDefault<UMythicLootSettings>();
    if (auto* Take = Settings.WorldItemPickupAction.Get()) {
        Offers.Emplace(*Take, FMythicActionEffect::Gives(UItemDefinition::FindLoaded(Record->Kind), Record->Count));
    }
    auto* Dismantling = Settings.WorldItemDismantleAction.Get();
    if (Dismantling && !Record->Victim.IsValid() && User.HasHands()) Offers.Emplace(*Dismantling, FMythicActionEffect::ChangesNothing());
}

bool UMythicWorldItems::Perform(FMythicParticipant& User, const FMythicEntityId& Subject, const FMythicWorldActionOffer& Offer,
    FGameplayTag& Failure) {
    if (Offer.Definition == GetDefault<UMythicLootSettings>()->WorldItemDismantleAction.Get()) {
        Dismantle(Subject, User);
        return true;
    }
    const auto Result = Take(Subject, User, false);
    if (Result == EMythicInventoryActionResult::Succeeded) return true;
    Failure = Result == EMythicInventoryActionResult::InventoryFull ? CONTEXT_ACTION_REASON_INVENTORY_FULL : CONTEXT_ACTION_REASON_UNAVAILABLE;
    return false;
}

void UMythicWorldItems::TrackWalkOver(const FMythicEntityId& Id, const FRecord& Record) {
    WalkOver.Add(FindSquare(Record.Pose.GetLocation()), Id);
    if (WalkOverHandle) return;
    WalkOverHandle = UMythicClockSubsystem::RegisterWorldCadence(GetWorld(), GetDefault<UMythicLootSettings>()->WorldItems.WalkOverCadence, {},
        FSimpleDelegate::CreateUObject(this, &ThisClass::TakeUnderfoot));
}

void UMythicWorldItems::TakeUnderfoot() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicWorldItems_TakeUnderfoot);
    if (WalkOver.IsEmpty()) {
        UMythicClockSubsystem::CancelHandle(GetWorld(), WalkOverHandle);
        Underfoot.Reset();
        return;
    }
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    const double Reach = GetDefault<UMythicLootSettings>()->WorldItems.WalkOverReach;
    TArray<TPair<FMythicEntityId, FMythicEntityId>> Arrivals;
    TMap<TWeakObjectPtr<AMythicPlayerController>, TArray<FMythicEntityId>> Next;
    for (auto It = GetWorld()->GetPlayerControllerIterator(); It; ++It) {
        auto* Player = Cast<AMythicPlayerController>(It->Get());
        const auto* Pawn = Player ? Player->GetPawn().Get() : nullptr;
        const auto* Life = Pawn ? UMythicLifeComponent::FindHealthComponent(Pawn) : nullptr;
        if (!Pawn || (Life && Life->IsDead())) continue;
        const FVector Feet = Pawn->GetNavAgentLocation();
        const auto Home = FindSquare(Feet);
        const auto PlayerId = MythicCurrency::ResolveEntityId(Player);
        const auto* Before = Underfoot.Find(Player);
        auto& Here = Next.Add(Player);
        for (int32 X = Home.X - 1; X <= Home.X + 1; ++X) {
            for (int32 Y = Home.Y - 1; Y <= Home.Y + 1; ++Y) {
                for (auto Near = WalkOver.CreateConstKeyIterator({X, Y}); Near; ++Near) {
                    const auto& Record = Records.FindChecked(Near.Value());
                    if (Now < Record.LandsAt || !IsFor(Record, PlayerId)
                        || FVector::DistSquared(Record.Pose.GetLocation(), Feet) > FMath::Square(Reach)) continue;
                    Here.Add(Near.Value());
                    if (!Before || !Before->Contains(Near.Value())) Arrivals.Emplace(PlayerId, Near.Value());
                }
            }
        }
    }
    Underfoot = MoveTemp(Next);
    for (const auto& [Player, Id] : Arrivals) {
        if (const auto User = FMythicParticipant::Find(*GetWorld(), Player)) Take(Id, *User, true);
    }
}

void UMythicWorldItems::ScheduleRelease() {
    double Next = TNumericLimits<double>::Max();
    for (const auto& [Id, Record] : Records) {
        if (Record.Recipient.IsValid()) Next = FMath::Min(Next, Record.PublicAt);
    }
    if (ReleaseHandle && Next == ReleaseAt) return;
    UMythicClockSubsystem::CancelHandle(GetWorld(), ReleaseHandle);
    auto* Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>();
    if (!Clock || Next == TNumericLimits<double>::Max()) return;
    ReleaseAt = Next;
    ReleaseHandle = Clock->ScheduleAt(Next, FSimpleDelegate::CreateUObject(this, &ThisClass::ReleaseDue));
}

void UMythicWorldItems::ReleaseDue() {
    ReleaseHandle = 0;
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    for (auto& [Id, Record] : Records) {
        if (!Record.Recipient.IsValid() || Record.PublicAt > Now) continue;
        Record.Recipient.Reset();
        Record.PublicAt = 0.;
        Living->GetSites()->Reveal(Id);
    }
    ScheduleRelease();
}

bool UMythicWorldItems::CaptureCheckpoint(FCheckpoint& Pending) const {
    Pending.Records = Records.FilterByPredicate([](const TPair<FMythicEntityId, FRecord>& Row) { return !Row.Value.Victim.IsValid(); });
    return true;
}

void UMythicWorldItems::SerializeCheckpoint(FArchive& Ar, FCheckpoint& Pending) {
    int32 Version = SaveVersion;
    int32 Count = Pending.Records.Num();
    Ar << Version << Count;
    // An identity, a pose, two flags, a count and the lengths of a name, a class and an item.
    constexpr int64 MinimumBytes = sizeof(uint8) + sizeof(FGuid) + 10 * sizeof(double) + 2 * sizeof(uint8) + 4 * sizeof(int32);
    if (Version != SaveVersion || Count < 0 || (Ar.IsLoading() && Count > (Ar.TotalSize() - Ar.Tell()) / MinimumBytes)) {
        Ar.SetError();
        return;
    }
    const auto Visit = [&Ar](FMythicEntityId& Id, FRecord& Record) {
        auto Kind = Record.Kind.ToString();
        uint8 bWalkOver = Record.bWalkOver;
        uint8 bPrivate = Record.Recipient.IsValid();
        Id.SerializeAuthority(Ar);
        Ar << Record.Pose << Kind << Record.Count << bWalkOver << bPrivate;
        if (bPrivate) {
            Record.Recipient.SerializeAuthority(Ar);
            Ar << Record.PublicAt;
        }
        if (Ar.IsError() || !Id.IsValid() || !Record.Pose.IsValid() || Kind.Len() >= NAME_SIZE || Record.Count <= 0 || bWalkOver > 1 || bPrivate > 1
            || Record.Recipient.IsValid() != bool(bPrivate) || !FMath::IsFinite(Record.PublicAt)) {
            Ar.SetError();
            return false;
        }
        Record.Kind = FName(*Kind);
        Record.bWalkOver = bWalkOver != 0;
        Record.Item.Visit(Ar);
        return !Ar.IsError();
    };
    if (Ar.IsLoading()) {
        Pending.Records.Reserve(Count);
        for (int32 Index = 0; Index < Count; ++Index) {
            FMythicEntityId Id;
            FRecord Record;
            if (!Visit(Id, Record)) return;
            Pending.Records.Add(Id, MoveTemp(Record));
        }
    } else {
        for (auto& [Id, Record] : Pending.Records) {
            if (!Visit(const_cast<FMythicEntityId&>(Id), Record)) return;
        }
    }
}

void UMythicWorldItems::InstallCheckpoint(FCheckpoint&& Pending) {
    for (const auto& [Id, Record] : Records) Living->GetSites()->Remove(Id);
    Stop();
    Records = MoveTemp(Pending.Records);
    for (const auto& [Id, Record] : Records) {
        if (!AddSite(Id)) UE_LOG(MythSaveLoad, Error, TEXT("Item %s cannot lie on the ground: %s"), *Id.ToDebugString(), *Record.Kind.ToString());
    }
    ScheduleRelease();
}
