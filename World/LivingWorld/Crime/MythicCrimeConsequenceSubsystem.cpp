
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
#include "AI/NPCs/MythicNPCCharacter.h"
#include "AI/NPCs/MythicAIController.h"
#include "AI/Cognition/CognitiveBrainComponent.h"
#include "Engine/World.h"
#include "Algo/BinarySearch.h"
#include "Engine/OverlapResult.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "EngineUtils.h"

bool UMythicCrimeConsequenceSubsystem::ShouldCreateSubsystem(UObject *Outer) const {
    const UWorld *World = Cast<UWorld>(Outer);
    if (!World || !World->IsGameWorld()) {
        return false;
    }
    return World->GetNetMode() != NM_Client;
}

void UMythicCrimeConsequenceSubsystem::OnWorldBeginPlay(UWorld &InWorld) {
    Super::OnWorldBeginPlay(InWorld);

    if (InWorld.GetNetMode() == NM_Client) {
        return;
    }

    const UMythicClockSettings *ClockSettings = GetDefault<UMythicClockSettings>();
    const double Interval = ClockSettings ? ClockSettings->CadenceInterval(ClockSettings->CrimeDrainCadenceId) : 0.0;
    if (ClockSettings) {
        DrainCadenceHandle = UMythicClockSubsystem::RegisterWorldCadence(
            &InWorld, ClockSettings->CrimeDrainCadenceId, TOptional<uint32>{},
            FSimpleDelegate::CreateUObject(this, &UMythicCrimeConsequenceSubsystem::DrainCrimeQueue));
    }

    UE_LOG(LogMythLivingWorld, Log, TEXT("CrimeConsequenceSubsystem: crime->notoriety drain armed (interval=%.1fs, cap=%d/drain)"),
           Interval, MaxCrimesPerDrain);
}

void UMythicCrimeConsequenceSubsystem::Deinitialize() {
    UMythicClockSubsystem::CancelHandle(GetWorld(), DrainCadenceHandle);
    LastGuardDispatchTime.Empty();
    Super::Deinitialize();
}


float UMythicCrimeConsequenceSubsystem::ComputeNotorietyDelta(EMythicMoralSeverity Severity, float BaseDelta) {
    switch (Severity) {
    case EMythicMoralSeverity::Hostile:
        return 2.0f * BaseDelta;
    case EMythicMoralSeverity::Condemn:
        return 1.0f * BaseDelta;
    case EMythicMoralSeverity::Disapprove:
        return 0.5f * BaseDelta;
    case EMythicMoralSeverity::Ignore:
    default:
        return 0.0f;
    }
}

float UMythicCrimeConsequenceSubsystem::ComputeCrimePenalty(
    EMythicCrimeKind Kind, EMythicMoralSeverity Severity, float BaseDelta) {
    switch (Kind) {
    case EMythicCrimeKind::Assault:
        return BaseDelta;
    case EMythicCrimeKind::Murder:
        return 2.0f * BaseDelta;
    case EMythicCrimeKind::None:
        return 0.0f;
    default:
        return ComputeNotorietyDelta(Severity, BaseDelta);
    }
}

bool UMythicCrimeConsequenceSubsystem::ShouldDispatchGuards(float Notoriety, float Threshold, bool bAlreadyDispatched) {
    return !bAlreadyDispatched && Notoriety >= Threshold;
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

    FMythicCrimeReportQueue &CrimeQueue = ActionSub->GetCrimeReportQueue();
    if (CrimeQueue.IsEmpty()) {
        return;
    }

    if (!CachedPlayerRegistry.IsValid()) {
        CachedPlayerRegistry = World->GetSubsystem<UMythicPlayerRegistrySubsystem>();
    }
    UMythicPlayerRegistrySubsystem *Registry = CachedPlayerRegistry.Get();

    const double Now = UMythicClockSubsystem::Now(*World);
    int32 Processed = 0;

    for (FMythicCrimeRecord &Crime : CrimeQueue.PendingReports) {
        if (Crime.bPropagated) {
            continue;
        }
        if (Processed >= MaxCrimesPerDrain) {
            break;
        }
        ++Processed;
        Crime.bPropagated = true;

        if (Crime.PerpPlayerKey.IsEmpty()) {
            continue;
        }
        if (!Crime.ViolatedFaction.IsValid()) {
            continue;
        }
        AMythicPlayerState *PerpPS = Registry ? Registry->GetPlayerStateForKey(Crime.PerpPlayerKey) : nullptr;
        if (!PerpPS) {
            continue;
        }
        UMythicFactionStandingComponent *Standing = PerpPS->GetFactionStanding();
        if (!Standing) {
            continue;
        }

        const float TotalPenalty = ComputeCrimePenalty(Crime.Kind, Crime.Severity, NotorietyBaseDelta);
        const float Delta = ActionSub->ConsumeAdditionalCrimePenalty(Crime, TotalPenalty);
        if (Delta <= 0.0f) {
            continue;
        }
        Standing->ServerAdjustStanding(Crime.ViolatedFaction, -Delta);

        const float NotorietyNow = -Standing->GetStanding(Crime.ViolatedFaction);
        const float DispatchThreshold = -Standing->GetHostileThreshold();
        const FString DispatchKey = MakeDispatchKey(Crime.PerpPlayerKey, Crime.ViolatedFaction);
        const double *LastDispatch = LastGuardDispatchTime.Find(DispatchKey);
        const bool bAlreadyDispatched = LastDispatch && (Now - *LastDispatch) < GuardDispatchCooldownSeconds;

        if (ShouldDispatchGuards(NotorietyNow, DispatchThreshold, bAlreadyDispatched) && ActionSub->ClaimGuardDispatch(Crime)) {
            APawn *PerpPawn = Registry ? Registry->GetPawnForKey(Crime.PerpPlayerKey) : nullptr;
            const int32 Roused = DispatchGuardResponse(PerpPawn, Crime.ViolatedFaction);
            LastGuardDispatchTime.Add(DispatchKey, Now);
            UE_LOG(LogMythLivingWorld, Log,
                   TEXT("CrimeConsequence: incident %s reached notoriety %.0f/%.0f with faction %d and roused %d guard(s)"),
                   *Crime.IncidentId.ToString(EGuidFormats::Short), NotorietyNow, DispatchThreshold,
                   static_cast<int32>(Crime.ViolatedFaction.Index), Roused);
        }
    }

    CrimeQueue.FlushPropagated();

    if (Processed >= MaxCrimesPerDrain && !CrimeQueue.IsEmpty()) {
        UE_LOG(LogMythLivingWorld, Warning,
               TEXT("CrimeConsequence: drain capped at %d crimes; %d still queued (will drain next tick)"),
               MaxCrimesPerDrain, CrimeQueue.Num());
    }
}

TArray<AMythicNPCCharacter*> UMythicCrimeConsequenceSubsystem::FindGuardResponders(UWorld& World, const FVector& Origin,
    float Radius, int32 Limit, TFunctionRef<bool(const AMythicNPCCharacter&)> IsEligible) {
    TArray<AMythicNPCCharacter*> Responders;
    if (Limit <= 0) return Responders;
    TSet<AMythicNPCCharacter*> Candidates;
    if (Radius > 0.f) {
        TArray<FOverlapResult> Hits;
        World.OverlapMultiByObjectType(Hits, Origin, FQuat::Identity, FCollisionObjectQueryParams(ECC_Pawn),
            FCollisionShape::MakeSphere(Radius), FCollisionQueryParams(SCENE_QUERY_STAT(MythicGuardDispatch)));
        for (const auto& Hit : Hits) {
            auto* NPC = Cast<AMythicNPCCharacter>(Hit.GetActor());
            if (IsValid(NPC) && FVector::DistSquared(Origin, NPC->GetActorLocation()) <= FMath::Square(Radius)) Candidates.Add(NPC);
        }
    } else {
        for (TActorIterator<AMythicNPCCharacter> It(&World); It; ++It) Candidates.Add(*It);
    }
    auto Identity = [](const AMythicNPCCharacter& NPC) {
        const auto* Presentation = NPC.GetEntityPresentationComponent_Implementation();
        return Presentation && Presentation->GetAuthorityEntityId().IsValid() ? Presentation->GetAuthorityEntityId() : NPC.GetNPCDataRef().EntityId;
    };
    auto Nearer = [&](const AMythicNPCCharacter* A, const AMythicNPCCharacter* B) {
        const double DA = FVector::DistSquared(Origin, A->GetActorLocation()), DB = FVector::DistSquared(Origin, B->GetActorLocation());
        if (DA != DB) return DA < DB;
        const auto AId = Identity(*A), BId = Identity(*B);
        if (AId.GetDomain() != BId.GetDomain()) return AId.GetDomain() < BId.GetDomain();
        if (AId != BId) return AId.GetAuthorityGuid() < BId.GetAuthorityGuid();
        return A->GetFName().LexicalLess(B->GetFName());
    };
    for (auto* NPC : Candidates) {
        if (!IsEligible(*NPC)) continue;
        if (Responders.Num() == Limit) {
            if (!Nearer(NPC, Responders.Last())) continue;
            Responders.Pop(EAllowShrinking::No);
        }
        Responders.Insert(NPC, Algo::LowerBound(Responders, NPC, Nearer));
    }
    return Responders;
}

int32 UMythicCrimeConsequenceSubsystem::DispatchGuardResponse(APawn *PerpPawn, FMythicFactionId OffendedFaction) {
    UWorld *World = GetWorld();
    if (!World || !IsValid(PerpPawn) || !OffendedFaction.IsValid()) {
        return 0;
    }

    const auto Responders = FindGuardResponders(*World, PerpPawn->GetActorLocation(), GuardAlertRadius, GuardAlertMaxResponders,
        [OffendedFaction](const AMythicNPCCharacter& NPC) {
            const auto* Brain = NPC.FindComponentByClass<UMythicCognitiveBrainComponent>();
            return Brain && Brain->GetFaction() == OffendedFaction && Cast<AMythicAIController>(NPC.GetController());
        });
    int32 Roused = 0;
    for (AMythicNPCCharacter* Responder : Responders) {
        if (!IsValid(Responder)) continue;
        UMythicCognitiveBrainComponent *Brain = Responder->FindComponentByClass<UMythicCognitiveBrainComponent>();
        AMythicAIController *RespAI = Cast<AMythicAIController>(Responder->GetController());
        if (!Brain || !RespAI) continue;
        Brain->OnSignificantEvent(TAG_LIVINGWORLD_ACTION_VIOLENCE_ATTACK, Brain->GetHomeCell());
        RespAI->ForceEngageTarget(PerpPawn);
        ++Roused;
    }

    return Roused;
}
