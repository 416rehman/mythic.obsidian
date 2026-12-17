#include "World/LivingWorld/Threats/MythicPublicThreatSubsystem.h"
#include "World/Clock/MythicClockSubsystem.h"

#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommonFragments.h"
#include "MassEntityView.h"
#include "Engine/World.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "Player/MythicFactionStandingComponent.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "UI/HUD/MythicHudNotice.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/Spawn/MythicDomesticPopulation.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

namespace {
UMythicLivingWorldSubsystem *ResolveDefenseLivingWorld(const UWorld *World) {
    UMythicLivingWorldSubsystem *LivingWorld = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World);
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

FMassEntityView DefenseParticipant(const UWorld& World, const FMythicEntityId& Id) {
    const auto Npc = MythicCurrency::ResolveNpc(World, Id);
    if (!Npc.IsSet() || Npc.HasTag<FMythicDeadTag>() || !Npc.GetFragmentDataPtr<FTransformFragment>()) return {};
    const auto* Domestic = Npc.GetFragmentDataPtr<FMythicDomesticFragment>();
    if (Domestic && Domestic->Owner.IsValid()) return {};
    const auto* Condition = Npc.GetFragmentDataPtr<FMythicConditionFragment>();
    return Condition && !Condition->Values.Life.IsDead() ? Npc : FMassEntityView{};
}

const AMythicPlayerState *GetResponsiblePlayer(AActor *Actor) {
    for (; IsValid(Actor); Actor = Actor->GetOwner()) {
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

    return GetDefault<UMythicRelationsAndLawSettings>()->FactionRecognitionRules.FindByPredicate(
        [&FactionData](const FMythicFactionRecognitionRule &Candidate) {
            return Candidate.Faction == FactionData.FactionTag && Candidate.Event == TAG_LIVINGWORLD_EVENT_PUBLIC_DEFENSE_CONFIRMED;
        });
}
}

void UMythicPublicThreatSubsystem::RecordHarm(const FMythicEntityId& Threat, const FMythicEntityId& Victim) {
    auto* World = GetWorld();
    auto* Living = ResolveDefenseLivingWorld(World);
    if (!Living || Threat == Victim) return;
    const auto Resident = DefenseParticipant(*World, Victim);
    if (!Resident.IsSet()) return;
    const auto& Identity = Resident.GetFragmentData<FMythicIdentityFragment>();
    const auto* Role = MythicNpcSpawner::GetRoles().Find(Identity.GetRoleTag());
    if (!Role || !Role->bProtectedResident || !DefenseParticipant(*World, Threat).IsSet()) return;

    FMythicSettlementData Settlement;
    FMythicCellCoord Cell;
    const auto Location = Resident.GetFragmentData<FTransformFragment>().GetTransform().GetLocation();
    if (FindDefenseSettlement(*Living, Location, Settlement, Cell) && Identity.GetFaction() == Settlement.GoverningFaction) {
        RegisterThreat(Threat, Settlement, Cell, Location, EMythicPublicThreatSource::HarmToResident, {});
    }
}

bool UMythicPublicThreatSubsystem::DeclarePublicThreat(const FMythicEntityId& Threat, AActor* ResponsibleActor) {
    auto* World = GetWorld();
    auto* LivingWorld = ResolveDefenseLivingWorld(World);
    if (!LivingWorld || (ResponsibleActor && (!IsValid(ResponsibleActor) || ResponsibleActor->GetWorld() != World
        || !ResponsibleActor->HasAuthority()))) return false;
    const auto Npc = DefenseParticipant(*World, Threat);
    if (!Npc.IsSet()) return false;

    FMythicSettlementData Settlement;
    FMythicCellCoord Cell;
    const auto Location = Npc.GetFragmentData<FTransformFragment>().GetTransform().GetLocation();
    if (!FindDefenseSettlement(*LivingWorld, Location, Settlement, Cell)) {
        return false;
    }

    const AMythicPlayerState *ResponsiblePlayer = GetResponsiblePlayer(ResponsibleActor);
    return RegisterThreat(Threat, Settlement, Cell, Location, EMythicPublicThreatSource::Scripted,
                          ResponsiblePlayer ? ResponsiblePlayer->GetCanonicalPlayerKey() : FString());
}

bool UMythicPublicThreatSubsystem::ClearPublicThreat(const FMythicEntityId& Threat) {
    auto *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client) return false;

    FActiveThreat Removed;
    if (!ActiveThreats.RemoveAndCopyValue(Threat, Removed)) {
        return false;
    }
    Removed.Resolution.Outcome = EMythicPublicDefenseOutcome::Cleared;
    Removed.Resolution.WorldTime = UMythicClockSubsystem::Now(*World);
    StoreResolution(MoveTemp(Removed.Resolution));
    return true;
}

bool UMythicPublicThreatSubsystem::CanDefendAgainstThreat(const FMythicEntityId& Threat, const FString& PlayerKey) const {
    const auto* Active = ActiveThreats.Find(Threat);
    if (!Active || PlayerKey.IsEmpty() || PlayerKey == Active->ResponsiblePlayerKey) return false;
    const auto* World = GetWorld();
    auto* Living = ResolveDefenseLivingWorld(World);
    if (!Living || Active->HasExpired(UMythicClockSubsystem::Now(*World))) return false;
    const auto Npc = DefenseParticipant(*World, Threat);
    if (!Npc.IsSet()) return false;
    FMythicSettlementData Settlement;
    FMythicCellCoord Cell;
    const auto Location = Npc.GetFragmentData<FTransformFragment>().GetTransform().GetLocation();
    return FindDefenseSettlement(*Living, Location, Settlement, Cell)
        && Settlement.SettlementId == Active->SettlementId && Settlement.GoverningFaction == Active->Resolution.Faction;
}

bool UMythicPublicThreatSubsystem::RegisterThreat(const FMythicEntityId& EntityId, const FMythicSettlementData &Settlement,
                                                 FMythicCellCoord Cell, const FVector &Location,
                                                 EMythicPublicThreatSource Source, FString ResponsiblePlayerKey) {
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    const double ExpiresAt = Now + UMythicRelationsAndLawSettings::Get().PublicThreatSeconds;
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
        Existing->ExpiresAt = ExpiresAt;
        return true;
    }

    PruneExpired(Now);
    FActiveThreat &Active = ActiveThreats.Add(EntityId);
    Active.SettlementId = Settlement.SettlementId;
    Active.ResponsiblePlayerKey = MoveTemp(ResponsiblePlayerKey);
    Active.ExpiresAt = ExpiresAt;
    if (Source == EMythicPublicThreatSource::HarmToResident) NextExpiry = FMath::Min(NextExpiry, ExpiresAt);
    Active.Resolution.IncidentId = FGuid::NewGuid();
    Active.Resolution.ThreatEntityId = EntityId;
    Active.Resolution.SettlementName = Settlement.DisplayName;
    Active.Resolution.Faction = Settlement.GoverningFaction;
    Active.Resolution.Location = Location;
    Active.Resolution.Cell = Cell;
    Active.Resolution.Source = Source;
    Active.Resolution.WorldTime = Now;
    StoreResolution(Active.Resolution);
    return true;
}

void UMythicPublicThreatSubsystem::ResolveKilledThreat(const FMythicEntityId& Threat, const FVector& Location,
    APawn& Defender, const FString& DefenderKey, bool bDefenderStartedFight) {
    UWorld *World = GetWorld();
    UMythicLivingWorldSubsystem *LivingWorld = ResolveDefenseLivingWorld(World);
    const auto *Player = Defender.GetPlayerState<AMythicPlayerState>();
    if (!LivingWorld || !Threat.IsValid()
        || !IsValid(&Defender) || Defender.GetWorld() != World || !Defender.HasAuthority() || !Player
        || DefenderKey.IsEmpty() || Player->GetCanonicalPlayerKey() != DefenderKey) {
        return;
    }

    const double Now = UMythicClockSubsystem::Now(*World);
    FActiveThreat Active;
    if (!ActiveThreats.RemoveAndCopyValue(Threat, Active) || Active.HasExpired(Now)) {
        return;
    }

    FMythicPublicDefenseResolution &Resolution = Active.Resolution;
    Resolution.DefenderActorName = Defender.GetFName();
    Resolution.Location = Location;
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
    } else if (!ActionEvents) {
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

    FMythicActionEvent Action;
    Action.Perpetrator = &Defender;
    Action.IncidentLocation = Location;
    Action.VictimFactionOverride = MythicCurrency::ResolveNpcFaction(*World, Threat);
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
    for (const FMythicEntityId &WitnessId : WitnessIds) {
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
    if (Now <= NextExpiry) return;
    NextExpiry = TNumericLimits<double>::Max();
    for (auto It = ActiveThreats.CreateIterator(); It; ++It) {
        const auto& Threat = It.Value();
        if (Threat.HasExpired(Now)) {
            It.RemoveCurrent();
        } else if (Threat.Resolution.Source == EMythicPublicThreatSource::HarmToResident) {
            NextExpiry = FMath::Min(NextExpiry, Threat.ExpiresAt);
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
            if (!Visit(Pair.Value.Resolution)) {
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
    if (RecentResolutions.Num() >= UMythicRelationsAndLawSettings::Get().PublicDefenseHistory && !RecentResolutions.IsEmpty()) {
        RecentResolutions.RemoveAt(0, 1, EAllowShrinking::No);
    }
    UE_LOG(LogMythLivingWorld, Verbose, TEXT("Public defense: Incident=%s Outcome=%d Faction=%d Witnesses=%d Standing=%.2f"),
           *Resolution.IncidentId.ToString(EGuidFormats::Short), static_cast<int32>(Resolution.Outcome),
           static_cast<int32>(Resolution.Faction.Index), Resolution.WitnessIds.Num(), Resolution.StandingGain);
    RecentResolutions.Add(MoveTemp(Resolution));
}
