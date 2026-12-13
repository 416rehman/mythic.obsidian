#include "World/POI/MythicPOIReplicator.h"

#include "Engine/World.h"
#include "GameModes/GameState/MythicGameState.h"
#include "Net/UnrealNetwork.h"
#include "Subsystem/SaveSystem/World/SavedWorldFlags.h"

AMythicPOIReplicator::AMythicPOIReplicator() {
    bReplicates = true;
    bAlwaysRelevant = true;
    bNetLoadOnClient = false;
    PrimaryActorTick.bCanEverTick = false;
    POIProxies.OwnerReplicator = this;
}

void AMythicPOIReplicator::BeginPlay() {
    Super::BeginPlay();
    UWorld *World = GetWorld();
    World->GameStateSetEvent.AddUObject(this, &ThisClass::SetGameState);
    SetGameState(World->GetGameState());
}

void AMythicPOIReplicator::EndPlay(const EEndPlayReason::Type EndPlayReason) {
    GetWorld()->GameStateSetEvent.RemoveAll(this);
    SetGameState(nullptr);
    Super::EndPlay(EndPlayReason);
}

const AMythicPOIReplicator *AMythicPOIReplicator::ForWorld(const UWorld *World) {
    const auto *State = World ? World->GetGameState<AMythicGameState>() : nullptr;
    const auto *Projection = State && State->GetWorld() == World ? State->POIProjection.Get() : nullptr;
    return Projection && Projection->GetWorld() == World ? Projection : nullptr;
}

void AMythicPOIReplicator::SetGameState(AGameStateBase *NewState) {
    auto *Next = Cast<AMythicGameState>(NewState);
    if (Next && Next->GetWorld() != GetWorld()) {
        Next = nullptr;
    }
    AMythicGameState *Previous = BoundState.Get();
    if (Previous == Next) {
        return;
    }
    // A late EndPlay from an old channel must leave its replacement registered.
    if (Previous && Previous->POIProjection == this) {
        Previous->POIProjection.Reset();
        Previous->OnPOIsChanged.Broadcast();
    }
    BoundState = Next;
    if (Next) {
        Next->POIProjection = this;
        NotifyChanged();
    }
}

void AMythicPOIReplicator::NotifyChanged() const {
    if (auto *State = BoundState.Get(); State && ForWorld(GetWorld()) == this) {
        State->OnPOIsChanged.Broadcast();
    }
}

void AMythicPOIReplicator::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AMythicPOIReplicator, POIProxies);
}

void AMythicPOIReplicator::AddProjection(const FSerializedPOIUnlock &Row) {
    check(HasAuthority());
    auto &Item = POIProxies.Items.AddDefaulted_GetRef();
    Item.POIId = Row.POIId;
    Item.Anchor = Row.Anchor;
    Item.POITag = Row.POITag;
    Item.DisplayName = Row.DisplayName;
    POIProxies.MarkItemDirty(Item);
}

void AMythicPOIReplicator::ReplaceProjection(TConstArrayView<FSerializedPOIUnlock> Rows) {
    if (!POIProxies.Items.IsEmpty()) {
        POIProxies.Items.Reset(Rows.Num());
        POIProxies.MarkArrayDirty();
    }
    POIProxies.Items.Reserve(Rows.Num());
    for (const auto &Row : Rows) {
        AddProjection(Row);
    }
    NotifyChanged();
}

void FMythicPOIProxyArray::PostReplicatedReceive(const FFastArraySerializer::FPostReplicatedReceiveParameters &) {
    // Initial replication can precede BeginPlay. Binding the GameState replays that complete view.
    if (const auto *Projection = OwnerReplicator.Get()) {
        Projection->NotifyChanged();
    }
}
