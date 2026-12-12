#include "World/LivingWorld/Chronicle/MythicChronicleRelayComponent.h"

#include "World/LivingWorld/Chronicle/MythicWorldChronicleSubsystem.h"
#include "GameFramework/Actor.h"
#include "Engine/GameInstance.h"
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
    if (auto *Chronicle = ResolveChronicle()) {
        Chronicle->IngestReplicatedProjection(*this);
    }
}

UMythicWorldChronicleSubsystem *UMythicChronicleRelayComponent::ResolveChronicle() const {
    if (const UWorld *World = GetWorld()) {
        if (UGameInstance *GI = World->GetGameInstance()) {
            return GI->GetSubsystem<UMythicWorldChronicleSubsystem>();
        }
    }
    return nullptr;
}

void UMythicChronicleRelayComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(UMythicChronicleRelayComponent, ReplicatedChronicle, COND_OwnerOnly);
}
