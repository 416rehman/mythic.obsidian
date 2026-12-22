#include "MythicStatusGroupReservation.h"
#include "MythicStatusRegistry.h"
#include "MythicStatusEffectDefinition.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GameplayEffect.h"
#include "Engine/World.h"
#include "World/Entity/MythicEntityPresentationComponent.h"

UE_DEFINE_GAMEPLAY_TAG_COMMENT(GAS_STATUS_GROUP_REMOVAL_PROTECTED,"Status.Policy.GroupRemovalProtected",
    "An active effect with this asset tag cannot be consumed by whole-source-group removal.");

namespace {
bool Eligible(const FActiveGameplayEffect* Effect, const UMythicStatusEffectDefinition* Definition,
              const UMythicAbilitySystemComponent &ASC, float Now, float &Remaining, uint64 *Order = nullptr) {
    if (!Effect || !Definition || !Definition->bAllowSourceGroupRemoval || !Definition->EffectToApply || !Effect->Spec.Def
        || Effect->IsPendingRemove || Effect->bIsInhibited
        || Effect->Spec.Def != Definition->EffectToApply.GetDefaultObject()
        || Effect->Spec.GetContext().GetSourceObject()!=Definition
        || Effect->Spec.Def->GetStackingType()!=EGameplayEffectStackingType::AggregateBySource
        || Effect->Spec.GetStackCount()<1 || !FMath::IsFinite(Effect->GetDuration()) || Effect->GetDuration()<=0) return false;
    Remaining = ASC.ReadStatusRemaining(*Effect, Now, Order);
    if (!FMath::IsFinite(Remaining) || Remaining <= 0.f) return false;
    return !Effect->Spec.Def->GetAssetTags().HasTag(GAS_STATUS_GROUP_REMOVAL_PROTECTED)
        && !Effect->Spec.GetDynamicAssetTags().HasTag(GAS_STATUS_GROUP_REMOVAL_PROTECTED);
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
    const float Now = InRecipient->GetWorld()->GetTimeSeconds();
    FActiveGameplayEffectHandle Selected;
    int32 BestPriority = INDEX_NONE;
    float Longest = 0.f;
    uint64 Earliest = 0;
    for (const FActiveGameplayEffect &Active : &InRecipient->GetActiveGameplayEffects()) {
        const auto *Candidate = Cast<UMythicStatusEffectDefinition>(Active.Spec.GetContext().GetSourceObject());
        if (!Candidate || !Candidate->bAllowSourceGroupRemoval) continue;
        const int32 Rank = Priority.IndexOfByKey(Candidate);
        if (Rank == INDEX_NONE || (Selected.IsValid() && Rank > BestPriority)) continue;
        uint64 Order = 0;
        float Remaining = 0.f;
        if (!Eligible(&Active, Candidate, *InRecipient, Now, Remaining, &Order)) continue;
        if (Rank == BestPriority && (Remaining < Longest || (Remaining == Longest && Order >= Earliest))) continue;
        Selected = Active.Handle;
        BestPriority = Rank;
        Longest = Remaining;
        Earliest = Order;
    }
    if (!Selected.IsValid()) return {};
    const auto* Effect=InRecipient->GetActiveGameplayEffect(Selected);
    auto* Events=InRecipient->GetActiveEffectEventSet(Selected);
    if (!Effect || !Events) return {};
    TSharedPtr<FMythicStatusGroupReservation> Result=MakeShared<FMythicStatusGroupReservation>();
    Result->Recipient=InRecipient; Result->Avatar=InAvatar; Result->Presentation=InPresentation;
    Result->bHadPresentation=InPresentation!=nullptr; Result->Instance=InInstance;
    Result->Definition = Priority[BestPriority];
    Result->Handle=Selected; Result->Context=Effect->Spec.GetContext();
    Result->StartTime=Effect->StartWorldTime; Result->Duration=Effect->GetDuration(); Result->Stacks=Effect->Spec.GetStackCount();
    Result->Damage=Effect->Spec.GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_DAMAGE,false,0);
    Result->Control=Effect->Spec.GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_CONTROL_MAGNITUDE,false,0);
    Result->Refresh = InRecipient->OnStatusGroupWillRefresh.AddSP(Result.ToSharedRef(), &FMythicStatusGroupReservation::OnRefresh);
    Result->StackChanged=Events->OnStackChanged.AddSP(Result.ToSharedRef(),&FMythicStatusGroupReservation::OnStackChanged);
    Result->TimeChanged=Events->OnTimeChanged.AddSP(Result.ToSharedRef(),&FMythicStatusGroupReservation::OnTimeChanged);
    Result->Removed=Events->OnEffectRemoved.AddSP(Result.ToSharedRef(),&FMythicStatusGroupReservation::OnRemoved);
    Result->Inhibited=Events->OnInhibitionChanged.AddSP(Result.ToSharedRef(),&FMythicStatusGroupReservation::OnInhibited);
    if (InPresentation) Result->IncarnationEnded=InPresentation->OnPresentationDeactivated.AddSP(Result.ToSharedRef(),&FMythicStatusGroupReservation::OnIncarnationEnded);
    return Result;
}

bool FMythicStatusGroupReservation::IsCurrent() const {
    auto* ASC=Recipient.Get();
    if (!IsInGameThread() || bReleased || Revision!=1 || !ASC || !ASC->IsOwnerActorAuthoritative()
        || !Avatar.IsValid() || ASC->GetAvatarActor()!=Avatar.Get() || !ASC->GetWorld()
        || (bHadPresentation && (!Presentation.IsValid() || !Presentation->RepresentsInstance(Instance)))) return false;
    const auto* Effect=ASC->GetActiveGameplayEffect(Handle);
    float Remaining;
    if (!Eligible(Effect, Definition.Get(), *ASC, ASC->GetWorld()->GetTimeSeconds(), Remaining)) return false;
    UMythicStatusRegistry::RefreshSource(Effect->Spec, *ASC->GetWorld());
    return Effect->Spec.GetContext().Get()==Context.Get() && Effect->StartWorldTime==StartTime
        && Effect->GetDuration()==Duration && Effect->Spec.GetStackCount()==Stacks
        && Effect->Spec.GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_DAMAGE,false,0)==Damage
        && Effect->Spec.GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_CONTROL_MAGNITUDE,false,0)==Control;
}

FMythicStatusGroupRemoval FMythicStatusGroupReservation::Consume() {
    FMythicStatusGroupRemoval Result;
    if (!IsCurrent()) { Release(); return Result; }
    auto* ASC=Recipient.Get();
    Result.Definition=const_cast<UMythicStatusEffectDefinition*>(Definition.Get());
    Result.StackCount=Stacks; Result.DamagePerTick=Damage; Result.ControlMagnitude=Control;
    Result.RemainingSeconds = ASC->ReadStatusRemaining(*ASC->GetActiveGameplayEffect(Handle), ASC->GetWorld()->GetTimeSeconds());
    Result.RemovedContext=Context;
    Release(); // Claim before GAS removal callbacks. Reentry and a second consumer cannot replay this lease.
    if (!ASC->RemoveActiveGameplayEffect(Handle)) return {};
    Result.bRemoved=true; Result.ReceiptId=FGuid::NewGuid();
    return Result;
}

void FMythicStatusGroupReservation::Release() {
    if (bReleased) return;
    bReleased=true;
    if (auto* ASC=Recipient.Get()) {
        ASC->OnStatusGroupWillRefresh.Remove(Refresh);
        if (auto* Events=ASC->GetActiveEffectEventSet(Handle)) {
            Events->OnStackChanged.Remove(StackChanged); Events->OnTimeChanged.Remove(TimeChanged);
            Events->OnEffectRemoved.Remove(Removed); Events->OnInhibitionChanged.Remove(Inhibited);
        }
    }
    if (auto* Adapter=Presentation.Get()) Adapter->OnPresentationDeactivated.Remove(IncarnationEnded);
}

FMythicStatusGroupReservation::~FMythicStatusGroupReservation() { Release(); }
