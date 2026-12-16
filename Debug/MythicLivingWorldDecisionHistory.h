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
    struct FEvent {
        double Time;
        uint32 Sequence;
        FString Source;
        FString Description;
    };
    struct FStanceLine {
        FVector End;
        FString Caption;
        FString Factors;
        bool bSelected = false;
    };
    static constexpr int32 Capacity = 24;
    static TSharedPtr<FMythicLivingWorldDecisionHistory> Watch(UWorld& World, const FMythicEntityId& Id);
    static bool HasWatches(UWorld& World);
    static TSharedPtr<FMythicLivingWorldDecisionHistory> Find(UWorld& World, const FMythicEntityId& Id);
    ~FMythicLivingWorldDecisionHistory();
    bool Matches(const UWorld& World, const FMythicEntityId& Id) const;
    TConstArrayView<FEvent> GetEvents() const { return Events; }
    void BeginStances(const FVector& Origin) {
        StanceOrigin = Origin;
        Lines.Reset();
        Response.Reset();
    }
    FVector GetOrigin() const { return StanceOrigin; }
    TConstArrayView<FStanceLine> GetStances() const { return Lines; }
    const FString& GetResponse() const { return Response; }
    void RecordStance(FStanceLine Line) { Lines.Add(MoveTemp(Line)); }
    void RecordResponse(FString Choice) { Response = MoveTemp(Choice); }
    void Record(const TCHAR* Source, FString Description);
    void RecordDecision(const FMythicSignificanceFragment& Status, EMythicSignificanceTier PreviousTier,
        const TCHAR* Reason, float EffectiveScore = -1.f, float Threshold = -1.f);
    void VerifyHydration(FMassCommandBuffer& Commands, FMassEntityHandle Entity, bool bRequested);

private:
    FMythicLivingWorldDecisionHistory(UWorld& World, const FMythicEntityId& Id);
    FObjectKey WorldKey;
    TWeakObjectPtr<UWorld> OwningWorld;
    FMythicEntityId Subject;
    TArray<FEvent, TInlineAllocator<Capacity>> Events;
    FVector StanceOrigin = FVector::ZeroVector;
    TArray<FStanceLine> Lines;
    FString Response;
    TOptional<EMythicSignificanceTier> LastTier;
    FString LastReason;
    uint32 NextSequence = 1;
};

struct FMythicWatchedDecision {
    FMythicWatchedDecision(TSharedPtr<FMythicLivingWorldDecisionHistory> InHistory,
        const FMythicSignificanceFragment& InStatus, const TCHAR* InReason)
        : History(MoveTemp(InHistory)), Status(InStatus), PreviousTier(InStatus.Tier), Reason(InReason) {}
    ~FMythicWatchedDecision() {
        if (History && Reason) History->RecordDecision(Status, PreviousTier, Reason, EffectiveScore, Threshold);
    }
    TSharedPtr<FMythicLivingWorldDecisionHistory> History;
    const FMythicSignificanceFragment& Status;
    EMythicSignificanceTier PreviousTier;
    const TCHAR* Reason;
    float EffectiveScore = -1.f;
    float Threshold = -1.f;
};
#endif
