#include "World/LivingWorld/Social/MythicBirthTies.h"

#include "Algo/AnyOf.h"
#include "Algo/Count.h"
#include "Settings/MythicKnowledgeSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcAssignment.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Settlements/SettlementRegistry.h"
#include "World/LivingWorld/Social/SocialGraph.h"

namespace {
int32 CountTies(const UMythicSocialGraph& Graph, const FMythicEntityId& Id, EMythicSocialRelation Relation) {
    return Algo::CountIf(Graph.Outgoing(Id), [Relation](const auto& Tie) { return Tie.Relation == Relation; });
}

struct FNewcomer {
    FNewcomer(UMythicLivingWorldSubsystem& InLiving, const FMythicEntityId& InId, double InNow)
        : People(*InLiving.GetPersistentNPCRegistry()), Graph(*InLiving.GetSocialGraph()), Roles(InLiving.GetRoleCatalog()),
          Id(InId), Self(*People.FindResident(InId)), Now(InNow), Random(People.FindIdentityRecord(InId)->NameSeed) {
        const auto* Role = Roles.Find(Self.RoleTag);
        const auto& Towns = *InLiving.GetSettlementRegistry();
        const UMythicSettlementRegistry::FReadScope Reading(Towns);
        const auto* Town = Towns.GetSettlementAtCell(Self.HomeCell);
        Rules = Role && Role->Ties ? *Role->Ties : Town && Town->Ties ? *Town->Ties : UMythicKnowledgeSettings::Get().BirthTies;
    }

    const FMythicNpcAssignment* FindJob(const FMythicEntityId& Other) const {
        const auto* Record = People.FindIdentityRecord(Other);
        return Record ? Roles.FindAssignment(Record->Origin.Assignment) : nullptr;
    }

    bool HasListedFamily(const FMythicEntityId& Other) const {
        const auto* Job = FindJob(Other);
        if (!Job) return false;
        const auto IsFamily = [](const FMythicAuthoredTie& Tie) { return Tie.Relation == EMythicSocialRelation::Family; };
        return Algo::AnyOf(Job->Ties, IsFamily) || Algo::AnyOf(Roles.Assignments, [&](const auto& Row) {
            return Algo::AnyOf(Row.Ties, [&](const auto& Tie) { return IsFamily(Tie) && Tie.Person == Job->Assignment; });
        });
    }

    void Link(const FMythicEntityId& Other, EMythicSocialRelation Relation, float Strength) {
        const bool bLasting = Relation == EMythicSocialRelation::Family;
        Graph.AddOrStrengthenEdge(Id, Other, Relation, Strength, Now, bLasting);
        Graph.AddOrStrengthenEdge(Other, Id, Relation, Strength, Now, bLasting);
    }

    float RollStrength(const FMythicTieRule& Rule) { return Random.FRandRange(Rule.Weakest, Rule.Strongest); }

    /** Everybody around Cell who is not tied to the newcomer yet and passes Fits. */
    TArray<FMythicEntityId> FindNeighbours(const FMythicCellCoord& Cell, TFunctionRef<bool(const FMythicResidentRecord&)> Fits) const {
        TArray<FMythicEntityId> Found;
        for (int32 Y = Cell.Y - 1; Y <= Cell.Y + 1; ++Y) {
            for (int32 X = Cell.X - 1; X <= Cell.X + 1; ++X) {
                for (const auto& Other : People.FindResidentsAtHome({X, Y})) {
                    const auto& Resident = *People.FindResident(Other);
                    if (Other != Id && Resident.Faction.IsValid() && Fits(Resident) && !Graph.FindEdge(Id, Other)) Found.Add(Other);
                }
            }
        }
        return Found;
    }

    void Join(const FMythicTieRule& Rule, EMythicSocialRelation Relation, TArray<FMythicEntityId> Others) {
        for (int32 Wanted = Rule.Roll(Random); Wanted > 0 && !Others.IsEmpty();) {
            const int32 Pick = Random.RandHelper(Others.Num());
            const auto Other = Others[Pick];
            Others.RemoveAtSwap(Pick, 1, EAllowShrinking::No);
            if (CountTies(Graph, Other, Relation) >= Rule.Most) continue;
            Link(Other, Relation, RollStrength(Rule));
            --Wanted;
        }
    }

    void JoinHousehold() {
        const int32 Wanted = HasListedFamily(Id) ? 0 : Rules.Household.Roll(Random);
        if (!Wanted) return;
        for (const bool bNextDoor : {false, true}) {
            auto Relatives = FindNeighbours(Self.HomeCell, [&](const auto& Other) { return bNextDoor || Other.HomeCell == Self.HomeCell; });
            Relatives.RemoveAll([&](const auto& Other) {
                return HasListedFamily(Other) || CountTies(Graph, Other, EMythicSocialRelation::Family) >= Wanted;
            });
            if (Relatives.IsEmpty()) continue;
            JoinFamilyOf(Relatives[Random.RandHelper(Relatives.Num())]);
            return;
        }
    }

    void JoinFamilyOf(const FMythicEntityId& First, bool bNextDoorOnly = false) {
        TArray<FMythicEntityId> Household{First};
        const auto Home = People.FindResident(First)->HomeCell;
        for (const auto& Tie : Graph.Outgoing(First)) {
            if (Tie.Relation != EMythicSocialRelation::Family) continue;
            const auto* Relative = People.FindResident(Tie.Target);
            const bool bNextDoor = Relative && FMath::Abs(Relative->HomeCell.X - Home.X) <= 1 && FMath::Abs(Relative->HomeCell.Y - Home.Y) <= 1;
            if (bNextDoor || !bNextDoorOnly) Household.Add(Tie.Target);
        }
        for (const auto& Relative : Household) Link(Relative, EMythicSocialRelation::Family, RollStrength(Rules.Household));
    }

    /** The holder of an assignment who lives closest, because several can hold the same one. */
    FMythicEntityId FindHolder(FGameplayTag Assignment) const {
        FMythicEntityId Closest;
        int32 Best = MAX_int32;
        for (const auto& Record : People.GetIdentityRecords()) {
            const auto* Other = Record.Origin.Assignment == Assignment && !Record.IsPermaDead() && Record.EntityId != Id
                ? People.FindResident(Record.EntityId) : nullptr;
            if (!Other) continue;
            const int32 Distance = FMath::Abs(Other->HomeCell.X - Self.HomeCell.X) + FMath::Abs(Other->HomeCell.Y - Self.HomeCell.Y);
            if (Distance >= Best) continue;
            Best = Distance;
            Closest = Record.EntityId;
        }
        return Closest;
    }

    /** Whoever is created second makes the tie. */
    void JoinListed() {
        const auto* Job = FindJob(Id);
        if (!Job) return;
        const auto Meet = [this](FGameplayTag Person, const FMythicAuthoredTie& Tie) {
            const auto Other = FindHolder(Person);
            if (Other.IsValid() && !Graph.FindEdge(Id, Other)) Link(Other, Tie.Relation, Tie.Strength);
        };
        for (const auto& Tie : Job->Ties) Meet(Tie.Person, Tie);
        for (const auto& Row : Roles.Assignments) {
            for (const auto& Tie : Row.Ties) {
                if (Tie.Person == Job->Assignment) Meet(Row.Assignment, Tie);
            }
        }
    }

    const UMythicPersistentNPCRegistry& People;
    UMythicSocialGraph& Graph;
    const MythicNpcSpawner::FRoleCatalog& Roles;
    const FMythicEntityId Id;
    const FMythicResidentRecord& Self;
    double Now;
    FMythicTieRules Rules;
    FRandomStream Random;
};
}

void MythicBirthTies::Tie(UMythicLivingWorldSubsystem& Living, const FMythicEntityId& Id, double Now, const FMythicEntityId& Parent) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicKnowledge_BirthTies);
    const auto* Resident = Living.GetPersistentNPCRegistry()->FindResident(Id);
    // A practice target knows nobody.
    if (!Resident || !Resident->Faction.IsValid()) return;
    FNewcomer Newcomer(Living, Id, Now);
    Newcomer.JoinListed();
    // A family that has lived in town for generations would otherwise become everybody's close family.
    if (Parent.IsValid()) Newcomer.JoinFamilyOf(Parent, /*bNextDoorOnly=*/true);
    else Newcomer.JoinHousehold();
    const auto& Rules = Newcomer.Rules;
    const auto Anybody = [](const FMythicResidentRecord&) { return true; };
    Newcomer.Join(Rules.Workmates, EMythicSocialRelation::Associate, Newcomer.FindNeighbours(Resident->WorkCell,
        [Resident](const auto& Other) { return Other.WorkCell == Resident->WorkCell; }));
    Newcomer.Join(Rules.Friends, EMythicSocialRelation::Friend, Newcomer.FindNeighbours(Resident->HomeCell, Anybody));
    Newcomer.Join(Rules.Rivals, EMythicSocialRelation::Rival, Newcomer.FindNeighbours(Resident->HomeCell, Anybody));
}
