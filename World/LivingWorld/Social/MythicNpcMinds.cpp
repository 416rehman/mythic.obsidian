#include "World/LivingWorld/Social/MythicNpcMinds.h"

#include "Algo/AnyOf.h"
#include "Engine/World.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Settings/MythicDecisionSettings.h"
#include "Settings/MythicKnowledgeSettings.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "Settings/MythicWorldRecordSettings.h"
#include "World/LivingWorld/Crime/MythicJusticeSubsystem.h"
#include "World/LivingWorld/Crime/MythicTestimony.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Social/MythicPeople.h"
#include "World/LivingWorld/Social/MythicSavedPeople.h"
#include "World/LivingWorld/Social/SocialGraph.h"

namespace {
bool IsTellable(const FMythicKnownPlace& Place) {
    return Place.Retellings < UMythicKnowledgeSettings::Get().MaxBeliefPropagationHops;
}

bool HasNews(const FMythicMind& Mind, double Now) {
    return Algo::AnyOf(Mind.Beliefs, [Now](const auto& Fact) { return Fact.IsNews(Now); })
        || Algo::AnyOf(Mind.Places, [](const auto& Place) { return IsTellable(Place); });
}

/** Greetings and kind words are over once they are said. */
bool IsSmallTalk(const FMythicBelief& Fact) {
    const auto* Row = UMythicRelationsAndLawSettings::Get().FindApproach(Fact.EventTag);
    return Row && Row->FindHarm() <= 0.f;
}

/** From -1 for a grudge to 1 for a friendship, what such an act leaves with whoever it was done to and with those who care about them. */
float FindBond(FGameplayTag Act) {
    if (const auto* Row = UMythicRelationsAndLawSettings::Get().FindApproach(Act)) return Row->FindHarm() > 0.f ? -Row->Bonds : Row->Bonds;
    const float Mercy = UMythicWorldRecordSettings::Get().MoralVector(Act).AxisValues[static_cast<int32>(EMythicMoralAxis::Mercy)];
    return Mercy > 0.f ? Mercy : -1.f;
}

FString InWords(const FGameplayTag& Tag) {
    return FName::NameToDisplayString(Tag.GetTagLeafName().ToString(), false);
}

void VisitGoods(FArchive& Ar, FMythicOfferedGoods& Goods) {
    FName Name = Ar.IsSaving() && Goods.Definition ? Goods.Definition->GetFName() : FName();
    MythicArchive::VisitName(Ar, Name);
    Ar << Goods.Odds << Goods.Count;
    if (Ar.IsLoading() && !Ar.IsError()) Goods.Definition = UItemDefinition::FindLoaded(Name);
}
}

FMythicFeelings UMythicNpcMinds::ReadFeelings(const FMythicEntityId& Id, double Now) const {
    const auto* Mind = Minds.Find(Id);
    if (!Mind) return {};
    auto Feelings = Mind->Feelings;
    Feelings.Fade(Now - Mind->FeltAt);
    return Feelings;
}

void UMythicNpcMinds::Feel(const FMythicEntityId& Id, const FMythicFeelings& Added, double Now) {
    check(IsInGameThread());
    if (!Id.IsValid() || Added.IsZero()) return;
    auto& Mind = Minds.FindOrAdd(Id);
    Mind.Feelings.Fade(Now - Mind.FeltAt);
    Mind.FeltAt = Now;
    Mind.Feelings.Add(Added);
}

void UMythicNpcMinds::Relieve(const FMythicEntityId& Id, EMythicPressureChannel Feeling, float Kept, double Now) {
    check(IsInGameThread());
    auto* Mind = Minds.Find(Id);
    if (!Mind) return;
    Mind->Feelings.Fade(Now - Mind->FeltAt);
    Mind->FeltAt = Now;
    Mind->Feelings[Feeling] *= Kept;
}

float UMythicNpcMinds::FindLoss(const FMythicEntityId& Id, const FMythicEntityId& Dead, double Now) const {
    const auto& Graph = *Living->GetSocialGraph();
    const auto* Tie = Graph.FindEdge(Id, Dead);
    if (!Tie || !Living->GetPersistentNPCRegistry()->IsPermaDead(Dead)) return 0.f;
    return FMath::Clamp(UMythicRelationsAndLawSettings::Get().BondRegard(Graph, *Tie, Now), 0.f, 1.f);
}

bool UMythicNpcMinds::IsDear(const FMythicEntityId& Id, double Now) const {
    const auto& Graph = *Living->GetSocialGraph();
    bool bLiked = false;
    Graph.VisitIncoming(Id, [&](const FMythicEntityId&, const FMythicSocialEdge& Tie) {
        bLiked = bLiked || UMythicRelationsAndLawSettings::Get().BondRegard(Graph, Tie, Now) > 0.f;
    });
    return bLiked;
}

void UMythicNpcMinds::Learn(const FMythicEntityId& Id, FMythicBelief Fact, double Now) {
    check(IsInGameThread());
    if (!Id.IsValid() || !Fact.IsSet()) return;
    auto& Graph = *Living->GetSocialGraph();
    const auto* Tie = Graph.FindEdge(Id, Fact.Subject);
    const float Care = Fact.Subject == Id ? 1.f : Tie ? UMythicRelationsAndLawSettings::Get().BondRegard(Graph, *Tie, Now) : 0.f;
    Fact.bPersonal = Fact.Subject == Id || Tie;
    Fact.FormationTime = Now;
    if (Fact.HappenedAt <= 0.) Fact.HappenedAt = Now;

    auto& Mind = Minds.FindOrAdd(Id);
    auto* Known = Mind.Beliefs.FindByPredicate([&Fact](const auto& Old) { return Old.IsSame(Fact); });
    // The same words or deeds count again once the last ones are old news.
    const bool bAgain = Known && Fact.HappenedAt > Known->HappenedAt && !Known->IsNews(Now);
    const bool bNames = Known ? Known->Merge(Fact) : Fact.Culprit.IsValid();
    if (!Known) Mind.Beliefs.Add(Fact);
    AddTeller(Id, Mind);
    const float Bond = Fact.Culprit.IsValid() && (bNames || bAgain) ? Care * Fact.Confidence * FindBond(Fact.EventTag) : 0.f;
    if (Care > 0.f && Bond != 0.f) {
        Graph.AddOrStrengthenEdge(Id, Fact.Culprit, Bond > 0.f ? EMythicSocialRelation::Friend : EMythicSocialRelation::Rival, FMath::Abs(Bond), Now);
    }
    auto* Justice = Living->GetWorld()->GetSubsystem<UMythicJusticeSubsystem>();
    if (Justice) Justice->Hear(Id, Fact);
}

bool UMythicNpcMinds::Knows(const FMythicEntityId& Id, const FMythicBelief& Fact) const {
    if (!Fact.IsSet()) return true;
    const auto* Mind = Minds.Find(Id);
    const auto* Known = Mind ? Mind->Beliefs.FindByPredicate([&Fact](const auto& Old) { return Old.IsSame(Fact); }) : nullptr;
    return Known && (Known->Culprit.IsValid() || !Fact.Culprit.IsValid());
}

const FMythicBelief* UMythicNpcMinds::FindFact(const FMythicEntityId& Id, const FMythicVerdict& Case) const {
    const auto* Mind = Minds.Find(Id);
    return Mind ? Mind->Beliefs.FindByPredicate([&Case](const auto& Fact) { return Case.IsAbout(Fact); }) : nullptr;
}

void UMythicNpcMinds::Promise(const FMythicEntityId& Id, const FMythicVerdict& Case, int32 Coins) {
    check(IsInGameThread());
    auto* Mind = Minds.Find(Id);
    auto* Known = Mind ? Mind->Beliefs.FindByPredicate([&Case](const auto& Fact) { return Case.IsAbout(Fact); }) : nullptr;
    if (Known) Known->Paid += Coins;
}

void UMythicNpcMinds::RememberPlace(const FMythicEntityId& Id, const FMythicKnownPlace& Place) {
    check(IsInGameThread());
    auto& Mind = Minds.FindOrAdd(Id);
    auto* Known = Mind.Places.FindByPredicate([&Place](const auto& Old) { return Old.Subject == Place.Subject; });
    if (Known && Known->SeenAt >= Place.SeenAt) return;
    if (Known) *Known = Place;
    else Mind.Places.Add(Place);
    AddTeller(Id, Mind);
}

void UMythicNpcMinds::ForgetPlace(const FMythicEntityId& Id, const FMythicEntityId& Subject) {
    check(IsInGameThread());
    if (auto* Mind = Minds.Find(Id)) Mind->Places.RemoveAllSwap([&Subject](const auto& Place) { return Place.Subject == Subject; });
}

int32 UMythicNpcMinds::Tell(const FMythicEntityId& Teller, const FMythicEntityId& Listener, double Now) {
    const auto* Mind = Teller != Listener ? Minds.Find(Teller) : nullptr;
    if (!Mind) return 0;
    // Learning can move the rows of both, so everything is picked first.
    const auto* Other = Minds.Find(Listener);
    TArray<FMythicBelief> News;
    TArray<FMythicKnownPlace> Places;
    for (const auto& Fact : Mind->Beliefs) {
        if (!Fact.IsNews(Now) || IsSmallTalk(Fact) || Knows(Listener, Fact)) continue;
        const auto Wish = FMythicTestimony::Weigh(*Living, Teller, Fact);
        if (Wish && !Wish->IsWilling()) continue;
        auto& Told = News.Add_GetRef(Fact);
        Told.Paid = 0;
        Told.Confidence = Fact.Recall(Now) * (1.f - UMythicKnowledgeSettings::Get().BeliefPropagationDecay);
        ++Told.PropagationHops;
    }
    for (const auto& Place : Mind->Places) {
        const bool bKnown = Other && Other->Places.ContainsByPredicate([&Place](const auto& Old) {
            return Old.Subject == Place.Subject && Old.SeenAt >= Place.SeenAt;
        });
        if (IsTellable(Place) && !bKnown) ++Places.Add_GetRef(Place).Retellings;
    }
    for (const auto& Fact : News) Learn(Listener, Fact, Now);
    for (const auto& Place : Places) RememberPlace(Listener, Place);
    return News.Num() + Places.Num();
}

void UMythicNpcMinds::AddTeller(const FMythicEntityId& Id, FMythicMind& Mind) {
    if (Mind.bTells) return;
    Mind.bTells = true;
    Tellers.Add(Id);
}

void UMythicNpcMinds::SpreadNews(int32 Speakers, double Now) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicKnowledge_SpreadNews);
    check(IsInGameThread());
    auto& Graph = *Living->GetSocialGraph();
    Graph.PruneDue(Now, UMythicKnowledgeSettings::Get());
    Fade(Now);

    const auto& People = *Living->GetPersistentNPCRegistry();
    TArray<FMythicEntityId> Contacts;
    for (int32 Turns = FMath::Min(Tellers.Num(), Speakers); Turns > 0; --Turns) {
        const auto Id = Tellers.PopFrontValue();
        auto* Mind = Minds.Find(Id);
        if (!Mind) continue;
        Mind->bTells = false;
        if (!HasNews(*Mind, Now)) continue;
        // They go on until nothing they know is news any more, because the next person may not have heard it.
        AddTeller(Id, *Mind);
        const auto* Self = People.FindResident(Id);
        if (!Self) continue;

        // What a listener learns can change ties.
        Contacts.Reset();
        for (const auto& Tie : Graph.Outgoing(Id)) {
            const auto* Listener = Tie.Relation != EMythicSocialRelation::Rival ? People.FindResident(Tie.Target) : nullptr;
            if (Listener && Listener->LastCell == Self->LastCell && !People.IsPermaDead(Tie.Target)) Contacts.Add(Tie.Target);
        }
        for (const auto& Contact : Contacts) Tell(Id, Contact, Now);
    }
}

void UMythicNpcMinds::Fade(double Now) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicKnowledge_Fade);
    const auto& Rules = UMythicKnowledgeSettings::Get();
    if (NextFaded <= 0) NextFaded = Minds.GetMaxIndex();
    for (int32 Left = Rules.SocialPruneEntitiesPerTick; Left > 0 && NextFaded > 0; --Left) {
        const auto Slot = FSetElementId::FromInteger(--NextFaded);
        if (!Minds.IsValidId(Slot)) continue;
        auto& Mind = Minds.Get(Slot).Value;
        Mind.Beliefs.RemoveAllSwap([&](const auto& Fact) { return Fact.Recall(Now) < Rules.BeliefMemory.BeliefPruneThreshold; });
        Mind.Places.RemoveAllSwap([&](const auto& Place) { return Now - Place.SeenAt > Rules.PlaceMemorySeconds; });
        Mind.Feelings.Fade(Now - Mind.FeltAt);
        Mind.FeltAt = Now;
        if (Mind.IsEmpty()) Minds.Remove(Slot);
    }
}

void UMythicNpcMinds::Mourn(const FMythicEntityId& Victim, const FMythicBelief& Death, double Now) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicKnowledge_Mourn);
    check(IsInGameThread());
    auto& Graph = *Living->GetSocialGraph();
    const auto& Relations = UMythicRelationsAndLawSettings::Get();
    TArray<TPair<FMythicEntityId, float>> Mourners;
    Graph.VisitIncoming(Victim, [&](const FMythicEntityId& Id, const FMythicSocialEdge& Tie) {
        Mourners.Emplace(Id, Relations.BondRegard(Graph, Tie, Now));
    });
    for (const auto& [Id, Care] : Mourners) {
        Learn(Id, Death, Now);
        if (Care <= 0.f) continue;
        FMythicFeelings Loss;
        Loss[EMythicPressureChannel::Grief] = UMythicDecisionSettings::Get().Pressure.LossGrief * Care;
        Feel(Id, Loss, Now);
    }
    Graph.PartWith(Victim, Now);
    Remove(Victim);
}

FString UMythicNpcMinds::NamePerson(const FMythicEntityId& Id) const {
    if (Id.GetDomain() == EMythicEntityDomain::PlayerCharacter) return TEXT("a player");
    const auto& People = *Living->GetPersistentNPCRegistry();
    const auto* Record = People.FindIdentityRecord(Id);
    if (!Record) return TEXT("somebody long gone");
    const auto& Origin = Record->Origin;
    if (!Origin.Role.IsValid()) return TEXT("a ") + Origin.Kind.GetTagLeafName().ToString();
    return FString::Printf(TEXT("%s the %s%s"), *FMythicNPCGenerator::ResolveName(&People, Id, Record->NameSeed, Origin.Faction),
        *Origin.Role.GetTagLeafName().ToString(), Record->IsPermaDead() ? TEXT(" (dead)") : TEXT(""));
}

TArray<FString> UMythicNpcMinds::Describe(const FMythicEntityId& Id, double Now) const {
    const auto& Graph = *Living->GetSocialGraph();
    TArray<FString> Lines;
    for (const auto& Tie : Graph.Outgoing(Id)) {
        Lines.Add(FString::Printf(TEXT("%s: %s, strength %.2f"), *UEnum::GetDisplayValueAsText(Tie.Relation).ToString(),
            *NamePerson(Tie.Target), Graph.StrengthAt(Tie, Now)));
    }
    Lines.Append(Living->GetPeople()->Describe(Id, Now));
    const auto* Mind = Minds.Find(Id);
    if (!Mind) return Lines;
    const auto Feelings = ReadFeelings(Id, Now);
    for (int32 Index = 0; Index < PressureChannelCount; ++Index) {
        const auto Feeling = static_cast<EMythicPressureChannel>(Index);
        if (Feelings[Feeling] > 0.f) {
            Lines.Add(FString::Printf(TEXT("Feels %s %.2f"), *UEnum::GetDisplayValueAsText(Feeling).ToString(), Feelings[Feeling]));
        }
    }
    const auto Source = [](int32 Retellings) {
        return Retellings ? FString::Printf(TEXT("heard after %d retellings"), Retellings) : FString(TEXT("knows it first hand"));
    };
    for (const auto& Fact : Mind->Beliefs) {
        const auto Event = Fact.IsDeath() ? FString(TEXT("the death")) : InWords(Fact.EventTag);
        const auto Whom = Fact.Subject.IsValid() ? TEXT(" of ") + NamePerson(Fact.Subject) : FString();
        const auto Who = Fact.Culprit.IsValid() ? TEXT(", blames ") + NamePerson(Fact.Culprit)
            : FString(Fact.Subject.IsValid() ? TEXT(", does not know who did it") : TEXT(""));
        const auto Silence = Fact.Paid > 0 ? FString::Printf(TEXT(", took %d coins to keep quiet"), Fact.Paid) : FString();
        Lines.Add(FString::Printf(TEXT("Remembers %s%s in cell %d,%d, %.0f s ago, %.0f%% sure%s, %s%s"), *Event, *Whom, Fact.Cell.X, Fact.Cell.Y,
            Now - Fact.HappenedAt, 100.f * Fact.Recall(Now), *Who, *Source(Fact.PropagationHops), *Silence));
    }
    for (const auto& Place : Mind->Places) {
        TArray<FString> Goods;
        for (const auto& Row : Place.Effect.Goods) Goods.Add(FString::Printf(TEXT("%d %s"), Row.Count, *Row.Definition->GetName()));
        Lines.Add(FString::Printf(TEXT("Remembers %s at %.0f,%.0f,%.0f for %s, seen %.0f s ago, %s"), *FString::Join(Goods, TEXT(" and ")),
            Place.Spot.X, Place.Spot.Y, Place.Spot.Z, *InWords(Place.Action), Now - Place.SeenAt, *Source(Place.Retellings)));
    }
    return Lines;
}

void UMythicNpcMinds::Reset() {
    Minds.Reset();
    Tellers.Reset();
    NextFaded = 0;
}

bool UMythicNpcMinds::CaptureCheckpoint(FCheckpoint& Pending) const {
    Pending = Minds.Array();
    return true;
}

void UMythicNpcMinds::SerializeCheckpoint(FArchive& Ar, FCheckpoint& Pending) {
    int32 Version = SaveVersion;
    Ar << Version;
    if (Version != SaveVersion) {
        Ar.SetError();
        return;
    }
    FMythicSavedPeople People;
    if (Ar.IsSaving()) {
        for (const auto& [Id, Mind] : Pending) {
            People.Add(Id);
            for (const auto& Fact : Mind.Beliefs) {
                People.Add(Fact.Subject);
                People.Add(Fact.Culprit);
            }
            for (const auto& Place : Mind.Places) People.Add(Place.Subject);
        }
    }
    People.VisitAll(Ar);
    MythicArchive::VisitRows(Ar, Pending, 4 * sizeof(int32), [&](TPair<FMythicEntityId, FMythicMind>& Row) {
        auto& [Id, Mind] = Row;
        People.Visit(Ar, Id);
        MythicArchive::VisitRows(Ar, Mind.Beliefs, sizeof(double), [&](FMythicBelief& Fact) {
            MythicArchive::VisitTag(Ar, Fact.EventTag);
            People.Visit(Ar, Fact.Subject);
            People.Visit(Ar, Fact.Culprit);
            uint8 Personal = Fact.bPersonal;
            Ar << Fact.Cell.X << Fact.Cell.Y << Fact.InvolvedFaction.Index << Fact.Confidence << Fact.FormationTime << Fact.HappenedAt
                << Fact.PropagationHops << Fact.SourceEventId << Personal << Fact.Paid;
            Fact.bPersonal = Personal != 0;
            if (!FMath::IsFinite(Fact.Confidence) || !FMath::IsFinite(Fact.FormationTime) || !FMath::IsFinite(Fact.HappenedAt)) Ar.SetError();
        });
        MythicArchive::VisitRows(Ar, Mind.Places, sizeof(FVector), [&](FMythicKnownPlace& Place) {
            People.Visit(Ar, Place.Subject);
            MythicArchive::VisitTag(Ar, Place.Action);
            MythicArchive::VisitTag(Ar, Place.Choice.Way);
            MythicArchive::VisitName(Ar, Place.Choice.Goods);
            auto& Effect = Place.Effect;
            People.Visit(Ar, Effect.Wrongs.Person);
            Ar << Effect.Wrongs.Faction.Index << Place.Spot << Place.Reach << Place.SeenAt << Place.Retellings << Effect.Pays
                << Effect.Seconds << Effect.Rounds << Effect.bStored;
            MythicArchive::VisitRows(Ar, Effect.Goods, 3 * sizeof(int32), [&Ar](FMythicOfferedGoods& Goods) { VisitGoods(Ar, Goods); });
            if (Place.Spot.ContainsNaN() || !FMath::IsFinite(Place.SeenAt) || !FMath::IsFinite(Place.Reach)) Ar.SetError();
        });
        uint8 Felt = 0;
        for (int32 Index = 0; Index < PressureChannelCount; ++Index) Felt |= (Mind.Feelings.Values[Index] > 0.f) << Index;
        Ar << Felt;
        if (Felt) Ar << Mind.FeltAt;
        for (int32 Index = 0; Index < PressureChannelCount; ++Index) {
            if (Felt & (1 << Index)) Ar << Mind.Feelings.Values[Index];
            if (!FMath::IsFinite(Mind.Feelings.Values[Index])) Ar.SetError();
        }
        if (!Id.IsValid() || !FMath::IsFinite(Mind.FeltAt)) Ar.SetError();
    });
}

void UMythicNpcMinds::InstallCheckpoint(FCheckpoint&& Pending) {
    Reset();
    Minds.Reserve(Pending.Num());
    for (auto& [Id, Saved] : Pending) {
        auto& Mind = Minds.Add(Id, MoveTemp(Saved));
        Mind.bTells = false;
        for (auto& Place : Mind.Places) {
            // Goods that the game no longer has are not worth a walk.
            Place.Effect.Goods.RemoveAll([](const auto& Goods) { return !Goods.Definition; });
        }
        Mind.Places.RemoveAllSwap([](const auto& Place) { return Place.Effect.Goods.IsEmpty() || !Place.Action.IsValid(); });
        AddTeller(Id, Mind);
    }
}
