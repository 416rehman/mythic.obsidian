#include "World/LivingWorld/Spawn/MythicDomesticPopulation.h"

#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Interaction/WorldActions/MythicParticipant.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Processors/MythicHusbandryProcessor.h"
#include "MassEntitySubsystem.h"
#include "Player/Proficiency/ProficiencyDefinition.h"
#include "Settings/MythicPopulationSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Farming/MythicHusbandryRules.h"
#include "World/Farming/MythicTags_Farming.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/Sites/MythicWorldSites.h"

struct UMythicDomesticPopulation::FVisit {
    const FSite* Site = nullptr;
    FMassEntityHandle Mount;
    uint32 Revision = 0;
    TOptional<FMythicCarriedStack> Stock;
    TOptional<FMythicCarriedStack> Serving;
    const UMythicNpcKindDefinition* Kind = nullptr;
    const FMythicHusbandryProfile* Diet = nullptr;
    FMassEntityHandle Hungry;
    double Deadline = 0.;
    /** Set once feed of another grade no longer mixes with what is in the trough. */
    TOptional<EMythicYieldQuality> FeedGrade;
    bool bPair = false;
    bool bReady = false;

    bool IsFeed(const FMythicCarriedStack& Stack) const {
        return Stack.Types.HasTag(TAG_Item_Feed) && (!FeedGrade || Stack.Grade == *FeedGrade);
    }
};

bool UMythicDomesticPopulation::ResolveVisit(const FMythicParticipant& User, const FMythicEntityId& Subject, FVisit& Visit) const {
    const auto* World = GetWorld();
    if (bTending || !World) return false;
    if (Subject.GetDomain() == EMythicEntityDomain::LivingWorld) {
        const auto Entity = Find(Subject);
        if (!Entity.IsSet() || !User.CanRide()) return false;
        Visit.Kind = AvailableMount(Entity, User.GetId(), User.GetLocation(), false);
        if (!Visit.Kind) return false;
        Visit.Mount = Entity;
        const auto& Mass = World->GetSubsystemChecked<UMassEntitySubsystem>()->GetEntityManager();
        Visit.Revision = Mass.GetFragmentDataChecked<FMythicSaddleFragment>(Entity).Revision;
        return true;
    }
    const auto* Site = Pens.Find(Subject);
    const auto View = WorldOwner->GetSites()->FindView(Subject);
    if (!Site || !View.IsSet() || Site->Pen.Owner != User.GetId() || !User.HasHands()) return false;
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
    const auto* Trough = Visit.Diet ? &Manager.GetFragmentDataChecked<FMythicHusbandryFragment>(Visit.Hungry) : nullptr;
    if (Trough && Trough->FedUntilTime > Now) Visit.FeedGrade = Trough->FeedTier;
    User.VisitCarried([&](const FMythicCarriedStack& Stack) {
        if (Visit.Diet && !Visit.Serving && Visit.IsFeed(Stack)) Visit.Serving = Stack;
        for (const auto* Profile : WorldOwner->GetDomesticKinds()) {
            if (!bRoom || Visit.Stock) break;
            const auto* Kind = WorldOwner->FindKind(Profile->KindTag);
            if (!Kind || Kind->Husbandry.StockItem.Get() != Stack.Definition) continue;
            Visit.Kind = Kind;
            Visit.Stock = Stack;
        }
        return (bRoom && !Visit.Stock) || (Visit.Diet && !Visit.Serving);
    });
    return true;
}

void UMythicDomesticPopulation::GatherActions(const FMythicParticipant& User, const FMythicEntityId& Subject,
    TArray<FMythicWorldActionOffer>& Offers) const {
    FVisit Visit;
    if (!ResolveVisit(User, Subject, Visit)) return;
    if (Visit.Mount.IsSet()) {
        const auto& Mass = GetWorld()->GetSubsystemChecked<UMassEntitySubsystem>()->GetEntityManager();
        Offers.Emplace(*Visit.Kind->Riding.Action,
            FMythicActionEffect::CarriesUser(Mass.GetFragmentDataChecked<FMythicNpcAgentFragment>(Visit.Mount).TopSpeed()), Visit.Revision);
        return;
    }
    const auto& Policy = UMythicPopulationSettings::Get();
    const auto Offer = [&](UMythicContextActionDefinition* Action, const FMythicActionEffect& Effect) {
        return Action ? &Offers.Emplace_GetRef(*Action, Effect, Visit.Revision) : nullptr;
    };
    TArray<FMythicOfferedGoods> Produce, Ready;
    const auto& Manager = GetWorld()->GetSubsystem<UMassEntitySubsystem>()->GetEntityManager();
    for (const auto Member : Visit.Site->Herd) {
        const auto Kind = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Member).GetKindTag();
        const auto* Item = WorldOwner->FindKind(Kind)->Husbandry.Produce.Get();
        if (!Item) continue;
        Produce.Add({Item});
        if (const int32 Units = Manager.GetFragmentDataChecked<FMythicHusbandryFragment>(Member).Total()) Ready.Add({Item, 1.f, Units});
    }
    const auto Growth = FMythicActionEffect::Grows(FMythicActionEffect::Gives(Produce));
    if (Visit.bReady) Offer(Policy.CollectAction.Get(), FMythicActionEffect::Gives(Ready));
    if (Visit.bPair) Offer(Policy.BreedAction.Get(), Growth);
    if (auto* Feed = Visit.Diet ? Offer(Policy.FeedAction.Get(), Growth) : nullptr) {
        Feed->Require(User, [Visit](const FMythicCarriedStack& Stack) { return Visit.IsFeed(Stack); }, 1, CONTEXT_ACTION_REASON_NO_ITEM);
    }
    if (auto* Stock = Visit.Site->Herd.Num() < Policy.PenCapacity ? Offer(Policy.StockAction.Get(), Growth) : nullptr) {
        Stock->Require(User, [this](const FMythicCarriedStack& Stack) {
            return WorldOwner->GetDomesticKinds().ContainsByPredicate([&](const auto* Profile) {
                const auto* Kind = WorldOwner->FindKind(Profile->KindTag);
                return Kind && Kind->Husbandry.StockItem.Get() == Stack.Definition;
            });
        }, 1, CONTEXT_ACTION_REASON_NO_ITEM);
    }
}

bool UMythicDomesticPopulation::Perform(FMythicParticipant& User, const FMythicEntityId& Subject, const FMythicWorldActionOffer& Offer,
    FGameplayTag& Failure) {
    FVisit Visit;
    Failure = CONTEXT_ACTION_REASON_UNAVAILABLE;
    if (!ResolveVisit(User, Subject, Visit)) return false;
    if (Visit.Mount.IsSet()) return User.Ride(Visit.Mount, *Visit.Kind);
    const auto& Pen = Visit.Site->Pen;
    TGuardValue<bool> Tending(bTending, true);
    const auto& Policy = UMythicPopulationSettings::Get();
    FText News;
    if (Offer.Definition == Policy.CollectAction.Get()) {
        if (Collect(User, Pen)) return true;
        News = NSLOCTEXT("Husbandry", "Full", "Make room in your pack. Your produce will keep.");
    } else if (Offer.Definition == Policy.FeedAction.Get()) {
        if (!Visit.Serving || !User.Consume(*Visit.Serving, 1)) return false;
        auto& Manager = GetWorld()->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
        auto& Feed = Manager.GetFragmentDataChecked<FMythicHusbandryFragment>(Visit.Hungry);
        const double Now = UMythicClockSubsystem::Now(*GetWorld());
        UMythicHusbandryProcessor::Accrue(Feed, *Visit.Diet, Now, GetDefault<UMythicWorldSimulationSettings>()->Breeding);
        Feed.FeedTier = Visit.Serving->Grade;
        Feed.LastSampleTime = Now;
        Feed.FedUntilTime = Visit.Deadline;
        RefreshPen(Pen.Id);
        News = NSLOCTEXT("Husbandry", "Fed", "Fed one member of the flock.");
    } else {
        const bool bBreed = Offer.Definition == Policy.BreedAction.Get();
        const bool bAdded = bBreed ? UMythicHusbandryProcessor::Breed(*this, Pen)
            : UMythicHusbandryProcessor::Admit(*this, Pen, *Visit.Kind).IsSet();
        if (bAdded) {
            if (!bBreed) User.Consume(*Visit.Stock, 1);
            News = FText::Format(NSLOCTEXT("Husbandry", "Grew", "Flock grew to {0} of {1}."), Members(Pen.Id).Num(), Policy.PenCapacity);
        } else {
            News = NSLOCTEXT("Husbandry", "Blocked", "No clear ground in the paddock. Nothing spent.");
        }
    }
    const bool bDone = Visit.Site->Revision != Offer.Revision;
    if (bDone) Failure = {};
    User.Tell(News, bDone ? EMythicNews::Progress : EMythicNews::Trouble);
    return bDone;
}

bool UMythicDomesticPopulation::Collect(FMythicParticipant& User, const FMythicPen& Pen) {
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
        auto& Feed = Manager.GetFragmentDataChecked<FMythicHusbandryFragment>(Member);
        UMythicHusbandryProcessor::Accrue(Feed, Kind, Now, Breeding);
        int32 Collected = 0;
        for (int32 i = 0; i < UE_ARRAY_COUNT(Feed.Stored); ++i) {
            if (!Manager.IsEntityActive(Member)) break;
            const int32 Units = Manager.GetFragmentDataChecked<FMythicHusbandryFragment>(Member).Stored[i];
            if (!Units) continue;
            FMythicCreateItemRequest Request;
            Request.OwningActor = &User.GetItemOwner();
            Request.ItemDefinition = Kind.Produce;
            Request.Quantity = Units;
            Request.YieldQualityOverride = FMythicYieldQuality::TierFromIndex(i + 1);
            const auto Result = Factory->CreateItemReady(Request);
            if (!Result.IsSuccess()) continue;
            const int32 Granted = User.Keep(*Result.Item);
            if (Granted < Units) Result.Item->Destroy();
            if (!Granted) continue;
            if (Manager.IsEntityActive(Member)) Manager.GetFragmentDataChecked<FMythicHusbandryFragment>(Member).Stored[i] -= Granted;
            Collected += Granted;
        }
        if (!Collected) continue;
        const bool bTeaches = Kind.XpNoGainAtOrAboveLevel <= 0 || User.GetLevel(Kind.Farming) < Kind.XpNoGainAtOrAboveLevel;
        if (Kind.Farming && Kind.FarmingXPPerUnit > 0.f && bTeaches) User.Learn(Kind.Farming, Kind.FarmingXPPerUnit * Collected);
        Total += Collected;
    }
    if (!Total) return false;
    RefreshPen(Pen.Id);
    User.Record(TAG_Stat_Husbandry_ProduceCollected, Total);
    return true;
}
