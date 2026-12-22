#include "MythicStatusGroupReservation.h"
#include "MythicStatusRegistry.h"
#include "MythicStatusEffectDefinition.h"
#include "MythicVitalSchedule.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GameplayEffect.h"
#include "Engine/World.h"
#include "World/Entity/MythicEntityPresentationComponent.h"

UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_STATUS_GROUP_REMOVAL_PROTECTED,"Status.Policy.GroupRemovalProtected",
    "An active effect with this asset tag cannot be consumed by whole-source-group removal.");

namespace {
bool Eligible(const FGameplayEffectSpec &Spec, const UMythicStatusEffectDefinition *Definition, float Remaining) {
    return Definition && Definition->bAllowSourceGroupRemoval && Spec.Def && Spec.Def == Definition->EffectToApply.GetDefaultObject()
        && Spec.GetContext().GetSourceObject() == Definition && Spec.Def->GetStackingType() == EGameplayEffectStackingType::AggregateBySource
        && Spec.GetStackCount() > 0 && FMath::IsFinite(Spec.GetDuration()) && Spec.GetDuration() > 0.f
        && FMath::IsFinite(Remaining) && Remaining > 0.f
        && !Spec.Def->GetAssetTags().HasTag(GAS_STATUS_GROUP_REMOVAL_PROTECTED)
        && !Spec.GetDynamicAssetTags().HasTag(GAS_STATUS_GROUP_REMOVAL_PROTECTED);
}
}

TSharedPtr<FMythicStatusGroupReservation> FMythicStatusGroupReservation::Reserve(
    UMythicAbilitySystemComponent* InRecipient,const TArray<const UMythicStatusEffectDefinition*>& Priority) {
    if (!IsInGameThread() || !IsValid(InRecipient) || !InRecipient->IsOwnerActorAuthoritative()
        || !IsValid(InRecipient->GetAvatarActor()) || !InRecipient->GetWorld() || Priority.IsEmpty()) return {};
    auto* InAvatar=InRecipient->GetAvatarActor();
    auto* InPresentation=InAvatar->FindComponentByClass<UMythicEntityPresentationComponent>();
    const auto InInstance=InPresentation ? InPresentation->GetPresentationInstance() : FMythicEntityPresentationInstance{};
    if (InPresentation && !InInstance.IsValid()) return {};
    const auto Native = FMythicVitalSchedule::ForStatus(*InRecipient);
    const auto At = FTimespan::FromSeconds(UMythicClockSubsystem::Now(*InRecipient->GetWorld()));
    const FGameplayEffectSpec *Selected = nullptr;
    FActiveGameplayEffectHandle EngineHandle;
    UE::MassAbilities::FEffectHandle ClockHandle;
    int32 BestPriority = INDEX_NONE;
    float Longest = 0.f;
    uint64 Earliest = 0;
    const auto Consider = [&](const FGameplayEffectSpec &Spec, float Remaining, uint64 Order,
            FActiveGameplayEffectHandle Engine, UE::MassAbilities::FEffectHandle Clock) {
        const auto *Candidate = Cast<UMythicStatusEffectDefinition>(Spec.GetContext().GetSourceObject());
        if (!Eligible(Spec, Candidate, Remaining)) return;
        const int32 Rank = Priority.IndexOfByKey(Candidate);
        if (Rank == INDEX_NONE || (Selected && Rank > BestPriority)) return;
        if (Rank == BestPriority && (Remaining < Longest || (Remaining == Longest && Order >= Earliest))) return;
        Selected = &Spec;
        EngineHandle = Engine;
        ClockHandle = Clock;
        BestPriority = Rank;
        Longest = Remaining;
        Earliest = Order;
    };
    if (Native) Native->VisitStatuses(*InRecipient, [&](const FMythicTimedStatus &Status) {
        if (!Status.bInhibited) Consider(*Status.Spec.Data, Status.Remaining(At), Status.Handle.ApplicationOrder(), {}, Status.Handle);
    });
    const float Now = InRecipient->GetWorld()->GetTimeSeconds();
    for (const FActiveGameplayEffect &Active : &InRecipient->GetActiveGameplayEffects()) {
        if (Active.IsPendingRemove || Active.bIsInhibited) continue;
        uint64 Order = 0;
        const float Remaining = InRecipient->ReadStatusRemaining(Active, Now, &Order);
        Consider(Active.Spec, Remaining, Order, Active.Handle, {});
    }
    if (!Selected) return {};
    auto Result = MakeShared<FMythicStatusGroupReservation>();
    Result->Recipient = InRecipient;
    Result->Avatar = InAvatar;
    Result->Presentation = InPresentation;
    Result->bHadPresentation = InPresentation != nullptr;
    Result->Instance = InInstance;
    Result->Definition = Priority[BestPriority];
    Result->Handle = EngineHandle;
    Result->NativeHandle = ClockHandle;
    Result->Context = Selected->GetContext();
    Result->Duration = Selected->GetDuration();
    Result->Stacks = Selected->GetStackCount();
    Result->Damage = Selected->GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_DAMAGE, false, 0);
    Result->Control = Selected->GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_CONTROL_MAGNITUDE, false, 0);
    if (EngineHandle.IsValid()) {
        const auto *Effect = InRecipient->GetActiveGameplayEffect(EngineHandle);
        auto *Events = InRecipient->GetActiveEffectEventSet(EngineHandle);
        if (!Effect || !Events) return {};
        Result->StartTime = Effect->StartWorldTime;
        Result->Refresh = InRecipient->OnStatusGroupWillRefresh.AddSP(Result, &FMythicStatusGroupReservation::OnRefresh);
        Result->StackChanged = Events->OnStackChanged.AddSP(Result, &FMythicStatusGroupReservation::OnStackChanged);
        Result->TimeChanged = Events->OnTimeChanged.AddSP(Result, &FMythicStatusGroupReservation::OnTimeChanged);
        Result->Removed = Events->OnEffectRemoved.AddSP(Result, &FMythicStatusGroupReservation::OnRemoved);
        Result->Inhibited = Events->OnInhibitionChanged.AddSP(Result, &FMythicStatusGroupReservation::OnInhibited);
    }
    if (InPresentation) Result->IncarnationEnded = InPresentation->OnPresentationDeactivated.AddSP(
        Result, &FMythicStatusGroupReservation::OnIncarnationEnded);
    return Result;
}

bool FMythicStatusGroupReservation::IsCurrent() const {
    float Remaining;
    return ReadCurrent(Remaining);
}

bool FMythicStatusGroupReservation::ReadCurrent(float &Remaining) const {
    auto* ASC=Recipient.Get();
    if (!IsInGameThread() || bReleased || Revision!=1 || !ASC || !ASC->IsOwnerActorAuthoritative()
        || !Avatar.IsValid() || ASC->GetAvatarActor()!=Avatar.Get() || !ASC->GetWorld()
        || (bHadPresentation && (!Presentation.IsValid() || !Presentation->RepresentsInstance(Instance)))) return false;
    const FGameplayEffectSpec *Spec;
    FMythicTimedStatus Active;
    if (NativeHandle.IsValid()) {
        const auto Store = FMythicVitalSchedule::ForStatus(*ASC);
        if (!Store || !Store->ReadStatus(*ASC, NativeHandle, Active) || Active.bInhibited) return false;
        Spec = Active.Spec.Data.Get();
        Remaining = Active.Remaining(FTimespan::FromSeconds(UMythicClockSubsystem::Now(*ASC->GetWorld())));
    } else {
        const auto *Effect = ASC->GetActiveGameplayEffect(Handle);
        if (!Effect || Effect->IsPendingRemove || Effect->bIsInhibited || Effect->StartWorldTime != StartTime) return false;
        Remaining = ASC->ReadStatusRemaining(*Effect, ASC->GetWorld()->GetTimeSeconds());
        Spec = &Effect->Spec;
    }
    if (Spec->GetContext().Get() != Context.Get() || !Eligible(*Spec, Definition.Get(), Remaining)) return false;
    UMythicStatusRegistry::RefreshSource(*Spec, *ASC->GetWorld());
    return Spec->GetDuration() == Duration && Spec->GetStackCount() == Stacks
        && Spec->GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_DAMAGE, false, 0) == Damage
        && Spec->GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_CONTROL_MAGNITUDE, false, 0) == Control;
}

FMythicStatusGroupRemoval FMythicStatusGroupReservation::Consume() {
    FMythicStatusGroupRemoval Result;
    if (!ReadCurrent(Result.RemainingSeconds)) { Release(); return Result; }
    auto* ASC=Recipient.Get();
    Result.Definition=const_cast<UMythicStatusEffectDefinition*>(Definition.Get());
    Result.StackCount=Stacks; Result.DamagePerTick=Damage; Result.ControlMagnitude=Control;
    Result.RemovedContext=Context;
    // Removal callbacks can immediately try to consume this reservation again.
    Release();
    if (NativeHandle.IsValid()) {
        const auto Store = FMythicVitalSchedule::ForStatus(*ASC);
        if (!Store || !Store->RemoveStatus(*ASC, NativeHandle)) return {};
    } else if (!ASC->RemoveActiveGameplayEffect(Handle)) return {};
    Result.bRemoved=true; Result.ReceiptId=FGuid::NewGuid();
    return Result;
}

void FMythicStatusGroupReservation::Release() {
    if (bReleased) return;
    bReleased=true;
    if (auto *ASC = Recipient.Get(); ASC && Handle.IsValid()) {
        ASC->OnStatusGroupWillRefresh.Remove(Refresh);
        if (auto* Events=ASC->GetActiveEffectEventSet(Handle)) {
            Events->OnStackChanged.Remove(StackChanged); Events->OnTimeChanged.Remove(TimeChanged);
            Events->OnEffectRemoved.Remove(Removed); Events->OnInhibitionChanged.Remove(Inhibited);
        }
    }
    if (auto* Adapter=Presentation.Get()) Adapter->OnPresentationDeactivated.Remove(IncarnationEnded);
}

FMythicStatusGroupReservation::~FMythicStatusGroupReservation() { Release(); }
