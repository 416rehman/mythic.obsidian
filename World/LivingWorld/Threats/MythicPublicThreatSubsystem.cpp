#include "World/LivingWorld/Threats/MythicPublicThreatSubsystem.h"
#include "World/Clock/MythicClockSubsystem.h"

#include "AbilitySystemComponent.h"
#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/Creatures/MythicCreatureCharacter.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "Player/MythicFactionStandingComponent.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicDeveloperSettings.h"
#include "UI/HUD/MythicHudNotice.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

namespace {
constexpr double ThreatLifetimeSeconds = 45.0;
constexpr double WitnessLifetimeSeconds = 10.0;
constexpr int32 MaxActiveThreats = 128;
constexpr int32 MaxPendingDefenses = 128;
constexpr int32 MaxRecentResolutions = 64;
constexpr int32 MaxReportedWitnessIds = 4;
constexpr int32 MaxOwnerDepth = 8;

UMythicLivingWorldSubsystem *ResolveDefenseLivingWorld(const UWorld *World) {
    const UGameInstance *GameInstance = World && World->GetNetMode() != NM_Client ? World->GetGameInstance() : nullptr;
    UMythicLivingWorldSubsystem *LivingWorld = GameInstance ? GameInstance->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
    return LivingWorld && LivingWorld->IsSystemActive() ? LivingWorld : nullptr;
}

bool FindDefenseSettlement(UMythicLivingWorldSubsystem &LivingWorld, const FVector &Location,
                           FMythicSettlementData &OutSettlement, FMythicCellCoord &OutCell) {
    const UMythicTerritoryGrid *Grid = LivingWorld.GetTerritoryGrid();
    if (!Grid) {
        return false;
    }

    OutCell = Grid->WorldToCell(Location);
    const FVector CellOffset = Location - Grid->CellToWorld(OutCell);
    const float HalfCell = Grid->GetCellSize() * 0.5f;
    if (FMath::Abs(CellOffset.X) > HalfCell || FMath::Abs(CellOffset.Y) > HalfCell
        || !LivingWorld.CopySettlementAtCell(OutCell, OutSettlement) || OutSettlement.SettlementId == INDEX_NONE
        || OutSettlement.bIsHostileCamp || !OutSettlement.GoverningFaction.IsValid()) {
        return false;
    }

    const UMythicFactionDatabase *Factions = LivingWorld.GetFactionDatabase();
    FMythicFactionData Faction;
    return Factions && Factions->GetFaction(OutSettlement.GoverningFaction, Faction);
}

bool IsCurrentDefenseNPC(const AMythicNPCCharacter &NPC, const UWorld *World) {
    const UMythicLifeComponent *Life = NPC.LifeComponent;
    return IsValid(&NPC) && NPC.GetWorld() == World && NPC.HasAuthority() && !NPC.IsHidden()
        && NPC.IsBodyReadyForLocalPresentation() && NPC.GetNPCDataRef().EntityId.IsValid()
        && Life && Life->IsInitialized() && !Life->IsDead();
}

bool IsProtectedResident(const AMythicNPCCharacter &NPC, FMythicFactionId Faction) {
    const UAbilitySystemComponent *Abilities = NPC.GetAbilitySystemComponent();
    const auto *Brain = NPC.FindComponentByClass<UMythicCognitiveBrainComponent>();
    if (NPC.IsA<AMythicCreatureCharacter>() || !Abilities || !Abilities->HasMatchingGameplayTag(AI_KIND_HUMANOID)
        || Abilities->HasMatchingGameplayTag(AI_KIND_CREATURE) || !Brain || Brain->GetFaction() != Faction) {
        return false;
    }

    const FGameplayTag Role = Brain->GetRole();
    return Role.MatchesTag(TAG_NPC_ROLE_CIVILIAN) || Role.MatchesTag(TAG_NPC_ROLE_FARMER)
        || Role.MatchesTag(TAG_NPC_ROLE_MERCHANT) || Role.MatchesTag(TAG_NPC_ROLE_LABORER)
        || Role.MatchesTag(TAG_NPC_ROLE_FISHER) || Role.MatchesTag(TAG_NPC_ROLE_SOCIALITE)
        || Role.MatchesTag(TAG_NPC_ROLE_NOBLE) || Role.MatchesTag(TAG_NPC_ROLE_GUARD)
        || Role.MatchesTag(TAG_NPC_ROLE_SOLDIER) || Role.MatchesTag(TAG_NPC_ROLE_BEGGAR);
}

const AMythicPlayerState *GetResponsiblePlayer(AActor *Actor) {
    for (int32 Depth = 0; IsValid(Actor) && Depth < MaxOwnerDepth; ++Depth, Actor = Actor->GetOwner()) {
        APawn *Pawn = nullptr;
        AController *Controller = nullptr;
        APlayerState *PlayerState = nullptr;
        UMythicGameplayEffectContextLibrary::ResolveInstigator(Actor, Pawn, Controller, PlayerState);
        if (const auto *Player = Cast<AMythicPlayerState>(PlayerState)) {
            return Player;
        }
        if (const APawn *Instigator = Actor->GetInstigator(); IsValid(Instigator) && Instigator != Actor) {
            if (const auto *Player = Instigator->GetPlayerState<AMythicPlayerState>()) {
                return Player;
            }
        }
    }
    return nullptr;
}

const FMythicFactionRecognitionRule *FindDefenseRule(const UMythicLivingWorldSubsystem &LivingWorld,
                                                    FMythicFactionId Faction) {
    const UMythicFactionDatabase *Factions = LivingWorld.GetFactionDatabase();
    FMythicFactionData FactionData;
    if (!Factions || !Factions->GetFaction(Faction, FactionData)) {
        return nullptr;
    }

    return GetDefault<UMythicDeveloperSettings>()->FactionRecognitionRules.FindByPredicate(
        [&FactionData](const FMythicFactionRecognitionRule &Candidate) {
            return Candidate.Faction == FactionData.FactionTag && Candidate.Event == TAG_LIVINGWORLD_EVENT_PUBLIC_DEFENSE_CONFIRMED;
        });
}
}

bool UMythicPublicThreatSubsystem::ShouldCreateSubsystem(UObject *Outer) const {
    const UWorld *World = Cast<UWorld>(Outer);
    return World && World->IsGameWorld() && World->GetNetMode() != NM_Client;
}

void UMythicPublicThreatSubsystem::RecordHarm(AMythicNPCCharacter &Threat, AMythicNPCCharacter &ProtectedVictim) {
    UWorld *World = GetWorld();
    UMythicLivingWorldSubsystem *LivingWorld = ResolveDefenseLivingWorld(World);
    if (!LivingWorld || &Threat == &ProtectedVictim || !IsCurrentDefenseNPC(Threat, World)
        || !IsCurrentDefenseNPC(ProtectedVictim, World) || Threat.LifeComponent->GetHealth() <= 0.0f
        || GetResponsiblePlayer(&Threat) || GetResponsiblePlayer(&ProtectedVictim)) {
        return;
    }

    FMythicSettlementData Settlement;
    FMythicCellCoord Cell;
    const FVector Location = ProtectedVictim.GetActorLocation();
    if (FindDefenseSettlement(*LivingWorld, Location, Settlement, Cell)
        && IsProtectedResident(ProtectedVictim, Settlement.GoverningFaction)) {
        RegisterThreat(Threat, Settlement, Cell, Location, EMythicPublicThreatSource::HarmToResident, {});
    }
}

bool UMythicPublicThreatSubsystem::DeclarePublicThreat(AMythicNPCCharacter *Threat, AActor *ResponsibleActor) {
    UWorld *World = GetWorld();
    UMythicLivingWorldSubsystem *LivingWorld = ResolveDefenseLivingWorld(World);
    if (!LivingWorld || !IsValid(Threat) || !IsCurrentDefenseNPC(*Threat, World) || Threat->LifeComponent->GetHealth() <= 0.0f
        || GetResponsiblePlayer(Threat) || (ResponsibleActor && (!IsValid(ResponsibleActor)
            || ResponsibleActor->GetWorld() != World || !ResponsibleActor->HasAuthority()))) {
        return false;
    }

    FMythicSettlementData Settlement;
    FMythicCellCoord Cell;
    const FVector Location = Threat->GetActorLocation();
    if (!FindDefenseSettlement(*LivingWorld, Location, Settlement, Cell)) {
        return false;
    }

    const AMythicPlayerState *ResponsiblePlayer = GetResponsiblePlayer(ResponsibleActor);
    return RegisterThreat(*Threat, Settlement, Cell, Location, EMythicPublicThreatSource::Scripted,
                          ResponsiblePlayer ? ResponsiblePlayer->GetCanonicalPlayerKey() : FString());
}

bool UMythicPublicThreatSubsystem::ClearPublicThreat(AMythicNPCCharacter *Threat) {
    UWorld *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client || !IsValid(Threat) || Threat->GetWorld() != World || !Threat->HasAuthority()) {
        return false;
    }

    FActiveThreat Removed;
    if (!ActiveThreats.RemoveAndCopyValue(Threat->GetNPCDataRef().EntityId, Removed)) {
        return false;
    }
    Removed.Resolution.Outcome = EMythicPublicDefenseOutcome::Cleared;
    Removed.Resolution.WorldTime = UMythicClockSubsystem::Now(*World);
    StoreResolution(MoveTemp(Removed.Resolution));
    return true;
}

bool UMythicPublicThreatSubsystem::CanDefendAgainstThreat(const AMythicNPCCharacter &Threat, const FString &PlayerKey) const {
    UMythicLivingWorldSubsystem *LivingWorld = ResolveDefenseLivingWorld(GetWorld());
    const FActiveThreat *Active = LivingWorld ? FindCurrentThreat(Threat, *LivingWorld) : nullptr;
    return Active && !PlayerKey.IsEmpty() && PlayerKey != Active->ResponsiblePlayerKey;
}

const UMythicPublicThreatSubsystem::FActiveThreat *UMythicPublicThreatSubsystem::FindCurrentThreat(
    const AMythicNPCCharacter &Threat, UMythicLivingWorldSubsystem &LivingWorld) const {
    const UWorld *World = GetWorld();
    const FActiveThreat *Active = ActiveThreats.Find(Threat.GetNPCDataRef().EntityId);
    if (!World || !Active || Active->HasExpired(UMythicClockSubsystem::Now(*World)) || !IsCurrentDefenseNPC(Threat, World)) {
        return nullptr;
    }

    FMythicSettlementData Settlement;
    FMythicCellCoord Cell;
    return FindDefenseSettlement(LivingWorld, Threat.GetActorLocation(), Settlement, Cell)
        && Settlement.SettlementId == Active->SettlementId && Settlement.GoverningFaction == Active->Resolution.Faction
        ? Active : nullptr;
}

bool UMythicPublicThreatSubsystem::RegisterThreat(const AMythicNPCCharacter &Threat, const FMythicSettlementData &Settlement,
                                                 FMythicCellCoord Cell, const FVector &Location,
                                                 EMythicPublicThreatSource Source, FString ResponsiblePlayerKey) {
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    const FMythicEntityId EntityId = Threat.GetNPCDataRef().EntityId;
    if (FActiveThreat *Existing = ActiveThreats.Find(EntityId); Existing && !Existing->HasExpired(Now)) {
        if (Existing->SettlementId != Settlement.SettlementId || Existing->Resolution.Faction != Settlement.GoverningFaction) {
            return false;
        }
        if (Existing->ResponsiblePlayerKey.IsEmpty()) {
            Existing->ResponsiblePlayerKey = MoveTemp(ResponsiblePlayerKey);
        }
        if (Source == EMythicPublicThreatSource::Scripted && Existing->Resolution.Source != Source) {
            Existing->Resolution.Source = Source;
            Existing->Resolution.WorldTime = Now;
            StoreResolution(Existing->Resolution);
        }
        Existing->ExpiresAt = Now + ThreatLifetimeSeconds;
        return true;
    }

    PruneExpired(Now);
    if (ActiveThreats.Num() >= MaxActiveThreats) {
        return false;
    }

    FActiveThreat &Active = ActiveThreats.Add(EntityId);
    Active.SettlementId = Settlement.SettlementId;
    Active.ResponsiblePlayerKey = MoveTemp(ResponsiblePlayerKey);
    Active.ExpiresAt = Now + ThreatLifetimeSeconds;
    Active.Resolution.IncidentId = FGuid::NewGuid();
    Active.Resolution.ThreatEntityId = EntityId;
    Active.Resolution.ThreatActorName = Threat.GetFName();
    Active.Resolution.SettlementName = Settlement.DisplayName;
    Active.Resolution.Faction = Settlement.GoverningFaction;
    Active.Resolution.Location = Location;
    Active.Resolution.Cell = Cell;
    Active.Resolution.Source = Source;
    Active.Resolution.WorldTime = Now;
    StoreResolution(Active.Resolution);
    return true;
}

void UMythicPublicThreatSubsystem::ResolveKilledThreat(AMythicNPCCharacter &Threat, APawn &Defender,
                                                      const FString &DefenderKey, bool bDefenderStartedFight) {
    UWorld *World = GetWorld();
    UMythicLivingWorldSubsystem *LivingWorld = ResolveDefenseLivingWorld(World);
    const auto *Player = Defender.GetPlayerState<AMythicPlayerState>();
    if (!LivingWorld || !IsCurrentDefenseNPC(Threat, World) || Threat.LifeComponent->GetHealth() > 0.0f
        || !IsValid(&Defender) || Defender.GetWorld() != World || !Defender.HasAuthority() || !Player
        || DefenderKey.IsEmpty() || Player->GetCanonicalPlayerKey() != DefenderKey) {
        return;
    }

    const double Now = UMythicClockSubsystem::Now(*World);
    PruneExpired(Now);
    FActiveThreat Active;
    if (!ActiveThreats.RemoveAndCopyValue(Threat.GetNPCDataRef().EntityId, Active)) {
        return;
    }

    FMythicPublicDefenseResolution &Resolution = Active.Resolution;
    Resolution.ThreatActorName = Threat.GetFName();
    Resolution.DefenderActorName = Defender.GetFName();
    Resolution.Location = Threat.GetActorLocation();
    Resolution.WorldTime = Now;
    FMythicSettlementData Settlement;
    UMythicActionEventSubsystem *ActionEvents = World->GetSubsystem<UMythicActionEventSubsystem>();
    if (!FindDefenseSettlement(*LivingWorld, Resolution.Location, Settlement, Resolution.Cell)
        || Settlement.SettlementId != Active.SettlementId || Settlement.GoverningFaction != Resolution.Faction) {
        Resolution.Outcome = EMythicPublicDefenseOutcome::OutsideJurisdiction;
    } else if (DefenderKey == Active.ResponsiblePlayerKey) {
        Resolution.Outcome = EMythicPublicDefenseOutcome::ResponsiblePlayer;
    } else if (bDefenderStartedFight) {
        Resolution.Outcome = EMythicPublicDefenseOutcome::DefenderInitiated;
    } else if (PendingDefenses.Num() >= MaxPendingDefenses || !ActionEvents) {
        Resolution.Outcome = EMythicPublicDefenseOutcome::QueueExpired;
    } else {
        Resolution.Outcome = EMythicPublicDefenseOutcome::AwaitingWitness;
    }
    StoreResolution(Resolution);
    if (Resolution.Outcome != EMythicPublicDefenseOutcome::AwaitingWitness) {
        return;
    }

    FPendingDefense &Pending = PendingDefenses.Add(Resolution.IncidentId);
    Pending.Resolution = Resolution;
    Pending.Defender = &Defender;
    Pending.DefenderKey = DefenderKey;
    Pending.ExpiresAt = Now + WitnessLifetimeSeconds;

    FMythicActionEvent Action;
    Action.Perpetrator = &Defender;
    Action.Victim = &Threat;
    Action.ActionTag = TAG_LIVINGWORLD_ACTION_PUBLIC_DEFENSE;
    Action.CategoryFlags = EMythicEventCategory::Combat;
    Action.OverrideCell = Resolution.Cell;
    Action.IncidentId = Resolution.IncidentId;
    Action.SubjectEntityId = Resolution.ThreatEntityId;
    Action.PerpPlayerKey = DefenderKey;
    Action.DefenseFaction = Resolution.Faction;
    ActionEvents->SubmitAction(Action);
}

bool UMythicPublicThreatSubsystem::TakePendingDefense(const FMythicPendingActionEvent &Event, FPendingDefense &Out) {
    const UWorld *World = GetWorld();
    const FPendingDefense *Pending = PendingDefenses.Find(Event.IncidentId);
    if (!World || World->GetNetMode() == NM_Client || !Pending
        || Event.WorldEvent.EventTag != TAG_LIVINGWORLD_ACTION_PUBLIC_DEFENSE
        || Event.SubjectEntityId != Pending->Resolution.ThreatEntityId || Event.DefenseFaction != Pending->Resolution.Faction
        || Event.PerpPlayerKey != Pending->DefenderKey || Event.Perpetrator.Get() != Pending->Defender.Get()) {
        return false;
    }
    return PendingDefenses.RemoveAndCopyValue(Event.IncidentId, Out);
}

void UMythicPublicThreatSubsystem::CompleteDefenseWitnessPass(const FMythicPendingActionEvent &Event,
                                                             TConstArrayView<FMythicEntityId> WitnessIds) {
    FPendingDefense Pending;
    if (!TakePendingDefense(Event, Pending)) {
        return;
    }

    FMythicPublicDefenseResolution &Resolution = Pending.Resolution;
    UWorld *World = GetWorld();
    if (Pending.ExpiresAt < UMythicClockSubsystem::Now(*World)) {
        Resolution.Outcome = EMythicPublicDefenseOutcome::QueueExpired;
        StoreResolution(MoveTemp(Resolution));
        return;
    }

    for (const FMythicEntityId &WitnessId : WitnessIds) {
        if (Resolution.WitnessIds.Num() >= MaxReportedWitnessIds) {
            break;
        }
        if (WitnessId.IsValid() && WitnessId != Resolution.ThreatEntityId) {
            Resolution.WitnessIds.AddUnique(WitnessId);
        }
    }
    if (Resolution.WitnessIds.IsEmpty()) {
        Resolution.Outcome = EMythicPublicDefenseOutcome::NoWitness;
        StoreResolution(MoveTemp(Resolution));
        return;
    }

    UMythicLivingWorldSubsystem *LivingWorld = ResolveDefenseLivingWorld(World);
    if (!LivingWorld) {
        Resolution.Outcome = EMythicPublicDefenseOutcome::QueueExpired;
        StoreResolution(MoveTemp(Resolution));
        return;
    }

    Resolution.Outcome = EMythicPublicDefenseOutcome::Confirmed;
    FMythicWorldEvent Confirmed = Event.WorldEvent;
    Confirmed.PrimaryFaction = Resolution.Faction;
    Confirmed.EventTag = TAG_LIVINGWORLD_EVENT_PUBLIC_DEFENSE_CONFIRMED;
    Confirmed.VictimEntityId = Resolution.ThreatEntityId;
    Confirmed.Significance = 1.0f;
    Confirmed.CategoryFlags = EMythicEventCategory::Social;
    LivingWorld->SubmitWorldEvent(Confirmed);

    const FMythicFactionRecognitionRule *Rule = FindDefenseRule(*LivingWorld, Resolution.Faction);
    const float ConfiguredDelta = Rule && FMath::IsFinite(Rule->StandingDelta) ? Rule->StandingDelta : 0.0f;
    if (ConfiguredDelta != 0.0f) {
        const auto *Registry = World->GetSubsystem<UMythicPlayerRegistrySubsystem>();
        AMythicPlayerState *Player = Registry ? Registry->GetPlayerStateForKey(Pending.DefenderKey) : nullptr;
        UMythicFactionStandingComponent *Standing = Player ? Player->GetFactionStanding() : nullptr;
        if (!Standing || !Pending.Defender.IsValid() || Pending.Defender->GetPlayerState() != Player) {
            Resolution.Outcome = EMythicPublicDefenseOutcome::NoStandingAccount;
        } else {
            const float PriorStanding = Standing->GetStanding(Resolution.Faction);
            Standing->ServerAdjustStanding(Resolution.Faction, ConfiguredDelta);
            Resolution.StandingGain = Standing->GetStanding(Resolution.Faction) - PriorStanding;
            AMythicPlayerController *Controller = Registry->GetPlayerControllerForKey(Pending.DefenderKey);
            if (Controller && Resolution.StandingGain != 0.0f) {
                FMythicHudNotice Notice;
                Notice.Kind = EMythicNoticeKind::Progression;
                Notice.Text = NSLOCTEXT("MythicPublicDefense", "TownDefended", "Town defended");
                const FNumberFormattingOptions SignedNumber = FNumberFormattingOptions().SetAlwaysSign(true);
                Notice.Detail = FText::Format(NSLOCTEXT("MythicPublicDefense", "StandingChange", "{0}. Faction standing {1}"),
                    Resolution.SettlementName, FText::AsNumber(Resolution.StandingGain, &SignedNumber));
                Controller->ClientRaiseHudNotice(Notice);
            }
        }
    }
    StoreResolution(MoveTemp(Resolution));
}

void UMythicPublicThreatSubsystem::DiscardDefenseWitnessPass(const FMythicPendingActionEvent &Event) {
    FPendingDefense Pending;
    if (TakePendingDefense(Event, Pending)) {
        Pending.Resolution.Outcome = EMythicPublicDefenseOutcome::QueueExpired;
        StoreResolution(MoveTemp(Pending.Resolution));
    }
}

void UMythicPublicThreatSubsystem::PruneExpired(double Now) {
    for (auto It = ActiveThreats.CreateIterator(); It; ++It) {
        if (It.Value().HasExpired(Now)) {
            It.RemoveCurrent();
        }
    }
    for (auto It = PendingDefenses.CreateIterator(); It; ++It) {
        if (It.Value().ExpiresAt < Now) {
            It.Value().Resolution.Outcome = EMythicPublicDefenseOutcome::QueueExpired;
            StoreResolution(MoveTemp(It.Value().Resolution));
            It.RemoveCurrent();
        }
    }
}

void UMythicPublicThreatSubsystem::VisitDefenseMarkers(double Now, bool bIncludeOpen, bool bIncludeResolved,
    TFunctionRef<bool(const FMythicPublicDefenseResolution&)> Visit) const {
    if (bIncludeOpen) {
        for (const auto& Pair : ActiveThreats) {
            if (!Pair.Value.HasExpired(Now) && !Visit(Pair.Value.Resolution)) {
                return;
            }
        }
        for (const auto& Pair : PendingDefenses) {
            if (Pair.Value.ExpiresAt >= Now && !Visit(Pair.Value.Resolution)) {
                return;
            }
        }
    }
    if (bIncludeResolved) {
        for (int32 Index = RecentResolutions.Num() - 1; Index >= 0; --Index) {
            const auto& Record = RecentResolutions[Index];
            if (Record.Outcome != EMythicPublicDefenseOutcome::Active
                && Record.Outcome != EMythicPublicDefenseOutcome::AwaitingWitness && !Visit(Record)) {
                return;
            }
        }
    }
}

void UMythicPublicThreatSubsystem::StoreResolution(FMythicPublicDefenseResolution Resolution) {
    RecentResolutions.RemoveAll([&Resolution](const FMythicPublicDefenseResolution &Previous) {
        return Previous.IncidentId == Resolution.IncidentId;
    });
    if (RecentResolutions.Num() >= MaxRecentResolutions) {
        RecentResolutions.RemoveAt(0, 1, EAllowShrinking::No);
    }
    UE_LOG(LogMythLivingWorld, Verbose, TEXT("Public defense: Incident=%s Outcome=%d Faction=%d Witnesses=%d Standing=%.2f"),
           *Resolution.IncidentId.ToString(EGuidFormats::Short), static_cast<int32>(Resolution.Outcome),
           static_cast<int32>(Resolution.Faction.Index), Resolution.WitnessIds.Num(), Resolution.StandingGain);
    RecentResolutions.Add(MoveTemp(Resolution));
}
