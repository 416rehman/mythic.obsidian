#include "Mass/Processors/MythicNpcFightProcessor.h"

#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "AI/Party/PartySubsystem.h"
#include "Algo/Sort.h"
#include "Async/ParallelFor.h"
#include "Debug/MythicLivingWorldDecisionHistory.h"
#include "GAS/Life/MythicLifeComponent.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "GAS/MythicTagComponent.h"
#include "GameFramework/Character.h"
#include "GameFramework/Pawn.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/MythicNpcBlocks.h"
#include "Mass/Processors/MythicNpcPathProcessor.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommonFragments.h"
#include "MassEntityView.h"
#include "MassEntitySubsystem.h"
#include "MassExecutionContext.h"
#include "MassMovementFragments.h"
#include "MassNavigationFragments.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Replication/MythicMassViewers.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicDecisionSettings.h"
#include "Settings/MythicIdentitySettings.h"
#include "Settings/MythicPopulationSettings.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "Stats/MythicTags_Stats.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/EnvironmentController/MythicEnvironmentSubsystem.h"
#include "World/LivingWorld/Acquaintance/MythicAcquaintanceComponent.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/Relations/MythicRegard.h"
#include "World/LivingWorld/Relations/MythicReputation.h"
#include "World/LivingWorld/Social/SocialGraph.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Senses/MythicSenses.h"
#include "World/LivingWorld/Senses/MythicSigns.h"
#include "World/LivingWorld/Senses/MythicTags_Senses.h"
#include "World/LivingWorld/Social/MythicPeople.h"

#include <atomic>

namespace {
using EReaction = EMythicEncounterMode;

struct FDecision {
    int32 Target = INDEX_NONE;
    EReaction Mood = EReaction::Idle;
    float Score = 0.f;
    double Distance = TNumericLimits<double>::Max();
    /** True when it is about somebody else who is attacked. */
    bool bStandsBy = false;

    bool operator<(const FDecision& Other) const {
        if (Score != Other.Score) return Score > Other.Score;
        if (Distance != Other.Distance) return Distance < Other.Distance;
        return Target < Other.Target;
    }

    bool Retreats() const { return Mood == EReaction::Avoid || Mood == EReaction::Flee; }
    bool Fights() const { return Mood != EReaction::Idle && Mood != EReaction::Watch && !Retreats(); }
};

/** Something that an NPC noticed without seeing who it was. */
struct FHunch {
    FMythicEntityId Maker;
    /** Unset for nothing at all. */
    FGameplayTag What;
    FVector Spot = FVector::ZeroVector;
    float Urgency = 0.f;
};

struct FObserver {
    FMythicEntityId Focus;
    FVector Anchor = FVector::ZeroVector;
    FMythicViewpoint View;
    float Pursuit = 0.f;
    float Temperament = 0.f;
    float Pressure = 0.f;
    float Aggression = 0.f;
    float HuntDrive = 0.f;
    float Nerve = 0.f;
    EReaction PreviousMode = EReaction::Idle;
    bool bOrdered = false;
    bool bMerciless = false;
    bool bCanAttack = false;
    FMythicEncounterBias Bias;
    bool bInPursuitRange = false;
    int32 FactionPolicy = INDEX_NONE;
    bool bOfficer = false;
    float HomeRadius = 0.f;
    FDecision Choice;
    FHunch Hunch;
};

struct FOpponent {
    FMythicStrikeTarget Handle;
    FPrimaryAssetId Definition;
    FMythicKindId Kind;
    FMythicCombatCapsule Bounds;
    FVector Forward;
    FVector Velocity;
    float Strength;
    float Readiness = 1.f;
    FMythicFactionId Faction;
    FMythicEntityId Pursuing;
    uint64 Pack = 0;
    uint32 Group = 0;
    int32 Party = INDEX_NONE;
    bool bYoung = false;
    bool bProtecting = false;
    bool bShowsFire = false;
    /** Strength of the friends nearby who fight for them against anybody. */
    float Support = 0.f;
    /** Strength of the others of their side nearby, who stay out of a quarrel among their own. */
    float SideSupport = 0.f;
    double SupportArea = 0.;
    int32 FactionSlot = INDEX_NONE;
    /** Unset until somebody acts on this row. False for one that died or went away since the ranking. */
    TOptional<bool> bStands;
    FVector Face = FVector::ZeroVector;
    float Concealment = 0.f;
    float Noise = 0.f;
    bool bCrouched = false;
    /** The actor of a player, whose own body never hides them. Zero for everybody else. */
    uint32 Body = 0;
    FMythicPresence Presence;
    /** Whom they gave up to, with the side and the party of the winner. */
    FMythicEntityId Victor;
    FMythicFactionId VictorSide;
    int32 VictorParty = INDEX_NONE;

    bool GaveUpTo(const FOpponent& Other) const {
        return Victor.IsValid() && (Victor == Other.Handle.Id || (VictorSide.IsValid() && VictorSide == Other.Faction)
            || (VictorParty != INDEX_NONE && VictorParty == Other.Party));
    }

    bool SharesPack(const FOpponent& Other) const {
        return Pack && Pack == Other.Pack && Kind == Other.Kind;
    }

    bool SharesGroup(const FOpponent& Other) const {
        return (Group && Group == Other.Group) || (Party != INDEX_NONE && Party == Other.Party);
    }
};

}

struct FMythicNpcNeighbourhood {
    /** Where the state of one NPC lies in memory, for as long as an update lasts. */
    struct FReading {
        const FMythicNpcFightFragment* Fight = nullptr;
        const FMythicNpcAgentFragment* Route = nullptr;
        const FMythicHabitatFragment* Kind = nullptr;
        const FMythicIdentityFragment* Identity = nullptr;
        bool bDecides = false;
    };

    struct FPreferences {
        FMythicEncounterBias Bias;
        const FMythicSenses* Senses = &FMythicSensesConfig::Get().Ordinary;
        double Cosine = -1.;
        int32 FactionPolicy = INDEX_NONE;
        bool bOfficer = false;
    };
    /** Kind, role, assignment and faction. */
    using FPreferenceKey = TTuple<FGameplayTag, FGameplayTag, FGameplayTag, FMythicFactionId>;

    /** What the shared lists are made from. It is small and in one piece, so reading what other threads wrote stays cheap. */
    struct FPlace {
        FIntPoint Cell = FIntPoint::ZeroValue;
        uint32 IdHash = 0;
        FMythicFactionId Faction;
        int32 FactionSlot = INDEX_NONE;
        /** False for a row that nobody who can take part in a fight has filled in. The rest of such a row is from an earlier decision. */
        bool bFilled = false;
        /** True for the first of its kind, whose preferences nobody has read yet. */
        bool bNewKind = false;
    };

    TArray<FPlace> Places;
    /** Only filled in for the first of a kind. */
    TArray<FReading> Readings;
    TArray<FOpponent> Rows;
    TArray<FObserver> Observers;
    FHashTable ById;
    TArray<FMythicFactionId> Factions;
    /** Each faction with an assignment of its members. */
    TArray<TPair<FMythicFactionId, FGameplayTag>> FactionPolicies;
    TArray<FMythicRegard> Standing;
    /** One player of each party. */
    TArray<FMythicEntityId, TInlineAllocator<4>> Parties;
    /** How well each NPC knows a player who dealt with it. */
    TMap<FIntPoint, float> Memories;
    /** What each row feels about everybody it has a tie to. */
    TArray<TArray<TPair<FMythicEntityId, float>, TInlineAllocator<8>>> Bonds;
    /** Everybody seen before is in here, so threads can look these up without adding to them. */
    TMap<FPreferenceKey, FPreferences> Preferences;
    /** The time of day, season and weather that Preferences are for. */
    FGameplayTagContainer Conditions;
    FHashTable ByCell;
    double CellSize = 0.;

    /** Light and weather while everybody looks around. */
    FMythicAir Air;
    TArray<FMythicNoise> Noises;
    /** The kind that knows sides and strangers. */
    FMythicKindId People;
    float BestHearing = 0.f;
    float FarthestSight = 0.f;
    float LoudestSteps = 0.f;
    const FMythicSignRule* Glimpse = nullptr;
    const FMythicSignRule* Step = nullptr;

    struct FWatcher {
        int32 Player = INDEX_NONE;
        int32 Npc = INDEX_NONE;
        /** False for somebody who only sees that there is something. */
        bool bSees = false;
    };
    /** Whoever noticed a player that sneaks, sorted by player. */
    TArray<FWatcher> Watchers;

    /** Makes room for Slots rows that threads fill in. */
    void Reset(double Size, const UMythicLivingWorldSubsystem& Living, int32 Slots = 0) {
        CellSize = Size;
        Places.Reset();
        Places.SetNum(Slots, EAllowShrinking::No);
        Readings.SetNum(Slots, EAllowShrinking::No);
        Rows.SetNum(Slots, EAllowShrinking::No);
        Observers.SetNum(Slots, EAllowShrinking::No);
        ById.Clear();
        ByCell.Clear();
        Factions.Reset();
        Standing.Reset();
        Parties.Reset();
        Memories.Reset();
        FGameplayTagContainer Current;
        if (const auto* Sky = Living.GetWorld()->GetSubsystem<UMythicEnvironmentSubsystem>()) {
            Current.AddTag(Sky->GetDayTimeTag());
            Current.AddTag(Sky->GetSeasonTag());
            Current.AddTag(Sky->GetWeather());
        }
        // Designers change settings and roles in the editor only.
        if (!GIsEditor && Current == Conditions) return;
        Conditions = MoveTemp(Current);
        FactionPolicies.Reset();
        for (auto& [Key, Known] : Preferences) Known = ReadPreferences(Living, Key);
    }

    static FPreferenceKey KeyFor(const FMythicIdentityFragment& Identity) {
        return MakeTuple(Identity.GetKindTag(), Identity.GetRoleTag(), Identity.GetAssignment(), Identity.GetFaction());
    }

    FPreferences ReadPreferences(const UMythicLivingWorldSubsystem& Living, const FPreferenceKey& Key) {
        const auto& [KindTag, Role, Assignment, Faction] = Key;
        FPreferences Result;
        if (const auto* Kind = Living.FindKind(KindTag)) {
            const auto* Job = Living.GetRoleCatalog().FindAssignment(Assignment);
            Result.Senses = Job ? &Job->Senses : &Kind->Body.Senses;
            Result.Cosine = Job ? Job->GetViewCosine() : Kind->Body.GetViewCosine();
            Result.Bias = UMythicDecisionSettings::Get().EncounterBias(KindTag, Role,
                Job ? Job->Traits : Kind->Traits, Conditions);
        }
        if (Faction.IsValid()) Result.FactionPolicy = FactionPolicies.AddUnique({Faction, Assignment});
        const auto* Trade = Living.GetRoleCatalog().Find(Role);
        Result.bOfficer = Trade && Trade->IsMilitary();
        return Result;
    }

    void Apply(int32 Index, const FPreferences& Known) {
        auto& Scan = Observers[Index];
        Scan.Bias = Known.Bias;
        Scan.View.Senses = Known.Senses;
        Scan.View.Cosine = Known.Cosine;
        Scan.FactionPolicy = Known.FactionPolicy;
        Scan.bOfficer = Known.bOfficer;
    }

    FObserver& Configure(int32 Index, const UMythicLivingWorldSubsystem& Living, const FMythicIdentityFragment& Identity) {
        const auto Key = KeyFor(Identity);
        const auto* Known = Preferences.Find(Key);
        if (!Known) Known = &Preferences.Add(Key, ReadPreferences(Living, Key));
        Apply(Index, *Known);
        return Observers[Index];
    }

    void CaptureRelations(const UMythicLivingWorldSubsystem& Living) {
        const auto* Database = Living.GetFactionDatabase();
        // Two members of one faction may weigh the same opponent differently.
        const int32 Width = FactionPolicies.Num();
        Standing.SetNumZeroed((Factions.Num() + 1) * Width);
        if (Database) {
            const UMythicFactionDatabase::FReadScope Snapshot(*Database);
            for (int32 i = 0; i < Width; ++i) {
                const auto& Policy = FactionPolicies[i];
                const auto* Job = Living.GetRoleCatalog().FindAssignment(Policy.Value);
                Standing[Factions.Num() * Width + i] = Database->RegardBetween(Policy.Key, {}, Job);
                for (int32 j = 0; j < Factions.Num(); ++j) {
                    Standing[j * Width + i] = Database->RegardBetween(Policy.Key, Factions[j], Job);
                }
            }
            // Somebody who made a name for themselves is weighed on their own, not only as one of their side.
            for (const auto& [Id, Record] : Living.GetReputation()->GetPeople()) {
                const int32 Row = Record.IsEmpty() ? INDEX_NONE : Find(Id);
                if (Row != INDEX_NONE) Rows[Row].FactionSlot = AddStanding(Living, Id, Rows[Row].Faction);
            }
        }
    }

    /** What each group of observers makes of one person. INDEX_NONE when nobody observes. */
    int32 AddStanding(const UMythicLivingWorldSubsystem& Living, const FMythicEntityId& Id, FMythicFactionId Side) {
        const auto* Database = Living.GetFactionDatabase();
        if (!Database || FactionPolicies.IsEmpty()) return INDEX_NONE;
        const int32 Slot = Standing.Num() / FactionPolicies.Num();
        for (const auto& [Faction, Assignment] : FactionPolicies) {
            const auto* Job = Living.GetRoleCatalog().FindAssignment(Assignment);
            Standing.Add(Database->RegardBetween(Faction, Side, Job, Living.GetReputation()->GetStanding(Id, Faction)));
        }
        return Slot;
    }

    /** Each row can have its own thread. The ties can change before the NPCs act, so this copies them. */
    void CaptureBonds(const UMythicSocialGraph& Graph, int32 Index, double Now) {
        auto& Known = Bonds[Index];
        Known.Reset();
        const auto& Law = UMythicRelationsAndLawSettings::Get();
        for (const auto& Tie : Graph.Outgoing(Rows[Index].Handle.Id)) {
            const float Warmth = Law.BondRegard(Graph, Tie, Now);
            if (Warmth != 0.f) Known.Emplace(Tie.Target, Warmth);
        }
    }

    void CaptureStanding(const UMythicLivingWorldSubsystem& Living, const AMythicPlayerState& Player,
                         FOpponent& Other, int32 Index, double Now) {
        const UWorld* World = Player.GetWorld();
        const auto& Id = Other.Handle.Id;
        if (const auto* Company = World->GetSubsystem<UMythicPartySubsystem>()) {
            Other.Party = Parties.IndexOfByPredicate([&](const auto& Partner) { return Company->AreTogether(Partner, Id); });
            if (Other.Party == INDEX_NONE) Other.Party = Parties.Add(Id);
            for (const auto& Member : Company->PartyView(Id)) {
                const int32 Slot = Find(Member.PersistedEntityId);
                if (Slot != INDEX_NONE) Rows[Slot].Party = Other.Party;
            }
        }
        if (const auto* Known = Player.GetAcquaintanceComponent()) {
            auto Remember = [&](int32 Observer, const FMythicNpcRelation& Record) {
                const float Warmth = Known->WarmthAt(Record, Now);
                if (Warmth != 0.f) Memories.Add({Observer, Index}, Warmth / FMythicAcquaintanceRules::WarmthMax);
            };
            if (Known->GetRelationCount() > Rows.Num()) {
                for (int32 i = 0; i < Rows.Num(); ++i) {
                    if (!Places[i].bFilled) continue;
                    if (const auto* Contact = Known->FindContact(Rows[i].Handle.Id)) Remember(i, *Contact);
                }
            } else {
                for (const auto& Record : Known->GetRelations()) {
                    const int32 Observer = Find(Record.EntityId);
                    if (Observer != INDEX_NONE) Remember(Observer, Record);
                }
            }
        }
        Other.FactionSlot = AddStanding(Living, Id, {});
    }

    FMythicRegard Regard(int32 Index, int32 Target, const FOpponent& Other) const {
        const auto& Self = Rows[Index];
        FMythicRegard Result;
        const int32 Observer = Observers[Index].FactionPolicy;
        if (Self.SharesGroup(Other)) {
            Result.Faction = 1.f;
        } else if (Observer != INDEX_NONE) {
            if (Other.FactionSlot != INDEX_NONE) {
                Result = Standing[Other.FactionSlot * FactionPolicies.Num() + Observer];
            } else if (Target != INDEX_NONE) {
                Result.Faction = Standing[Factions.Num() * FactionPolicies.Num() + Observer].Faction * Observers[Target].Bias.Standing;
            }
        }
        Result.bPack = Self.SharesPack(Other);
        const bool bOfficer = Observers[Index].bOfficer;
        if (!Memories.IsEmpty()) Result.Memory = MythicRegard::Feeling(Memories.FindRef({Index, Target}), Result.Faction, bOfficer);
        const auto* Bond = Bonds[Index].FindByPredicate([&Other](const auto& Row) { return Row.Key == Other.Handle.Id; });
        if (Bond) Result.Memory += MythicRegard::Feeling(Bond->Value, Result.Faction, bOfficer);
        // People without a side only have a bad name with this faction, which is for the law to answer.
        if (!Other.Faction.IsValid()) Result.Faction = MythicRegard::Feeling(Result.Faction, Result.Faction, bOfficer);
        return Result;
    }

    FIntPoint Cell(const FVector& Location) const {
        return {FMath::FloorToInt32(Location.X / CellSize), FMath::FloorToInt32(Location.Y / CellSize)};
    }

    FPlace PlaceFor(const FOpponent& Entry) const {
        return {Cell(Entry.Bounds.Center), GetTypeHash(Entry.Handle.Id), Entry.Faction, INDEX_NONE, true};
    }

    /** Lets the others find a row that is filled in. */
    void Index(int32 Row) {
        auto& Place = Places[Row];
        ByCell.Add(GetTypeHash(Place.Cell), Row);
        ById.Add(Place.IdHash, Row);
        if (Place.Faction.IsValid()) Place.FactionSlot = Factions.AddUnique(Place.Faction);
    }

    int32 Add(FOpponent Entry) {
        Observers.AddDefaulted();
        Places.Add(PlaceFor(Entry));
        const int32 Row = Rows.Add(MoveTemp(Entry));
        Index(Row);
        Rows[Row].FactionSlot = Places[Row].FactionSlot;
        return Row;
    }

    /** False for somebody who came, or came back to life, after the ranking. */
    bool Holds(int32 Row, FMassEntityHandle Entity) const {
        return Places.IsValidIndex(Row) && Places[Row].bFilled && Rows[Row].Handle.Entity == Entity;
    }

    /** Reads the bodies that somebody chose again, because they have moved since the ranking. */
    void FollowTargets(const UWorld& World) {
        for (int32 Row = 0; Row < Rows.Num(); ++Row) {
            const int32 Chosen = Places[Row].bFilled ? Observers[Row].Choice.Target : INDEX_NONE;
            if (Chosen == INDEX_NONE) continue;
            auto& Target = Rows[Chosen];
            if (!Target.bStands) Target.bStands = Target.Handle.Resolve(World, Target.Bounds);
        }
    }

    /** What the NPC of Row chose, once FollowTargets has run. Whoever talks with a player hears them out, unless the player strikes. */
    FDecision ChoiceOf(int32 Row, bool bTalks = false) const {
        const auto& Choice = Observers[Row].Choice;
        if (Choice.Target == INDEX_NONE || !Rows[Choice.Target].bStands.Get(false)) return {};
        const auto& Other = Rows[Choice.Target];
        const bool bHearsOut = bTalks && Choice.Retreats() && Other.Body && Other.Pursuing != Rows[Row].Handle.Id;
        return bHearsOut ? FDecision() : Choice;
    }

    int32 Find(const FMythicEntityId& Id) const {
        for (uint32 i = ById.First(GetTypeHash(Id)); ById.IsValid(i); i = ById.Next(i)) {
            if (Rows[i].Handle.Id == Id) return i;
        }
        return INDEX_NONE;
    }

    template<typename F>
    void Visit(const FVector& Center, double Range, F&& Callback) const {
        const auto Min = Cell(Center - FVector(Range));
        const auto Max = Cell(Center + FVector(Range));
        for (int32 X = Min.X; X <= Max.X; ++X) {
            for (int32 Y = Min.Y; Y <= Max.Y; ++Y) {
                const FIntPoint Here(X, Y);
                for (uint32 i = ByCell.First(GetTypeHash(Here)); ByCell.IsValid(i); i = ByCell.Next(i)) {
                    if (Places[i].Cell != Here) continue;
                    const auto Distance = FVector::DistSquared(Center, Rows[i].Bounds.Center);
                    if (Distance <= FMath::Square(Range)) Callback(i, Rows[i], Distance);
                }
            }
        }
    }
};

namespace {
void GatherPlayers(UWorld& World, const UMythicLivingWorldSubsystem& Living, FMythicNpcNeighbourhood& Out, double Now) {
    const auto& Tuning = MythicEncounter::GetTuning();
    for (const auto& Viewer : FMythicMassViewers::Read(World).All()) {
        auto* Pawn = Viewer.Pawn.Get();
        if (!Viewer.bTracksBody || Viewer.bLoading || !Pawn || !Pawn->GetActorEnableCollision()) continue;
        auto* Presentation = Pawn->FindComponentByClass<UMythicEntityPresentationComponent>();
        if (!Presentation || !Presentation->GetAuthorityEntityId().IsValid()) continue;
        const FMythicEntityInstanceHandle Target(Viewer.Instance, Presentation);
        if (!Target.IsValid()) continue;
        const auto Condition = MythicEncounter::ReadCondition(*Pawn, &Living, Tuning.Utility.CapabilityExponent, Tuning);
        if (Condition.Readiness <= 0.f) continue;
        const auto Bounds = FMythicCombatCapsule::ResolveForActor(*Pawn);
        if (!Bounds.IsValid()) continue;
        const int32 Index = Out.Add({Target, Presentation->GetPublicIdentitySnapshot().PublicIdentityDefinitionId,
            Living.GetKindRelations().Find(Presentation->GetAuthorityKind()), Bounds, Pawn->GetActorForwardVector(),
            Pawn->GetVelocity(), Condition.Strength, Condition.Readiness});
        auto& Row = Out.Rows[Index];
        Row.bShowsFire = Condition.bShowsFire;
        Row.Face = Pawn->GetPawnViewLocation();
        Row.Body = Pawn->GetUniqueID();
        const auto* Body = Cast<ACharacter>(Pawn);
        Row.bCrouched = Body && Body->bIsCrouched;
        if (const auto* System = UMythicCombatComponent::Find(Pawn)) {
            Row.Concealment = System->GetStat(STAT_CONCEALMENT);
            Row.Noise = System->GetStat(STAT_NOISE);
        }
        if (const auto* Player = Pawn->GetPlayerState<AMythicPlayerState>()) {
            Out.CaptureStanding(Living, *Player, Row, Index, Now);
        }
    }
}

/** Notes whom each player attacks. Only those who were struck know that. */
void FindVictims(const MythicCombat::FIncidents& Incidents, FMythicNpcNeighbourhood& Out) {
    for (int32 Index = 0; Index < Out.Observers.Num(); ++Index) {
        const auto& Scan = Out.Observers[Index];
        if (Scan.bOrdered || !Out.Places[Index].bFilled || Scan.Focus.GetDomain() != EMythicEntityDomain::PlayerCharacter) continue;
        const int32 Attacker = Out.Find(Scan.Focus);
        const auto& Victim = Out.Rows[Index].Handle.Id;
        if (Attacker != INDEX_NONE && Incidents.HasAttacked(Scan.Focus, Victim)) Out.Rows[Attacker].Pursuing = Victim;
    }
}

/** Notes who gave up. Those who broke their word are left out, because nobody has to spare them. */
void CopyTruces(const TMap<FMythicEntityId, FMythicTruce>& Truces, FMythicNpcNeighbourhood& Out) {
    for (const auto& [Id, Truce] : Truces) {
        const int32 Row = Truce.bBroken ? INDEX_NONE : Out.Find(Id);
        if (Row == INDEX_NONE) continue;
        auto& Loser = Out.Rows[Row];
        Loser.Victor = Truce.Winner;
        Loser.VictorSide = Truce.Side;
        const int32 Winner = Out.Find(Truce.Winner);
        if (Winner != INDEX_NONE) Loser.VictorParty = Out.Rows[Winner].Party;
    }
}

FMythicEncounterCondition ReadReadiness(const UMythicLivingWorldSubsystem& Living, FMassEntityHandle Entity,
    const FMythicConditionFragment& Row, const FMythicEntityId& Id, const FMythicNpcFightFragment& Fight,
    double Now, const FMythicEncounterTuning& Tuning, UMythicNpcReplicationSubsystem* Publish) {
    const float Exponent = Tuning.Utility.CapabilityExponent;
    FMythicEncounterVitals Vitals;
    Vitals.EffectivePressure = Fight.StartingPressure;
    if (!Row.Values.Life.IsAlive()) return {0.f, 0.f, 0.f, 0.f};
    if (Row.Values.IsSet() && Row.Values.Subject == Id) {
        Vitals = Living.ReadBodyVitals(Entity, Row, Now);
        if (Publish) Publish->SetVitality(Entity, Vitals.HealthFraction);
    }
    return MythicEncounter::MakeCondition(Vitals, Exponent, Tuning);
}

void ReadIntent(FObserver& Scan, const FOpponent& Self, const FMythicNpcFightFragment& Fight,
    const FMythicNpcAgentFragment& Route, const FMythicHabitatFragment* Kind, const UMythicLivingWorldSubsystem& Living,
    double Now) {
    if (Now < Fight.RememberUntil) {
        Scan.Focus = Fight.Focus;
        Scan.bOrdered = Fight.bOrdered;
    }
    Scan.bCanAttack = Fight.Reach > 0.f;
    Scan.View.Eye = Self.Face;
    Scan.View.Facing = Self.Forward.GetSafeNormal2D();
    // Whoever runs away keeps looking over their shoulder.
    if (Route.bEscaping) Scan.View.Cosine = -1.;
    Scan.View.Sight = Fight.Awareness;
    Scan.Pursuit = Fight.Pursuit;
    Scan.Temperament = Fight.Temperament;
    Scan.Anchor = Route.Anchor;
    Scan.PreviousMode = Fight.Reaction;
    Scan.Nerve = Fight.Nerve;
    Scan.bMerciless = Fight.Ruthlessness >= UMythicRelationsAndLawSettings::Get().People.MercilessFrom;
    if (Kind) {
        Scan.Aggression = FMath::Clamp(Kind->CurrentAggression, 0.f, 1.f);
        Scan.Pressure = Kind->EncounterPressure();
        if (const auto* Grid = Living.GetTerritoryGrid()) Scan.HomeRadius = Grid->GetCellSize() * Kind->TerritorialRadius;
    }
    Scan.bInPursuitRange = Scan.bCanAttack && Route.WithinPursuitRange(Self.Bounds.Center, Scan.HomeRadius, Scan.Pursuit);
    if (!Scan.bOrdered && Scan.bCanAttack && Living.GetKindRelations().Hunts(Self.Kind)) {
        float Hunger = 0.f, Thirst = 0.f;
        Living.ReadNpcNeeds(Self.Handle.Entity, Self.Handle.Id, Hunger, Thirst);
        Scan.HuntDrive = Scan.Bias.HuntDrive(Hunger);
    }
}

void Support(FMythicNpcAgentFragment& Agent, FMassMoveTargetFragment& Move, FOpponent& Other,
             EMythicEngagementAction Action, const FVector& Offset, double Reach, float Radius, float Gap) {
    // Allocate area by body width so a mixed group can leave a clear path to the target.
    const double Width = Radius * 2. + Gap;
    const double Distance = FMath::Sqrt(FMath::Square(Reach + Width) + Other.SupportArea / UE_DOUBLE_PI);
    Other.SupportArea += Width * Width;
    const FVector Outward = Offset.GetSafeNormal2D();
    const double Range = Offset.Size2D();
    const bool bCircle = Action == EMythicEngagementAction::Circle;
    const bool bHold = !bCircle && Range >= Distance - Radius
        && (Action == EMythicEngagementAction::Wait || Range <= Distance + Radius);
    FVector Direction = Outward.IsNearlyZero() ? Other.Forward : Outward;
    if (bCircle && Range >= Distance - Radius) {
        Direction = (Outward * Distance + FVector::CrossProduct(Outward, FVector::UpVector) * Width).GetSafeNormal2D();
    }
    Agent.Pursue(Other.Bounds.Center + Direction * Distance, Radius, bHold);
    if (bHold) Move.Forward = -Outward;
}

bool SameGroup(const FOpponent& A, const FOpponent& B) {
    return A.SharesPack(B) || A.SharesGroup(B) || (A.Faction.IsValid() && A.Faction == B.Faction);
}

void GatherSupport(FOpponent& Self, const FMythicNpcNeighbourhood& Targets, const FMythicEncounterUtilityTuning& Rules) {
    if (!Self.Pack && !Self.Group && Self.Party == INDEX_NONE && !Self.Faction.IsValid()) return;
    Targets.Visit(Self.Bounds.Center, Rules.PackSupportRadius, [&](int32, const FOpponent& Other, double) {
        if (Self.Handle.Id != Other.Handle.Id && SameGroup(Self, Other)) {
            Self.bProtecting |= !Self.bYoung && Other.bYoung;
            if (Other.bYoung || Other.Readiness < Rules.ReadyAllyReadiness) return;
            (Self.SharesPack(Other) || Self.SharesGroup(Other) ? Self.Support : Self.SideSupport)
                += Other.Strength * (Other.Pursuing.IsValid() ? Rules.EngagedSupportWeight : Rules.NearbySupportWeight);
        }
    });
}

/** What the fight that Other has with somebody else means to an NPC. */
struct FBrawl {
    /** True when they stand by whom Other attacks. */
    bool bOurs = false;
    /** How close it is, from zero to one, when it is none of their business. */
    float Closeness = 0.f;

    bool IsAny() const { return bOurs || Closeness > 0.f; }
};

FBrawl ReadBrawl(const FMythicNpcNeighbourhood& Targets, int32 Index, const FOpponent& Other, const FMythicRegard& Regard,
    double DistanceSquared, const FMythicEncounterUtilityTuning& Rules) {
    const auto& Self = Targets.Rows[Index];
    // Only people take sides, and whoever is in a fight of their own has enough to do.
    if (!Other.Pursuing.IsValid() || Self.Kind != Targets.People || Other.Pursuing == Self.Handle.Id
        || (Self.Pursuing.IsValid() && Self.Pursuing != Other.Handle.Id)) return {};
    const int32 Row = Targets.Find(Other.Pursuing);
    if (Row == INDEX_NONE) return {};
    const auto& Victim = Targets.Rows[Row];
    const auto& Scan = Targets.Observers[Index];
    // Officers leave a quarrel to the law, unless it is with somebody of their own company.
    if (Scan.bOfficer && !Self.SharesGroup(Victim)) return {};
    const auto Ours = Targets.Regard(Index, Row, Victim);
    const float Side = Ours.Faction + Ours.Memory - Regard.Faction - Regard.Memory;
    if (Side >= Rules.TakeSidesFrom) return {true};
    if (Side <= -Rules.TakeSidesFrom) return {};
    return {false, 1.f - FMath::Clamp(static_cast<float>(FMath::Sqrt(DistanceSquared)) / FMath::Max(1.f, Scan.View.Sight), 0.f, 1.f)};
}

FMythicEncounterUtilityInput ReadFactors(const FOpponent& Self, const FObserver& Scan, const FOpponent& Other,
    double DistanceSquared, const FMythicStance& Disposition, const FBrawl& Brawl, const FMythicEncounterTuning& Tuning) {
    const auto& Rules = Tuning.Utility;
    const bool bFocus = Scan.Focus.IsValid() && Scan.Focus == Other.Handle.Id;
    const bool bThreatening = Other.Pursuing == Self.Handle.Id;
    const FVector Offset = Self.Bounds.Center - Other.Bounds.Center;
    FMythicEncounterUtilityInput Input;
    Input.bSeen = true;
    Input.bCanEngage = Scan.bCanAttack && (Scan.bInPursuitRange || bFocus || bThreatening);
    Input.bOrdered = bFocus && Scan.bOrdered;
    Input.bHitUs = bFocus && !Scan.bOrdered;
    Input.bThreatening = bThreatening;
    Input.bHitAlly = Brawl.bOurs;
    Input.Brawl = Brawl.Closeness;
    Input.bYoungNearby = Self.bProtecting;
    Input.bTargetShowsFire = Other.bShowsFire;
    Input.Aggression = Scan.Aggression;
    Input.Temperament = Scan.Temperament;
    Input.HuntDrive = Scan.HuntDrive;
    Input.Readiness = Self.Readiness;
    Input.PreviousMode = Self.Pursuing == Other.Handle.Id ? Scan.PreviousMode : EReaction::Idle;
    Input.Proximity = 1.f - FMath::Clamp(static_cast<float>(FMath::Sqrt(DistanceSquared)) / Scan.Pursuit, 0.f, 1.f);
    Input.Approach = FMath::Clamp(static_cast<float>(FVector::DotProduct(Other.Velocity, Offset.GetSafeNormal2D()))
        / Rules.FullApproachSpeed, 0.f, 1.f);
    Input.bHomeIntrusion = Scan.HomeRadius > 0.f && Disposition.Weights.Competition > 0.f
        && FVector::DistSquaredXY(Scan.Anchor, Other.Bounds.Center) <= FMath::Square(Scan.HomeRadius);
    Input.ReadStance(Disposition, Scan.Bias, Rules);
    Input.FightBias = FMath::Clamp(Input.FightBias + Scan.Nerve * Rules.NerveWeight, -1.f, 1.f);
    const bool bAmongTheirOwn = Self.Faction.IsValid() && Self.Faction == Other.Faction;
    const auto Assessment = MythicEncounter::Assess(Input.Threat, Scan.Pressure,
        Self.Strength + Self.Support + (bAmongTheirOwn ? 0.f : Self.SideSupport),
        Other.Strength + Other.Support + (bAmongTheirOwn ? 0.f : Other.SideSupport), Tuning);
    Input.Advantage = Assessment.Advantage;
    Input.Risk = Assessment.Risk;
    return Input;
}

/** How well the NPC of Self makes out Other when no wall is in the way. */
EMythicSight LookAt(const FOpponent& Self, const FObserver& Scan, const FOpponent& Other, const FMythicAir& Air) {
    if (Scan.Focus.IsValid() && Scan.Focus == Other.Handle.Id) return EMythicSight::Seen;
    if (Scan.bOrdered) return EMythicSight::Missed;
    if (Self.Pursuing == Other.Handle.Id) return EMythicSight::Seen;
    // Most of a crowd is too far away.
    if (FVector::DistSquared(Scan.View.Eye, Other.Face) > FMath::Square(Scan.View.Sight)) return EMythicSight::Missed;
    return FMythicSightCheck::Make(Scan.View, Other.Face, Other.Presence, Air).Judge();
}

/** What Index thinks of Other, whom it sees. Target is the row of Other, or none for somebody who has not arrived. */
FDecision EvaluateEncounter(const FMythicNpcNeighbourhood& Targets, int32 Index, const FOpponent& Other, int32 Target,
    double DistanceSquared, const FMythicKindRelations& Relations, const FMythicEncounterTuning& Tuning) {
    const auto& Self = Targets.Rows[Index];
    const auto& Scan = Targets.Observers[Index];
    if (Self.GaveUpTo(Other) || (!Scan.bMerciless && Other.GaveUpTo(Self))) return {};
    const bool bFocus = Scan.Focus.IsValid() && Scan.Focus == Other.Handle.Id;
    const auto Regard = Targets.Regard(Index, Target, Other);
    const auto Disposition = Relations.Resolve(Self.Kind, Other.Kind, Regard);
    const auto& Stance = Disposition.Weights;
    const bool bThreatening = Other.Pursuing == Self.Handle.Id;
    const auto Brawl = ReadBrawl(Targets, Index, Other, Regard, DistanceSquared, Tuning.Utility);
    if (!bFocus && !bThreatening && !Brawl.IsAny() && !(Other.bShowsFire && Scan.Bias.FireRisk > 0.f) && Disposition.Grievance == 0.f
        && Stance.Threat <= 0.f && Stance.Predation <= 0.f && Stance.Competition <= 0.f) return {};
    const auto Input = ReadFactors(Self, Scan, Other, DistanceSquared, Disposition, Brawl, Tuning);
    const auto Choice = ChooseMythicEncounterUtility(Input, Tuning);
    // Nothing but a fight is worth stopping for only to look.
    if (Choice.Mode == EReaction::Idle || (Choice.Mode == EReaction::Watch && !Brawl.IsAny())) return {};
    return {Target, Choice.Mode, Choice.Utility, DistanceSquared, Brawl.bOurs};
}

#if WITH_GAMEPLAY_DEBUGGER
void DescribeEncounter(FMythicLivingWorldDecisionHistory& Watch, int32 Index, const FDecision& Decision,
    const FMythicNpcNeighbourhood& Targets, const FMythicKindRelations& Relations, const FMythicEncounterTuning& Tuning) {
    if (Index == INDEX_NONE) {
        Watch.BeginStances(FVector::ZeroVector);
        return;
    }
    const auto& Self = Targets.Rows[Index];
    Watch.BeginStances(Self.Bounds.Center);
    const auto& Scan = Targets.Observers[Index];
    if (Scan.Pursuit <= 0.f) return;
    const int32 Limit = UMythicPopulationSettings::Get().Inspection.DetailRows;
    TArray<FDecision, TInlineAllocator<16>> Nearby;
    if (Decision.Target != INDEX_NONE) Nearby.Add(Decision);
    Targets.Visit(Self.Bounds.Center, Scan.Pursuit, [&](int32 Other, const FOpponent& Row, double Distance) {
        if (Other == Index || Other == Decision.Target || Row.Handle.Id == Self.Handle.Id) return;
        if (LookAt(Self, Scan, Row, Targets.Air) != EMythicSight::Seen) return;
        Nearby.Add({Other, EReaction::Idle, 0.f, Distance});
    });
    Nearby.Sort();
    for (int32 i = 0; i < FMath::Min(Limit, Nearby.Num()); ++i) {
        const auto& Entry = Nearby[i];
        const auto& Other = Targets.Rows[Entry.Target];
        const auto Regard = Targets.Regard(Index, Entry.Target, Other);
        const auto Stance = Relations.Resolve(Self.Kind, Other.Kind, Regard);
        const auto Brawl = ReadBrawl(Targets, Index, Other, Regard, Entry.Distance, Tuning.Utility);
        const auto Input = ReadFactors(Self, Scan, Other, Entry.Distance, Stance, Brawl, Tuning);
        const bool bSelected = Entry.Target == Decision.Target;
        const TCHAR* Layer = Stance.Layer == EMythicStanceLayer::Memory ? TEXT("Memory")
            : Stance.Layer == EMythicStanceLayer::Faction ? TEXT("Faction") : TEXT("Kind");
        const FString Name = FString::Printf(TEXT("%s #%08X"), *Relations.TagFor(Other.Kind).GetTagLeafName().ToString(),
            GetTypeHash(Other.Handle.Id));
        if (bSelected) {
            const auto Action = StaticEnum<EReaction>()->GetNameStringByValue(static_cast<int64>(Decision.Mood));
            Watch.RecordResponse(FString::Printf(TEXT("%s %s | %s %.2f | readiness %.2f risk %.2f advantage %+.2f%s%s%s"),
                *Action, *Name, Layer, Decision.Score, Input.Readiness, Input.Risk, Input.Advantage,
                Scan.bOrdered ? TEXT(" | ordered") : Input.bHitUs ? TEXT(" | struck") : Input.bHitAlly ? TEXT(" | takes sides") : TEXT(""),
                Input.bHomeIntrusion ? TEXT(" | home") : TEXT(""), Input.Care > 0.f ? TEXT(" | guarding young") : TEXT("")));
        }
        Watch.RecordStance({Other.Bounds.Center, FString::Printf(TEXT("%s | %s"), *Name, Layer),
            FString::Printf(TEXT("threat %.2f food %.2f drive %.2f competition %.2f grievance %.2f%s"),
                Input.Threat, Input.Predation, Input.HuntDrive, Input.Competition, Input.Grievance,
                Input.bTargetShowsFire && Scan.Bias.FireRisk > 0.f ? TEXT(" | fire") : TEXT("")), bSelected});
    }
}
#endif

/** Calls Consider for everybody whom Index would do something about, and Perceive for everybody close enough to be seen or heard. */
template<typename F, typename G>
void RankCandidates(int32 Index, const FMythicNpcNeighbourhood& Targets, const FMythicKindRelations& Relations,
    const FMythicEncounterTuning& Tuning, F&& Consider, G&& Perceive) {
    const auto& Self = Targets.Rows[Index];
    const auto& Scan = Targets.Observers[Index];
    const auto& Rules = Tuning.Utility;
    if (Scan.bOrdered && Scan.bCanAttack) {
        // An active order names the target. A wall can interrupt the strike without cancelling the pursuit.
        const int32 Ordered = Targets.Find(Scan.Focus);
        if (Ordered == INDEX_NONE || Ordered == Index || Self.Handle.Id == Scan.Focus) return;
        const auto Distance = FVector::DistSquared(Self.Bounds.Center, Targets.Rows[Ordered].Bounds.Center);
        if (Distance <= FMath::Square(Scan.Pursuit * Rules.OrderedAwarenessScale)) {
            const auto Next = EvaluateEncounter(Targets, Index, Targets.Rows[Ordered], Ordered, Distance, Relations, Tuning);
            if (Next.Target != INDEX_NONE) Consider(Next);
        }
        return;
    }
    // Only a target that the NPC already has can be farther away than it sees.
    const bool bChases = Scan.Focus.IsValid() || Self.Pursuing.IsValid();
    const double Range = bChases ? Scan.Pursuit : FMath::Min(Scan.View.Sight, Scan.Pursuit);
    const double Hearing = Targets.LoudestSteps * Targets.Air.Quiet * Scan.View.Senses->Hearing;
    Targets.Visit(Self.Bounds.Center, FMath::Max(Range, Hearing), [&](int32 i, const FOpponent& Other, double DistanceSquared) {
        if (i == Index || Self.Handle.Id == Other.Handle.Id) return;
        const auto Look = DistanceSquared <= FMath::Square(Range) ? LookAt(Self, Scan, Other, Targets.Air) : EMythicSight::Missed;
        Perceive(i, Look, DistanceSquared);
        if (Look != EMythicSight::Seen) return;
        const auto Next = EvaluateEncounter(Targets, Index, Other, i, DistanceSquared, Relations, Tuning);
        if (Next.Target != INDEX_NONE) Consider(Next);
    });
}

/** The best choice that Index can see, starting from the best one of all. Runs on many threads at once. */
FDecision VisibleResponse(const FMythicCombatSight& Sight, int32 Index, const FDecision& Best, const FMythicNpcNeighbourhood& Targets,
    const FMythicKindRelations& Relations, const FMythicEncounterTuning& Tuning) {
    const auto& Eye = Targets.Observers[Index].View.Eye;
    const auto& First = Targets.Rows[Best.Target];
    if (Sight.Allows(Eye, First.Face, First.Body)) return Best;

    // Only an occluded first choice needs the alternatives.
    TArray<FDecision, TInlineAllocator<32>> Options;
    RankCandidates(Index, Targets, Relations, Tuning, [&](FDecision Other) {
        if (Other.Target != Best.Target) Options.Add(Other);
    }, [](int32, EMythicSight, double) {});
    Options.Heapify();
    while (!Options.IsEmpty()) {
        FDecision Next;
        Options.HeapPop(Next, EAllowShrinking::No);
        const auto& Other = Targets.Rows[Next.Target];
        if (Sight.Allows(Eye, Other.Face, Other.Body)) return Next;
    }
    return {};
}

/** True when Index wants to know what it only heard or half saw. */
bool Heeds(const FMythicNpcNeighbourhood& Targets, int32 Index, int32 Maker, const FMythicKindRelations& Relations) {
    const auto& Self = Targets.Rows[Index];
    const auto& Other = Targets.Rows[Maker];
    if (SameGroup(Self, Other)) return false;
    const auto Regard = Targets.Regard(Index, Maker, Other);
    const bool bPerson = Self.Kind == Targets.People;
    if (bPerson && Other.Kind == Targets.People) return Regard.Faction <= 0.f && Regard.Memory <= 0.f;
    const auto Stance = Relations.Resolve(Self.Kind, Other.Kind, Regard);
    // People leave the game around them alone, while the game listens for everybody.
    return Stance.Weights.Threat > 0.f || (!bPerson && (Stance.Weights.Predation > 0.f || Stance.Weights.Competition > 0.f));
}

void HearNoises(FMythicNpcNeighbourhood& Targets, const FMythicCombatSight& Sight, const FMythicKindRelations& Relations) {
    const float WallShare = FMythicSensesConfig::Get().WallShare;
    for (const auto& Noise : Targets.Noises) {
        const int32 Maker = Targets.Find(Noise.Maker);
        const double Reach = Noise.Reach * Targets.Air.Quiet;
        Targets.Visit(Noise.Place, Reach * Targets.BestHearing, [&](int32 Index, const FOpponent& Self, double DistanceSquared) {
            auto& Scan = Targets.Observers[Index];
            if (Index == Maker || Scan.Pursuit <= 0.f || Noise.Urgency <= Scan.Hunch.Urgency) return;
            const double Hearing = Reach * Scan.View.Senses->Hearing;
            if (DistanceSquared > FMath::Square(Hearing)) return;
            if (!Noise.bFromFriends && Maker != INDEX_NONE) {
                const auto& Other = Targets.Rows[Maker];
                if (!Heeds(Targets, Index, Maker, Relations)) return;
                // Whoever sees the maker has nothing to find out.
                if (LookAt(Self, Scan, Other, Targets.Air) == EMythicSight::Seen && Sight.Allows(Scan.View.Eye, Other.Face, Other.Body)) return;
            }
            if (DistanceSquared > FMath::Square(Hearing * WallShare) && !Sight.Allows(Scan.View.Eye, Noise.Place)) return;
            Scan.Hunch = {Noise.Maker, Noise.What, Noise.Place, Noise.Urgency};
        });
    }
}

/** Finds the best thing to do for one NPC, and whether steps or a half seen figure caught its attention. Runs on many threads at once. */
void Decide(FMythicNpcNeighbourhood& Targets, int32 Index, const FMythicCombatSight& Sight, const FMythicKindRelations& Relations,
    const FMythicEncounterTuning& Tuning) {
    auto& Scan = Targets.Observers[Index];
    const auto& Eye = Scan.View.Eye;
    const float WallShare = FMythicSensesConfig::Get().WallShare;
    const double Ears = Targets.Air.Quiet * Scan.View.Senses->Hearing;
    RankCandidates(Index, Targets, Relations, Tuning, [&Scan](const FDecision& Next) {
        if (Next < Scan.Choice) Scan.Choice = Next;
    }, [&](int32 Maker, EMythicSight Look, double DistanceSquared) {
        const auto& Other = Targets.Rows[Maker];
        const double Hearing = Other.Presence.Steps * Ears;
        const bool bHears = DistanceSquared <= FMath::Square(Hearing);
        if (!bHears && Look != EMythicSight::Glimpsed) return;
        const auto* Rule = bHears ? Targets.Step : Targets.Glimpse;
        if (!Rule || Rule->Urgency <= Scan.Hunch.Urgency || !Heeds(Targets, Index, Maker, Relations)) return;
        const bool bClear = Sight.Allows(Eye, Other.Face, Other.Body);
        const bool bKnows = bClear && Look == EMythicSight::Seen;
        if (bKnows || (!bClear && (!bHears || DistanceSquared > FMath::Square(Hearing * WallShare)))) return;
        Scan.Hunch = {Other.Handle.Id, Rule->Tag, Other.Bounds.Center, Rule->Urgency};
    });
    if (Scan.Choice.Target != INDEX_NONE && !(Scan.bOrdered && Scan.bCanAttack)) {
        Scan.Choice = VisibleResponse(Sight, Index, Scan.Choice, Targets, Relations, Tuning);
    }
}

void FindWatchers(FMythicNpcNeighbourhood& Targets, const FMythicCombatSight& Sight) {
    Targets.Watchers.Reset();
    for (int32 Player = 0; Player < Targets.Rows.Num(); ++Player) {
        const auto& Sneak = Targets.Rows[Player];
        if (!Targets.Places[Player].bFilled || !Sneak.bCrouched) continue;
        const int32 First = Targets.Watchers.Num();
        Targets.Visit(Sneak.Bounds.Center, Targets.FarthestSight, [&](int32 Index, const FOpponent& Self, double) {
            const auto& Scan = Targets.Observers[Index];
            if (Scan.Pursuit <= 0.f || Self.SharesGroup(Sneak)) return;
            const auto Look = LookAt(Self, Scan, Sneak, Targets.Air);
            if (Look == EMythicSight::Missed || !Sight.Allows(Scan.View.Eye, Sneak.Face, Sneak.Body)) return;
            Targets.Watchers.Add({Player, Index, Look == EMythicSight::Seen});
        });
        // The same people in the same order need no new message.
        Algo::SortBy(MakeArrayView(Targets.Watchers).RightChop(First), &FMythicNpcNeighbourhood::FWatcher::Npc);
    }
}

/** Everything that needs nothing but the captured rows and the walls of the world. The game goes on meanwhile. */
void Think(FMythicNpcNeighbourhood& Targets, const FMythicCombatSight& Sight, const FMythicKindRelations& Relations) {
    const auto& Tuning = MythicEncounter::GetTuning();
    const int32 Batch = FMath::Max(1, UMythicDecisionSettings::Get().Utility.MinParallelDecisions);
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcGatherSupport);
        ParallelFor(TEXT("MythicNpcSupport"), Targets.Rows.Num(), Batch, [&](int32 Index) {
            if (!Targets.Places[Index].bFilled) return;
            auto& Self = Targets.Rows[Index];
            GatherSupport(Self, Targets, Tuning.Utility);
            Self.Presence.Move(Self.Velocity.Size2D(), Self.bCrouched, Self.Concealment, Self.Noise);
            Self.Presence.ReadLight(Targets.Air, Self.Face, Self.bShowsFire);
            auto& View = Targets.Observers[Index].View;
            if (View.Senses) View.Clarity = View.Senses->ReadClarity(Targets.Air.Light, Targets.Air.Haze);
        });
    }
    Targets.BestHearing = Targets.FarthestSight = Targets.LoudestSteps = 0.f;
    for (int32 Index = 0; Index < Targets.Rows.Num(); ++Index) {
        if (!Targets.Places[Index].bFilled) continue;
        const auto& View = Targets.Observers[Index].View;
        Targets.LoudestSteps = FMath::Max(Targets.LoudestSteps, Targets.Rows[Index].Presence.Steps);
        Targets.FarthestSight = FMath::Max(Targets.FarthestSight, View.Sight);
        if (View.Senses) Targets.BestHearing = FMath::Max(Targets.BestHearing, View.Senses->Hearing);
    }
    const auto& Rules = FMythicSensesConfig::Get();
    Targets.Glimpse = Rules.FindSign(TAG_Sign_Glimpse);
    Targets.Step = Rules.FindSign(TAG_Sign_Noise_Step);
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcRankTargets);
    HearNoises(Targets, Sight, Relations);
    ParallelFor(TEXT("MythicNpcScoring"), Targets.Rows.Num(), Batch, [&](int32 Index) {
        if (Targets.Places[Index].bFilled && Targets.Observers[Index].Pursuit > 0.f) Decide(Targets, Index, Sight, Relations, Tuning);
    });
    FindWatchers(Targets, Sight);
}

void Retreat(FMythicNpcAgentFragment& Agent, FMythicNpcFightFragment& Fight, const FMythicHabitatFragment* Kind,
    const FOpponent& Self, const FOpponent& Threat, EReaction Reaction, double Now) {
    const auto& Rules = MythicEncounter::GetTuning().Utility;
    const double Distance = Reaction == EReaction::Flee ? Rules.FleePathLength : Rules.AvoidPathLength;
    const auto Away = (Self.Bounds.Center - Threat.Bounds.Center).GetSafeNormal2D(UE_SMALL_NUMBER, -Threat.Forward);
    const auto Heading = Agent.CombatGoal - Self.Bounds.Center;
    if (!Agent.bEscaping || FVector::DotProduct(Heading, Away) < FMath::Max(double(Self.Bounds.Radius), Distance - Rules.RegroupDistance)) {
        auto Goal = Self.Bounds.Center + Away * Distance;
        if (Kind && Kind->IsDomestic()) {
            Goal = Agent.Anchor + (Goal - Agent.Anchor).GetClampedToMaxSize2D(FMath::Max(0.f, Agent.RoamRadius - Self.Bounds.Radius));
        }
        Agent.SetCombatGoal(Goal, !Agent.bEscaping);
    }
    Agent.bEscaping = true;
    Fight.RetreatUntil = Now + Rules.FleeMemorySeconds;
}

}

struct FMythicNpcArrivalQuery::FSurvey {
    struct FObserverRange {
        double DistanceSq;
        bool bEngaged;
    };

    FMythicNpcNeighbourhood Nearby;
    TArray<FObserverRange> Ranges;
    FOpponent Arrival{};
    const FMythicKindRelations& Relations;
    FMythicCombatSight Sight;
    double SearchRadius = 0.;

    FSurvey(const UMythicLivingWorldSubsystem& Living, const AMythicPlayerState& Player)
        : Relations(Living.GetKindRelations()), Sight(*Player.GetWorld()) {
        Arrival.Handle.Id = Player.GetPersistentEntityId();
        Arrival.Kind = Relations.Find(UMythicIdentitySettings::Get().RoleKind);
        Arrival.Velocity = FVector::ZeroVector;
        const auto& Tuning = MythicEncounter::GetTuning();
        Nearby.Reset(Tuning.Utility.PackSupportRadius, Living);
        if (const auto* ASC = Player.GetCombatComponent()) {
            FMythicEncounterVitals Vitals;
            Arrival.bShowsFire = UMythicTagComponent::Read(ASC).HasAny(UMythicDecisionSettings::Get().FireSignals);
            Vitals.EffectivePressure = ASC->GetCachedEffectivePressure(&Player, &Player);
            Arrival.Strength = MythicEncounter::MakeCondition(Vitals, Tuning.Utility.CapabilityExponent, Tuning).Strength;
        }
    }
};

FMythicNpcArrivalQuery::FMythicNpcArrivalQuery(const AMythicPlayerState& Player, TConstArrayView<APawn*> Allies,
    const FVector& Origin, double Extent) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicIdentity_ArrivalThreats);
    auto& World = *Player.GetWorld();
    const auto* Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    const auto* Mass = World.GetSubsystem<UMassEntitySubsystem>();
    const auto* Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
    if (!Living || !Living->IsSystemActive() || !Mass || !Views) return;

    Survey = MakeUnique<FSurvey>(*Living, Player);
    auto& Nearby = Survey->Nearby;
    const auto& Tuning = MythicEncounter::GetTuning();
    const auto& Rules = Tuning.Utility;
    const auto& Manager = Mass->GetEntityManager();
    const double ThreatRadius = UMythicIdentitySettings::Get().PlayerPlacement.ThreatRadius;
    const double Now = UMythicClockSubsystem::Now(World);
    TArray<FMythicEntityId, TInlineAllocator<4>> Party;
    Party.Add(Player.GetPersistentEntityId());
    for (const auto* Pawn : Allies) {
        if (const auto* Member = Pawn->GetPlayerState<AMythicPlayerState>()) Party.Add(Member->GetPersistentEntityId());
    }

    // A hillside can put the final floor well above or below the party.
    for (const auto& [Entity, View] : Views->GetViews()) {
        if (!View.Frame.IsCharacter() || !Manager.IsEntityActive(Entity)) continue;
        const FMassEntityView Row(Manager, Entity);
        const auto* Fight = Row.GetFragmentDataPtr<FMythicNpcFightFragment>();
        const auto* Route = Row.GetFragmentDataPtr<FMythicNpcAgentFragment>();
        if (!Fight || !Route || Row.HasTag<FMythicDeadTag>()
            || Row.GetFragmentDataPtr<FMythicEncounterRetirementFragment>()) continue;
        const auto& Pose = Row.GetFragmentData<FTransformFragment>().GetTransform();
        const double Range = FMath::Max(ThreatRadius, double(Fight->Pursuit));
        if (FVector::DistSquaredXY(Origin, Pose.GetLocation()) > FMath::Square(Extent + Range + Rules.PackSupportRadius)) continue;
        const auto& Identity = Row.GetFragmentData<FMythicIdentityFragment>();
        const auto& Id = Identity.GetEntityId();
        const auto Condition = ReadReadiness(*Living, Entity, Row.GetFragmentData<FMythicConditionFragment>(), Id,
            *Fight, Now, Tuning, nullptr);
        if (Condition.Readiness <= 0.f) continue;
        const auto& Shape = Row.GetFragmentData<FMythicCombatCapsuleFragment>();
        const auto Center = Shape.CenterAt(Pose.GetLocation());
        const auto* Kind = Row.GetFragmentDataPtr<FMythicHabitatFragment>();
        const auto* Group = Row.GetFragmentDataPtr<FMythicGroupFragment>();
        const uint64 Pack = Kind ? Kind->PackId : 0;
        const int32 Index = Nearby.Add({{Entity, Id}, {}, Survey->Relations.Find(Identity.GetKindTag()),
            {Center, Shape.Radius, Shape.HalfHeight}, Pose.GetRotation().GetForwardVector(), FVector::ZeroVector,
            Condition.Strength, Condition.Readiness, Identity.GetFaction(), Fight->Opponent, Pack, Group ? Group->GroupId : 0});
        Nearby.Rows[Index].bYoung = Fight->bYoung;
        Nearby.Rows[Index].bShowsFire = Condition.bShowsFire;
        Nearby.Rows[Index].Face = Shape.EyesAt(Pose.GetLocation());
        auto& Scan = Nearby.Configure(Index, *Living, Identity);
        ReadIntent(Scan, Nearby.Rows[Index], *Fight, *Route, Kind, *Living, Now);
        const bool bEngaged = (Fight->Opponent.IsValid() && Party.Contains(Fight->Opponent))
            || (Scan.bOrdered && Party.Contains(Scan.Focus));
        const double Radius = bEngaged ? Range : Scan.Pursuit;
        Survey->Ranges.Add({FMath::Square(Radius), bEngaged});
        Survey->SearchRadius = FMath::Max(Survey->SearchRadius, Radius);
    }
    Nearby.CaptureRelations(*Living);
    Nearby.Bonds.SetNum(Nearby.Rows.Num());
    for (int32 Index = 0; Index < Nearby.Rows.Num(); ++Index) Nearby.CaptureBonds(*Living->GetSocialGraph(), Index, Now);
    Nearby.CaptureStanding(*Living, Player, Survey->Arrival, INDEX_NONE, Now);
    GatherPlayers(World, *Living, Nearby, Now);
    for (auto& Self : Nearby.Rows) GatherSupport(Self, Nearby, Rules);
}

FMythicNpcArrivalQuery::~FMythicNpcArrivalQuery() = default;

bool FMythicNpcArrivalQuery::IsConcealed(const FVector& Center, double& Proximity) const {
    Proximity = 0.;
    if (!Survey || Survey->SearchRadius <= 0.) return true;
    const auto& Tuning = MythicEncounter::GetTuning();
    const auto& Targets = Survey->Nearby;
    auto Other = Survey->Arrival;
    // The dark hides nobody here, because the place has to stay safe when day breaks.
    Other.Bounds.Center = Other.Face = Center;
    GatherSupport(Other, Targets, Tuning.Utility);
    bool bConcealed = true;
    Targets.Visit(Center, Survey->SearchRadius, [&](int32 Index, const FOpponent& Self, double DistanceSq) {
        if (!Survey->Ranges.IsValidIndex(Index)) return;
        const auto& Range = Survey->Ranges[Index];
        const auto& Scan = Targets.Observers[Index];
        if (!bConcealed || !Scan.bCanAttack || DistanceSq > Range.DistanceSq || Range.DistanceSq <= 0.) return;
        if (!Range.bEngaged) {
            if (LookAt(Self, Scan, Other, Targets.Air) != EMythicSight::Seen) return;
            const auto Response = EvaluateEncounter(Targets, Index, Other, INDEX_NONE, DistanceSq, Survey->Relations, Tuning);
            if (!Response.Fights()) return;
        }
        bConcealed = !Survey->Sight.Allows(Scan.View.Eye, Center);
        Proximity = FMath::Max(Proximity, 1. - DistanceSq / Range.DistanceSq);
    });
    return bConcealed;
}

UMythicNpcFightProcessor::UMythicNpcFightProcessor() : Agents(*this), Neighbours(MakeShared<FMythicNpcNeighbourhood>()) {
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = true;
    QueryBasedPruning = EMassQueryBasedPruning::Never;
    ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::LOD);
    ExecutionOrder.ExecuteBefore.Add(UMythicNpcPathProcessor::StaticClass()->GetFName());
}

void UMythicNpcFightProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& Manager) {
    Agents.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    Agents.AddRequirement<FMythicEncounterRetirementFragment>(EMassFragmentAccess::None, EMassFragmentPresence::None);
    Agents.AddRequirement<FMythicConditionFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddRequirement<FMythicGroupFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    Agents.AddRequirement<FMythicHabitatFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
    Agents.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddRequirement<FMythicCombatCapsuleFragment>(EMassFragmentAccess::ReadOnly);
    Agents.AddRequirement<FMythicNpcFightFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FMythicNpcAgentFragment>(EMassFragmentAccess::ReadWrite);
    Agents.AddRequirement<FMassMoveTargetFragment>(EMassFragmentAccess::ReadWrite);
    Agents.SetParallelCommandBufferEnabled(false);
}

void UMythicNpcFightProcessor::Execute(FMassEntityManager& Manager, FMassExecutionContext& Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcFights);
    UWorld& World = *Manager.GetWorld();
    auto* Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    auto* Brain = World.GetSubsystem<UMythicCognitiveBrainSubsystem>();
    if (!Living || !Brain || !Living->IsSystemActive()) return;
    const double Now = UMythicClockSubsystem::Now(World);
    auto &Combat = Living->MassCombat();
    Combat.Advance(Manager, *Brain, Now);
    const auto Cadence = GetDefault<UMythicClockSettings>()->NpcCombatCadenceId;
    const auto Cost = [this](EStage Which) -> double& { return StageSeconds[static_cast<int32>(Which)]; };
    // A crowd decides over three updates, and thinks on other threads between the last two. A slow server does what is left at once.
    const bool bLate = UMythicClockSubsystem::IsCadenceDue(World, Cadence, LastDecision);
    while (Stage != EStage::Read || UMythicClockSubsystem::TryStepCadence(&World, Cadence, LastDecision)) {
        const double Start = FPlatformTime::Seconds();
        const auto Current = Stage;
        switch (Current) {
        case EStage::Read:
            Read(Context, *Living, Now);
            Stage = EStage::Rank;
            break;
        case EStage::Rank:
            Rank(*Living, Now);
            Stage = EStage::Act;
            break;
        default:
            Act(Manager, Context, Living, Brain, Now);
            Stage = EStage::Read;
        }
        Cost(Current) = FPlatformTime::Seconds() - Start;
        if (Current == EStage::Read || !bLate) break;
    }
    Brain->ExpectFights(LastDecision, Stage == EStage::Read ? 0. : Cost(Stage), Cost(EStage::Read));
}

void UMythicNpcFightProcessor::Read(FMassExecutionContext& Context, const UMythicLivingWorldSubsystem& Living, double Now) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcDecision);
    auto* Views = Living.GetWorld()->GetSubsystem<UMythicNpcReplicationSubsystem>();
    auto& Targets = *Neighbours;
    const auto& Tuning = MythicEncounter::GetTuning();
    const auto& Rules = Tuning.Utility;
    const auto& Relations = Living.GetKindRelations();
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcReadiness);
        {
            TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcPreferences);
            Targets.Reset(Rules.PackSupportRadius, Living, Views ? Views->GetInstances().Num() : 0);
        }
        FMythicNpcBlocks::ForEachChunk(TEXT("MythicNpcReadiness"), Agents, Context, [&](FMassExecutionContext& Chunk) {
            const auto Routes = Chunk.GetFragmentView<FMythicNpcAgentFragment>();
            const bool bRidden = Chunk.DoesArchetypeHaveTag<FMythicRiddenTag>();
            const bool bTrained = Chunk.DoesArchetypeHaveElement<FMythicSaddleFragment>();
            const auto Conditions = Chunk.GetFragmentView<FMythicConditionFragment>();
            const auto Ids = Chunk.GetFragmentView<FMythicIdentityFragment>();
            const auto Transforms = Chunk.GetFragmentView<FTransformFragment>();
            const auto Velocity = Chunk.GetFragmentView<FMassVelocityFragment>();
            const auto Shapes = Chunk.GetFragmentView<FMythicCombatCapsuleFragment>();
            const auto Groups = Chunk.GetFragmentView<FMythicGroupFragment>();
            const auto Kinds = Chunk.GetFragmentView<FMythicHabitatFragment>();
            auto Fights = Chunk.GetMutableFragmentView<FMythicNpcFightFragment>();
            for (int32 i = 0; i < Chunk.GetNumEntities(); ++i) {
                auto& Fight = Fights[i];
                Fight.SightIndex = INDEX_NONE;
                const auto Entity = Chunk.GetEntity(i);
                const auto* View = Views ? Views->Find(Entity) : nullptr;
                if (!View) continue;
                const auto Condition = ReadReadiness(Living, Entity, Conditions[i], Ids[i].GetEntityId(), Fight, Now, Tuning, Views);
                if (!View->Frame.IsCharacter() || Condition.Readiness <= 0.f) continue;
                const auto& Pose = Transforms[i].GetTransform();
                const auto Center = Shapes[i].CenterAt(Pose.GetLocation());
                const uint64 Pack = Kinds.IsEmpty() ? 0 : Kinds[i].PackId;
                Fight.SightIndex = View->Slot;
                auto& Row = Targets.Rows[View->Slot];
                Row = {{Entity, Ids[i].GetEntityId()}, View->Frame.Cover(),
                    Relations.Find(Ids[i].GetKindTag()), {Center, Shapes[i].Radius, Shapes[i].HalfHeight},
                    Pose.GetRotation().GetForwardVector(), Velocity[i].Value, Condition.Strength, Condition.Readiness,
                    Ids[i].GetFaction(), Fight.Opponent, Pack, Groups.IsEmpty() ? 0 : Groups[i].GroupId};
                Row.bYoung = Fight.bYoung;
                Row.bShowsFire = Condition.bShowsFire;
                Row.Face = Shapes[i].EyesAt(Pose.GetLocation());
                Row.Concealment = Conditions[i].Values.Concealment;
                Row.Noise = Conditions[i].Values.Noise;
                // A keeper's call outranks ambient threats. A hit can still interrupt the trip.
                const bool bDecides = !bRidden && !(bTrained && Routes[i].bTravel && Now >= Fight.RememberUntil);
                const auto* Kind = Kinds.IsEmpty() ? nullptr : &Kinds[i];
                auto& Scan = Targets.Observers[View->Slot] = {};
                auto& Place = Targets.Places[View->Slot] = Targets.PlaceFor(Row);
                if (const auto* Known = Targets.Preferences.Find(Targets.KeyFor(Ids[i]))) {
                    Targets.Apply(View->Slot, *Known);
                    if (bDecides) ReadIntent(Scan, Row, Fight, Routes[i], Kind, Living, Now);
                } else {
                    Place.bNewKind = true;
                    Targets.Readings[View->Slot] = {&Fight, &Routes[i], Kind, &Ids[i], bDecides};
                }
            }
        });
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcIndex);
        // Everybody shares these lists, so they are filled in the order of the public rows.
        for (int32 Slot = 0; Slot < Targets.Places.Num(); ++Slot) {
            const auto& Place = Targets.Places[Slot];
            if (!Place.bFilled) continue;
            Targets.Index(Slot);
            if (!Place.bNewKind) continue;
            const auto& First = Targets.Readings[Slot];
            auto& Scan = Targets.Configure(Slot, Living, *First.Identity);
            if (First.bDecides) ReadIntent(Scan, Targets.Rows[Slot], *First.Fight, *First.Route, First.Kind, Living, Now);
        }
    }
}

void UMythicNpcFightProcessor::Rank(UMythicLivingWorldSubsystem& Living, double Now) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcDecision);
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcRelationships);
    UWorld& World = *Living.GetWorld();
    auto& Targets = *Neighbours;
    const auto& Relations = Living.GetKindRelations();
    Targets.Air = FMythicAir::Read(World);
    Targets.Noises = Living.GetSigns()->TakeNoises();
    Targets.People = Relations.Find(UMythicIdentitySettings::Get().RoleKind);
    Targets.CaptureRelations(Living);
    GatherPlayers(World, Living, Targets, Now);
    FindVictims(World.GetSubsystem<UMythicActionEventSubsystem>()->GetCombatIncidents(), Targets);
    CopyTruces(Living.GetPeople()->ReadTruces(Now), Targets);
    Targets.Bonds.SetNum(Targets.Rows.Num(), EAllowShrinking::No);
    // The ties of people change while the game goes on, so they are copied before it does.
    ParallelFor(TEXT("MythicNpcBonds"), Targets.Rows.Num(), FMath::Max(1, UMythicDecisionSettings::Get().Utility.MinParallelDecisions), [&](int32 Index) {
        const auto& Place = Targets.Places[Index];
        if (!Place.bFilled) return;
        // Whoever has a name of their own is weighed by that.
        if (auto& Slot = Targets.Rows[Index].FactionSlot; Slot == INDEX_NONE) Slot = Place.FactionSlot;
        Targets.CaptureBonds(*Living.GetSocialGraph(), Index, Now);
    });
    Living.StartRanking([Targets = Neighbours, Sight = FMythicCombatSight(World), &Relations] { Think(*Targets, Sight, Relations); });
}

void UMythicNpcFightProcessor::Notice(const FMassEntityManager& Manager, const UMythicLivingWorldSubsystem& Living) const {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcNotice);
    const auto& Targets = *Neighbours;
    for (int32 Row = 0; Row < Targets.Rows.Num(); ++Row) {
        const auto& Scan = Targets.Observers[Row];
        const bool bBusy = Scan.Choice.Fights() || Scan.Choice.Retreats();
        if (!Targets.Places[Row].bFilled || !Scan.Hunch.What.IsValid() || bBusy) continue;
        const auto& Self = Targets.Rows[Row].Handle;
        Living.GetSigns()->Notice(Manager, Self.Entity, Self.Id, Scan.Hunch.Maker, Scan.Hunch.What, Scan.Hunch.Spot);
    }
    const auto* Views = Living.GetWorld()->GetSubsystem<UMythicNpcReplicationSubsystem>();
    TArray<FMythicWatcher> Seen;
    for (int32 I = 0; Views && I < Targets.Watchers.Num(); ++I) {
        const auto& Watcher = Targets.Watchers[I];
        if (const auto* View = Views->Find(Targets.Rows[Watcher.Npc].Handle.Entity)) {
            Seen.Add({Views->GetInstances()[View->Slot], Watcher.bSees});
        }
        if (I + 1 < Targets.Watchers.Num() && Targets.Watchers[I + 1].Player == Watcher.Player) continue;
        const auto* Pawn = Cast<APawn>(Targets.Rows[Watcher.Player].Handle.GetActor());
        if (auto* Viewer = Pawn ? Pawn->GetController<AMythicPlayerController>() : nullptr) Viewer->ShowWatchers(MoveTemp(Seen));
        Seen.Reset();
    }
}

void UMythicNpcFightProcessor::Act(FMassEntityManager& Manager, FMassExecutionContext& Context, UMythicLivingWorldSubsystem* Living,
    UMythicCognitiveBrainSubsystem* Brain, double Now) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcDecision);
    Living->FinishRanking();
    UWorld& World = *Manager.GetWorld();
    auto& Combat = Living->MassCombat();
    auto& Targets = *Neighbours;
    const auto& Rules = MythicEncounter::GetTuning().Utility;
    const auto& Decisions = UMythicDecisionSettings::Get();
    const float Facing = GetDefault<UMythicCombatSettings>()->NpcStrikeMinFacingDot;
    const auto& Navigation = UMythicPopulationSettings::Get().Agents;
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcChoose);
        Targets.FollowTargets(World);
#if WITH_GAMEPLAY_DEBUGGER
        if (FMythicLivingWorldDecisionHistory::HasWatches(World)) {
            Agents.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
                const auto Identities = Chunk.GetFragmentView<FMythicIdentityFragment>();
                const auto Fights = Chunk.GetFragmentView<FMythicNpcFightFragment>();
                for (int32 i = 0; i < Chunk.GetNumEntities(); ++i) {
                    const auto Watch = FMythicLivingWorldDecisionHistory::Find(World, Identities[i].GetEntityId());
                    if (!Watch) continue;
                    const int32 Row = Targets.Holds(Fights[i].SightIndex, Chunk.GetEntity(i)) ? Fights[i].SightIndex : INDEX_NONE;
                    DescribeEncounter(*Watch, Row, Row == INDEX_NONE ? FDecision() : Targets.ChoiceOf(Row), Targets,
                        Living->GetKindRelations(), MythicEncounter::GetTuning());
                }
            });
        }
#endif
        Contenders.SetNumUninitialized(Agents.GetNumMatchingEntities(), EAllowShrinking::No);
        std::atomic<int32> NumContenders = 0;
        FMythicNpcBlocks::ForEachChunk(TEXT("MythicNpcChoice"), Agents, Context, [&](FMassExecutionContext& Chunk) {
            if (Chunk.DoesArchetypeHaveTag<FMythicRiddenTag>()) return;
            const auto Identities = Chunk.GetFragmentView<FMythicIdentityFragment>();
            const auto Kinds = Chunk.GetFragmentView<FMythicHabitatFragment>();
            const auto Transforms = Chunk.GetFragmentView<FTransformFragment>();
            const auto Shapes = Chunk.GetFragmentView<FMythicCombatCapsuleFragment>();
            auto Fights = Chunk.GetMutableFragmentView<FMythicNpcFightFragment>();
            auto Routes = Chunk.GetMutableFragmentView<FMythicNpcAgentFragment>();
            auto Moves = Chunk.GetMutableFragmentView<FMassMoveTargetFragment>();
            for (int32 i = 0; i < Chunk.GetNumEntities(); ++i) {
                auto& Fight = Fights[i];
                auto& Agent = Routes[i];
                const auto Entity = Chunk.GetEntity(i);
                if (!Targets.Holds(Fight.SightIndex, Entity)) Fight.SightIndex = INDEX_NONE;
                if (Agent.bUrgent || (Fight.SightIndex == INDEX_NONE && !Agent.bEngaged && !Agent.bEscaping)) continue;
                Fight.bAssessed = true;
                const auto& Identity = Identities[i];
                const auto& Attacker = Identity.GetEntityId();
                const auto& Frame = Transforms[i].GetTransform();
                const auto& Shape = Shapes[i];
                const FVector Center = Shape.CenterAt(Frame.GetLocation());
                const auto* Kind = Kinds.IsEmpty() ? nullptr : &Kinds[i];
                const auto Response = Fight.SightIndex == INDEX_NONE ? FDecision() : Targets.ChoiceOf(Fight.SightIndex, Agent.bConversing);
                const int32 Selected = Response.Target;
                const bool bAlarmed = Response.Mood != Fight.Reaction && Response.Mood != EReaction::Idle;
                Fight.Reaction = Response.Mood;
                Fight.Ward = Response.bStandsBy ? Targets.Rows[Selected].Pursuing : FMythicEntityId();
                if (Selected != INDEX_NONE) Fight.Threat = Targets.Rows[Selected].Handle.Id;
                else if (!Agent.bEscaping) Fight.Threat.Reset();
                if (!Response.Fights()) {
                    if (Agent.bEngaged || bAlarmed) {
                        const bool bLost = Agent.bEngaged && Selected == INDEX_NONE;
                        Contenders[NumContenders++] = {.Entity = Entity, .Attacker = Attacker, .bGivesUpTurn = Agent.bEngaged,
                            .Lost = bLost ? Fight.Opponent : FMythicEntityId(), .LostAt = Agent.CombatGoal, .bAlarmed = bAlarmed};
                    }
                    if (Agent.bEngaged) {
                        Fight.Opponent.Reset();
                        Agent.bEngaged = Agent.bHold = false;
                        Agent.bReplan = true;
                    }
                    if (Response.Retreats() && Agent.GaitSpeed() > 0.f) {
                        Retreat(Agent, Fight, Kind, Targets.Rows[Fight.SightIndex], Targets.Rows[Selected], Response.Mood, Now);
                    } else if (Agent.bEscaping && (Now >= Fight.RetreatUntil || Fight.SightIndex == INDEX_NONE
                        || FVector::DistSquaredXY(Center, Agent.CombatGoal) <= FMath::Square(Shape.Radius))) {
                        Agent.bEscaping = false;
                        Agent.bReplan = true;
                    }
                    if (Response.Mood == EReaction::Watch && !Agent.bErrand && Agent.CanPauseForTalk()) {
                        Agent.bReplan |= !Agent.IsWatching(Now);
                        Agent.WatchUntil = FMath::Max(Agent.WatchUntil, Now + FMythicSensesConfig::Get().WatchSeconds);
                        Moves[i].Forward = (Targets.Rows[Selected].Bounds.Center - Center).GetSafeNormal2D(UE_SMALL_NUMBER, Moves[i].Forward);
                    }
                    continue;
                }

                const auto& Target = Targets.Rows[Selected];
                const FVector Offset = Center - Target.Bounds.Center;
                const double DistanceSquared = Offset.SizeSquared();
                const bool bCanAct = Living->CanRespond(FMassEntityView(Manager, Entity), Attacker, Now);
                const bool bStriking = bCanAct && Combat.IsStriking(Entity, Attacker, Target.Handle);
                const bool bHeldTurn = bStriking || Brain->GetEngagements().Holds(Attacker);
                const bool bGivesUpTurn = bHeldTurn && !bStriking && (Fight.Opponent != Target.Handle.Id || Now >= Fight.ApproachUntil);
                if (bGivesUpTurn) Fight.LastStrikeTurn = Now;
                const bool bReserved = bHeldTurn && !bGivesUpTurn;
                Fight.Opponent = Target.Handle.Id;
                const bool bRecent = Fight.LastStrikeTurn > 0. && Now - Fight.LastStrikeTurn < Decisions.StrikeRotationSeconds;
                const auto Role = FMythicEngagementSlots::RoleFor(Fight.bRanged, Offset, Target.Forward);
                Contenders[NumContenders++] = {.Entity = Entity, .Attacker = Attacker, .DistanceSquared = DistanceSquared, .Target = Selected,
                    .bStriking = bStriking, .bGivesUpTurn = bGivesUpTurn, .bReserved = bReserved, .bRecent = !bReserved && bRecent,
                    .Role = Role, .bCanAct = bCanAct, .bAlarmed = bAlarmed};
            }
        });
        Contenders.SetNum(NumContenders, EAllowShrinking::No);
        // Strikes and turns are shared, so they change after everybody has read them.
        for (int32 i = Contenders.Num() - 1; i >= 0; --i) {
            const auto& Candidate = Contenders[i];
            if (!Candidate.bCanAct) Combat.Cancel(Candidate.Entity);
            else if (!Candidate.bStriking) Combat.CancelStrike(Candidate.Entity);
            if (Candidate.bGivesUpTurn) Brain->ReleaseStrike(Candidate.Attacker);
            // They may have something better to do than fight or run, such as to call for help.
            if (Candidate.bAlarmed) Brain->LookInto(Candidate.Entity, Candidate.Attacker, Now);
            // Somebody who is gone for good leaves nothing to search for.
            if (Candidate.Lost.IsValid() && Targets.Find(Candidate.Lost) != INDEX_NONE) {
                Living->GetSigns()->Notice(Manager, Candidate.Entity, Candidate.Attacker, Candidate.Lost, TAG_Sign_Lost, Candidate.LostAt);
            }
            if (Candidate.Target == INDEX_NONE) Contenders.RemoveAtSwap(i, EAllowShrinking::No);
        }
    }
    Notice(Manager, *Living);

    {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcReservations);
        Contenders.Sort([](const FContender& A, const FContender& B) {
            if (A.bStriking != B.bStriking) return A.bStriking;
            if (A.DistanceSquared != B.DistanceSquared) return A.DistanceSquared < B.DistanceSquared;
            return A.Entity.AsNumber() < B.Entity.AsNumber();
        });
        // Give newcomers a turn before renewing a recent attacker.
        for (const bool bRecent : {false, true}) {
            for (auto& Candidate : Contenders) {
                if (Candidate.bRecent != bRecent) continue;
                const auto& Target = Targets.Rows[Candidate.Target];
                Candidate.Action = Candidate.bStriking ? EMythicEngagementAction::Strike
                    : Brain->RequestStrike(Candidate.Attacker, Target.Handle.Id, Candidate.Role, Target.Definition, Candidate.bCanAct);
            }
        }
    }
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcApproach);
        for (const auto& Candidate : Contenders) {
            const auto Entity = Candidate.Entity;
            auto& Target = Targets.Rows[Candidate.Target];
            const auto& Attacker = Candidate.Attacker;
            const FMassEntityView Row(Manager, Entity);
            const auto& Frame = Row.GetFragmentData<FTransformFragment>().GetTransform();
            const auto& Shape = Row.GetFragmentData<FMythicCombatCapsuleFragment>();
            auto& Fight = Row.GetFragmentData<FMythicNpcFightFragment>();
            auto& Agent = Row.GetFragmentData<FMythicNpcAgentFragment>();
            auto& Move = Row.GetFragmentData<FMassMoveTargetFragment>();
            const auto& Bounds = Target.Bounds;
            const FVector Center = Shape.CenterAt(Frame.GetLocation());
            const FVector Offset = Center - Bounds.Center;
            const bool bStrike = Candidate.Action == EMythicEngagementAction::Strike;
            const bool bNatural = Fight.NaturalWindup > 0.f;
            const double Reach = bNatural ? static_cast<double>(Fight.Reach) + Bounds.Radius : Fight.Reach;
            double RangeSq = Candidate.DistanceSquared;
            bool bStartStrike = false;
            if (!bStrike) {
                Support(Agent, Move, Target, Candidate.Action, Offset, Reach, Shape.Radius, Decisions.SupportSpacing);
            } else if (!Candidate.bStriking || !bNatural) {
                const FVector Outward = Offset.GetSafeNormal2D();
                if (!Candidate.bReserved) {
                    const float Speed = Agent.TopSpeed();
                    Fight.ApproachUntil = Now + Navigation.RetrySeconds + (Speed > 0.f ? Offset.Size2D() / Speed : 0.);
                }
                double HeightSq = 0.;
                if (bNatural) {
                    HeightSq = FMath::Square(Center.Z - Bounds.ClosestAxisPoint(Center).Z);
                    RangeSq = Offset.SizeSquared2D() + HeightSq;
                }
                const double ReachSq = FMath::Square(Reach);
                const bool bInReach = RangeSq <= ReachSq;
                // Lock the corridor at windup so a sidestep can beat the swing.
                const double Lead = Fight.NaturalWindup * FMath::Clamp<double>(
                    FVector::DotProduct(Target.Velocity, -Outward), 0., Agent.TopSpeed());
                const double Stop = bNatural
                    ? FMath::Sqrt(FMath::Max(0., ReachSq - HeightSq)) * Rules.StrikeApproachFraction
                    : Decisions.PursueAcceptanceRadius;
                const bool bFollowThrough = Lead > UE_KINDA_SMALL_NUMBER
                    && Offset.SizeSquared2D() > FMath::Square(FMath::Max(0., Stop - Lead));
                // Weapons cover different distances, so an armed fighter keeps closing in while they swing.
                const bool bClose = bNatural ? bInReach : Offset.SizeSquared2D() <= FMath::Square(Stop);
                const bool bHold = Candidate.bStriking || (bClose && !bFollowThrough);
                const double StandOff = FMath::Max(0., Stop - Shape.Radius) - Lead;
                Agent.Pursue(Bounds.Center + Outward * StandOff, Shape.Radius, bHold);
                if (Agent.bHold) Move.Forward = -Outward;
                bStartStrike = bInReach && !Candidate.bStriking && FVector::DotProduct(Frame.GetRotation().GetForwardVector(), -Outward) > Facing;
            }

            if (!bNatural && Candidate.bCanAct) {
                Combat.Defend(Manager, {Entity, Attacker}, !bStrike && Agent.bHold);
            }
            if (bStartStrike) {
                TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcStartStrikes);
                if (Combat.Start(Manager, Entity, Target.Handle)) Fight.LastStrikeTurn = Now;
                else Brain->ReleaseStrike(Attacker);
            }
        }
    }
}
