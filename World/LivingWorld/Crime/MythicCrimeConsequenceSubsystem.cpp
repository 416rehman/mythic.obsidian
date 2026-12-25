
#include "World/LivingWorld/Crime/MythicCrimeConsequenceSubsystem.h"
#include "Settings/MythicClockSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Crime/CrimeTypes.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Player/MythicFactionStandingComponent.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "Interaction/WorldActions/MythicParticipant.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicNpcAgent.h"
#include "MassEntitySubsystem.h"
#include "MassEntityView.h"
#include "GameFramework/Pawn.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "Engine/World.h"

void UMythicCrimeConsequenceSubsystem::OnWorldBeginPlay(UWorld &InWorld) {
    Super::OnWorldBeginPlay(InWorld);

    if (InWorld.GetNetMode() == NM_Client) {
        return;
    }

    const UMythicClockSettings *ClockSettings = GetDefault<UMythicClockSettings>();
    if (ClockSettings) {
        DrainCadenceHandle = UMythicClockSubsystem::RegisterWorldCadence(
            &InWorld, ClockSettings->CrimeDrainCadenceId, TOptional<uint32>{},
            FSimpleDelegate::CreateUObject(this, &UMythicCrimeConsequenceSubsystem::DrainCrimeQueue));
    }
}

void UMythicCrimeConsequenceSubsystem::Deinitialize() {
    UMythicClockSubsystem::CancelHandle(GetWorld(), DrainCadenceHandle);
    LastGuardDispatchTime.Empty();
    Super::Deinitialize();
}

float UMythicCrimeConsequenceSubsystem::ComputeCrimePenalty(EMythicCrimeKind Kind, EMythicMoralSeverity Severity) {
    if (Kind == EMythicCrimeKind::None) return 0.f;
    if (Kind == EMythicCrimeKind::Assault) Severity = EMythicMoralSeverity::Condemn;
    if (Kind == EMythicCrimeKind::Murder) Severity = EMythicMoralSeverity::Hostile;
    const auto& Law = UMythicRelationsAndLawSettings::Get();
    switch (Severity) {
        case EMythicMoralSeverity::Hostile: return Law.HostileActLoss;
        case EMythicMoralSeverity::Condemn: return Law.CondemnationLoss;
        case EMythicMoralSeverity::Disapprove: return Law.DisapprovalLoss;
        default: return 0.f;
    }
}

bool UMythicCrimeConsequenceSubsystem::ShouldDispatchGuards(float Standing, float HostileThreshold, bool bAlreadyDispatched) {
    return !bAlreadyDispatched && Standing <= HostileThreshold;
}

FString UMythicCrimeConsequenceSubsystem::MakeDispatchKey(const FString &PlayerKey, FMythicFactionId Faction) {
    return FString::Printf(TEXT("%s|%d"), *PlayerKey, static_cast<int32>(Faction.Index));
}


void UMythicCrimeConsequenceSubsystem::DrainCrimeQueue() {
    UWorld *World = GetWorld();
    if (!World) {
        return;
    }

    if (!CachedActionSubsystem.IsValid()) {
        CachedActionSubsystem = World->GetSubsystem<UMythicActionEventSubsystem>();
    }
    UMythicActionEventSubsystem *ActionSub = CachedActionSubsystem.Get();
    if (!ActionSub) {
        return;
    }

    auto& CrimeQueue = ActionSub->GetCrimeReportQueue();
    if (CrimeQueue.IsEmpty()) {
        return;
    }

    if (!CachedPlayerRegistry.IsValid()) {
        CachedPlayerRegistry = World->GetSubsystem<UMythicPlayerRegistrySubsystem>();
    }
    UMythicPlayerRegistrySubsystem *Registry = CachedPlayerRegistry.Get();

    const double Now = UMythicClockSubsystem::Now(*World);
    const auto& Settings = UMythicRelationsAndLawSettings::Get();
    int32 Processed = 0;

    for (FMythicCrimeRecord &Crime : CrimeQueue.PendingReports) {
        if (Crime.bPropagated) {
            continue;
        }
        if (Processed >= Settings.ReportsPerUpdate) {
            break;
        }
        ++Processed;
        Crime.bPropagated = true;

        if (!Crime.ViolatedFaction.IsValid()) {
            continue;
        }
        const bool bPlayer = !Crime.PerpPlayerKey.IsEmpty();
        AMythicPlayerState *PerpPS = bPlayer && Registry ? Registry->GetPlayerStateForKey(Crime.PerpPlayerKey) : nullptr;
        UMythicFactionStandingComponent *Standing = PerpPS ? PerpPS->GetFactionStanding() : nullptr;
        if (bPlayer && !Standing) {
            continue;
        }

        const float TotalPenalty = ComputeCrimePenalty(Crime.Kind, Crime.Severity);
        const float Delta = ActionSub->ConsumeAdditionalCrimePenalty(Crime, TotalPenalty);
        if (Delta <= 0.0f) {
            continue;
        }
        if (Standing) Standing->ServerAdjustStanding(Crime.ViolatedFaction, -Delta);

        // NPCs have no standing with a faction yet, so nothing speaks for one that is caught.
        const float CurrentStanding = Standing ? Standing->GetStanding(Crime.ViolatedFaction) : 0.f;
        const float DispatchThreshold = Standing ? Standing->GetHostileThreshold() : 0.f;
        const FString DispatchKey = MakeDispatchKey(bPlayer ? Crime.PerpPlayerKey : Crime.PerpEntityId.ToDebugString(), Crime.ViolatedFaction);
        const double *LastDispatch = LastGuardDispatchTime.Find(DispatchKey);
        const bool bAlreadyDispatched = LastDispatch && (Now - *LastDispatch) < Settings.GuardDispatchCooldownSeconds;

        if (ShouldDispatchGuards(CurrentStanding, DispatchThreshold, bAlreadyDispatched) && ActionSub->ClaimGuardDispatch(Crime)) {
            const FMythicEntityId Culprit = bPlayer ? PerpPS->GetPersistentEntityId() : Crime.PerpEntityId;
            const auto Body = FMythicParticipant::Find(*World, Culprit);
            const int32 Roused = Body ? DispatchGuardResponse(*World, Body->GetLocation(), Culprit, Crime.ViolatedFaction) : 0;
            if (Roused) LastGuardDispatchTime.Add(DispatchKey, Now);
            UE_LOG(LogMythLivingWorld, Log,
                   TEXT("CrimeConsequence: incident %s changed standing to %.0f/%.0f with faction %d and roused %d guard(s)"),
                   *Crime.IncidentId.ToString(EGuidFormats::Short), CurrentStanding, DispatchThreshold,
                   static_cast<int32>(Crime.ViolatedFaction.Index), Roused);
        }
    }

    ActionSub->RetireCrimeReports();
}

int32 UMythicCrimeConsequenceSubsystem::DispatchGuardResponse(UWorld& World, const FVector& Origin,
    const FMythicEntityId& Perpetrator, FMythicFactionId OffendedFaction) {
    if (World.GetNetMode() == NM_Client || !Perpetrator.IsValid() || !OffendedFaction.IsValid()) return 0;
    const auto* Events = World.GetSubsystem<UMythicActionEventSubsystem>();
    const auto* Target = Events ? Events->GetCombatLifeStates().FindEntry(Perpetrator) : nullptr;
    if (Target && !Target->State.IsAlive()) return 0;
    const auto* Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    const auto* Mass = World.GetSubsystem<UMassEntitySubsystem>();
    if (!Living || !Mass) return 0;
    const auto& Roles = Living->GetRoleCatalog();
    if (Roles.GuardSearchRadius <= 0.f) return 0;
    FMythicCombatQueryFilter Filter;
    Filter.bIncludeActors = false;
    Filter.bExcludeDowned = true;
    Filter.SourceEntityId = Perpetrator;
    TArray<FMythicCombatQueryHit> Nearby;
    FMythicCombatQueryResolver::QuerySphere(World, Origin, Roles.GuardSearchRadius, Filter, Nearby);

    const auto Now = UMythicClockSubsystem::Now(World);
    int32 Roused = 0;
    for (const auto& Hit : Nearby) {
        const auto Npc = FMassEntityView::TryMakeView(Mass->GetEntityManager(), Hit.MassEntity);
        if (!Npc.IsSet()) continue;
        const auto* Identity = Npc.GetFragmentDataPtr<FMythicIdentityFragment>();
        if (!Identity || Identity->GetFaction() != OffendedFaction) continue;
        const auto* Role = Roles.Find(Identity->GetRoleTag());
        if (!Role || !Role->IsMilitary()) continue;
        auto* Fight = Npc.GetFragmentDataPtr<FMythicNpcFightFragment>();
        if (!Fight || Hit.Distance > Fight->Awareness || !Living->CanRespond(Npc, Hit.EntityId, Now)) continue;
        Fight->Order(Perpetrator, Now);
        ++Roused;
    }
    return Roused;
}
