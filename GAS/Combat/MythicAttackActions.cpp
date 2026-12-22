#include "GAS/Combat/MythicAttackActions.h"

#include "Animation/AnimMontage.h"
#include "GAS/Abilities/MythicAnimNotify_SphereOverlap.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "Itemization/Affixes/MythicItemizationDataRegistrySubsystem.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "Itemization/Inventory/Fragments/Actionable/WeaponBlockFragment.h"
#include "GAS/MythicTags_GAS.h"
#include "Mythic.h"
#include "Stats/MythicStatDefinition.h"

namespace MythicMassCombat {
using namespace UE::MassAbilities;

bool FAttackActions::Prepare(const UMythicItemizationDataRegistrySubsystem &Registry, FText &Error) {
    if (PlayRate.IsValid()) return true;
    const auto *Speed = Registry.FindStat(UMythicAttributeSet_Offense::GetAttackSpeedAttribute());
    if (!Speed) return false;
    const FMassAbilityParameter Timing[]{{Speed->StatTag, 1.f}};
    if (!Program.Compile(Timing, {}, Error)) return false;
    PlayRate = Speed->StatTag;
    return true;
}

int32 FAttackActions::BindWeapon(const UAttackFragment &Definition, const UAnimMontage &Montage, int32 Variant) {
    if (!PlayRate.IsValid() || Variant < 0 || Variant >= Montage.GetNumSections()
        || !UAttackFragment::HasCanonicalMontageRateScale(&Montage)) return INDEX_NONE;
    // A tool family can supply a different montage for the same primary attack.
    auto &Sections = Variants.FindOrAdd(FKey{&Definition, &Montage});
    if (Sections.IsEmpty()) Sections.Init(INDEX_NONE, Montage.GetNumSections());
    if (!Sections.IsValidIndex(Variant)) return INDEX_NONE;
    int32 &Action = Sections[Variant];
    if (Action != INDEX_NONE) return Action;

    FText Error;
    TArray<FAttackHitSample> ToolSamples;
    TConstArrayView<FAttackHitSample> Hits;
    const FName Name = Montage.GetSectionName(Variant);
    if (Definition.AttackConfig.AttackMontage == &Montage) {
        const auto *Section = Definition.GetRuntimeSection(Name, &Error);
        if (!Section) return INDEX_NONE;
        Hits = Section->AuthorizedHitSamples;
    } else {
        if (!UAttackFragment::BuildSectionSamples(&Montage, Name, ToolSamples, &Error)) return INDEX_NONE;
        Hits = ToolSamples;
    }
    FMassAbilityActionSpec Spec;
    Definition.AppendActionFacets(Spec.Tags);
    Spec.Block.AddTag(GAS_STATE_GUARDING);
    Spec.Cancel.AddTag(GAS_STATE_GUARDING);
    Spec.PlayRate.Value = PlayRate;
    Spec.Duration.Fixed = Montage.GetSectionLength(Variant);
    Spec.Tasks.Reserve(Hits.Num());
    for (const auto &Hit : Hits) {
        const auto *Notify = Hit.Notify.Get();
        if (!Notify) return INDEX_NONE;
        auto &Task = Spec.Tasks.AddDefaulted_GetRef();
        Task.Delay.Fixed = Hit.OffsetSeconds;
        Task.Event = Notify->SendToEventWithTag;
    }
    Action = Runtime.Define(Spec, Error);
    if (Action == INDEX_NONE) {
        UE_LOG(Myth, Error, TEXT("Cannot compile %s. %s"), *Montage.GetName(), *Error.ToString());
        return INDEX_NONE;
    }
    Samples.SetNum(Action + 1);
    auto &Section = Samples[Action];
    Section.Reserve(Hits.Num());
    for (const auto &Hit : Hits) Section.Add(Hit.Notify);
    return Action;
}

bool FAttackActions::Start(FParticipant Source, FParticipant Target, int32 Action, uint64 Sequence,
        float Rate, FActionHandle &Handle) {
    const auto Grant = Runtime.Give(Source, Action);
    if (!Grant.IsValid()) return false;
    FModifierValue Timing[]{{Rate, Rate}};
    if (Runtime.Request({Source, Target, Grant, Sequence}, {Timing, {}}, {}, Handle) == EActionResult::Accepted) {
        // Payment interrupted the hold. Retire its grant before a second press can reuse it.
        Release(Source, true);
        return true;
    }
    Runtime.Revoke(Grant);
    return false;
}

bool FAttackActions::Hold(FParticipant Owner, FGuid Item, const UWeaponBlockFragment &Definition) {
    if (!PlayRate.IsValid() || !Owner.IsValid() || !Item.IsValid() || Holds.Contains(Owner)) return false;
    const int32 *Action = Defenses.Find(&Definition);
    if (!Action) {
        if (!Definition.HasValidBuffs()) return false;
        FMassAbilityActionSpec Spec;
        Spec.bWaitForRelease = true;
        Spec.Tags.AddTag(GAS_STATE_GUARDING);
        Spec.GrantedTags = Definition.GrantedTags;
        Spec.GrantedTags.AddTag(GAS_STATE_GUARDING);
        FText Error;
        const int32 Binding = Runtime.Define(Spec, Error);
        if (Binding == INDEX_NONE) {
            UE_LOG(Myth, Error, TEXT("Cannot prepare %s. %s"), *Definition.GetName(), *Error.ToString());
            return false;
        }
        Action = &Defenses.Add(&Definition, Binding);
    }

    FActionHandle Handle;
    if (!Start(Owner, {}, *Action, 1, 1.f, Handle)) return false;
    Holds.Add(Owner, FHold{Item, Handle});
    return true;
}

FGuid FAttackActions::HeldItem(FParticipant Owner) const {
    const auto *Hold = Holds.Find(Owner);
    return Hold ? Hold->Item : FGuid{};
}

void FAttackActions::Release(FParticipant Owner, bool bInterrupted) {
    FHold Held;
    if (!Holds.RemoveAndCopyValue(Owner, Held)) return;
    if (!bInterrupted) Runtime.Finish(Owner, Held.Handle, false);
    Runtime.Revoke(Held.Handle.Grant);
}

const UMythicAnimNotify_SphereOverlap *FAttackActions::Sample(int32 Action, int32 Index) const {
    return Samples.IsValidIndex(Action) && Samples[Action].IsValidIndex(Index) ? Samples[Action][Index].Get() : nullptr;
}
}
