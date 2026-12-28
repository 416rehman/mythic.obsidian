#include "World/LivingWorld/Relations/MythicReputation.h"

#include "Player/MythicPlayerRegistrySubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Player/MythicReputationComponent.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "Utility/MythicArchive.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

float FMythicStandingSpill::ShareFor(EMythicFactionRelation Relation) const {
    switch (Relation) {
    case EMythicFactionRelation::Allied: return Allied;
    case EMythicFactionRelation::Friendly: return Friendly;
    case EMythicFactionRelation::Unfriendly: return -Unfriendly;
    case EMythicFactionRelation::Hostile: return -Hostile;
    default: return 0.f;
    }
}

void UMythicReputation::Reset() {
    InstallCheckpoint({});
}

TConstArrayView<FMythicReputationRow> UMythicReputation::Read(const FMythicEntityId& Id) const {
    const auto* Rows = State.People.Find(Id);
    return Rows ? *Rows : TConstArrayView<FMythicReputationRow>();
}

const FMythicReputationRow* UMythicReputation::Find(const FMythicEntityId& Id, FMythicFactionId Faction) const {
    return Read(Id).FindByPredicate([Faction](const auto& Row) { return Row.Faction == Faction; });
}

float UMythicReputation::GetStanding(const FMythicEntityId& Id, FMythicFactionId Faction) const {
    const auto* Row = Find(Id, Faction);
    return Row ? Row->Standing : 0.f;
}

FMythicReputationRow& UMythicReputation::Edit(const FMythicEntityId& Id, FMythicFactionId Faction) {
    auto& Rows = State.People.FindOrAdd(Id);
    if (auto* Known = Rows.FindByPredicate([Faction](const auto& Row) { return Row.Faction == Faction; })) return *Known;
    auto& Row = Rows.AddDefaulted_GetRef();
    Row.Faction = Faction;
    return Row;
}

FMythicReputationRow& UMythicReputation::Apply(const FMythicVerdict& Verdict) {
    const auto& Policy = UMythicRelationsAndLawSettings::Get();
    auto& Row = Edit(Verdict.Culprit, Verdict.Faction);
    const float Before = Row.Standing;
    Row.Standing = FMath::Clamp(Row.Standing + Verdict.Standing, -Policy.StandingLimit, Policy.StandingLimit);
    Row.Bounty += Verdict.Price;
    // One incident that got worse, or that was only a rumor before, stays one deed.
    auto* Known = Verdict.Crime.IsValid()
        ? Row.Deeds.FindByPredicate([&Verdict](const auto& Deed) { return Deed.Incident == Verdict.Incident; }) : nullptr;
    if (!Known) {
        Row.Deeds.EmplaceAt(0);
        Row.Deeds.SetNum(FMath::Min(Row.Deeds.Num(), Policy.Law.DeedsKept));
        Known = &Row.Deeds[0];
    }
    Known->Act = Verdict.Act;
    Known->Crime = Verdict.Crime;
    Known->Standing += Row.Standing - Before;
    Known->Coins += Verdict.Price;
    Known->Time = Verdict.Time;
    Known->Incident = Verdict.Incident;
    return Row;
}

void UMythicReputation::Publish(const FMythicEntityId& Id) const {
    if (Id.GetDomain() != EMythicEntityDomain::PlayerCharacter) return;
    const auto* Players = Living->GetWorld()->GetSubsystem<UMythicPlayerRegistrySubsystem>();
    if (auto* Player = Players ? Players->GetPlayerStateForEntity(Id) : nullptr) Player->GetReputation()->Mirror(Read(Id));
}

TArray<FString> UMythicReputation::Describe(const FMythicEntityId& Id) const {
    TArray<FString> Lines;
    const auto& Policy = UMythicRelationsAndLawSettings::Get();
    const auto& Factions = *Living->GetFactionDatabase();
    for (const auto& Row : Read(Id)) {
        FMythicFactionData Faction;
        Factions.GetFaction(Row.Faction, Faction);
        Lines.Add(FString::Printf(TEXT("%s: %s (%.0f), owes %d%s, %d offence(s), rung %d"), *Faction.DisplayName.ToString(),
            *Policy.GetWord(Row.Standing).Name.ToString(), Row.Standing, Row.Bounty, Row.bWanted ? TEXT(", wanted") : TEXT(""),
            Row.Suspicion.Offences, Row.Suspicion.Rung));
        for (const auto& Deed : Row.Deeds) {
            Lines.Add(FString::Printf(TEXT("  %.0f: %s%s%s, standing %+.1f, %d coin(s)"), Deed.Time, *Deed.Act.ToString(),
                Deed.Crime.IsValid() ? TEXT(" as ") : TEXT(""), Deed.Crime.IsValid() ? *Deed.Crime.ToString() : TEXT(""), Deed.Standing, Deed.Coins));
        }
    }
    for (const auto& Report : State.Reports) {
        if (Report.Verdict.Culprit != Id) continue;
        Lines.Add(FString::Printf(TEXT("On its way to faction %d: %s, seen by %d, lands at %.0f"), Report.Verdict.Faction.Index,
            *Report.Verdict.Crime.ToString(), Report.Witnesses.Num(), Report.LandsAt));
    }
    return Lines;
}

void UMythicReputation::InstallCheckpoint(FCheckpoint&& Pending) {
    TArray<FMythicEntityId> Before;
    State.People.GetKeys(Before);
    State = MoveTemp(Pending);
    for (const auto& Id : Before) Publish(Id);
    for (const auto& Person : State.People) Publish(Person.Key);
}

void UMythicReputation::SerializeCheckpoint(FArchive& Ar, FCheckpoint& Pending) {
    int32 Version = SaveVersion;
    Ar << Version;
    if (Version != SaveVersion) {
        Ar.SetError();
        return;
    }
    const auto IsTime = [](double Time) { return FMath::IsFinite(Time) && Time >= 0.; };
    TArray<TPair<FMythicEntityId, FRows>> People = Pending.People.Array();
    MythicArchive::VisitRows(Ar, People, sizeof(FGuid) + sizeof(int32), [&](auto& Person) {
        Person.Key.SerializeAuthority(Ar);
        if (!Person.Key.IsValid()) Ar.SetError();
        MythicArchive::VisitRows(Ar, Person.Value, sizeof(uint8) + sizeof(float) + sizeof(int32), [&](FMythicReputationRow& Row) {
            auto& Suspicion = Row.Suspicion;
            uint8 bWanted = Row.bWanted, bOpen = Suspicion.bOpen;
            Ar << Row.Faction.Index << Row.Standing << Row.Bounty << bWanted << bOpen;
            Ar << Suspicion.Offences << Suspicion.LastOffence << Suspicion.Rung << Suspicion.AnswerBy << Suspicion.SeenAt << Suspicion.ParoleUntil;
            MythicArchive::VisitRows(Ar, Row.Deeds, sizeof(float) + sizeof(int32) + sizeof(double) + sizeof(FGuid), [&](FMythicKnownDeed& Deed) {
                MythicArchive::VisitTag(Ar, Deed.Act);
                MythicArchive::VisitTag(Ar, Deed.Crime);
                Ar << Deed.Standing << Deed.Coins << Deed.Time << Deed.Incident;
                if (!FMath::IsFinite(Deed.Standing) || !IsTime(Deed.Time)) Ar.SetError();
            });
            if (!Row.Faction.IsValid() || !FMath::IsFinite(Row.Standing) || Row.Bounty < 0 || Suspicion.Offences < 0 || Suspicion.Rung < INDEX_NONE
                || !IsTime(Suspicion.LastOffence) || !IsTime(Suspicion.AnswerBy) || !IsTime(Suspicion.SeenAt) || !IsTime(Suspicion.ParoleUntil)) {
                Ar.SetError();
            }
            Row.bWanted = bWanted != 0;
            Suspicion.bOpen = bOpen != 0;
        });
    });
    MythicArchive::VisitRows(Ar, Pending.Reports, 3 * sizeof(FGuid), [&](FMythicCrimeReport& Report) {
        auto& Verdict = Report.Verdict;
        Ar << Verdict.Incident;
        Verdict.Culprit.SerializeAuthority(Ar);
        Verdict.Subject.SerializeAuthority(Ar);
        Ar << Verdict.Faction.Index;
        MythicArchive::VisitTag(Ar, Verdict.Act);
        MythicArchive::VisitTag(Ar, Verdict.Crime);
        Ar << Verdict.Standing << Verdict.Price << Verdict.Cell.X << Verdict.Cell.Y << Verdict.Time << Report.LandsAt << Report.bWordSent;
        uint8 bWronged = Verdict.bWronged;
        Ar << bWronged << Report.SavedAct;
        Verdict.bWronged = bWronged != 0;
        if (Ar.IsLoading()) Report.Claim = FMythicWitnessClaim::On(Report.SavedAct);
        MythicArchive::VisitRows(Ar, Report.Witnesses, sizeof(FGuid), [&](FMythicEntityId& Witness) {
            Witness.SerializeAuthority(Ar);
            if (!Witness.IsValid()) Ar.SetError();
        });
        if (!Verdict.Incident.IsValid() || !Verdict.Culprit.IsValid() || !Verdict.Faction.IsValid() || !Verdict.Crime.IsValid()
            || !FMath::IsFinite(Verdict.Standing) || Verdict.Price < 0 || !IsTime(Verdict.Time) || !IsTime(Report.LandsAt)
            || Report.Witnesses.IsEmpty()) {
            Ar.SetError();
        }
    });
    if (!Ar.IsLoading() || Ar.IsError()) return;
    Pending.People.Reset();
    for (auto& Person : People) Pending.People.Add(MoveTemp(Person));
}
