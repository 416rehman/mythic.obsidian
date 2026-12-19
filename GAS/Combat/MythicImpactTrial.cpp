#include "GAS/Combat/MythicImpactTrial.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "GAS/AttributeSets/Shared/MythicLifeState.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GameFramework/Pawn.h"
#include "HAL/IConsoleManager.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "MassAbilitySet.h"
#include "MassCommonFragments.h"
#include "MassEntitySubsystem.h"
#include "Mythic.h"
#include "Settings/MythicCombatSettings.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"

namespace {
TAutoConsoleVariable<int32> EquipmentTrial(
    TEXT("Mythic.Abilities.Equipment"), 0,
    TEXT("Server play test. 0 uses normal rolls. 1 enables equipped outcomes. 2 also reports each decision."),
    ECVF_Cheat);

bool ReadPose(const AActor &Body, FTransform &Pose) {
    if (Body.IsA<APawn>()) {
        Pose = Body.GetActorTransform();
        return Pose.IsValid();
    }
    const UWorld *World = Body.GetWorld();
    const auto Entity = FMythicLifeRules::ResolveMassEntity(World, &Body);
    if (!Entity.IsSet()) return false;
    const auto *Mass = World->GetSubsystem<UMassEntitySubsystem>();
    if (!Mass || !Mass->GetEntityManager().IsEntityActive(Entity)) return false;
    const auto *Transform = Mass->GetEntityManager().GetFragmentDataPtr<FTransformFragment>(Entity);
    if (!Transform) return false;
    Pose = Transform->GetTransform();
    return Pose.IsValid();
}
}

TSharedPtr<FMythicImpactTrial> FMythicImpactTrial::Compile(const UMythicCombatSettings &Settings, FText &Error) {
    using namespace UE::MassAbilities;
    if (Settings.ImpactEquipment.IsEmpty()) return {};
    auto Trial = MakeShared<FMythicImpactTrial>();
    TArray<FAbilitySetSource> Sources;
    Sources.Reserve(Settings.ImpactEquipment.Num());
    for (const auto &Entry : Settings.ImpactEquipment) {
        const auto &Path = Entry.Item.ToSoftObjectPath();
        if (!Path.IsValid() || Trial->Slots.Contains(Path) || Entry.Outcomes.IsEmpty()) {
            Error = NSLOCTEXT("MythicImpact", "Item", "Choose a different item on each row and give it at least one outcome.");
            return {};
        }
        for (const auto &Rule : Entry.Outcomes) {
            if (Rule.Owner == EMassOutcomeSide::Launch || !Rule.World.IsEmpty()) {
                Error = NSLOCTEXT("MythicImpact", "Contact", "Choose source or recipient at contact. Leave world conditions empty in this test.");
                return {};
            }
        }
        auto *Set = NewObject<UMassAbilitySet>();
        Set->Outcomes = Entry.Outcomes;
        const FGuid SlotId = FGuid::NewDeterministicGuid(Path.ToString());
        Trial->Slots.Add(Path, SlotId);
        Sources.Add({SlotId, Set});
    }
    Trial->Loadout = FAbilityLoadout::Compile(*GetDefault<UMassAbilityProfile>(), Sources, Error);
    if (!Trial->Loadout) return {};
    return Trial;
}

FMythicImpactTrial *FMythicImpactTrial::Find(const UWorld *World) {
    const auto *Actions = UWorld::GetSubsystem<UMythicActionEventSubsystem>(World);
    return Actions ? Actions->GetImpactTrial() : nullptr;
}

const FGuid *FMythicImpactTrial::Slot(const UItemDefinition &Item) const {
    return Slots.Find(FSoftObjectPath(&Item));
}

UE::MassAbilities::FParticipant FMythicImpactTrial::Identify(FMythicWornOutcomes &Outfit) {
    if (!Outfit.Owner.IsValid()) {
        if (!++Next.Number) {
            ++Next.Generation;
            ++Next.Number;
        }
        Outfit.Owner = Next;
    }
    return Outfit.Owner;
}

void FMythicImpactTrial::Clear(FMythicWornOutcomes &Outfit) {
    for (const auto &Grant : Outfit.Grants) verify(Loadout->Revoke(Grant, Outfit.Owner, {}, Work));
    Outfit.Grants.Reset();
    Outfit.Owner = {};
}

void FMythicImpactTrial::Equip(FMythicWornOutcomes &Outfit, const TMap<FGuid, FGuid> &Items, const TSet<FGuid> &Invalid) {
    Clear(Outfit);
    TArray<FGuid, TInlineAllocator<4>> Worn;
    // Two copies give the same guarantee. Removing one must leave the other active.
    for (const auto &[Item, Rule] : Items) {
        if (!Invalid.Contains(Item)) Worn.AddUnique(Rule);
    }
    for (const auto &SlotId : Worn) {
        auto Grant = Loadout->Give(Identify(Outfit), SlotId, {}, Work);
        check(Grant.IsValid());
        Outfit.Grants.Add(Grant);
    }
}

void FMythicImpactTrial::Apply(UAbilitySystemComponent &Attacker, UAbilitySystemComponent &Recipient,
        FMythicGameplayEffectContext &Hit) {
    const int32 Mode = EquipmentTrial.GetValueOnGameThread();
    if (Mode <= 0 || !Recipient.IsOwnerActorAuthoritative()) return;
    auto *From = Cast<UMythicAbilitySystemComponent>(&Attacker);
    auto *To = Cast<UMythicAbilitySystemComponent>(&Recipient);
    if (!From || !To || (From->WornOutcomes.Grants.IsEmpty() && To->WornOutcomes.Grants.IsEmpty())) return;

    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_EquippedOutcomes);
    auto *Trial = Find(Recipient.GetWorld());
    const auto *Sender = From->GetAvatarActor();
    const auto *Victim = To->GetAvatarActor();
    FTransform Start, End;
    if (!Trial || !Sender || !Victim || !ReadPose(*Sender, Start) || !ReadPose(*Victim, End)) return;
    auto &Event = Trial->Event;
    Event.Reset();
    Event.Source.AppendTags(From->GetOwnedGameplayTags());
    Event.Target.AppendTags(To->GetOwnedGameplayTags());
    Event.Action.AppendTags(Hit.ActionFacets);
    Event.Action.AddTag(Hit.DamageOrigin);

    auto &Impact = Trial->Contact;
    const FVector Position = Start.GetLocation();
    if (!Impact.Evaluate(*Trial->Loadout, Trial->Identify(From->WornOutcomes), Trial->Identify(To->WornOutcomes),
            Event, Position, End, Hit.GetHitResult(), nullptr, &Hit.HitIntents, &Position, &Hit.IntentOverrides)) return;
    if (Mode > 1) {
        const auto *Facing = Impact.Measurements.Find(GAS_MEASURE_IMPACT_FACING);
        UE_LOG(Myth, Display, TEXT("EquipmentHit source=%s target=%s origin=%s facing=%s decisions=%d"),
            *GetNameSafe(Sender), *GetNameSafe(Victim), *Hit.DamageOrigin.ToString(),
            Facing ? *FString::SanitizeFloat(*Facing) : TEXT("unknown"), Impact.Decisions.Num());
    }
    for (const auto &[Type, Choice] : Impact.Decisions.All()) {
        const bool bRolled = Hit.HasIntent(Type);
        Hit.SetCalculatedIntent(Type, Choice.Guaranteed());
        if (Mode > 1) {
            UE_LOG(Myth, Display, TEXT("EquippedOutcome result=%s rolled=%d enabled=%d rule=%d"),
                *Type.ToString(), bRolled, Choice.Guaranteed(), Choice.Rule + 1);
        }
    }
}

#endif
