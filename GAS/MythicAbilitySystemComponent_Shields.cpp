#include "MythicAbilitySystemComponent.h"
#include "AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "MythicGameplayEffectContext.h"
#include "AttributeSets/Shared/MythicLifeComponent.h"
#include "Abilities/MythicSkillActions.h"
#include "Combat/MythicMassCombat.h"
#include "Combat/MythicShieldGrants.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "GameplayPrediction.h"

namespace {
void InvokeAbilityInput(UMythicAbilitySystemComponent& ASC, const FGameplayAbilitySpec& Spec, EAbilityGenericReplicatedEvent::Type Event) {
    if (!Spec.IsActive()) return;
    if (const UGameplayAbility* Primary = Spec.GetPrimaryInstance()) {
        ASC.InvokeReplicatedEvent(Event, Spec.Handle, Primary->GetCurrentActivationInfo().GetActivationPredictionKey());
        return;
    }
    if (Spec.Ability->GetInstancingPolicy() == EGameplayAbilityInstancingPolicy::InstancedPerExecution) {
        const TArray<UGameplayAbility*> Instances = Spec.GetAbilityInstances();
        for (int32 Index = Instances.Num() - 1; Index >= 0; --Index) {
            const UGameplayAbility* Instance = Instances[Index];
            if (Instance && Instance->IsActive()) {
                ASC.InvokeReplicatedEvent(Event, Spec.Handle, Instance->GetCurrentActivationInfo().GetActivationPredictionKey());
                return;
            }
        }
    }
    // Legacy non-instanced grants keep their activation key on the spec.
    PRAGMA_DISABLE_DEPRECATION_WARNINGS
    if (Spec.Ability->GetInstancingPolicy() == EGameplayAbilityInstancingPolicy::NonInstanced) {
        ASC.InvokeReplicatedEvent(Event, Spec.Handle, Spec.ActivationInfo.GetActivationPredictionKey());
    }
    PRAGMA_ENABLE_DEPRECATION_WARNINGS
}
}

void UMythicAbilitySystemComponent::AbilitySpecInputPressed(FGameplayAbilitySpec& Spec) {
    Super::AbilitySpecInputPressed(Spec);
    InvokeAbilityInput(*this, Spec, EAbilityGenericReplicatedEvent::InputPressed);
}
void UMythicAbilitySystemComponent::AbilitySpecInputReleased(FGameplayAbilitySpec& Spec) {
    Super::AbilitySpecInputReleased(Spec);
    InvokeAbilityInput(*this, Spec, EAbilityGenericReplicatedEvent::InputReleased);
}
int32 UMythicAbilitySystemComponent::AddAbilityGameplayCue(FGameplayTag Tag,const FGameplayCueParameters& Parameters) {
    const auto* Context=FMythicGameplayEffectContext::ExtractEffectContext(Parameters.EffectContext);
    if (!IsOwnerActorAuthoritative() || !Tag.IsValid() || !Context || !Context->SourceActivationId.IsValid() || ActiveGameplayCues.GameplayCues.Num()>=256) return INDEX_NONE;
    const FGuid Activation=Context->SourceActivationId;
    const auto Matches=[Tag,Activation](const FActiveGameplayCue& Cue) {
        const auto* Ctx=FMythicGameplayEffectContext::ExtractEffectContext(Cue.Parameters.EffectContext);
        return Cue.GameplayCueTag==Tag && Ctx && Ctx->SourceActivationId==Activation;
    };
    if (const auto* Existing=ActiveGameplayCues.GameplayCues.FindByPredicate(Matches)) return Existing->ReplicationID;
    const bool AlreadyPresent=ActiveGameplayCues.HasCue(Tag);
    FScopedPredictionWindow AuthoritativeCue(this,FPredictionKey(),false);
    AddGameplayCue(Tag,Parameters);
    // The loose-cue API coalesces WhileActive on the server by tag. These notifies are authored
    // per instigator, so each source needs its own start just as each replicated FastArray item does.
    if (AlreadyPresent) InvokeGameplayCueEvent(Tag,EGameplayCueEvent::WhileActive,Parameters);
    const auto* Added=ActiveGameplayCues.GameplayCues.FindByPredicate(Matches);
    return Added ? Added->ReplicationID : INDEX_NONE;
}
bool UMythicAbilitySystemComponent::RemoveAbilityGameplayCue(int32 ReplicationId) {
    if (!IsOwnerActorAuthoritative() || ReplicationId==INDEX_NONE) return false;
    const int32 Index=ActiveGameplayCues.GameplayCues.IndexOfByPredicate([ReplicationId](const FActiveGameplayCue& Cue){return Cue.ReplicationID==ReplicationId;});
    if (Index==INDEX_NONE) return false;
    const FActiveGameplayCue Removed=ActiveGameplayCues.GameplayCues[Index];
    ActiveGameplayCues.GameplayCues.RemoveAt(Index); ActiveGameplayCues.MarkArrayDirty();
    UpdateTagMap(Removed.GameplayCueTag,-1,EGameplayTagReplicationState::None);
    InvokeGameplayCueEvent(Removed.GameplayCueTag,EGameplayCueEvent::Removed,Removed.Parameters);
    ForceReplication(); return true;
}

namespace {
UE::MassAbilities::FParticipant ShieldParticipant(const AActor *Actor) {
    if (const auto *Life = UMythicLifeComponent::FindHealthComponent(Actor)) {
        const auto Id = MythicMassCombat::Participant(Life->GetMassEntity());
        if (Id.IsValid()) return Id;
    }
#if WITH_DEV_AUTOMATION_TESTS
    // Isolated ability fixtures can have no Mass world.
    if (Actor && Actor->GetWorld() && !Actor->GetWorld()->HasBegunPlay()) return {Actor->GetUniqueID() + 1, MAX_uint32};
#endif
    return {};
}
}

FGuid UMythicAbilitySystemComponent::GrantOwnedShield(const AActor *Source, FGuid ActivationId, FName Key, float Amount, float Duration) {
    auto *Defense = const_cast<UMythicAttributeSet_Defense *>(GetSet<UMythicAttributeSet_Defense>());
    auto *World = GetWorld();
    if (!Defense || !IsOwnerActorAuthoritative() || !IsValid(Source) || !ActivationId.IsValid() || Key.IsNone()
        || !FMath::IsFinite(Amount) || Amount < 0.f || !FMath::IsFinite(Duration) || Duration <= 0.f
        || !World || Source->GetWorld() != World) return {};

    const auto Target = ShieldParticipant(GetAvatarActor());
    const auto Supplier = ShieldParticipant(Source);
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

    const float Before = Defense->GetShield();
    float Maximum;
    if (!Defense->ProjectShieldCapacity(*this, Grants->ExtraCapacity(Target) + Amount, Maximum)) return {};
    const float Added = FMath::Min(Amount, Maximum - Before);
    const FGuid Id = Grants->Grant(Target, Supplier, ActivationId, Key, Amount, Added, Duration,
        MythicMassCombat::FShieldGrants::FRemoved::CreateUObject(this, &ThisClass::OnShieldRemoved));
    if (!Id.IsValid()) return {};
    RefreshShieldCapacity();
    if (!Defense->SetShield(Before + Added)) {
        Grants->Remove(Target, Id);
        return {};
    }
    return Id;
}

void UMythicAbilitySystemComponent::RefreshShieldCapacity() {
    // Re-evaluate the replicated maximum without changing the character's permanent base.
    const auto Attribute = UMythicAttributeSet_Defense::GetMaxShieldAttribute();
    SetNumericAttributeBase(Attribute, GetNumericAttributeBase(Attribute));
}

float UMythicAbilitySystemComponent::ExtraShieldCapacity() const {
    const auto Grants = ShieldGrants.Pin();
    return Grants ? Grants->ExtraCapacity(ShieldTarget) : 0.f;
}

void UMythicAbilitySystemComponent::OnShieldRemoved(FGuid Id, float Remaining) {
    if (Remaining > 0.f) {
        if (auto *Defense = const_cast<UMythicAttributeSet_Defense *>(GetSet<UMythicAttributeSet_Defense>())) {
            Defense->SetShield(Defense->GetShield() - Remaining);
        }
    }
    RefreshShieldCapacity();
    OnOwnedShieldRemoved.Broadcast(Id);
}

void UMythicAbilitySystemComponent::ClearOwnedShields() {
    if (const auto Grants = ShieldGrants.Pin()) Grants->Clear(ShieldTarget);
    ShieldGrants.Reset();
    ShieldTarget = {};
}

bool UMythicAbilitySystemComponent::RemoveOwnedShield(FGuid Handle) {
    const auto Grants = ShieldGrants.Pin();
    return Grants && IsOwnerActorAuthoritative() && Grants->Remove(ShieldTarget, Handle);
}

float UMythicAbilitySystemComponent::GetOwnedShieldRemaining(FGuid Handle) const {
    const auto Grants = ShieldGrants.Pin();
    return Grants ? Grants->Remaining(ShieldTarget, Handle) : 0.f;
}

float UMythicAbilitySystemComponent::GetTotalOwnedShield() const {
    const auto Grants = ShieldGrants.Pin();
    return Grants ? Grants->Total(ShieldTarget) : 0.f;
}

void UMythicAbilitySystemComponent::SettleShieldLoss(float Before, float After, const FGameplayEffectContextHandle &Context) {
    const auto Grants = ShieldGrants.Pin();
    if (!Grants || !IsOwnerActorAuthoritative()) return;
    auto *Hit = FMythicGameplayEffectContext::ExtractEffectContext(Context);
    Grants->Settle(ShieldTarget, Before, After, Hit && Hit->GetShieldAbsorbed() > 0.f, [Hit](FGuid Id, float Spent) {
        Hit->OwnedShieldAbsorption.Add({Id, Spent});
    });
}

void UMythicAbilitySystemComponent::PublishOwnedShieldDamage(const FGameplayEffectContextHandle& Context) {
    if (auto* Mythic=FMythicGameplayEffectContext::ExtractEffectContext(Context)) {
        const auto Receipts=MoveTemp(Mythic->OwnedShieldAbsorption);
        Mythic->OwnedShieldAbsorption.Reset();
        for (const auto& Receipt:Receipts) OnOwnedShieldAbsorbed.Broadcast(Receipt.Handle,Receipt.Amount,Context);
    }
}
