#include "World/LivingWorld/Crime/MythicJusticeSubsystem.h"

#include "AI/Party/PartySubsystem.h"
#include "CollisionQueryParams.h"
#include "Engine/World.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Interaction/WorldActions/MythicParticipant.h"
#include "Interaction/WorldActions/MythicWorldActions.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/MythicLootSettings.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicCombatContactProxySubsystem.h"
#include "Mass/MythicNpcAgent.h"
#include "MassEntitySubsystem.h"
#include "MassEntityView.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/LivingWorld/Changes/MythicStores.h"
#include "World/LivingWorld/Crime/MythicFactionLawSubsystem.h"
#include "World/LivingWorld/Crime/MythicTestimony.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Relations/MythicReputation.h"
#include "World/LivingWorld/Senses/MythicEyes.h"
#include "World/LivingWorld/Senses/MythicSigns.h"
#include "World/LivingWorld/Senses/MythicTags_Senses.h"
#include "World/LivingWorld/Social/MythicNpcMinds.h"
#include "World/LivingWorld/Social/MythicPeople.h"

#define LOCTEXT_NAMESPACE "MythicJustice"

namespace {
const UItemDefinition& GetCoin() {
    return *GetDefault<UMythicLootSettings>()->GetCurrencyItemDefinition();
}

int32 CountCoins(const FMythicParticipant& Bearer) {
    int32 Coins = 0;
    Bearer.VisitCarried([&Coins](const FMythicCarriedStack& Stack) {
        if (Stack.Definition == &GetCoin()) Coins += Stack.Quantity;
        return true;
    });
    return Coins;
}

const FMythicSanctionRung* FindRung(EMythicSanction Answer) {
    return UMythicRelationsAndLawSettings::Get().Sanctions.FindByPredicate([Answer](const auto& Rung) { return Rung.Answer == Answer; });
}

FMythicActionEffect SettlesDebt(int32 Debt, int32 Cost) {
    auto Effect = FMythicActionEffect::ChangesNothing();
    Effect.Settles = Debt;
    return Effect.For(Cost);
}
}

void UMythicJusticeSubsystem::Initialize(FSubsystemCollectionBase& Collection) {
    Super::Initialize(Collection);
    Living = Collection.InitializeDependency<UMythicLivingWorldSubsystem>();
    Record = Living ? Living->GetReputation() : nullptr;
    const auto& Policy = UMythicRelationsAndLawSettings::Get();
    Rungs.Reset(Policy.Sanctions.Num());
    for (const auto& Rung : Policy.Sanctions) Rungs.Add(Rung.Action.LoadSynchronous());
    Pay = Policy.Law.Pay.LoadSynchronous();
    Bribe = Policy.Law.Bribe.LoadSynchronous();
    GiveUp = Policy.Law.GiveUp.LoadSynchronous();
    AskPardon = Policy.Law.AskPardon.LoadSynchronous();
}

void UMythicJusticeSubsystem::OnWorldBeginPlay(UWorld& InWorld) {
    Super::OnWorldBeginPlay(InWorld);
    if (InWorld.GetNetMode() == NM_Client) return;
    Cadence = UMythicClockSubsystem::RegisterWorldCadence(&InWorld, GetDefault<UMythicClockSettings>()->JusticeCadenceId, {},
        FSimpleDelegate::CreateUObject(this, &ThisClass::Step));
}

void UMythicJusticeSubsystem::Deinitialize() {
    UMythicClockSubsystem::CancelHandle(GetWorld(), Cadence);
    Super::Deinitialize();
}

double UMythicJusticeSubsystem::Now() const {
    return UMythicClockSubsystem::Now(*GetWorld());
}

TArray<FMythicVerdict, TInlineAllocator<1>> UMythicJusticeSubsystem::ListVerdicts(const FMythicActionEvent& Act) {
    TArray<FMythicVerdict, TInlineAllocator<1>> Verdicts;
    if (!Act.Judgement || !Act.PerpetratorId.IsValid()) return Verdicts;
    const auto& Decision = *Act.Judgement;
    for (const auto* Ruling : {&Decision.Territory, &Decision.Victim, &Decision.Command}) {
        const auto* Crime = Ruling->Verdict == EMythicFactionLawVerdict::Crime
            ? UMythicRelationsAndLawSettings::Get().FindCrime(Ruling->Crime) : nullptr;
        const bool bKnown = Verdicts.ContainsByPredicate([Ruling](const auto& Other) { return Other.Faction == Ruling->Faction; });
        if (!Crime || bKnown) continue;
        auto& Verdict = Verdicts.AddDefaulted_GetRef();
        Verdict.Incident = Act.IncidentId;
        Verdict.Culprit = Act.PerpetratorId;
        Verdict.Subject = Act.SubjectEntityId;
        Verdict.Faction = Ruling->Faction;
        Verdict.Act = Act.ActionTag;
        Verdict.Crime = Crime->Crime;
        Verdict.bWronged = !Act.VictimFactionOverride.IsValid() || Act.VictimFactionOverride == Ruling->Faction;
        Verdict.Standing = -Crime->StandingLoss;
        Verdict.Price = Crime->Price;
        Verdict.Cell = Act.OverrideCell;
    }
    return Verdicts;
}

void UMythicJusticeSubsystem::Review(const FMythicActionEvent& Act) {
    const auto Verdicts = ListVerdicts(Act);
    if (Verdicts.IsEmpty() && Act.ViolenceDisposition == EMythicViolenceDisposition::None && !Act.Judgement->Territory.bMatchedAuthoredRule) return;
    if (Reviews.Num() >= UMythicRelationsAndLawSettings::Get().DecisionHistory) Reviews.RemoveAt(0, 1, EAllowShrinking::No);
    auto& Review = Reviews.AddDefaulted_GetRef();
    Review.Incident = Act.IncidentId;
    Review.Culprit = Act.PerpetratorId;
    Review.Disposition = Act.ViolenceDisposition;
    Review.Decision = *Act.Judgement;
    for (const auto& Verdict : Verdicts) Review.Reports.Add({Verdict});
}

void UMythicJusticeSubsystem::Resolve(const FMythicVerdict& Verdict, EMythicReportOutcome Outcome, int32 Witnesses) {
    for (int32 I = Reviews.Num() - 1; I >= 0; --I) {
        if (Reviews[I].Incident != Verdict.Incident) continue;
        for (auto& Report : Reviews[I].Reports) {
            if (Report.Verdict.Faction != Verdict.Faction || Report.Verdict.Crime != Verdict.Crime) continue;
            Report.Outcome = Outcome;
            if (Witnesses) Report.Witnesses = Witnesses;
            return;
        }
    }
}

bool UMythicJusticeSubsystem::HasCase(const FGuid& Incident, const FMythicEntityId& Culprit) const {
    if (Record->GetReports().ContainsByPredicate([&Incident](const auto& Report) { return Report.Verdict.Incident == Incident; })) return true;
    for (const auto& Row : Record->Read(Culprit)) {
        if (Row.Deeds.ContainsByPredicate([&Incident](const auto& Deed) { return Deed.Incident == Incident; })) return true;
    }
    return false;
}

void UMythicJusticeSubsystem::Report(const FMythicPendingActionEvent& Act, TConstArrayView<FMythicEyewitness> Witnesses) {
    const auto& Law = UMythicRelationsAndLawSettings::Get().Law;
    const double Time = Now();
    const auto* Parties = GetWorld()->GetSubsystem<UMythicPartySubsystem>();
    for (const auto& Verdict : Act.Verdicts) {
        FMythicCrimeReport Report{Verdict, Act.Claim};
        Report.LandsAt = Time + Law.ReportSeconds;
        for (const auto& Witness : Witnesses) {
            // Nobody turns in the people they travel with.
            if (Parties->AreTogether(Witness.Id, Verdict.Culprit)) continue;
            Report.Witnesses.Add(Witness.Id);
            const bool bInCharge = Witness.bOfficer && Witness.Faction == Verdict.Faction && Report.LandsAt > Time;
            if (bInCharge && FMythicTestimony::Weigh(*Living, Witness.Id, Verdict).IsWilling()) Report.LandsAt = Time;
        }
        if (Report.Witnesses.IsEmpty()) {
            Resolve(Verdict, EMythicReportOutcome::Unseen);
            continue;
        }
        Resolve(Verdict, EMythicReportOutcome::OnItsWay, Report.Witnesses.Num());
        if (Report.LandsAt <= Time) Convict(Report);
        else Record->State.Reports.Add(MoveTemp(Report));
    }
}

void UMythicJusticeSubsystem::Hear(const FMythicEntityId& Listener, const FMythicBelief& Fact) {
    if (!Record || Record->State.Reports.IsEmpty() || !Fact.Culprit.IsValid()) return;
    const auto Office = FindOffice(Listener);
    if (!Office.IsValid()) return;
    for (auto& Report : Record->State.Reports) {
        const auto& Verdict = Report.Verdict;
        const bool bOurs = Verdict.Faction == Office && Report.LandsAt > 0. && Verdict.IsAbout(Fact);
        if (bOurs && FMythicTestimony::Weigh(*Living, Listener, Verdict).IsWilling()) Report.LandsAt = 0.;
    }
}

bool UMythicJusticeSubsystem::HasOpenCases() const {
    return Record && !Record->GetReports().IsEmpty();
}

void UMythicJusticeSubsystem::VisitCases(const FMythicEntityId& Who, TFunctionRef<void(const FMythicVerdict&)> Visit) const {
    if (!HasOpenCases()) return;
    const auto& Minds = *Living->GetMinds();
    for (const auto& Report : Record->GetReports()) {
        if (Report.Witnesses.Contains(Who) || Minds.FindFact(Who, Report.Verdict)) Visit(Report.Verdict);
    }
}

void UMythicJusticeSubsystem::VisitWitnesses(const FMythicEntityId& Culprit, TFunctionRef<void(const FMythicEntityId&)> Visit) const {
    if (!HasOpenCases()) return;
    for (const auto& Report : Record->GetReports()) {
        if (Report.Verdict.Culprit != Culprit) continue;
        for (const auto& Witness : Report.Witnesses) Visit(Witness);
    }
}

void UMythicJusticeSubsystem::Depart(const FMythicEntityId& Who) {
    if (!HasOpenCases()) return;
    for (auto& Report : Record->State.Reports) {
        if (Report.Witnesses.RemoveSingleSwap(Who) == 0) continue;
        Report.bWordSent |= FMythicTestimony::Weigh(*Living, Who, Report.Verdict).IsWilling();
    }
}

void UMythicJusticeSubsystem::Step() {
    if (!Record || !Living->IsSystemActive()) return;
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicJustice_Step);
    const double Time = Now();
    LandReports(Time);
    AnswerLooks(Time);
    const float RoundSeconds = UMythicRelationsAndLawSettings::Get().Law.SeekSeconds;
    // A loaded world can be younger than the round.
    if (Suspects.IsEmpty() && (Time >= RoundBegan + RoundSeconds || Time < RoundBegan)) {
        ListSuspects();
        RoundBegan = Time;
        RoundSize = Suspects.Num();
    }
    const double Share = FMath::Clamp((Time - SteppedAt) / RoundSeconds, 0., 1.);
    SteppedAt = Time;
    for (int32 Turns = FMath::Max(1, FMath::CeilToInt32(RoundSize * Share)); Turns > 0 && !Suspects.IsEmpty(); --Turns) {
        const auto Id = Suspects.Pop(EAllowShrinking::No);
        auto* Rows = Record->State.People.Find(Id);
        if (!Rows) continue;
        for (auto& Row : *Rows) {
            if (Row.IsSuspect()) SeekSuspect(Id, Row, Time);
        }
    }
}

void UMythicJusticeSubsystem::ListSuspects() {
    const UMythicFactionDatabase::FReadScope Factions(*Living->GetFactionDatabase());
    for (auto Person = Record->State.People.CreateIterator(); Person; ++Person) {
        auto& Rows = Person.Value();
        const int32 Fallen = Rows.RemoveAll([&Factions](const auto& Row) {
            const auto* Faction = Factions.Find(Row.Faction);
            return !Faction || !Faction->bAlive;
        });
        if (Fallen) Record->Publish(Person.Key());
        if (Rows.ContainsByPredicate([](const auto& Row) { return Row.IsSuspect(); })) Suspects.Add(Person.Key());
        if (Rows.IsEmpty()) Person.RemoveCurrent();
    }
}

void UMythicJusticeSubsystem::LandReports(double Time) {
    auto& Reports = Record->State.Reports;
    const auto* People = Living->GetPersistentNPCRegistry();
    const auto& Lives = GetWorld()->GetSubsystem<UMythicActionEventSubsystem>()->GetCombatLifeStates();
    TArray<FMythicCrimeReport> Landed;
    for (int32 I = Reports.Num() - 1; I >= 0; --I) {
        auto& Report = Reports[I];
        Report.Witnesses.RemoveAll([&](const FMythicEntityId& Witness) {
            const auto* Life = Lives.FindEntry(Witness);
            return (Life && !Life->State.IsAlive()) || People->IsPermaDead(Witness);
        });
        const bool bHeard = Report.LandsAt <= 0.;
        const bool bAwaited = Report.bWordSent || !Report.Witnesses.IsEmpty();
        if (!bHeard && bAwaited && Report.LandsAt > Time) continue;
        const bool bTold = bHeard || Report.bWordSent || Report.Witnesses.ContainsByPredicate([&](const FMythicEntityId& Witness) {
            return FMythicTestimony::Weigh(*Living, Witness, Report.Verdict).IsWilling();
        });
        if (bTold) Landed.Add(MoveTemp(Report));
        else Resolve(Report.Verdict, EMythicReportOutcome::Silenced);
        Reports.RemoveAtSwap(I);
    }
    for (const auto& Report : Landed) Convict(Report);
}

void UMythicJusticeSubsystem::Convict(const FMythicCrimeReport& Report) {
    const auto& Policy = UMythicRelationsAndLawSettings::Get();
    auto Verdict = Report.Verdict;
    const auto* Crime = Policy.FindCrime(Verdict.Crime);
    if (!Crime) return;
    const auto* Known = Record->Find(Verdict.Culprit, Verdict.Faction);
    const auto* Before = Known ? Known->Deeds.FindByPredicate([&Verdict](const auto& Deed) {
        return Deed.Incident == Verdict.Incident && Deed.Crime.IsValid();
    }) : nullptr;
    // What friends and enemies of the faction feel about it.
    float Felt = -Crime->StandingLoss * Crime->Spill;
    // An incident that got worse only costs the difference.
    if (const auto* Charged = Before ? Policy.FindCrime(Before->Crime) : nullptr) {
        Felt = FMath::Min(0.f, Felt + Charged->StandingLoss * Charged->Spill);
        Verdict.Standing = FMath::Min(0.f, Verdict.Standing + Charged->StandingLoss);
        Verdict.Price = FMath::Max(0, Verdict.Price - Charged->Price);
        if (Verdict.Standing >= 0.f && Verdict.Price == 0) {
            Resolve(Verdict, EMythicReportOutcome::AlreadyCharged);
            return;
        }
    }
    const auto* Rumor = Known ? Known->Deeds.FindByPredicate([&Verdict](const auto& Deed) {
        return Deed.Incident == Verdict.Incident && !Deed.Crime.IsValid();
    }) : nullptr;
    if (Rumor) Verdict.Standing = FMath::Min(0.f, Verdict.Standing - Rumor->Standing);
    const bool bNew = !Before;
    Pass(Verdict);
    Resolve(Verdict, EMythicReportOutcome::Convicted);
    // What others make of it can add rows, so it comes before the reference.
    if (Verdict.bWronged && Felt != 0.f) Spill(Verdict, Felt);
    auto& Row = Record->Edit(Verdict.Culprit, Verdict.Faction);
    if (bNew) NoteOffence(Row);
    Row.Suspicion.bOpen = true;

    const auto Culprit = FMythicParticipant::Find(*GetWorld(), Verdict.Culprit);
    FMythicWorldEvent News;
    News.IncidentId = Verdict.Incident;
    News.EventTag = Crime->News;
    News.Cell = Verdict.Cell;
    News.PrimaryFaction = Verdict.Faction;
    News.SecondaryFaction = Culprit ? Culprit->GetFaction() : FMythicFactionId();
    News.PerpEntityId = Verdict.Culprit;
    News.VictimEntityId = Verdict.Subject;
    News.Significance = 1.f;
    News.CategoryFlags = EMythicEventCategory::Crime;
    if (News.EventTag.IsValid()) Living->SubmitWorldEvent(News, nullptr, &Report.Claim);

    if (Culprit) {
        const auto Name = NameFaction(Verdict.Faction);
        Culprit->Tell(FText::Format(LOCTEXT("Known", "{0} known to {1}"), Crime->Name, Name), EMythicNews::Trouble,
            Row.Bounty > 0 ? FText::Format(LOCTEXT("Owed", "You owe {0} {0}|plural(one=coin,other=coins)."), Row.Bounty) : FText());
    }
    // Striking at an officer who asked for something is an answer too.
    const bool bResists = Crime->bViolent && Row.Suspicion.Rung != INDEX_NONE && FindOffice(Verdict.Subject) == Verdict.Faction;
    if (bResists) StartHunt(Verdict.Culprit, Row, true);
}

void UMythicJusticeSubsystem::NoteOffence(FMythicReputationRow& Row) const {
    auto& Suspicion = Row.Suspicion;
    const double Time = Now();
    if (Time - Suspicion.LastOffence > UMythicRelationsAndLawSettings::Get().Law.OffenceSeconds) Suspicion.Offences = 0;
    ++Suspicion.Offences;
    Suspicion.LastOffence = Time;
    Suspicion.ParoleUntil = 0.;
}

void UMythicJusticeSubsystem::Spill(const FMythicVerdict& Verdict, float Standing) {
    const auto& Policy = UMythicRelationsAndLawSettings::Get();
    const auto& Factions = *Living->GetFactionDatabase();
    TArray<FMythicFactionId, TInlineAllocator<16>> Others;
    Factions.ForEachAliveFaction([&](FMythicFactionId Id, const FMythicFactionData&) {
        if (Id != Verdict.Faction) Others.Add(Id);
    });
    for (const auto Id : Others) {
        const auto* Row = Record->Find(Verdict.Culprit, Id);
        // A faction that judged the incident itself has made up its mind.
        if (Row && Row->Deeds.ContainsByPredicate([&Verdict](const auto& Deed) { return Deed.Incident == Verdict.Incident && Deed.Crime.IsValid(); })) continue;
        const float Share = Policy.StandingSpill.ShareFor(Factions.GetRelationship(Verdict.Faction, Id));
        if (Share == 0.f) continue;
        auto Rumor = Verdict;
        Rumor.Faction = Id;
        Rumor.Crime = {};
        Rumor.Price = 0;
        Rumor.Standing = Standing * Share;
        Pass(Rumor);
    }
}

void UMythicJusticeSubsystem::Credit(const FMythicEntityId& Who, FMythicFactionId Faction, FGameplayTag Act, float Standing) {
    if (!Record || !Who.IsValid() || !Faction.IsValid() || Standing == 0.f) return;
    FMythicVerdict Verdict;
    Verdict.Incident = FGuid::NewGuid();
    Verdict.Culprit = Who;
    Verdict.Faction = Faction;
    Verdict.Act = Act;
    Verdict.Standing = Standing;
    Verdict.Time = Now();
    Pass(Verdict);
}

void UMythicJusticeSubsystem::Pass(const FMythicVerdict& Verdict) {
    auto& Row = Record->Apply(Verdict);
    const float CoinsPerPoint = UMythicRelationsAndLawSettings::Get().Law.CoinsPerPoint;
    if (Verdict.Standing > 0.f && Row.Bounty > 0) Clear(Verdict.Culprit, Row, FMath::RoundToInt32(Verdict.Standing * CoinsPerPoint));
    Record->Publish(Verdict.Culprit);
}

void UMythicJusticeSubsystem::Clear(const FMythicEntityId& Id, FMythicReputationRow& Row, int32 Coins) {
    Row.Bounty = FMath::Max(0, Row.Bounty - Coins);
    if (Row.Bounty > 0) return;
    StandDown(Id, Row.Faction);
    Row.bWanted = false;
    Row.Suspicion.Close();
}

void UMythicJusticeSubsystem::StartHunt(const FMythicEntityId& Id, FMythicReputationRow& Row, bool bResisted) {
    if (Row.bWanted) return;
    const auto& Policy = UMythicRelationsAndLawSettings::Get();
    if (const auto* Crime = bResisted ? Policy.FindCrime(Policy.Law.ResistCrime) : nullptr) {
        FMythicVerdict Verdict;
        Verdict.Incident = FGuid::NewGuid();
        Verdict.Culprit = Id;
        Verdict.Faction = Row.Faction;
        Verdict.Crime = Crime->Crime;
        Verdict.Standing = -Crime->StandingLoss;
        Verdict.Price = Crime->Price;
        Verdict.Time = Now();
        Record->Apply(Verdict);
    }
    Row.bWanted = true;
    Row.Suspicion.Close();
    Row.Suspicion.SeenAt = Now();
    Record->Publish(Id);
    if (const auto Culprit = FMythicParticipant::Find(*GetWorld(), Id)) {
        Culprit->Tell(FText::Format(LOCTEXT("Wanted", "Wanted by {0}"), NameFaction(Row.Faction)), EMythicNews::Report,
            FText::Format(LOCTEXT("Bounty", "There is a bounty of {0} {0}|plural(one=coin,other=coins) on you."), Row.Bounty));
    }
}

void UMythicJusticeSubsystem::StandDown(const FMythicEntityId& Id, FMythicFactionId Faction) const {
    const auto Place = FMythicEyes::FindFace(*GetWorld(), Id);
    if (!Place) return;
    VisitOfficers(Faction, *Place, Living->GetRoleCatalog().GuardSearchRadius, [&Id](const FMassEntityView& Npc, const FMythicEntityId&) {
        if (auto* Fight = Npc.GetFragmentDataPtr<FMythicNpcFightFragment>()) Fight->Forgive(Id);
        return true;
    });
}

int32 UMythicJusticeSubsystem::FindDue(const FMythicReputationRow& Row, double Time) const {
    const auto& Ladder = UMythicRelationsAndLawSettings::Get().Sanctions;
    const auto& Suspicion = Row.Suspicion;
    if (Row.bWanted || Time < Suspicion.ParoleUntil || Ladder.IsEmpty()) return INDEX_NONE;
    int32 Start = INDEX_NONE;
    for (int32 I = 0; I < Ladder.Num(); ++I) {
        if (Row.Bounty >= Ladder[I].FromBounty && Suspicion.Offences >= Ladder[I].FromOffences) Start = I;
    }
    // Somebody who got away is dealt with again when an officer recognises them.
    if (Suspicion.bOpen || (Suspicion.Rung == INDEX_NONE && Row.Bounty > 0)) {
        return FMath::Clamp(FMath::Max(Start, Suspicion.Rung), 0, Ladder.Num() - 1);
    }
    if (Row.Bounty > 0 && Time >= Suspicion.AnswerBy) return FMath::Min(Suspicion.Rung + 1, Ladder.Num() - 1);
    return INDEX_NONE;
}

void UMythicJusticeSubsystem::SeekSuspect(const FMythicEntityId& Id, FMythicReputationRow& Row, double Time) {
    const auto& Policy = UMythicRelationsAndLawSettings::Get();
    auto& Suspicion = Row.Suspicion;
    const int32 Due = FindDue(Row, Time);
    auto& World = *GetWorld();
    const auto Face = Row.bWanted || Due != INDEX_NONE ? FMythicEyes::FindFace(World, Id) : TOptional<FVector>();
    const auto* Life = World.GetSubsystem<UMythicActionEventSubsystem>()->GetCombatLifeStates().FindEntry(Id);
    const bool bStands = !Life || Life->State.IsAlive();
    // Nobody can answer the law while they lie on the ground.
    if (!bStands && Policy.Sanctions.IsValidIndex(Suspicion.Rung)) Suspicion.AnswerBy = Time + Policy.Sanctions[Suspicion.Rung].Seconds;
    const bool bAsked = Looks.ContainsByPredicate([&](const FLook& Look) { return Look.Suspect == Id && Look.Faction == Row.Faction; });
    if (Face && bStands && !bAsked) {
        FCollisionQueryParams Query(SCENE_QUERY_STAT(MythicOfficerSight), false, MythicCurrency::ResolveActorForEntity(&World, Id));
        Query.AddIgnoredActor(UMythicCombatContactProxySubsystem::FindProxyActor(World));
        const auto Air = FMythicAir::Read(World);
        const auto Suspect = FMythicEyes::FindPresence(World, Id, Air);
        FLook Look{Id, Row.Faction};
        VisitOfficers(Row.Faction, *Face, Living->GetRoleCatalog().GuardSearchRadius, [&](const FMassEntityView& Npc, const FMythicEntityId& Officer) {
            const auto Eyes = Officer == Id ? TOptional<FMythicViewpoint>() : FMythicEyes::Of(*Living, Npc, Officer, Time, Air);
            if (Eyes && FMythicSightCheck::Make(*Eyes, *Face, Suspect, Air).Judge() == EMythicSight::Seen) {
                Look.Officers.Add(Officer);
                Look.Lines.Add(World, Eyes->Eye, *Face, Query);
            }
            return true;
        });
        if (!Look.Officers.IsEmpty()) Looks.Add(MoveTemp(Look));
    }
    if (Row.bWanted) {
        if (Time - Suspicion.SeenAt <= Policy.Law.WantedSeconds) return;
        Row.bWanted = false;
        Suspicion.Close();
        Record->Publish(Id);
    } else if (Row.Bounty == 0 && !Suspicion.bOpen && Time >= Suspicion.AnswerBy) {
        Suspicion.Close();
    }
}

void UMythicJusticeSubsystem::AnswerLooks(double Time) {
    const auto& Policy = UMythicRelationsAndLawSettings::Get();
    int32 Answered = 0;
    for (; Answered < Looks.Num() && Looks[Answered].Lines.AreReady(); ++Answered) {
        const auto& Look = Looks[Answered];
        auto* Rows = Record->State.People.Find(Look.Suspect);
        auto* Row = Rows ? Rows->FindByPredicate([&Look](const auto& Other) { return Other.Faction == Look.Faction; }) : nullptr;
        const int32 Due = Row ? FindDue(*Row, Time) : INDEX_NONE;
        if (!Row || (!Row->bWanted && Due == INDEX_NONE)) continue;
        const bool bHunted = Row->bWanted || Policy.Sanctions[Due].Answer == EMythicSanction::Hunt;
        for (int32 I = 0; I < Look.Officers.Num(); ++I) {
            const auto Npc = MythicCurrency::ResolveNpc(*GetWorld(), Look.Officers[I]);
            if (!Look.Lines.IsClear(I) || !Npc.IsSet()) continue;
            if (!bHunted) {
                // One officer is enough for a word. The errand itself finds the way and the moment.
                if (auto* Agent = Npc.GetFragmentDataPtr<FMythicNpcAgentFragment>()) Agent->bReplan = true;
                break;
            }
            const bool bIgnoredArrest = Policy.Sanctions.IsValidIndex(Row->Suspicion.Rung)
                && Policy.Sanctions[Row->Suspicion.Rung].Answer == EMythicSanction::Arrest;
            StartHunt(Look.Suspect, *Row, bIgnoredArrest);
            Row->Suspicion.SeenAt = Time;
            if (auto* Fight = Npc.GetFragmentDataPtr<FMythicNpcFightFragment>()) Fight->Order(Look.Suspect, Time);
        }
    }
    Looks.RemoveAt(0, Answered);
}

FMythicFactionId UMythicJusticeSubsystem::FindOffice(const FMythicEntityId& Id) const {
    const auto& World = *GetWorld();
    if (Id.GetDomain() == EMythicEntityDomain::PlayerCharacter) {
        const auto* Law = World.GetSubsystem<UMythicFactionLawSubsystem>();
        return Law ? Law->FindService(Id) : FMythicFactionId();
    }
    const auto Row = MythicCurrency::ResolveNpc(World, Id);
    if (!Living || !Living->CanRespond(Row, Id, Now())) return {};
    const auto& Identity = Row.GetFragmentData<FMythicIdentityFragment>();
    const auto* Role = Living->GetRoleCatalog().Find(Identity.GetRoleTag());
    return Role && Role->IsMilitary() ? Identity.GetFaction() : FMythicFactionId();
}

void UMythicJusticeSubsystem::VisitOfficers(FMythicFactionId Faction, const FVector& Place, float Range,
    TFunctionRef<bool(const FMassEntityView&, const FMythicEntityId&)> Visit) const {
    const auto& World = *GetWorld();
    auto* Mass = World.GetSubsystem<UMassEntitySubsystem>();
    if (!Mass || Range <= 0.f) return;
    FMythicCombatQueryFilter Filter;
    Filter.bIncludeActors = false;
    Filter.bExcludeDowned = true;
    TArray<FMythicCombatQueryHit> Nearby;
    FMythicCombatQueryResolver::QuerySphere(World, Place, Range, Filter, Nearby);
    Nearby.Sort([](const auto& First, const auto& Second) { return First.Distance < Second.Distance; });
    const auto& Roles = Living->GetRoleCatalog();
    const double Time = Now();
    for (const auto& Hit : Nearby) {
        const auto Npc = FMassEntityView::TryMakeView(Mass->GetEntityManager(), Hit.MassEntity);
        const auto* Identity = Npc.IsSet() ? Npc.GetFragmentDataPtr<FMythicIdentityFragment>() : nullptr;
        if (!Identity || Identity->GetFaction() != Faction) continue;
        const auto* Role = Roles.Find(Identity->GetRoleTag());
        if (!Role || !Role->IsMilitary() || !Living->CanRespond(Npc, Hit.EntityId, Time)) continue;
        if (!Visit(Npc, Hit.EntityId)) return;
    }
}

FMythicEntityId UMythicJusticeSubsystem::FindDebtor(const FMythicEntityId& User, FMythicFactionId Office) const {
    const auto Owes = [&](const FMythicEntityId& Id) {
        const auto* Row = Record->Find(Id, Office);
        return Row && Row->Bounty > 0;
    };
    if (Owes(User)) return User;
    FMythicEntityId Partner;
    GetWorld()->GetSubsystem<UMythicPartySubsystem>()->VisitPartners(User, [&](const FMythicEntityId& Id) {
        if (Owes(Id)) Partner = Id;
        return !Partner.IsValid();
    });
    return Partner;
}

void UMythicJusticeSubsystem::GatherActions(const FMythicParticipant& User, const FMythicEntityId& Subject,
    TArray<FMythicWorldActionOffer>& Offers) const {
    if (!Record || User.GetId() == Subject) return;
    if (const auto Office = FindOffice(User.GetId()); Office.IsValid()) {
        const auto* Row = Record->Find(Subject, Office);
        const int32 Due = Row ? FindDue(*Row, Now()) : INDEX_NONE;
        if (Rungs.IsValidIndex(Due) && Rungs[Due]) {
            auto Duty = FMythicActionEffect::ChangesNothing();
            Duty.bUpholds = true;
            Duty.Waits = UMythicRelationsAndLawSettings::Get().Sanctions[Due].Seconds;
            Offers.Emplace(*Rungs[Due], Duty, Due);
        }
    }
    if (const auto Office = FindOffice(Subject); Office.IsValid()) OfferSettlement(User, Subject, Office, Offers);
}

void UMythicJusticeSubsystem::OfferSettlement(const FMythicParticipant& User, const FMythicEntityId& Officer, FMythicFactionId Office,
    TArray<FMythicWorldActionOffer>& Offers) const {
    const auto Debtor = FindDebtor(User.GetId(), Office);
    if (!Debtor.IsValid()) return;
    const auto& Policy = UMythicRelationsAndLawSettings::Get();
    const auto& Row = *Record->Find(Debtor, Office);
    const auto IsCoin = [](const FMythicCarriedStack& Stack) { return Stack.Definition == &GetCoin(); };
    const uint32 Revision = Row.Bounty;
    const bool bOwn = Debtor == User.GetId();
    if (Pay) {
        auto Effect = bOwn ? FMythicActionEffect::ChangesNothing() : FMythicActionEffect::HelpsEntity(Debtor);
        Effect.Settles = bOwn ? Row.Bounty : 0;
        Offers.Emplace_GetRef(*Pay, Effect.For(Row.Bounty), Revision).Require(User, IsCoin, Row.Bounty, CONTEXT_ACTION_REASON_NO_ITEM);
    }
    if (!bOwn) return;
    const bool bNpcOfficer = Officer.GetDomain() == EMythicEntityDomain::LivingWorld;
    if (Bribe && bNpcOfficer) {
        const int32 Cost = FMath::CeilToInt32(Row.Bounty * Policy.Law.BribeShare);
        auto Effect = SettlesDebt(Row.Bounty, Cost);
        Effect.Against({Office});
        Offers.Emplace_GetRef(*Bribe, Effect, Revision).Require(User, IsCoin, Cost, CONTEXT_ACTION_REASON_NO_ITEM);
    }
    if (GiveUp && Now() >= Row.Suspicion.ParoleUntil) Offers.Emplace(*GiveUp, SettlesDebt(Row.Bounty, FMath::Min(Row.Bounty, CountCoins(User))), Revision);
    if (AskPardon && Policy.GetWord(Row.Standing).Pardons >= Row.Bounty) Offers.Emplace(*AskPardon, SettlesDebt(Row.Bounty, 0), Revision);
}

bool UMythicJusticeSubsystem::Perform(FMythicParticipant& User, const FMythicEntityId& Subject, const FMythicWorldActionOffer& Offer,
    FGameplayTag& Failure) {
    const bool bSanction = Rungs.Contains(Offer.Definition);
    const bool bDone = bSanction ? Sanction(User, Subject, FindOffice(User.GetId())) : Settle(User, Subject, FindOffice(Subject), *Offer.Definition);
    if (!bDone) Failure = CONTEXT_ACTION_REASON_UNAVAILABLE;
    return bDone;
}

bool UMythicJusticeSubsystem::Sanction(FMythicParticipant& Officer, const FMythicEntityId& Suspect, FMythicFactionId Office) {
    const double Time = Now();
    auto& Row = Record->Edit(Suspect, Office);
    const int32 Due = FindDue(Row, Time);
    if (Due == INDEX_NONE) return false;
    const auto& Policy = UMythicRelationsAndLawSettings::Get();
    const auto& Rung = Policy.Sanctions[Due];
    Row.Suspicion.Rung = Due;
    Row.Suspicion.bOpen = false;
    Row.Suspicion.AnswerBy = Time + Rung.Seconds;
    UMythicPeople::Submit(Officer, Suspect, Rung.Act);
    if (const auto Body = FMythicParticipant::Find(*GetWorld(), Suspect)) {
        Body->Tell(Word(Rung, Row), EMythicNews::Speech, NameFaction(Office));
    }
    const auto Npc = MythicCurrency::ResolveNpc(*GetWorld(), Suspect);
    auto* Agent = Npc.IsSet() ? Npc.GetFragmentDataPtr<FMythicNpcAgentFragment>() : nullptr;
    if (Agent) Agent->bReplan = true;
    return true;
}

FText UMythicJusticeSubsystem::Word(const FMythicSanctionRung& Rung, const FMythicReputationRow& Row) {
    const auto* Latest = Row.Deeds.FindByPredicate([](const auto& Deed) { return Deed.Crime.IsValid(); });
    const auto* Crime = Latest ? UMythicRelationsAndLawSettings::Get().FindCrime(Latest->Crime) : nullptr;
    FFormatNamedArguments Words;
    Words.Add(TEXT("Crime"), Crime ? Crime->Name : FText());
    Words.Add(TEXT("Coins"), Row.Bounty);
    return FText::Format(Rung.Line, Words);
}

FText UMythicJusticeSubsystem::FindDemand(const FMythicEntityId& Suspect, const FMythicEntityId& Officer) const {
    const auto Office = Record ? FindOffice(Officer) : FMythicFactionId();
    const auto* Row = Office.IsValid() ? Record->Find(Suspect, Office) : nullptr;
    if (!Row || Row->Bounty <= 0) return {};
    const auto& Ladder = UMythicRelationsAndLawSettings::Get().Sanctions;
    if (Ladder.IsValidIndex(Row->Suspicion.Rung)) return Word(Ladder[Row->Suspicion.Rung], *Row);
    const auto* Fine = FindRung(EMythicSanction::Fine);
    return Fine ? Word(*Fine, *Row) : FText();
}

FText UMythicJusticeSubsystem::Surrender(FMythicParticipant& Suspect, FMythicReputationRow& Row) {
    const auto Side = Living->GetFactionDatabase()->FindTag(Row.Faction);
    const auto IsStolen = [Side](const FMythicCarriedStack& Stack) { return Stack.StolenFrom == Side; };
    const bool bOutsider = MythicStores::IsOutsider(*Living, Row.Faction, Suspect.GetId());
    const FMythicWorldCause Cause{Suspect.GetId(), TAG_LIVINGWORLD_ACTION_LAW_GIVE_UP, Row.Faction, Suspect.GetLocation()};
    // Goods of a faction without a tag carry no mark, and neither do honest ones.
    while (Side.IsValid()) {
        const auto Stack = Suspect.FindCarried(IsStolen);
        if (!Stack || !Suspect.Consume(*Stack, Stack->Quantity)) break;
        if (bOutsider) MythicStores::MoveGoods(*Living, Row.Faction, *Stack->Definition, Stack->Quantity, Cause);
    }
    const int32 Coins = FMath::Min(Row.Bounty, CountCoins(Suspect));
    const bool bPaid = Coins > 0 && Suspect.Pay(GetCoin(), Coins);
    if (bPaid && bOutsider) MythicStores::MoveCoins(*Living, Row.Faction, Coins, Cause);
    Clear(Suspect.GetId(), Row, bPaid ? Coins : 0);
    if (Row.Bounty == 0) return FText::Format(LOCTEXT("PaidTo", "{0} has nothing more to ask."), NameFaction(Row.Faction));
    StandDown(Suspect.GetId(), Row.Faction);
    Row.bWanted = false;
    Row.Suspicion.Close();
    Row.Suspicion.ParoleUntil = Now() + UMythicRelationsAndLawSettings::Get().Law.ParoleSeconds;
    return FText::Format(LOCTEXT("StillOwed", "{0} still wants {1} {1}|plural(one=coin,other=coins), and gives you time to earn them."),
        NameFaction(Row.Faction), Row.Bounty);
}

void UMythicJusticeSubsystem::TakeIn(const FMythicEntityId& Suspect, const FMythicEntityId& Officer) {
    const auto Office = Record ? FindOffice(Officer) : FMythicFactionId();
    const auto* Known = Office.IsValid() ? Record->Find(Suspect, Office) : nullptr;
    if (!Known || Known->Bounty <= 0 || Now() < Known->Suspicion.ParoleUntil) return;
    const auto Body = FMythicParticipant::Find(*GetWorld(), Suspect);
    if (!Body) return;
    const auto Rest = Surrender(*Body, Record->Edit(Suspect, Office));
    const auto* Arrest = FindRung(EMythicSanction::Arrest);
    const auto Captor = Arrest ? FMythicParticipant::Find(*GetWorld(), Officer) : nullptr;
    if (Captor) UMythicPeople::Submit(*Captor, Suspect, Arrest->Act);
    Body->Tell(LOCTEXT("Arrested", "You were arrested"), EMythicNews::Report, Rest);
    Record->Publish(Suspect);
}

bool UMythicJusticeSubsystem::Settle(FMythicParticipant& User, const FMythicEntityId& Officer, FMythicFactionId Office,
    const UMythicContextActionDefinition& Deed) {
    const auto Debtor = FindDebtor(User.GetId(), Office);
    if (!Debtor.IsValid()) return false;
    const auto& Law = UMythicRelationsAndLawSettings::Get().Law;
    auto& Row = Record->Edit(Debtor, Office);
    const auto& Coin = GetCoin();
    const auto Name = NameFaction(Office);
    if (&Deed == Pay) {
        if (!User.Pay(Coin, Row.Bounty)) return false;
        if (MythicStores::IsOutsider(*Living, Office, User.GetId())) {
            MythicStores::MoveCoins(*Living, Office, Row.Bounty, {User.GetId(), TAG_LIVINGWORLD_ACTION_LAW_PAY, Office, User.GetLocation()});
        }
        Clear(Debtor, Row, Row.Bounty);
        UMythicPeople::Submit(User, Officer, TAG_LIVINGWORLD_ACTION_LAW_PAY);
        User.Tell(LOCTEXT("Paid", "Bounty paid"), EMythicNews::Progress, FText::Format(LOCTEXT("PaidTo", "{0} has nothing more to ask."), Name));
    } else if (&Deed == Bribe) {
        const auto Npc = MythicCurrency::ResolveNpc(*GetWorld(), Officer);
        if (!Npc.IsSet()) return false;
        const auto* Own = Npc.GetFragmentDataPtr<FMythicPersonalityFragment>();
        const auto Mind = Own ? *Own : FMythicNPCGenerator::FindPersonality(*Living, Npc.GetFragmentData<FMythicIdentityFragment>());
        if (Mind.VentWeights[static_cast<int32>(EMythicVentChannel::Exploit)] < Law.BribeGreed) {
            UMythicPeople::Submit(User, Officer, TAG_LIVINGWORLD_ACTION_LAW_BRIBE);
            User.Tell(LOCTEXT("Refused", "The bribe was refused"), EMythicNews::Trouble);
            return true;
        }
        const int32 Cost = FMath::CeilToInt32(Row.Bounty * Law.BribeShare);
        if (!User.Pay(Coin, Cost)) return false;
        if (const auto Taker = FMythicParticipant::Find(*GetWorld(), Officer)) Taker->Earn(const_cast<UItemDefinition&>(Coin), Cost);
        Clear(Debtor, Row, Row.Bounty);
        User.Tell(LOCTEXT("Bribed", "The officer looks the other way"), EMythicNews::Progress);
    } else if (&Deed == GiveUp) {
        const auto Rest = Surrender(User, Row);
        UMythicPeople::Submit(User, Officer, TAG_LIVINGWORLD_ACTION_LAW_GIVE_UP);
        User.Tell(LOCTEXT("GaveUp", "You gave yourself up"), EMythicNews::Report, Rest);
    } else if (&Deed == AskPardon) {
        Clear(Debtor, Row, Row.Bounty);
        UMythicPeople::Submit(User, Officer, TAG_LIVINGWORLD_ACTION_LAW_ASK_PARDON);
        Credit(Debtor, Office, TAG_LIVINGWORLD_ACTION_LAW_ASK_PARDON, -Law.PardonCost);
        User.Tell(LOCTEXT("Pardoned", "Pardoned"), EMythicNews::Progress, FText::Format(LOCTEXT("PaidTo", "{0} has nothing more to ask."), Name));
    } else {
        return false;
    }
    Record->Publish(Debtor);
    // They have their answer.
    Living->GetWorldActions()->Release(Officer);
    return true;
}

FText UMythicJusticeSubsystem::NameFaction(FMythicFactionId Faction) const {
    FMythicFactionData Data;
    return Living->GetFactionDatabase()->GetFaction(Faction, Data) ? Data.DisplayName : FText();
}

TArray<FString> UMythicJusticeSubsystem::Describe(const FMythicEntityId& Who) const {
    TArray<FString> Lines = Record ? Record->Describe(Who) : TArray<FString>();
    for (int32 I = Reviews.Num() - 1; I >= 0; --I) {
        const auto& Review = Reviews[I];
        if (Review.Culprit != Who) continue;
        Lines.Add(FString::Printf(TEXT("%s in %d,%d: %s"), *Review.Decision.ActionTag.ToString(), Review.Decision.Cell.X, Review.Decision.Cell.Y,
            Review.Reports.IsEmpty() ? TEXT("nobody calls it a crime") : TEXT("judged")));
        for (const auto& Report : Review.Reports) {
            Lines.Add(FString::Printf(TEXT("  %s calls it %s: %s, %d witness(es)"), *NameFaction(Report.Verdict.Faction).ToString(),
                *Report.Verdict.Crime.ToString(), *StaticEnum<EMythicReportOutcome>()->GetNameStringByValue(static_cast<int64>(Report.Outcome)), Report.Witnesses));
        }
    }
    return Lines;
}

#undef LOCTEXT_NAMESPACE
