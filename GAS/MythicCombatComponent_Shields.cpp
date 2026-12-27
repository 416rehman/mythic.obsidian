#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicEffectContext.h"
#include "Abilities/MythicSkillActions.h"
#include "Combat/MythicMassCombat.h"
#include "Combat/MythicShieldGrants.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Stats/MythicTags_Stats.h"

int32 UMythicCombatComponent::HoldCue(FGameplayTag Tag, const FMythicCueParameters &Parameters, FGuid ActivationId) {
    if (!IsOwnerActorAuthoritative() || !Tag.IsValid() || !ActivationId.IsValid()) return INDEX_NONE;
    const auto *Existing = HeldCues.Items.FindByPredicate([&](const FMythicHeldCue &Held) {
        return Held.Cue == Tag && Held.Activation == ActivationId;
    });
    if (Existing) return Existing->ReplicationID;
    auto &Added = HeldCues.Items.AddDefaulted_GetRef();
    Added.Cue = Tag;
    Added.Parameters = Parameters;
    Added.Activation = ActivationId;
    Added.Show(*this);
    HeldCues.MarkItemDirty(Added);
    const int32 Id = Added.ReplicationID;
    MARK_PROPERTY_DIRTY_FROM_NAME(UMythicCombatComponent, HeldCues, this);
    GetOwner()->ForceNetUpdate();
    return Id;
}

bool UMythicCombatComponent::ReleaseCue(int32 ReplicationId) {
    const int32 Index = HeldCues.Items.IndexOfByPredicate([ReplicationId](const FMythicHeldCue &Held) {
        return Held.ReplicationID == ReplicationId;
    });
    if (Index == INDEX_NONE || ReplicationId == INDEX_NONE || !IsOwnerActorAuthoritative()) return false;
    HeldCues.Items[Index].Hide();
    HeldCues.Items.RemoveAt(Index);
    HeldCues.MarkArrayDirty();
    MARK_PROPERTY_DIRTY_FROM_NAME(UMythicCombatComponent, HeldCues, this);
    GetOwner()->ForceNetUpdate();
    return true;
}

FGuid UMythicCombatComponent::GrantOwnedShield(const AActor *Source, FGuid ActivationId, FName Key, float Amount, float Duration) {
    auto *World = GetWorld();
    if (!IsOwnerActorAuthoritative() || !IsValid(Source) || !ActivationId.IsValid() || Key.IsNone()
        || !FMath::IsFinite(Amount) || Amount < 0.f || !FMath::IsFinite(Duration) || Duration <= 0.f
        || !World || Source->GetWorld() != World) return {};

    const auto Target = MythicMassCombat::Participant(GetAvatarActor());
    const auto Supplier = MythicMassCombat::Participant(Source);
    auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    if (!Target.IsValid() || !Supplier.IsValid() || !Clock) return {};
    const auto Grants = Clock->SkillActions()->ShieldGrants(*World, Duration);
    if (!Grants) return {};
    if (ShieldTarget != Target) ClearOwnedShields();
    ShieldTarget = Target;
    ShieldGrants = Grants;
    const FGuid Previous = Grants->Find(Target, Supplier, ActivationId, Key);
    if (Previous.IsValid()) Grants->Remove(Target, Previous);
    if (Amount == 0.f) return {};

    const float Before = GetShield();
    float Maximum;
    if (!ProjectShieldCapacity(Grants->ExtraCapacity(Target) + Amount, Maximum)) return {};
    const float Added = FMath::Min(Amount, Maximum - Before);
    const FGuid Id = Grants->Grant(Target, Supplier, ActivationId, Key, Amount, Added, Duration,
        MythicMassCombat::FShieldGrants::FRemoved::CreateUObject(this, &ThisClass::OnShieldRemoved));
    if (!Id.IsValid()) return {};
    RefreshShieldCapacity();
    if (!SetShield(Before + Added)) {
        Grants->Remove(Target, Id);
        return {};
    }
    return Id;
}

void UMythicCombatComponent::RefreshShieldCapacity() {
    RefreshStat(STAT_MAX_SHIELD);
}

float UMythicCombatComponent::ExtraShieldCapacity() const {
    const auto Grants = ShieldGrants.Pin();
    return Grants ? Grants->ExtraCapacity(ShieldTarget) : 0.f;
}

void UMythicCombatComponent::OnShieldRemoved(FGuid Id, float Remaining) {
    if (Remaining > 0.f) SetShield(GetShield() - Remaining);
    RefreshShieldCapacity();
    OnOwnedShieldRemoved.Broadcast(Id);
}

void UMythicCombatComponent::ClearOwnedShields() {
    if (const auto Grants = ShieldGrants.Pin()) Grants->Clear(ShieldTarget);
    ShieldGrants.Reset();
    ShieldTarget = {};
}

bool UMythicCombatComponent::RemoveOwnedShield(FGuid Handle) {
    const auto Grants = ShieldGrants.Pin();
    return Grants && IsOwnerActorAuthoritative() && Grants->Remove(ShieldTarget, Handle);
}

float UMythicCombatComponent::GetOwnedShieldRemaining(FGuid Handle) const {
    const auto Grants = ShieldGrants.Pin();
    return Grants ? Grants->Remaining(ShieldTarget, Handle) : 0.f;
}

float UMythicCombatComponent::GetTotalOwnedShield() const {
    const auto Grants = ShieldGrants.Pin();
    return Grants ? Grants->Total(ShieldTarget) : 0.f;
}

void UMythicCombatComponent::SettleShieldLoss(float Before, float After, const FMythicEffectContextHandle &Context) {
    const auto Grants = ShieldGrants.Pin();
    if (!Grants || !IsOwnerActorAuthoritative()) return;
    auto *Hit = Context.Get();
    Grants->Settle(ShieldTarget, Before, After, Hit && Hit->GetShieldAbsorbed() > 0.f, [Hit](FGuid Id, float Spent) {
        Hit->OwnedShieldAbsorption.Add({Id, Spent});
    });
}

void UMythicCombatComponent::PublishOwnedShieldDamage(const FMythicEffectContextHandle& Context) {
    if (auto* Mythic=Context.Get()) {
        const auto Receipts=MoveTemp(Mythic->OwnedShieldAbsorption);
        Mythic->OwnedShieldAbsorption.Reset();
        for (const auto& Receipt:Receipts) OnOwnedShieldAbsorbed.Broadcast(Receipt.Handle,Receipt.Amount,Context);
    }
}
