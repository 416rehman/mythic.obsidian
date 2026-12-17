
#include "World/LivingWorld/Chronicle/MythicDossierComponent.h"
#include "World/Clock/MythicClockSubsystem.h"

#include "World/LivingWorld/Acquaintance/MythicAcquaintanceComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Net/UnrealNetwork.h"

namespace {
void UpdateFacts(FMythicNpcDossier &Row, const FText &Name, FGameplayTag Faction, FGameplayTag Role) {
    if (!Name.IsEmpty()) Row.DisplayName = Name;
    if (Faction.IsValid()) Row.Faction = Faction;
    if (Role.IsValid()) Row.RoleTag = Role;
}
}

UMythicDossierComponent::UMythicDossierComponent() {
    PrimaryComponentTick.bCanEverTick = false;
    PrimaryComponentTick.bStartWithTickEnabled = false;
    SetIsReplicatedByDefault(true);
}

void UMythicDossierComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(UMythicDossierComponent, Dossiers, COND_OwnerOnly);
}

void UMythicDossierComponent::BeginPlay() {
    Super::BeginPlay();
    const AActor *Owner = GetOwner();
    if (Owner && Owner->HasAuthority()) {
        if (UMythicAcquaintanceComponent *Acquaintance = Owner->FindComponentByClass<UMythicAcquaintanceComponent>()) {
            RelationChangedHandle = Acquaintance->OnRelationChangedNative.AddUObject(
                this, &UMythicDossierComponent::HandleRelationChanged);
        }
    }
}

void UMythicDossierComponent::EndPlay(const EEndPlayReason::Type EndPlayReason) {
    if (RelationChangedHandle.IsValid()) {
        if (const AActor *Owner = GetOwner()) {
            if (UMythicAcquaintanceComponent *Acquaintance = Owner->FindComponentByClass<UMythicAcquaintanceComponent>()) {
                Acquaintance->OnRelationChangedNative.Remove(RelationChangedHandle);
            }
        }
        RelationChangedHandle.Reset();
    }
    Super::EndPlay(EndPlayReason);
}

FMythicNpcDossier *UMythicDossierComponent::Edit(const FMythicEntityId &Id, bool bCreate) {
    if (!GetOwner() || !GetOwner()->HasAuthority()) return nullptr;
    return Dossiers.Index.Edit(Dossiers.Items, Id, bCreate);
}

void UMythicDossierComponent::Publish(FMythicNpcDossier &Row) {
    Row.LastUpdateTime = UMythicClockSubsystem::Now(*GetWorld());
    Dossiers.MarkItemDirty(Row);
    OnDossiersChanged.Broadcast();
}

void UMythicDossierComponent::HandleRelationChanged(const FMythicNpcRelation &Relation, EMythicNpcInteraction Interaction) {
    if (auto *Row = Edit(Relation.EntityId, true)) {
        FMythicDossierRules::ApplyRelationEvent(*Row, Relation, Interaction);
        Publish(*Row);
    }
}

void UMythicDossierComponent::ServerObserveNpc(const FMythicEntityId &Id, const FText &Name, FGameplayTag Faction,
                                              FGameplayTag Role) {
    auto *Row = Edit(Id, true);
    if (!Row) return;
    ++Row->TimesMet;
    UpdateFacts(*Row, Name, Faction, Role);
    Publish(*Row);
}

void UMythicDossierComponent::ServerRecordNpcDeath(const FMythicEntityId &Id, uint32 KillerNameHash, const FText &Name,
                                                  FGameplayTag Faction, FGameplayTag Role, bool bCreate) {
    if (auto *Row = Edit(Id, bCreate)) {
        Row->bDead = true;
        Row->KillerNameHash = KillerNameHash;
        UpdateFacts(*Row, Name, Faction, Role);
        Publish(*Row);
    }
}

void UMythicDossierComponent::RestoreDossiers(const TArray<FMythicNpcDossier> &Saved) {
    if (!GetOwner() || !GetOwner()->HasAuthority()) return;
    Dossiers.Index.Restore(Dossiers, Dossiers.Items, Saved);
    OnDossiersChanged.Broadcast();
}

bool UMythicDossierComponent::GetDossier(const FMythicEntityId &Id, FMythicNpcDossier &Out) const {
    const auto *Row = Dossiers.Index.Find(Dossiers.Items, Id);
    if (!Row) return false;
    Out = *Row;
    return true;
}

void UMythicDossierComponent::OnRep_Dossiers() {
    Dossiers.Index.IndexAdded(Dossiers.Items);
    OnDossiersChanged.Broadcast();
}
