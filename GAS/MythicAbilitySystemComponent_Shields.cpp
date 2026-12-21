#include "MythicAbilitySystemComponent.h"
#include "Abilities/MythicGA_AbilityWindow.h"
#include "AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "MythicGameplayEffectContext.h"
#include "MythicTags_GAS.h"
#include "Settings/MythicCombatSettings.h"
#include "TimerManager.h"
#include "Algo/BinarySearch.h"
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
void UMythicAbilitySystemComponent::CancelAbilityWindows(bool bOnlyBeforeCommit) {
    CancelAbilitiesByFunc([bOnlyBeforeCommit](const UMythicGameplayAbility *Ability, FGameplayAbilitySpecHandle) {
        const auto *Window = Cast<UMythicGA_AbilityWindow>(Ability);
        return Window && (!bOnlyBeforeCommit || Window->IsAwaitingCommit());
    }, true);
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
FGuid UMythicAbilitySystemComponent::GrantOwnedShield(UObject *Source, FGuid ActivationId, FName Key, float Amount, float Duration) {
    auto *Defense = const_cast<UMythicAttributeSet_Defense *>(GetSet<UMythicAttributeSet_Defense>());
    if (!Defense || !IsOwnerActorAuthoritative() || !IsValid(Source) || !ActivationId.IsValid() || Key.IsNone()
        || !FMath::IsFinite(Amount) || Amount < 0 || !FMath::IsFinite(Duration) || Duration <= 0 || !GetWorld()) return {};

    if (!OwnedShields.IsEmpty() && OwnedShields[0].Expiry <= GetWorld()->GetTimeSeconds()) ExpireOwnedShields();
    const auto *Previous = OwnedShields.FindByPredicate([&](const FOwnedShield &Entry) {
        return Entry.Source == Source && Entry.ActivationId == ActivationId && Entry.LocalKey == Key;
    });
    if (Previous) RemoveOwnedShield(Previous->Handle);
    if (Amount == 0.f) return {};

    const auto &MaximumEffect = UMythicCombatSettings::Get().RuneGuardMaxShieldEffect;
    auto *MaximumClass = MaximumEffect.Get();
    if (!MaximumClass) MaximumClass = MaximumEffect.LoadSynchronous();
    if (!MaximumClass) return {};
    auto Spec = MakeOutgoingSpec(MaximumClass, 1, MakeEffectContext());
    if (!Spec.IsValid()) return {};
    Spec.Data->SetSetByCallerMagnitude(GAS_SETBYCALLER_GENERIC, Amount);
    Spec.Data->SetSetByCallerMagnitude(GAS_SETBYCALLER_DURATION, Duration);
    // Only the grant expires. A separate timeout for capacity could remove protection twice.
    Spec.Data->SetDuration(UGameplayEffect::INFINITE_DURATION, true);
    const auto Maximum = ApplyGameplayEffectSpecToSelf(*Spec.Data.Get());
    if (!Maximum.IsValid()) return {};

    const float Before = Defense->GetShield();
    const float Added = Defense->SetShield(Before + Amount) ? Defense->GetShield() - Before : 0.f;
    if (Added <= 0.f) {
        RemoveActiveGameplayEffect(Maximum);
        return {};
    }
    const double Expires = double(GetWorld()->GetTimeSeconds()) + Duration;
    const FOwnedShield Entry{FGuid::NewGuid(), Source, ActivationId, Key, Added, Expires, Maximum};
    // Equal deadlines spend the oldest grant first.
    const int32 Index = Algo::UpperBoundBy(OwnedShields, Expires, &FOwnedShield::Expiry);
    OwnedShields.Insert(Entry, Index);
    if (auto *Removed = OnGameplayEffectRemoved_InfoDelegate(Maximum)) {
        Removed->AddWeakLambda(this, [this, Id = Entry.Handle](const FGameplayEffectRemovalInfo &) {
            RemoveOwnedShieldInternal(Id, true);
        });
    }
    if (Index == 0) ScheduleShieldExpiry();
    return Entry.Handle;
}

bool UMythicAbilitySystemComponent::RemoveOwnedShield(FGuid Handle) {
    return RemoveOwnedShieldInternal(Handle, false);
}

bool UMythicAbilitySystemComponent::RemoveOwnedShieldInternal(FGuid Handle, bool bMaximumAlreadyRemoved) {
    if (!IsOwnerActorAuthoritative()) return false;
    const int32 Index = OwnedShields.IndexOfByPredicate([Handle](const auto &S) { return S.Handle == Handle; });
    if (Index == INDEX_NONE) return false;
    const FOwnedShield Removed = OwnedShields[Index];
    OwnedShields.RemoveAt(Index, 1, EAllowShrinking::No);
    if (Removed.Remaining > 0.f) {
        if (auto *Defense = const_cast<UMythicAttributeSet_Defense *>(GetSet<UMythicAttributeSet_Defense>())) {
            Defense->SetShield(Defense->GetShield() - Removed.Remaining);
        }
    }
    if (!bMaximumAlreadyRemoved) RemoveActiveGameplayEffect(Removed.MaximumEffect);
    if (Index == 0) ScheduleShieldExpiry();
    OnOwnedShieldRemoved.Broadcast(Handle);
    return true;
}

float UMythicAbilitySystemComponent::GetOwnedShieldRemaining(FGuid Handle) const {
    const auto *Entry = OwnedShields.FindByPredicate([Handle](const auto &S) { return S.Handle == Handle; });
    return Entry ? Entry->Remaining : 0.f;
}

float UMythicAbilitySystemComponent::GetTotalOwnedShield() const {
    float Total = 0.f;
    for (const auto &Entry : OwnedShields) Total += Entry.Remaining;
    return Total;
}

void UMythicAbilitySystemComponent::SettleShieldLoss(float Before, float After, const FGameplayEffectContextHandle &Context) {
    if (OwnedShields.IsEmpty() || !IsOwnerActorAuthoritative() || Before <= After) return;
    auto *Hit = FMythicGameplayEffectContext::ExtractEffectContext(Context);
    const bool bDamage = Hit && Hit->GetShieldAbsorbed() > 0.f;
    float Loss = Before - After;
    if (!bDamage) {
        // GAS can lower the maximum before notifying us which grant it removed.
        float Total = 0.f;
        for (auto &Entry : OwnedShields) {
            if (Loss > 0.f && !GetActiveGameplayEffect(Entry.MaximumEffect)) {
                const float Clamped = FMath::Min(Loss, Entry.Remaining);
                Entry.Remaining -= Clamped;
                Loss -= Clamped;
            }
            Total += Entry.Remaining;
        }
        Loss = Total - After;
    }
    for (auto &Entry : OwnedShields) {
        if (Loss <= 0.f) break;
        const float Spent = FMath::Min(Loss, Entry.Remaining);
        Entry.Remaining -= Spent;
        Loss -= Spent;
        if (bDamage && Spent > 0.f) Hit->OwnedShieldAbsorption.Add({Entry.Handle, Spent});
    }
}

void UMythicAbilitySystemComponent::PublishOwnedShieldDamage(const FGameplayEffectContextHandle& Context) {
    if (auto* Mythic=FMythicGameplayEffectContext::ExtractEffectContext(Context)) {
        const auto Receipts=MoveTemp(Mythic->OwnedShieldAbsorption);
        Mythic->OwnedShieldAbsorption.Reset();
        for (const auto& Receipt:Receipts) OnOwnedShieldAbsorbed.Broadcast(Receipt.Handle,Receipt.Amount,Context);
    }
}
void UMythicAbilitySystemComponent::ScheduleShieldExpiry() {
    if (!GetWorld()) return;
    GetWorld()->GetTimerManager().ClearTimer(OwnedShieldTimer);
    if (OwnedShields.IsEmpty()) return;
    const double Remaining = OwnedShields[0].Expiry - GetWorld()->GetTimeSeconds();
    GetWorld()->GetTimerManager().SetTimer(OwnedShieldTimer, this, &ThisClass::ExpireOwnedShields,
        FMath::Max(UE_SMALL_NUMBER, static_cast<float>(Remaining)), false);
}
void UMythicAbilitySystemComponent::ExpireOwnedShields() {
    if (!GetWorld()) return;
    const double Now = GetWorld()->GetTimeSeconds();
    TArray<FGuid, TInlineAllocator<4>> Expired;
    for (const auto &Entry : OwnedShields) {
        if (!Entry.Source.IsValid() || Entry.Expiry <= Now) Expired.Add(Entry.Handle);
    }
    for (FGuid Id : Expired) RemoveOwnedShield(Id);
    // Timer delay is a float and can round down before the first deadline.
    if (!OwnedShields.IsEmpty() && OwnedShields[0].Expiry > Now) ScheduleShieldExpiry();
}
