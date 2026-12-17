
#include "World/LivingWorld/Acquaintance/MythicAcquaintanceComponent.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicCurrencyResolver.h"

#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Net/UnrealNetwork.h"

UE_DEFINE_GAMEPLAY_TAG_COMMENT(TAG_NPC_WARMTH_HOSTILE, "Npc.Warmth.Hostile", "Active-conversation NPC holds a grudge (warmth <= -50)")
UE_DEFINE_GAMEPLAY_TAG_COMMENT(TAG_NPC_WARMTH_WARY, "Npc.Warmth.Wary", "Active-conversation NPC is wary (-50 < warmth <= -15)")
UE_DEFINE_GAMEPLAY_TAG_COMMENT(TAG_NPC_WARMTH_STRANGER, "Npc.Warmth.Stranger", "Active-conversation NPC barely knows the player (default)")
UE_DEFINE_GAMEPLAY_TAG_COMMENT(TAG_NPC_WARMTH_ACQUAINTANCE, "Npc.Warmth.Acquaintance", "Active-conversation NPC recognizes the player (15 <= warmth < 45)")
UE_DEFINE_GAMEPLAY_TAG_COMMENT(TAG_NPC_WARMTH_FRIEND, "Npc.Warmth.Friend", "Active-conversation NPC counts the player a friend (45 <= warmth < 80)")
UE_DEFINE_GAMEPLAY_TAG_COMMENT(TAG_NPC_WARMTH_CONFIDANT, "Npc.Warmth.Confidant", "Active-conversation NPC trusts the player fully (warmth >= 80)")

UMythicAcquaintanceComponent::UMythicAcquaintanceComponent() {
    PrimaryComponentTick.bCanEverTick = false;
    PrimaryComponentTick.bStartWithTickEnabled = false;
    SetIsReplicatedByDefault(true);
}

void UMythicAcquaintanceComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(UMythicAcquaintanceComponent, Relations, COND_OwnerOnly);
}

double UMythicAcquaintanceComponent::NowSeconds() const {
    const UWorld *World = GetWorld();
    return World ? UMythicClockSubsystem::Now(*World) : 0.0;
}

float UMythicAcquaintanceComponent::ServerRecordInteraction(const FMythicEntityId &EntityId, FGameplayTag Faction,
                                                            EMythicNpcInteraction Interaction) {
    if (!GetOwner() || !GetOwner()->HasAuthority()) return 0.f;
    const auto Change = FMythicAcquaintanceRules::ApplyInteraction(Relations.Index, Relations.Items, EntityId,
                                                                    Faction, Interaction, NowSeconds(), Config);
    if (Change.Updated) {
        Relations.MarkItemDirty(*Change.Updated);
        const auto Snapshot = *Change.Updated;
        OnRelationChangedNative.Broadcast(Snapshot, Interaction);
        OnAcquaintanceChanged.Broadcast();
    }
    return Change.Warmth;
}

float UMythicAcquaintanceComponent::ServerRecordInteractionForActor(const AActor *Npc, FGameplayTag Faction,
                                                                    EMythicNpcInteraction Interaction) {
    const FMythicEntityId EntityId = MythicCurrency::ResolveEntityId(Npc);
    return EntityId.IsValid() ? ServerRecordInteraction(EntityId, Faction, Interaction) : 0.0f;
}

void UMythicAcquaintanceComponent::RestoreRelations(const TArray<FMythicNpcRelation> &InRelations) {
    const AActor *Owner = GetOwner();
    if (!Owner || !Owner->HasAuthority()) return;
    Relations.Index.Restore(Relations, Relations.Items, InRelations);
    OnAcquaintanceChanged.Broadcast();
}

float UMythicAcquaintanceComponent::WarmthAt(const FMythicNpcRelation &Record, double Now) const {
    return FMythicAcquaintanceRules::DecayedWarmth(Record.Warmth, Record.LastInteractionTime,
        Now, Config.DecayPerDay, Config.SecondsPerWorldDay);
}

const FMythicNpcRelation *UMythicAcquaintanceComponent::FindContact(const FMythicEntityId &Id) const {
    return Relations.Index.Find(Relations.Items, Id);
}

bool UMythicAcquaintanceComponent::GetRelation(const FMythicEntityId &EntityId, FMythicNpcRelation &Out) const {
    const auto *Rel = FindContact(EntityId);
    if (!Rel) {
        return false;
    }
    Out = *Rel;
    Out.Warmth = WarmthAt(*Rel, NowSeconds());
    return true;
}

float UMythicAcquaintanceComponent::GetCurrentWarmth(const FMythicEntityId &EntityId) const {
    FMythicNpcRelation Rel;
    return GetRelation(EntityId, Rel) ? Rel.Warmth : 0.0f;
}

EMythicWarmthTier UMythicAcquaintanceComponent::GetWarmthTierForEntity(const FMythicEntityId &EntityId) const {
    FMythicNpcRelation Rel;
    if (!GetRelation(EntityId, Rel)) {
        return EMythicWarmthTier::Stranger;
    }
    return FMythicAcquaintanceRules::WarmthTier(Rel.Warmth);
}

EMythicWarmthTier UMythicAcquaintanceComponent::GetWarmthTierForActor(const AActor *Npc) const {
    const FMythicEntityId EntityId = MythicCurrency::ResolveEntityId(Npc);
    return EntityId.IsValid() ? GetWarmthTierForEntity(EntityId) : EMythicWarmthTier::Stranger;
}

void UMythicAcquaintanceComponent::OnRep_Relations() {
    Relations.Index.IndexAdded(Relations.Items);
    OnAcquaintanceChanged.Broadcast();
}
