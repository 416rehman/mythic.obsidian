

#include "AttackFragment.h"
#include "WeaponSecondaryAttackFragment.h"
#include "MythicWeaponActionContract.h"

#include "Animation/AnimMontage.h"
#include "Animation/AnimNotifyQueue.h"
#include "GAS/Abilities/MythicAnimNotify_SphereOverlap.h"
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "GAS/Abilities/MythicNpcStrikeAbility.h"
#endif
#include "GAS/Abilities/MythicWeaponAttackAbility.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "Itemization/Inventory/Fragments/Passive/HarvestToolFragment.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Input/MythicTags_Input.h"

UAttackFragment::UAttackFragment() { InputTag=INPUT_ACTION_ATTACK; }
bool UAttackFragment::IsSecondaryAttack() const { return IsA<UWeaponSecondaryAttackFragment>(); }
FGameplayTag UAttackFragment::GetCanonicalInputTag() const { return IsSecondaryAttack()?INPUT_ACTION_ATTACK_ALT:INPUT_ACTION_ATTACK; }

void UAttackFragment::AppendActionFacets(FGameplayTagContainer &Out) const {
    Out.AppendTags(AttackConfig.ActionFacets);
    if (!AttackConfig.ActionFacets.HasTag(ACTION_REACH)) Out.AddTag(ACTION_REACH_MELEE);
}

const UAttackFragment* UAttackFragment::FindPrimaryOnItem(const UMythicItemInstance* Item) {
    const UAttackFragment* Found=nullptr;
    if (Item) for (const auto& Fragment:Item->GetFragmentsView()) if (const auto* Attack=Cast<UAttackFragment>(Fragment); Attack && !Attack->IsSecondaryAttack()) {
        if (Found) return nullptr; Found=Attack;
    }
    return Found;
}
const UAttackFragment* UAttackFragment::FindPrimaryOnDefinition(const UItemDefinition* Definition) {
    const UAttackFragment* Found=nullptr;
    if (Definition) for (const auto& Fragment:Definition->Fragments) if (const auto* Attack=Cast<UAttackFragment>(Fragment); Attack && !Attack->IsSecondaryAttack()) {
        if (Found) return nullptr; Found=Attack;
    }
    return Found;
}
#if WITH_EDITOR
bool UAttackFragment::IsValidFragment(FText &OutErrorMessage) const {
    if (!InputTag.MatchesTagExact(GetCanonicalInputTag())) {
        OutErrorMessage = FText::FromString(
            "AttackFragment: InputTag must match its canonical primary Attack or secondary AttackAlt role");
        return false;
    }

    if (!this->AttackConfig.TriggerAbility) {
        OutErrorMessage = FText::FromString("AttackFragment: TriggerAbility is not set");
        return false;
    }

    if (AttackConfig.TriggerAbility->HasAnyClassFlags(
            CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists)) {
        OutErrorMessage = FText::FromString(
            "AttackFragment: TriggerAbility must be a concrete, current MythicWeaponAttackAbility class");
        return false;
    }

    const UMythicWeaponAttackAbility *AbilityCDO =
        AttackConfig.TriggerAbility->GetDefaultObject<UMythicWeaponAttackAbility>();
    if (!AbilityCDO
        || !AbilityCDO->IsCanonicalWeaponAttackConfiguration(&OutErrorMessage)) {
        if (OutErrorMessage.IsEmpty()) {
            OutErrorMessage = FText::FromString(
                "AttackFragment: TriggerAbility has no valid canonical weapon-attack CDO");
        }
        return false;
    }

    if (!this->AttackConfig.AttackMontage) {
        OutErrorMessage = FText::FromString("AttackFragment: AttackMontage is not set");
        return false;
    }

    if (!IsAttackMontageContractValid(AttackConfig.AttackMontage,
                                      &OutErrorMessage)) {
        return false;
    }

    return Super::IsValidFragment(OutErrorMessage);
}
#endif

bool UAttackFragment::ShouldBindAbilityToGenericInput(
    const UMythicItemInstance * /*ItemInstance*/) {
    // A harvesting tool may not carry an Attack Fragment, so the equipped weapon is the only item that grants an
    // attack. With nothing to disambiguate, its ability binds the attack input directly.
    return true;
}

bool UAttackFragment::HasCanonicalMontageRateScale(
    const UAnimMontage *AttackMontage) {
    return AttackMontage
        && FMath::IsFinite(AttackMontage->RateScale)
        && AttackMontage->RateScale == 1.0f;
}

float UAttackFragment::GetNominalAttackCycleDuration(const UAnimMontage *AttackMontage) {
    if (!HasCanonicalMontageRateScale(AttackMontage)) {
        return 0.0f;
    }

    const int32 SectionCount = AttackMontage ? AttackMontage->GetNumSections() : 0;
    if (SectionCount <= 0) {
        return 0.0f;
    }

    double TotalDuration = 0.0;
    for (int32 SectionIndex = 0; SectionIndex < SectionCount; ++SectionIndex) {
        const float SectionDuration = AttackMontage->GetSectionLength(SectionIndex);
        if (!FMath::IsFinite(SectionDuration) || SectionDuration <= KINDA_SMALL_NUMBER
            || AttackMontage->GetSectionName(SectionIndex).IsNone()
            || !AttackMontage->GetAnimCompositeSection(SectionIndex).NextSectionName.IsNone()) {
            return 0.0f;
        }
        TotalDuration += SectionDuration;
    }

    const double MeanDuration = TotalDuration / static_cast<double>(SectionCount);
    return FMath::IsFinite(MeanDuration) ? static_cast<float>(MeanDuration) : 0.0f;
}

bool UAttackFragment::IsAttackMontageContractValid(
    const UAnimMontage *AttackMontage, FText *OutError) {
    if (!AttackMontage) {
        if (OutError) {
            *OutError = NSLOCTEXT(
                "AttackFragment", "MissingAttackMontage",
                "AttackFragment: AttackMontage is not set");
        }
        return false;
    }
    if (!HasCanonicalMontageRateScale(AttackMontage)) {
        if (OutError) {
            *OutError = NSLOCTEXT(
                "AttackFragment", "InvalidMontageRateScale",
                "AttackFragment: AttackMontage global Rate Scale must be finite and exactly 1.0; GAS AttackSpeed exclusively owns weapon cadence");
        }
        return false;
    }
    if (GetNominalAttackCycleDuration(AttackMontage) <= KINDA_SMALL_NUMBER) {
        if (OutError) {
            *OutError = FText::FromString(
                "AttackFragment: AttackMontage must contain one or more named, non-empty, standalone sections; each section is one complete attack variant");
        }
        return false;
    }

    for (int32 SectionIndex = 0;
         SectionIndex < AttackMontage->GetNumSections(); ++SectionIndex) {
        TArray<const UMythicAnimNotify_SphereOverlap *> HitSamples;
        FText SectionError;
        if (FindCanonicalHitNotifiesForSection(
                AttackMontage, AttackMontage->GetSectionName(SectionIndex),
                HitSamples, &SectionError)
            && !HitSamples.IsEmpty()) {
            continue;
        }
        if (OutError) {
            *OutError = SectionError.IsEmpty()
                ? FText::Format(
                    NSLOCTEXT(
                        "AttackFragment", "MissingHitSamples",
                        "AttackFragment: montage section '{0}' must contain at least one usable Mythic Sphere Overlap temporal sample sending GAS.Event.Hitbox"),
                    FText::FromName(AttackMontage->GetSectionName(SectionIndex)))
                : SectionError;
        }
        return false;
    }
    return true;
}

bool UAttackFragment::IsCanonicalHitSampleUsable(
    const UMythicAnimNotify_SphereOverlap *HitSample, FText *OutError) {
    auto Reject = [OutError](const FText &Error) {
        if (OutError) {
            *OutError = Error;
        }
        return false;
    };

    if (!HitSample) {
        return Reject(NSLOCTEXT(
            "AttackFragment", "NullHitSample",
            "AttackFragment: a canonical temporal hit sample is null"));
    }
    if (HitSample->GetClass()
        != UMythicAnimNotify_SphereOverlap::StaticClass()) {
        return Reject(NSLOCTEXT(
            "AttackFragment", "SubclassedHitSample",
            "AttackFragment: every temporal hit sample must use the exact sealed native Mythic Sphere Overlap class"));
    }
    if (HitSample->SendToEventWithTag != GAS_EVENT_HITBOX) {
        return Reject(NSLOCTEXT(
            "AttackFragment", "InvalidHitSampleTag",
            "AttackFragment: every Mythic Sphere Overlap temporal sample must send the exact GAS.Event.Hitbox tag"));
    }
    if (!FMath::IsFinite(HitSample->HitboxRadius)
        || HitSample->HitboxRadius <= 0.0f) {
        return Reject(NSLOCTEXT(
            "AttackFragment", "InvalidHitSampleRadius",
            "AttackFragment: every Mythic Sphere Overlap temporal sample requires a finite radius greater than zero"));
    }
    if (HitSample->HitboxLocationOffset.ContainsNaN()) {
        return Reject(NSLOCTEXT(
            "AttackFragment", "InvalidHitSampleOffset",
            "AttackFragment: every Mythic Sphere Overlap temporal sample requires a finite local-space offset"));
    }
    if (HitSample->MaxTargets < 0) {
        return Reject(NSLOCTEXT(
            "AttackFragment", "InvalidHitSampleCap",
            "AttackFragment: every Mythic Sphere Overlap temporal sample requires Max Targets to be zero or greater"));
    }
    return true;
}

namespace {
bool BuildSectionSamples(const UAnimMontage *AttackMontage, FName SectionName,
                         TArray<FAttackHitSample> &Samples, FText *OutError) {
    const int32 SectionIndex = AttackMontage
        ? AttackMontage->GetSectionIndex(SectionName)
        : INDEX_NONE;
    if (!AttackMontage || SectionIndex == INDEX_NONE) {
        if (OutError) {
            *OutError = FText::Format(
                NSLOCTEXT("AttackFragment", "UnknownHitSampleSection",
                          "AttackFragment: montage section '{0}' does not exist"),
                FText::FromName(SectionName));
        }
        return false;
    }

    float SectionStart = 0.0f;
    float SectionEnd = 0.0f;
    AttackMontage->GetSectionStartAndEndTime(SectionIndex, SectionStart,
                                             SectionEnd);
    auto Collect = [&](const FAnimNotifyContext &Context, const FAnimSegment *Segment) {
        TSet<const FAnimNotifyEvent *> Seen;
        for (const FAnimNotifyEventReference &Ref : Context.ActiveNotifies) {
            const FAnimNotifyEvent *Event = Ref.GetNotify();
            const auto *Notify = Event ? Cast<UMythicAnimNotify_SphereOverlap>(Event->Notify.Get()) : nullptr;
            if (!Notify || Seen.Contains(Event)) continue;
            Seen.Add(Event);
            FText Error;
            if (!UAttackFragment::IsCanonicalHitSampleUsable(Notify, &Error)) {
                if (OutError) {
                    *OutError = FText::Format(
                        NSLOCTEXT("AttackFragment", "InvalidSectionHitSample",
                                  "AttackFragment: montage section '{0}' contains an unusable Mythic Sphere Overlap temporal sample: {1}"),
                        FText::FromName(SectionName), Error);
                }
                return false;
            }
            // The engine reports sequence time for a slot notify, even in a reversed or repeated segment.
            const float Trigger = Event->GetTriggerTime();
            float First = Trigger;
            float Period = 0.f;
            if (Segment) {
                const float Rate = Segment->GetValidPlayRate();
                const float Start = Rate < 0.f ? Segment->AnimEndTime : Segment->AnimStartTime;
                First = Segment->StartPos + (Trigger - Start) / Rate;
                Period = (Segment->AnimEndTime - Segment->AnimStartTime) / FMath::Abs(Rate);
            }
            const int32 Count = Samples.Num();
            const int32 Loops = Segment ? Segment->LoopingCount : 1;
            for (int32 Loop = 0; Loop < Loops; ++Loop) {
                const float At = First + Period * Loop;
                if (At > SectionStart && At <= SectionEnd) Samples.Add({Notify, At - SectionStart});
            }
            if (Samples.Num() == Count) {
                if (OutError) *OutError = NSLOCTEXT("AttackFragment", "InvalidHitTime",
                    "AttackFragment: cannot place a hit sample inside its montage section");
                return false;
            }
        }
        return true;
    };

    FAnimNotifyContext MontageEvents;
    AttackMontage->GetAnimNotifiesFromDeltaPositions(SectionStart, SectionEnd, MontageEvents);
    if (!Collect(MontageEvents, nullptr)) return false;
    for (const FSlotAnimationTrack &Slot : AttackMontage->SlotAnimTracks) {
        for (const FAnimSegment &Segment : Slot.AnimTrack.AnimSegments) {
            FAnimNotifyContext Events;
            Segment.GetAnimNotifiesFromTrackPositions(SectionStart, SectionEnd, Events);
            if (!Collect(Events, &Segment)) return false;
        }
    }
    Samples.StableSort([](const FAttackHitSample &A, const FAttackHitSample &B) {
        return A.OffsetSeconds < B.OffsetSeconds;
    });
    return !Samples.IsEmpty();
}
}

bool UAttackFragment::FindCanonicalHitNotifiesForSection(
    const UAnimMontage *AttackMontage, const FName SectionName,
    TArray<const UMythicAnimNotify_SphereOverlap *> &OutNotifies,
    FText *OutError) {
    OutNotifies.Reset();
    TArray<FAttackHitSample> Samples;
    if (!BuildSectionSamples(AttackMontage, SectionName, Samples, OutError)) return false;
    for (const auto &Sample : Samples) OutNotifies.AddUnique(Sample.Notify.Get());
    return true;
}

bool UAttackFragment::ResolveRuntimeAttackContract(FText *OutError) const {
    UAnimMontage *AttackMontage = AttackConfig.AttackMontage;
    const float MontageRateScale = AttackMontage
        ? AttackMontage->RateScale
        : 0.0f;
#if !WITH_EDITOR
    if (RuntimeContractCache.bBuilt
        && RuntimeContractCache.Montage.Get() == AttackMontage
        && RuntimeContractCache.ValidatedMontageRateScale == MontageRateScale) {
        if (OutError && !RuntimeContractCache.bValid) {
            *OutError = RuntimeContractCache.Error;
        }
        return RuntimeContractCache.bValid;
    }
#endif

    RuntimeContractCache = FAttackRuntimeContractCache();
    RuntimeContractCache.bBuilt = true;
    RuntimeContractCache.Montage = AttackMontage;
    RuntimeContractCache.ValidatedMontageRateScale = MontageRateScale;

    const int32 SectionCount = AttackMontage ? AttackMontage->GetNumSections() : 0;
    if (!AttackMontage) {
        RuntimeContractCache.Error = FText::FromString(
            "AttackFragment: AttackMontage is not set");
    }
    else if (!HasCanonicalMontageRateScale(AttackMontage)) {
        RuntimeContractCache.Error = NSLOCTEXT(
            "AttackFragment", "InvalidRuntimeMontageRateScale",
            "AttackFragment: live AttackMontage global Rate Scale must be finite and exactly 1.0; GAS AttackSpeed exclusively owns weapon cadence");
    }
    else if (SectionCount <= 0) {
        RuntimeContractCache.Error = FText::FromString(
            "AttackFragment: AttackMontage must contain at least one attack section");
    }
    else {
        double TotalDuration = 0.0;
        for (int32 SectionIndex = 0; SectionIndex < SectionCount; ++SectionIndex) {
            const FName SectionName = AttackMontage->GetSectionName(SectionIndex);
            const float SectionDuration = AttackMontage->GetSectionLength(SectionIndex);
            const bool bStandalone =
                AttackMontage->GetAnimCompositeSection(SectionIndex).NextSectionName.IsNone();
            if (SectionName.IsNone() || !FMath::IsFinite(SectionDuration)
                || SectionDuration <= KINDA_SMALL_NUMBER || !bStandalone) {
                RuntimeContractCache.Error = FText::Format(
                    NSLOCTEXT("AttackFragment", "InvalidRuntimeSection",
                              "AttackFragment: montage section index {0} must be named, non-empty, and standalone"),
                    FText::AsNumber(SectionIndex));
                break;
            }

            TArray<FAttackHitSample> HitSamples;
            FText SampleError;
            if (!BuildSectionSamples(AttackMontage, SectionName, HitSamples, &SampleError)) {
                RuntimeContractCache.Error = SampleError.IsEmpty()
                    ? FText::Format(
                        NSLOCTEXT("AttackFragment", "MissingRuntimeHitSamples",
                                  "AttackFragment: montage section '{0}' has no usable authorized GAS.Event.Hitbox temporal samples"),
                        FText::FromName(SectionName))
                    : SampleError;
                break;
            }

            FAttackRuntimeSectionDescriptor &Descriptor =
                RuntimeContractCache.Sections.AddDefaulted_GetRef();
            Descriptor.SectionName = SectionName;
            Descriptor.DurationSeconds = SectionDuration;
            Descriptor.AuthorizedHitSamples = MoveTemp(HitSamples);
            RuntimeContractCache.SectionIndexByName.Add(
                SectionName, RuntimeContractCache.Sections.Num() - 1);
            TotalDuration += SectionDuration;
        }

        if (RuntimeContractCache.Error.IsEmpty()
            && RuntimeContractCache.Sections.Num() == SectionCount) {
            const double MeanDuration = TotalDuration / static_cast<double>(SectionCount);
            if (FMath::IsFinite(MeanDuration)
                && MeanDuration > static_cast<double>(KINDA_SMALL_NUMBER)) {
                RuntimeContractCache.NominalCycleDurationSeconds =
                    static_cast<float>(MeanDuration);
                RuntimeContractCache.bValid = true;
            }
            else {
                RuntimeContractCache.Error = FText::FromString(
                    "AttackFragment: montage has no finite positive nominal attack cycle");
            }
        }
    }

    if (OutError && !RuntimeContractCache.bValid) {
        *OutError = RuntimeContractCache.Error;
    }
    return RuntimeContractCache.bValid;
}

float UAttackFragment::GetRuntimeNominalAttackCycleDuration() const {
    return ResolveRuntimeAttackContract()
        ? RuntimeContractCache.NominalCycleDurationSeconds
        : 0.0f;
}

bool UAttackFragment::GetRuntimeAttackSectionNames(
    TArray<FName> &OutSectionNames, FText *OutError) const {
    OutSectionNames.Reset();
    if (!ResolveRuntimeAttackContract(OutError)) {
        return false;
    }
    OutSectionNames.Reserve(RuntimeContractCache.Sections.Num());
    for (const FAttackRuntimeSectionDescriptor &Section :
         RuntimeContractCache.Sections) {
        OutSectionNames.Add(Section.SectionName);
    }
    return !OutSectionNames.IsEmpty();
}

const FAttackRuntimeSectionDescriptor *UAttackFragment::GetRuntimeSection(FName SectionName, FText *OutError) const {
    if (!ResolveRuntimeAttackContract(OutError)) {
        return nullptr;
    }
    const int32 *SectionIndex =
        RuntimeContractCache.SectionIndexByName.Find(SectionName);
    if (!SectionIndex || !RuntimeContractCache.Sections.IsValidIndex(*SectionIndex)) {
        if (OutError) {
            *OutError = FText::Format(
                NSLOCTEXT("AttackFragment", "UnknownRuntimeSection",
                          "AttackFragment: selected montage section '{0}' is not in the compiled attack contract"),
                FText::FromName(SectionName));
        }
        return nullptr;
    }
    return &RuntimeContractCache.Sections[*SectionIndex];
}

bool UAttackFragment::GetRuntimeAuthorizedHitSamples(
    const FName SectionName,
    TArray<const UMythicAnimNotify_SphereOverlap *> &OutSamples,
    FText *OutError) const {
    OutSamples.Reset();
    const auto *Section = GetRuntimeSection(SectionName, OutError);
    if (!Section) return false;
    for (const auto &Sample : Section->AuthorizedHitSamples) {
        if (const auto *Resolved = Sample.Notify.Get()) OutSamples.AddUnique(Resolved);
    }
    if (OutSamples.IsEmpty() && OutError) {
        *OutError = FText::Format(
            NSLOCTEXT("AttackFragment", "ExpiredRuntimeSamples",
                      "AttackFragment: selected montage section '{0}' has no live authorized hit samples"),
            FText::FromName(SectionName));
    }
    return !OutSamples.IsEmpty();
}

void UAttackFragment::OnItemActivated(UMythicItemInstance *ItemInstance) {
    Super::OnItemActivated(ItemInstance);
    if (!MythicWeaponAction::MatchesDefinition(this)) return;
    InputTag=GetCanonicalInputTag();

    FAttackRuntimeServerOnlyData &Runtime = AttackRuntimeServerOnlyData;
    UMythicAbilitySystemComponent *ASC = GetOwningAbilitySystemComponent();

    // A fragment must never leave an ability on a former owner if inventory authority transfers it while active.
    if (Runtime.ASC.Get() != ASC) {
        if (Runtime.ASC && Runtime.AbilityHandle.IsValid()) {
            Runtime.ASC->ClearAbility(Runtime.AbilityHandle);
        }
        Runtime.AbilityHandle = FGameplayAbilitySpecHandle();
    }
    Runtime.ASC = ASC;

    if (!ASC) {
        UE_LOG(Myth, Error, TEXT("UAttackFragment::OnItemActivated: ASC is null! Cannot grant ability."));
        return;
    }

    // The slot-gated NPC strike already consumes the equipped fragment. A second input grant could bypass that slot.
    if (!ShouldGrantAttackAbility(Runtime.AbilityHandle.IsValid())) return;
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
    if (ASC->FindAbilitySpecFromClass(UMythicNpcStrikeAbility::StaticClass())) return;
#endif
    Runtime.AbilityHandle = GrantItemAbility(ASC, ItemInstance, AttackConfig.TriggerAbility, ShouldBindAbilityToGenericInput(ItemInstance));
    if (!Runtime.AbilityHandle.IsValid()) {
        UE_LOG(Myth, Error, TEXT("Failed to grant attack ability %s"), *GetNameSafe(AttackConfig.TriggerAbility));
    }
}

void UAttackFragment::OnItemDeactivated(UMythicItemInstance *ItemInstance) {
    Super::OnItemDeactivated(ItemInstance);

    FAttackRuntimeServerOnlyData &Runtime = AttackRuntimeServerOnlyData;
    UMythicAbilitySystemComponent *ASC = Runtime.ASC.Get();
    if (ASC && Runtime.AbilityHandle.IsValid()) {
        ASC->CancelAbilityHandle(Runtime.AbilityHandle);
        ASC->ClearAbility(Runtime.AbilityHandle);
    }
    else if (!ASC && Runtime.AbilityHandle.IsValid()) {
        UE_LOG(Myth, Warning, TEXT("  -> Attack ability handle was live without a cached ASC; clearing stale bookkeeping"));
    }

    Runtime.AbilityHandle = FGameplayAbilitySpecHandle();
    Runtime.ASC = nullptr;
}


bool UAttackFragment::CanBeStackedWith(const UItemFragment *Other) const {
    auto OtherFragment = Cast<UAttackFragment>(Other);
    if (!OtherFragment || GetClass()!=OtherFragment->GetClass() || IsSecondaryAttack()!=OtherFragment->IsSecondaryAttack()) {
        return false;
    }

    const FAttackConfig &OtherConfig = OtherFragment->AttackConfig;

    return Super::CanBeStackedWith(Other) &&
        AttackConfig.TriggerAbility == OtherConfig.TriggerAbility &&
        AttackConfig.AttackMontage == OtherConfig.AttackMontage &&
        DeathImpactScale == OtherFragment->DeathImpactScale;
}
