#include "GameModes/MythicCheatManager.h"

#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "Algo/AnyOf.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "GameplayTagsManager.h"
#include "Misc/Parse.h"
#include "Mass/MythicNpcPresentation.h"
#include "Mass/MythicNpcAgent.h"
#include "MassCommonFragments.h"
#include "MassEntitySubsystem.h"
#include "MassEntityView.h"
#include "MassNavigationFragments.h"
#include "Settings/MythicPopulationSettings.h"
#include "Mythic.h"
#include "Replication/MythicNpcReplication.h"
#include "Player/MythicAbilityIntentComponent.h"
#include "Player/MythicPlayerController.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/LivingWorld/Crime/MythicJusticeSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindTypes.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/LivingWorld/Relations/MythicRegard.h"
#include "World/LivingWorld/Senses/MythicEyes.h"
#include "World/LivingWorld/Settlements/MythicTownLife.h"
#include "World/LivingWorld/Settlements/SettlementRegistry.h"
#include "World/LivingWorld/Social/MythicNpcMinds.h"

namespace {
constexpr double DefaultSpawnDistance = 600.0;
constexpr double MaxAimSpawnDistance = 7000.0;
constexpr double MinAimSpawnDistance = 250.0;
constexpr double MinAimSurfaceNormalZ = 0.5;

void PrintNpcSpawnHelp() {
    UE_LOG(Myth, Display, TEXT("MythSpawnNpc [role=Guard] [faction=AzrianRepublic] [count=1] [seed=42]"));
    UE_LOG(Myth, Display, TEXT("MythSpawnNpc kind=Wolf count=3"));
    UE_LOG(Myth, Display, TEXT("Spawns at your aim or 6 metres ahead. Override with distance=12 direction=ahead|behind|left|right, or at=X,Y,Z (world cm)."));
    UE_LOG(Myth, Display, TEXT("MythSpawnNpc list shows registered roles, living factions and available kinds."));
#if WITH_EDITOR
    UE_LOG(Myth, Display, TEXT("MythSpawnNpc compare reports moving server/client position differences in single-process PIE."));
#endif
    UE_LOG(Myth, Display, TEXT("MythSpawnNpc inspect [count] checks drawn agents against the ground and combat queries, and lists whom the nearest people know, what they feel and what they remember."));
    UE_LOG(Myth, Display, TEXT("MythSpawnNpc why [count] lists what the nearest people could go and do, what each thing is worth to them and what it costs."));
    UE_LOG(Myth, Display, TEXT("Cheat spawns can appear in view. LivingWorld still checks navigation and clearance."));
}

void PrintNpcSpawnCatalog(const UMythicLivingWorldSubsystem &LivingWorld) {
    for (const auto& Role : LivingWorld.GetRoleCatalog().Rows) {
        UE_LOG(Myth, Display, TEXT("  role=%s (%s)"), *Role.Archetype.RoleTag.ToString(), *Role.Archetype.DisplayName.ToString());
    }
    if (const auto *Factions = LivingWorld.GetFactionDatabase()) {
        Factions->ForEachAliveFaction([](FMythicFactionId, const FMythicFactionData &Faction) {
            UE_LOG(Myth, Display, TEXT("  faction=%s (%s)"), *Faction.FactionTag.ToString(), *Faction.DisplayName.ToString());
        });
    }
    struct FCounts {
        int32 Active = 0;
        int32 Drawn = 0;
    };
    TMap<FMythicKindId, FCounts> Counts;
    const auto* World = LivingWorld.GetWorld();
    const auto* Visuals = World->GetSubsystem<UMythicNpcPresentationSubsystem>();
    if (const auto* Live = World->GetSubsystem<UMythicNpcReplicationSubsystem>()) {
        for (const auto& [Entity, View] : Live->GetViews()) {
            const auto& Frame = View.Frame;
            if (!Frame.IsCharacter()) continue;
            auto& Row = Counts.FindOrAdd(Frame.KindId);
            ++Row.Active;
            Row.Drawn += Visuals && Visuals->IsDrawn(Frame.Instance);
        }
    }
    for (const auto& Definition : LivingWorld.GetKindDefinitions()) {
        const auto& Profile = Definition->Profile;
        const auto Row = Counts.FindRef(LivingWorld.GetKindRelations().Find(Profile.KindTag));
        UE_LOG(Myth, Display, TEXT("  kind=%s (%s) active=%d drawn=%d"), *Profile.KindTag.ToString(),
            *Profile.DisplayName.ToString(), Row.Active, Row.Drawn);
    }
}

/** Calls Visit for up to Count people, the closest to Viewer first. */
void VisitNearestPeople(const UMythicLivingWorldSubsystem& Living, const APawn& Viewer, int32 Count,
    TFunctionRef<void(const FMythicIdentityFragment&, double Distance)> Visit) {
    const auto* Mass = Living.GetWorld()->GetSubsystem<UMassEntitySubsystem>();
    const auto* Live = Living.GetWorld()->GetSubsystem<UMythicNpcReplicationSubsystem>();
    if (!Mass || !Live) return;
    struct FPerson {
        FMassEntityHandle Entity;
        double Distance;
    };
    TArray<FPerson> People;
    for (const auto& [Entity, View] : Live->GetViews()) {
        const auto* Kind = View.Frame.IsCharacter() ? Living.FindKind(View.Frame.KindId) : nullptr;
        if (Kind && Kind->HasHands()) People.Add({Entity, FVector::Dist(Viewer.GetActorLocation(), View.Frame.Motion.Location)});
    }
    People.Sort([](const FPerson& A, const FPerson& B) { return A.Distance < B.Distance; });
    for (int32 I = 0; I < FMath::Min(Count, People.Num()); ++I) {
        const auto Row = FMassEntityView::TryMakeView(Mass->GetEntityManager(), People[I].Entity);
        const auto* Identity = Row.IsSet() ? Row.GetFragmentDataPtr<FMythicIdentityFragment>() : nullptr;
        if (Identity) Visit(*Identity, People[I].Distance);
    }
}

void ExplainErrands(const UMythicLivingWorldSubsystem& Living, const APawn& Viewer, int32 Count) {
    const auto* Brains = Living.GetWorld()->GetSubsystem<UMythicCognitiveBrainSubsystem>();
    if (!Brains) return;
    const auto& World = *Living.GetWorld();
    const auto Self = MythicCurrency::ResolveEntityId(&Viewer);
    if (const auto* Justice = World.GetSubsystem<UMythicJusticeSubsystem>()) {
        for (const auto& Line : Justice->Describe(Self)) UE_LOG(Myth, Display, TEXT("Law %s"), *Line);
    }
    const double Now = UMythicClockSubsystem::Now(World);
    VisitNearestPeople(Living, Viewer, Count, [&](const FMythicIdentityFragment& Identity, double Distance) {
        const auto& Id = Identity.GetEntityId();
        UE_LOG(Myth, Display, TEXT("Why %s %s at %.0f m"), *Id.ToDebugString(), *Identity.GetRoleTag().ToString(), Distance / 100.);
        UE_LOG(Myth, Display, TEXT("Why   thinks of you: %s"), *MythicRegard::Between(World, Id, Self).Describe());
        for (const auto& Line : Brains->ExplainErrands(Id)) UE_LOG(Myth, Display, TEXT("Why   %s"), *Line);
        for (const auto& Line : FMythicEyes::Explain(Living, MythicCurrency::ResolveNpc(World, Id), Id, Now)) {
            UE_LOG(Myth, Display, TEXT("Why   %s"), *Line);
        }
    });
}

void DescribeMinds(const UMythicLivingWorldSubsystem& Living, const APawn& Viewer, int32 Count) {
    const double Now = UMythicClockSubsystem::Now(*Living.GetWorld());
    VisitNearestPeople(Living, Viewer, Count, [&](const FMythicIdentityFragment& Identity, double Distance) {
        const auto& Id = Identity.GetEntityId();
        UE_LOG(Myth, Display, TEXT("Mind %s %s at %.0f m"), *Id.ToDebugString(), *Living.GetMinds()->NamePerson(Id), Distance / 100.);
        for (const auto& Line : Living.GetMinds()->Describe(Id, Now)) UE_LOG(Myth, Display, TEXT("Mind   %s"), *Line);
    });
}

void InspectAgents(UWorld& World, const UMythicLivingWorldSubsystem& Living, const APawn& Viewer) {
    const auto* Mass = World.GetSubsystem<UMassEntitySubsystem>();
    const auto* Live = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
    const auto* Presentation = World.GetSubsystem<UMythicNpcPresentationSubsystem>();
    const auto* Minds = World.GetSubsystem<UMythicCognitiveBrainSubsystem>();
    if (!Mass || !Live) return;
    const auto& Manager = Mass->GetEntityManager();
    FMythicCombatQueryFilter Filter;
    Filter.SourceActor = &Viewer;
    Filter.bIncludeActors = false;
    Filter.bFilterByHarm = true;
    TArray<FMythicCombatQueryHit> Found;
    for (const auto& [Entity, View] : Live->GetViews()) {
        const auto& Frame = View.Frame;
        if (Frame.IsSite()) continue;
        const bool bDrawn = Presentation && Presentation->IsDrawn(Frame.Instance);
        if (!bDrawn && (World.GetNetMode() != NM_DedicatedServer ||
            FVector::DistSquared(Viewer.GetActorLocation(), Frame.Motion.Location) > FMath::Square(UMythicPopulationSettings::Get().MaxDistance))) continue;
        const auto Row = FMassEntityView::TryMakeView(Manager, Entity);
        if (!Row.IsSet()) continue;
        const auto* Fight = Row.GetFragmentDataPtr<FMythicNpcFightFragment>();
        if (!Fight) continue;
        const auto& Identity = Row.GetFragmentData<FMythicIdentityFragment>();
        const auto& Shape = Row.GetFragmentData<FMythicCombatCapsuleFragment>();
        const FVector Feet = Row.GetFragmentData<FTransformFragment>().GetTransform().GetLocation();
        const FVector Center = Shape.CenterAt(Feet);
        FMythicCombatQueryResolver::QuerySphere(World, Center, Shape.Radius, Filter, Found);
        const bool bContact = Found.ContainsByPredicate([Entity](const auto& Hit) { return Hit.MassEntity == Entity; });
        const auto Visual = Presentation ? Presentation->FindVisual(Frame.Instance) : FMassEntityHandle{};
        const auto* Motion = Visual.IsSet() && Manager.IsEntityActive(Visual) ? Manager.GetFragmentDataPtr<FMythicMassPresentationMotion>(Visual) : nullptr;
        const auto& Agent = Row.GetFragmentData<FMythicNpcAgentFragment>();
        const auto Lift = FVector::UpVector * FMath::Max(Shape.HalfHeight, UMythicPopulationSettings::Get().Agents.FloorTolerance);
        FHitResult Floor;
        const bool bFloor = World.LineTraceSingleByObjectType(Floor, Feet + Lift, Feet - Lift, FCollisionObjectQueryParams(ECC_WorldStatic),
            FCollisionQueryParams(SCENE_QUERY_STAT(MythicInspectFloor), true));
        UE_LOG(Myth, Display, TEXT("Agent id=%s kind=%s role=%s position=%.1f,%.1f,%.1f distance=%.1f radius=%.1f ")
            TEXT("clearance=%.1f floor=%d normal=%.3f offset=%.1f grid=%d hit=%d speed=%d gait=%.1f ")
            TEXT("moving=%d queue=%d escape=%d hold=%d mood=%d opponent=%s turn=%.3f hp=%d errand=%s"),
            *Identity.GetEntityId().ToDebugString(), *Identity.GetKindTag().ToString(), *Identity.GetRoleTag().ToString(),
            Feet.X, Feet.Y, Feet.Z, FVector::Distance(Center, Viewer.GetActorLocation()), Shape.Radius,
            bFloor ? Feet.Z - Floor.ImpactPoint.Z : 0., bFloor, Agent.Floor.Normal.Z,
            Motion ? FVector::Distance(Motion->LastTransform.GetLocation(), Frame.Motion.Location) : 0.,
            Row.HasTag<FMassInNavigationObstacleGridTag>(), bContact, Frame.Motion.Speed, Agent.TopSpeed(),
            Row.GetFragmentData<FMythicNpcAnimationFragment>().bMoving, Agent.bQueued || Agent.Request != 0,
            Agent.bEscaping, Agent.bHold, static_cast<int32>(Fight->Reaction), *Fight->Opponent.ToDebugString(), Fight->LastStrikeTurn,
            Frame.Vitality, Minds ? *Minds->DescribeErrand(Identity.GetEntityId()) : TEXT(""));
    }
}

bool ReadNpcOptions(const FString &Text, TMap<FString, FString> &Values, FString &Error) {
    constexpr const TCHAR *Keys[] = {
        TEXT("role"), TEXT("faction"), TEXT("kind"), TEXT("count"), TEXT("seed"),
        TEXT("distance"), TEXT("direction"), TEXT("at")
    };
    const TCHAR *Cursor = *Text;
    FString Token;
    while (FParse::Token(Cursor, Token, true)) {
        FString Key;
        FString Value;
        if (!Token.Split(TEXT("="), &Key, &Value) || Value.IsEmpty()) {
            Error = FString::Printf(TEXT("Expected name=value, got '%s'."), *Token);
            return false;
        }
        Key.ToLowerInline();
        if (!Algo::AnyOf(Keys, [&Key](const TCHAR *Known) { return Key == Known; })) {
            Error = FString::Printf(TEXT("Unknown option '%s'."), *Key);
            return false;
        }
        if (Values.Contains(Key)) {
            Error = FString::Printf(TEXT("Option '%s' was specified twice."), *Key);
            return false;
        }
        Values.Add(MoveTemp(Key), MoveTemp(Value));
    }
    return true;
}

bool ReadSpawnTag(const TMap<FString, FString> &Options, const TCHAR *Key, const TCHAR *Prefix, FGameplayTag &Tag, FString &Error) {
    const FString *Value = Options.Find(Key);
    if (!Value) {
        return true;
    }
    const FString TagText = Value->StartsWith(Prefix, ESearchCase::IgnoreCase) ? *Value : Prefix + *Value;
    Tag = UGameplayTagsManager::Get().RequestGameplayTag(FName(*TagText), false);
    if (!Tag.IsValid()) {
        Error = FString::Printf(TEXT("Unknown %s '%s'. Use MythSpawnNpc list."), Key, **Value);
        return false;
    }
    return true;
}

bool FindAimedSpawnLocation(const AMythicPlayerController &Controller, const APawn &Pawn, FVector &Location) {
    FVector Origin;
    FVector Ray;
    if (!Controller.AbilityIntentComponent || !Controller.AbilityIntentComponent->TryGetAimRay(Origin, Ray)) {
        FRotator ViewRotation;
        Controller.GetPlayerViewPoint(Origin, ViewRotation);
        Ray = ViewRotation.Vector();
    }
    const FVector PawnLocation = Pawn.GetActorLocation();
    if (Origin.ContainsNaN() || Ray.ContainsNaN() || Ray.IsNearlyZero()) {
        return false;
    }
    FHitResult Hit;
    const double TraceLength = MaxAimSpawnDistance + FVector::Distance(Origin, PawnLocation);
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(MythicNpcCheatAim), true, &Pawn);
    if (!Pawn.GetWorld()->LineTraceSingleByChannel(Hit, Origin, Origin + Ray * TraceLength, ECC_Visibility, Query)
        || Hit.ImpactNormal.Z < MinAimSurfaceNormalZ) {
        return false;
    }
    const double DistanceSquared = FVector::DistSquaredXY(PawnLocation, Hit.ImpactPoint);
    if (DistanceSquared < FMath::Square(MinAimSpawnDistance) || DistanceSquared > FMath::Square(MaxAimSpawnDistance)) {
        return false;
    }

    Location = Hit.ImpactPoint;
    return true;
}

bool ReadSpawnLocation(const TMap<FString, FString> &Options, const AMythicPlayerController &Controller,
                       const APawn &Pawn, FVector &Location, FString &Error) {
    if (const FString *Point = Options.Find(TEXT("at"))) {
        if (Options.Contains(TEXT("distance")) || Options.Contains(TEXT("direction"))) {
            Error = TEXT("Use either at=X,Y,Z or distance and direction.");
            return false;
        }
        TArray<FString> Axes;
        Point->ParseIntoArray(Axes, TEXT(","), false);
        if (Axes.Num() != 3 || !LexTryParseString(Location.X, *Axes[0]) || !LexTryParseString(Location.Y, *Axes[1])
            || !LexTryParseString(Location.Z, *Axes[2]) || !FMath::IsFinite(Location.X) || !FMath::IsFinite(Location.Y)
            || !FMath::IsFinite(Location.Z)) {
            Error = TEXT("Use three finite world coordinates separated by commas: at=X,Y,Z.");
            return false;
        }
        return true;
    }

    const FString *Distance = Options.Find(TEXT("distance"));
    const FString *Direction = Options.Find(TEXT("direction"));
    if (!Distance && !Direction && FindAimedSpawnLocation(Controller, Pawn, Location)) {
        return true;
    }

    double Metres = DefaultSpawnDistance / 100.0;
    if (Distance && (!LexTryParseString(Metres, **Distance) || !FMath::IsFinite(Metres) || Metres < 6.0 || Metres > 70.0)) {
        Error = TEXT("distance is in metres and must be between 6 and 70.");
        return false;
    }

    FVector Forward = Controller.GetControlRotation().Vector().GetSafeNormal2D();
    if (Forward.IsNearlyZero()) {
        Forward = Pawn.GetActorForwardVector().GetSafeNormal2D();
    }
    FVector Heading = Forward;
    if (Direction && !Direction->Equals(TEXT("ahead"), ESearchCase::IgnoreCase)) {
        if (Direction->Equals(TEXT("behind"), ESearchCase::IgnoreCase)) {
            Heading = -Forward;
        } else if (Direction->Equals(TEXT("left"), ESearchCase::IgnoreCase)) {
            Heading = FVector(Forward.Y, -Forward.X, 0.0);
        } else if (Direction->Equals(TEXT("right"), ESearchCase::IgnoreCase)) {
            Heading = FVector(-Forward.Y, Forward.X, 0.0);
        } else {
            Error = TEXT("direction must be behind, ahead, left, or right.");
            return false;
        }
    }

    Location = Pawn.GetActorLocation() + Heading * (Metres * 100.0);
    if (const auto *Character = Cast<ACharacter>(&Pawn)) {
        Location.Z -= Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    }
    const FVector GroundTraceHeight(0.0, 0.0, 600.0);
    FHitResult Ground;
    const FCollisionQueryParams GroundQuery(SCENE_QUERY_STAT(MythicNpcCheatGround), true, &Pawn);
    if (Pawn.GetWorld()->LineTraceSingleByObjectType(Ground, Location + GroundTraceHeight, Location - GroundTraceHeight,
            FCollisionObjectQueryParams(ECC_WorldStatic), GroundQuery)) {
        Location.Z = Ground.ImpactPoint.Z;
    }
    return true;
}
}

bool UMythicCheatManager::ProcessConsoleExec(const TCHAR *Cmd, FOutputDevice &Ar, UObject *Executor) {
    const TCHAR *Args = Cmd;
    if (FParse::Command(&Args, TEXT("MythSpawnNpc"))) {
        MythSpawnNpc(Args);
        return true;
    }
    return Super::ProcessConsoleExec(Cmd, Ar, Executor);
}

void UMythicCheatManager::MythSpawnNpc(const FString &Options) {
    const FString Text = Options.TrimStartAndEnd();
    if (Text.Equals(TEXT("help"), ESearchCase::IgnoreCase) || Text == TEXT("?")) {
        PrintNpcSpawnHelp();
        return;
    }
    const auto *Controller = Cast<AMythicPlayerController>(GetOuterAPlayerController());
    const APawn *Pawn = Controller ? Controller->GetPawn() : nullptr;
    if (!Controller || !Controller->HasAuthority() || !IsValid(Pawn)) {
        UE_LOG(Myth, Warning, TEXT("MythSpawnNpc needs a possessed player on the host or in standalone."));
        return;
    }
    UWorld *World = Pawn->GetWorld();
    const auto *LivingWorld = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World);
    if (!LivingWorld || !LivingWorld->IsSystemActive()) {
        UE_LOG(Myth, Warning, TEXT("LivingWorld is unavailable."));
        return;
    }
    if (Text.Equals(TEXT("list"), ESearchCase::IgnoreCase)) {
        PrintNpcSpawnCatalog(*LivingWorld);
        for (const int32 Id : LivingWorld->GetSettlementRegistry()->GetActiveIds()) {
            for (const FString& Line : LivingWorld->GetTownLife()->Describe(Id)) UE_LOG(Myth, Display, TEXT("%s"), *Line);
        }
        return;
    }

#if WITH_EDITOR
    if (Text.Equals(TEXT("compare"), ESearchCase::IgnoreCase)) {
        const auto* Server = World->GetSubsystem<UMythicNpcReplicationSubsystem>();
        for (const auto& Peer : GEngine->GetWorldContexts()) {
            auto* Client = Peer.World();
            if (!Client || Client->GetNetMode() != NM_Client || !Server) continue;
            const auto* Local = Client->GetSubsystem<UMythicNpcReplicationSubsystem>();
            if (!Local) continue;
            FString Metrics;
            for (const auto& [Entity, View] : Local->GetViews()) {
                const auto* Auth = Server->Find(Server->Resolve(View.Frame.Instance));
                if (!Auth || !Auth->Frame.Vitality || !Auth->Frame.IsCharacter()) continue;
                const FVector& Target = Auth->Frame.Motion.Location;
                const double Distance = FVector::Dist(Pawn->GetActorLocation(), Target);
                const double Gap = FVector::Dist(Target, View.Frame.Motion.Location);
                const double VisualGap = FVector::Dist(Target, View.Sample(UMythicClockSubsystem::Now(*Client)).GetLocation());
                Metrics.Appendf(TEXT("%d,%.0f,%d,%.1f,%.1f "), View.Frame.Instance.EmbodimentGeneration,
                    Distance, Auth->Frame.Motion.Speed, Gap, VisualGap);
            }
            UE_LOG(Myth, Display, TEXT("NetPoseStats %s"), *Metrics);
        }
        return;
    }
#endif
    const bool bInspect = Text.StartsWith(TEXT("inspect"), ESearchCase::IgnoreCase);
    if (bInspect || Text.StartsWith(TEXT("why"), ESearchCase::IgnoreCase)) {
        FString Count;
        Text.Split(TEXT(" "), nullptr, &Count);
        const int32 People = FMath::Max(1, FCString::Atoi(*Count));
        if (bInspect) {
            InspectAgents(*World, *LivingWorld, *Pawn);
            DescribeMinds(*LivingWorld, *Pawn, People);
        } else {
            ExplainErrands(*LivingWorld, *Pawn, People);
        }
        return;
    }

    FMythicNpcSpawnRequest Request;
    TMap<FString, FString> Values;
    FString Error;
    if (!ReadNpcOptions(Text, Values, Error)
        || !ReadSpawnTag(Values, TEXT("role"), TEXT("NPC.Role."), Request.Role, Error)
        || !ReadSpawnTag(Values, TEXT("faction"), TEXT("Faction."), Request.Faction, Error)
        || !ReadSpawnTag(Values, TEXT("kind"), TEXT("Npc.Kind."), Request.Kind, Error)
        || !ReadSpawnLocation(Values, *Controller, *Pawn, Request.Location, Error)) {
        UE_LOG(Myth, Warning, TEXT("MythSpawnNpc: %s"), *Error);
        return;
    }
    if (const FString *Count = Values.Find(TEXT("count")); Count && !LexTryParseString(Request.Count, **Count)) {
        UE_LOG(Myth, Warning, TEXT("MythSpawnNpc count must be an integer."));
        return;
    }
    if (const FString *Seed = Values.Find(TEXT("seed"))) {
        int32 Value = 0;
        if (!LexTryParseString(Value, **Seed)) {
            UE_LOG(Myth, Warning, TEXT("MythSpawnNpc seed must be an integer."));
            return;
        }
        Request.Seed = Value;
    }

    const FMythicNpcSpawnResult Result = MythicNpcSpawner::QueueAmbientNpcs(*World, Request);
    if (Result.Queued > 0) {
        UE_LOG(Myth, Display, TEXT("MythSpawnNpc queued %d/%d at %s for LivingWorld admission."),
            Result.Queued, Result.Requested, *Request.Location.ToCompactString());
    }
    if (!Result.Error.IsEmpty()) {
        UE_LOG(Myth, Warning, TEXT("MythSpawnNpc: %s"), *Result.Error);
    }
}
