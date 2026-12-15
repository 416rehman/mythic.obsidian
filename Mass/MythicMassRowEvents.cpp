#include "Mass/MythicMassRowEvents.h"

#include "Animation/AnimSequence.h"
#include "Animation/AnimSequenceTransformProviderData.h"
#include "Engine/World.h"
#include "GAS/AttributeSets/Shared/MythicLifeState.h"
#include "Mass/MythicMassHumanoidView.h"
#include "Mass/MythicMassWildlife.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicPopulationSettings.h"
#include "World/Entity/MythicEntityPresentationComponent.h"

bool FMythicMassRowEventChannel::Push(const FMythicMassRowEvent &Event, int32 MaxEvents) {
    if (MaxEvents <= 0 || !Event.IsValid() || Event.Sequence <= LatestSequence()) {
        return false;
    }
    while (Events.Num() >= MaxEvents) {
        int32 EvictIndex = Events.IndexOfByPredicate(
            [](const FMythicMassRowEvent &Existing) { return Existing.Kind != EMythicMassRowEventKind::Death; });
        if (EvictIndex == INDEX_NONE) {
            EvictIndex = 0;
        }
        Events.RemoveAt(EvictIndex, 1, EAllowShrinking::No);
    }
    Events.Add(Event);
    return true;
}

bool FMythicMassRowEventChannel::PruneExpired(float NowServerTime, float RetentionSeconds, float DeathLingerSeconds) {
    if (Events.IsEmpty() || !FMath::IsFinite(NowServerTime)) {
        return false;
    }
    const int32 Removed = Events.RemoveAll(
        [NowServerTime, RetentionSeconds, DeathLingerSeconds](const FMythicMassRowEvent &Entry) {
            const float MaxAge = Entry.Kind == EMythicMassRowEventKind::Death ? DeathLingerSeconds : RetentionSeconds;
            return MaxAge > 0.f && NowServerTime >= Entry.ServerTime && (NowServerTime - Entry.ServerTime) >= MaxAge;
        });
    return Removed > 0;
}

bool FMythicMassRowEventChannel::MergeFrom(const FMythicMassRowEventChannel &Incoming, int32 MaxEvents) {
    bool bChanged = false;
    for (const FMythicMassRowEvent &Entry : Incoming.Events) {
        if (Entry.IsValid() && Entry.Sequence > LatestSequence()) {
            bChanged |= Push(Entry, MaxEvents);
        }
    }
    return bChanged;
}

const FMythicMassRowEventClipTuning *FMythicMassRowEventPlaybackState::FindClip(
    const FMythicMassRowEventTuning &Tuning, EMythicMassRowEventKind Kind) {
    switch (Kind) {
    case EMythicMassRowEventKind::ActivityStart:
        return &Tuning.Activity;
    case EMythicMassRowEventKind::Flinch:
        return &Tuning.Flinch;
    case EMythicMassRowEventKind::Stagger:
        return &Tuning.Stagger;
    case EMythicMassRowEventKind::Swing:
        return &Tuning.Swing;
    case EMythicMassRowEventKind::Death:
        return &Tuning.Death;
    default:
        return nullptr;
    }
}

void FMythicMassRowEventPlaybackState::Ingest(
    const FMythicMassRowEventChannel &Channel, double ServerTimeNow, const FMythicMassRowEventTuning &Tuning) {
    if (!FMath::IsFinite(ServerTimeNow)) {
        return;
    }
    const double Tolerance = FMath::Max(0., static_cast<double>(Tuning.ClockSkewToleranceSeconds));
    for (const FMythicMassRowEvent &Event : Channel.Events) {
        if (!Event.IsValid() || Event.Sequence <= ConsumedSequence) {
            continue;
        }
        if (ServerTimeNow < static_cast<double>(Event.ServerTime) - Tolerance) {
            // Wait until the client's replicated server clock catches up before consuming future events.
            break;
        }
        ConsumedSequence = Event.Sequence;
        const FMythicMassRowEventClipTuning *Spec = FindClip(Tuning, Event.Kind);
        if (!Spec || !Spec->IsValid()) {
            continue;
        }
        const float Duration = Event.DurationSeconds > 0.f ? Event.DurationSeconds : Spec->LengthSeconds;
        const float RawAge = FMath::Max(0.f, static_cast<float>(ServerTimeNow - static_cast<double>(Event.ServerTime)));
        if (!Spec->bHoldEndPose && RawAge >= Duration) {
            continue;
        }
        const float Age = Spec->bHoldEndPose ? FMath::Min(RawAge, Duration) : RawAge;
        const bool bAlreadyDead = Active.ContainsByPredicate(
            [](const FActiveEvent &Existing) { return Existing.Kind == EMythicMassRowEventKind::Death; });
        if (Event.Kind == EMythicMassRowEventKind::Death) {
            Active.Reset();
        } else if (bAlreadyDead) {
            continue;
        }
        FActiveEvent *Existing = Active.FindByPredicate(
            [Kind = Event.Kind](const FActiveEvent &Item) { return Item.Kind == Kind; });
        const FActiveEvent Next{Event.Sequence, Event.Kind, Event.Variant, Age, Duration};
        if (Existing) {
            *Existing = Next;
        } else {
            Active.Add(Next);
        }
    }
}

void FMythicMassRowEventPlaybackState::Advance(float DeltaSeconds, const FMythicMassRowEventTuning &Tuning) {
    const float Step = FMath::Max(0.f, DeltaSeconds);
    for (int32 Index = Active.Num() - 1; Index >= 0; --Index) {
        FActiveEvent &Item = Active[Index];
        const FMythicMassRowEventClipTuning *Spec = FindClip(Tuning, Item.Kind);
        if (!Spec || Item.DurationSeconds <= 0.f) {
            Active.RemoveAtSwap(Index, 1, EAllowShrinking::No);
            continue;
        }
        Item.ElapsedSeconds += Step;
        if (Spec->bHoldEndPose) {
            Item.ElapsedSeconds = FMath::Min(Item.ElapsedSeconds, Item.DurationSeconds);
        } else if (Item.ElapsedSeconds >= Item.DurationSeconds) {
            Active.RemoveAtSwap(Index, 1, EAllowShrinking::No);
        }
    }
}

FMythicMassRowEventEval FMythicMassRowEventPlaybackState::Evaluate(
    int32 NumLayers, TConstArrayView<FAnimSequenceTransformProviderSequence> Sequences, const FMythicMassRowEventTuning &Tuning) const {
    FMythicMassRowEventEval Out;
    if (Active.IsEmpty()) {
        return Out;
    }
    int32 BestBasePriority = INDEX_NONE;
    uint32 BestBaseSequence = 0;
    for (const FActiveEvent &Item : Active) {
        const FMythicMassRowEventClipTuning *Spec = FindClip(Tuning, Item.Kind);
        if (!Spec || !Spec->IsValid()) {
            continue;
        }
        const int32 LayerIndex = Spec->LayerIndex;
        const int32 Variant = Spec->VariantCount > 1 ? Item.Variant : 0;
        if (LayerIndex >= NumLayers || Variant >= Spec->VariantCount || Spec->SequenceIndex >= Sequences.Num() - Variant) {
            continue;
        }
        const int32 SequenceIndex = Spec->SequenceIndex + Variant;
        const auto *Clip = Sequences[SequenceIndex].Sequence.Get();
        if (!Clip || Clip->GetPlayLength() <= Spec->StartSeconds) continue;

        // Carry the authority's attack speed through late arrivals, including the first sampled pose.
        const float PlayRate = (Clip->GetPlayLength() - Spec->StartSeconds) / Item.DurationSeconds;
        const float Position = Spec->StartSeconds + Item.ElapsedSeconds * PlayRate;
        Out.bSuppressLocomotion |= Spec->bSuppressLocomotion;
        if (LayerIndex == 0) {
            if (!Out.bOverrideBaseLayer || Spec->Priority > BestBasePriority
                || (Spec->Priority == BestBasePriority && Item.Sequence > BestBaseSequence)) {
                Out.bOverrideBaseLayer = true;
                BestBasePriority = Spec->Priority;
                BestBaseSequence = Item.Sequence;
                Out.BaseSequenceIndex = SequenceIndex;
                Out.BasePosition = Position;
                Out.BaseEventSequence = Item.Sequence;
                Out.BasePlayRate = PlayRate;
            }
            continue;
        }
        const float Remaining = FMath::Max(0.f, Item.DurationSeconds - Item.ElapsedSeconds);
        float Weight = Spec->PeakWeight;
        if (!Spec->bHoldEndPose && Spec->BlendOutSeconds > 0.f && Remaining < Spec->BlendOutSeconds) {
            Weight *= Remaining / Spec->BlendOutSeconds;
        }
        Weight = FMath::Clamp(Weight, 0.f, 1.f);
        if (Weight <= ZERO_ANIMWEIGHT_THRESH) {
            continue;
        }
        FMythicMassRowEventEval::FLayer Candidate;
        Candidate.LayerIndex = LayerIndex;
        Candidate.SequenceIndex = SequenceIndex;
        Candidate.Position = Position;
        Candidate.Weight = Weight;
        Candidate.Priority = Spec->Priority;
        Candidate.Sequence = Item.Sequence;
        Candidate.Kind = Item.Kind;
        FMythicMassRowEventEval::FLayer *Existing = Out.ManualLayers.FindByPredicate(
            [LayerIndex](const FMythicMassRowEventEval::FLayer &Layer) { return Layer.LayerIndex == LayerIndex; });
        if (!Existing) {
            Out.ManualLayers.Add(Candidate);
        } else if (Candidate.Priority > Existing->Priority
            || (Candidate.Priority == Existing->Priority && Candidate.Sequence > Existing->Sequence)) {
            *Existing = Candidate;
        }
    }
    if (Out.bOverrideBaseLayer) {
        Out.ManualLayers.RemoveAllSwap([BestBasePriority](const auto &Layer) { return Layer.Priority < BestBasePriority; }, EAllowShrinking::No);
    }
    Out.ManualLayers.Sort([](const FMythicMassRowEventEval::FLayer &Left, const FMythicMassRowEventEval::FLayer &Right) {
        return Left.LayerIndex < Right.LayerIndex;
    });
    return Out;
}

bool MythicMassRowEvents::RecordForEntity(
    UWorld &World, FMassEntityHandle Entity, EMythicMassRowEventKind Kind, uint8 Variant, float DurationSeconds) {
    if (World.GetNetMode() == NM_Client || !Entity.IsSet()
        || Kind <= EMythicMassRowEventKind::None || Kind >= EMythicMassRowEventKind::Count) {
        return false;
    }
    if (auto *Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>(); Views && Views->Record(Entity, Kind, Variant, DurationSeconds)) {
        return true;
    }
    bool bRecorded = false;
    if (auto *Humanoids = World.GetSubsystem<UMythicMassHumanoidInterestSubsystem>()) {
        bRecorded |= Humanoids->RecordRowEvent(Entity, Kind, Variant, DurationSeconds);
    }
    if (auto *Species = World.GetSubsystem<UMythicMassWildlifeSubsystem>()) {
        bRecorded |= Species->RecordRowEvent(Entity, Kind, Variant, DurationSeconds);
    }
    return bRecorded;
}

bool MythicMassRowEvents::RecordForActor(
    AActor &Actor, EMythicMassRowEventKind Kind, uint8 Variant, float DurationSeconds) {
    UWorld *World = Actor.GetWorld();
    if (!World || World->GetNetMode() == NM_Client
        || Kind <= EMythicMassRowEventKind::None || Kind >= EMythicMassRowEventKind::Count) {
        return false;
    }
    if (const auto Entity = FMythicLifeRules::ResolveMassEntity(World, &Actor); Entity.IsSet()) {
        return RecordForEntity(*World, Entity, Kind, Variant, DurationSeconds);
    }
    const auto *Presentation = Actor.FindComponentByClass<UMythicEntityPresentationComponent>();
    const FMythicEntityPresentationInstance Instance = Presentation
        ? Presentation->GetPublicIdentitySnapshot().Instance
        : FMythicEntityPresentationInstance();
    if (!Instance.IsValid()) {
        return false;
    }
    bool bRecorded = false;
    if (auto *Humanoids = World->GetSubsystem<UMythicMassHumanoidInterestSubsystem>()) {
        bRecorded |= Humanoids->RecordRowEventByInstance(Instance, Kind, Variant, DurationSeconds);
    }
    if (auto *Species = World->GetSubsystem<UMythicMassWildlifeSubsystem>()) {
        bRecorded |= Species->RecordRowEventByInstance(Instance, Kind, Variant, DurationSeconds);
    }
    return bRecorded;
}
