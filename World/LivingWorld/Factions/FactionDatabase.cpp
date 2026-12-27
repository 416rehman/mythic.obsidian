
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcAssignment.h"

#if WITH_EDITOR
#include "Misc/DataValidation.h"
#endif

namespace {
bool SerializeFactionEntityId(FArchive &Ar, FMythicEntityId &EntityId) {
    uint8 Domain = static_cast<uint8>(EntityId.GetDomain());
    FGuid Guid = EntityId.GetAuthorityGuid();
    Ar << Domain;
    Ar << Guid.A;
    Ar << Guid.B;
    Ar << Guid.C;
    Ar << Guid.D;
    if (Ar.IsLoading()) {
        const bool bEmpty = Domain == static_cast<uint8>(
                                EMythicEntityDomain::Invalid)
                            && !Guid.IsValid();
        const bool bLivingWorldIdentity =
            Domain == static_cast<uint8>(EMythicEntityDomain::LivingWorld)
            && Guid.IsValid();
        if (!bEmpty && !bLivingWorldIdentity) {
            EntityId.Reset();
            return false;
        }
        EntityId = bLivingWorldIdentity
            ? FMythicEntityId::FromAuthorityGuid(
                  EMythicEntityDomain::LivingWorld, Guid)
            : FMythicEntityId();
    }
    return !EntityId.IsValid()
           || EntityId.GetDomain() == EMythicEntityDomain::LivingWorld;
}
}

int32 FMythicFactionSnapshot::RelationIndex(FMythicFactionId A, FMythicFactionId B) const {
    return FMath::Min(A.Index, B.Index) * Capacity + FMath::Max(A.Index, B.Index);
}

EMythicFactionRelation FMythicFactionSnapshot::GetRelationship(FMythicFactionId A, FMythicFactionId B) const {
    if (!Factions.IsValidIndex(A.Index) || !Factions.IsValidIndex(B.Index)) {
        return EMythicFactionRelation::Neutral;
    }
    return A == B ? EMythicFactionRelation::Allied : Relationships[RelationIndex(A, B)];
}

FMythicFactionId FMythicFactionSnapshot::FindFactionId(const FGameplayTag &Tag) const {
    FMythicFactionId Id;
    const int32 Index = Factions.IndexOfByPredicate([&Tag](const FMythicFactionData &Data) {
        return Data.FactionTag == Tag;
    });
    if (Index != INDEX_NONE) {
        Id.Index = static_cast<uint8>(Index);
    }
    return Id;
}

bool FMythicConquestRules::IsValid() const {
    for (const float Share : {Killed, Garrison, Resist, Flee}) {
        if (!FMath::IsFinite(Share) || !FMath::IsWithinInclusive(Share, 0.f, 1.f)) return false;
    }
    return Killed + Resist + Flee <= 1.f + UE_KINDA_SMALL_NUMBER;
}

#if WITH_EDITOR
EDataValidationResult UMythicFactionDatabaseSettings::IsDataValid(FDataValidationContext &Context) const {
    auto Result = Super::IsDataValid(Context);
    for (const auto &Faction : InitialFactions) {
        if (Faction.Conquest.IsValid()) continue;
        Context.AddError(FText::Format(NSLOCTEXT("MythicPopulation", "ConquestShares",
            "{0}: Killed, Resist and Flee under Conquest must each be from 0 to 1 and add up to at most 1."), Faction.DisplayName));
        Result = EDataValidationResult::Invalid;
    }
    return Result;
}
#endif

void UMythicFactionDatabase::Initialize(const UMythicFactionDatabaseSettings *Settings) {
    check(Settings);
    RelationStandingBaselines = Settings->RelationStandingBaselines;
    PeoplePerResident = FMath::Max(1, UMythicWorldSimulationSettings::Get().Demographics.PeoplePerResident);
    Simulation.Capacity = FMath::Clamp(Settings->MaxFactions, 0, static_cast<int32>(FMythicFactionId::InvalidIndex));
    const int32 Count = FMath::Min(Simulation.Capacity, Settings->InitialFactions.Num());
    if (Count < Settings->InitialFactions.Num()) {
        UE_LOG(LogMythFaction, Warning, TEXT("Max faction capacity reached during initialization. Remaining factions skipped."));
    }
    // A schism can add a faction while the simulation still holds a pointer to its parent.
    Simulation.Factions.Reset(Simulation.Capacity);
    Simulation.Factions.Append(Settings->InitialFactions.GetData(), Count);
    for (auto &Faction : Simulation.Factions) Faction.Unsettled = Faction.Population;
    Simulation.Relationships.Init(EMythicFactionRelation::Neutral, Simulation.Capacity * Simulation.Capacity);
    Simulation.Favor.Init(0.f, Simulation.Relationships.Num());
    CommitWrites();

    UE_LOG(LogMythFaction, Log, TEXT("Faction Database initialized: %d factions loaded, max capacity %d"),
           Count, Simulation.Capacity);
}

const FMythicFactionData *UMythicFactionDatabase::FindPublished(FMythicFactionId Id) const {
    const auto &Factions = AdoptPublished().Factions;
    return Factions.IsValidIndex(Id.Index) ? &Factions[Id.Index] : nullptr;
}

bool UMythicFactionDatabase::GetFaction(FMythicFactionId Id, FMythicFactionData &OutData) const {
    const FMythicFactionData *Data = FindPublished(Id);
    if (!Data) {
        return false;
    }
    OutData = *Data;
    return true;
}

TOptional<FMythicFactionPopulation> UMythicFactionDatabase::GetFactionPopulation(FMythicFactionId Id) const {
    if (const FMythicFactionData *Data = FindPublished(Id)) {
        return FMythicFactionPopulation{Data->Population, Data->ControlledCellCount};
    }
    return {};
}

bool UMythicFactionDatabase::HasEconomy(FMythicFactionId Id) const {
    const FMythicFactionData *Data = FindPublished(Id);
    return Data && Data->bAlive && Data->bHasEconomy;
}

bool UMythicFactionDatabase::GetFactionMoralProfile(FMythicFactionId Id, FMythicFactionMoralProfile &Out) const {
    const FMythicFactionData *Data = FindPublished(Id);
    if (!Data) {
        return false;
    }
    Out.Ideology = Data->Ideology;
    Out.DisapproveThreshold = Data->DisapproveThreshold;
    Out.CondemnThreshold = Data->CondemnThreshold;
    Out.HostileThreshold = Data->HostileThreshold;
    return true;
}

FMythicFactionData *UMythicFactionDatabase::GetFactionMutable(FMythicFactionId Id) {
    return GetFactionMutableByIndex(Id.Index);
}

void UMythicFactionDatabase::SetRelationship(FMythicFactionId A, FMythicFactionId B, EMythicFactionRelation Relation) {
    if (!Simulation.Factions.IsValidIndex(A.Index) || !Simulation.Factions.IsValidIndex(B.Index)) {
        return;
    }

    Simulation.Relationships[Simulation.RelationIndex(A, B)] = Relation;
}

void UMythicFactionDatabase::AddFavor(FMythicFactionId A, FMythicFactionId B, float Points) {
    if (A == B || !Simulation.Factions.IsValidIndex(A.Index) || !Simulation.Factions.IsValidIndex(B.Index)) return;
    Simulation.Favor[Simulation.RelationIndex(A, B)] += Points;
}

void UMythicFactionDatabase::FadeFavor(float Share) {
    for (float &Points : Simulation.Favor) Points = FMath::Abs(Points) > UE_KINDA_SMALL_NUMBER ? Points * Share : 0.f;
}

FMythicFactionId UMythicFactionDatabase::RegisterFaction(const FMythicFactionData &Data) {
    if (GetRegisteredCount() >= Simulation.Capacity) {
        UE_LOG(LogMythFaction, Warning, TEXT("Cannot register faction '%s' — max capacity %d reached"),
               *Data.DisplayName.ToString(), Simulation.Capacity);
        return FMythicFactionId();
    }

    const int32 NewIndex = Simulation.Factions.Add(Data);
    Simulation.Factions[NewIndex].bHasBeenPopulated = (Data.Population > 0);
    Simulation.Factions[NewIndex].Unsettled = Data.Population;

    FMythicFactionId NewId;
    NewId.Index = static_cast<uint8>(NewIndex);

    for (int32 i = 0; i < NewIndex; ++i) {
        FMythicFactionId OtherId;
        OtherId.Index = static_cast<uint8>(i);
        SetRelationship(NewId, OtherId, EMythicFactionRelation::Neutral);
    }

    UE_LOG(LogMythFaction, Log, TEXT("Registered new faction '%s' at index %d"), *Data.DisplayName.ToString(), NewIndex);
    return NewId;
}

FMythicFactionId UMythicFactionDatabase::CreateFactionFromConquest(FMythicFactionId OriginalFaction, int32 SurvivorCount, float MilitaryStrength) {
    if (!Simulation.Factions.IsValidIndex(OriginalFaction.Index) || GetRegisteredCount() >= Simulation.Capacity) {
        return FMythicFactionId();
    }

    const FMythicFactionData &Original = Simulation.Factions[OriginalFaction.Index];

    FMythicFactionData Resistance;
    Resistance.DisplayName = FText::Format(NSLOCTEXT("LivingWorld", "ResistanceFmt", "{0} Resistance"), Original.DisplayName);

    FString NewTagStr = Original.FactionTag.ToString() + TEXT(".Resistance");
    Resistance.FactionTag = FGameplayTag::RequestGameplayTag(FName(*NewTagStr), false);

    Resistance.bAlive = true;
    Resistance.Status = EMythicFactionStatus::Resistance;
    Resistance.Population = SurvivorCount;
    Resistance.Ideology = Original.Ideology;

    Resistance.ControlledCellCount = 0;
    Resistance.MilitaryStrength = MilitaryStrength;
    Resistance.Conquest = Original.Conquest;
    Resistance.Parent = OriginalFaction;

    return RegisterFaction(Resistance);
}

void UMythicFactionDatabase::ConquerCountry(FMythicFactionId Loser, FMythicFactionId Taker, int32 Cells, int32 HeldCells) {
    auto *Old = GetFactionMutable(Loser);
    auto *New = GetFactionMutable(Taker);
    // A splinter faction took its share of the people when it split off.
    if (!Old || !New || Cells <= 0 || New->Parent == Loser) return;
    const double Affected = Old->Unsettled * Cells / (Cells + FMath::Max(0, Old->ControlledCellCount - HeldCells));
    const double Killed = Affected * New->Conquest.Killed;
    const double Joined = FMath::Max(0., Affected - Killed - Affected * (Old->Conquest.Resist + Old->Conquest.Flee));
    Old->Unsettled = FMath::Max(0., Old->Unsettled - Killed - Joined);
    New->Unsettled += Joined;
    CountPeople(*Old);
    CountPeople(*New);
}

void UMythicFactionDatabase::AnnihilateFaction(FMythicFactionId Id) {
    FMythicFactionData *Faction = GetFactionMutable(Id);
    if (!Faction) {
        return;
    }

    Faction->bAlive = false;
    Faction->Status = EMythicFactionStatus::Annihilated;
    Faction->LastAlivePopulation = Faction->Population;
    Faction->Population = 0;
    Faction->Unsettled = 0.;
    Faction->Residents = 0;
    Faction->MilitaryStrength = 0.0f;
    Faction->ControlledCellCount = 0;
    Faction->ClearLeader();
    Faction->Supply = FMythicResourceStock();
    Faction->Demand = FMythicResourceStock();
    Faction->Reserves = FMythicResourceStock();
    Faction->Prices = FMythicResourceStock();

    UE_LOG(LogMythFaction, Log, TEXT("Faction '%s' (index %d) annihilated"), *Faction->DisplayName.ToString(), Id.Index);
}

void UMythicFactionDatabase::RestoreResistanceToFaction(FMythicFactionId Id) {
    FMythicFactionData *Faction = GetFactionMutable(Id);
    if (!Faction || Faction->Status != EMythicFactionStatus::Resistance) {
        return;
    }

    Faction->Status = EMythicFactionStatus::Active;

    UE_LOG(LogMythFaction, Log, TEXT("Resistance '%s' (index %d) restored to a full faction (cells=%d, pop=%d)"),
           *Faction->DisplayName.ToString(), Id.Index, Faction->ControlledCellCount, Faction->Population);
}

FMythicFactionData *UMythicFactionDatabase::GetFactionMutableByIndex(int32 Index) {
    return Simulation.Factions.IsValidIndex(Index) ? &Simulation.Factions[Index] : nullptr;
}

EMythicFactionRelation UMythicFactionDatabase::GetWriteRelationship(FMythicFactionId A, FMythicFactionId B) const {
    return Simulation.GetRelationship(A, B);
}

void UMythicFactionDatabase::ForEachAliveFactionMutable(TFunctionRef<void(FMythicFactionId, FMythicFactionData &)> Callback) {
    for (int32 i = 0; i < Simulation.Factions.Num(); ++i) {
        if (Simulation.Factions[i].bAlive) {
            FMythicFactionId Id;
            Id.Index = static_cast<uint8>(i);
            Callback(Id, Simulation.Factions[i]);
        }
    }
}

void UMythicFactionDatabase::CommitWrites() {
    FMythicFactionSnapshot &Snapshot = Published.GetWriteBuffer();
    Snapshot.Capacity = Simulation.Capacity;
    Snapshot.Factions.Reset(Simulation.Capacity);
    Snapshot.Factions.Append(Simulation.Factions);
    Snapshot.Relationships.Reset(Simulation.Relationships.Num());
    Snapshot.Relationships.Append(Simulation.Relationships.GetData(), Simulation.Factions.Num() * Simulation.Capacity);
    Snapshot.Favor.Reset(Simulation.Favor.Num());
    Snapshot.Favor.Append(Simulation.Favor.GetData(), Snapshot.Relationships.Num());
    Published.SwapWriteBuffers();
}

const FMythicFactionSnapshot &UMythicFactionDatabase::AdoptPublished() const {
    check(IsInGameThread());
    return bVisitingPublished ? Published.Read() : Published.SwapAndRead();
}

bool UMythicFactionDatabase::FindFactionByTag(const FGameplayTag &Tag, FMythicFactionData &OutData, FMythicFactionId *OutId) const {
    const FMythicFactionSnapshot &Snapshot = AdoptPublished();
    const FMythicFactionId Id = Snapshot.FindFactionId(Tag);
    if (!Id.IsValid()) {
        return false;
    }
    OutData = Snapshot.Factions[Id.Index];
    if (OutId) {
        *OutId = Id;
    }
    return true;
}

FMythicFactionId UMythicFactionDatabase::FindFactionId(const FGameplayTag &Tag) const {
    return AdoptPublished().FindFactionId(Tag);
}

float UMythicFactionDatabase::GetRelationStandingBaseline(const EMythicFactionRelation Relation) const {
    if (const float *Baseline = RelationStandingBaselines.Find(Relation)) {
        return *Baseline;
    }
    return 0.0f;
}

FGameplayTag UMythicFactionDatabase::FindTag(FMythicFactionId Id) const {
    const auto& Factions = AdoptPublished().Factions;
    return Factions.IsValidIndex(Id.Index) ? Factions[Id.Index].FactionTag : FGameplayTag();
}

FMythicRegard UMythicFactionDatabase::RegardBetween(FMythicFactionId Observer, FMythicFactionId Target,
    const FMythicNpcAssignment* Job, float Standing) const {
    const auto& Data = AdoptPublished();
    if (!Data.Factions.IsValidIndex(Observer.Index)) return {};
    FMythicRegard Result;
    if (!Data.Factions.IsValidIndex(Target.Index)) {
        // Nobody can earn the peace of outlaws.
        Result.Faction = Data.Factions[Observer.Index].bCanNegotiate ? UMythicRelationsAndLawSettings::Get().FindRegard(Standing) : -1.f;
        return Result;
    }
    Standing += GetRelationStandingBaseline(Data.GetRelationship(Observer, Target));
    if (Job) {
        const auto Key = Data.Factions[Target.Index].FactionTag;
        Standing += Job->AffiliationOverrides.FindRef(Key);
        if (const auto* Willingness = Job->FlightOrFightOverrides.Find(Key)) {
            Result.FightBias = *Willingness * 2.f - 1.f;
        }
    }
    Result.Faction = UMythicRelationsAndLawSettings::Get().FindRegard(Standing);
    return Result;
}

EMythicFactionRelation UMythicFactionDatabase::GetRelationship(FMythicFactionId A, FMythicFactionId B) const {
    return AdoptPublished().GetRelationship(A, B);
}

float UMythicFactionDatabase::GetFavor(FMythicFactionId A, FMythicFactionId B) const {
    const auto &State = AdoptPublished();
    return State.Factions.IsValidIndex(A.Index) && State.Factions.IsValidIndex(B.Index) ? State.Favor[State.RelationIndex(A, B)] : 0.f;
}

int32 UMythicFactionDatabase::GetActiveFactionCount() const {
    int32 Count = 0;
    for (const FMythicFactionData &Faction : AdoptPublished().Factions) {
        Count += Faction.bAlive;
    }
    return Count;
}

void UMythicFactionDatabase::ForEachAliveFaction(TFunctionRef<void(FMythicFactionId, const FMythicFactionData &)> Callback) const {
    const FReadScope Read(*this);
    const auto Factions = Read.Rows;
    for (int32 i = 0; i < Factions.Num(); ++i) {
        if (Factions[i].bAlive) {
            FMythicFactionId Id;
            Id.Index = static_cast<uint8>(i);
            Callback(Id, Factions[i]);
        }
    }
}

void UMythicFactionDatabase::ReportLeaderCandidate(
    FMythicFactionId FactionId, const FMythicEntityId &EntityId, float Score, const TMap<FMythicEntityId, double> *Deaths) {
    if (!Simulation.Factions.IsValidIndex(FactionId.Index)
        || !EntityId.IsValid()
        || EntityId.GetDomain() != EMythicEntityDomain::LivingWorld || (Deaths && Deaths->Contains(EntityId))) {
        return;
    }

    FMythicFactionData &Faction = Simulation.Factions[FactionId.Index];
    // A successor nominated after a death should not have to beat the departed leader's score.
    if (Deaths && Deaths->Contains(Faction.LeaderEntityId)) {
        Faction.ClearLeader();
    }
    if (Score > Faction.LeaderSignificanceScore) {
        Faction.LeaderEntityId = EntityId;
        Faction.LeaderSignificanceScore = Score;
    }
}

bool UMythicFactionDatabase::ReferencesEntityIdentity(
    const FMythicEntityId &EntityId) const {
    if (!EntityId.IsValid()) {
        return false;
    }
    for (const FMythicFactionData &Faction : AdoptPublished().Factions) {
        if (Faction.bAlive && Faction.LeaderEntityId == EntityId) {
            return true;
        }
    }
    return false;
}

bool UMythicFactionDatabase::ClearLeaderReference(
    const FMythicEntityId &EntityId) {
    if (!EntityId.IsValid()) {
        return false;
    }
    bool bCleared = false;
    for (FMythicFactionData &Faction : Simulation.Factions) {
        if (Faction.LeaderEntityId == EntityId) {
            Faction.ClearLeader();
            bCleared = true;
        }
    }
    return bCleared;
}

int32 UMythicFactionDatabase::ClearUnrestorableLeaderReferences(
    const TSet<FMythicEntityId> &RestorableEntityIds) {
    int32 ClearedCount = 0;
    for (FMythicFactionData &Faction : Simulation.Factions) {
        if (!Faction.LeaderEntityId.IsValid()
            || RestorableEntityIds.Contains(Faction.LeaderEntityId)) {
            continue;
        }

        UE_LOG(LogMythFaction, Warning,
               TEXT("Faction '%s': cleared unrestorable leader %s during LivingWorld restore; succession may resume."),
               *Faction.DisplayName.ToString(),
               *Faction.LeaderEntityId.ToDebugString());
        Faction.ClearLeader();
        ++ClearedCount;
    }
    return ClearedCount;
}

void UMythicFactionDatabase::Serialize(FArchive &Ar) {
    FCheckpoint Pending;
    SerializeCheckpoint(Ar, Pending);
    if (Ar.IsLoading() && !Ar.IsError()) InstallCheckpoint(MoveTemp(Pending));
}

void UMythicFactionDatabase::SerializeCheckpoint(FArchive &Ar, FCheckpoint &Pending) {
    int32 Version = SaveVersion;
    Ar << Version;
    if (Ar.IsLoading() && Version != SaveVersion) {
        Ar.SetError();
        return;
    }

    FMythicFactionSnapshot &State = Ar.IsLoading() ? Pending : Simulation;
    int32 Count = State.Factions.Num();
    Ar << State.Capacity << Count;

    if (Ar.IsLoading()) {
        if (Ar.IsError() || State.Capacity < 0 || State.Capacity > FMythicFactionId::InvalidIndex
            || Count < 0 || Count > State.Capacity) {
            Ar.SetError();
            return;
        }
        State.Factions.Reserve(State.Capacity);
        State.Factions.SetNum(Count);
        State.Relationships.SetNum(State.Capacity * State.Capacity);
        State.Favor.SetNum(State.Relationships.Num());
    }

    for (FMythicFactionData &F : State.Factions) {
        Ar << F.DisplayName;
        Ar << F.FactionTag;
        Ar << F.bAlive;

        uint8 StatusVal = static_cast<uint8>(F.Status);
        Ar << StatusVal;
        if (Ar.IsLoading()) {
            if (StatusVal > static_cast<uint8>(EMythicFactionStatus::Dormant)) {
                Ar.SetError();
                return;
            }
            F.Status = static_cast<EMythicFactionStatus>(StatusVal);
        }

        Ar << F.bHasBeenPopulated;
        Ar << F.bIdeologyDirty;

        Ar << F.bControlsTerritory;
        Ar << F.bHasEconomy;
        Ar << F.bHasCivilianPopulation;
        Ar << F.bParticipatesInTrade;
        Ar << F.bCanNegotiate;

        Ar << F.Population << F.Unsettled << F.Residents << F.RaidToll << F.Raider.Index << F.Parent.Index;
        Ar << F.Conquest.Killed << F.Conquest.Garrison << F.Conquest.Resist << F.Conquest.Flee;
        if (!SerializeFactionEntityId(Ar, F.Marked) || (Ar.IsLoading()
            && (!FMath::IsFinite(F.Unsettled) || F.Unsettled < 0. || F.Residents < 0 || !F.Conquest.IsValid()))) {
            Ar.SetError();
            return;
        }
        Ar << F.MilitaryStrength;
        Ar << F.ControlledCellCount;
        Ar << F.bHasHeldTerritory << F.LastSchismEventId;
        if (!SerializeFactionEntityId(Ar, F.LeaderEntityId)) {
            Ar.SetError();
            return;
        }
        Ar << F.LeaderSignificanceScore;
        if (Ar.IsLoading() && !F.LeaderEntityId.IsValid()) {
            F.LeaderSignificanceScore = 0.0f;
        }

        Ar << F.Ideology.Violence;
        Ar << F.Ideology.Theft;
        Ar << F.Ideology.Deception;
        Ar << F.Ideology.Mercy;
        Ar << F.Ideology.Loyalty;
        Ar << F.Ideology.Sanctity;
        Ar << F.Ideology.Authority;
        Ar << F.Ideology.Arcane;

        Ar << F.Supply.Food << F.Supply.Materials << F.Supply.Arms << F.Supply.Wealth;
        Ar << F.Demand.Food << F.Demand.Materials << F.Demand.Arms << F.Demand.Wealth;
        Ar << F.Reserves.Food << F.Reserves.Materials << F.Reserves.Arms << F.Reserves.Wealth;
        Ar << F.Prices.Food << F.Prices.Materials << F.Prices.Arms << F.Prices.Wealth;

        Ar << F.BaseProduction.Food << F.BaseProduction.Materials << F.BaseProduction.Arms << F.BaseProduction.Wealth;
        Ar << F.DisapproveThreshold << F.CondemnThreshold << F.HostileThreshold;
        Ar << F.bOverrideFactionColor;
        Ar << F.FactionColor;
        if (Ar.IsLoading()) {
            for (int32 Index = 0; Index < ResourceTypeCount; ++Index) {
                const auto Axis = static_cast<EMythicResourceType>(Index);
                if (!FMath::IsFinite(F.Reserves.GetResource(Axis)) || !FMath::IsFinite(F.Supply.GetResource(Axis))
                    || !FMath::IsFinite(F.Demand.GetResource(Axis)) || !FMath::IsFinite(F.Prices.GetResource(Axis))
                    || !FMath::IsFinite(F.BaseProduction.GetResource(Axis))) {
                    Ar.SetError();
                    return;
                }
            }
        }
    }

    for (EMythicFactionRelation &Relation : State.Relationships) {
        uint8 RelVal = static_cast<uint8>(Relation);
        Ar << RelVal;
        if (Ar.IsLoading()) {
            if (RelVal > static_cast<uint8>(EMythicFactionRelation::Hostile)) {
                Ar.SetError();
                return;
            }
            Relation = static_cast<EMythicFactionRelation>(RelVal);
        }
    }

    for (float &Points : State.Favor) {
        Ar << Points;
        if (!FMath::IsFinite(Points)) {
            Ar.SetError();
            return;
        }
    }
}

void UMythicFactionDatabase::InstallCheckpoint(FCheckpoint &&Pending) {
    Simulation = MoveTemp(Pending);
    CommitWrites();
}
