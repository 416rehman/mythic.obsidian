#include "AI/Cognition/MythicErrands.h"

#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "AI/Cognition/MythicWorthRules.h"
#include "Algo/AnyOf.h"
#include "CollisionQueryParams.h"
#include "Engine/World.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Interaction/WorldActions/MythicParticipant.h"
#include "Interaction/WorldActions/MythicWorldActions.h"
#include "Itemization/Inventory/MythicItemBenefit.h"
#include "Itemization/Inventory/MythicResidentPack.h"
#include "Mass/MythicCombatContactProxySubsystem.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommonFragments.h"
#include "MassEntityManager.h"
#include "MassEntityView.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicDecisionSettings.h"
#include "Settings/MythicValuesSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/Death/MythicGraves.h"
#include "World/Harvesting/MythicHarvestWorldSubsystem.h"
#include "World/LivingWorld/Changes/MythicStores.h"
#include "World/LivingWorld/Crime/MythicJusticeSubsystem.h"
#include "World/LivingWorld/Crime/MythicTestimony.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/Senses/MythicEyes.h"
#include "World/LivingWorld/Senses/MythicSigns.h"
#include "World/LivingWorld/Social/MythicNpcMinds.h"
#include "World/LivingWorld/Social/MythicPeople.h"
#include "World/LivingWorld/Social/SocialGraph.h"
#include "World/LivingWorld/Spawn/MythicDomesticPopulation.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/Sites/MythicWorldSites.h"
#include "World/Switches/MythicMovingPartSubsystem.h"
#include "World/Switches/MythicSwitchComponent.h"

TRACE_DECLARE_INT_COUNTER(MythicErrandCount, TEXT("Mythic/Decision/Errands"));
TRACE_DECLARE_INT_COUNTER(MythicErrandSearches, TEXT("Mythic/Decision/ErrandSearches"));
TRACE_DECLARE_INT_COUNTER(MythicErrandLooks, TEXT("Mythic/Decision/ErrandLooks"));

namespace {
/** True when the routine itself is something to do: a beat to walk, or a way to go. */
bool HasDuty(const UMythicLivingWorldSubsystem& Living, const FMassEntityView& View) {
    const auto& Identity = View.GetFragmentData<FMythicIdentityFragment>();
    const auto& Schedule = View.GetFragmentData<FMythicScheduleFragment>();
    if (Schedule.Phase == EMythicSchedulePhase::Travel) return true;
    if (Schedule.Phase != EMythicSchedulePhase::Work) return false;
    const auto* Role = Living.GetRoleCatalog().Find(Identity.GetRoleTag());
    return Identity.Cell != Schedule.WorkCell || (Role && Role->CanFight());
}

/** The utility of what the NPC does without an errand. */
float FindIntention(const UMythicLivingWorldSubsystem& Living, const FMassEntityView& View, double Now) {
    const auto& Agent = View.GetFragmentData<FMythicNpcAgentFragment>();
    // A fight is over once the winner has decided about everybody who gave up. The day's work waits until then.
    if (Agent.bEngaged || Agent.bEscaping || Living.GetPeople()->HasAtMercy(View.GetFragmentData<FMythicIdentityFragment>().GetEntityId())) return 0.f;
    const auto& Intention = View.GetFragmentData<FMythicSocialFragment>().Intention;
    // Following a leader counts as much as the most important routine.
    const float Leader = Agent.bInParty ? UMythicDecisionSettings::Get().Utility.RoutineCeiling : 0.f;
    if (!Intention.IsActive(Now)) return Leader;
    switch (Intention.Type) {
        case EMythicDesireType::Trade:
        case EMythicDesireType::Socialize:
        case EMythicDesireType::JoinPlayer:
        case EMythicDesireType::Exploit:
            // An errand is how somebody acts on these, so they do not hold it back.
            return Leader;
        case EMythicDesireType::FollowSchedule:
            return HasDuty(Living, View) ? FMath::Max(Intention.Utility, Leader) : Leader;
        default:
            return FMath::Max(Intention.Utility, Leader);
    }
}

bool IsOnPost(const FMassEntityView& View) {
    const auto& Agent = View.GetFragmentData<FMythicNpcAgentFragment>();
    const auto* Post = View.GetFragmentDataPtr<FMythicPlacementFragment>();
    return !Agent.bEngaged && !Agent.bEscaping && Post && Post->bStationary
        && View.GetFragmentData<FMythicScheduleFragment>().Phase == EMythicSchedulePhase::Work;
}

FString NameDeed(const FMythicOpportunity& Row) {
    return Row.Choice.IsValid() ? Row.Choice.ToString() : Row.Action.ToString();
}

bool CanSetOut(const FMassEntityView& View) {
    const auto* Agent = View.GetFragmentDataPtr<FMythicNpcAgentFragment>();
    return Agent && View.GetFragmentDataPtr<FMythicNpcFightFragment>() && !Agent->bConversing && !Agent->IsAirborne()
        && !View.HasTag<FMythicRiddenTag>() && !View.HasTag<FMythicDeadTag>();
}

const TCHAR* ExplainStay(const FMassEntityView& View) {
    const auto* Agent = View.IsSet() ? View.GetFragmentDataPtr<FMythicNpcAgentFragment>() : nullptr;
    if (!Agent || !View.GetFragmentDataPtr<FMythicPersonalityFragment>()) return TEXT("Only follows the schedule, because no player is near");
    if (View.HasTag<FMythicDeadTag>()) return TEXT("Is dead");
    if (View.HasTag<FMythicRiddenTag>()) return TEXT("Carries a rider");
    if (Agent->bConversing) return TEXT("Talks with a player");
    if (Agent->IsAirborne()) return TEXT("Is in the air");
    return TEXT("Is stunned or frozen");
}
}

struct FMythicErrands::FSeeker {
    FSeeker(UMythicLivingWorldSubsystem& InLiving, const FMassEntityView& InView, const FMythicParticipant& InUser,
        const FMythicWorthRules& InRules, double InNow)
        : Living(InLiving), View(InView), User(InUser), Rules(InRules), Fight(InView.GetFragmentData<FMythicNpcFightFragment>()),
          Now(InNow), Center(InUser.GetLocation()), Air(FMythicAir::Read(InUser.GetWorld())), Held(FMythicResidentPack::Hold(InLiving, InUser.GetId())) {
        if (Held) Carried = *Held;
        const auto& Tuning = UMythicDecisionSettings::Get().Errands;
        const auto& Schedule = View.GetFragmentData<FMythicScheduleFragment>();
        const bool bAwayFromWork = Schedule.Phase == EMythicSchedulePhase::Work
            && View.GetFragmentData<FMythicIdentityFragment>().Cell != Schedule.WorkCell;
        Phase = bAwayFromWork ? EMythicSchedulePhase::Travel : Schedule.Phase;
        Look = FMythicEyes::Of(Living, View, User.GetId(), Now, Air);
        // They look around, so nothing is behind them.
        if (Look) Look->Cosine = -1.;
        Speed = View.GetFragmentData<FMythicNpcAgentFragment>().Pace(Rules.IsThreatened());
        // Nobody goes far in the middle of a fight, and somebody who cannot walk goes nowhere.
        Reach = Speed <= 0. ? 0. : Rules.IsThreatened() ? Fight.Awareness : FMath::Max(Tuning.FamiliarRange, Fight.Awareness);
    }

    float FindCost(double Distance, float Seconds) const {
        return UMythicDecisionSettings::Get().Errands.TravelCost * static_cast<float>((Distance + Seconds * Speed) / Reach);
    }

    bool HasRoom(const UItemDefinition* Goods) {
        const auto* Known = Fits.Find(Goods);
        return Known ? *Known : Fits.Add(Goods, FMythicResidentPack::HasRoom(Living, User.GetId(), *Goods));
    }

    bool IsNear(const FVector& Anchor) const { return FVector::DistSquaredXY(Center, Anchor) <= FMath::Square(Fight.Awareness); }

    /** True when they can make out what is at Place. Walls are left to the sight lines. */
    bool MakesOut(const FVector& Place, const FMythicPresence& Other) const {
        return Look && FMythicSightCheck::Make(*Look, Place, Other, Air).Judge() == EMythicSight::Seen;
    }

    /** People know what stands around their home and what their own side owns. Everything else has to be seen. */
    bool Knows(const FSubject& Subject, const FMythicActionEffect& Effect) const {
        return Subject.bStands && (!Effect.Wrongs.IsOwned() || Rules.Shares(Effect.Wrongs));
    }

    /** Within Range, in centimeters, they can do it from where they stand. */
    FMythicOpportunity Rate(const FSubject& Subject, const FMythicActionEffect& Effect, float Worth, float Range,
        TConstArrayView<FMythicNeededGoods> Needs = {}) const {
        FMythicOpportunity Row;
        Row.Subject = Subject.Id;
        Row.Anchor = Subject.Anchor;
        Row.Reach = Range;
        Row.Seconds = Effect.Seconds;
        Row.Waits = Effect.Waits;
        Row.Rounds = Effect.Rounds;
        Row.Worth = Worth;
        Row.Carries = Effect.Carries;
        Row.bForMany = Effect.bForMany;
        Row.Cost = Rules.WeighWrong(Effect) + Rules.WeighLoss(Effect, Needs, Carried)
            + FindCost(FMath::Max(0., FVector::Dist2D(Center, Subject.Anchor) - Range * UMythicDecisionSettings::Get().Errands.ReachShare),
                Effect.Seconds * Effect.Rounds);
        if (!Effect.bLater) Row.Goods = Effect.Goods;
        return Row;
    }

    UMythicLivingWorldSubsystem& Living;
    const FMassEntityView& View;
    const FMythicParticipant& User;
    const FMythicWorthRules& Rules;
    const FMythicNpcFightFragment& Fight;
    double Now;
    FVector Center;
    FMythicAir Air;
    /** Unset for somebody who sees nothing. */
    TOptional<FMythicViewpoint> Look;
    EMythicSchedulePhase Phase;
    double Speed;
    /** How far the NPC goes for something. */
    double Reach;
    TSharedPtr<const TArray<FMythicCarriedStack>> Held;
    TConstArrayView<FMythicCarriedStack> Carried;
    /** The same goods lie in many places, so the pack is asked once. */
    TMap<const UItemDefinition*, bool> Fits;
    TArray<FMythicWorldActionOffer> Offers;
    /** Useful things that others around may not know about. */
    TArray<FMythicKnownPlace> Seen;
    /** What the NPC remembered and is no longer there. */
    TArray<FMythicEntityId> Gone;
    /** What lies around in plain view, such as a body. */
    TArray<FMythicEntityId> Noticed;
    /** Signs that need no answer any more, because whoever made them stands in view. */
    TArray<FMythicEntityId> Answered;
};

void FMythicErrands::Reset(FMassEntityManager& Manager) {
    for (const auto& [Id, Errand] : Errands) End(Manager, Id, Errand);
    Errands.Reset();
    Avoided.Reset();
    Searches.Reset();
    Begun.Reset();
    Glances.Reset();
}

float FMythicErrands::FindResolve(const FErrand& Errand) {
    return Errand.Utility + UMythicDecisionSettings::Get().Cognition.DesireHysteresis;
}

void FMythicErrands::Drop(FMassEntityManager& Manager, const FMythicEntityId& Id) {
    FErrand Errand;
    if (Errands.RemoveAndCopyValue(Id, Errand)) End(Manager, Id, Errand);
}

TConstArrayView<FMythicWant> FMythicErrands::FindWants(const FMythicEntityId& Id) const {
    const auto* Errand = Errands.Find(Id);
    return Errand ? MakeConstArrayView(Errand->Wants) : TConstArrayView<FMythicWant>();
}

FString FMythicErrands::Describe(const FMythicEntityId& Id) const {
    const auto* Errand = Errands.Find(Id);
    if (!Errand) return {};
    auto Text = FString::Printf(TEXT("%s %s worth %.2f%s%s"), *Errand->Action.ToString(), *Errand->Choice.ToString(), Errand->Utility,
        Errand->bInPlace ? TEXT(" there") : TEXT(""), Errand->bUrgent ? TEXT(" urgent") : TEXT(""));
    for (const auto& Next : Errand->Purpose) Text += TEXT(" > ") + Next;
    return Text;
}

TArray<FString> FMythicErrands::Explain(const FMassEntityManager& Manager, FMassEntityHandle Entity, const FMythicEntityId& Id, double Now) const {
    const auto View = FMassEntityView::TryMakeView(Manager, Entity);
    const auto Rules = FMythicWorthRules::Read(Living, Id);
    const auto User = FMythicParticipant::Find(*Living.GetWorld(), Id);
    if (!View.IsSet() || !Rules || !User || !CanSetOut(View)) return {ExplainStay(View)};
    const auto& Settings = UMythicDecisionSettings::Get();
    const auto& Mind = View.GetFragmentData<FMythicSocialFragment>();
    const float Bar = FMath::Max(FindIntention(Living, View, Now), Settings.Errands.MinUtility);
    TArray<FString> Lines;
    Lines.Add(FString::Printf(TEXT("%s, needs more than %.2f, %s%s"), *StaticEnum<EMythicSchedulePhase>()->GetNameStringByValue(
            static_cast<int64>(View.GetFragmentData<FMythicScheduleFragment>().Phase)), Bar, *Rules->Describe(),
        IsOnPost(View) ? TEXT(", stays at a post unless something happens") : *FString::Printf(TEXT(", looks again in %.0f s"), FMath::Max(0., Mind.NextSearch - Now))));
    const auto Doing = Describe(Id);
    if (!Doing.IsEmpty()) Lines.Add(TEXT("Doing ") + Doing);
    for (const auto& Stack : FMythicResidentPack::Read(Living, Id)) {
        Lines.Add(FString::Printf(TEXT("Carries %d %s"), Stack.Quantity, *Stack.Definition->GetName()));
    }

    FSeeker Self(Living, View, *User, *Rules, Now);
    FSearch Search{Entity, Id};
    BeginSearch(Manager, Self, Search, true);
    for (const auto& Subject : Search.Subjects) LookAt(Manager, Subject, Self, Search);
    auto& Found = Search.Found;
    AddLocked(Self, Found);
    const FMythicErrandPlan Plan(Found, FMythicResidentPack::Read(Living, Id), Bar, Settings.Errands);
    TArray<int32> Order;
    for (int32 I = 0; I < Found.Num(); ++I) Order.Add(I);
    Order.Sort([&Plan](int32 A, int32 B) { return Plan.GetUtility(A) > Plan.GetUtility(B); });
    const auto Name = [](const FMythicOpportunity& Row) {
        return Row.bPrey ? FString(TEXT("Hunt")) : Row.Action.IsValid() ? NameDeed(Row) : TEXT("Behind a locked door");
    };
    for (const int32 I : Order) {
        const auto& Row = Found[I];
        auto Line = FString::Printf(TEXT("%.2f %s at %.0f m, worth %.2f, cost %.2f"), Plan.GetUtility(I), *Name(Row),
            FVector::Dist2D(User->GetLocation(), Row.Anchor) / 100., Row.Worth, Row.Cost);
        if (Row.bRemembered) Line += TEXT(", from memory");
        for (const auto& Goods : Row.Goods) Line.Appendf(TEXT(", yields %d %s"), Goods.Count, *Goods.Definition->GetName());
        if (!Row.Missing.IsEmpty()) {
            Line.Appendf(TEXT(", lacks %d kinds of goods, %d of them nowhere in sight"), Row.Missing.Num(), Plan.CountUnknown(I));
        }
        for (const int32 Next : Plan.FindPurpose(I)) Line += TEXT(" > ") + Name(Found[Next]);
        Lines.Add(MoveTemp(Line));
    }
    return Lines;
}

bool FMythicErrands::IsAvoided(const FMythicParticipant& User, const FMythicEntityId& Subject, double Now) const {
    const auto* Rows = Avoided.Find(User.GetId());
    return Rows && Rows->ContainsByPredicate([&](const FAvoided& Row) {
        return Row.Subject == Subject && Row.Until > Now
            && !Algo::AnyOf(Row.Key, [&User](const auto& Need) { return User.FindCarried(Need.Fits).IsSet(); });
    });
}

void FMythicErrands::Avoid(const FMythicEntityId& Id, const FErrand& Errand, double Now) {
    for (auto It = Avoided.CreateIterator(); It; ++It) {
        It->Value.RemoveAllSwap([Now](const FAvoided& Row) { return Row.Until <= Now; });
        if (It->Value.IsEmpty()) It.RemoveCurrent();
    }
    auto& Rows = Avoided.FindOrAdd(Id);
    Rows.RemoveAllSwap([&Errand](const FAvoided& Row) { return Row.Subject == Errand.Subject; });
    Rows.Add({Errand.Subject, Now + UMythicDecisionSettings::Get().Errands.AvoidSeconds, Errand.Key, Errand.Utility});
}

void FMythicErrands::End(FMassEntityManager& Manager, const FMythicEntityId& Id, const FErrand& Errand) {
    Living.GetWorldActions()->Release(Id);
    auto* Agent = Manager.IsEntityActive(Errand.Entity) ? Manager.GetFragmentDataPtr<FMythicNpcAgentFragment>(Errand.Entity) : nullptr;
    if (!Agent || !Agent->bErrand) return;
    Agent->bErrand = Agent->bUrgent = Agent->bHurries = Agent->bTravel = false;
    Agent->Anchor = Errand.Anchor;
    Agent->bReplan = true;
    if (Errand.Onward) Agent->TravelTo(*Errand.Onward);
}

bool FMythicErrands::FindAgain(const FMythicEntityId& Id, FErrand& Errand) {
    auto& Actions = *Living.GetWorldActions();
    const auto User = FMythicParticipant::Find(*Living.GetWorld(), Id);
    if (!User) return false;
    TArray<FMythicWorldActionOffer> Offers;
    Actions.GatherAll(*User, Errand.Subject, Offers);
    const auto* Offer = Offers.FindByPredicate([&Errand](const FMythicWorldActionOffer& Row) {
        return Row.IsAvailable() && !Row.Effect.Goods.IsEmpty() && Row.Definition->ActionTag == Errand.Action && Row.Choice == Errand.Choice;
    });
    if (!Offer) {
        Living.GetMinds()->ForgetPlace(Id, Errand.Subject);
        return false;
    }
    Errand.Spot.Reset();
    Errand.Revision = Offer->Revision;
    return Actions.Claim(Id, Errand.Subject);
}

FMythicErrands::EStep FMythicErrands::Work(FMassEntityManager& Manager, const FMythicEntityId& Id, FErrand& Errand, double Now) {
    if (Errand.Spot && !FindAgain(Id, Errand)) return EStep::Fails;
    auto& Actions = *Living.GetWorldActions();
    FGameplayTag Failure;
    const bool bStarts = !Errand.bInPlace;
    // Somebody else can finish the work first.
    if (!Actions.Perform(Id, Errand.Subject, Errand.Action, Errand.Revision, Failure, Errand.Choice)) return bStarts ? EStep::Fails : EStep::Done;
    // They see for themselves what is left.
    Living.GetMinds()->ForgetPlace(Id, Errand.Subject);
    if (Errand.Choice.IsValid()) {
        // What a workbench makes is ready after a while, and has to be taken out then.
        Errand.Choice = {};
        Errand.bOrdered = true;
    } else if (--Errand.RoundsLeft <= 0) {
        if (Errand.bOrdered) return EStep::Done;
        Errand.Seconds = Errand.Waits > 0.f ? Errand.Waits : UMythicDecisionSettings::Get().Errands.PlaceSeconds;
    }
    if (!Actions.IsUsing(Id, Errand.Subject)) return EStep::Done;
    Errand.bInPlace = true;
    Errand.GiveUpAt = Now + Errand.Seconds;
    if (!bStarts) return EStep::Goes;
    // The action can move rows, so the agent is found again.
    auto& Worker = Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Errand.Entity);
    Worker.bTravel = false;
    Worker.bReplan = true;
    return EStep::Goes;
}

FMythicErrands::EStep FMythicErrands::Step(FMassEntityManager& Manager, const FMythicEntityId& Id, const FErrand& Errand, double Now) {
    auto& Actions = *Living.GetWorldActions();
    auto* Agent = Manager.IsEntityActive(Errand.Entity) ? Manager.GetFragmentDataPtr<FMythicNpcAgentFragment>(Errand.Entity) : nullptr;
    const auto User = Agent ? FMythicParticipant::Find(*Living.GetWorld(), Id) : nullptr;
    if (!User || Agent->bEngaged || Agent->bEscaping) return EStep::Done;
    if (Errand.bInPlace) {
        if (!Actions.IsUsing(Id, Errand.Subject)) return EStep::Done;
        if (Now < Errand.GiveUpAt) return EStep::Goes;
        return Errand.RoundsLeft > 0 ? EStep::Acts : EStep::Done;
    }
    const auto* Claim = Actions.FindClaim(Id);
    const auto Place = Errand.Spot ? Errand.Spot : Claim && *Claim == Errand.Subject ? Actions.FindClaimedPlace(Id) : TOptional<FVector>();
    if (!Place) return EStep::Done;
    if (Agent->bConversing) return EStep::Goes;

    const bool bArrived = !Agent->bTravel || FVector::DistSquaredXY(User->GetLocation(), *Place) <= FMath::Square(Errand.Reach);
    if (bArrived) {
        Living.GetDomesticPopulation()->Dismount(Manager, Errand.Entity);
        return EStep::Acts;
    }
    if (FVector::DistSquaredXY(Agent->Destination, *Place) > FMath::Square(Errand.Reach)) {
        // Somebody walked away.
        Agent->Destination = *Place;
        Agent->bRefresh = true;
    }
    return Agent->bNoRoute || Now >= Errand.GiveUpAt ? EStep::Fails : EStep::Goes;
}

void FMythicErrands::Advance(FMassEntityManager& Manager, double Now) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicErrands_Advance);
    TArray<FMythicEntityId> Ids;
    Errands.GenerateKeyArray(Ids);
    for (const auto& Id : Ids) {
        // Carrying out an action can end other errands.
        const auto* Found = Errands.Find(Id);
        if (!Found) continue;
        auto Result = Step(Manager, Id, *Found, Now);
        if (Result == EStep::Goes) continue;
        // It stays in the list while the NPC acts, because what it wants decides what it takes.
        auto Errand = *Found;
        if (Result == EStep::Acts) Result = Work(Manager, Id, Errand, Now);
        if (Result == EStep::Goes) {
            Errands.Add(Id, MoveTemp(Errand));
            continue;
        }
        Errands.Remove(Id);
        End(Manager, Id, Errand);
        if (Result == EStep::Fails) Avoid(Id, Errand, Now);
    }
    TRACE_COUNTER_SET(MythicErrandCount, Errands.Num());
}

void FMythicErrands::LookAround(FMassEntityManager& Manager, double Now, double FightSeconds) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicErrands_LookAround);
    const double Left = FTimespan::FromMicroseconds(UMythicDecisionSettings::Get().Errands.SearchMicroseconds).GetTotalSeconds() - FightSeconds;
    // Searches wait for one update at most, so they come to an end on the slowest machine too.
    bWaited = Left <= 0. && !bWaited;
    if (bWaited) return;
    const double StopAt = FPlatformTime::Seconds() + Left;
    TArray<FMythicEntityId, TInlineAllocator<16>> Due;
    for (const auto& [Id, Row] : Glances) {
        if (Row.At <= Now) Due.Add(Id);
    }
    while (true) {
        // The answers to sight lines come one update after the questions.
        const bool bReady = !Begun.IsEmpty() && Begun.First().Lines.AreReady();
        if (!bReady && Due.IsEmpty() && Searches.IsEmpty()) return;
        FSearch Search;
        if (bReady) {
            Search = Begun.PopFrontValue();
        } else if (!Due.IsEmpty()) {
            // It stays in the list until there is time for it, so a crowd that keeps getting hurt does not make the list any longer.
            Search.Id = Due.Pop(EAllowShrinking::No);
            Search.Entity = Glances.FindAndRemoveChecked(Search.Id).Entity;
            Search.bGlance = true;
        } else {
            Search = Searches.PopFrontValue();
        }
        const auto View = FMassEntityView::TryMakeView(Manager, Search.Entity);
        const auto* Errand = Errands.Find(Search.Id);
        if (!View.IsSet() || !CanSetOut(View) || Living.GetPeople()->IsHeld(Search.Id) || (Errand && (Errand->bUrgent || !Search.bGlance))) continue;
        const auto Rules = FMythicWorthRules::Read(Living, Search.Id);
        const auto User = Rules ? FMythicParticipant::Find(*Living.GetWorld(), Search.Id) : nullptr;
        if (!User) continue;
        FSeeker Self(Living, View, *User, *Rules, Now);
        if (!bReady) {
            TRACE_COUNTER_INCREMENT(MythicErrandSearches);
            BeginSearch(Manager, Self, Search);
            Begun.Add(MoveTemp(Search));
        } else if (!FinishSearch(Manager, Search, Self, StopAt)) {
            Begun.AddFront(MoveTemp(Search));
            return;
        }
        if (FPlatformTime::Seconds() >= StopAt) return;
    }
}

void FMythicErrands::LookInto(FMassEntityHandle Entity, const FMythicEntityId& Id, double At) {
    auto& Row = Glances.FindOrAdd(Id, {Entity, At});
    Row.At = FMath::Min(Row.At, At);
}

bool FMythicErrands::FollowScent(FMassEntityManager& Manager, FMassEntityHandle Entity, const FMythicEntityId& Id, const FMythicEntityId& Body,
    const FVector& Place, double Now) {
    const auto View = FMassEntityView::TryMakeView(Manager, Entity);
    if (!View.IsSet() || !CanSetOut(View) || Errands.Contains(Id)) return false;
    const auto& Agent = View.GetFragmentData<FMythicNpcAgentFragment>();
    const auto User = Agent.bEngaged || Agent.bEscaping ? nullptr : FMythicParticipant::Find(*Living.GetWorld(), Id);
    if (!User || IsAvoided(*User, Body, Now)) return false;
    TArray<FMythicWorldActionOffer> Offers;
    Living.GetWorldActions()->Gather(*User, Body, Offers);
    const auto* Meal = Offers.FindByPredicate([](const FMythicWorldActionOffer& Row) { return Row.IsAvailable() && Row.Effect.Feeds > 0.f; });
    if (!Meal) return false;
    FMythicOpportunity Row;
    Row.Subject = Body;
    Row.Anchor = Place;
    Row.Action = Meal->Definition->ActionTag;
    Row.Revision = Meal->Revision;
    Row.Reach = Meal->Definition->MaximumRangeCentimeters;
    return Begin(View, *User, Row, {}, Now);
}

void FMythicErrands::TryDoor(FMassEntityManager& Manager, const FMythicEntityId& Id, const FVector& Door, double Now) {
    auto& World = *Living.GetWorld();
    const auto* Parts = World.GetSubsystem<UMythicMovingPartSubsystem>();
    const auto View = MythicCurrency::ResolveNpc(World, Id);
    const auto* Agent = View.IsSet() ? View.GetFragmentDataPtr<FMythicNpcAgentFragment>() : nullptr;
    const auto User = Agent && Parts ? FMythicParticipant::Find(World, Id) : nullptr;
    const auto Rules = User ? FMythicWorthRules::Read(Living, Id) : TOptional<FMythicWorthRules>();
    if (!Rules) return;
    const float Sight = View.GetFragmentData<FMythicNpcFightFragment>().Awareness;
    const auto Switch = Parts->FindClosed(Door, Sight);
    if (!Switch.IsValid()) return;

    const auto& Tuning = UMythicDecisionSettings::Get().Errands;
    auto* Errand = Errands.Find(Id);
    // Picking a lock is a crime, so it has to be worth more than the reluctance.
    float Best = Errand ? Tuning.MinUtility - Errand->Utility : 0.f;
    auto& Actions = *Living.GetWorldActions();
    FMythicEntityId Handle;
    TOptional<FMythicWorldActionOffer> Choice;
    TArray<FMythicWorldActionOffer> Offers;
    if (Errand) Errand->Key.Reset();
    Living.GetSites()->VisitNear(User->GetLocation(), Sight, [&](const FMythicEntityId& Subject, const FMythicWorldSite& Site) {
        const auto* Settings = Cast<UMythicSwitchComponent>(Site.Settings.Get());
        if (!Settings || Settings->FindKey(Subject.GetAuthorityGuid()) != Switch) return true;
        Offers.Reset();
        Actions.Gather(*User, Subject, Offers);
        for (const auto& Offer : Offers) {
            const float Worth = Rules->Weigh(Offer.Effect, EMythicSchedulePhase::Idle) - Rules->WeighWrong(Offer.Effect);
            if (Errand && Offer.NeedsOnlyGoods()) Errand->Key.Append(Offer.Missing);
            if (!Offer.IsAvailable() || Worth < Best
                || FVector::DistSquared(User->GetLocation(), Site.Anchor) > FMath::Square(Offer.Definition->MaximumRangeCentimeters)) continue;
            Best = Worth;
            Handle = Subject;
            Choice = Offer;
        }
        return true;
    });
    FGameplayTag Failure;
    if (Choice) Actions.Perform(Id, Handle, Choice->Definition->ActionTag, Choice->Revision, Failure);
    else View.GetFragmentData<FMythicNpcAgentFragment>().LockedOutUntil = Now + Tuning.AvoidSeconds;
}

bool FMythicErrands::EatAtHome(FMassEntityManager& Manager, const FMassEntityView& View, const FMythicEntityId& Id, double Now) {
    const auto& Identity = View.GetFragmentData<FMythicIdentityFragment>();
    const auto& Schedule = View.GetFragmentData<FMythicScheduleFragment>();
    if (Schedule.Phase == EMythicSchedulePhase::Work || Identity.Cell != Schedule.HomeCell) return false;
    float Hunger = 0.f, Thirst = 0.f;
    if (!Living.ReadNpcNeeds(View, Id, Now, Hunger, Thirst)
        || FMath::Max(Hunger, Thirst) < UMythicDecisionSettings::Get().Errands.MealHunger) return false;
    {
        const UMythicFactionDatabase::FReadScope Sides(*Living.GetFactionDatabase());
        const auto* Side = Sides.Find(Identity.GetAllegiance());
        if (!Side || Side->bFamineActive) return false;
    }
    const auto& Values = UMythicValuesSettings::Get();
    return Living.MassCombat().Feed(Manager, {View.GetEntity(), Id}, 0.f, Hunger * Values.NourishmentCapacity, Thirst * Values.HydrationCapacity);
}

bool FMythicErrands::UseCarried(FMassEntityManager& Manager, FMassEntityHandle Entity, const FMythicEntityId& Id,
    const FMythicWorthRules& Rules) {
    TOptional<FMythicCarriedStack> Best;
    // It takes no time, so it can be worth less than what the NPC is doing.
    float Bar = UMythicDecisionSettings::Get().Errands.MinUtility;
    FMythicItemBenefit Use;
    for (const auto& Stack : FMythicResidentPack::Read(Living, Id)) {
        const auto Candidate = FMythicItemBenefit::Read(Stack.Definition);
        const float Worth = Rules.WeighUse(Candidate);
        if (Worth <= Bar) continue;
        Bar = Worth;
        Best = Stack;
        Use = Candidate;
    }
    return Best && FMythicResidentPack::Remove(Living, Id, *Best, 1)
        && Living.MassCombat().Feed(Manager, {Entity, Id}, Use.Health, Use.Nourishment, 0.f);
}

void FMythicErrands::HandIn(const FMassEntityView& View, const FMythicEntityId& Id, const FMythicWorthRules& Rules,
    const TArray<FMythicWant>& Kept) {
    const auto& Identity = View.GetFragmentData<FMythicIdentityFragment>();
    const auto& Schedule = View.GetFragmentData<FMythicScheduleFragment>();
    if (Identity.Cell != Schedule.HomeCell && Identity.Cell != Schedule.WorkCell) return;
    // Handing something in changes what is carried.
    const auto Carried = FMythicResidentPack::Hold(Living, Id);
    if (!Carried) return;
    for (const auto& Spare : Rules.FindSpare(*Carried, Kept)) {
        if (!FMythicResidentPack::Remove(Living, Id, (*Carried)[Spare.Stack], Spare.Count)) continue;
        MythicStores::MoveGoods(Living, Identity.GetAllegiance(), *(*Carried)[Spare.Stack].Definition, Spare.Count,
            {Id, TAG_LIVINGWORLD_ACTION_PROPERTY_GIVE, Identity.GetAllegiance(), View.GetFragmentData<FTransformFragment>().GetTransform().GetLocation()});
    }
}

TArray<FMythicErrands::FSubject> FMythicErrands::FindConcerned(const FSeeker& Self) const {
    TArray<FSubject> Subjects;
    auto& World = Self.User.GetWorld();
    const auto& Id = Self.User.GetId();
    const auto Add = [&](const FMythicEntityId& Who, const FMassEntityView& Row, bool bStands) {
        if (!Who.IsValid() || Who == Id || IsAvoided(Self.User, Who, Self.Now)
            || Subjects.ContainsByPredicate([&Who](const FSubject& Known) { return Known.Id == Who; })) return;
        FSubject Subject{Who, FVector::ZeroVector, {}, bStands};
        if (Row.IsSet()) {
            if (Row.HasTag<FMythicDeadTag>() || !Row.GetFragmentDataPtr<FMythicCombatCapsuleFragment>()) return;
            Subject.Anchor = Row.GetFragmentData<FTransformFragment>().GetTransform().GetLocation();
            Subject.Person = Row.GetEntity();
        } else {
            const auto* Pawn = Cast<APawn>(MythicCurrency::ResolveActorForEntity(&World, Who));
            if (!Pawn) return;
            Subject.Anchor = Pawn->GetActorLocation();
        }
        if (bStands || Self.IsNear(Subject.Anchor)) Subjects.Add(MoveTemp(Subject));
    };
    const auto AddSomebody = [&](const FMythicEntityId& Who) { Add(Who, MythicCurrency::ResolveNpc(World, Who), false); };
    AddSomebody(Self.Fight.Opponent);
    AddSomebody(Self.Fight.Threat);
    if (Self.Now < Self.Fight.RememberUntil) AddSomebody(Self.Fight.Focus);
    Living.GetPeople()->VisitAtMercy(Id, AddSomebody);
    const auto* Justice = World.GetSubsystem<UMythicJusticeSubsystem>();
    if (!Justice || !Justice->HasOpenCases()) return Subjects;
    Justice->VisitWitnesses(Id, AddSomebody);
    Justice->VisitCases(Id, [&](const FMythicVerdict& Case) {
        if (Case.Culprit == Id || !FMythicTestimony::Weigh(Living, Id, Case).IsWilling()) return;
        AddSomebody(Case.Culprit);
        // People know where the officers of their town are.
        Justice->VisitOfficers(Case.Faction, Self.Center, Self.Reach, [&](const FMassEntityView& Row, const FMythicEntityId& Officer) {
            Add(Officer, Row, true);
            return true;
        });
    });
    return Subjects;
}

TArray<FMythicErrands::FSubject> FMythicErrands::FindSubjects(const FMassEntityManager& Manager, const FSeeker& Self, bool bGlance) const {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicErrands_FindSubjects);
    if (Self.Reach <= 0.) return {};
    auto Subjects = FindConcerned(Self);
    const auto& World = Self.User.GetWorld();
    const auto& Id = Self.User.GetId();
    const auto& Actions = *Living.GetWorldActions();
    const auto& Graph = *Living.GetSocialGraph();
    const auto Concerned = Subjects;
    const auto Add = [&](const FMythicEntityId& Subject, const FVector& Anchor, FMassEntityHandle Person, bool bStands) {
        const bool bKnown = Algo::AnyOf(Concerned, [&Subject](const FSubject& Known) { return Known.Id == Subject; });
        if (Subject == Id || bKnown || (!bStands && !Self.IsNear(Anchor)) || IsAvoided(Self.User, Subject, Self.Now)) return;
        Subjects.Add({Subject, Anchor, Person, bStands});
    };
    Living.GetSigns()->VisitFor(Id, [&](const FMythicEntityId& Sign, const FMythicSign& Row) { Add(Sign, Row.Spot, {}, true); });
    if (bGlance) {
        Living.GetSites()->VisitNear(Self.Center, Self.Fight.Awareness, [&](const FMythicEntityId& Subject, const FMythicWorldSite& Site) {
            if (Site.Body) Add(Subject, Site.Anchor, {}, false);
            return true;
        });
        return Subjects;
    }
    Living.GetSites()->VisitNear(Self.Center, Self.Reach, [&](const FMythicEntityId& Subject, const FMythicWorldSite& Site) {
        // A body is news to whoever has not seen it, and people know where the dead they miss lie.
        const bool bMissed = Site.Provider == Living.GetGraves() && Graph.FindEdge(Id, Subject);
        Add(Subject, Site.Anchor, {}, (Site.Settings.IsValid() && !Site.Body) || bMissed);
        return true;
    });
    if (const auto* Resources = World.GetSubsystem<UMythicHarvestWorldSubsystem>()) {
        const auto IsFree = [&](const FMythicEntityId& Subject) {
            return !IsAvoided(Self.User, Subject, Self.Now) && !Actions.IsTaken(Subject, Id);
        };
        Resources->VisitNearest(Self.Center, Self.Reach, IsFree, [&](const FMythicEntityId& Subject, const FVector& Anchor) {
            Add(Subject, Anchor, {}, true);
        });
    }
    for (auto It = World.GetPlayerControllerIterator(); It; ++It) {
        const APawn* Pawn = It->IsValid() ? (*It)->GetPawn() : nullptr;
        if (Pawn) Add(MythicCurrency::ResolveEntityId(Pawn), Pawn->GetActorLocation(), {}, false);
    }
    // Most of a town is out of sight, so this reads where people are before it opens anybody's record.
    for (const auto& Other : World.GetSubsystem<UMythicNpcReplicationSubsystem>()->GetBriefs()) {
        if (!Other.bCharacter || !Self.IsNear(Other.Location)) continue;
        const auto Row = FMassEntityView::TryMakeView(Manager, Other.Entity);
        if (!Row.IsSet() || Row.HasTag<FMythicDeadTag>() || !Row.GetFragmentDataPtr<FMythicNpcAgentFragment>()
            || !Row.GetFragmentDataPtr<FMythicCombatCapsuleFragment>()) continue;
        Add(Row.GetFragmentData<FMythicIdentityFragment>().GetEntityId(), Other.Location, Other.Entity, false);
    }
    const auto* Mind = Self.Rules.IsThreatened() ? nullptr : Living.GetMinds()->Find(Id);
    if (!Mind) return Subjects;
    for (const auto& Place : Mind->Places) {
        auto* Listed = Subjects.FindByPredicate([&Place](const FSubject& Row) { return Row.Id == Place.Subject; });
        if (Listed) Listed->bRemembered = true;
        else if (!IsAvoided(Self.User, Place.Subject, Self.Now)) Subjects.Add({Place.Subject, Place.Spot, {}, false, true});
    }
    return Subjects;
}

void FMythicErrands::Recall(const FSubject& Subject, FSeeker& Self, TArray<FMythicOpportunity>& Found) const {
    const auto* Mind = Living.GetMinds()->Find(Self.User.GetId());
    const auto* Place = Mind ? Mind->Places.FindByPredicate([&Subject](const auto& Row) { return Row.Subject == Subject.Id; }) : nullptr;
    if (!Place || Self.Knows(Subject, Place->Effect)) return;
    auto Effect = Place->Effect;
    Effect.Goods.RemoveAll([&Self](const auto& Goods) { return !Self.HasRoom(Goods.Definition); });
    if (Effect.Goods.IsEmpty()) return;
    auto& Row = Found.Add_GetRef(Self.Rate({Subject.Id, Place->Spot}, Effect, Self.Rules.Weigh(Effect, Self.Phase), Place->Reach));
    Row.Action = Place->Action;
    Row.Choice = Place->Choice;
    Row.bRemembered = true;
}

TOptional<FVector> FMythicErrands::FindAnchor(const FMassEntityManager& Manager, const FSubject& Subject) {
    if (!Subject.Person.IsSet()) return Subject.Anchor;
    const auto Person = FMassEntityView::TryMakeView(Manager, Subject.Person);
    const auto* Shape = Person.IsSet() ? Person.GetFragmentDataPtr<FMythicCombatCapsuleFragment>() : nullptr;
    return Shape ? Shape->CenterAt(Person.GetFragmentData<FTransformFragment>().GetTransform().GetLocation()) : TOptional<FVector>();
}

TOptional<FVector> FMythicErrands::FindAim(const FMassEntityManager& Manager, const FSeeker& Self, const FSubject& Subject) const {
    const auto& World = Self.User.GetWorld();
    if (const auto* Sign = Living.GetSigns()->Find(Subject.Id)) {
        const auto Face = Sign->bFromFriends ? TOptional<FVector>() : FMythicEyes::FindFace(World, Sign->Maker);
        return Face && Self.IsNear(*Face) ? Face : TOptional<FVector>();
    }
    const auto Anchor = FindAnchor(Manager, Subject);
    if (!Anchor || !Self.Look || !Self.IsNear(*Anchor)) return {};
    return FMythicEyes::FindSurface(Living, Subject.Id, Self.Look->Eye, *Anchor);
}

void FMythicErrands::BeginSearch(const FMassEntityManager& Manager, const FSeeker& Self, FSearch& Search, bool bAtOnce) const {
    auto& World = Self.User.GetWorld();
    Search.Subjects = FindSubjects(Manager, Self, Search.bGlance);
    if (!Self.Look) return;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(MythicErrandSight));
    Query.AddIgnoredActor(UMythicCombatContactProxySubsystem::FindProxyActor(World));
    for (auto& Subject : Search.Subjects) {
        const auto Aim = FindAim(Manager, Self, Subject);
        if (!Aim) continue;
        const bool bPlayer = Subject.Id.GetDomain() == EMythicEntityDomain::PlayerCharacter;
        auto Mine = Query;
        if (bPlayer) Mine.AddIgnoredActor(MythicCurrency::ResolveActorForEntity(&World, Subject.Id));
        Subject.Line = bAtOnce ? Search.Lines.AddNow(World, Self.Look->Eye, *Aim, Mine) : Search.Lines.Add(World, Self.Look->Eye, *Aim, Mine);
    }
}

void FMythicErrands::LookAt(const FMassEntityManager& Manager, const FSubject& Subject, FSeeker& Self, FSearch& Search) const {
    auto& Found = Search.Found;
    const auto& World = Self.User.GetWorld();
    const bool bClear = Subject.Line != INDEX_NONE && Search.Lines.IsClear(Subject.Line);
    if (const auto* Sign = Living.GetSigns()->Find(Subject.Id)) {
        const auto Face = bClear ? FMythicEyes::FindFace(World, Sign->Maker) : TOptional<FVector>();
        if (Face && Self.MakesOut(*Face, FMythicEyes::FindPresence(World, Sign->Maker, Self.Air))) {
            Self.Answered.Add(Subject.Id);
            return;
        }
    }
    const auto Place = FindAnchor(Manager, Subject);
    if (!Place) return;
    const auto& Anchor = *Place;
    const auto Person = FMassEntityView::TryMakeView(Manager, Subject.Person);
    const double Distance = FVector::Dist2D(Self.Center, Anchor);
    const bool bNear = Self.IsNear(Anchor);
    TOptional<bool> bSeen;
    const auto Sees = [&] {
        if (bSeen) return *bSeen;
        bSeen = false;
        if (!bNear || !bClear) return false;
        FMythicPresence Other;
        const bool bMoves = Subject.Person.IsSet() || Subject.Id.GetDomain() == EMythicEntityDomain::PlayerCharacter;
        if (bMoves) Other = FMythicEyes::FindPresence(World, Subject.Id, Self.Air);
        else Other.ReadLight(Self.Air, Anchor, false);
        bSeen = Self.MakesOut(Anchor, Other);
        return *bSeen;
    };
    if (!Subject.bStands && !Subject.Person.IsSet() && Sees()) Self.Noticed.Add(Subject.Id);
    if (Subject.bRemembered && !Sees()) Recall(Subject, Self, Found);
    // The NPC may have come under attack since the search began.
    if (Distance > Self.Reach || (!Subject.bStands && !bNear)) return;
    const auto& Rules = Self.Rules;
    Self.Offers.Reset();
    Living.GetWorldActions()->GatherAll(Self.User, Subject.Id, Self.Offers);
    TOptional<FMythicKnownPlace> Useful;
    float MostUseful = 0.f;
    bool bYields = false;
    for (auto& Offer : Self.Offers) {
        auto& Effect = Offer.Effect;
        if (!Offer.IsAvailable() && !Offer.NeedsOnlyGoods()) continue;
        // A place at work is worth the same whatever is made there.
        if (Offer.Choice.IsValid()) Effect.bTakesPlace = false;
        const bool bHandsOver = Offer.IsAvailable() && !Effect.Goods.IsEmpty() && !Effect.bLater;
        bYields |= bHandsOver;
        Effect.Goods.RemoveAll([&Self](const auto& Goods) { return !Self.HasRoom(Goods.Definition); });
        const float Worth = Rules.Weigh(Effect, Self.Phase);
        if (Worth <= 0.f && Effect.Carries <= 0.f && (Effect.Goods.IsEmpty() || Effect.bLater)) continue;
        const bool bKnown = Self.Knows(Subject, Effect);
        if (!bKnown && !Sees()) continue;
        const auto& Deed = *Offer.Definition;
        if (bHandsOver && !bKnown && !Subject.Person.IsSet() && !Effect.Goods.IsEmpty() && Worth > MostUseful) {
            MostUseful = Worth;
            Useful = FMythicKnownPlace{Subject.Id, Anchor, Deed.ActionTag, Offer.Choice, Deed.MaximumRangeCentimeters, Effect, Self.Now};
        }
        auto& Row = Found.Add_GetRef(Self.Rate({Subject.Id, Anchor}, Effect, Worth, Deed.MaximumRangeCentimeters, Offer.Needs));
        Row.Action = Deed.ActionTag;
        Row.Choice = Offer.Choice;
        Row.Revision = Offer.Revision;
        Row.Missing = MoveTemp(Offer.Missing);
        Row.Needs = MoveTemp(Offer.Needs);
    }
    if (Useful) Self.Seen.Add(MoveTemp(*Useful));
    else if (Subject.bRemembered && !bYields && Sees()) Self.Gone.Add(Subject.Id);
    if (Subject.Person.IsSet() && !Rules.IsThreatened()) AddPrey(Person, {Subject.Id, Anchor}, Self, Found);
}

void FMythicErrands::AddPrey(const FMassEntityView& Person, const FSubject& Subject, FSeeker& Self, TArray<FMythicOpportunity>& Found) const {
    // Whatever a kill leaves behind makes it prey. People and somebody's herd are not.
    const auto* Kind = Living.FindKind(Person.GetFragmentData<FMythicIdentityFragment>().GetKindTag());
    const auto* Habitat = Person.GetFragmentDataPtr<FMythicHabitatFragment>();
    if (!Kind || Kind->HasHands() || Kind->Profile.HarvestYields.IsEmpty() || (Habitat && Habitat->IsDomestic())) return;
    FMythicOpportunity Prey;
    for (const auto& Yield : Kind->Profile.HarvestYields) {
        if (Yield.Item && Self.HasRoom(Yield.Item)) Prey.Goods.Add({Yield.Item, 1.f, Yield.Quantity});
    }
    if (Prey.Goods.IsEmpty()) return;
    Prey.Subject = Subject.Id;
    Prey.Anchor = Subject.Anchor;
    Prey.Worth = Self.Rules.Weigh(FMythicActionEffect::Gives(Prey.Goods), Self.Phase);
    Prey.Cost = UMythicDecisionSettings::Get().Errands.RiskAversion * Self.Rules.FindRisk(Prey.Subject, true)
        + Self.FindCost(FVector::Dist2D(Self.Center, Subject.Anchor), 0.f);
    Prey.bPrey = true;
    if (Self.Fight.Reach <= 0.f) {
        Prey.Missing.Add({[this, Id = Self.User.GetId()](const FMythicCarriedStack& Stack) {
            return FMythicResidentPack::CanWield(Living, Id, *Stack.Definition);
        }, 1, true});
        Prey.Needs = Prey.Missing;
    }
    Found.Add(MoveTemp(Prey));
}

void FMythicErrands::AddLocked(const FSeeker& Self, TArray<FMythicOpportunity>& Found) const {
    const auto* Rows = Avoided.Find(Self.User.GetId());
    if (!Rows) return;
    for (const auto& Row : *Rows) {
        if (Row.Key.IsEmpty() || !IsAvoided(Self.User, Row.Subject, Self.Now)) continue;
        auto& Locked = Found.AddDefaulted_GetRef();
        Locked.Subject = Row.Subject;
        Locked.Missing = Locked.Needs = Row.Key;
        Locked.Worth = Row.Worth;
    }
}

const FMythicOpportunity* FMythicErrands::FindMount(TConstArrayView<FMythicOpportunity> Found, const FMassEntityView& View, const FVector& From,
    const FVector& Place) {
    const auto& Agent = View.GetFragmentData<FMythicNpcAgentFragment>();
    if (Agent.bEngaged || Agent.bEscaping) return nullptr;
    const double Speed = FMath::Max(1.f, Agent.Pace(false));
    double Best = FVector::Dist2D(From, Place) / Speed - UMythicDecisionSettings::Get().Errands.RideSaving;
    const FMythicOpportunity* Mount = nullptr;
    for (const auto& Row : Found) {
        if (Row.Carries <= 0.f) continue;
        const double Seconds = FVector::Dist2D(From, Row.Anchor) / Speed + FVector::Dist2D(Row.Anchor, Place) / Row.Carries;
        if (Seconds >= Best) continue;
        Best = Seconds;
        Mount = &Row;
    }
    return Mount;
}

bool FMythicErrands::Begin(const FMassEntityView& View, const FMythicParticipant& User, const FMythicOpportunity& Row, FErrand Errand, double Now) {
    const auto& Id = User.GetId();
    const auto& Tuning = UMythicDecisionSettings::Get().Errands;
    auto& Agent = View.GetFragmentData<FMythicNpcAgentFragment>();
    auto& Actions = *Living.GetWorldActions();
    // Nobody can keep a place for themselves that they only remember.
    if (Row.bRemembered) Errand.Spot = Row.Anchor;
    else if (!Actions.Claim(Id, Row.Subject, Row.bForMany)) return false;
    const auto Place = Errand.Spot ? Row.Anchor : Actions.FindClaimedPlace(Id).Get(Row.Anchor);
    Errand.bUrgent = Agent.bEngaged || Agent.bEscaping;
    const bool bHurries = Errand.Utility >= Tuning.HurryFrom;
    const double Seconds = FVector::Dist2D(User.GetLocation(), Place) / FMath::Max(1.f, Agent.Pace(Errand.bUrgent || bHurries));
    Errand.Entity = View.GetEntity();
    Errand.Subject = Row.Subject;
    Errand.Action = Row.Action;
    Errand.Choice = Row.Choice;
    Errand.Revision = Row.Revision;
    // Stopping a little short of the limit leaves room for the last step.
    Errand.Reach = Row.Reach * Tuning.ReachShare;
    Errand.Seconds = Row.Seconds;
    Errand.Waits = Row.Waits;
    Errand.RoundsLeft = Row.Rounds;
    Errand.Anchor = Agent.Anchor;
    if (Agent.bTravel) Errand.Onward = Agent.Destination;
    Errand.GiveUpAt = Now + Tuning.Patience + Seconds * Tuning.Detour;
    if (Errand.bUrgent) {
        // The fight waits until the NPC is there, and is judged again with what it found.
        Living.GetWorld()->GetSubsystem<UMythicCognitiveBrainSubsystem>()->ReleaseStrike(Id);
        Living.CancelNpcAttack(View.GetEntity());
        Agent.bEngaged = Agent.bHold = Agent.bEscaping = false;
        Agent.bUrgent = Agent.bReplan = true;
    }
    Errands.Add(Id, MoveTemp(Errand));
    const auto* Refusals = Avoided.Find(Id);
    if (Refusals && Refusals->ContainsByPredicate([&Row](const FAvoided& Old) { return Old.Subject == Row.Subject; })) {
        // They have what they lacked at the door by now.
        Agent.LockedOutUntil = 0.;
    }
    Agent.bErrand = true;
    Agent.bHurries = bHurries;
    Agent.bNoRoute = false;
    Agent.TravelTo(Place);
    return true;
}

bool FMythicErrands::SetOut(FMassEntityManager& Manager, const FSeeker& Self, TConstArrayView<FMythicOpportunity> Found, float Bar, TArray<FMythicWant>& Kept) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicErrands_SetOut);
    const auto& View = Self.View;
    const auto& User = Self.User;
    const double Now = Self.Now;
    const FMythicErrandPlan Plan(Found, Self.Carried, Bar, UMythicDecisionSettings::Get().Errands);
    Kept = Plan.FindKept();
    if (!Plan.GetSteps().IsEmpty()) Drop(Manager, User.GetId());
    for (const auto& Choice : Plan.GetSteps()) {
        const auto& Row = Found[Choice.Index];
        if (Row.bPrey) {
            // The fight takes over. What the body yields is looked at afterwards, like any other body.
            View.GetFragmentData<FMythicNpcFightFragment>().Order(Row.Subject, Now);
            return true;
        }
        FErrand Errand;
        Errand.Utility = Choice.Utility;
        Errand.Wants = Plan.FindWants(Choice.Index);
        for (const int32 Next : Plan.FindPurpose(Choice.Index)) Errand.Purpose.Add(NameDeed(Found[Next]));
        if (const auto* Mount = FindMount(Found, View, User.GetLocation(), Row.Anchor)) {
            // The search runs again from the saddle, and picks the same thing.
            auto Way = Errand;
            Way.Purpose.Insert(NameDeed(Row), 0);
            if (Begin(View, User, *Mount, MoveTemp(Way), Now)) return true;
        }
        if (Begin(View, User, Row, MoveTemp(Errand), Now)) return true;
    }
    const auto& Agent = View.GetFragmentData<FMythicNpcAgentFragment>();
    const auto* Mount = Agent.bTravel ? FindMount(Found, View, User.GetLocation(), Agent.Destination) : nullptr;
    FErrand Way;
    Way.Utility = Bar;
    return Mount && Begin(View, User, *Mount, MoveTemp(Way), Now);
}

bool FMythicErrands::FinishSearch(FMassEntityManager& Manager, FSearch& Search, FSeeker& Self, double StopAt) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicErrands_Look);
    auto& Minds = *Living.GetMinds();
    while (Search.Next < Search.Subjects.Num()) {
        TRACE_COUNTER_INCREMENT(MythicErrandLooks);
        LookAt(Manager, Search.Subjects[Search.Next++], Self, Search);
        for (const auto& Place : Self.Seen) Minds.RememberPlace(Search.Id, Place);
        for (const auto& Subject : Self.Gone) Minds.ForgetPlace(Search.Id, Subject);
        for (const auto& Subject : Self.Noticed) Living.GetWorldActions()->NoteSeen(Self.User, Subject);
        for (const auto& Sign : Self.Answered) Living.GetSigns()->Settle(Search.Id, Sign, 0.);
        Self.Seen.Reset();
        Self.Gone.Reset();
        Self.Noticed.Reset();
        Self.Answered.Reset();
        if (FPlatformTime::Seconds() >= StopAt && Search.Next < Search.Subjects.Num()) return false;
    }
    if (!Search.bGlance) AddLocked(Self, Search.Found);
    const auto& Settings = UMythicDecisionSettings::Get().Errands;
    float Bar = FMath::Max(FindIntention(Living, Self.View, Self.Now), Settings.MinUtility);
    if (const auto* Errand = Errands.Find(Search.Id)) Bar = FMath::Max(Bar, FindResolve(*Errand));
    TArray<FMythicWant> Kept;
    if (SetOut(Manager, Self, Search.Found, Bar, Kept)) return true;
    // On a post a glance is all there is. Everybody else still gets their full look around.
    if (Search.bGlance && !IsOnPost(Self.View)) return true;
    Self.View.GetFragmentData<FMythicSocialFragment>().NextSearch = Self.Now + Settings.SearchSeconds;
    const auto& Agent = Self.View.GetFragmentData<FMythicNpcAgentFragment>();
    if (!Search.bGlance && !Agent.bEngaged && !Agent.bEscaping) HandIn(Self.View, Self.User.GetId(), Self.Rules, Kept);
    return true;
}

void FMythicErrands::Consider(FMassEntityManager& Manager, FMassEntityHandle Entity, const FMythicEntityId& Id, double Now) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicErrands_Consider);
    const auto View = FMassEntityView::TryMakeView(Manager, Entity);
    if (!View.IsSet() || EatAtHome(Manager, View, Id, Now)) return;
    if (!CanSetOut(View) || Living.GetPeople()->IsHeld(Id)) return;
    const auto& Settings = UMythicDecisionSettings::Get();
    if (const auto* Errand = Errands.Find(Id)) {
        if (!Errand->bUrgent && FindIntention(Living, View, Now) > FindResolve(*Errand)) Drop(Manager, Id);
        return;
    }
    const bool bSearches = View.GetFragmentData<FMythicSocialFragment>().NextSearch <= Now;
    // Most people are fed and well, and look into their pack only to set out for something.
    if (FMythicWorthRules::FindNeed(Living, View, Id, Now) > Settings.Errands.MinUtility && !FMythicResidentPack::Read(Living, Id).IsEmpty()) {
        const auto Rules = FMythicWorthRules::Read(Living, Id);
        if (!Rules || UseCarried(Manager, Entity, Id, *Rules)) return;
    }
    const auto IsMine = [&Id](const FSearch& Other) { return Other.Id == Id; };
    if (bSearches && !Algo::AnyOf(Searches, IsMine) && !Algo::AnyOf(Begun, IsMine)) Searches.Add({Entity, Id, IsOnPost(View)});
}
