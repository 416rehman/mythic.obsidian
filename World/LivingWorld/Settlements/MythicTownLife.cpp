#include "World/LivingWorld/Settlements/MythicTownLife.h"

#include "AI/Party/PartySubsystem.h"
#include "Algo/StableSort.h"
#include "GAS/Executions/MythicDeathRecord.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicPopulationCensusSubsystem.h"
#include "MassEntitySubsystem.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "Utility/MythicArchive.h"
#include "World/Death/MythicCemeteryRules.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Settlements/SettlementRegistry.h"
#include "World/LivingWorld/Social/SocialGraph.h"
#include "World/LivingWorld/Spawn/DesignerSpawnerRegistry.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicTownLife)

/** One pass over all towns. The published rows stay the same while it runs, and the list of residents is always up to date. */
struct UMythicTownLife::FStep {
    struct FPlace {
        int32 Id;
        const FMythicSettlementData& Data;
        FTown& Town;
        /** Unset while nobody alive governs. */
        FMythicFactionId Governor;
        const FMythicFactionData* Rule = nullptr;
        float Food = 0.f;
        int32 Homes = 0;
        /** Free homes in each cell. Negative where people live crowded. */
        TArray<int32> Free;
        TArray<FMythicEntityId> People;

        double CountFree() const { return FMath::Max(0, Homes - People.Num()); }
    };

    FStep(UMythicTownLife& InLife, int32 InBudget, double InNow)
        : Life(InLife), Living(*InLife.Living), World(*Living.GetWorld()), People(*Living.GetPersistentNPCRegistry()),
          Settlements(*Living.GetSettlementRegistry()), Fabric(*Living.GetCausalFabric()), Roles(Living.GetRoleCatalog()),
          Party(World.GetSubsystem<UMythicPartySubsystem>()), Towns(Settlements), Factions(*Living.GetFactionDatabase()),
          Rates(UMythicWorldSimulationSettings::Get().Demographics), Rules(UMythicWorldSimulationSettings::Get().TownLife),
          CellSize(Living.GetTerritoryGrid()->GetCellSize()), Now(InNow), Budget(InBudget) {
        const auto Host = Living.GetFactionDatabase()->FindFactionId(Roles.EnemyFaction);
        const auto Ids = Settlements.GetActiveIds();
        for (const int32 Id : Ids) Life.State.Towns.FindOrAdd(KeyOf(*Settlements.GetSettlementData(Id)));
        Places.Reserve(Ids.Num());
        for (const int32 Id : Ids) {
            const auto& Data = *Settlements.GetSettlementData(Id);
            if (Data.RasterizedCells.IsEmpty()) continue;
            auto& Place = Places.Emplace_GetRef(FPlace{Id, Data, Life.State.Towns.FindChecked(KeyOf(Data))});
            const auto Governor = Data.bIsHostileCamp ? Host : Data.GoverningFaction;
            if (const auto* Rule = Factions.Find(Governor); Rule && Rule->bAlive) {
                Place.Governor = Governor;
                Place.Rule = Rule;
                Place.Food = Rates.FoodSecurity(Rule->Reserves.Food, Rule->Demand.Food);
            }
            Place.Homes = Data.CountHomes(CellSize);
            for (int32 Index = 0; Index < Data.RasterizedCells.Num(); ++Index) {
                const int32 Before = Place.People.Num();
                for (const auto& Resident : People.FindResidentsAtHome(Data.RasterizedCells[Index])) {
                    // A practice target belongs to nobody and is no member of the town.
                    if (People.FindResident(Resident)->Faction.IsValid()) Place.People.Add(Resident);
                }
                Place.Free.Add(Data.HomesInCell(Index, Place.Homes) - (Place.People.Num() - Before));
            }
        }
    }

    static FKey KeyOf(const FMythicSettlementData& Data) { return {Data.CenterCell, Data.SettlementTag}; }

    void Run(double Days) {
        for (auto& Place : Places) {
            if (Place.Rule && Place.Town.bFounded) AddUp(Place, Days);
        }
        AnswerRaids();
        AnswerAssassins();
        // Every town gets its turn when the budget does not reach all of them.
        for (int32 Offset = 0; Offset < Places.Num() && Budget > 0; ++Offset) {
            if (auto& Place = Places[(Offset + FMath::FloorToInt32(Now)) % Places.Num()]; Place.Rule) Live(Place);
        }
    }

private:
    void AddUp(FPlace& Place, double Days) {
        const auto Add = [&](EFlow Flow, double PerDay, double Most) {
            auto& Owed = Place.Town.Owed[static_cast<int32>(Flow)];
            Owed = FMath::Min(Owed + PerDay * Days, Most);
        };
        const double Count = Place.People.Num();
        const double Free = Place.CountFree();
        const bool bFamilies = Place.Rule->bHasCivilianPopulation;
        const double Dying = bFamilies || Place.Rule->bHasEconomy ? Count * Rates.BaseDeathRate : 0.;
        Add(EFlow::Settling, Free * Rates.SettlingRate * Place.Food, Free);
        Add(EFlow::OldAge, Dying, Count);
        // Somebody passes through every age group in the time in which old age takes a whole town.
        Add(EFlow::Aging, Dying * FMythicNPCGenerator::GetOldest(), Count);
        if (!bFamilies) return;
        Add(EFlow::Birth, Free * Rates.BaseBirthRate * Place.Food, Free);
        Add(EFlow::Hunger, Count * Rates.HungerShare(Place.Food), Count);
        Add(EFlow::Leaving, Count * Rates.LeavingShare(Place.Food), Count);
    }

    /** Takes one whole person out of what a flow has added up. */
    bool Take(FPlace& Place, EFlow Flow) {
        auto& Owed = Place.Town.Owed[static_cast<int32>(Flow)];
        if (Owed < 1. || Budget <= 0) return false;
        Owed -= 1.;
        --Budget;
        return true;
    }

    /** Lets go of what could not happen to anybody. */
    static void Drop(FPlace& Place, EFlow Flow) { Place.Town.Owed[static_cast<int32>(Flow)] = 0.; }

    void Live(FPlace& Place) {
        auto& Town = Place.Town;
        if (!Town.bFounded) {
            Town.bFounded = true;
            Town.Governor = Place.Governor;
            Town.Random.Initialize(GetTypeHash(Place.Data.CenterCell));
            Town.Founders = static_cast<int32>(Place.CountFree());
        }
        if (Town.Governor != Place.Governor) Conquer(Place);
        MeetFates(Place);
        JoinRulers(Place);
        SettleOwed(Place, Town.Founders, EMythicTownChange::Settled);
        SettleOwed(Place, Town.Garrison, EMythicTownChange::Garrisoned);
        while (Take(Place, EFlow::Hunger)) {
            const auto Id = Pick(Place, [](const auto&, const auto&) { return true; });
            if (!Kill(Id, TAG_LIVINGWORLD_CAUSE_HUNGER)) Drop(Place, EFlow::Hunger);
        }
        while (Take(Place, EFlow::Leaving)) {
            const auto Id = Pick(Place, [](const auto&, const auto& Record) { return !Record.IsPlaced(); });
            const auto Household = Id.IsValid() ? FindHousehold(Place, Id) : TArray<FMythicEntityId>();
            if (Household.IsEmpty() || !Leave(Place, Household, TAG_LIVINGWORLD_CAUSE_HUNGER)) {
                Drop(Place, EFlow::Leaving);
                break;
            }
            // Those who come along count as well, so the next household waits longer after a large one.
            Town.Owed[static_cast<int32>(EFlow::Leaving)] -= Household.Num() - 1;
        }
        while (Take(Place, EFlow::Aging)) {
            const auto Id = Pick(Place, [](const auto& Person, const auto&) {
                return FMythicNPCGenerator::GetAgeGroup(Person.DemographicFlags) < FMythicNPCGenerator::GetOldest();
            });
            if (!Id.IsValid()) {
                Drop(Place, EFlow::Aging);
                break;
            }
            const uint8 Flags = People.FindResident(Id)->DemographicFlags;
            People.SetDemographics(Id, FMythicNPCGenerator::WithAgeGroup(Flags, FMythicNPCGenerator::GetAgeGroup(Flags) + 1));
        }
        while (Take(Place, EFlow::OldAge)) {
            // Somebody whom a designer placed lives until something else happens to them.
            const auto IsOfAge = [](const auto& Record) { return !Record.IsPlaced(); };
            int32 Oldest = 0;
            for (const auto& Id : Place.People) {
                if (IsOfAge(*People.FindIdentityRecord(Id))) {
                    Oldest = FMath::Max(Oldest, FMythicNPCGenerator::GetAgeGroup(People.FindResident(Id)->DemographicFlags));
                }
            }
            const auto Id = Pick(Place, [&](const auto& Person, const auto& Record) {
                return IsOfAge(Record) && FMythicNPCGenerator::GetAgeGroup(Person.DemographicFlags) == Oldest;
            });
            if (!Kill(Id, TAG_LIVINGWORLD_CAUSE_OLD_AGE)) Drop(Place, EFlow::OldAge);
        }
        while (Take(Place, EFlow::Birth)) {
            const auto Parent = Pick(Place, [&](const auto& Person, const auto&) {
                return Person.Faction == Place.Governor && FMythicNPCGenerator::GetAgeGroup(Person.DemographicFlags) > 0;
            });
            if (!Parent.IsValid() || Place.CountFree() < 1. || !Settle(Place, EMythicTownChange::Born, Parent)) Drop(Place, EFlow::Birth);
        }
        while (Take(Place, EFlow::Settling)) {
            if (Place.CountFree() < 1. || !Settle(Place, EMythicTownChange::Settled)) Drop(Place, EFlow::Settling);
        }
        FindShopkeepers(Place);
    }

    bool IsCompanion(const FMythicEntityId& Id) const { return Party && Party->ReferencesEntityIdentity(Id); }
    bool CanFight(const FMythicResidentRecord& Person) const {
        const auto* Role = Roles.Find(Person.RoleTag);
        return Role && Role->CanFight();
    }
    void Note(FPlace& Place, const FMythicEntityId& Id, EMythicTownChange Change, FGameplayTag Cause = {}, const FPlace* Other = nullptr) {
        Write(Place.Town, {Now, People.FindResident(Id)->Name, Change, Cause, Other ? Other->Data.DisplayName.ToString() : FString()});
    }

    /** Somebody of the town by chance. Whoever travels with a player shares the player's fate instead. */
    template <typename FilterType>
    FMythicEntityId Pick(FPlace& Place, FilterType Fits) {
        TArray<FMythicEntityId> Found;
        for (const auto& Id : Place.People) {
            if (Fits(*People.FindResident(Id), *People.FindIdentityRecord(Id)) && !IsCompanion(Id)) Found.Add(Id);
        }
        return Found.IsEmpty() ? FMythicEntityId() : Found[Place.Town.Random.RandHelper(Found.Num())];
    }

    FPlace* FindHomeTown(const FMythicEntityId& Id) {
        return Places.FindByPredicate([&](const auto& Place) { return Place.People.Contains(Id); });
    }

    void MoveOut(FPlace& Place, const FMythicEntityId& Id) {
        Place.People.RemoveSingle(Id);
        ++Place.Free[Place.Data.RasterizedCells.IndexOfByKey(People.FindResident(Id)->HomeCell)];
    }

    bool Kill(const FMythicEntityId& Id, FGameplayTag Cause, const FMythicCellCoord& Elsewhere = {}) {
        if (!Id.IsValid()) return false;
        auto* Home = FindHomeTown(Id);
        if (!FMythicDeathRecord::Befall(Living, Id, Cause, Elsewhere)) return false;
        if (Home) MoveOut(*Home, Id);
        return true;
    }

    /** The cell with the most room, or the one at Near while that has a free home. */
    int32 FindHome(FPlace& Place, int32 Near = INDEX_NONE) {
        if (Near != INDEX_NONE && Place.Free[Near] > 0) return Near;
        const int32 Most = FMath::Max(Place.Free);
        TArray<int32> Roomy;
        for (int32 Index = 0; Index < Place.Free.Num(); ++Index) {
            if (Place.Free[Index] == Most) Roomy.Add(Index);
        }
        return Roomy[Place.Town.Random.RandHelper(Roomy.Num())];
    }

    static FMythicCellCoord FindWork(const FPlace& Place, const FMythicCellCoord& Home, uint32 Seed) {
        const FMythicCellCoord Nearby(Home.X + static_cast<int32>((Seed >> 4) % 3) - 1, Home.Y + static_cast<int32>((Seed >> 8) % 3) - 1);
        return Place.Data.RasterizedCells.Contains(Nearby) ? Nearby : Home;
    }

    /** Whole residents that a faction could still take from its people outside the towns. */
    bool HasPeopleOutside(FMythicFactionId Faction) const {
        const auto* Row = Factions.Find(Faction);
        if (!Row) return false;
        // Whoever settled since the last publication still counts as living outside.
        const int32 OnTheirWay = FMath::Max(0, People.GetResidentCount(Faction) - Row->Residents);
        return Row->Unsettled >= static_cast<double>(OnTheirWay + 1) * Rates.PeoplePerResident;
    }

    bool Settle(FPlace& Place, EMythicTownChange Change, const FMythicEntityId& Parent = {}) {
        if (!Parent.IsValid() && !HasPeopleOutside(Place.Governor)) return false;
        const auto& Cells = Place.Data.RasterizedCells;
        const int32 Home = FindHome(Place, Parent.IsValid() ? Cells.IndexOfByKey(People.FindResident(Parent)->HomeCell) : INDEX_NONE);
        FMythicNpcSpawnRequest Request;
        Request.Purpose = Place.Data.bIsHostileCamp ? EMythicNpcPurpose::HostileCamp : EMythicNpcPurpose::Resident;
        if (!Place.Data.bIsHostileCamp) Request.SourceFaction = Place.Governor;
        Request.Cell = Cells[Home];
        Request.SettlementEconomy = Place.Data.Economy;
        MythicNpcSpawner::FSpawnPlan Plan;
        if (!MythicNpcSpawner::Resolve(Living, Request, Plan)) return false;
        if (Change == EMythicTownChange::Garrisoned) KeepFighters(Plan);
        FMythicNpcSpawn Row;
        if (!MythicNpcSpawner::PrepareSpawn(Living, Request, Plan, Row)) return false;
        const auto Id = Row.Identity.GetEntityId();
        auto Resident = Row.MakeResident();
        Resident.WorkCell = FindWork(Place, Request.Cell, Row.Identity.GetNameSeed());
        // A child enters the list of residents once it is old enough to work.
        if (Parent.IsValid()) Resident.DemographicFlags = FMythicNPCGenerator::WithAgeGroup(Resident.DemographicFlags, 1);
        if (!Living.RegisterResident(Id, MoveTemp(Resident), Parent)) {
            Living.TryRetireEntityIdentity(Id);
            return false;
        }
        --Place.Free[Home];
        Place.People.Add(Id);
        Note(Place, Id, Change);
        return true;
    }

    void SettleOwed(FPlace& Place, int32& Owed, EMythicTownChange Change) {
        while (Owed > 0 && Budget > 0) {
            --Budget;
            if (Settle(Place, Change)) {
                --Owed;
                continue;
            }
            // Those who just changed sides look like settlers until the simulation counts them, so the rest waits for that count.
            const auto* Row = Factions.Find(Place.Governor);
            if (!Row || Row->Residents == People.GetResidentCount(Place.Governor)) Owed = 0;
            return;
        }
    }

    void KeepFighters(MythicNpcSpawner::FSpawnPlan& Plan) const {
        TArray<MythicNpcSpawner::FSpawnPlan::FCandidate> Fighters;
        float Start = 0.f;
        float Total = 0.f;
        for (const auto& Candidate : Plan.Candidates) {
            const float Weight = Candidate.End - Start;
            Start = Candidate.End;
            if (Roles.Find(Candidate.Role)->CanFight()) Fighters.Add({Total += Weight, Candidate.Role});
        }
        Plan.Candidates = MoveTemp(Fighters);
    }

    void SwitchSides(const FMythicEntityId& Id, FMythicFactionId Faction) {
        const auto Old = People.FindResident(Id)->Faction;
        if (!People.SetResidentFaction(Id, Faction)) return;
        Fabric.QueueResidents(Old, -1, false, Id);
        Fabric.QueueResidents(Faction, 1, false, Id);
    }

    void UpdateBody(const FMythicEntityId& Id) const {
        auto* Census = World.GetSubsystem<UMythicPopulationCensusSubsystem>();
        auto& Manager = World.GetSubsystemChecked<UMassEntitySubsystem>()->GetMutableEntityManager();
        const auto Body = Census ? Census->FindBody(Id) : FMassEntityHandle();
        if (!Manager.IsEntityActive(Body)) return;
        MythicNpcSpawner::FollowResident(Manager, Body, *People.FindResident(Id));
        // Guard posts are counted by faction, and a placed shopkeeper or guard serves their post for one.
        Census->SyncEntity(Manager, Body);
        if (auto* Placed = Living.GetDesignerSpawnerRegistry()) Placed->NotifyDuty(Id);
    }

    void ChangeSides(FPlace& Place, const FMythicEntityId& Id) {
        SwitchSides(Id, Place.Governor);
        UpdateBody(Id);
        Note(Place, Id, EMythicTownChange::ChangedSides, TAG_LIVINGWORLD_CAUSE_CONQUEST);
    }

    /** Id and the relatives in the same town. */
    TArray<FMythicEntityId> FindHousehold(const FPlace& Place, const FMythicEntityId& Id) const {
        TArray<FMythicEntityId> Household{Id};
        for (const auto& Tie : Living.GetSocialGraph()->Outgoing(Id)) {
            if (Tie.Relation == EMythicSocialRelation::Family && Place.People.Contains(Tie.Target) && !IsCompanion(Tie.Target)
                && !People.FindIdentityRecord(Tie.Target)->IsPlaced()) Household.Add(Tie.Target);
        }
        return Household;
    }

    /** From one for the same faction down to nothing for a neutral one. Negative where Faction is not welcome. */
    float FindWelcome(FMythicFactionId Faction, FMythicFactionId Host) const {
        if (Faction == Host) return 1.f;
        switch (Living.GetFactionDatabase()->GetRelationship(Faction, Host)) {
        case EMythicFactionRelation::Allied: return Rules.AlliedShare;
        case EMythicFactionRelation::Friendly: return Rules.FriendlyShare;
        case EMythicFactionRelation::Neutral: return 0.f;
        default: return -1.f;
        }
    }

    FPlace* FindRefuge(const FPlace& Place, TConstArrayView<FMythicEntityId> Group, FGameplayTag Cause) {
        const auto Faction = People.FindResident(Group[0])->Faction;
        const bool bHungry = Cause == TAG_LIVINGWORLD_CAUSE_HUNGER;
        FPlace* Best = nullptr;
        float BestScore = 0.f;
        for (auto& Other : Places) {
            if (&Other == &Place || !Other.Rule || Other.Data.bIsHostileCamp || !Other.Town.bFounded
                || (bHungry ? Other.Food < Rates.MigrationFoodThreshold : Other.Governor == Place.Governor)) continue;
            const int32 Room = Other.Homes + FMath::RoundToInt32(Other.Homes * Rules.RefugeRoom) - Other.People.Num();
            const float Welcome = FindWelcome(Faction, Other.Governor);
            if (Room < Group.Num() || Welcome < 0.f) continue;
            int32 Relatives = 0;
            for (const auto& Tie : Living.GetSocialGraph()->Outgoing(Group[0])) {
                Relatives += Tie.Relation == EMythicSocialRelation::Family && Other.People.Contains(Tie.Target);
            }
            const FVector2D Way(Other.Data.CenterCell.X - Place.Data.CenterCell.X, Other.Data.CenterCell.Y - Place.Data.CenterCell.Y);
            const float Kilometers = static_cast<float>(Way.Size() * CellSize / 100000.);
            const float Score = Relatives * Rules.KinWeight + Other.Food * Rules.FoodWeight + Welcome * Rules.AllegianceWeight
                - Kilometers * Rules.CostPerKilometer;
            if (Best && Score <= BestScore) continue;
            Best = &Other;
            BestScore = Score;
        }
        return Best;
    }

    /** False when no town takes them, and then they stay. */
    bool Leave(FPlace& Place, TConstArrayView<FMythicEntityId> Group, FGameplayTag Cause) {
        auto* Refuge = FindRefuge(Place, Group, Cause);
        if (!Refuge) return false;
        int32 Home = INDEX_NONE;
        for (const auto& Id : Group) {
            Note(Place, Id, EMythicTownChange::MovedAway, Cause, Refuge);
            Note(*Refuge, Id, EMythicTownChange::MovedIn, Cause, &Place);
            MoveOut(Place, Id);
            Home = FindHome(*Refuge, Home);
            const auto& Cell = Refuge->Data.RasterizedCells[Home];
            People.MoveResident(Id, Cell, FindWork(*Refuge, Cell, People.FindIdentityRecord(Id)->NameSeed));
            --Refuge->Free[Home];
            Refuge->People.Add(Id);
            Fabric.QueueDeparture(Id);
            SwitchSides(Id, Refuge->Governor);
            UpdateBody(Id);
        }
        Budget -= Group.Num() - 1;
        return true;
    }

    /** Decides who dies, resists, flees or changes sides, as the rules of both factions say. */
    void Conquer(FPlace& Place) {
        auto& Town = Place.Town;
        const auto Loser = Town.Governor;
        const auto* Lost = Factions.Find(Loser);
        Town.Governor = Place.Governor;
        Town.Fates.Reset();
        Town.Garrison = 0;
        TArray<FMythicEntityId> Subjects;
        for (const auto& Id : Place.People) {
            if (People.FindResident(Id)->Faction != Place.Governor && !IsCompanion(Id)) Subjects.Add(Id);
        }
        for (int32 Index = Subjects.Num() - 1; Index > 0; --Index) Subjects.Swap(Index, Town.Random.RandHelper(Index + 1));

        // Nobody conquers people who split off by themselves or whose faction is gone.
        const bool bTaken = Lost && Lost->bAlive && Place.Rule->Parent != Loser;
        int32 Killed = 0;
        int32 Resisting = 0;
        int32 Fleeing = 0;
        if (bTaken) {
            Algo::StableSortBy(Subjects, [&](const auto& Id) { return !CanFight(*People.FindResident(Id)); });
            Killed = FMath::RoundToInt32(Subjects.Num() * Place.Rule->Conquest.Killed);
            Resisting = FMath::RoundToInt32(Subjects.Num() * Lost->Conquest.Resist);
            Fleeing = FMath::RoundToInt32(Subjects.Num() * Lost->Conquest.Flee);
            Town.Garrison = FMath::RoundToInt32(Place.Homes * Place.Rule->Conquest.Garrison);
        }
        for (int32 Index = 0; Index < Subjects.Num(); ++Index) {
            const auto& Id = Subjects[Index];
            if (Index < Killed + Resisting) {
                Town.Fates.Add(Id, Index < Killed ? EMythicConquestFate::Die : EMythicConquestFate::Resist);
            } else if (!Town.Fates.Contains(Id)) {
                const bool bFlees = Fleeing > 0 && !People.FindIdentityRecord(Id)->IsPlaced();
                if (bFlees) {
                    for (const auto& Relative : FindHousehold(Place, Id)) {
                        if (Town.Fates.Contains(Relative) || Subjects.Find(Relative) < Killed + Resisting) continue;
                        Town.Fates.Add(Relative, EMythicConquestFate::Flee);
                        --Fleeing;
                    }
                } else {
                    Town.Fates.Add(Id, EMythicConquestFate::ChangeSides);
                }
            }
        }
    }

    void MeetFates(FPlace& Place) {
        auto& Fates = Place.Town.Fates;
        while (Budget > 0 && !Fates.IsEmpty()) {
            const TPair<FMythicEntityId, EMythicConquestFate> Next = *Fates.CreateConstIterator();
            const auto& [Id, Fate] = Next;
            Fates.Remove(Id);
            if (!Place.People.Contains(Id) || People.FindResident(Id)->Faction == Place.Governor) continue;
            --Budget;
            switch (Fate) {
            case EMythicConquestFate::Die:
                Kill(Id, TAG_LIVINGWORLD_CAUSE_CONQUEST);
                break;
            case EMythicConquestFate::Resist:
                Fabric.QueueDeparture(Id);
                Note(Place, Id, EMythicTownChange::Resisting, TAG_LIVINGWORLD_CAUSE_CONQUEST);
                break;
            case EMythicConquestFate::Flee: {
                auto Group = FindHousehold(Place, Id);
                Group.RemoveAll([&](const auto& Relative) { return Relative != Id && Fates.FindRef(Relative) != EMythicConquestFate::Flee; });
                for (const auto& Relative : Group) Fates.Remove(Relative);
                if (Leave(Place, Group, TAG_LIVINGWORLD_CAUSE_CONQUEST)) break;
                for (const auto& Relative : Group) ChangeSides(Place, Relative);
                break;
            }
            default:
                ChangeSides(Place, Id);
            }
        }
    }

    /** People of a faction that is gone belong to whoever governs their town. */
    void JoinRulers(FPlace& Place) {
        for (const auto& Id : Place.People) {
            const auto* Row = Factions.Find(People.FindResident(Id)->Faction);
            if (Budget <= 0) return;
            if (!Row || Row->bAlive || IsCompanion(Id)) continue;
            --Budget;
            ChangeSides(Place, Id);
        }
    }

    void FindShopkeepers(FPlace& Place) {
        for (const auto& Shop : Place.Data.Shops) {
            const auto* Keeper = Place.People.FindByPredicate([&](const auto& Id) {
                const auto& Person = *People.FindResident(Id);
                return Person.Faction == Place.Governor && UMythicSettlementRegistry::CanClaimShop(Shop, Person.RoleTag)
                    && !Settlements.ReferencesEntityIdentity(Id);
            });
            if (Keeper) Fabric.QueueShopClaim(Place.Id, *Keeper, People.FindResident(*Keeper)->RoleTag);
        }
    }

    /** The town of a raided faction that lies closest to the raiders and still has people of that faction. */
    FPlace* FindRaidedTown(FMythicFactionId Faction, FMythicFactionId Raider) {
        FPlace* Best = nullptr;
        double Closest = 0.;
        for (auto& Place : Places) {
            if (!Place.People.ContainsByPredicate([&](const auto& Id) { return People.FindResident(Id)->Faction == Faction && !IsCompanion(Id); })) continue;
            double Distance = MAX_dbl;
            for (const auto& Camp : Places) {
                if (Camp.Governor != Raider) continue;
                const FVector2D Way(Camp.Data.CenterCell.X - Place.Data.CenterCell.X, Camp.Data.CenterCell.Y - Place.Data.CenterCell.Y);
                Distance = FMath::Min(Distance, Way.SizeSquared());
            }
            if (Best && Distance >= Closest) continue;
            Best = &Place;
            Closest = Distance;
        }
        return Best;
    }

    void AnswerRaids() {
        for (int32 Index = 0; Index < Factions.Rows.Num(); ++Index) {
            const auto& Row = Factions.Rows[Index];
            const FMythicFactionId Faction{static_cast<uint8>(Index)};
            if (Row.RaidToll == Life.State.AnsweredRaids.FindRef(Faction)) continue;
            auto& Answered = Life.State.AnsweredRaids.FindOrAdd(Faction);
            while (Answered != Row.RaidToll && Budget > 0) {
                auto* Place = FindRaidedTown(Faction, Row.Raider);
                if (!Place) {
                    Answered = Row.RaidToll;
                    break;
                }
                // Those who can fight stand in the way first.
                auto Id = Pick(*Place, [&](const auto& Person, const auto&) { return Person.Faction == Faction && CanFight(Person); });
                if (!Id.IsValid()) Id = Pick(*Place, [&](const auto& Person, const auto&) { return Person.Faction == Faction; });
                Kill(Id, TAG_LIVINGWORLD_CAUSE_RAID);
                ++Answered;
                --Budget;
            }
        }
    }

    void AnswerAssassins() {
        for (int32 Index = 0; Index < Factions.Rows.Num(); ++Index) {
            const auto& Leader = Factions.Rows[Index].Marked;
            if (!Leader.IsValid() || People.IsPermaDead(Leader)) continue;
            const auto* Seat = Places.FindByPredicate([&](const auto& Place) { return Place.Governor.Index == Index; });
            Kill(Leader, TAG_LIVINGWORLD_CAUSE_ASSASSINATION, Seat ? Seat->Data.CenterCell : FMythicCellCoord());
        }
    }

    UMythicTownLife& Life;
    UMythicLivingWorldSubsystem& Living;
    UWorld& World;
    UMythicPersistentNPCRegistry& People;
    const UMythicSettlementRegistry& Settlements;
    UMythicCausalFabric& Fabric;
    const MythicNpcSpawner::FRoleCatalog& Roles;
    const UMythicPartySubsystem* Party;
    const UMythicSettlementRegistry::FReadScope Towns;
    const UMythicFactionDatabase::FReadScope Factions;
    const FMythicWorldSimDemographicsConfig& Rates;
    const FMythicTownLifeConfig& Rules;
    const double CellSize;
    const double Now;
    int32 Budget;
    TArray<FPlace> Places;
};

void UMythicTownLife::Step(int32 Budget, double Now) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicTownLife_Step);
    check(IsInGameThread());
    const double Days = State.LastStep < 0. ? 0. : FMath::Max(0., Now - State.LastStep) / GetDefault<UMythicClockSettings>()->DayLengthSeconds;
    State.LastStep = Now;
    if (Living->GetSettlementRegistry()->GetActiveIds().IsEmpty()) return;
    FStep(*this, Budget, Now).Run(Days);
}

void UMythicTownLife::Write(FTown& Town, FEntry Entry) {
    ++Town.Totals[static_cast<int32>(Entry.Change)];
    Town.Book.Add(MoveTemp(Entry));
    const int32 Extra = Town.Book.Num() - UMythicWorldSimulationSettings::Get().TownLife.ListedChanges;
    if (Extra > 0) Town.Book.RemoveAt(0, Extra);
}

void UMythicTownLife::NoteDeath(const FMythicEntityId& Id, FGameplayTag Cause, double Now) {
    const auto* Resident = Living->GetPersistentNPCRegistry()->FindResident(Id);
    const auto* Settlement = Resident ? Living->GetSettlementRegistry()->GetSettlementAtCell(Resident->HomeCell) : nullptr;
    auto* Town = Settlement ? State.Towns.Find(FStep::KeyOf(*Settlement)) : nullptr;
    if (Town) Write(*Town, {Now, Resident->Name, EMythicTownChange::Died, Cause, FString()});
}

const UMythicTownLife::FTown* UMythicTownLife::Find(int32 SettlementId) const {
    const auto* Settlement = Living->GetSettlementRegistry()->GetSettlementData(SettlementId);
    return Settlement ? State.Towns.Find(FStep::KeyOf(*Settlement)) : nullptr;
}

TArray<FString> UMythicTownLife::Describe(int32 SettlementId) const {
    const auto* Town = Find(SettlementId);
    if (!Town) return {};
    const auto& Settlement = *Living->GetSettlementRegistry()->GetSettlementData(SettlementId);
    const auto& People = *Living->GetPersistentNPCRegistry();
    const UMythicFactionDatabase::FReadScope Factions(*Living->GetFactionDatabase());
    TMap<FMythicFactionId, int32> Sides;
    int32 Count = 0;
    for (const auto& Cell : Settlement.RasterizedCells) {
        for (const auto& Id : People.FindResidentsAtHome(Cell)) {
            const auto Side = People.FindResident(Id)->Faction;
            if (!Side.IsValid()) continue;
            ++Sides.FindOrAdd(Side);
            ++Count;
        }
    }
    TArray<FString> Shares;
    for (const auto& [Side, Share] : Sides) {
        const auto* Row = Factions.Find(Side);
        Shares.Add(FString::Printf(TEXT("%s %d"), Row ? *Row->DisplayName.ToString() : TEXT("unknown"), Share));
    }
    TArray<FString> Lines;
    Lines.Add(FString::Printf(TEXT("%s: %d people in %d homes (%s), %d still to answer the conquest"), *Settlement.DisplayName.ToString(),
        Count, Settlement.CountHomes(Living->GetTerritoryGrid()->GetCellSize()), *FString::Join(Shares, TEXT(", ")), Town->Fates.Num()));
    const auto Total = [Town](EMythicTownChange Change) { return Town->Totals[static_cast<int32>(Change)]; };
    Lines.Add(FString::Printf(TEXT("Since the start: %u settled, %u born, %u garrisoned, %u moved in, %u moved away, %u changed sides, %u resisted, %u died"),
        Total(EMythicTownChange::Settled), Total(EMythicTownChange::Born), Total(EMythicTownChange::Garrisoned),
        Total(EMythicTownChange::MovedIn), Total(EMythicTownChange::MovedAway), Total(EMythicTownChange::ChangedSides),
        Total(EMythicTownChange::Resisting), Total(EMythicTownChange::Died)));
    const double DayLength = GetDefault<UMythicClockSettings>()->DayLengthSeconds;
    for (const auto& Entry : Town->Book) {
        FString What;
        switch (Entry.Change) {
        case EMythicTownChange::Settled: What = TEXT("settled here"); break;
        case EMythicTownChange::Born: What = TEXT("grew up here"); break;
        case EMythicTownChange::Garrisoned: What = TEXT("came with the new rulers"); break;
        case EMythicTownChange::MovedIn: What = TEXT("moved here from ") + Entry.Town; break;
        case EMythicTownChange::MovedAway: What = TEXT("moved to ") + Entry.Town; break;
        case EMythicTownChange::ChangedSides: What = TEXT("changed sides"); break;
        case EMythicTownChange::Resisting: What = TEXT("resists the new rulers"); break;
        default: What = TEXT("died");
        }
        const FString Reason = Entry.Cause.IsValid() ? FName::NameToDisplayString(Entry.Cause.GetTagLeafName().ToString(), false).ToLower()
            : Entry.Change == EMythicTownChange::Died ? FString(TEXT("killed")) : FString();
        Lines.Add(FString::Printf(TEXT("Day %d: %s %s%s"), FMythicCemeteryRules::WorldDayForSeconds(Entry.Time, DayLength), *Entry.Name, *What,
            Reason.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" (%s)"), *Reason)));
    }
    return Lines;
}

void UMythicTownLife::SerializeCheckpoint(FArchive& Ar, FCheckpoint& Pending) {
    int32 Version = SaveVersion;
    Ar << Version << Pending.LastStep;
    if (Version != SaveVersion || !FMath::IsFinite(Pending.LastStep)) {
        Ar.SetError();
        return;
    }
    TArray<TPair<FMythicFactionId, uint32>> Raids = Pending.AnsweredRaids.Array();
    MythicArchive::VisitRows(Ar, Raids, sizeof(uint8) + sizeof(uint32), [&Ar](auto& Row) { Ar << Row.Key.Index << Row.Value; });

    TArray<TPair<FKey, FTown>> Towns = Pending.Towns.Array();
    // A place, a flag, a governor and the counters.
    constexpr int64 MinimumTownBytes = 2 * sizeof(int32) + 2 * sizeof(uint8) + sizeof(FTown::Owed) + sizeof(FTown::Totals);
    MythicArchive::VisitRows(Ar, Towns, MinimumTownBytes, [&Ar](auto& Row) {
        auto& [Key, Town] = Row;
        uint8 bFounded = Town.bFounded;
        int32 Seed = Town.Random.GetCurrentSeed();
        Ar << Key.Center.X << Key.Center.Y;
        MythicArchive::VisitTag(Ar, Key.Settlement);
        Ar << bFounded << Town.Governor.Index << Town.Founders << Town.Garrison << Seed;
        for (double& Owed : Town.Owed) {
            Ar << Owed;
            if (!FMath::IsFinite(Owed)) Ar.SetError();
        }
        for (uint32& Total : Town.Totals) Ar << Total;
        TArray<TPair<FMythicEntityId, EMythicConquestFate>> Fates = Town.Fates.Array();
        MythicArchive::VisitRows(Ar, Fates, sizeof(FGuid) + sizeof(uint8), [&Ar](auto& Fate) {
            Fate.Key.SerializeAuthority(Ar);
            Ar << Fate.Value;
            if (!Fate.Key.IsValid() || Fate.Value >= EMythicConquestFate::COUNT) Ar.SetError();
        });
        MythicArchive::VisitRows(Ar, Town.Book, sizeof(double) + sizeof(uint8), [&Ar](FEntry& Entry) {
            Ar << Entry.Time << Entry.Name << Entry.Change << Entry.Town;
            MythicArchive::VisitTag(Ar, Entry.Cause);
            if (!FMath::IsFinite(Entry.Time) || Entry.Change >= EMythicTownChange::COUNT) Ar.SetError();
        });
        if (bFounded > 1 || Town.Founders < 0 || Town.Garrison < 0) Ar.SetError();
        if (!Ar.IsLoading()) return;
        Town.bFounded = bFounded != 0;
        Town.Random.Initialize(Seed);
        for (const auto& Fate : Fates) Town.Fates.Add(Fate);
    });
    if (!Ar.IsLoading() || Ar.IsError()) return;
    for (const auto& Raid : Raids) Pending.AnsweredRaids.Add(Raid);
    for (auto& Town : Towns) Pending.Towns.Add(MoveTemp(Town));
}
