#include "World/LivingWorld/Spawn/MythicDomesticPopulation.h"

#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Itemization/Inventory/Fragments/Passive/YieldQualityFragment.h"
#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Replication/MythicNpcReplication.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Mass/Processors/MythicHusbandryProcessor.h"
#include "MassEntitySubsystem.h"
#include "AI/Mounts/MythicRiddenPawn.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Player/Proficiency/ProficiencyComponent.h"
#include "Player/Proficiency/ProficiencyDefinition.h"
#include "Progression/MythicStatLedgerComponent.h"
#include "Settings/MythicPopulationSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Farming/MythicFarmPlot.h"
#include "World/Farming/MythicHusbandryRules.h"
#include "World/Farming/MythicTags_Farming.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/Sites/MythicWorldSites.h"

struct UMythicDomesticPopulation::FVisit {
    const FSite* Site = nullptr;
    FMassEntityHandle Mount;
    uint32 Revision = 0;
    UMythicItemInstance* Stock = nullptr;
    UMythicItemInstance* Serving = nullptr;
    const UMythicNpcKindDefinition* Kind = nullptr;
    const FMythicHusbandryProfile* Diet = nullptr;
    FMassEntityHandle Hungry;
    double Deadline = 0.;
    bool bPair = false;
    bool bReady = false;

    bool Check(FGameplayTag Action, int64 Observed, FGameplayTag& Failure) const {
        Failure = CONTEXT_ACTION_REASON_UNAVAILABLE;
        if ((!Site && !Mount.IsSet()) || !Action.IsValid()) return false;
        if (Observed != Revision) {
            Failure = CONTEXT_ACTION_REASON_STALE;
            return false;
        }
        const auto& Policy = UMythicPopulationSettings::Get();
        if ((Mount.IsSet() && Kind->Riding.Action->ActionTag == Action)
            || (Stock && Policy.StockAction.IsValid() && Policy.StockAction->ActionTag == Action)
            || (Serving && Policy.FeedAction.IsValid() && Policy.FeedAction->ActionTag == Action)
            || (bPair && Policy.BreedAction.IsValid() && Policy.BreedAction->ActionTag == Action)
            || (bReady && Policy.CollectAction.IsValid() && Policy.CollectAction->ActionTag == Action)) {
            Failure = {};
            return true;
        }
        return false;
    }
};

bool UMythicDomesticPopulation::ResolveVisit(AController* Viewer, FMythicEntityPresentationInstance Subject, FVisit& Visit) const {
    auto* Controller = Cast<AMythicPlayerController>(Viewer);
    auto* World = GetWorld();
    if (bTending || !World || !Controller || !Controller->HasAuthority() || !Controller->GetPawn()
        || Controller->GetWorld() != World || UMythicInventoryComponent::IsOwnerMutationFrozen(Controller)) return false;
    const auto* Player = Controller->GetPlayerState<AMythicPlayerState>();
    const auto* Registry = World->GetSubsystem<UMythicEntityPresentationRegistry>();
    const auto* Views = World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    FMythicEntityId Id;
    if (!Registry || !Views || !Player || !Registry->ResolveAuthorityEntity(Subject, Id)) return false;
    if (Id.GetDomain() == EMythicEntityDomain::LivingWorld) {
        auto* Rider = Controller->GetPawn<AMythicCharacter_Player>();
        const auto Entity = Find(Id);
        if (!Rider || !Entity.IsSet() || Entity != Views->Resolve(Subject) || !AMythicRiddenPawn::CanRide(*Rider)) return false;
        Visit.Kind = AvailableMount(Entity, Player->GetPersistentEntityId(), Rider->GetActorLocation(), false);
        if (!Visit.Kind) return false;
        Visit.Mount = Entity;
        const auto& Mass = World->GetSubsystemChecked<UMassEntitySubsystem>()->GetEntityManager();
        Visit.Revision = Mass.GetFragmentDataChecked<FMythicSaddleFragment>(Entity).Revision;
        return true;
    }
    const auto* Site = Pens.Find(Id);
    const auto View = WorldOwner->GetSites()->FindView(Id);
    if (!Site || !View.IsSet() || View != Views->Resolve(Subject) || Site->Pen.Owner != Player->GetPersistentEntityId()) return false;
    const auto& Manager = World->GetSubsystem<UMassEntitySubsystem>()->GetEntityManager();
    if (!Manager.IsEntityActive(View)) return false;
    Visit.Site = Site;
    Visit.Revision = Site->Revision;
    const double Now = UMythicClockSubsystem::Now(*World);
    double Least = TNumericLimits<double>::Max();
    for (const auto Member : Site->Herd) {
        const auto& Feed = Manager.GetFragmentDataChecked<FMythicHusbandryFragment>(Member);
        Visit.bReady |= Feed.Total() > 0;
        if (Feed.FedUntilTime >= Least) continue;
        const auto& Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Member);
        const auto& Diet = WorldOwner->FindKind(Identity.GetKindTag())->Husbandry;
        const double Room = Diet.MaxFeedBankSeconds - FMath::Max(0., Feed.FedUntilTime - Now);
        if (Diet.FeedSecondsPerUnit <= 0.f || Room < Diet.FeedSecondsPerUnit) continue;
        Least = Feed.FedUntilTime;
        Visit.Diet = &Diet;
        Visit.Hungry = Member;
        Visit.Deadline = FMythicHusbandryRules::ExtendFedUntil(Now, Least, Diet.FeedSecondsPerUnit, Diet.MaxFeedBankSeconds);
    }
    FMassEntityHandle First, Second;
    Visit.bPair = UMythicHusbandryProcessor::FindParents(Manager, Site->Herd, Now, First, Second);
    const bool bRoom = Site->Herd.Num() < UMythicPopulationSettings::Get().PenCapacity;
    for (const auto* Inventory : Controller->GetInventoryView()) {
        if (!Inventory) continue;
        for (const auto& Slot : Inventory->GetAllSlots()) {
            if ((!bRoom || Visit.Stock) && (!Visit.Diet || Visit.Serving)) return true;
            auto* Item = Slot.SlottedItemInstance.Get();
            if (!Item || !Slot.bCanPlayerTake || Item->GetStacks() <= 0 || !Item->GetItemDefinition()
                || UMythicInventoryComponent::IsItemMutationFrozen(Item)) continue;
            if (Visit.Diet && !Visit.Serving && Item->HasTypeTag(TAG_Item_Feed)) {
                const auto& Feed = Manager.GetFragmentDataChecked<FMythicHusbandryFragment>(Visit.Hungry);
                if (Feed.FedUntilTime <= Now || Feed.FeedTier == UYieldQualityFragment::GetTierOfInstance(Item)) Visit.Serving = Item;
            }
            if (!bRoom || Visit.Stock) continue;
            for (const auto* Profile : WorldOwner->GetDomesticKinds()) {
                const auto* Kind = WorldOwner->FindKind(Profile->KindTag);
                if (Kind && Kind->Husbandry.StockItem.Get() == Item->GetItemDefinition()) {
                    Visit.Kind = Kind;
                    Visit.Stock = Item;
                    break;
                }
            }
        }
    }
    return true;
}

void UMythicDomesticPopulation::GatherContextActions_Implementation(AController* Viewer, FMythicEntityPresentationInstance Subject,
    TArray<FMythicContextActionOffer>& Offers) const {
    FVisit Visit;
    if (!ResolveVisit(Viewer, Subject, Visit)) return;
    const auto& Policy = UMythicPopulationSettings::Get();
    auto Offer = [&](UMythicContextActionDefinition* Action, bool bAvailable) {
        if (!Action || (!bAvailable && !Action->bExplainWhenUnavailable)) return;
        auto& Row = Offers.AddDefaulted_GetRef();
        Row.Definition = Action;
        Row.SourceRevision = Visit.Revision;
        Row.Availability = bAvailable ? EMythicContextActionAvailability::Available : EMythicContextActionAvailability::UnavailableWithReason;
        if (!bAvailable) Row.UnavailableReasonTag = CONTEXT_ACTION_REASON_UNAVAILABLE;
    };
    if (Visit.Mount.IsSet()) {
        Offer(Visit.Kind->Riding.Action, true);
        return;
    }
    if (Visit.bReady) Offer(Policy.CollectAction.Get(), true);
    if (Visit.bPair) Offer(Policy.BreedAction.Get(), true);
    if (Visit.Diet) Offer(Policy.FeedAction.Get(), Visit.Serving != nullptr);
    if (Visit.Site->Herd.Num() < Policy.PenCapacity) Offer(Policy.StockAction.Get(), Visit.Stock != nullptr);
}

bool UMythicDomesticPopulation::CanExecuteContextAction_Implementation(AController* Viewer, FMythicEntityPresentationInstance Subject,
    FGameplayTag Action, int64 Revision, FGameplayTag& Failure) const {
    FVisit Visit;
    ResolveVisit(Viewer, Subject, Visit);
    return Visit.Check(Action, Revision, Failure);
}

bool UMythicDomesticPopulation::ExecuteContextAction_Implementation(AController* Viewer, FMythicEntityPresentationInstance Subject,
    FGameplayTag Action, int64 Revision, FGameplayTag& Failure) {
    FVisit Visit;
    ResolveVisit(Viewer, Subject, Visit);
    if (!Visit.Check(Action, Revision, Failure)) return false;
    auto& Controller = *CastChecked<AMythicPlayerController>(Viewer);
    if (Visit.Mount.IsSet()) {
        if (Ride(Controller, Visit.Mount, *Visit.Kind)) return true;
        Failure = CONTEXT_ACTION_REASON_UNAVAILABLE;
        return false;
    }
    const auto& Pen = Visit.Site->Pen;
    TGuardValue<bool> Tending(bTending, true);
    const auto& Policy = UMythicPopulationSettings::Get();
    FMythicHudNotice Notice;
    Notice.Kind = EMythicNoticeKind::Progression;
    if (Policy.CollectAction.IsValid() && Policy.CollectAction->ActionTag == Action) {
        if (Collect(Controller, Pen)) return true;
        Notice.Text = NSLOCTEXT("Husbandry", "Full", "Make room in your pack. Your produce will keep.");
    } else if (Policy.FeedAction.IsValid() && Policy.FeedAction->ActionTag == Action) {
        auto& Manager = GetWorld()->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
        auto& Feed = Manager.GetFragmentDataChecked<FMythicHusbandryFragment>(Visit.Hungry);
        const double Now = UMythicClockSubsystem::Now(*GetWorld());
        UMythicHusbandryProcessor::Accrue(Feed, *Visit.Diet, Now, GetDefault<UMythicWorldSimulationSettings>()->Breeding);
        Feed.FeedTier = UYieldQualityFragment::GetTierOfInstance(Visit.Serving);
        Feed.LastSampleTime = Now;
        Feed.FedUntilTime = Visit.Deadline;
        RefreshPen(Pen.Id);
        Visit.Serving->ConsumeItem(1);
        Notice.Text = NSLOCTEXT("Husbandry", "Fed", "Fed one member of the flock.");
    } else {
        const bool bBreed = Policy.BreedAction.IsValid() && Policy.BreedAction->ActionTag == Action;
        const bool bAdded = bBreed ? UMythicHusbandryProcessor::Breed(*this, Pen)
            : UMythicHusbandryProcessor::Admit(*this, Pen, *Visit.Kind).IsSet();
        if (bAdded) {
            if (!bBreed) Visit.Stock->ConsumeItem(1);
            Notice.Text = FText::Format(NSLOCTEXT("Husbandry", "Grew", "Flock grew to {0} of {1}."),
                Members(Pen.Id).Num(), Policy.PenCapacity);
        } else {
            Notice.Text = NSLOCTEXT("Husbandry", "Blocked", "No clear ground in the paddock. Nothing spent.");
        }
    }
    if (Visit.Site->Revision == Revision) {
        Failure = CONTEXT_ACTION_REASON_UNAVAILABLE;
        Notice.Kind = EMythicNoticeKind::Warning;
    }
    Controller.ClientRaiseHudNotice(Notice);
    return !Failure.IsValid();
}

bool UMythicDomesticPopulation::Collect(AMythicPlayerController& Controller, const FMythicPen& Pen) {
    auto* Factory = GetWorld()->GetGameInstance()->GetSubsystem<UMythicItemFactorySubsystem>();
    if (!Factory) return false;
    auto& Manager = GetWorld()->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
    const auto& Breeding = GetDefault<UMythicWorldSimulationSettings>()->Breeding;
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    int32 Total = 0;
    // Inventory events may relocate rows. Only retain handles over a grant.
    TArray<FMassEntityHandle, TInlineAllocator<4>> Herd(Members(Pen.Id));
    for (const auto Member : Herd) {
        if (!Manager.IsEntityActive(Member)) continue;
        const auto& Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Member);
        const auto& Kind = WorldOwner->FindKind(Identity.GetKindTag())->Husbandry;
        if (!Kind.Produce) continue;
        auto* Inventory = Controller.GetInventoryForItemDefinition(Kind.Produce);
        if (!Inventory) continue;
        auto& Feed = Manager.GetFragmentDataChecked<FMythicHusbandryFragment>(Member);
        UMythicHusbandryProcessor::Accrue(Feed, Kind, Now, Breeding);
        int32 Collected = 0;
        for (int32 i = 0; i < UE_ARRAY_COUNT(Feed.Stored); ++i) {
            if (!Manager.IsEntityActive(Member)) break;
            const int32 Units = Manager.GetFragmentDataChecked<FMythicHusbandryFragment>(Member).Stored[i];
            if (!Units) continue;
            FMythicCreateItemRequest Request;
            Request.OwningActor = Inventory->GetOwner();
            Request.ItemDefinition = Kind.Produce;
            Request.Quantity = Units;
            Request.YieldQualityOverride = FMythicYieldQuality::TierFromIndex(i + 1);
            const auto Result = Factory->CreateItemReady(Request);
            if (!Result.IsSuccess()) continue;
            const int32 Granted = Inventory->AddToAnySlot(Result.Item);
            if (Granted < Units) Result.Item->Destroy();
            if (!Granted) continue;
            if (Manager.IsEntityActive(Member)) Manager.GetFragmentDataChecked<FMythicHusbandryFragment>(Member).Stored[i] -= Granted;
            Collected += Granted;
            Inventory->NotifyOwnerItemAcquired(Kind.Produce, Granted);
        }
        if (!Collected) continue;
        if (Kind.Farming && Kind.FarmingXPPerUnit > 0.f && (Kind.XpNoGainAtOrAboveLevel <= 0
            || AMythicFarmPlot::ResolveProficiencyLevel(&Controller, Kind.Farming) < Kind.XpNoGainAtOrAboveLevel)) {
            if (auto* Tracks = const_cast<UProficiencyComponent*>(Controller.GetProficiencyComponent())) {
                Tracks->GrantProficiencyXP(Kind.Farming, Kind.FarmingXPPerUnit * Collected);
            }
        }
        Total += Collected;
    }
    if (!Total) return false;
    RefreshPen(Pen.Id);
    if (auto* Player = Controller.GetPlayerState<AMythicPlayerState>()) {
        if (auto* Ledger = Player->GetStatLedgerComponent()) Ledger->RecordStat(TAG_Stat_Husbandry_ProduceCollected, Total);
    }
    return true;
}
