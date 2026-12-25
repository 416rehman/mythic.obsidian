#pragma once

#include "CoreMinimal.h"
#include "Mass/EntityHandle.h"
#include "MythicMassRowEvents.generated.h"

struct FAnimSequenceTransformProviderSequence;
struct FMythicMassRowEventClipTuning;
struct FMythicMassRowEventTuning;

UENUM(BlueprintType)
enum class EMythicNpcRig : uint8 { Modular, SingleMesh };

/** Transient playback events carried by the NPC replication bubble. */
UENUM()
enum class EMythicMassRowEventKind : uint8 {
    None = 0,
    ActivityStart = 1,
    Flinch = 2,
    Stagger = 3,
    Swing = 4,
    Death = 5,
    Landing = 6,
    Count UMETA(Hidden)
};

/** Single timestamped presentation event in a Mass viewer row channel. */
USTRUCT()
struct MYTHIC_API FMythicMassRowEvent {
    GENERATED_BODY()

    UPROPERTY()
    uint32 Sequence = 0;

    UPROPERTY()
    float ServerTime = -1.f;

    UPROPERTY()
    float DurationSeconds = 0.f;

    UPROPERTY()
    EMythicMassRowEventKind Kind = EMythicMassRowEventKind::None;

    UPROPERTY()
    uint8 Variant = 0;

    bool IsValid() const {
        return Sequence > 0
            && Kind > EMythicMassRowEventKind::None
            && Kind < EMythicMassRowEventKind::Count
            && FMath::IsFinite(ServerTime)
            && ServerTime >= 0.f
            && FMath::IsFinite(DurationSeconds)
            && DurationSeconds >= 0.f;
    }

    bool operator==(const FMythicMassRowEvent &Other) const = default;
};

/** Bounded server-authoritative queue of recent presentation events transported inside a Mass viewer row. */
USTRUCT()
struct MYTHIC_API FMythicMassRowEventChannel {
    GENERATED_BODY()

    UPROPERTY()
    TArray<FMythicMassRowEvent> Events;

    uint32 LatestSequence() const {
        return Events.IsEmpty() ? 0u : Events.Last().Sequence;
    }

    bool HasKind(EMythicMassRowEventKind Kind) const {
        return Events.ContainsByPredicate([Kind](const FMythicMassRowEvent &Entry) { return Entry.Kind == Kind; });
    }

    void Reset() {
        Events.Reset();
    }

    /** Append a newer event, bounding buffer growth by evicting the oldest non-death event first. */
    bool Push(const FMythicMassRowEvent &Event, int32 MaxEvents);

    /** Remove expired non-death events and death events older than DeathLingerSeconds. Returns true when modified. */
    bool PruneExpired(float NowServerTime, float RetentionSeconds, float DeathLingerSeconds);

    /** Merge strictly newer events from another channel snapshot, preserving bounded capacity. */
    bool MergeFrom(const FMythicMassRowEventChannel &Incoming, int32 MaxEvents);

    bool operator==(const FMythicMassRowEventChannel &Other) const = default;
};

/** Weights of the arms-out pose for one body: while it stands and while it walks, runs or strikes. */
struct FMythicArmWeights {
    float Standing = 0.f;
    float Moving = 0.f;
};

/** Where the layer that fits every clip to one person stands. Its clips start with full legs and end with the arms held out. */
struct FMythicBodyLayer {
    float Weight = 0.f;
    /** Share of the clip that has played. */
    float Progress = 0.f;
    bool bShortLegs = false;

    FMythicBodyLayer(float Legs, float Arms)
        : Weight(Arms + FMath::Min(FMath::Abs(Legs), 1.f - Arms)), Progress(Weight > 0.f ? Arms / Weight : 0.f), bShortLegs(Legs < 0.f) {}
};

/** Evaluated manual and base animation overrides emitted by active Mass row events on one client frame. */
struct MYTHIC_API FMythicMassRowEventEval {
    struct FLayer {
        int32 LayerIndex = 0;
        int32 SequenceIndex = 0;
        float Position = 0.f;
        float Weight = 0.f;
        int32 Priority = 0;
        uint32 Sequence = 0;
        EMythicMassRowEventKind Kind = EMythicMassRowEventKind::None;
    };

    bool bSuppressLocomotion = false;
    bool bOverrideBaseLayer = false;
    int32 BaseSequenceIndex = 0;
    float BasePosition = 0.f;
    uint32 BaseEventSequence = 0;
    float BasePlayRate = 1.f;
    float ArmClearance = 1.f;
    TArray<FLayer, TInlineAllocator<4>> ManualLayers;

    bool ClaimsLayer(int32 LayerIndex) const {
        return ManualLayers.ContainsByPredicate([LayerIndex](const FLayer &Entry) { return Entry.LayerIndex == LayerIndex; });
    }
};

/** Client-side playback tracker consuming replicated row events with deduplication and clock skew safety. */
struct MYTHIC_API FMythicMassRowEventPlaybackState {
    struct FActiveEvent {
        uint32 Sequence = 0;
        EMythicMassRowEventKind Kind = EMythicMassRowEventKind::None;
        uint8 Variant = 0;
        float ElapsedSeconds = 0.f;
        float DurationSeconds = 0.f;
    };

    uint32 ConsumedSequence = 0;
    TArray<FActiveEvent, TInlineAllocator<4>> Active;

    void Reset() {
        ConsumedSequence = 0;
        Active.Reset();
    }

    static const FMythicMassRowEventClipTuning *FindClip(const FMythicMassRowEventTuning &Tuning, EMythicMassRowEventKind Kind);

    void Ingest(const FMythicMassRowEventChannel &Channel, double ServerTimeNow, const FMythicMassRowEventTuning &Tuning);
    void Advance(float DeltaSeconds, const FMythicMassRowEventTuning &Tuning);
    FMythicMassRowEventEval Evaluate(int32 NumLayers, TConstArrayView<FAnimSequenceTransformProviderSequence> Sequences,
                                    const FMythicMassRowEventTuning &Tuning) const;
};

namespace MythicMassRowEvents {
    MYTHIC_API bool RecordForEntity(UWorld &World, FMassEntityHandle Entity, EMythicMassRowEventKind Kind,
        uint8 Variant = 0, float DurationSeconds = 0.f);
    MYTHIC_API bool RecordForActor(AActor &Actor, EMythicMassRowEventKind Kind,
        uint8 Variant = 0, float DurationSeconds = 0.f);
}
