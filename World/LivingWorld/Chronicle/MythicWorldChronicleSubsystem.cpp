#include "World/LivingWorld/Chronicle/MythicWorldChronicleSubsystem.h"

#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/Chronicle/MythicChronicleRelayComponent.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "Engine/GameInstance.h"
#include "Settings/MythicWorldRecordSettings.h"
#include "Engine/World.h"

namespace {
constexpr uint16 ChronicleMask = EMythicEventCategory::Diplomacy | EMythicEventCategory::Territory
        | EMythicEventCategory::Scheme | EMythicEventCategory::Environment | EMythicEventCategory::Death
        | EMythicEventCategory::Encounter;
}

const FMythicChronicleEntry &FMythicChronicleProjection::At(int32 Index) const {
    return Entries[(Oldest + Index) % Entries.Num()];
}

void FMythicChronicleProjection::Append(const FMythicChronicleEntry &Entry, int32 Limit) {
    // A new owner can see the hot row before the saved reader reaches it.
    if (Limit <= 0 || (VisibleCount && Entry.Sequence <= At(VisibleCount - 1).Sequence)) {
        return;
    }
    const int32 Slot = (Oldest + VisibleCount) % Limit;
    if (Slot == Entries.Num()) {
        Entries.Add(Entry);
    } else {
        // Overwrite one replicated slot instead of shifting every text field on each update.
        Entries[Slot] = Entry;
    }
    if (VisibleCount < Limit) {
        ++VisibleCount;
    } else {
        Oldest = (Oldest + 1) % Limit;
    }
}

void FMythicChronicleProjection::ExpireThrough(uint32 Sequence) {
    // A private event can evict public news even when there is nothing new to show.
    while (VisibleCount && Entries[Oldest].Sequence <= Sequence) {
        Entries[Oldest] = {};
        --VisibleCount;
        Oldest = VisibleCount ? (Oldest + 1) % Entries.Num() : 0;
    }
}

TArray<FMythicChronicleEntry> FMythicChronicleProjection::Recent(int32 MaxCount) const {
    TArray<FMythicChronicleEntry> Result;
    const int32 Count = FMath::Clamp(MaxCount, 0, VisibleCount);
    Result.Reserve(Count);
    for (int32 Index = VisibleCount - Count; Index < VisibleCount; ++Index) {
        Result.Add(At(Index));
    }
    return Result;
}

void UMythicWorldChronicleSubsystem::Initialize(FSubsystemCollectionBase &Collection) {
    Collection.InitializeDependency<UMythicLivingWorldSubsystem>();

    Super::Initialize(Collection);
    Revision = FGuid::NewGuid();

    if (UGameInstance *GI = GetGameInstance()) {
        if (UMythicLivingWorldSubsystem *LWS = GI->GetSubsystem<UMythicLivingWorldSubsystem>()) {
            LivingWorld = LWS;
            CommitHandle = LWS->OnWorldSimCommitted.AddUObject(this, &UMythicWorldChronicleSubsystem::HandleWorldSimCommitted);
        }
    }
}

void UMythicWorldChronicleSubsystem::Deinitialize() {
    if (UMythicLivingWorldSubsystem *LWS = LivingWorld.Get()) {
        if (CommitHandle.IsValid()) {
            LWS->OnWorldSimCommitted.Remove(CommitHandle);
        }
    }
    CommitHandle.Reset();
    LivingWorld.Reset();

    Super::Deinitialize();
}

void UMythicWorldChronicleSubsystem::HandleWorldSimCommitted() {
    ReadRecord(false);
}

void UMythicWorldChronicleSubsystem::OnRecordRestored() {
    ReadRecord(true);
}

void UMythicWorldChronicleSubsystem::ReadRecord(bool bRestored) {
    const UWorld *World = GetWorld();
    UMythicLivingWorldSubsystem *LWS = LivingWorld.Get();
    if (!World || World->GetNetMode() == NM_Client || !LWS || (!bRestored && !LWS->IsSystemActive())) {
        return;
    }
    UMythicCausalFabric *Fabric = LWS->GetCausalFabric();
    if (!Fabric) {
        return;
    }

    TArray<FMythicWorldEventSummary> Missed;
    const uint32 Lost = Fabric->ReadSince(EMythicRecordReader::Chronicle, Fresh, Missed);
    if (bRestored || Lost) {
        // Totals describe the gap but cannot prove which individual deeds met the news threshold.
        if (Lost) {
            uint32 PublicCount = 0;
            for (const auto &Row : Missed) {
                if (!Row.VisibilityGroup) {
                    PublicCount += Row.Count;
                }
            }
            UE_LOG(LogMythLivingWorld, Verbose, TEXT("Chronicle rebuilding after %u expired rows, %u public outcomes summarized."),
                   Lost, PublicCount);
        }
        Revision = FGuid::NewGuid();
        if (OnProjectionUpdate.IsBound()) {
            const auto Projection = MakeProjection();
            OnProjectionUpdate.Broadcast(Revision, 0, Projection.Entries);
        }
        return;
    }
    if (Fresh.IsEmpty()) {
        return;
    }
    const float MinSignificance = GetDefault<UMythicWorldRecordSettings>()->ChronicleMinSignificance;
    for (const FMythicWorldEvent &Event : Fresh) {
        if (Event.VisibilityGroup == 0 && Event.Significance >= MinSignificance && (Event.CategoryFlags & ChronicleMask)) {
            Changes.Add(Project(Event, LWS));
        }
    }
    const uint32 Newest = Fresh.Last().EventId;
    const uint32 ExpiredThrough = Newest - FMath::Min(Newest, static_cast<uint32>(Fabric->GetCapacity()));
    if (ExpiredThrough || !Changes.IsEmpty()) {
        OnProjectionUpdate.Broadcast(Revision, ExpiredThrough, Changes);
    }
    if (OnChronicleEntry.IsBound()) {
        for (const auto &Entry : Changes) {
            OnChronicleEntry.Broadcast(Entry);
        }
    }
    Changes.Reset();
}

FMythicChronicleEntry UMythicWorldChronicleSubsystem::Project(const FMythicWorldEvent &Event, UMythicLivingWorldSubsystem *LWS) const {
    FMythicChronicleEntry Entry;
    Entry.Text = FormatEvent(Event, LWS);
    Entry.EventTag = Event.EventTag;
    Entry.WorldTime = static_cast<float>(Event.WorldTime);
    Entry.Significance = Event.Significance;
    Entry.Sequence = Event.EventId;
    return Entry;
}

FMythicChronicleProjection UMythicWorldChronicleSubsystem::MakeProjection() const {
    FMythicChronicleProjection Projection;
    Projection.Revision = Revision;
    Projection.Entries = GetRecentChronicle(GetDefault<UMythicWorldRecordSettings>()->ChronicleLimit);
    Projection.VisibleCount = Projection.Entries.Num();
    return Projection;
}

void UMythicWorldChronicleSubsystem::IngestReplicatedProjection(UMythicChronicleRelayComponent &Relay) {
    const auto &Projection = Relay.GetProjection();
    if (Relay.GetWorld() != GetWorld() || !Projection.Revision.IsValid()) {
        return;
    }
    const int32 Count = Projection.VisibleCount;
    const uint32 Newest = Count ? Projection.At(Count - 1).Sequence : 0;
    if (LastIngestedRevision != Projection.Revision) {
        // Initial history and restored history populate the panel without replaying old notification toasts.
        ClientRelay = &Relay;
        LastIngestedRevision = Projection.Revision;
        LastIngestedSequence = Newest;
        return;
    }
    if (Count && Newest < LastIngestedSequence) {
        return;
    }
    ClientRelay = &Relay;
    int32 First = Count;
    while (First && Projection.At(First - 1).Sequence > LastIngestedSequence) {
        --First;
    }
    LastIngestedSequence = FMath::Max(LastIngestedSequence, Newest);
    for (int32 Index = First; Index < Count; ++Index) {
        OnChronicleEntry.Broadcast(Projection.At(Index));
    }
}

FString UMythicWorldChronicleSubsystem::EventTagToReadable(const FGameplayTag &Tag) {
    if (!Tag.IsValid()) {
        return TEXT("World Event");
    }
    const FString Name = Tag.GetTagName().ToString();
    int32 DotIdx = INDEX_NONE;
    if (!Name.FindLastChar(TEXT('.'), DotIdx)) {
        return Name;
    }
    const FString Leaf = Name.RightChop(DotIdx + 1);
    const FString Head = Name.Left(DotIdx);
    int32 PrevDot = INDEX_NONE;
    const FString Parent = Head.FindLastChar(TEXT('.'), PrevDot) ? Head.RightChop(PrevDot + 1) : Head;
    if (!Parent.IsEmpty() && Parent != TEXT("Event") && Parent != TEXT("LivingWorld") && Parent != TEXT("World")) {
        return Parent + TEXT(" ") + Leaf;
    }
    return Leaf;
}

FText UMythicWorldChronicleSubsystem::FormatEvent(const FMythicWorldEvent &Event, UMythicLivingWorldSubsystem *LWS) const {
    const FString EventName = EventTagToReadable(Event.EventTag);

    FString SubjectName;
    if ((Event.CategoryFlags & EMythicEventCategory::Death) != 0
        && Event.VictimEntityId.IsValid() && Event.VictimNameSeed) {
        SubjectName = FMythicNPCGenerator::ReconstructNameFromHash(
            Event.VictimNameSeed, Event.PrimaryFaction.Index).ToString();
    }

    auto FactionName = [LWS](const FMythicFactionId &Id) -> FString {
        if (LWS && Id.IsValid()) {
            if (UMythicFactionDatabase *DB = LWS->GetFactionDatabase()) {
                FMythicFactionData Data;
                if (DB->GetFaction(Id, Data)) {
                    return Data.DisplayName.ToString();
                }
            }
        }
        return FString();
    };
    const FString Primary = FactionName(Event.PrimaryFaction);
    const FString Secondary = FactionName(Event.SecondaryFaction);

    if (!SubjectName.IsEmpty()) {
        if (!Primary.IsEmpty()) {
            return FText::FromString(FString::Printf(TEXT("%s — %s (%s)"), *SubjectName, *EventName, *Primary));
        }
        return FText::FromString(FString::Printf(TEXT("%s — %s"), *SubjectName, *EventName));
    }

    if (!Primary.IsEmpty() && !Secondary.IsEmpty()) {
        return FText::FromString(FString::Printf(TEXT("%s — %s and %s"), *EventName, *Primary, *Secondary));
    }
    if (!Primary.IsEmpty()) {
        return FText::FromString(FString::Printf(TEXT("%s — %s"), *EventName, *Primary));
    }
    return FText::FromString(EventName);
}

TArray<FMythicChronicleEntry> UMythicWorldChronicleSubsystem::GetRecentChronicle(int32 MaxCount) const {
    TArray<FMythicChronicleEntry> Result;
    if (MaxCount <= 0) {
        return Result;
    }
    if (const UWorld *World = GetWorld(); World && World->GetNetMode() == NM_Client) {
        if (const auto *Relay = ClientRelay.Get(); Relay && Relay->GetWorld() == World) {
            return Relay->GetProjection().Recent(MaxCount);
        }
        return Result;
    }
    UMythicLivingWorldSubsystem *LWS = LivingWorld.Get();
    if (const UMythicCausalFabric *Fabric = LWS ? LWS->GetCausalFabric() : nullptr) {
        TArray<FMythicWorldEvent> Recent;
        const auto *Settings = GetDefault<UMythicWorldRecordSettings>();
        Fabric->GetRecentPublicEvents(ChronicleMask, Settings->ChronicleMinSignificance, FMath::Min(MaxCount, Settings->ChronicleLimit), Recent);
        Result.Reserve(Recent.Num());
        for (int32 Index = Recent.Num() - 1; Index >= 0; --Index) {
            Result.Add(Project(Recent[Index], LWS));
        }
    }
    return Result;
}
