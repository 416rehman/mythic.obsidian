#pragma once

#include "CoreMinimal.h"

#if WITH_GAMEPLAY_DEBUGGER
#include "Mass/EntityHandle.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "UObject/ObjectKey.h"

struct FMassCommandBuffer;
class UWorld;

class FMythicLivingWorldDecisionHistory : public TSharedFromThis<FMythicLivingWorldDecisionHistory> {
public:
    enum class ESystem : uint8 { Significance, Admission };
    struct FEvent {
        double Time;
        uint32 Sequence;
        FString Source;
        FString Description;
    };
    static constexpr int32 Capacity = 24;
    static TSharedPtr<FMythicLivingWorldDecisionHistory> Watch(UWorld& World, const FMythicEntityId& Id);
    static bool HasWatches(UWorld& World);
    static TSharedPtr<FMythicLivingWorldDecisionHistory> Find(UWorld& World, const FMythicEntityId& Id);
    ~FMythicLivingWorldDecisionHistory();
    bool Matches(const UWorld& World, const FMythicEntityId& Id) const;
    TConstArrayView<FEvent> GetEvents() const { return Events; }
    void Record(const TCHAR* Source, FString Description);
    void RecordDecision(ESystem System, const FMythicSignificanceFragment& Status, EMythicSignificanceTier PreviousTier,
        const TCHAR* Reason, float EffectiveScore = -1.f, float Threshold = -1.f);
    void VerifyHydration(FMassCommandBuffer& Commands, FMassEntityHandle Entity, bool bRequested);

private:
    FMythicLivingWorldDecisionHistory(UWorld& World, const FMythicEntityId& Id);
    struct FDecision {
        EMythicSignificanceTier Tier;
        EMythicBodyAdmissionStage Stage;
        EMythicBodyAdmissionBlocker Blocker;
        uint8 PlacementAttempts;
        bool operator==(const FDecision&) const = default;
    };
    FObjectKey WorldKey;
    TWeakObjectPtr<UWorld> OwningWorld;
    FMythicEntityId Subject;
    TArray<FEvent, TInlineAllocator<Capacity>> Events;
    TOptional<FDecision> LastDecisions[2];
    FString LastReasons[2];
    uint32 NextSequence = 1;
};

struct FMythicWatchedDecision {
    using ESystem = FMythicLivingWorldDecisionHistory::ESystem;
    FMythicWatchedDecision(TSharedPtr<FMythicLivingWorldDecisionHistory> InHistory, ESystem InSystem,
        const FMythicSignificanceFragment& InStatus, const TCHAR* InReason)
        : History(MoveTemp(InHistory)), System(InSystem), Status(InStatus), PreviousTier(InStatus.Tier), Reason(InReason) {}
    ~FMythicWatchedDecision() {
        if (History && Reason) History->RecordDecision(System, Status, PreviousTier, Reason, EffectiveScore, Threshold);
    }
    TSharedPtr<FMythicLivingWorldDecisionHistory> History;
    ESystem System;
    const FMythicSignificanceFragment& Status;
    EMythicSignificanceTier PreviousTier;
    const TCHAR* Reason;
    float EffectiveScore = -1.f;
    float Threshold = -1.f;
};
#endif
