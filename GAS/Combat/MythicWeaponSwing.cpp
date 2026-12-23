#include "GAS/Combat/MythicWeaponSwing.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GAS/Abilities/MythicAnimNotify_SphereOverlap.h"
#include "GAS/Abilities/MythicSkillActions.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/MythicStatComponent.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Combat/MythicStrikeTarget.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/MythicEventComponent.h"
#include "GAS/MythicTagComponent.h"
#include "Input/MythicTraversalComponent.h"
#include "Itemization/Inventory/Fragments/Actionable/MythicWeaponActionContract.h"
#include "Itemization/Inventory/Fragments/Actionable/WeaponBlockFragment.h"
#include "Itemization/Inventory/Fragments/Actionable/WeaponSecondaryAttackFragment.h"
#include "Itemization/Inventory/Fragments/Passive/DurabilityFragment.h"
#include "Itemization/Inventory/Fragments/Passive/HarvestToolFragment.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/InventoryProviderInterface.h"
#include "Itemization/MythicTags_Inventory.h"
#include "Player/MythicCharacter_Player.h"
#include "Resources/MythicResourceISM.h"
#include "Settings/MythicCombatSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Harvesting/MythicHarvestWorldSubsystem.h"
#include "World/Harvesting/MythicHarvestableDefinition.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicWeaponSwing)

namespace {
uint32 NextPress(uint32 Last) {
    return Last == MAX_uint32 ? 1u : Last + 1;
}

bool CheckHarvestTarget(const APawn &Pawn, UMythicItemInstance &Item, const UMythicHarvestWorldSubsystem *Harvest,
        FMythicHarvestNodeId Node, uint32 &Generation) {
    const auto *Tool = UHarvestToolFragment::FindOnItem(&Item);
    const auto *Durability = Item.GetFragment<UDurabilityFragment>();
    FHitResult Contact;
    if (!Tool || !Durability || Durability->IsBroken() || !Harvest
        || !Harvest->ResolveFocusedHarvestHit(Pawn, Node, Contact, Generation)
        || !UMythicResourceISM::IsInHarvestFacing(Pawn, Contact.ImpactPoint)) return false;
    const auto *Resource = Cast<UMythicResourceISM>(Contact.GetComponent());
    const auto *Definition = Resource ? Resource->HarvestableDefinition.Get() : nullptr;
    return Definition && Definition->RequiredToolType == Tool->ToolType && Tool->ToolTier >= Definition->MinimumToolTier;
}
}

UMythicAbilitySystemComponent *AMythicCharacter_Player::WeaponInputSystem() const {
    auto *System = Cast<UMythicAbilitySystemComponent>(GetAbilitySystemComponent());
    if (!GetController() || GetController()->GetPawn() != this || !CanStartSwing()
        || LifeComponent->IsDead() || LifeComponent->IsDowned() || !System
        || System->GetAvatarActor() != this || !System->CanAcceptAbilityInput()
        || UMythicTagComponent::Has(System, GAS_DEBUFF_STUNNED) || UMythicTagComponent::Has(System, GAS_DEBUFF_FROZEN)
        || System->IsActivationGroupBlocked(EMythicAbilityActivationGroup::Exclusive_Blocking)) return nullptr;
    return System;
}

void AMythicCharacter_Player::ServerSetWeaponDefense_Implementation(FGuid Item) {
    if (!Item.IsValid()) {
        StopDefense(false);
        return;
    }
    if (Defense.Owner.IsValid()) return;
    auto *System = WeaponInputSystem();
    auto *Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>();
    if (!System || !Clock) return;
    auto *Equipment = IInventoryProviderInterface::FindEquipment(GetController());
    FGuid Equipped;
    const auto *Definition = Cast<UWeaponBlockFragment>(MythicWeaponAction::EquippedSecondary(Equipment, Equipped));
    if (!Definition || Item != Equipped) return;
    const auto Actions = Clock->SkillActions();
    FGameplayTagContainer Granted;
    const auto Defender = Actions->HoldDefense(*this, Item, *Definition, Granted);
    if (!Defender.IsValid()) return;
    Defense.Owner = Defender;
    Defense.Item = Item;
    Defense.Schedule = Actions;
    Defense.Equipment = Equipment;
    Defense.Recipient = System;
    Defense.EquipmentChanged = Equipment->OnEquipmentChanged.AddUObject(this, &ThisClass::OnDefenseEquipmentChanged);
    if (TraversalComponent) TraversalComponent->CancelDash();
    System->CancelActivationGroupAbilities(EMythicAbilityActivationGroup::Exclusive_Replaceable, nullptr, false);
    // Each tag can trigger an unequip. Remove only counts that have reached the player.
    for (const auto &Tag : Granted) {
        if (Defense.Owner != Defender || Defense.Item != Item) break;
        Defense.Granted.AddTag(Tag);
        UMythicTagComponent::Add(*System, FGameplayTagContainer(Tag));
    }
}

void AMythicCharacter_Player::OnDefenseEquipmentChanged() {
    FGuid Item;
    const auto *Equipment = IInventoryProviderInterface::FindEquipment(GetController());
    if (Equipment != Defense.Equipment.Get() || !Cast<UWeaponBlockFragment>(MythicWeaponAction::EquippedSecondary(Equipment, Item))
        || Defense.Item != Item) StopDefense(true);
}

void AMythicCharacter_Player::StopDefense(bool bInterrupted) {
    if (!Defense.Owner.IsValid()) return;
    auto Previous = MoveTemp(Defense);
    Defense = {};
    if (auto *Equipment = Previous.Equipment.Get()) Equipment->OnEquipmentChanged.Remove(Previous.EquipmentChanged);
    if (auto Actions = Previous.Schedule.Pin()) Actions->StopDefense(Previous.Owner, bInterrupted);
    if (auto *System = Previous.Recipient.Get()) {
        UMythicTagComponent::Remove(*System, Previous.Granted);
    }
}

bool AMythicCharacter_Player::CanStartSwing() const {
    return !IsSwinging() && GetWorld()->GetTimeSeconds() >= Swing.ReadyAt;
}

bool AMythicCharacter_Player::TryWeaponSwing(FGuid Item, bool bHeavy, FGuid Node) {
    if ((!HasAuthority() && !IsLocallyControlled()) || !Swing.Start(*this, Item, bHeavy, Node)) return false;
    if (!HasAuthority()) ServerStartSwing(Swing.LastPress, Item, bHeavy, Node);
    return true;
}

void AMythicCharacter_Player::ServerStartSwing_Implementation(uint32 Press, FGuid Item, bool bHeavy, FGuid Node) {
    if (Press != NextPress(Swing.LastPress) || !Item.IsValid()) {
        ClientRejectSwing(Press, Swing.LastPress, Swing.ReadyAt);
        return;
    }
    // A reliable press can arrive before the server has delivered the previous recovery.
    if (Swing.IsActive()) {
        if (!Swing.Queued.Item.IsValid()) Swing.Queued = {Item, Node, bHeavy};
        return;
    }
    if (!Swing.Start(*this, Item, bHeavy, Node)) ClientRejectSwing(Press, Swing.LastPress, Swing.ReadyAt);
}

void AMythicCharacter_Player::ClientRejectSwing_Implementation(uint32 Press, uint32 LastPress, double ReadyAt) {
    if (Press != Swing.LastPress) return;
    InterruptSwing();
    Swing.LastPress = LastPress;
    const auto &World = *GetWorld();
    Swing.ReadyAt = FMath::Max(Swing.ReadyAt, World.GetTimeSeconds() + ReadyAt - UMythicClockSubsystem::ServerSeconds(World));
}

void AMythicCharacter_Player::OnSwingEquipmentChanged() {
    if (!Swing.HasSource(*this)) InterruptSwing();
}

bool FMythicWeaponSwing::HasSource(const AMythicCharacter_Player &Player) const {
    const auto *Source = Attack.Get();
    const auto *Item = Source ? Source->GetOwningItemInstance() : nullptr;
    const auto *Controller = Player.GetController();
    return IsValid(Item) && Controller && Controller->GetPawn() == &Player && Item->CanApplyWornEffects()
        && Inventory.Get() == Item->GetInventoryComponent() && Inventory.Get() == IInventoryProviderInterface::FindEquipment(Controller);
}

bool FMythicWeaponSwing::Start(AMythicCharacter_Player &Player, FGuid Item, bool bHeavy, FGuid Target) {
    auto *System = Player.WeaponInputSystem();
    if (!Item.IsValid() || !System) return false;
    auto *Equipment = IInventoryProviderInterface::FindEquipment(Player.GetController());
    const UAttackFragment *Definition = nullptr;
    const auto *Source = MythicWeaponAction::EquippedAttack(Equipment, bHeavy, Target.IsValid() ? Item : FGuid{}, &Definition);
    if (!Source || Source->GetOwningItemInstance()->GetItemInstanceGuid() != Item) return false;

    auto &World = *Player.GetWorld();
    auto *Clock = World.GetSubsystem<UMythicClockSubsystem>();
    if (!Clock) return false;
    auto *Resources = Player.HasAuthority() ? World.GetSubsystem<UMythicHarvestWorldSubsystem>() : nullptr;
    Node = FMythicHarvestNodeId(Target);
    if (Node.IsValid() && Player.HasAuthority()
        && !CheckHarvestTarget(Player, *Source->GetOwningItemInstance(), Resources, Node, Generation)) return false;

    const auto Actions = Clock->SkillActions();
    FMythicSwingPlayback Playback;
    Playback.Montage = Actions->SwingMontage(*Source);
    if (!Playback.Montage || Playback.Montage->GetNumSections() <= 0) return false;
    Playback.Press = NextPress(LastPress);
    FRandomStream Stream(HashCombineFast(GetTypeHash(Item), Playback.Press));
    Playback.Section = Stream.RandHelper(Playback.Montage->GetNumSections());
    Playback.Started = UMythicClockSubsystem::ServerSeconds(World);
    Playback.Rate = GetDefault<UMythicCombatSettings>()->AttackPlayRate(
        UMythicStatComponent::Read(System, UMythicAttributeSet_Offense::GetAttackSpeedAttribute()));
    if (const auto *Heavy = Cast<UWeaponSecondaryAttackFragment>(Definition)) Playback.Rate *= Heavy->AttackRateMultiplier;
    if (!Actions->StartSwing(Player, *Definition, Playback)) return false;

    LastPress = Playback.Press;
    Attack = Source;
    Schedule = Actions;
    Inventory = Equipment;
    EquipmentChanged = Equipment->OnEquipmentChanged.AddUObject(&Player, &AMythicCharacter_Player::OnSwingEquipmentChanged);
    NextSample = 0;
    bWearPaid = false;
    Contacts.Reset();
    const float Duration = Playback.Montage->GetSectionLength(Playback.Section);
    ReadyAt = World.GetTimeSeconds() + Duration / Playback.Rate;
    if (Resources) Resources->BeginAttackCycle(Harvest, Handle, *Source, Duration, Playback.Rate);
    if (Player.HasAuthority()) {
        Player.SwingPlayback = Playback;
        Player.ForceNetUpdate();
    }

    const auto Started = Handle;
    Player.StopDefense(true);
    if (Player.TraversalComponent) Player.TraversalComponent->CancelDash();
    System->CancelActivationGroupAbilities(EMythicAbilityActivationGroup::Exclusive_Replaceable, nullptr, false);
    if (Handle == Started) Play(Player, Playback);
    return true;
}

void FMythicWeaponSwing::Finish(AMythicCharacter_Player &Player, bool bInterrupted) {
    if (!IsActive()) return;
    if (auto *Equipment = Inventory.Get()) Equipment->OnEquipmentChanged.Remove(EquipmentChanged);
    if (auto Actions = Schedule.Pin()) Actions->StopSwing(Handle);
    Handle = {};
    Harvest.Action = {};
    Attack.Reset();
    Inventory.Reset();
    Schedule.Reset();
    if (Player.HasAuthority()) {
        Player.SwingPlayback.Montage = nullptr;
        Player.ForceNetUpdate();
    }
    const FQueuedPress Next = Queued;
    Queued = {};
    if (bInterrupted) StopMontage(Player);
    else {
        Playing.Reset();
        MontageInstance = INDEX_NONE;
    }
    if (Next.Item.IsValid() && (bInterrupted || !Start(Player, Next.Item, Next.bHeavy, Next.Node)))
        Player.ClientRejectSwing(NextPress(LastPress), LastPress, ReadyAt);
}

void AMythicCharacter_Player::OnRep_SwingPlayback() {
    if (IsLocallyControlled()) {
        // A late finish for the previous swing cannot stop a newer prediction.
        if (Swing.LastPress != SwingPlayback.Press || !Swing.IsActive()) return;
        if (!SwingPlayback.Montage) {
            InterruptSwing();
            return;
        }
    } else {
        Swing.LastPress = SwingPlayback.Press;
    }
    Swing.Play(*this, SwingPlayback);
}

void FMythicWeaponSwing::StopMontage(AMythicCharacter_Player &Player) {
    auto *Montage = Playing.Get();
    auto *Animation = Player.GetMesh() ? Player.GetMesh()->GetAnimInstance() : nullptr;
    const auto *Active = Montage && Animation ? Animation->GetActiveInstanceForMontage(Montage) : nullptr;
    const bool bOurs = Active && Active->GetInstanceID() == MontageInstance;
    Playing.Reset();
    MontageInstance = INDEX_NONE;
    if (bOurs) Animation->Montage_Stop(Montage->BlendOut.GetBlendTime() * Active->DefaultBlendTimeMultiplier, Montage);
}

void FMythicWeaponSwing::Play(AMythicCharacter_Player &Player, const FMythicSwingPlayback &Playback) {
    if (Player.GetNetMode() == NM_DedicatedServer) return;
    auto *Animation = Player.GetMesh() ? Player.GetMesh()->GetAnimInstance() : nullptr;
    auto *Montage = Playback.Montage.Get();
    if (!Montage || !Animation || !(Playback.Rate > 0.f) || Playback.Section < 0 || Playback.Section >= Montage->GetNumSections()) {
        StopMontage(Player);
        return;
    }
    // Unreal measures fades in wall time. At high attack speeds they can hide the entire strike.
    const float TimeScale = 1.f / Playback.Rate;
    if (Player.IsLocallyControlled() && Playing.Get() == Montage) {
        auto *Active = Animation->GetActiveInstanceForMontage(Montage);
        if (!Active || Active->GetInstanceID() != MontageInstance) return;
        if (Animation->Montage_GetCurrentSection(Montage) == Montage->GetSectionName(Playback.Section)) {
            Active->DefaultBlendTimeMultiplier = TimeScale;
            Animation->Montage_SetPlayRate(Montage, Playback.Rate);
            return;
        }
    }

    StopMontage(Player);
    float Start, End;
    Montage->GetSectionStartAndEndTime(Playback.Section, Start, End);
    const double Elapsed = FMath::Max(0.0, UMythicClockSubsystem::ServerSeconds(*Player.GetWorld()) - Playback.Started);
    const float Position = Start + float(Elapsed * Playback.Rate);
    if (Position >= End) return;
    FAlphaBlendArgs BlendIn = Montage->GetBlendInArgs();
    BlendIn.BlendTime = FMath::Max(0.f, BlendIn.BlendTime - (Position - Start)) * TimeScale;
    if (Animation->Montage_PlayWithBlendIn(Montage, BlendIn, Playback.Rate,
            EMontagePlayReturnType::MontageLength, Position, false) <= 0.f) return;
    if (auto *Instance = Animation->GetActiveInstanceForMontage(Montage)) {
        Instance->DefaultBlendTimeMultiplier = TimeScale;
        Playing = Montage;
        MontageInstance = Instance->GetInstanceID();
    }
}

bool FMythicWeaponSwing::Contact(AMythicCharacter_Player &Player, const UMythicAnimNotify_SphereOverlap &Sample,
        const UMythicAnimNotify_SphereOverlap *Previous) {
    const auto *Source = Attack.Get();
    auto *System = Player.GetAbilitySystemComponent();
    if (!Source || !System || System->GetAvatarActor() != &Player) return false;
    const auto Current = Handle;
    const FMythicHarmScope Harm(*Source, &Player);
    auto *Resources = Player.GetWorld()->GetSubsystem<UMythicHarvestWorldSubsystem>();
    TArray<FHitResult> Hits;
    TArray<FMythicMassContact> MassHits;
    if (Node.IsValid()) {
        FHitResult Hit;
        uint32 LiveGeneration = 0;
        if (!Resources || !Resources->ResolveFocusedHarvestHit(Player, Node, Hit, LiveGeneration)
            || LiveGeneration != Generation) return false;
        Hits.Add(Hit);
        Contacts.TakeNew(Hits, Sample.MaxTargets);
    } else {
        Contacts.Collect(Player, *Source, Sample, Previous, Hits, MassHits);
    }

    TArray<TPair<AActor *, FMythicHarvestResult>, TInlineAllocator<4>> Accepted;
    Hits.RemoveAll([&](const FHitResult &Hit) {
        auto *Resource = Cast<UMythicResourceISM>(Hit.GetComponent());
        if (!Resource) return false;
        FMythicHarvestNodeId Resolved;
        FMythicHarvestRequest Request;
        if (!Resources || Current != Handle || Hit.Item == INDEX_NONE
            || !Resources->ResolveHarvestTarget(*Resource, Hit.Item, Request.RuntimeInstanceId, Resolved, Request.ExpectedGeneration)
            || (Node.IsValid() && (Node != Resolved || Generation != Request.ExpectedGeneration))) return true;
        Request.AuthorityAvatar = &Player;
        Request.AuthorityController = Player.GetController();
        Request.SourceAttackFragment = Source;
        Request.Action = Current;
        Request.TargetResource = Resource;
        Request.AuthoritativeHit = Hit;
        const auto Result = Resources->TryApplyHarvest(Request, Harvest);
        if (Result.WasAccepted()) {
            if (Current == Handle) bWearPaid = true;
            Accepted.Emplace(Resource->GetOwner(), Result);
        }
        return true;
    });

    const bool bApplied = Current != Handle || (Hits.IsEmpty() && MassHits.IsEmpty())
        || MythicWeaponDamage::ApplyHits(*Source, *System, *Source, Hits, MassHits, bWearPaid);
    // A reacting rune must see both wear and damage settled.
    for (const auto &Entry : Accepted) MythicWeaponAction::RaiseHarvestStruck(System, &Player, Entry.Key, Entry.Value);
    return bApplied;
}

bool MythicWeaponAction::MakeHarvestStruckEvent(
    const FMythicHarvestResult &Result, AActor *Striker, AActor *ResourceActor,
    FGameplayEventData &OutEvent) {
    if (!Result.WasAccepted()) {
        return false;
    }
    OutEvent = FGameplayEventData();
    OutEvent.EventTag = GAS_EVENT_HARVEST_STRUCK;
    OutEvent.Instigator = Striker;
    OutEvent.Target = ResourceActor;
    OutEvent.EventMagnitude =
        static_cast<float>(Result.AppliedWork.ToWorkUnits());
    if (Result.Outcome == EMythicHarvestOutcome::Completed) {
        OutEvent.InstigatorTags.AddTag(HARVEST_FELLED);
    }
    return true;
}

bool MythicWeaponAction::RaiseHarvestStruck(
    UAbilitySystemComponent *StrikerAbilitySystem, AActor *Striker,
    AActor *ResourceActor, const FMythicHarvestResult &Result) {
    FGameplayEventData Event;
    if (!StrikerAbilitySystem
        || !MakeHarvestStruckEvent(Result, Striker, ResourceActor, Event)) {
        return false;
    }
    UMythicEventComponent::Send(*StrikerAbilitySystem, Event);
    return true;
}
