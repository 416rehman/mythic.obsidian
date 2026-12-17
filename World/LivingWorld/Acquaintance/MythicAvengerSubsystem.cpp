
#include "World/LivingWorld/Acquaintance/MythicAvengerSubsystem.h"
#include "World/Clock/MythicClockSubsystem.h"

#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/Encounters/EncounterDirector.h"
#include "World/Death/MythicCemeterySubsystem.h"
#include "World/Death/MythicCemeteryRules.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "Objectives/ObjectiveDefinition.h"
#include "Objectives/ObjectiveTracker.h"
#include "Rewards/LootReward.h"
#include "GAS/MythicTags_GAS.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicDirectorSettings.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Player/MythicFactionStandingComponent.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "GameFramework/Pawn.h"
#include "Engine/World.h"


bool UMythicAvengerSubsystem::ShouldCreateAuthoritySubsystem(const UWorld &World) const {
    return UMythicDirectorSettings::Get().bEnableAvengers;
}

void UMythicAvengerSubsystem::OnWorldBeginPlay(UWorld &InWorld) {
    const auto &Config = UMythicDirectorSettings::Get().Avengers;
    Super::OnWorldBeginPlay(InWorld);
    if (InWorld.GetNetMode() == NM_Client) {
        return;
    }

    LivingWorld = InWorld.GetSubsystem<UMythicLivingWorldSubsystem>();

    const UMythicClockSettings *ClockSettings = GetDefault<UMythicClockSettings>();
    const double Interval = ClockSettings ? ClockSettings->CadenceInterval(ClockSettings->AvengerPursuitCadenceId) : 0.0;
    if (ClockSettings) {
        CheckCadenceHandle = UMythicClockSubsystem::RegisterWorldCadence(
            &InWorld, ClockSettings->AvengerPursuitCadenceId, TOptional<uint32>{},
            FSimpleDelegate::CreateUObject(this, &UMythicAvengerSubsystem::HandleAvengerCheck));
    }

    UE_LOG(LogMythLivingWorld, Log,
           TEXT("AvengerSubsystem: live (check=%.0fs, base chance=%.2f, cooldown=%.0fs, telegraph=%.0fs, cap=%d)"),
           Interval, Config.BaseChance, Config.CooldownSeconds, Config.TelegraphDelaySeconds, Config.MaxSimultaneousAvengers);
}

void UMythicAvengerSubsystem::Deinitialize() {
    UMythicClockSubsystem::CancelHandle(GetWorld(), CheckCadenceHandle);
    PendingDispatches.Reset();
    LastDispatchTime.Reset();
    ActiveAvengerObjectives.Reset();
    LivingWorld = nullptr;
    Super::Deinitialize();
}

bool UMythicAvengerSubsystem::IsAuthority() const {
    const UWorld *World = GetWorld();
    return World && World->IsGameWorld() && World->GetNetMode() != NM_Client;
}

int32 UMythicAvengerSubsystem::GetTrackedAvengerCount() const {
    const auto* Director = GetWorld()->GetSubsystem<UMythicEncounterDirector>();
    return Director ? Director->CountPursuers(UMythicDirectorSettings::Get().Avengers.AvengerAssignment) : 0;
}

void UMythicAvengerSubsystem::NotifyNpcKilledByPlayer(const FGuid &Incident, uint32 VictimNameHash, const FText &VictimName,
                                                      FGameplayTag VictimRole, float Significance,
                                                      FMythicFactionId VictimFaction, AMythicPlayerController *KillerPC) {
    const auto &Config = UMythicDirectorSettings::Get().Avengers;
    UWorld *World = GetWorld();
    if (!World || !IsAuthority() || !KillerPC || !Incident.IsValid() || VictimNameHash == 0) {
        return;
    }
    const AMythicPlayerState *KillerPS = KillerPC->GetPlayerState<AMythicPlayerState>();
    if (!KillerPS) {
        return;
    }
    const FString PlayerKey = KillerPS->GetCanonicalPlayerKey();
    if (PlayerKey.IsEmpty() || PendingDispatches.Contains(PlayerKey)) {
        return;
    }

    const UMythicCemeterySubsystem *Cemetery = World->GetSubsystem<UMythicCemeterySubsystem>();
    const FMythicCemeteryConfig &CemeteryConfig =
        Cemetery ? Cemetery->GetConfig() : GetDefault<UMythicWorldSimulationSettings>()->Cemetery;
    const bool bNotable = FMythicCemeteryRules::IsNotableDeath(VictimRole, Significance, CemeteryConfig);

    if (bNotable && !Config.AvengerAssignment.IsValid()) {
        if (!bWarnedMissingContent) {
            bWarnedMissingContent = true;
            UE_LOG(LogMythLivingWorld, Warning,
                   TEXT("Avenger: bEnableAvengers is ON but Avengers.AvengerAssignment is unset — no vengeance will "
                        "dispatch. Author an avenger NPC type tag (CONTENT) to activate the system."));
        }
        return;
    }

    const auto *Relations = KillerPS->GetFactionStanding();
    const float Standing = Relations ? Relations->GetStanding(VictimFaction) : 0.f;
    FRandomStream Roll(GetTypeHash(Incident));

    const double Now = UMythicClockSubsystem::Now(*World);
    const double *Last = LastDispatchTime.Find(PlayerKey);
    const double TimeSinceLast = Last ? (Now - *Last) : TNumericLimits<double>::Max();
    const auto* Director = World->GetSubsystem<UMythicEncounterDirector>();
    if (!Director) return;
    const int32 LiveAvengers = Director->CountPursuers(Config.AvengerAssignment, KillerPC->GetPawn());

    if (!MythicMourning::ShouldSpawnAvenger(bNotable, Standing, TimeSinceLast, LiveAvengers, Roll.GetFraction(), Config)) {
        return;
    }

    if (UObjectiveTracker *Tracker = KillerPC->GetObjectiveTracker()) {
        if (UObjectiveDefinition *Obj = BuildAvengerObjective(VictimName)) {
            Tracker->ServerAddObjective(Obj);
            ActiveAvengerObjectives.Add(Obj);
            while (ActiveAvengerObjectives.Num() > MaxRootedObjectives) {
                ActiveAvengerObjectives.RemoveAt(0, 1, EAllowShrinking::No);
            }
        }
    }

    SubmitAvengerChronicle(VictimFaction, KillerPC->GetPawn(),false);

    FPendingAvengerDispatch Pending;
    Pending.DueTime = Now + FMath::Max(0.0f, Config.TelegraphDelaySeconds);
    Pending.VictimName = VictimName;
    Pending.Faction = VictimFaction;
    Pending.PlacementSeed = Roll.GetCurrentSeed();
    PendingDispatches.Add(PlayerKey, Pending);

    UE_LOG(LogMythLivingWorld, Log, TEXT("Avenger: vengeance for '%s' telegraphed against '%s' (spawns in %.0fs)"),
           *VictimName.ToString(), *PlayerKey, Config.TelegraphDelaySeconds);
}


void UMythicAvengerSubsystem::HandleAvengerCheck() {
    if (!IsAuthority()) {
        return;
    }
    const UWorld *World = GetWorld();
    if (!World) {
        return;
    }
    ProcessDueDispatches(UMythicClockSubsystem::Now(*World));
}

void UMythicAvengerSubsystem::ProcessDueDispatches(double Now) {
    if (PendingDispatches.Num() == 0) {
        return;
    }
    UWorld *World = GetWorld();
    if (!World) {
        return;
    }
    UMythicPlayerRegistrySubsystem *Registry = World->GetSubsystem<UMythicPlayerRegistrySubsystem>();

    TArray<FString> Completed;
    for (const TPair<FString, FPendingAvengerDispatch> &Pair : PendingDispatches) {
        if (Pair.Value.DueTime > Now) {
            continue;
        }
        APawn *TargetPawn = Registry ? Registry->GetPawnForKey(Pair.Key) : nullptr;
        if (!TargetPawn) {
            Completed.Add(Pair.Key);
            UE_LOG(LogMythLivingWorld, Log, TEXT("Avenger: target '%s' gone at dispatch time — vengeance dissolved"), *Pair.Key);
            continue;
        }

        const bool bSpawned = SpawnAvenger(TargetPawn, Pair.Value.PlacementSeed);
        LastDispatchTime.Add(Pair.Key, Now);
        if (bSpawned) {
            SubmitAvengerChronicle(Pair.Value.Faction, TargetPawn, true);
        }
        Completed.Add(Pair.Key);

        UE_LOG(LogMythLivingWorld, Log, TEXT("Avenger: %s after '%s' (for the death of '%s')"),
               bSpawned ? TEXT("an avenger now hunts") : TEXT("no valid ground for an avenger"),
               *Pair.Key, *Pair.Value.VictimName.ToString());
    }
    for (const FString &Key : Completed) {
        PendingDispatches.Remove(Key);
    }
}

bool UMythicAvengerSubsystem::SpawnAvenger(APawn *TargetPawn, int32 PlacementSeed) {
    const auto &Config = UMythicDirectorSettings::Get().Avengers;
    auto* Director = GetWorld()->GetSubsystem<UMythicEncounterDirector>();
    if (!Director || !IsValid(TargetPawn) ||
        Director->CountPursuers(Config.AvengerAssignment, TargetPawn) >= Config.MaxSimultaneousAvengers) return false;
    return Director->RequestEncounter({Config.AvengerAssignment, TargetPawn->GetActorLocation(), Config.MinSpawnDistance,
        Config.MaxSpawnDistance, TargetPawn, 1, PlacementSeed, Config.ScatterRadius}).Count > 0;
}

UObjectiveDefinition *UMythicAvengerSubsystem::BuildAvengerObjective(const FText &VictimName) {
    UObjectiveDefinition *Obj = NewObject<UObjectiveDefinition>(this, NAME_None, RF_Transient);
    if (!Obj) {
        return nullptr;
    }

    Obj->TriggerEventTag = GAS_EVENT_KILL;
    Obj->RequiredCount = 1;
    Obj->bCountByEventMagnitude = false;

    FFormatNamedArguments Args;
    Args.Add(TEXT("Victim"), VictimName);
    Obj->DisplayText = FText::Format(
        FTextFormat(NSLOCTEXT("Mythic", "AvengerTelegraph",
                              "Kin of {Victim} swear vengeance — an avenger seeks you. Face them when they come.")),
        Args);
    Obj->CompletedText = NSLOCTEXT("Mythic", "AvengerAnswered", "The vengeance is answered; the blood-debt is settled.");
    Obj->QuestName = NSLOCTEXT("Mythic", "AvengerGroup", "Vengeance");

    Obj->Rewards.LootReward = NewObject<ULootReward>(Obj);
    Obj->bRepeatable = false;
    return Obj;
}

void UMythicAvengerSubsystem::SubmitAvengerChronicle(FMythicFactionId Faction, APawn *NearPawn, bool bDispatched) {
    UMythicLivingWorldSubsystem *LWS = LivingWorld;
    if (!LWS || !LWS->IsSystemActive()) {
        return;
    }
    UWorld *World = GetWorld();

    FMythicCellCoord Cell;
    if (IsValid(NearPawn)) {
        if (UMythicTerritoryGrid *Grid = LWS->GetTerritoryGrid()) {
            Cell = Grid->WorldToCell(NearPawn->GetActorLocation());
        }
    }

    FMythicWorldEvent Event;
    Event.EventTag = bDispatched ? TAG_LIVINGWORLD_EVENT_SCHEME_COMPLETED : TAG_LIVINGWORLD_EVENT_SCHEME_DISCOVERED;
    Event.PrimaryFaction = Faction;
    Event.Cell = Cell;
    Event.Significance = bDispatched ? 0.7f : 0.55f;
    Event.CategoryFlags = EMythicEventCategory::Scheme;
    LWS->SubmitWorldEvent(Event);
}
