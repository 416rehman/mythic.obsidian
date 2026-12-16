#include "GameModes/MythicCheatManager.h"

#include "Algo/AnyOf.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "GameplayTagsManager.h"
#include "Misc/Parse.h"
#include "Mass/MythicMassWildlife.h"
#include "Mythic.h"
#include "Replication/MythicNpcReplication.h"
#include "Player/MythicAbilityIntentComponent.h"
#include "Player/MythicPlayerController.h"
#include "World/LivingWorld/Creatures/CreatureSpeciesTypes.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicPedFactory.h"

namespace {
constexpr double DefaultSpawnDistance = 600.0;
constexpr double MaxAimSpawnDistance = 7000.0;
constexpr double MinAimSpawnDistance = 250.0;
constexpr double MinAimSurfaceNormalZ = 0.5;

void PrintPedSpawnHelp() {
    UE_LOG(Myth, Display, TEXT("MythSpawnPed [role=Guard] [faction=AzrianRepublic] [count=1] [seed=42]"));
    UE_LOG(Myth, Display, TEXT("MythSpawnPed species=Wolf count=3 (count supports 1 to 16)"));
    UE_LOG(Myth, Display, TEXT("Spawns at your aim or 6 metres ahead. Override with distance=12 direction=ahead|behind|left|right, or at=X,Y,Z (world cm)."));
    UE_LOG(Myth, Display, TEXT("MythSpawnPed list shows registered roles, living factions and available species."));
    UE_LOG(Myth, Display, TEXT("Cheat spawns can appear in view. LivingWorld still checks navigation and clearance."));
}

void PrintPedSpawnCatalog(const UMythicLivingWorldSubsystem &LivingWorld) {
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
        int32 WithAbilitySystem = 0;
    };
    TMap<uint8, FCounts> Counts;
    const auto* World = LivingWorld.GetWorld();
    const auto* Visuals = World->GetSubsystem<UMythicMassWildlifeSubsystem>();
    if (const auto* Live = World->GetSubsystem<UMythicNpcReplicationSubsystem>()) {
        for (const auto& [Entity, View] : Live->GetViews()) {
            const auto& Frame = View.Frame;
            if (!Frame.IsCreature() || Live->HasCorpse(Frame.Instance)) continue;
            auto& Row = Counts.FindOrAdd(Frame.KindIndex);
            ++Row.Active;
            Row.Drawn += Visuals && Visuals->IsDrawn(Frame.Instance);
            Row.WithAbilitySystem += LivingWorld.FindHusk(Entity) != nullptr;
        }
    }
    for (int32 Id = 1; Id <= MAX_uint8; ++Id) {
        const auto *Species = LivingWorld.FindCreatureSpecies(static_cast<uint8>(Id));
        if (Species) {
            const auto Row = Counts.FindRef(Species->SpeciesId);
            UE_LOG(Myth, Display, TEXT("  species=%s (%s) active=%d drawn=%d gas=%d"), *Species->SpeciesTag.ToString(),
                *Species->DisplayName.ToString(), Row.Active, Row.Drawn, Row.WithAbilitySystem);
        }
    }
}

bool ReadPedOptions(const FString &Text, TMap<FString, FString> &Values, FString &Error) {
    constexpr const TCHAR *Keys[] = {
        TEXT("role"), TEXT("faction"), TEXT("species"), TEXT("count"), TEXT("seed"),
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
        Error = FString::Printf(TEXT("Unknown %s '%s'. Use MythSpawnPed list."), Key, **Value);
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
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(MythicPedCheatAim), true, &Pawn);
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
    const FCollisionQueryParams GroundQuery(SCENE_QUERY_STAT(MythicPedCheatGround), true, &Pawn);
    if (Pawn.GetWorld()->LineTraceSingleByObjectType(Ground, Location + GroundTraceHeight, Location - GroundTraceHeight,
            FCollisionObjectQueryParams(ECC_WorldStatic), GroundQuery)) {
        Location.Z = Ground.ImpactPoint.Z;
    }
    return true;
}
}

bool UMythicCheatManager::ProcessConsoleExec(const TCHAR *Cmd, FOutputDevice &Ar, UObject *Executor) {
    const TCHAR *Args = Cmd;
    if (FParse::Command(&Args, TEXT("MythSpawnPed"))) {
        MythSpawnPed(Args);
        return true;
    }
    return Super::ProcessConsoleExec(Cmd, Ar, Executor);
}

void UMythicCheatManager::MythSpawnPed(const FString &Options) {
    const FString Text = Options.TrimStartAndEnd();
    if (Text.Equals(TEXT("help"), ESearchCase::IgnoreCase) || Text == TEXT("?")) {
        PrintPedSpawnHelp();
        return;
    }
    const auto *Controller = Cast<AMythicPlayerController>(GetOuterAPlayerController());
    const APawn *Pawn = Controller ? Controller->GetPawn() : nullptr;
    if (!Controller || !Controller->HasAuthority() || !IsValid(Pawn)) {
        UE_LOG(Myth, Warning, TEXT("MythSpawnPed needs a possessed player on the host or in standalone."));
        return;
    }
    UWorld *World = Pawn->GetWorld();
    const auto *LivingWorld = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World);
    if (!LivingWorld || !LivingWorld->IsSystemActive()) {
        UE_LOG(Myth, Warning, TEXT("LivingWorld is unavailable."));
        return;
    }
    if (Text.Equals(TEXT("list"), ESearchCase::IgnoreCase)) {
        PrintPedSpawnCatalog(*LivingWorld);
        return;
    }

    FMythicPedSpawnRequest Request;
    TMap<FString, FString> Values;
    FString Error;
    if (!ReadPedOptions(Text, Values, Error)
        || !ReadSpawnTag(Values, TEXT("role"), TEXT("NPC.Role."), Request.Role, Error)
        || !ReadSpawnTag(Values, TEXT("faction"), TEXT("Faction."), Request.Faction, Error)
        || !ReadSpawnTag(Values, TEXT("species"), TEXT("Npc.Kind."), Request.Species, Error)
        || !ReadSpawnLocation(Values, *Controller, *Pawn, Request.Location, Error)) {
        UE_LOG(Myth, Warning, TEXT("MythSpawnPed: %s"), *Error);
        return;
    }
    if (const FString *Count = Values.Find(TEXT("count")); Count && !LexTryParseString(Request.Count, **Count)) {
        UE_LOG(Myth, Warning, TEXT("MythSpawnPed count must be an integer."));
        return;
    }
    if (const FString *Seed = Values.Find(TEXT("seed"))) {
        int32 Value = 0;
        if (!LexTryParseString(Value, **Seed)) {
            UE_LOG(Myth, Warning, TEXT("MythSpawnPed seed must be an integer."));
            return;
        }
        Request.Seed = Value;
    }

    const FMythicPedSpawnResult Result = MythicPedFactory::QueueAmbientPeds(*World, Request);
    if (Result.Queued > 0) {
        UE_LOG(Myth, Display, TEXT("MythSpawnPed queued %d/%d at %s for LivingWorld admission."),
            Result.Queued, Result.Requested, *Request.Location.ToCompactString());
    }
    if (!Result.Error.IsEmpty()) {
        UE_LOG(Myth, Warning, TEXT("MythSpawnPed: %s"), *Result.Error);
    }
}
