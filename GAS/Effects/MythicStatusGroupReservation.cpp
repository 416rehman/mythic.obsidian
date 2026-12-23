#include "MythicStatusGroupReservation.h"
#include "MythicStatusRegistry.h"
#include "MythicStatusEffectDefinition.h"
#include "MythicVitalSchedule.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "GAS/MythicCombatComponent.h"
#include "GameplayEffect.h"
#include "Engine/World.h"
#include "World/Entity/MythicEntityPresentationComponent.h"

namespace {
float SecondsLeft(const FMythicTimedStatus &Status, const UWorld &World) {
    return Status.Remaining(FTimespan::FromSeconds(UMythicClockSubsystem::Now(World)));
}

bool Eligible(const FMythicTimedStatus &Status, const UMythicStatusEffectDefinition *Definition, const UWorld &World) {
    const auto &Spec = *Status.Spec.Data;
    return Definition && Definition->bAllowSourceGroupRemoval && Spec.GetContext().GetSourceObject() == Definition
        && Spec.Def->GetStackingType() == EGameplayEffectStackingType::AggregateBySource && SecondsLeft(Status, World) > 0.f;
}
}

TSharedPtr<FMythicStatusGroupReservation> FMythicStatusGroupReservation::Reserve(
    UMythicCombatComponent* InRecipient,const TArray<const UMythicStatusEffectDefinition*>& Priority) {
    if (!IsInGameThread() || !IsValid(InRecipient) || !InRecipient->IsOwnerActorAuthoritative()
        || !IsValid(InRecipient->GetAvatarActor()) || !InRecipient->GetWorld() || Priority.IsEmpty()) return {};
    auto* InAvatar=InRecipient->GetAvatarActor();
    auto* InPresentation=InAvatar->FindComponentByClass<UMythicEntityPresentationComponent>();
    const auto InInstance=InPresentation ? InPresentation->GetPresentationInstance() : FMythicEntityPresentationInstance{};
    if (InPresentation && !InInstance.IsValid()) return {};
    const auto Clock = FMythicVitalSchedule::ForStatus(*InRecipient);
    if (!Clock) return {};
    const auto &World = *InRecipient->GetWorld();
    FMythicTimedStatus Selected;
    int32 BestPriority = Priority.Num();
    float Longest = 0.f;
    // The oldest comes first, so it wins a tie.
    Clock->VisitStatuses(*InRecipient, [&](const FMythicTimedStatus &Status) {
        const auto *Candidate = Cast<UMythicStatusEffectDefinition>(Status.Spec.Data->GetContext().GetSourceObject());
        if (!Eligible(Status, Candidate, World)) return;
        const float Remaining = SecondsLeft(Status, World);
        const int32 Rank = Priority.IndexOfByKey(Candidate);
        if (Rank == INDEX_NONE || Rank > BestPriority || (Rank == BestPriority && Remaining <= Longest)) return;
        Selected = Status;
        BestPriority = Rank;
        Longest = Remaining;
    });
    if (!Selected.Spec.IsValid()) return {};
    auto Result = MakeShared<FMythicStatusGroupReservation>();
    Result->Recipient = InRecipient;
    Result->Avatar = InAvatar;
    Result->Presentation = InPresentation;
    Result->bHadPresentation = InPresentation != nullptr;
    Result->Instance = InInstance;
    Result->Definition = Priority[BestPriority];
    Result->Handle = Selected.Handle;
    Result->Context = Selected.Spec.Data->GetContext();
    if (InPresentation) Result->IncarnationEnded = InPresentation->OnPresentationDeactivated.AddSP(
        Result, &FMythicStatusGroupReservation::OnIncarnationEnded);
    return Result;
}

bool FMythicStatusGroupReservation::IsCurrent() const {
    FMythicTimedStatus Active;
    return ReadCurrent(Active);
}

bool FMythicStatusGroupReservation::ReadCurrent(FMythicTimedStatus &Out) const {
    auto* ASC=Recipient.Get();
    if (!IsInGameThread() || bReleased || bAvatarLeft || !ASC || !ASC->IsOwnerActorAuthoritative()
        || !Avatar.IsValid() || ASC->GetAvatarActor()!=Avatar.Get() || !ASC->GetWorld()
        || (bHadPresentation && (!Presentation.IsValid() || !Presentation->RepresentsInstance(Instance)))) return false;
    const auto &World = *ASC->GetWorld();
    const auto Clock = FMythicVitalSchedule::ForStatus(*ASC);
    // Every refresh brings its own context, even when the group was already full.
    if (!Clock || !Clock->ReadStatus(*ASC, Handle, Out) || Out.Spec.Data->GetContext().Get() != Context.Get()
        || !Eligible(Out, Definition.Get(), World)) return false;
    UMythicStatusRegistry::RefreshSource(*Out.Spec.Data, World);
    return true;
}

FMythicStatusGroupRemoval FMythicStatusGroupReservation::Consume() {
    FMythicStatusGroupRemoval Result;
    FMythicTimedStatus Active;
    if (!ReadCurrent(Active)) { Release(); return Result; }
    auto* ASC=Recipient.Get();
    Result.Definition=const_cast<UMythicStatusEffectDefinition*>(Definition.Get());
    const auto &Spec = *Active.Spec.Data;
    Result.StackCount = Spec.GetStackCount();
    Result.RemainingSeconds = SecondsLeft(Active, *ASC->GetWorld());
    Result.DamagePerTick = Spec.GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_DAMAGE, false, 0.f);
    Result.ControlMagnitude = Spec.GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_CONTROL_MAGNITUDE, false, 0.f);
    Result.RemovedContext=Context;
    // Removal callbacks can immediately try to consume this reservation again.
    Release();
    const auto Clock = FMythicVitalSchedule::ForStatus(*ASC);
    if (!Clock || !Clock->RemoveStatus(*ASC, Handle)) return {};
    Result.bRemoved=true; Result.ReceiptId=FGuid::NewGuid();
    return Result;
}

void FMythicStatusGroupReservation::Release() {
    if (bReleased) return;
    bReleased=true;
    if (auto* Adapter=Presentation.Get()) Adapter->OnPresentationDeactivated.Remove(IncarnationEnded);
}

FMythicStatusGroupReservation::~FMythicStatusGroupReservation() { Release(); }
