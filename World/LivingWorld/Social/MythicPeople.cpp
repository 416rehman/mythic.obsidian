#include "World/LivingWorld/Social/MythicPeople.h"

#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "AI/Cognition/MythicWorthRules.h"
#include "AI/Party/PartySubsystem.h"
#include "Algo/AnyOf.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Interaction/WorldActions/MythicParticipant.h"
#include "Interaction/WorldActions/MythicWorldActions.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/MythicLootSettings.h"
#include "Itemization/Vendor/MythicVendorPricing.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicNpcAgent.h"
#include "MassEntityView.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/LivingWorld/Acquaintance/MythicAcquaintanceComponent.h"
#include "World/LivingWorld/Crime/MythicJusticeSubsystem.h"
#include "World/LivingWorld/Crime/MythicTestimony.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/LivingWorld/Relations/MythicRegard.h"
#include "World/LivingWorld/Relations/MythicReputation.h"
#include "World/LivingWorld/Senses/MythicEyes.h"
#include "World/LivingWorld/Senses/MythicSenses.h"
#include "World/LivingWorld/Senses/MythicSigns.h"
#include "World/LivingWorld/Senses/MythicTags_Senses.h"
#include "World/LivingWorld/Social/MythicNpcMinds.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicPeople)

#define LOCTEXT_NAMESPACE "MythicPeople"

namespace {
bool IsPlayer(const FMythicEntityId& Id) {
    return Id.GetDomain() == EMythicEntityDomain::PlayerCharacter;
}

const FMythicPeopleTuning& GetPeopleTuning() {
    return UMythicRelationsAndLawSettings::Get().People;
}

float ReadVent(const FMythicPersonalityFragment& Person, EMythicVentChannel Channel) {
    return Person.VentWeights[static_cast<int32>(Channel)];
}
}

void UMythicPeople::Initialize(UMythicLivingWorldSubsystem& InLiving) {
    Living = &InLiving;
    const auto& Tuning = GetPeopleTuning();
    CallAction = Tuning.Call.LoadSynchronous();
    TellAction = Tuning.Tell.LoadSynchronous();
    YieldAction = Tuning.Yield.LoadSynchronous();
    SpareAction = Tuning.Spare.LoadSynchronous();
    RobAction = Tuning.Rob.LoadSynchronous();
    HushAction = Tuning.Hush.LoadSynchronous();
    Approaches.Reset();
    for (const auto& Row : UMythicRelationsAndLawSettings::Get().Approaches) Approaches.Add(Row.Action.LoadSynchronous());
}

void UMythicPeople::Reset() {
    Truces.Reset();
    QuietUntil.Reset();
    Answers.Reset();
}

double UMythicPeople::Now() const {
    return UMythicClockSubsystem::Now(*GetWorld());
}

const TMap<FMythicEntityId, FMythicTruce>& UMythicPeople::ReadTruces(double Time) {
    for (auto It = Truces.CreateIterator(); It; ++It) {
        auto& Row = It.Value();
        if (Time < Row.Until) continue;
        if (!Row.bAtMercy) {
            It.RemoveCurrent();
            continue;
        }
        Free(It.Key(), Row, Time);
        if (const auto Body = IsPlayer(It.Key()) ? FMythicParticipant::Find(*GetWorld(), It.Key()) : nullptr) {
            Body->Tell(GetPeopleTuning().Ignores, EMythicNews::Speech, FText());
        }
    }
    return Truces;
}

void UMythicPeople::VisitAtMercy(const FMythicEntityId& Winner, TFunctionRef<void(const FMythicEntityId&)> Visit) const {
    for (const auto& [Loser, Row] : Truces) {
        if (Row.bAtMercy && Row.Winner == Winner) Visit(Loser);
    }
}

bool UMythicPeople::IsHeld(const FMythicEntityId& Who) const {
    const auto* Row = Truces.Find(Who);
    return Row && Row->bAtMercy;
}

bool UMythicPeople::HasAtMercy(const FMythicEntityId& Winner) const {
    return Algo::AnyOf(Truces, [&Winner](const auto& Pair) { return Pair.Value.bAtMercy && Pair.Value.Winner == Winner; });
}

void UMythicPeople::Free(const FMythicEntityId& Who, FMythicTruce& Truce, double Time) const {
    Truce.bAtMercy = false;
    Truce.Until = Time + GetPeopleTuning().TruceSeconds;
    const auto Body = MythicCurrency::ResolveNpc(*GetWorld(), Who);
    auto* Agent = Body.IsSet() ? Body.GetFragmentDataPtr<FMythicNpcAgentFragment>() : nullptr;
    if (!Agent) return;
    Agent->WatchUntil = 0.;
    Agent->bReplan = true;
}

void UMythicPeople::NoteBlow(const FMythicEntityId& Attacker, const FMythicEntityId& Victim) {
    if (Truces.IsEmpty()) return;
    const auto IsCovered = [this](const FMythicTruce& Row, const FMythicEntityId& Other) {
        const auto& Tuning = GetPeopleTuning();
        if (Row.bBroken || (Row.bAtMercy && Now() < Row.Until - Tuning.HoldSeconds + Tuning.GraceSeconds)) return false;
        return Row.Winner == Other || (Row.Side.IsValid() && Row.Side == MythicCurrency::ResolveNpcFaction(*GetWorld(), Other));
    };
    auto* Own = Truces.Find(Attacker);
    if (Own && IsCovered(*Own, Victim)) {
        Free(Attacker, *Own, Now());
        Own->bBroken = true;
    }
    auto* Theirs = Truces.Find(Victim);
    if (!Theirs || !IsCovered(*Theirs, Attacker)) return;
    Free(Victim, *Theirs, Now());
    Truces.Remove(Victim);
    Remember(Attacker, Victim, TAG_LIVINGWORLD_ACTION_VIOLENCE_CRUELTY);
    if (const auto Doer = FMythicParticipant::Find(*GetWorld(), Attacker)) {
        Submit(*Doer, Victim, TAG_LIVINGWORLD_ACTION_VIOLENCE_CRUELTY, EMythicViolenceDisposition::Unlawful);
    }
}

float UMythicPeople::FindMercy(const FMythicEntityId& Who, const FMythicEntityId& Of, double Time) const {
    const auto& Tuning = GetPeopleTuning();
    float Mercy = Tuning.ExpectedMercy;
    if (const auto* Mind = Living->GetMinds()->Find(Who)) {
        for (const auto& Fact : Mind->Beliefs) {
            if (Fact.Culprit != Of) continue;
            const float Shown = Fact.EventTag == TAG_LIVINGWORLD_ACTION_SOCIAL_SPARE ? 1.f
                : Fact.EventTag == TAG_LIVINGWORLD_ACTION_VIOLENCE_CRUELTY ? -1.f : 0.f;
            Mercy += Shown * Tuning.MercyPerDeed * Fact.Recall(Time);
        }
    }
    return FMath::Clamp(Mercy, 0.f, 1.f);
}

float UMythicPeople::FindThreat(const FMythicEntityId& Who, const FMythicEntityId& Culprit, double Time) const {
    float Worst = 0.f;
    const auto* Mind = Living->GetMinds()->Find(Who);
    if (!Mind) return Worst;
    const auto& Policy = UMythicRelationsAndLawSettings::Get();
    for (const auto& Fact : Mind->Beliefs) {
        if (Fact.Culprit != Culprit || Fact.Subject != Who) continue;
        if (const auto* Row = Policy.FindApproach(Fact.EventTag)) Worst = FMath::Max(Worst, Row->Frightens * Fact.Recall(Time));
    }
    return Worst;
}

TOptional<FMythicSaid> UMythicPeople::TakeAnswer(const FMythicEntityId& Speaker, const FMythicEntityId& Player) {
    const auto* Known = Answers.Find(Player);
    if (!Known || Known->Key != Speaker) return {};
    return Answers.FindAndRemoveChecked(Player).Value;
}

void UMythicPeople::Answer(const FMythicEntityId& Speaker, const FMythicEntityId& Listener, FMythicSaid Said) {
    if (IsPlayer(Listener)) Answers.Add(Listener, {Speaker, MoveTemp(Said)});
}

void UMythicPeople::Submit(const FMythicParticipant& Doer, const FMythicEntityId& Subject, FGameplayTag Act, EMythicViolenceDisposition Disposition) {
    auto& World = Doer.GetWorld();
    FMythicActionEvent Event;
    Event.Perpetrator = MythicCurrency::ResolveActorForEntity(&World, Doer.GetId());
    Event.PerpetratorId = Doer.GetId();
    Event.SubjectEntityId = Subject;
    Event.VictimFactionOverride = MythicCurrency::ResolveNpcFaction(World, Subject);
    Event.IncidentLocation = Doer.GetLocation();
    Event.ActionTag = Act;
    Event.CategoryFlags = EMythicEventCategory::Social;
    Event.ViolenceDisposition = Disposition;
    World.GetSubsystem<UMythicActionEventSubsystem>()->SubmitAction(Event);
}

bool UMythicPeople::AreFighting(const FMythicEntityId& First, const FMythicEntityId& Second) const {
    const auto& World = *GetWorld();
    const double Time = Now();
    const auto Fights = [&](const FMythicEntityId& Who, const FMythicEntityId& Other) {
        const auto Body = MythicCurrency::ResolveNpc(World, Who);
        const auto* Fight = Body.IsSet() ? Body.GetFragmentDataPtr<FMythicNpcFightFragment>() : nullptr;
        return Fight && (Fight->Opponent == Other || (Fight->Focus == Other && Time < Fight->RememberUntil));
    };
    return Fights(First, Second) || Fights(Second, First);
}

TOptional<EMythicPressureChannel> UMythicPeople::FindWorry(const FMythicEntityId& Id) const {
    const auto Feelings = Living->GetMinds()->ReadFeelings(Id, Now());
    const auto Worst = Feelings[EMythicPressureChannel::Grief] > Feelings[EMythicPressureChannel::Threat]
        ? EMythicPressureChannel::Grief : EMythicPressureChannel::Threat;
    return Feelings[Worst] >= GetPeopleTuning().ComfortFrom ? Worst : TOptional<EMythicPressureChannel>();
}

bool UMythicPeople::MayCall(const FMythicEntityId& Id) const {
    const auto* Until = QuietUntil.Find(Id);
    return !Until || Now() >= *Until;
}

bool UMythicPeople::IsRepeat(const FMythicEntityId& Speaker, const FMythicEntityId& Listener, FGameplayTag Act) const {
    // A player keeps no such memory, so the speaker's own one answers for both.
    const auto* Mind = Living->GetMinds()->Find(IsPlayer(Listener) ? Speaker : Listener);
    return Mind && Mind->Beliefs.ContainsByPredicate([&, Time = Now()](const auto& Fact) {
        return Fact.EventTag == Act && Fact.Culprit == Speaker && Fact.Subject == Listener && Fact.IsNews(Time);
    });
}

void UMythicPeople::Remember(const FMythicEntityId& Doer, const FMythicEntityId& Subject, FGameplayTag Act) const {
    FMythicBelief Fact;
    Fact.EventTag = Act;
    Fact.Subject = Subject;
    Fact.Culprit = Doer;
    Fact.InvolvedFaction = MythicCurrency::ResolveNpcFaction(*GetWorld(), Doer);
    if (const auto Place = FMythicEyes::FindFace(*GetWorld(), Doer)) Fact.Cell = Living->GetTerritoryGrid()->WorldToCell(*Place);
    for (const auto& Id : {Doer, Subject}) {
        if (!IsPlayer(Id)) Living->GetMinds()->Learn(Id, Fact, Now());
    }
}

void UMythicPeople::GatherActions(const FMythicParticipant& User, const FMythicEntityId& Subject, TArray<FMythicWorldActionOffer>& Offers) const {
    if (User.GetId() == Subject || !User.HasHands()) return;
    const bool bPlayer = IsPlayer(Subject);
    const auto Body = bPlayer ? FMassEntityView() : MythicCurrency::ResolveNpc(*GetWorld(), Subject);
    const int32 First = Offers.Num();
    ON_SCOPE_EXIT { for (auto& Offer : TArrayView<FMythicWorldActionOffer>(Offers).RightChop(First)) Offer.Effect.bForMany = true; };
    if (bPlayer ? !FMythicParticipant::Find(*GetWorld(), Subject) : !Living->CanRespond(Body, Subject, Now())) return;
    OfferCall(User, Subject, Offers);
    // Only people have a role. Nobody talks a wolf out of anything.
    if (!bPlayer && !Body.GetFragmentData<FMythicIdentityFragment>().GetRoleTag().IsValid()) return;
    OfferFight(User, Subject, Offers);
    OfferTestimony(User, Subject, Offers);
    if (!AreFighting(User.GetId(), Subject)) OfferApproaches(User, Subject, Offers);
}

void UMythicPeople::OfferCall(const FMythicParticipant& User, const FMythicEntityId& Attacker, TArray<FMythicWorldActionOffer>& Offers) const {
    const auto& Id = User.GetId();
    if (!CallAction || !MayCall(Id)) return;
    auto Cry = FMythicActionEffect::ChangesNothing();
    if (AreFighting(Id, Attacker)) {
        if (IsPlayer(Id) && FMythicWorthRules::FindRisk(*Living, Id, Attacker) < GetPeopleTuning().HopelessFrom) return;
        Cry.bCalls = true;
    } else {
        const auto Body = MythicCurrency::ResolveNpc(*GetWorld(), Id);
        const auto* Fight = Body.IsSet() ? Body.GetFragmentDataPtr<FMythicNpcFightFragment>() : nullptr;
        if (!Fight || Fight->Threat != Attacker || !Fight->Ward.IsValid()) return;
        Cry.Helps = Fight->Ward;
    }
    Offers.Emplace(*CallAction, Cry);
}

void UMythicPeople::OfferFight(const FMythicParticipant& User, const FMythicEntityId& Subject, TArray<FMythicWorldActionOffer>& Offers) const {
    const auto& Tuning = GetPeopleTuning();
    const auto& Id = User.GetId();
    const auto* Theirs = Truces.Find(Subject);
    if (Theirs && Theirs->bAtMercy && Theirs->Winner == Id) {
        if (SpareAction) {
            auto Mercy = FMythicActionEffect::ChangesNothing();
            Mercy.bSpares = true;
            Offers.Emplace(*SpareAction, Mercy);
        }
        const auto Loser = FMythicParticipant::Find(*GetWorld(), Subject);
        const auto* Coin = GetDefault<UMythicLootSettings>()->GetCurrencyItemDefinition();
        const int32 Coins = Loser ? FMath::CeilToInt32(FMythicVendorPricing::CountCoins(*Loser, *Coin) * Tuning.RobShare) : 0;
        if (RobAction && Coins > 0) {
            auto Loot = FMythicActionEffect::Gives(Coin, Coins);
            // Taking from an enemy weighs on nobody.
            if (MythicRegard::InTruth(*GetWorld(), Id, Subject).Stance != EMythicStance::Hostile) {
                Loot.Against({MythicCurrency::ResolveNpcFaction(*GetWorld(), Subject), Subject});
            }
            Offers.Emplace(*RobAction, Loot, Coins);
        }
        return;
    }
    if (!AreFighting(Id, Subject)) return;
    if (IsPlayer(Id) && FMythicWorthRules::FindRisk(*Living, Id, Subject) < Tuning.HopelessFrom) return;
    if (!YieldAction || Truces.Contains(Id)) return;
    // The law has its own way to give up.
    const auto* Justice = GetWorld()->GetSubsystem<UMythicJusticeSubsystem>();
    const auto Office = Justice ? Justice->FindOffice(Subject) : FMythicFactionId();
    const auto* Wanted = Office.IsValid() ? Living->GetReputation()->Find(Id, Office) : nullptr;
    if (Wanted && Wanted->IsSuspect()) return;
    auto Plea = FMythicActionEffect::ChangesNothing();
    Plea.Mercy = FindMercy(Id, Subject, Now());
    Offers.Emplace(*YieldAction, Plea);
}

void UMythicPeople::OfferTestimony(const FMythicParticipant& User, const FMythicEntityId& Subject, TArray<FMythicWorldActionOffer>& Offers) const {
    const auto* Justice = GetWorld()->GetSubsystem<UMythicJusticeSubsystem>();
    if (!Justice || !Justice->HasOpenCases()) return;
    const auto& Id = User.GetId();
    if (HushAction && !IsPlayer(Subject)) {
        int32 Price = 0;
        Justice->VisitCases(Subject, [&](const FMythicVerdict& Case) {
            const auto* Known = Living->GetMinds()->FindFact(Subject, Case);
            if (Case.Culprit == Id && !(Known && Known->Paid)) Price = FMath::Max(Price, Case.Price);
        });
        const int32 Cost = FMath::CeilToInt32(Price * GetPeopleTuning().HushShare);
        if (Cost > 0) {
            auto Effect = FMythicActionEffect::ChangesNothing();
            Effect.Settles = Price;
            const auto* Coin = GetDefault<UMythicLootSettings>()->GetCurrencyItemDefinition();
            Offers.Emplace_GetRef(*HushAction, Effect.For(Cost), Cost).Require(User,
                [Coin](const FMythicCarriedStack& Stack) { return Stack.Definition == Coin; }, Cost, CONTEXT_ACTION_REASON_NO_ITEM);
        }
    }
    if (IsPlayer(Id)) return;
    const auto Office = Justice->FindOffice(Subject);
    float Told = 0.f, Called = 0.f;
    Justice->VisitCases(Id, [&](const FMythicVerdict& Case) {
        const bool bNamed = Case.Culprit == Subject;
        if (!bNamed && Case.Faction != Office) return;
        const auto Wish = FMythicTestimony::Weigh(*Living, Id, Case);
        if (!Wish.IsWilling()) return;
        if (bNamed) {
            const auto* Shout = FMythicSensesConfig::Get().FindSign(TAG_Sign_Noise_Shout);
            Justice->VisitOfficers(Case.Faction, User.GetLocation(), Shout ? Shout->Reach : 0.f, [&](const FMassEntityView&, const FMythicEntityId& Officer) {
                if (Officer != Id) Called = FMath::Max(Called, Wish.Will);
                return Called <= 0.f;
            });
        } else if (const auto* Fact = Living->GetMinds()->FindFact(Id, Case); Fact && !Living->GetMinds()->Knows(Subject, *Fact)) {
            Told = FMath::Max(Told, Wish.Will);
        }
    });
    const auto Offer = [&Offers](UMythicContextActionDefinition* Action, float Will, bool bCalls) {
        if (!Action || Will <= 0.f) return;
        auto Effect = FMythicActionEffect::ChangesNothing();
        Effect.Tells = FMath::Min(1.f, Will);
        Effect.bCalls = bCalls;
        Offers.Emplace(*Action, Effect);
    };
    Offer(TellAction, Told, false);
    if (MayCall(Id) && !AreFighting(Id, Subject)) Offer(CallAction, Called, true);
}

void UMythicPeople::OfferApproaches(const FMythicParticipant& User, const FMythicEntityId& Subject, TArray<FMythicWorldActionOffer>& Offers) const {
    // Nobody but their own thoughts can comfort a player.
    const bool bWorried = !IsPlayer(Subject) && FindWorry(Subject).IsSet();
    const auto& Rows = UMythicRelationsAndLawSettings::Get().Approaches;
    for (int32 I = 0; I < FMath::Min(Rows.Num(), Approaches.Num()); ++I) {
        const auto& Row = Rows[I];
        if (!Approaches[I] || (Row.Comforts > 0.f && !bWorried)) continue;
        // Nobody chooses to say the same thing twice while it is still fresh. A player may.
        if (!IsPlayer(User.GetId()) && IsRepeat(User.GetId(), Subject, Row.Act)) continue;
        Offers.Emplace(*Approaches[I], FMythicActionEffect::Affects(Subject, Row.Pleases, Row.Frightens, Row.Comforts));
    }
}

bool UMythicPeople::Perform(FMythicParticipant& User, const FMythicEntityId& Subject, const FMythicWorldActionOffer& Offer, FGameplayTag& Failure) {
    const auto* Action = Offer.Definition;
    if (Action == CallAction) {
        const double Time = Now();
        for (auto It = QuietUntil.CreateIterator(); It; ++It) {
            if (It.Value() <= Time) It.RemoveCurrent();
        }
        QuietUntil.Add(User.GetId(), Time + GetPeopleTuning().CallSeconds);
        return true;
    }
    if (Action == TellAction) {
        Living->GetMinds()->Tell(User.GetId(), Subject, Now());
        return true;
    }
    if (Action == YieldAction) {
        GiveUp(User, Subject);
        return true;
    }
    if (Action == SpareAction || Action == RobAction) {
        if (Release(User, Subject, Action == RobAction)) return true;
        Failure = CONTEXT_ACTION_REASON_UNAVAILABLE;
        return false;
    }
    if (Action == HushAction) {
        Silence(User, Subject);
        return true;
    }
    const int32 Index = Approaches.IndexOfByKey(Action);
    if (Index == INDEX_NONE) return false;
    Approach(User, Subject, UMythicRelationsAndLawSettings::Get().Approaches[Index]);
    return true;
}

void UMythicPeople::GiveUp(FMythicParticipant& User, const FMythicEntityId& Winner) {
    auto& World = *GetWorld();
    const double Time = Now();
    const auto& Id = User.GetId();
    const auto Side = MythicCurrency::ResolveNpcFaction(World, Winner);
    Truces.Add(Id, {Winner, Side, Time + GetPeopleTuning().HoldSeconds});
    StopFighting(Id, Winner, GetPeopleTuning().HoldSeconds);
    StopFighting(Winner, Id, 0.f);
    if (const auto Listener = IsPlayer(Winner) ? FMythicParticipant::Find(World, Winner) : nullptr) {
        Listener->Tell(GetPeopleTuning().GivesUp, EMythicNews::Speech, FText::FromString(Living->GetMinds()->NamePerson(Id)));
    }
    Submit(User, Winner, TAG_LIVINGWORLD_ACTION_SOCIAL_SUBMIT);
}

void UMythicPeople::StopFighting(const FMythicEntityId& Who, const FMythicEntityId& Other, float StandSeconds) const {
    const auto Body = MythicCurrency::ResolveNpc(*GetWorld(), Who);
    auto* Fight = Body.IsSet() ? Body.GetFragmentDataPtr<FMythicNpcFightFragment>() : nullptr;
    auto* Agent = Fight ? Body.GetFragmentDataPtr<FMythicNpcAgentFragment>() : nullptr;
    auto* Brain = GetWorld()->GetSubsystem<UMythicCognitiveBrainSubsystem>();
    if (!Agent || !Brain) return;
    Fight->Forgive(Other);
    if (Fight->Opponent == Other || StandSeconds > 0.f) {
        Brain->ReleaseStrike(Who);
        Living->CancelNpcAttack(Body.GetEntity());
        Fight->Opponent.Reset();
        // What they chose at their last look is out of date now.
        Fight->SightIndex = INDEX_NONE;
        Agent->bEngaged = Agent->bHold = Agent->bEscaping = false;
        Agent->bReplan = true;
    }
    Agent->WatchUntil = FMath::Max(Agent->WatchUntil, Now() + StandSeconds);
    Brain->LookInto(Body.GetEntity(), Who, Now());
}

bool UMythicPeople::Release(FMythicParticipant& User, const FMythicEntityId& Loser, bool bRob) {
    auto& World = *GetWorld();
    auto* Truce = Truces.Find(Loser);
    const auto Body = FMythicParticipant::Find(World, Loser);
    if (!Truce || !Body) return false;
    int32 Coins = 0;
    if (bRob) {
        auto& Coin = *GetDefault<UMythicLootSettings>()->GetCurrencyItemDefinition();
        Coins = FMath::CeilToInt32(FMythicVendorPricing::CountCoins(*Body, Coin) * GetPeopleTuning().RobShare);
        if (Coins <= 0 || !Body->Pay(Coin, Coins)) return false;
        User.Earn(Coin, Coins);
    }
    Free(Loser, *Truce, Now());
    Body->Tell(GetPeopleTuning().LetsGo, EMythicNews::Speech, Coins > 0
        ? FText::Format(LOCTEXT("Robbed", "They took {0} {0}|plural(one=coin,other=coins)."), Coins) : FText());
    const FGameplayTag Act = bRob ? TAG_LIVINGWORLD_ACTION_THEFT_ROB.GetTag() : TAG_LIVINGWORLD_ACTION_SOCIAL_SPARE.GetTag();
    Remember(User.GetId(), Loser, Act);
    Submit(User, Loser, Act, bRob ? EMythicViolenceDisposition::Unlawful : EMythicViolenceDisposition::None);
    return true;
}

void UMythicPeople::Silence(FMythicParticipant& User, const FMythicEntityId& Witness) {
    const auto& Tuning = GetPeopleTuning();
    const auto& Id = User.GetId();
    int32 Price = 0;
    float Will = 0.f;
    TArray<FMythicVerdict, TInlineAllocator<2>> Cases;
    const auto* Justice = GetWorld()->GetSubsystem<UMythicJusticeSubsystem>();
    Justice->VisitCases(Witness, [&](const FMythicVerdict& Case) {
        if (Case.Culprit != Id) return;
        Cases.Add(Case);
        Price = FMath::Max(Price, Case.Price);
    });
    const int32 Cost = FMath::CeilToInt32(Price * Tuning.HushShare);
    for (const auto& Case : Cases) Will = FMath::Max(Will, FMythicTestimony::Weigh(*Living, Witness, Case, Cost).Will);
    auto& Coin = *GetDefault<UMythicLootSettings>()->GetCurrencyItemDefinition();
    // Nobody takes coins for a promise that they would not keep.
    const bool bSold = Will < UMythicRelationsAndLawSettings::Get().Testimony.LeastWill && User.Pay(Coin, Cost);
    if (bSold) {
        if (const auto Seller = FMythicParticipant::Find(*GetWorld(), Witness)) Seller->Earn(Coin, Cost);
        for (const auto& Case : Cases) Living->GetMinds()->Promise(Witness, Case, Cost);
    }
    Answer(Witness, Id, {bSold ? Tuning.Silent : Tuning.Honest});
}

void UMythicPeople::Approach(FMythicParticipant& User, const FMythicEntityId& Subject, const FMythicApproach& Row) {
    auto& World = *GetWorld();
    const double Time = Now();
    const auto& Id = User.GetId();
    const auto Stance = MythicRegard::Between(World, Subject, Id).Stance;
    if (Row.Comforts > 0.f) {
        if (const auto Worry = FindWorry(Subject)) Living->GetMinds()->Relieve(Subject, *Worry, 1.f - Row.Comforts, Time);
    }
    Remember(Id, Subject, Row.Act);
    Submit(User, Subject, Row.Act);
    if (const auto Listener = IsPlayer(Subject) ? FMythicParticipant::Find(World, Subject) : nullptr) {
        Listener->Tell(Row.Says, EMythicNews::Speech, FText::FromString(Living->GetMinds()->NamePerson(Id)));
        return;
    }

    const auto Body = MythicCurrency::ResolveNpc(World, Subject);
    const auto& Tuning = GetPeopleTuning();
    if (Row.FindHarm() > 0.f) {
        Answer(Subject, Id, Resent(Id, Subject, Body, Row));
        return;
    }
    if (Stance == EMythicStance::Hostile) {
        Answer(Subject, Id, {Tuning.Cold});
        return;
    }
    const auto& Hello = Stance == EMythicStance::Friendly ? Tuning.Warm : Tuning.Hello;
    Answer(Subject, Id, {Row.Answer.IsEmpty() ? Hello : Row.Answer});
    const auto* Players = Row.Standing > 0.f ? World.GetSubsystem<UMythicPlayerRegistrySubsystem>() : nullptr;
    auto* Player = Players ? Players->GetPlayerStateForEntity(Id) : nullptr;
    auto* Known = Player ? Player->GetAcquaintanceComponent() : nullptr;
    const auto* Contact = Known ? Known->FindContact(Subject) : nullptr;
    if (!Known || (Contact && Contact->HasFlag(EMythicNpcRelationFlags::Complimented))) return;
    const auto Side = MythicCurrency::ResolveNpcFaction(World, Subject);
    FMythicFactionData Data;
    if (!Living->GetFactionDatabase()->GetFaction(Side, Data)) return;
    Known->ServerRecordInteraction(Subject, Data.FactionTag, EMythicNpcInteraction::Complimented);
    World.GetSubsystem<UMythicJusticeSubsystem>()->Credit(Id, Side, Row.Act, Row.Standing);
}

FMythicSaid UMythicPeople::Resent(const FMythicEntityId& User, const FMythicEntityId& Subject, const FMassEntityView& Body, const FMythicApproach& Row) {
    const auto& Tuning = GetPeopleTuning();
    const auto Person = FMythicNPCGenerator::FindPersonality(*Living, Subject);
    const float Temper = ReadVent(Person, EMythicVentChannel::Fight);
    auto* Fight = Body.GetFragmentDataPtr<FMythicNpcFightFragment>();
    if (Fight && Temper >= Row.AngerFrom) {
        if (auto* Parties = GetWorld()->GetSubsystem<UMythicPartySubsystem>(); Parties && IsPlayer(User)) Parties->RemoveCompanion(User, Subject);
        Fight->Order(User, Now());
        return {Tuning.Angry, true};
    }
    const float Strictness = ReadVent(Person, EMythicVentChannel::Enforce);
    if (Strictness >= Tuning.CallFrom && Strictness >= Temper && UMythicRelationsAndLawSettings::Get().FindCrimeFor(Row.Act)) {
        Shout(Subject);
        return {Tuning.Calls, true};
    }
    const float Timidity = FMath::Max(ReadVent(Person, EMythicVentChannel::Flee), ReadVent(Person, EMythicVentChannel::Submit));
    return {Timidity >= Tuning.CowerFrom ? Tuning.Afraid : Tuning.Cold};
}

void UMythicPeople::Shout(const FMythicEntityId& Who) const {
    if (const auto Body = FMythicParticipant::Find(*GetWorld(), Who)) Living->GetSigns()->MakeNoise(Who, TAG_Sign_Noise_Shout, Body->GetLocation());
}

TArray<FString> UMythicPeople::Describe(const FMythicEntityId& Id, double Time) const {
    TArray<FString> Lines;
    const auto& Minds = *Living->GetMinds();
    if (const auto* Row = Truces.Find(Id)) {
        Lines.Add(FString::Printf(TEXT("Gave up to %s, %s, %.0f s left"), *Minds.NamePerson(Row->Winner),
            Row->bBroken ? TEXT("but struck again") : Row->bAtMercy ? TEXT("waits for an answer") : TEXT("is left alone"), Row->Until - Time));
    }
    VisitAtMercy(Id, [&](const FMythicEntityId& Loser) { Lines.Add(TEXT("Has at their mercy ") + Minds.NamePerson(Loser)); });
    const auto Body = MythicCurrency::ResolveNpc(*GetWorld(), Id);
    const auto* Fight = Body.IsSet() ? Body.GetFragmentDataPtr<FMythicNpcFightFragment>() : nullptr;
    if (Fight && Fight->Opponent.IsValid()) {
        Lines.Add(FString::Printf(TEXT("Expects mercy %.2f from %s"), FindMercy(Id, Fight->Opponent, Time), *Minds.NamePerson(Fight->Opponent)));
    }
    if (const auto* Mind = Minds.Find(Id)) {
        for (const auto& Fact : Mind->Beliefs) {
            if (const auto Wish = FMythicTestimony::Weigh(*Living, Id, Fact)) {
                Lines.Add(FString::Printf(TEXT("About %s by %s: %s"), *Fact.EventTag.ToString(), *Minds.NamePerson(Fact.Culprit), *Wish->Describe()));
            }
        }
    }
    return Lines;
}

#undef LOCTEXT_NAMESPACE
