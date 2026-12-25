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
#include "Mass/MythicNpcAgent.h"
#include "Mass/MythicPopulationCensusSubsystem.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommonFragments.h"
#include "MassEntityManager.h"
#include "MassEntityView.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "Settings/MythicDecisionSettings.h"
#include "Settings/MythicValuesSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/Harvesting/MythicHarvestWorldSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/Spawn/MythicDomesticPopulation.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/Sites/MythicWorldSites.h"
#include "World/Switches/MythicMovingPartSubsystem.h"
#include "World/Switches/MythicSwitchComponent.h"

TRACE_DECLARE_INT_COUNTER(MythicErrandCount, TEXT("Mythic/Decision/Errands"));
TRACE_DECLARE_INT_COUNTER(MythicErrandSearches, TEXT("Mythic/Decision/ErrandSearches"));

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
    if (Agent.bEngaged || Agent.bEscaping) return 0.f;
    const auto& Intention = View.GetFragmentData<FMythicSocialFragment>().Intention;
    // Following a leader counts as much as the most important routine.
    const float Leader = Agent.bInParty ? UMythicDecisionSettings::Get().Utility.RoutineCeiling : 0.f;
    if (!Intention.IsActive(Now)) return Leader;
    switch (Intention.Type) {
        case EMythicDesireType::Trade:
        case EMythicDesireType::Socialize:
        case EMythicDesireType::JoinPlayer:
        case EMythicDesireType::Exploit:
        case EMythicDesireType::Rally:
        case EMythicDesireType::Report:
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
        && !View.HasTag<FMythicRiddenTag>();
}
}

void FMythicErrands::Reset(FMassEntityManager& Manager) {
    for (const auto& [Id, Errand] : Errands) End(Manager, Id, Errand);
    Errands.Reset();
    Avoided.Reset();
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
    if (!View.IsSet() || !Rules || !User || !CanSetOut(View)) return {TEXT("Cannot go anywhere now")};
    const auto& Settings = UMythicDecisionSettings::Get();
    const auto& Mind = View.GetFragmentData<FMythicSocialFragment>();
    const float Bar = FMath::Max(FindIntention(Living, View, Now), Settings.Errands.MinUtility);
    TArray<FString> Lines;
    Lines.Add(FString::Printf(TEXT("%s, needs more than %.2f, %s%s"), *StaticEnum<EMythicSchedulePhase>()->GetNameStringByValue(
            static_cast<int64>(View.GetFragmentData<FMythicScheduleFragment>().Phase)), Bar, *Rules->Describe(),
        IsOnPost(View) ? TEXT(", stays on duty at a post") : *FString::Printf(TEXT(", looks again in %.0f s"), FMath::Max(0., Mind.NextSearch - Now))));
    const auto Doing = Describe(Id);
    if (!Doing.IsEmpty()) Lines.Add(TEXT("Doing ") + Doing);
    for (const auto& Stack : FMythicResidentPack::Read(Living, Id)) {
        Lines.Add(FString::Printf(TEXT("Carries %d %s"), Stack.Quantity, *Stack.Definition->GetName()));
    }

    const auto Found = LookAround(Manager, View, *User, *Rules, Now);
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
    Agent->bErrand = Agent->bUrgent = Agent->bTravel = false;
    Agent->Anchor = Errand.Anchor;
    Agent->bReplan = true;
    if (Errand.Onward) Agent->TravelTo(*Errand.Onward);
}

FMythicErrands::EStep FMythicErrands::Work(FMassEntityManager& Manager, const FMythicEntityId& Id, FErrand& Errand, double Now) {
    auto& Actions = *Living.GetWorldActions();
    FGameplayTag Failure;
    const bool bStarts = !Errand.bInPlace;
    // Somebody else can finish the work first.
    if (!Actions.Perform(Id, Errand.Subject, Errand.Action, Errand.Revision, Failure, Errand.Choice)) return bStarts ? EStep::Fails : EStep::Done;
    if (Errand.Choice.IsValid()) {
        // What a workbench makes is ready after a while, and has to be taken out then.
        Errand.Choice = {};
        Errand.bOrdered = true;
    } else if (--Errand.RoundsLeft <= 0) {
        if (Errand.bOrdered) return EStep::Done;
        Errand.Seconds = UMythicDecisionSettings::Get().Errands.PlaceSeconds;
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

FMythicErrands::EStep FMythicErrands::Step(FMassEntityManager& Manager, const FMythicEntityId& Id, FErrand& Errand, double Now) {
    auto& Actions = *Living.GetWorldActions();
    auto* Agent = Manager.IsEntityActive(Errand.Entity) ? Manager.GetFragmentDataPtr<FMythicNpcAgentFragment>(Errand.Entity) : nullptr;
    const auto User = Agent ? FMythicParticipant::Find(*Living.GetWorld(), Id) : nullptr;
    if (!User || Agent->bEngaged || Agent->bEscaping) return EStep::Done;
    if (Errand.bInPlace) {
        if (!Actions.IsUsing(Id, Errand.Subject)) return EStep::Done;
        if (Now < Errand.GiveUpAt) return EStep::Goes;
        return Errand.RoundsLeft > 0 ? Work(Manager, Id, Errand, Now) : EStep::Done;
    }
    const auto* Claim = Actions.FindClaim(Id);
    const auto Place = Claim && *Claim == Errand.Subject ? Actions.FindClaimedPlace(Id) : TOptional<FVector>();
    if (!Place) return EStep::Done;
    if (Agent->bConversing) return EStep::Goes;

    const bool bArrived = !Agent->bTravel || FVector::DistSquaredXY(User->GetLocation(), *Place) <= FMath::Square(Errand.Reach);
    if (bArrived) {
        Living.GetDomesticPopulation()->Dismount(Manager, Errand.Entity);
        return Work(Manager, Id, Errand, Now);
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
    SearchesLeft = UMythicDecisionSettings::Get().Errands.SearchesPerFrame;
    TArray<FMythicEntityId> Ids;
    Errands.GenerateKeyArray(Ids);
    for (const auto& Id : Ids) {
        // Carrying out an action can end other errands.
        const auto* Found = Errands.Find(Id);
        if (!Found) continue;
        auto Errand = *Found;
        const auto Result = Step(Manager, Id, Errand, Now);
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
    FMythicFactionData Side;
    if (!Living.ReadNpcNeeds(View, Id, Now, Hunger, Thirst)
        || FMath::Max(Hunger, Thirst) < UMythicDecisionSettings::Get().Errands.MealHunger
        || !Living.GetFactionDatabase()->GetFaction(Identity.GetAllegiance(), Side) || Side.bFamineActive) return false;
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
    const float PerUnit = GetDefault<UMythicWorldSimulationSettings>()->Trading.DeliveryUnitsToReservePerUnit;
    // A copy, because handing something in changes what is carried.
    const TArray<FMythicCarriedStack> Carried(FMythicResidentPack::Read(Living, Id));
    for (const auto& Spare : Rules.FindSpare(Carried, Kept)) {
        if (!FMythicResidentPack::Remove(Living, Id, Carried[Spare.Stack], Spare.Count)) continue;
        Living.EnqueueResourceDelta(Identity.GetAllegiance(), Spare.Reserve, PerUnit * Spare.Count);
    }
}

TArray<FMythicOpportunity> FMythicErrands::LookAround(const FMassEntityManager& Manager, const FMassEntityView& View,
    const FMythicParticipant& User, const FMythicWorthRules& Rules, double Now) const {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicErrands_LookAround);
    const auto& World = User.GetWorld();
    const auto& Id = User.GetId();
    const auto& Tuning = UMythicDecisionSettings::Get().Errands;
    const auto& Identity = View.GetFragmentData<FMythicIdentityFragment>();
    const auto& Schedule = View.GetFragmentData<FMythicScheduleFragment>();
    const auto& Fight = View.GetFragmentData<FMythicNpcFightFragment>();
    const bool bAwayFromWork = Schedule.Phase == EMythicSchedulePhase::Work && Identity.Cell != Schedule.WorkCell;
    const auto Phase = bAwayFromWork ? EMythicSchedulePhase::Travel : Schedule.Phase;
    const FVector Center = User.GetLocation();
    const FVector Eyes = View.GetFragmentData<FMythicCombatCapsuleFragment>().EyesAt(
        View.GetFragmentData<FTransformFragment>().GetTransform().GetLocation());
    const double Speed = View.GetFragmentData<FMythicNpcAgentFragment>().Pace(Rules.IsThreatened());
    // Nobody goes far in the middle of a fight, and somebody who cannot walk goes nowhere.
    const double Reach = Speed <= 0. ? 0. : Rules.IsThreatened() ? Fight.Awareness : FMath::Max(Tuning.FamiliarRange, Fight.Awareness);
    const auto& Actions = *Living.GetWorldActions();
    TMap<const UItemDefinition*, bool> Fits;
    const auto HasRoom = [&](const UItemDefinition* Goods) {
        const auto* Known = Fits.Find(Goods);
        return Known ? *Known : Fits.Add(Goods, FMythicResidentPack::HasRoom(Living, Id, *Goods));
    };
    const auto FindCost = [&](double Distance, float Seconds) {
        return Tuning.TravelCost * static_cast<float>((Distance + Seconds * Speed) / Reach);
    };

    const TArray<FMythicCarriedStack> Carried(FMythicResidentPack::Read(Living, Id));
    TArray<FMythicOpportunity> Found;
    TArray<FMythicWorldActionOffer> Offers;
    const auto Look = [&](const FMythicEntityId& Subject, const FVector& Anchor, bool bStands) {
        const double Distance = FVector::Dist2D(Center, Anchor);
        const bool bNear = Distance <= Fight.Awareness;
        if (Subject == Id || Distance > Reach || (!bStands && !bNear) || IsAvoided(User, Subject, Now)) return;
        Offers.Reset();
        Actions.Gather(User, Subject, Offers);
        const int32 Plain = Offers.Num();
        Actions.GatherChoices(User, Subject, Offers);
        TOptional<bool> bSeen;
        for (int32 I = 0; I < Offers.Num(); ++I) {
            auto& Offer = Offers[I];
            auto& Effect = Offer.Effect;
            if (!Offer.IsAvailable() && !Offer.NeedsOnlyGoods()) continue;
            // A place at work is worth the same whatever is made there.
            if (I >= Plain) Effect.bTakesPlace = false;
            Effect.Goods.RemoveAll([&](const auto& Goods) { return !HasRoom(Goods.Definition); });
            const float Worth = Rules.Weigh(Effect, Phase);
            if (Worth <= 0.f && Effect.Carries <= 0.f && (Effect.Goods.IsEmpty() || Effect.bLater)) continue;
            // People know what stands around their home and what their own side owns. Everything else has to be seen.
            const bool bKnown = bStands && (!Effect.Wrongs.IsOwned() || Rules.Shares(Effect.Wrongs.OwnerFactionTag));
            if (!bKnown && !bSeen) {
                bSeen = bNear && !UMythicMovingPartSubsystem::BlocksSight(World, Eyes, Anchor, ECC_Visibility,
                    FCollisionQueryParams(SCENE_QUERY_STAT(MythicErrandSight)));
            }
            if (!bKnown && !*bSeen) continue;
            auto& Row = Found.AddDefaulted_GetRef();
            Row.Subject = Subject;
            Row.Anchor = Anchor;
            Row.Action = Offer.Definition->ActionTag;
            Row.Choice = Offer.Choice;
            Row.Revision = Offer.Revision;
            Row.Reach = Offer.Definition->MaximumRangeCentimeters;
            Row.Seconds = Effect.Seconds;
            Row.Rounds = Effect.Rounds;
            Row.Worth = Worth;
            Row.Carries = Effect.Carries;
            Row.Cost = Rules.WeighWrong(Effect) + Rules.WeighLoss(Effect, Offer.Needs, Carried)
                + FindCost(Distance, Effect.Seconds * Effect.Rounds);
            if (!Effect.bLater) Row.Goods = MoveTemp(Effect.Goods);
            Row.Missing = MoveTemp(Offer.Missing);
            Row.Needs = MoveTemp(Offer.Needs);
        }
    };
    if (Reach <= 0.) return Found;
    Living.GetSites()->VisitNear(Center, Reach, [&](const FMythicEntityId& Subject, const FMythicWorldSite& Site) {
        // A body is news to whoever has not seen it.
        Look(Subject, Site.Anchor, Site.Settings.IsValid() && !Site.Body);
        return true;
    });
    if (const auto* Resources = World.GetSubsystem<UMythicHarvestWorldSubsystem>()) {
        const auto IsFree = [&](const FMythicEntityId& Subject) { return !IsAvoided(User, Subject, Now) && !Actions.IsTaken(Subject, Id); };
        Resources->VisitNearest(Center, Reach, IsFree, [&](const FMythicEntityId& Subject, const FVector& Anchor) { Look(Subject, Anchor, true); });
    }
    for (auto It = World.GetPlayerControllerIterator(); It; ++It) {
        const APawn* Pawn = It->IsValid() ? (*It)->GetPawn() : nullptr;
        if (Pawn) Look(MythicCurrency::ResolveEntityId(Pawn), Pawn->GetActorLocation(), false);
    }
    TArray<FMassEntityHandle> Others;
    World.GetSubsystem<UMythicPopulationCensusSubsystem>()->QueryCellRange(Identity.Cell,
        FMath::CeilToInt32(Fight.Awareness / Living.GetTerritoryGrid()->GetCellSize()), Others);
    for (const auto Other : Others) {
        const auto Row = FMassEntityView::TryMakeView(Manager, Other);
        const auto* Shape = Row.IsSet() && Row.GetFragmentDataPtr<FMythicNpcAgentFragment>() ? Row.GetFragmentDataPtr<FMythicCombatCapsuleFragment>() : nullptr;
        if (!Shape) continue;
        const auto& Person = Row.GetFragmentData<FMythicIdentityFragment>();
        const FVector Anchor = Shape->CenterAt(Row.GetFragmentData<FTransformFragment>().GetTransform().GetLocation());
        Look(Person.GetEntityId(), Anchor, false);

        // Whatever a kill leaves behind makes it prey. People and somebody's herd are not.
        const auto* Kind = Living.FindKind(Person.GetKindTag());
        const auto* Habitat = Row.GetFragmentDataPtr<FMythicHabitatFragment>();
        const double Distance = FVector::Dist2D(Center, Anchor);
        if (!Kind || Kind->HasHands() || Kind->Profile.HarvestYields.IsEmpty() || (Habitat && Habitat->IsDomestic())
            || Rules.IsThreatened() || Distance > Fight.Awareness || IsAvoided(User, Person.GetEntityId(), Now)) continue;
        FMythicOpportunity Prey;
        for (const auto& Yield : Kind->Profile.HarvestYields) {
            if (Yield.Item && HasRoom(Yield.Item)) Prey.Goods.Add({Yield.Item, 1.f, Yield.Quantity});
        }
        if (Prey.Goods.IsEmpty()) continue;
        Prey.Subject = Person.GetEntityId();
        Prey.Anchor = Anchor;
        Prey.Worth = Rules.Weigh(FMythicActionEffect::Gives(Prey.Goods), Phase);
        Prey.Cost = Tuning.RiskAversion * Rules.FindRisk(Prey.Subject, true) + FindCost(Distance, 0.f);
        Prey.bPrey = true;
        if (Fight.Reach <= 0.f) {
            Prey.Missing.Add({[this, Id](const FMythicCarriedStack& Stack) { return FMythicResidentPack::CanWield(Living, Id, *Stack.Definition); }, 1, true});
            Prey.Needs = Prey.Missing;
        }
        Found.Add(MoveTemp(Prey));
    }
    // What lies behind a locked door is out of reach until somebody finds the key.
    if (const auto* Rows = Avoided.Find(Id)) {
        for (const auto& Row : *Rows) {
            if (Row.Key.IsEmpty() || !IsAvoided(User, Row.Subject, Now)) continue;
            auto& Locked = Found.AddDefaulted_GetRef();
            Locked.Subject = Row.Subject;
            Locked.Missing = Locked.Needs = Row.Key;
            Locked.Worth = Row.Worth;
        }
    }
    return Found;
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
    if (!Actions.Claim(Id, Row.Subject)) return false;
    const auto Place = Actions.FindClaimedPlace(Id).Get(Row.Anchor);
    Errand.bUrgent = Agent.bEngaged || Agent.bEscaping;
    const double Seconds = FVector::Dist2D(User.GetLocation(), Place) / FMath::Max(1.f, Agent.Pace(Errand.bUrgent));
    Errand.Entity = View.GetEntity();
    Errand.Subject = Row.Subject;
    Errand.Action = Row.Action;
    Errand.Choice = Row.Choice;
    Errand.Revision = Row.Revision;
    // Stopping a little short of the limit leaves room for the last step.
    Errand.Reach = Row.Reach * Tuning.ReachShare;
    Errand.Seconds = Row.Seconds;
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
    Agent.bNoRoute = false;
    Agent.TravelTo(Place);
    return true;
}

bool FMythicErrands::SetOut(const FMassEntityManager& Manager, const FMassEntityView& View, const FMythicParticipant& User,
    const FMythicWorthRules& Rules, float Bar, double Now, TArray<FMythicWant>& Kept) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicErrands_Search);
    TRACE_COUNTER_INCREMENT(MythicErrandSearches);
    const auto& Id = User.GetId();
    const auto Found = LookAround(Manager, View, User, Rules, Now);
    const FMythicErrandPlan Plan(Found, FMythicResidentPack::Read(Living, Id), Bar, UMythicDecisionSettings::Get().Errands);
    Kept = Plan.FindKept();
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

void FMythicErrands::Consider(FMassEntityManager& Manager, FMassEntityHandle Entity, const FMythicEntityId& Id, double Now) {
    const auto View = FMassEntityView::TryMakeView(Manager, Entity);
    if (!View.IsSet() || EatAtHome(Manager, View, Id, Now)) return;
    if (!CanSetOut(View)) return;
    const auto& Settings = UMythicDecisionSettings::Get();
    auto& Mind = View.GetFragmentData<FMythicSocialFragment>();
    const float Wants = FindIntention(Living, View, Now);
    if (const auto* Errand = Errands.Find(Id)) {
        if (Errand->bUrgent || Wants <= Errand->Utility + Settings.Cognition.DesireHysteresis) return;
        const auto Dropped = *Errand;
        Errands.Remove(Id);
        End(Manager, Id, Dropped);
        return;
    }
    const auto Rules = FMythicWorthRules::Read(Living, Id);
    if (!Rules || UseCarried(Manager, Entity, Id, *Rules) || Mind.NextSearch > Now || SearchesLeft <= 0) return;
    if (IsOnPost(View)) return;
    const auto User = FMythicParticipant::Find(*Living.GetWorld(), Id);
    if (!User) return;
    --SearchesLeft;
    TArray<FMythicWant> Kept;
    if (SetOut(Manager, View, *User, *Rules, FMath::Max(Wants, Settings.Errands.MinUtility), Now, Kept)) return;
    Mind.NextSearch = Now + Settings.Errands.SearchSeconds;
    const auto& Agent = View.GetFragmentData<FMythicNpcAgentFragment>();
    if (!Agent.bEngaged && !Agent.bEscaping) HandIn(View, Id, *Rules, Kept);
}
