#include "World/LivingWorld/Chronicle/MythicChronicleRelayComponent.h"

#include "World/LivingWorld/Chronicle/MythicWorldChronicleSubsystem.h"
#include "GameFramework/Actor.h"
#include "Settings/MythicWorldRecordSettings.h"
#include "Engine/World.h"
#include "Net/UnrealNetwork.h"

UMythicChronicleRelayComponent::UMythicChronicleRelayComponent() {
    PrimaryComponentTick.bCanEverTick = false;
    SetIsReplicatedByDefault(true);
}

void UMythicChronicleRelayComponent::BeginPlay() {
    Super::BeginPlay();

    if (!GetOwner() || !GetOwner()->HasAuthority()) {
        return;
    }
    UMythicWorldChronicleSubsystem *Chronicle = ResolveChronicle();
    if (!Chronicle) {
        return;
    }
    MaxRelayEntries = GetDefault<UMythicWorldRecordSettings>()->ChronicleLimit;
    Chronicle->OnProjectionUpdate.AddUObject(this, &ThisClass::UpdateProjection);
    ReplicatedChronicle = Chronicle->MakeProjection();
}

void UMythicChronicleRelayComponent::EndPlay(const EEndPlayReason::Type EndPlayReason) {
    if (GetOwner() && GetOwner()->HasAuthority()) {
        if (UMythicWorldChronicleSubsystem *Chronicle = ResolveChronicle()) {
            Chronicle->OnProjectionUpdate.RemoveAll(this);
        }
    }
    Super::EndPlay(EndPlayReason);
}

void UMythicChronicleRelayComponent::UpdateProjection(
    const FGuid &Revision, uint32 ExpiredThrough, TConstArrayView<FMythicChronicleEntry> Changes) {
    if (ReplicatedChronicle.Revision != Revision) {
        ReplicatedChronicle.Revision = Revision;
        ReplicatedChronicle.Oldest = 0;
        ReplicatedChronicle.Entries.Reset(Changes.Num());
        ReplicatedChronicle.Entries.Append(Changes.GetData(), Changes.Num());
        ReplicatedChronicle.VisibleCount = Changes.Num();
        GetOwner()->ForceNetUpdate();
        return;
    }
    ReplicatedChronicle.ExpireThrough(ExpiredThrough);
    for (int32 Index = FMath::Max(0, Changes.Num() - MaxRelayEntries); Index < Changes.Num(); ++Index) {
        ReplicatedChronicle.Append(Changes[Index], MaxRelayEntries);
    }
}

void UMythicChronicleRelayComponent::OnRep_ReplicatedChronicle() {
    const auto &Projection = ReplicatedChronicle;
    if (!Projection.Revision.IsValid()) {
        return;
    }
    const int32 Count = Projection.VisibleCount;
    const uint32 Newest = Count ? Projection.At(Count - 1).Sequence : 0;
    if (LastIngestedRevision != Projection.Revision) {
        // Initial history and restored history populate the panel without replaying old notification toasts.
        LastIngestedRevision = Projection.Revision;
        LastIngestedSequence = Newest;
        return;
    }
    if (Count && Newest < LastIngestedSequence) {
        return;
    }
    int32 First = Count;
    while (First && Projection.At(First - 1).Sequence > LastIngestedSequence) {
        --First;
    }
    LastIngestedSequence = FMath::Max(LastIngestedSequence, Newest);
    for (int32 Index = First; Index < Count; ++Index) {
        OnChronicleEntry.Broadcast(Projection.At(Index));
    }
}

UMythicWorldChronicleSubsystem *UMythicChronicleRelayComponent::ResolveChronicle() const {
    if (const UWorld *World = GetWorld()) {
        return UWorld::GetSubsystem<UMythicWorldChronicleSubsystem>(World);
    }
    return nullptr;
}

void UMythicChronicleRelayComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(UMythicChronicleRelayComponent, ReplicatedChronicle, COND_OwnerOnly);
}
