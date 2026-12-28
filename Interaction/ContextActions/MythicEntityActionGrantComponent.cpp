#include "Interaction/ContextActions/MythicEntityActionGrantComponent.h"

#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/GameStateBase.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Net/UnrealNetwork.h"
#include "TimerManager.h"
#include "Replication/MythicNpcReplication.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"

DEFINE_LOG_CATEGORY_STATIC(LogMythicContextActions, Log, All);

void FMythicReplicatedContextActionGrantArray::PreReplicatedRemove(
    const TArrayView<int32> &RemovedIndices, const int32 FinalSize) {
    (void)RemovedIndices;
    (void)FinalSize;
    if (Owner.IsValid()) {
        Owner->QueueReplicatedRevision();
    }
}

void FMythicReplicatedContextActionGrantArray::PostReplicatedAdd(
    const TArrayView<int32> &AddedIndices, const int32 FinalSize) {
    (void)AddedIndices;
    (void)FinalSize;
    if (Owner.IsValid()) {
        Owner->QueueReplicatedRevision();
    }
}

void FMythicReplicatedContextActionGrantArray::PostReplicatedChange(
    const TArrayView<int32> &ChangedIndices, const int32 FinalSize) {
    (void)ChangedIndices;
    (void)FinalSize;
    if (Owner.IsValid()) {
        Owner->QueueReplicatedRevision();
    }
}

UMythicEntityActionGrantComponent::UMythicEntityActionGrantComponent() {
    SetIsReplicatedByDefault(true);
    PrimaryComponentTick.bCanEverTick = false;
    ReplicatedGrants.SetOwner(this);
}

void UMythicEntityActionGrantComponent::BeginPlay() {
    Super::BeginPlay();
    ReplicatedGrants.SetOwner(this);
    if (IsAuthority()) {
        EnsurePresentationRegistryBinding();
        ScheduleAuthorityExpiryTimer();
    }
}

void UMythicEntityActionGrantComponent::EndPlay(const EEndPlayReason::Type EndPlayReason) {
    if (UWorld *World = GetWorld()) {
        World->GetTimerManager().ClearTimer(ExpiryTimerHandle);
    }
    RemovePresentationRegistryBinding();
    AuthorityGrantLedger.Reset();
    ReplicatedGrants.SetOwner(nullptr);
    Super::EndPlay(EndPlayReason);
}

void UMythicEntityActionGrantComponent::GetLifetimeReplicatedProps(
    TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(UMythicEntityActionGrantComponent, ReplicatedGrants, COND_OwnerOnly);
}

TArray<FMythicReplicatedContextActionGrant>
UMythicEntityActionGrantComponent::GetActionGrantsForSubject(
    const FMythicEntityPresentationInstance Subject) const {
    TArray<FMythicReplicatedContextActionGrant> Result;
    GatherCurrentActionGrantsForSubject(Subject, Result);
    return Result;
}

void UMythicEntityActionGrantComponent::GatherCurrentSubjects(
    TSet<FMythicEntityPresentationInstance> &OutSubjects) const {
    OutSubjects.Reset();
    const double Now = GetSynchronizedServerTimeSeconds();
    for (const auto &Grant : ReplicatedGrants.Items) {
        if (Grant.Subject.IsValid() && !Grant.IsExpired(Now)) {
            OutSubjects.Add(Grant.Subject);
        }
    }
}

void UMythicEntityActionGrantComponent::GatherCurrentActionGrantsForSubject(
    const FMythicEntityPresentationInstance &Subject,
    TArray<FMythicReplicatedContextActionGrant> &OutGrants) const {
    OutGrants.Reset();
    if (!Subject.IsValid()) {
        return;
    }

    const double Now = GetSynchronizedServerTimeSeconds();
    for (const FMythicReplicatedContextActionGrant &Grant : ReplicatedGrants.Items) {
        if (Grant.Subject == Subject && !Grant.IsExpired(Now)) {
            OutGrants.Add(Grant);
        }
    }
}

bool UMythicEntityActionGrantComponent::FindActionGrant(
    const FMythicEntityPresentationInstance Subject, const FGameplayTag ActionTag,
    FMythicReplicatedContextActionGrant &OutGrant) const {
    OutGrant = FMythicReplicatedContextActionGrant();
    if (!Subject.IsValid() || !IsSafeActionTag(ActionTag)) {
        return false;
    }

    const FMythicReplicatedContextActionGrant *Found =
        ReplicatedGrants.Items.FindByPredicate(
            [&Subject, &ActionTag](const FMythicReplicatedContextActionGrant &Grant) {
                return Grant.Matches(Subject, ActionTag);
            });
    if (!Found || Found->IsExpired(GetSynchronizedServerTimeSeconds())) {
        return false;
    }

    OutGrant = *Found;
    return true;
}

bool UMythicEntityActionGrantComponent::AuthorityReplaceActionOffers(
    const FMythicEntityPresentationInstance Subject, TConstArrayView<FMythicWorldActionOffer> Offers,
    const int32 MaximumOffers, const double ExpiryServerTimeSeconds) {
    if (!IsAuthority() || !Subject.IsValid()) return false;
    if (!FMath::IsFinite(ExpiryServerTimeSeconds) || ExpiryServerTimeSeconds < 0.0 || !ResolveSubject(*GetWorld(), Subject).IsValid()) {
        AuthorityRevokeSubjectGrants(Subject);
        return false;
    }
    EnsurePresentationRegistryBinding();

    const double Now = GetSynchronizedServerTimeSeconds();
    const bool bLeaseAlreadyExpired = ExpiryServerTimeSeconds > 0.0 && ExpiryServerTimeSeconds <= Now;
    TArray<const FMythicWorldActionOffer *, TInlineAllocator<MaximumReplicatedGrantsPerSubject>> Desired;
    TSet<FGameplayTag> Seen, Ambiguous;
    for (const auto &Offer : Offers) {
        if (!Offer.Definition || !IsSafeActionTag(Offer.Definition->ActionTag)) continue;
        bool bRepeated = false;
        Seen.Add(Offer.Definition->ActionTag, &bRepeated);
        if (bRepeated) Ambiguous.Add(Offer.Definition->ActionTag);
        if (Offer.Definition->IsUsable() && (Offer.IsAvailable() || Offer.Definition->bExplainWhenUnavailable)) Desired.Add(&Offer);
    }
    for (const auto &Tag : Ambiguous) {
        UE_LOG(LogMythicContextActions, Warning, TEXT("Two offers for one subject share the action %s, so neither is shown."), *Tag.ToString());
    }
    Desired.RemoveAll([&Ambiguous](const FMythicWorldActionOffer *Offer) { return Ambiguous.Contains(Offer->Definition->ActionTag); });
    Desired.Sort([](const FMythicWorldActionOffer &Left, const FMythicWorldActionOffer &Right) {
        const auto &A = *Left.Definition, &B = *Right.Definition;
        return A.PresentationPriority != B.PresentationPriority ? A.PresentationPriority > B.PresentationPriority
            : A.ActionTag.GetTagName().LexicalLess(B.ActionTag.GetTagName());
    });
    const int32 Limit = bLeaseAlreadyExpired ? 0 : FMath::Clamp(MaximumOffers, 0, MaximumReplicatedGrantsPerSubject);
    if (Desired.Num() > Limit) Desired.SetNum(Limit, EAllowShrinking::No);

    bool bChanged = RemoveGrantsByPredicate([&](const FMythicReplicatedContextActionGrant &Grant) {
        return Grant.Subject == Subject && !Desired.ContainsByPredicate([&Grant](const FMythicWorldActionOffer *Offer) {
            return Offer->Definition->ActionTag == Grant.ActionTag;
        });
    }) > 0;
    TSet<FAuthorityGrantLedgerKey> InstalledKeys;
    for (const auto *Offer : Desired) {
        auto &Definition = *Offer->Definition;
        FMythicReplicatedContextActionGrant Grant;
        Grant.Subject = Subject;
        Grant.ActionTag = Definition.ActionTag;
        Grant.State = Offer->IsAvailable() ? EMythicContextActionGrantState::Available : EMythicContextActionGrantState::UnavailableWithReason;
        Grant.UnavailableReasonTag = Offer->IsAvailable() ? FGameplayTag() : SanitizeReasonTag(Offer->Refusal);
        Grant.ExpiryServerTimeSeconds = ExpiryServerTimeSeconds;
        const auto Signature = FMythicAuthorityContextActionDefinitionSignature::Capture(Definition);

        const auto *Existing = ReplicatedGrants.Items.FindByPredicate([&Grant](const FMythicReplicatedContextActionGrant &Row) {
            return Row.Matches(Grant.Subject, Grant.ActionTag);
        });
        if (Existing && Existing->OfferRevision != 0 && Existing->State == Grant.State
            && Existing->UnavailableReasonTag == Grant.UnavailableReasonTag && !Existing->IsExpired(Now)) {
            const auto *Ledger = AuthorityGrantLedger.Find({Subject, Grant.ActionTag, Existing->OfferRevision});
            if (Ledger && Ledger->Definition == &Definition && Ledger->DefinitionSignature == Signature
                && Ledger->SourceRevision == Offer->Revision && Ledger->ExpiryServerTimeSeconds == Existing->ExpiryServerTimeSeconds) {
                Grant.OfferRevision = Existing->OfferRevision;
            }
        }
        if (Grant.OfferRevision == 0) Grant.OfferRevision = AllocateAuthorityGrantNonce();
        if (Grant.OfferRevision == 0) {
            UE_LOG(LogMythicContextActions, Error, TEXT("No lease number is left for the action %s, so it is not offered."),
                   *Grant.ActionTag.ToString());
            continue;
        }

        bChanged |= SetGrantInternal(Grant);
        const bool bInstalled = ReplicatedGrants.Items.ContainsByPredicate([&Grant](const FMythicReplicatedContextActionGrant &Row) {
            return Row.Matches(Grant.Subject, Grant.ActionTag) && Row.OfferRevision == Grant.OfferRevision;
        });
        if (!bInstalled) continue;
        const FAuthorityGrantLedgerKey Key{Subject, Grant.ActionTag, Grant.OfferRevision};
        AuthorityGrantLedger.Add(Key, {&Definition, Signature, Offer->Revision, ExpiryServerTimeSeconds});
        InstalledKeys.Add(Key);
    }

    bChanged |= RemoveGrantsByPredicate([&](const FMythicReplicatedContextActionGrant &Grant) {
        return Grant.Subject == Subject && !InstalledKeys.Contains({Subject, Grant.ActionTag, Grant.OfferRevision});
    }) > 0;
    RemoveAuthorityLedgerEntriesByPredicate([&](const FAuthorityGrantLedgerKey &Key, const FAuthorityGrantLedgerEntry &) {
        return Key.Subject == Subject && !InstalledKeys.Contains(Key);
    });
    if (bChanged) {
        PublishRevision();
        ScheduleAuthorityExpiryTimer();
    }
    return bChanged;
}

bool UMythicEntityActionGrantComponent::AuthorityResolveActionGrantBinding(
    const FMythicEntityPresentationInstance Subject, const FGameplayTag ActionTag, const uint32 GrantNonce,
    UMythicContextActionDefinition *&OutDefinition, uint32 &OutSourceRevision) {
    return ResolveAuthorityGrantBindingInternal(Subject, ActionTag, GrantNonce, false, OutDefinition, OutSourceRevision);
}

bool UMythicEntityActionGrantComponent::AuthorityConsumeActionGrantBinding(
    const FMythicEntityPresentationInstance Subject, const FGameplayTag ActionTag, const uint32 GrantNonce,
    UMythicContextActionDefinition *&OutDefinition, uint32 &OutSourceRevision) {
    return ResolveAuthorityGrantBindingInternal(Subject, ActionTag, GrantNonce, true, OutDefinition, OutSourceRevision);
}

bool UMythicEntityActionGrantComponent::AuthorityRevokeActionGrant(
    const FMythicEntityPresentationInstance Subject, const FGameplayTag ActionTag) {
    if (!IsAuthority() || !Subject.IsValid() || !IsSafeActionTag(ActionTag)) {
        return false;
    }
    const int32 Removed = RemoveGrantsByPredicate(
        [&Subject, &ActionTag](
            const FMythicReplicatedContextActionGrant &Grant) {
            return Grant.Matches(Subject, ActionTag);
        });
    RemoveAuthorityLedgerEntriesByPredicate(
        [&Subject, &ActionTag](const FAuthorityGrantLedgerKey &Key,
                               const FAuthorityGrantLedgerEntry &) {
            return Key.Subject == Subject && Key.ActionTag == ActionTag;
        });
    if (Removed == 0) {
        return false;
    }
    PublishRevision();
    ScheduleAuthorityExpiryTimer();
    return true;
}

int32 UMythicEntityActionGrantComponent::AuthorityRevokeSubjectGrants(
    const FMythicEntityPresentationInstance Subject) {
    if (!IsAuthority() || !Subject.IsValid()) {
        return 0;
    }
    const int32 Removed = RemoveGrantsByPredicate(
        [&Subject](const FMythicReplicatedContextActionGrant &Grant) {
            return Grant.Subject == Subject;
        });
    RemoveAuthorityLedgerEntriesByPredicate(
        [&Subject](const FAuthorityGrantLedgerKey &Key,
                   const FAuthorityGrantLedgerEntry &) {
            return Key.Subject == Subject;
        });
    if (Removed > 0) {
        PublishRevision();
        ScheduleAuthorityExpiryTimer();
    }
    return Removed;
}

int32 UMythicEntityActionGrantComponent::AuthorityRevokeAllActionGrants() {
    if (!IsAuthority()) {
        return 0;
    }
    const int32 Removed = ReplicatedGrants.Items.Num();
    const bool bHadLedgerEntries = !AuthorityGrantLedger.IsEmpty();
    ReplicatedGrants.Items.Reset();
    AuthorityGrantLedger.Reset();
    if (Removed > 0) {
        ReplicatedGrants.MarkArrayDirty();
    }
    if (Removed > 0 || bHadLedgerEntries) {
        PublishRevision();
    }
    ScheduleAuthorityExpiryTimer();
    return Removed;
}

int32 UMythicEntityActionGrantComponent::AuthorityPruneExpiredActionGrants(
    const double ServerTimeSeconds) {
    if (!IsAuthority() || !FMath::IsFinite(ServerTimeSeconds) || ServerTimeSeconds < 0.0) {
        return 0;
    }
    const int32 Removed = RemoveGrantsByPredicate(
        [ServerTimeSeconds](const FMythicReplicatedContextActionGrant &Grant) {
            return Grant.IsExpired(ServerTimeSeconds);
        });
    RemoveAuthorityLedgerEntriesByPredicate(
        [ServerTimeSeconds](const FAuthorityGrantLedgerKey &,
                            const FAuthorityGrantLedgerEntry &Entry) {
            return Entry.ExpiryServerTimeSeconds > 0.0
                && Entry.ExpiryServerTimeSeconds <= ServerTimeSeconds;
        });
    if (Removed > 0) {
        PublishRevision();
    }
    ScheduleAuthorityExpiryTimer();
    return Removed;
}

bool UMythicEntityActionGrantComponent::IsAuthority() const {
    return GetOwner() && GetOwner()->HasAuthority();
}

double UMythicEntityActionGrantComponent::GetSynchronizedServerTimeSeconds() const {
    const UWorld *World = GetWorld();
    if (!World) {
        return 0.0;
    }
    if (const AGameStateBase *GameState = World->GetGameState()) {
        return static_cast<double>(GameState->GetServerWorldTimeSeconds());
    }
    return IsAuthority() ? static_cast<double>(World->GetTimeSeconds()) : 0.0;
}

bool FMythicAuthorityContextActionDefinitionSignature::operator==(
    const FMythicAuthorityContextActionDefinitionSignature &Other) const {
    return ActionTag == Other.ActionTag
        && PresentationPriority == Other.PresentationPriority
        && HoldDurationSeconds == Other.HoldDurationSeconds
        && MaximumFocusAngleDegrees == Other.MaximumFocusAngleDegrees
        && MaximumRangeCentimeters == Other.MaximumRangeCentimeters
        && PresentationSemantic == Other.PresentationSemantic
        && WorldPresentationPolicy == Other.WorldPresentationPolicy
        && FocusPolicy == Other.FocusPolicy
        && RangePolicy == Other.RangePolicy
        && LineOfSightPolicy == Other.LineOfSightPolicy
        && bExplainWhenUnavailable == Other.bExplainWhenUnavailable;
}

uint32 UMythicEntityActionGrantComponent::AllocateAuthorityGrantNonce() {
    if (!IsAuthority() || NextAuthorityGrantNonce == 0
        || NextAuthorityGrantNonce > static_cast<uint64>(MAX_uint32)) {
        return 0;
    }
    return static_cast<uint32>(NextAuthorityGrantNonce++);
}

FMythicEntityId UMythicEntityActionGrantComponent::ResolveSubject(const UWorld &World, FMythicEntityPresentationInstance Subject) {
    const auto *Registry = World.GetSubsystem<UMythicEntityPresentationRegistry>();
    const auto *Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
    FMythicEntityId Id;
    if (!Registry || !Subject.IsValid() || !Registry->ResolveAuthorityEntity(Subject, Id)) return {};
    const bool bShown = Registry->ResolvePresentationComponent(Subject) || (Views && Views->Resolve(Subject).IsSet());
    return bShown ? Id : FMythicEntityId();
}

FMythicAuthorityContextActionDefinitionSignature
FMythicAuthorityContextActionDefinitionSignature::Capture(
    const UMythicContextActionDefinition &Definition) {
    FMythicAuthorityContextActionDefinitionSignature Signature;
    Signature.ActionTag = Definition.ActionTag;
    Signature.PresentationPriority = Definition.PresentationPriority;
    Signature.HoldDurationSeconds = Definition.HoldDurationSeconds;
    Signature.MaximumFocusAngleDegrees =
        Definition.MaximumFocusAngleDegrees;
    Signature.MaximumRangeCentimeters =
        Definition.MaximumRangeCentimeters;
    Signature.PresentationSemantic = Definition.PresentationSemantic;
    Signature.WorldPresentationPolicy = Definition.WorldPresentationPolicy;
    Signature.FocusPolicy = Definition.FocusPolicy;
    Signature.RangePolicy = Definition.RangePolicy;
    Signature.LineOfSightPolicy = Definition.LineOfSightPolicy;
    Signature.bExplainWhenUnavailable = Definition.bExplainWhenUnavailable;
    return Signature;
}

bool FMythicAuthorityContextActionDefinitionSignature::Matches(
    const UMythicContextActionDefinition &Definition) const {
    return *this == Capture(Definition);
}

bool UMythicEntityActionGrantComponent::ResolveAuthorityGrantBindingInternal(
    const FMythicEntityPresentationInstance &Subject, const FGameplayTag ActionTag, const uint32 GrantNonce, const bool bConsume,
    UMythicContextActionDefinition *&OutDefinition, uint32 &OutSourceRevision) {
    OutDefinition = nullptr;
    OutSourceRevision = 0;
    if (!IsAuthority() || !Subject.IsValid() || !IsSafeActionTag(ActionTag) || GrantNonce == 0) return false;
    const auto *Grant = ReplicatedGrants.Items.FindByPredicate([&](const FMythicReplicatedContextActionGrant &Row) {
        return Row.Matches(Subject, ActionTag);
    });
    if (!Grant || Grant->OfferRevision != GrantNonce || Grant->State != EMythicContextActionGrantState::Available) return false;

    EnsurePresentationRegistryBinding();
    const auto *Ledger = AuthorityGrantLedger.Find({Subject, ActionTag, GrantNonce});
    auto *Definition = Ledger ? Ledger->Definition.Get() : nullptr;
    const bool bCurrent = Definition && !Grant->IsExpired(GetSynchronizedServerTimeSeconds()) && Definition->ActionTag == ActionTag
        && Ledger->DefinitionSignature.Matches(*Definition) && Ledger->ExpiryServerTimeSeconds == Grant->ExpiryServerTimeSeconds
        && ResolveSubject(*GetWorld(), Subject).IsValid();
    if (!bCurrent) {
        AuthorityRevokeActionGrant(Subject, ActionTag);
        return false;
    }
    OutDefinition = Definition;
    OutSourceRevision = Ledger->SourceRevision;
    if (!bConsume) return true;

    RemoveGrantsByPredicate([&](const FMythicReplicatedContextActionGrant &Row) { return Row.Matches(Subject, ActionTag); });
    // Listeners hear about it on the next tick, after the action has run.
    QueueReplicatedRevision();
    ScheduleAuthorityExpiryTimer();
    return true;
}

bool UMythicEntityActionGrantComponent::SetGrantInternal(
    const FMythicReplicatedContextActionGrant &NewGrant) {
    FMythicReplicatedContextActionGrant *Existing =
        ReplicatedGrants.Items.FindByPredicate(
            [&NewGrant](const FMythicReplicatedContextActionGrant &Grant) {
                return Grant.Matches(NewGrant.Subject, NewGrant.ActionTag);
            });
    if (Existing) {
        if (Existing->State == NewGrant.State
            && Existing->UnavailableReasonTag == NewGrant.UnavailableReasonTag
            && Existing->OfferRevision == NewGrant.OfferRevision
            && Existing->ExpiryServerTimeSeconds == NewGrant.ExpiryServerTimeSeconds) {
            return false;
        }
        Existing->State = NewGrant.State;
        Existing->UnavailableReasonTag = NewGrant.UnavailableReasonTag;
        Existing->OfferRevision = NewGrant.OfferRevision;
        Existing->ExpiryServerTimeSeconds = NewGrant.ExpiryServerTimeSeconds;
        ReplicatedGrants.MarkItemDirty(*Existing);
        return true;
    }

    if (ReplicatedGrants.Items.Num() >= MaximumReplicatedGrants) {
        UE_LOG(LogMythicContextActions, Warning,
               TEXT("Rejected context-action grant because the owner-only bound of %d was reached."),
               MaximumReplicatedGrants);
        return false;
    }

    int32 SubjectGrantCount = 0;
    for (const FMythicReplicatedContextActionGrant &Grant : ReplicatedGrants.Items) {
        SubjectGrantCount += Grant.Subject == NewGrant.Subject ? 1 : 0;
    }
    if (SubjectGrantCount >= MaximumReplicatedGrantsPerSubject) {
        UE_LOG(LogMythicContextActions, Warning,
               TEXT("Rejected context-action grant because the per-subject bound of %d was reached."),
               MaximumReplicatedGrantsPerSubject);
        return false;
    }

    FMythicReplicatedContextActionGrant &Added = ReplicatedGrants.Items.Add_GetRef(NewGrant);
    ReplicatedGrants.MarkItemDirty(Added);
    return true;
}

int32 UMythicEntityActionGrantComponent::RemoveGrantsByPredicate(
    TFunctionRef<bool(const FMythicReplicatedContextActionGrant &)> Predicate) {
    for (const FMythicReplicatedContextActionGrant &Grant :
         ReplicatedGrants.Items) {
        if (Predicate(Grant) && Grant.OfferRevision != 0) {
            AuthorityGrantLedger.Remove(FAuthorityGrantLedgerKey{
                Grant.Subject, Grant.ActionTag, Grant.OfferRevision});
        }
    }
    const int32 Before = ReplicatedGrants.Items.Num();
    ReplicatedGrants.Items.RemoveAllSwap(Predicate, EAllowShrinking::No);
    const int32 Removed = Before - ReplicatedGrants.Items.Num();
    if (Removed > 0) {
        ReplicatedGrants.MarkArrayDirty();
    }
    return Removed;
}

int32 UMythicEntityActionGrantComponent::
    RemoveAuthorityLedgerEntriesByPredicate(
        TFunctionRef<bool(const FAuthorityGrantLedgerKey &,
                          const FAuthorityGrantLedgerEntry &)> Predicate) {
    const int32 Before = AuthorityGrantLedger.Num();
    for (auto It = AuthorityGrantLedger.CreateIterator(); It; ++It) {
        if (Predicate(It.Key(), It.Value())) {
            It.RemoveCurrent();
        }
    }
    return Before - AuthorityGrantLedger.Num();
}

void UMythicEntityActionGrantComponent::PublishRevision() {
    ++LocalRevision;
    if (LocalRevision == 0 || LocalRevision > static_cast<uint32>(MAX_int32)) {
        LocalRevision = 1;
    }
    NativeRevisionDelegate.Broadcast(LocalRevision);
    OnActionGrantsChanged.Broadcast(static_cast<int32>(LocalRevision));

    if (IsAuthority()) {
        if (AActor *OwnerActor = GetOwner()) {
            OwnerActor->FlushNetDormancy();
            OwnerActor->ForceNetUpdate();
        }
    }
}

void UMythicEntityActionGrantComponent::QueueReplicatedRevision() {
    if (bReplicatedRevisionQueued) {
        return;
    }
    bReplicatedRevisionQueued = true;
    if (UWorld *World = GetWorld()) {
        World->GetTimerManager().SetTimerForNextTick(
            this, &UMythicEntityActionGrantComponent::PublishQueuedReplicatedRevision);
    }
    else {
        PublishQueuedReplicatedRevision();
    }
}

void UMythicEntityActionGrantComponent::PublishQueuedReplicatedRevision() {
    if (!bReplicatedRevisionQueued) {
        return;
    }
    bReplicatedRevisionQueued = false;
    PublishRevision();
}

void UMythicEntityActionGrantComponent::ScheduleAuthorityExpiryTimer() {
    if (!IsAuthority()) {
        return;
    }
    UWorld *World = GetWorld();
    if (!World) {
        return;
    }
    FTimerManager &TimerManager = World->GetTimerManager();
    TimerManager.ClearTimer(ExpiryTimerHandle);

    const double Now = GetSynchronizedServerTimeSeconds();
    double EarliestExpiry = TNumericLimits<double>::Max();
    for (const FMythicReplicatedContextActionGrant &Grant : ReplicatedGrants.Items) {
        if (Grant.ExpiryServerTimeSeconds > 0.0) {
            EarliestExpiry = FMath::Min(EarliestExpiry, Grant.ExpiryServerTimeSeconds);
        }
    }
    if (EarliestExpiry == TNumericLimits<double>::Max()) {
        return;
    }

    const float DelaySeconds = static_cast<float>(FMath::Clamp(EarliestExpiry - Now, 0.01, 86400.0));
    TimerManager.SetTimer(ExpiryTimerHandle, this,
                          &UMythicEntityActionGrantComponent::HandleAuthorityExpiryTimer,
                          DelaySeconds, false);
}

void UMythicEntityActionGrantComponent::HandleAuthorityExpiryTimer() {
    AuthorityPruneExpiredActionGrants(GetSynchronizedServerTimeSeconds());
}

void UMythicEntityActionGrantComponent::EnsurePresentationRegistryBinding() {
    if (!IsAuthority() || BoundPresentationRegistry.IsValid()) {
        return;
    }
    UWorld *World = GetWorld();
    UMythicEntityPresentationRegistry *Registry = World
        ? World->GetSubsystem<UMythicEntityPresentationRegistry>() : nullptr;
    if (!Registry) {
        return;
    }
    BoundPresentationRegistry = Registry;
    PresentationUnregisteredHandle =
        Registry->OnPresentationUnregistered.AddUObject(
            this,
            &UMythicEntityActionGrantComponent::HandlePresentationUnregistered);
}

void UMythicEntityActionGrantComponent::RemovePresentationRegistryBinding() {
    if (UMythicEntityPresentationRegistry *Registry =
            BoundPresentationRegistry.Get();
        Registry && PresentationUnregisteredHandle.IsValid()) {
        Registry->OnPresentationUnregistered.Remove(
            PresentationUnregisteredHandle);
    }
    PresentationUnregisteredHandle.Reset();
    BoundPresentationRegistry.Reset();
}

void UMythicEntityActionGrantComponent::HandlePresentationUnregistered(
    const FMythicEntityPresentationInstance &Subject,
    UMythicEntityPresentationComponent *Presentation) {
    (void)Presentation;
    if (IsAuthority() && Subject.IsValid()) {
        AuthorityRevokeSubjectGrants(Subject);
    }
}

bool UMythicEntityActionGrantComponent::IsSafeActionTag(const FGameplayTag Tag) {
    return Tag.IsValid() && !Tag.MatchesTagExact(CONTEXT_ACTION_ROOT)
           && Tag.MatchesTag(CONTEXT_ACTION_ROOT)
           && !Tag.MatchesTag(CONTEXT_ACTION_REASON_ROOT);
}

FGameplayTag UMythicEntityActionGrantComponent::SanitizeReasonTag(const FGameplayTag Tag) {
    return Tag.IsValid() && !Tag.MatchesTagExact(CONTEXT_ACTION_REASON_ROOT)
                   && Tag.MatchesTag(CONTEXT_ACTION_REASON_ROOT)
               ? Tag
               : FGameplayTag();
}
