#include "GAS/Combat/MythicCombatOutcomes.h"

#include "AbilitySystemComponent.h"
#include "GAS/AttributeSets/Shared/MythicLifeState.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTagComponent.h"
#include "GameFramework/Pawn.h"
#include "HAL/IConsoleManager.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "MassAbilitySet.h"
#include "MassCommonFragments.h"
#include "MassEntitySubsystem.h"
#include "Mythic.h"
#include "Settings/MythicCombatSettings.h"
#include "World/EnvironmentController/MythicEnvironmentSubsystem.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"

namespace {
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
TAutoConsoleVariable<int32> EquipmentPreview(
    TEXT("Mythic.Abilities.Equipment"), 0,
    TEXT("Server equipment preview. 0 uses normal rules. 1 also enables preview rows. 2 logs each decision."),
    ECVF_Cheat);
#endif

int32 PreviewMode() {
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
    return EquipmentPreview.GetValueOnGameThread();
#else
    return 0;
#endif
}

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

TSharedPtr<FMythicCombatOutcomes> FMythicCombatOutcomes::Compile(const UMythicCombatSettings &Settings, FText &Error) {
    using namespace UE::MassAbilities;
    if (Settings.ImpactEquipment.IsEmpty() && Settings.ImpactOutcomes.IsEmpty()) return {};
    auto Rules = MakeShared<FMythicCombatOutcomes>();
    TArray<FAbilitySetSource> Sources;
    Sources.Reserve(Settings.ImpactEquipment.Num() + 1);
    const auto Add = [&](FGuid Id, const TArray<FMassAbilityOutcome> &Outcomes) {
        auto *Set = NewObject<UMassAbilitySet>();
        Set->Outcomes = Outcomes;
        Sources.Add({Id, Set});
        for (const auto &Rule : Outcomes) Rules->bUsesWorld |= !Rule.World.IsEmpty();
    };
    if (!Settings.ImpactOutcomes.IsEmpty()) {
        Rules->Shared = FGuid::NewDeterministicGuid(GET_MEMBER_NAME_STRING_CHECKED(UMythicCombatSettings, ImpactOutcomes));
        Add(Rules->Shared, Settings.ImpactOutcomes);
    }
    for (const auto &Entry : Settings.ImpactEquipment) {
#if !WITH_DEV_AUTOMATION_TESTS || UE_BUILD_SHIPPING
        if (Entry.bPreviewOnly) continue;
#endif
        const auto &Path = Entry.Item.ToSoftObjectPath();
        if (!Path.IsValid() || Rules->Slots.Contains(Path) || Entry.Outcomes.IsEmpty()) {
            Error = NSLOCTEXT("MythicImpact", "Item", "Choose a different item on each row and give it at least one outcome.");
            return {};
        }
        const auto SlotId = FGuid::NewDeterministicGuid(Path.ToString());
        Rules->Slots.Add(Path, SlotId);
        if (Entry.bPreviewOnly) Rules->Preview.Add(SlotId);
        Add(SlotId, Entry.Outcomes);
    }
    if (Sources.IsEmpty()) return {};
    Rules->Loadout = FAbilityLoadout::Compile(*GetDefault<UMassAbilityProfile>(), Sources, Error);
    if (!Rules->Loadout) return {};
    Rules->Grant(Rules->Unarmed, false);
    return Rules;
}

FMythicCombatOutcomes *FMythicCombatOutcomes::Find(const UWorld *World) {
    const auto *Actions = UWorld::GetSubsystem<UMythicActionEventSubsystem>(World);
    return Actions ? Actions->GetCombatOutcomes() : nullptr;
}

const FGuid *FMythicCombatOutcomes::Slot(const UItemDefinition &Item) const {
    return Slots.Find(FSoftObjectPath(&Item));
}

void FMythicCombatOutcomes::Release(FWearer &Wearer) {
    for (const auto &Grant : Wearer.Grants) verify(Loadout->Revoke(Grant, Wearer.Participant, {}, Work));
    Wearer.Grants.Reset();
}

void FMythicCombatOutcomes::Grant(FWearer &Wearer, bool bPreview) {
    if (!Wearer.Participant.IsValid()) {
        if (!++Next.Number) {
            ++Next.Generation;
            ++Next.Number;
        }
        Wearer.Participant = Next;
    }
    Wearer.bPreview = bPreview;
    const auto Give = [&](FGuid SlotId) {
        auto Handle = Loadout->Give(Wearer.Participant, SlotId, {}, Work);
        check(Handle.IsValid());
        Wearer.Grants.Add(Handle);
    };
    if (Shared.IsValid()) Give(Shared);
    for (const auto &SlotId : Wearer.Slots) {
        if (bPreview || !Preview.Contains(SlotId)) Give(SlotId);
    }
}

void FMythicCombatOutcomes::Clear(FMythicWornOutcomes &Binding) {
    auto *Wearer = Wearers.Find(Binding.Subject);
    if (Wearer && Wearer->Participant == Binding.Owner) {
        Release(*Wearer);
        Wearers.Remove(Binding.Subject);
    }
    Binding = {};
}

void FMythicCombatOutcomes::Equip(FMythicWornOutcomes &Binding, const FMythicEntityId &Id,
        const TMap<FGuid, FGuid> &Items, const TSet<FGuid> &Invalid) {
    if (Binding.Subject != Id) Clear(Binding);
    if (!Id.IsValid()) return;
    TArray<FGuid> Worn;
    // Two copies give the same guarantee. Removing one must leave the other active.
    for (const auto &[Item, SlotId] : Items) {
        if (!Invalid.Contains(Item)) Worn.AddUnique(SlotId);
    }
    Worn.Sort();
    if (auto *Old = Wearers.Find(Id)) {
        if (Binding.Owner == Old->Participant && Old->Slots == Worn) return;
        Release(*Old);
        Wearers.Remove(Id);
    }
    Binding = {};
    if (Worn.IsEmpty()) return;
    auto &Wearer = Wearers.Add(Id);
    Wearer.Slots = MoveTemp(Worn);
    Grant(Wearer, PreviewMode() > 0);
    Binding = {Id, Wearer.Participant};
}

UE::MassAbilities::FParticipant FMythicCombatOutcomes::Resolve(const FMythicEntityId &Id, bool bPreview) {
    auto *Wearer = Wearers.Find(Id);
    if (!Wearer) return Unarmed.Participant;
    if (Wearer->bPreview != bPreview) {
        Release(*Wearer);
        Grant(*Wearer, bPreview);
    }
    return Wearer->Grants.IsEmpty() ? Unarmed.Participant : Wearer->Participant;
}

void FMythicCombatOutcomes::Decide(const UWorld &World, FMythicImpactSide From, FMythicImpactSide To,
        const FVector &Start, const FTransform &End, const FHitResult *Trace, const FGameplayTagContainer &Facets,
        FGameplayTag Origin, FGameplayTagContainer &Intents, const FGameplayTagContainer *Fixed) {
    const int32 Mode = PreviewMode();
    const auto Source = Resolve(From.Id, Mode > 0);
    const auto Target = Resolve(To.Id, Mode > 0);
    if (!Shared.IsValid() && Source == Unarmed.Participant && Target == Unarmed.Participant) return;
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_EquippedOutcomes);
    Event.Reset();
    Event.Source.AppendTags(From.Tags);
    Event.Target.AppendTags(To.Tags);
    Event.Action.AppendTags(Facets);
    Event.Action.AddTag(Origin);
    if (bUsesWorld) {
        if (const auto *Environment = World.GetSubsystem<UMythicEnvironmentSubsystem>()) Environment->AppendWorldTags(Event.World);
    }
    if (!Contact.Evaluate(*Loadout, Source, Target, Event, Start, End, Trace, nullptr, &Intents, &Start, Fixed)) return;
    if (Mode > 1) {
        const auto *Facing = Contact.Measurements.Find(GAS_MEASURE_IMPACT_FACING);
        UE_LOG(Myth, Display, TEXT("EquipmentHit source=%s target=%s origin=%s facing=%s decisions=%d"),
            *From.Id.ToDebugString(), *To.Id.ToDebugString(), *Origin.ToString(),
            Facing ? *FString::SanitizeFloat(*Facing) : TEXT("unknown"), Contact.Decisions.Num());
        for (const auto &[Type, Choice] : Contact.Decisions.All()) {
            UE_LOG(Myth, Display, TEXT("EquippedOutcome result=%s rolled=%d enabled=%d rule=%d"),
                *Type.ToString(), Intents.HasTagExact(Type), Choice.Guaranteed(), Choice.Rule + 1);
        }
    }
    Contact.Decisions.Apply(Intents);
}

void FMythicCombatOutcomes::Apply(UAbilitySystemComponent &Attacker, UAbilitySystemComponent &Recipient,
        FMythicGameplayEffectContext &Hit) {
    if (!Recipient.IsOwnerActorAuthoritative()) return;
    auto *Rules = Find(Recipient.GetWorld());
    if (!Rules || (!Rules->Shared.IsValid() && Rules->Wearers.IsEmpty())) return;
    const auto *Sender = Attacker.GetAvatarActor();
    const auto *Victim = Recipient.GetAvatarActor();
    FTransform Start, End;
    if (!Sender || !Victim || !ReadPose(*Sender, Start) || !ReadPose(*Victim, End)) return;
    const FMythicImpactSide From{UMythicCombatRelationshipLibrary::ResolveEntityId(Sender), UMythicTagComponent::Read(&Attacker)};
    const FMythicImpactSide To{UMythicCombatRelationshipLibrary::ResolveEntityId(Victim), UMythicTagComponent::Read(&Recipient)};
    Rules->Decide(*Recipient.GetWorld(), From, To, Start.GetLocation(), End, Hit.GetHitResult(),
        Hit.ActionFacets, Hit.DamageOrigin, Hit.HitIntents, &Hit.IntentOverrides);
}
