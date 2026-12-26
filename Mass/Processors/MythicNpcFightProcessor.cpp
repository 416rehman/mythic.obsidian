#include "Mass/Processors/MythicNpcFightProcessor.h"

#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "AI/Party/PartySubsystem.h"
#include "Async/ParallelFor.h"
#include "Debug/MythicLivingWorldDecisionHistory.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/MythicTagComponent.h"
#include "GameFramework/Pawn.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Processors/MythicNpcPathProcessor.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommonFragments.h"
#include "MassEntityView.h"
#include "MassEntitySubsystem.h"
#include "MassExecutionContext.h"
#include "MassMovementFragments.h"
#include "MassNavigationFragments.h"
#include "Player/MythicPlayerState.h"
#include "Replication/MythicMassViewers.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicDecisionSettings.h"
#include "Settings/MythicIdentitySettings.h"
#include "Settings/MythicPopulationSettings.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/EnvironmentController/MythicEnvironmentSubsystem.h"
#include "World/Harvesting/MythicHarvestClaimMembershipSubsystem.h"
#include "World/LivingWorld/Acquaintance/MythicAcquaintanceComponent.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/Social/SocialGraph.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

namespace {
using EReaction = EMythicEncounterMode;

struct FDecision {
    int32 Target = INDEX_NONE;
    EReaction Mood = EReaction::Idle;
    float Score = 0.f;
    double Distance = TNumericLimits<double>::Max();

    bool operator<(const FDecision& Other) const {
        if (Score != Other.Score) return Score > Other.Score;
        if (Distance != Other.Distance) return Distance < Other.Distance;
        return Target < Other.Target;
    }

    bool Retreats() const { return Mood == EReaction::Avoid || Mood == EReaction::Flee; }
};

struct FObserver {
    FMythicEntityId Focus;
    FVector Anchor = FVector::ZeroVector;
    float Awareness = 0.f;
    float Pursuit = 0.f;
    float Temperament = 0.f;
    float Pressure = 0.f;
    float Aggression = 0.f;
    float HuntDrive = 0.f;
    EReaction PreviousMode = EReaction::Idle;
    bool bOrdered = false;
    bool bCanAttack = false;
    FMythicEncounterBias Bias;
    bool bInPursuitRange = false;
    int32 FactionPolicy = INDEX_NONE;
    float PeripheralCosine = -1.f;
    float HomeRadius = 0.f;
    FDecision Choice;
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
    float Support = 0.f;
    double SupportArea = 0.;
    int32 FactionSlot = INDEX_NONE;

    bool SharesPack(const FOpponent& Other) const {
        return Pack && Pack == Other.Pack && Kind == Other.Kind;
    }

    bool SharesGroup(const FOpponent& Other) const {
        return (Group && Group == Other.Group) || (Party != INDEX_NONE && Party == Other.Party);
    }
};

}

struct FMythicNpcNeighbourhood {
    /** Where the state of one NPC lies in memory. */
    struct FReading {
        const FMythicNpcFightFragment* Fight = nullptr;
        const FMythicNpcAgentFragment* Route = nullptr;
        const FMythicHabitatFragment* Kind = nullptr;
        const FMythicIdentityFragment* Identity = nullptr;
        bool bDecides = false;
    };

    struct FPreferences {
        FMythicEncounterBias Bias;
        const FMythicNpcAssignment* Job = nullptr;
        float PeripheralCosine = -1.f;
        int32 FactionPolicy = INDEX_NONE;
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
    TArray<FReading> Readings;
    TArray<FOpponent> Rows;
    TArray<FObserver> Observers;
    FHashTable ById;
    TArray<FMythicFactionId> Factions;
    TArray<TPair<FMythicFactionId, const FMythicNpcAssignment*>> FactionPolicies;
    TArray<FMythicRegard> Standing;
    TArray<FGuid, TInlineAllocator<4>> Parties;
    TMap<FIntPoint, float> Memories;
    TMap<FPreferenceKey, FPreferences> Preferences;
    FGameplayTagContainer Conditions;
    FHashTable ByCell;
    double CellSize = 0.;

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
        FactionPolicies.Reset();
        Standing.Reset();
        Parties.Reset();
        Memories.Reset();
        Conditions.Reset();
        if (const auto* Sky = Living.GetWorld()->GetSubsystem<UMythicEnvironmentSubsystem>()) {
            Conditions.AddTag(Sky->GetDayTimeTag());
            Conditions.AddTag(Sky->GetSeasonTag());
            Conditions.AddTag(Sky->GetWeather());
        }
        // Everybody seen before is known by now, so threads can look these up without adding to them.
        for (auto& [Key, Known] : Preferences) Known = ReadPreferences(Living, Key);
    }

    static FPreferenceKey KeyFor(const FMythicIdentityFragment& Identity) {
        return MakeTuple(Identity.GetKindTag(), Identity.GetRoleTag(), Identity.GetAssignment(), Identity.GetFaction());
    }

    FPreferences ReadPreferences(const UMythicLivingWorldSubsystem& Living, const FPreferenceKey& Key) {
        const auto& [KindTag, Role, Assignment, Faction] = Key;
        FPreferences Result;
        if (const auto* Kind = Living.FindKind(KindTag)) {
            Result.Job = Living.GetRoleCatalog().FindAssignment(Assignment);
            if (Result.Job) Result.PeripheralCosine = FMath::Cos(FMath::DegreesToRadians(Result.Job->PeripheralVisionAngleDegrees));
            Result.Bias = UMythicDecisionSettings::Get().EncounterBias(KindTag, Role,
                Result.Job ? Result.Job->Traits : Kind->Traits, Conditions);
        }
        if (Faction.IsValid()) Result.FactionPolicy = FactionPolicies.AddUnique({Faction, Result.Job});
        return Result;
    }

    void Apply(int32 Index, const FPreferences& Known) {
        auto& Scan = Observers[Index];
        Scan.Bias = Known.Bias;
        Scan.PeripheralCosine = Known.PeripheralCosine;
        Scan.FactionPolicy = Known.FactionPolicy;
    }

    FObserver& Configure(int32 Index, const UMythicLivingWorldSubsystem& Living, const FMythicIdentityFragment& Identity) {
        const auto Key = KeyFor(Identity);
        const auto* Known = Preferences.Find(Key);
        if (!Known) Known = &Preferences.Add(Key, ReadPreferences(Living, Key));
        Apply(Index, *Known);
        return Observers[Index];
    }

    void CaptureRelations(const UMythicLivingWorldSubsystem& Living, const FMassEntityManager& Manager, double Now) {
        const auto* Database = Living.GetFactionDatabase();
        // Two members of one faction may weigh the same opponent differently.
        const int32 Width = FactionPolicies.Num();
        Standing.SetNumZeroed((Factions.Num() + 1) * Width);
        if (Database) {
            const UMythicFactionDatabase::FReadScope Snapshot(*Database);
            for (int32 i = 0; i < Width; ++i) {
                const auto& Policy = FactionPolicies[i];
                Standing[Factions.Num() * Width + i].Faction = Snapshot.RegardFor(Policy.Key, nullptr);
                for (int32 j = 0; j < Factions.Num(); ++j) {
                    Standing[j * Width + i] = Database->RegardBetween(Policy.Key, Factions[j], Policy.Value);
                }
            }
        }

        const auto* Graph = Living.GetSocialGraph();
        if (!Graph || !Graph->GetTotalEdgeCount()) return;
        const auto& Law = UMythicRelationsAndLawSettings::Get();
        for (int32 i = 0; i < Rows.Num(); ++i) {
            const auto Observer = Places[i].bFilled ? Rows[i].Handle.Entity : FMassEntityHandle();
            if (!Observer.IsSet()) continue;
            for (const auto& Contact : Graph->Outgoing(Observer)) {
                if (!Manager.IsEntityActive(Contact.TargetEntity)) continue;
                const auto* Identity = Manager.GetFragmentDataPtr<FMythicIdentityFragment>(Contact.TargetEntity);
                const int32 Other = Identity ? Find(Identity->GetEntityId()) : INDEX_NONE;
                if (Other == INDEX_NONE) continue;
                const float Memory = Law.BondRegard(*Graph, Contact, Now);
                if (Memory != 0.f) Memories.Add({i, Other}, Memory);
            }
        }
    }

    void CaptureStanding(const UMythicLivingWorldSubsystem& Living, const AMythicPlayerState& Player,
                         FOpponent& Other, int32 Index, double Now) {
        const UWorld* World = Player.GetWorld();
        const auto Key = UMythicCombatRelationshipLibrary::ResolveOwnerKey(&Player);
        const auto* Membership = World->GetSubsystem<UMythicHarvestClaimMembershipSubsystem>();
        FGuid Team;
        if (!Membership || !Membership->TryResolveParty(Key, Team)) Team = Other.Handle.Id.GetAuthorityGuid();
        if (Team.IsValid()) Other.Party = Parties.AddUnique(Team);
        const auto* Followers = World->GetSubsystem<UMythicPartySubsystem>();
        if (Followers) {
            for (const auto& Member : Followers->PartyView(Key)) {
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
        const auto* Database = Living.GetFactionDatabase();
        const auto* Reputation = Player.GetFactionStanding();
        if (!Database || FactionPolicies.IsEmpty()) return;
        Other.FactionSlot = Standing.Num() / FactionPolicies.Num();
        const UMythicFactionDatabase::FReadScope View(*Database);
        for (const auto& Policy : FactionPolicies) Standing.Add(FMythicRegard{View.RegardFor(Policy.Key, Reputation)});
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
        if (!Memories.IsEmpty()) Result.Memory = Memories.FindRef({Index, Target});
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
        Out.Rows[Index].bShowsFire = Condition.bShowsFire;
        if (const auto* Player = Pawn->GetPlayerState<AMythicPlayerState>()) {
            Out.CaptureStanding(Living, *Player, Out.Rows[Index], Index, Now);
        }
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
    Scan.Awareness = Fight.Awareness;
    Scan.Pursuit = Fight.Pursuit;
    Scan.Temperament = Fight.Temperament;
    Scan.Anchor = Route.Anchor;
    Scan.PreviousMode = Fight.Reaction;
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
            Self.Support += Other.Strength * (Other.Pursuing.IsValid() ? Rules.EngagedSupportWeight : Rules.NearbySupportWeight);
        }
    });
}

FMythicEncounterUtilityInput ReadFactors(const FOpponent& Self, const FObserver& Scan, const FOpponent& Other,
    double DistanceSquared, const FMythicStance& Disposition, const FMythicEncounterTuning& Tuning) {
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
    const auto Assessment = MythicEncounter::Assess(Input.Threat, Scan.Pressure,
        Self.Strength + Self.Support, Other.Strength + Other.Support, Tuning);
    Input.Advantage = Assessment.Advantage;
    Input.Risk = Assessment.Risk;
    return Input;
}

bool Notices(const FOpponent& Self, const FObserver& Scan, const FOpponent& Other, double DistanceSquared) {
    if (Scan.Focus.IsValid() && Scan.Focus == Other.Handle.Id) return true;
    if (Scan.bOrdered) return false;
    if (Self.Pursuing == Other.Handle.Id) return true;
    if (DistanceSquared > FMath::Square(Scan.Awareness)) return false;
    if (Scan.PeripheralCosine <= -1.f) return true;
    const FVector Offset = Other.Bounds.Center - Self.Bounds.Center;
    const double Dot = Self.Forward.X * Offset.X + Self.Forward.Y * Offset.Y;
    return Dot >= Scan.PeripheralCosine * FMath::Sqrt(Self.Forward.SizeSquared2D() * Offset.SizeSquared2D());
}

/** What Index thinks of Other. Target is the row of Other, or none for somebody who has not arrived. */
FDecision EvaluateEncounter(const FMythicNpcNeighbourhood& Targets, int32 Index, const FOpponent& Other, int32 Target,
    double DistanceSquared, const FMythicKindRelations& Relations, const FMythicEncounterTuning& Tuning) {
    const auto& Self = Targets.Rows[Index];
    const auto& Scan = Targets.Observers[Index];
    // Most of a crowd is out of sight or too far away, so this comes before everything that costs more.
    if (!Notices(Self, Scan, Other, DistanceSquared)) return {};
    const bool bFocus = Scan.Focus.IsValid() && Scan.Focus == Other.Handle.Id;
    const auto Disposition = Relations.Resolve(Self.Kind, Other.Kind, Targets.Regard(Index, Target, Other));
    const auto& Stance = Disposition.Weights;
    const bool bThreatening = Other.Pursuing == Self.Handle.Id;
    if (!bFocus && !bThreatening && !(Other.bShowsFire && Scan.Bias.FireRisk > 0.f) && Disposition.Grievance == 0.f && Stance.Threat <= 0.f
        && Stance.Predation <= 0.f && Stance.Competition <= 0.f) return {};
    const auto Input = ReadFactors(Self, Scan, Other, DistanceSquared, Disposition, Tuning);
    const auto Choice = ChooseMythicEncounterUtility(Input, Tuning);
    if (Choice.Mode == EReaction::Idle || Choice.Mode == EReaction::Watch) return {};
    return {Target, Choice.Mode, Choice.Utility, DistanceSquared};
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
        if (!Notices(Self, Scan, Row, Distance)) return;
        Nearby.Add({Other, EReaction::Idle, 0.f, Distance});
    });
    Nearby.Sort();
    for (int32 i = 0; i < FMath::Min(Limit, Nearby.Num()); ++i) {
        const auto& Entry = Nearby[i];
        const auto& Other = Targets.Rows[Entry.Target];
        const auto Stance = Relations.Resolve(Self.Kind, Other.Kind, Targets.Regard(Index, Entry.Target, Other));
        const auto Input = ReadFactors(Self, Scan, Other, Entry.Distance, Stance, Tuning);
        const bool bSelected = Entry.Target == Decision.Target;
        const TCHAR* Layer = Stance.Layer == EMythicStanceLayer::Memory ? TEXT("Memory")
            : Stance.Layer == EMythicStanceLayer::Faction ? TEXT("Faction") : TEXT("Kind");
        const FString Name = FString::Printf(TEXT("%s #%08X"), *Relations.TagFor(Other.Kind).GetTagLeafName().ToString(),
            GetTypeHash(Other.Handle.Id));
        if (bSelected) {
            const auto Action = StaticEnum<EReaction>()->GetNameStringByValue(static_cast<int64>(Decision.Mood));
            Watch.RecordResponse(FString::Printf(TEXT("%s %s | %s %.2f | readiness %.2f risk %.2f advantage %+.2f%s%s%s"),
                *Action, *Name, Layer, Decision.Score, Input.Readiness, Input.Risk, Input.Advantage,
                Scan.bOrdered ? TEXT(" | ordered") : Input.bHitUs ? TEXT(" | struck") : TEXT(""),
                Input.bHomeIntrusion ? TEXT(" | home") : TEXT(""), Input.Care > 0.f ? TEXT(" | guarding young") : TEXT("")));
        }
        Watch.RecordStance({Other.Bounds.Center, FString::Printf(TEXT("%s | %s"), *Name, Layer),
            FString::Printf(TEXT("threat %.2f food %.2f drive %.2f competition %.2f grievance %.2f%s"),
                Input.Threat, Input.Predation, Input.HuntDrive, Input.Competition, Input.Grievance,
                Input.bTargetShowsFire && Scan.Bias.FireRisk > 0.f ? TEXT(" | fire") : TEXT("")), bSelected});
    }
}
#endif

template<typename F>
void RankCandidates(int32 Index, const FMythicNpcNeighbourhood& Targets, const FMythicKindRelations& Relations,
    const FMythicEncounterTuning& Tuning, F&& Consider) {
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
    const double Range = bChases ? Scan.Pursuit : FMath::Min(Scan.Awareness, Scan.Pursuit);
    Targets.Visit(Self.Bounds.Center, Range, [&](int32 i, const FOpponent& Other, double DistanceSquared) {
        if (i == Index || Self.Handle.Id == Other.Handle.Id) return;
        const auto Next = EvaluateEncounter(Targets, Index, Other, i, DistanceSquared, Relations, Tuning);
        if (Next.Target != INDEX_NONE) Consider(Next);
    });
}

/** The best choice that Index can see, starting from the best one of all. Runs on many threads at once. */
FDecision VisibleResponse(const FMythicCombatSight& Sight, int32 Index, const FDecision& Best, const FMythicNpcNeighbourhood& Targets,
    const FMythicKindRelations& Relations, const FMythicEncounterTuning& Tuning) {
    const auto& Origin = Targets.Rows[Index].Bounds.Center;
    const auto& First = Targets.Rows[Best.Target];
    // A player can be the first blocker on the ray to their own centre.
    if (Sight.Allows(Origin, First.Bounds.Center, First.Handle.GetActor())) return Best;

    // Only an occluded first choice needs the alternatives.
    TArray<FDecision, TInlineAllocator<32>> Options;
    RankCandidates(Index, Targets, Relations, Tuning, [&](FDecision Other) {
        if (Other.Target != Best.Target) Options.Add(Other);
    });
    Options.Heapify();
    while (!Options.IsEmpty()) {
        FDecision Next;
        Options.HeapPop(Next, EAllowShrinking::No);
        const auto& Other = Targets.Rows[Next.Target];
        if (Sight.Allows(Origin, Other.Bounds.Center, Other.Handle.GetActor())) return Next;
    }
    return {};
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
        auto& Scan = Nearby.Configure(Index, *Living, Identity);
        ReadIntent(Scan, Nearby.Rows[Index], *Fight, *Route, Kind, *Living, Now);
        const bool bEngaged = (Fight->Opponent.IsValid() && Party.Contains(Fight->Opponent))
            || (Scan.bOrdered && Party.Contains(Scan.Focus));
        const double Radius = bEngaged ? Range : Scan.Pursuit;
        Survey->Ranges.Add({FMath::Square(Radius), bEngaged});
        Survey->SearchRadius = FMath::Max(Survey->SearchRadius, Radius);
    }
    Nearby.CaptureRelations(*Living, Manager, Now);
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
    Other.Bounds.Center = Center;
    GatherSupport(Other, Targets, Tuning.Utility);
    bool bConcealed = true;
    Targets.Visit(Center, Survey->SearchRadius, [&](int32 Index, const FOpponent& Self, double DistanceSq) {
        if (!Survey->Ranges.IsValidIndex(Index)) return;
        const auto& Range = Survey->Ranges[Index];
        const auto& Scan = Targets.Observers[Index];
        if (!bConcealed || !Scan.bCanAttack || DistanceSq > Range.DistanceSq || Range.DistanceSq <= 0.) return;
        if (!Range.bEngaged) {
            const auto Response = EvaluateEncounter(Targets, Index, Other, INDEX_NONE, DistanceSq, Survey->Relations, Tuning);
            if (Response.Mood == EReaction::Idle || Response.Retreats()) return;
        }
        bConcealed = !Survey->Sight.Allows(Self.Bounds.Center, Center);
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
    auto* Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
    const double Now = UMythicClockSubsystem::Now(World);
    auto &Combat = Living->MassCombat();
    Combat.Advance(Manager, *Brain, Now);
    if (!UMythicClockSubsystem::TryStepCadence(&World, GetDefault<UMythicClockSettings>()->NpcCombatCadenceId, LastDecision)) return;
    Brain->NoteFightDecision(Now);
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcDecision);
    auto& Targets = *Neighbours;
    const auto& Tuning = MythicEncounter::GetTuning();
    const auto& Rules = Tuning.Utility;
    const auto& Relations = Living->GetKindRelations();
    const auto& Decisions = UMythicDecisionSettings::Get();
    const int32 Batch = FMath::Max(1, Decisions.Utility.MinParallelDecisions);
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcReadiness);
        Targets.Reset(Rules.PackSupportRadius, *Living, Views ? Views->GetInstances().Num() : 0);
        Agents.ParallelForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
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
                const auto Condition = ReadReadiness(*Living, Entity, Conditions[i], Ids[i].GetEntityId(), Fight, Now, Tuning, Views);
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
                // A keeper's call outranks ambient threats. A hit can still interrupt the trip.
                const bool bDecides = !bRidden && !(bTrained && Routes[i].bTravel && Now >= Fight.RememberUntil);
                Targets.Readings[View->Slot] = {&Fight, &Routes[i], Kinds.IsEmpty() ? nullptr : &Kinds[i], &Ids[i], bDecides};
                Targets.Observers[View->Slot] = {};
                auto& Place = Targets.Places[View->Slot] = Targets.PlaceFor(Row);
                const auto* Known = Targets.Preferences.Find(Targets.KeyFor(Ids[i]));
                if (Known) Targets.Apply(View->Slot, *Known);
                else Place.bNewKind = true;
            }
        });
        // Everybody shares these lists, so they are filled in the order of the public rows.
        for (int32 Slot = 0; Slot < Targets.Places.Num(); ++Slot) {
            const auto& Place = Targets.Places[Slot];
            if (!Place.bFilled) continue;
            Targets.Index(Slot);
            if (Place.bNewKind) Targets.Configure(Slot, *Living, *Targets.Readings[Slot].Identity);
        }
    }
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcRelationships);
        Targets.CaptureRelations(*Living, Manager, Now);
        GatherPlayers(World, *Living, Targets, Now);
    }
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcGatherSupport);
        ParallelFor(TEXT("MythicNpcSupport"), Targets.Rows.Num(), Batch, [&](int32 Index) {
            if (!Targets.Places[Index].bFilled) return;
            auto& Self = Targets.Rows[Index];
            // Players come after everybody who has a reading.
            if (Targets.Readings.IsValidIndex(Index)) {
                const auto& Reading = Targets.Readings[Index];
                Self.FactionSlot = Targets.Places[Index].FactionSlot;
                if (Reading.bDecides) ReadIntent(Targets.Observers[Index], Self, *Reading.Fight, *Reading.Route, Reading.Kind, *Living, Now);
            }
            GatherSupport(Self, Targets, Rules);
        });
    }
    const FMythicCombatSight Sight(World);
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcRankTargets);
        ParallelFor(TEXT("MythicNpcScoring"), Targets.Rows.Num(), Batch, [&](int32 Index) {
            auto& Scan = Targets.Observers[Index];
            if (!Targets.Places[Index].bFilled || Scan.Pursuit <= 0.f) return;
            RankCandidates(Index, Targets, Relations, Tuning, [&](FDecision Next) {
                if (Next < Scan.Choice) Scan.Choice = Next;
            });
            if (Scan.Choice.Target != INDEX_NONE && !(Scan.bOrdered && Scan.bCanAttack)) {
                Scan.Choice = VisibleResponse(Sight, Index, Scan.Choice, Targets, Relations, Tuning);
            }
        });
    }
    Contenders.Reset();
    const float Facing = GetDefault<UMythicCombatSettings>()->NpcStrikeMinFacingDot;
#if WITH_GAMEPLAY_DEBUGGER
    const bool bWatched = FMythicLivingWorldDecisionHistory::HasWatches(World);
#endif
    const auto& Navigation = UMythicPopulationSettings::Get().Agents;
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcChoose);
        Agents.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
            if (Chunk.DoesArchetypeHaveTag<FMythicRiddenTag>()) return;
            const auto Identities = Chunk.GetFragmentView<FMythicIdentityFragment>();
            const auto Kinds = Chunk.GetFragmentView<FMythicHabitatFragment>();
            const auto Transforms = Chunk.GetFragmentView<FTransformFragment>();
            const auto Shapes = Chunk.GetFragmentView<FMythicCombatCapsuleFragment>();
            auto Fights = Chunk.GetMutableFragmentView<FMythicNpcFightFragment>();
            auto Routes = Chunk.GetMutableFragmentView<FMythicNpcAgentFragment>();
            for (int32 i = 0; i < Chunk.GetNumEntities(); ++i) {
                auto& Fight = Fights[i];
                auto& Agent = Routes[i];
                if (Agent.bUrgent || (Fight.SightIndex == INDEX_NONE && !Agent.bEngaged && !Agent.bEscaping)) continue;
                Fight.bAssessed = true;
                const auto Entity = Chunk.GetEntity(i);
                const auto& Identity = Identities[i];
                const auto& Attacker = Identity.GetEntityId();
                const auto& Frame = Transforms[i].GetTransform();
                const auto& Shape = Shapes[i];
                const FVector Center = Shape.CenterAt(Frame.GetLocation());
                const auto* Kind = Kinds.IsEmpty() ? nullptr : &Kinds[i];
                const auto Response = Fight.SightIndex == INDEX_NONE ? FDecision() : Targets.Observers[Fight.SightIndex].Choice;
#if WITH_GAMEPLAY_DEBUGGER
                if (bWatched) {
                    if (const auto Watch = FMythicLivingWorldDecisionHistory::Find(World, Attacker)) {
                        DescribeEncounter(*Watch, Fight.SightIndex, Response, Targets, Relations, Tuning);
                    }
                }
#endif
                const int32 Selected = Response.Target;
                Fight.Reaction = Response.Mood;
                if (Selected == INDEX_NONE || Response.Retreats()) {
                    if (Agent.bEngaged) {
                        Fight.Opponent.Reset();
                        Agent.bEngaged = Agent.bHold = false;
                        Agent.bReplan = true;
                        Combat.Cancel(Entity);
                        Brain->ReleaseStrike(Attacker);
                    }
                    if (Response.Retreats() && Agent.GaitSpeed() > 0.f) {
                        Retreat(Agent, Fight, Kind, Targets.Rows[Fight.SightIndex], Targets.Rows[Selected], Response.Mood, Now);
                    } else if (Agent.bEscaping && (Now >= Fight.RetreatUntil || Fight.SightIndex == INDEX_NONE
                        || FVector::DistSquaredXY(Center, Agent.CombatGoal) <= FMath::Square(Shape.Radius))) {
                        Agent.bEscaping = false;
                        Agent.bReplan = true;
                    }
                    continue;
                }

                const auto& Target = Targets.Rows[Selected];
                const FVector Offset = Center - Target.Bounds.Center;
                const double DistanceSquared = Offset.SizeSquared();
                const bool bCanAct = Living->CanRespond(FMassEntityView(Manager, Entity), Attacker, Now);
                const bool bStriking = bCanAct && Combat.IsStriking(Entity, Attacker, Target.Handle);
                if (!bCanAct) Combat.Cancel(Entity);
                else if (!bStriking) Combat.CancelStrike(Entity);
                bool bReserved = bStriking || Brain->GetEngagements().Holds(Attacker);
                if (bReserved && !bStriking && (Fight.Opponent != Target.Handle.Id || Now >= Fight.ApproachUntil)) {
                    Brain->ReleaseStrike(Attacker);
                    Fight.LastStrikeTurn = Now;
                    bReserved = false;
                }
                Fight.Opponent = Target.Handle.Id;
                const bool bRecent = Fight.LastStrikeTurn > 0. && Now - Fight.LastStrikeTurn < Decisions.StrikeRotationSeconds;
                const auto Role = FMythicEngagementSlots::RoleFor(Fight.bRanged, Offset, Target.Forward);
                Contenders.Add({Entity, DistanceSquared, Selected, bStriking, bReserved, !bReserved && bRecent, Role, bCanAct});
            }
        });
    }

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
                const auto& Id = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Candidate.Entity).GetEntityId();
                Candidate.Action = Candidate.bStriking ? EMythicEngagementAction::Strike
                    : Brain->RequestStrike(Id, Target.Handle.Id, Candidate.Role, Target.Definition, Candidate.bCanAct);
            }
        }
    }
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcApproach);
        for (const auto& Candidate : Contenders) {
            const auto Entity = Candidate.Entity;
            auto& Target = Targets.Rows[Candidate.Target];
            const FMassEntityView Row(Manager, Entity);
            const auto& Attacker = Row.GetFragmentData<FMythicIdentityFragment>().GetEntityId();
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
                const bool bHold = Candidate.bStriking || (bInReach && !bFollowThrough);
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
