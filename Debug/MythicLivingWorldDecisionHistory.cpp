#include "Debug/MythicLivingWorldDecisionHistory.h"

#if WITH_GAMEPLAY_DEBUGGER
#include "Debug/MythicLivingWorldInspection.h"
#include "Engine/World.h"
#include "MassCommandBuffer.h"
#include "MassEntityView.h"
#include "Mass/Tags/MythicMassTags.h"

namespace {
// Raw pointers and world keys: the debugger category owns each watch, so this map must not keep a watch or a world alive.
TMap<FObjectKey, TMap<FMythicEntityId, FMythicLivingWorldDecisionHistory*>> WatchedWorlds;
}

FMythicLivingWorldDecisionHistory::FMythicLivingWorldDecisionHistory(UWorld& World, const FMythicEntityId& Id)
    : WorldKey(&World), OwningWorld(&World), Subject(Id) {}

FMythicLivingWorldDecisionHistory::~FMythicLivingWorldDecisionHistory() {
    auto& Subjects = WatchedWorlds.FindChecked(WorldKey);
    Subjects.Remove(Subject);
    if (Subjects.IsEmpty()) WatchedWorlds.Remove(WorldKey);
}

TSharedPtr<FMythicLivingWorldDecisionHistory> FMythicLivingWorldDecisionHistory::Watch(UWorld& World, const FMythicEntityId& Id) {
    check(IsInGameThread());
    if (!Id.IsValid() || World.GetNetMode() == NM_Client) return nullptr;
    auto& Subjects = WatchedWorlds.FindOrAdd(FObjectKey(&World));
    if (auto** Existing = Subjects.Find(Id)) return (*Existing)->AsShared();
    TSharedPtr<FMythicLivingWorldDecisionHistory> NewWatch = MakeShareable(new FMythicLivingWorldDecisionHistory(World, Id));
    Subjects.Add(Id, NewWatch.Get());
    return NewWatch;
}

bool FMythicLivingWorldDecisionHistory::Matches(const UWorld& World, const FMythicEntityId& Id) const {
    return WorldKey == FObjectKey(&World) && Subject == Id;
}

bool FMythicLivingWorldDecisionHistory::HasWatches(UWorld& World) {
    return !WatchedWorlds.IsEmpty() && WatchedWorlds.Contains(FObjectKey(&World));
}

TSharedPtr<FMythicLivingWorldDecisionHistory> FMythicLivingWorldDecisionHistory::Find(UWorld& World, const FMythicEntityId& Id) {
    if (const auto* Subjects = WatchedWorlds.Find(FObjectKey(&World))) {
        if (auto* const* Existing = Subjects->Find(Id)) return (*Existing)->AsShared();
    }
    return nullptr;
}

void FMythicLivingWorldDecisionHistory::Record(const TCHAR* Source, FString Description) {
    check(IsInGameThread());
    if (const UWorld* World = OwningWorld.Get()) {
        if (Events.Num() == Capacity) Events.RemoveAt(0, EAllowShrinking::No);
        Events.Add({World->GetTimeSeconds(), NextSequence++, Source, MoveTemp(Description)});
    }
}

void FMythicLivingWorldDecisionHistory::RecordDecision(ESystem System, const FMythicSignificanceFragment& Status,
    EMythicSignificanceTier PreviousTier, const TCHAR* Reason, float EffectiveScore, float Threshold) {
    const bool bSignificance = System == ESystem::Significance;
    const FDecision Decision{Status.Tier, Status.BodyAdmissionStage,
        bSignificance ? Status.BodyPromotionBlocker : Status.BodyAdmissionBlocker,
        bSignificance ? uint8(0) : Status.BodyPlacementAttempts};
    auto& Previous = LastDecisions[static_cast<uint8>(System)];
    FString& LastReason = LastReasons[static_cast<uint8>(System)];
    if (Previous.IsSet() && Previous.GetValue() == Decision && Status.Tier == PreviousTier && LastReason == Reason) return;
    Previous = Decision;
    LastReason = Reason;
    FString Message = Reason;
    if (Status.Tier != PreviousTier) {
        Message += FString::Printf(TEXT(" | T%d -> T%d"), static_cast<int32>(PreviousTier), static_cast<int32>(Status.Tier));
    }
    if (Threshold >= 0.f) Message += FString::Printf(TEXT(" | effective %.2f / cutoff %.2f"), EffectiveScore, Threshold);
    if (!bSignificance || Decision.Stage == EMythicBodyAdmissionStage::Requested) {
        Message += FString::Printf(TEXT(" | %s"), MythicLivingWorldInspection::AdmissionName(static_cast<uint8>(Decision.Stage)));
    }
    if (Decision.Blocker != EMythicBodyAdmissionBlocker::None) {
        Message += FString::Printf(TEXT(" | %s"), MythicLivingWorldInspection::BodyBlockerName(Decision.Blocker));
    }
    if (Decision.PlacementAttempts) Message += FString::Printf(TEXT(" | placement #%u"), Decision.PlacementAttempts);
    Record(bSignificance ? TEXT("Significance") : TEXT("Body admission"), MoveTemp(Message));
}

void FMythicLivingWorldDecisionHistory::VerifyHydration(FMassCommandBuffer& Commands, FMassEntityHandle Entity, bool bRequested) {
    const TWeakPtr<FMythicLivingWorldDecisionHistory> Weak = AsShared();
    // None runs after the structural operations, including both tag addition and removal.
    Commands.PushCommand<FMassDeferredCommand<EMassCommandOperationType::None>>([Weak, Entity, bRequested](FMassEntityManager& Manager) {
        const auto Watch = Weak.Pin();
        if (!Watch || !Manager.IsEntityValid(Entity)) return;
        const FMassEntityView View(Manager, Entity);
        const auto* Identity = View.GetFragmentDataPtr<FMythicIdentityFragment>();
        if (!Identity || Identity->GetEntityId() != Watch->Subject) return;
        const bool bHydrated = View.HasTag<FMythicHydratedTag>();
        Watch->Record(TEXT("Mass composition"), bRequested == bHydrated
            ? (bHydrated ? TEXT("Hydrated tag attached") : TEXT("Hydrated tag removed"))
            : (bHydrated ? TEXT("Removal requested; hydrated tag remains") : TEXT("Hydration requested; hydrated tag absent")));
    });
}
#endif
