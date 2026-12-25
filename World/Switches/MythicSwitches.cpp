#include "World/Switches/MythicSwitches.h"

#include "Engine/World.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Player/MythicPlayerController.h"
#include "Player/Proficiency/ProficiencyComponent.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "UI/HUD/MythicHudNotice.h"
#include "Utility/MythicArchive.h"
#include "World/LivingWorld/LivingWorldReplication.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/Secrets/MythicSecretReveal.h"
#include "World/Sites/MythicWorldSites.h"
#include "World/Switches/MythicMovingPartSubsystem.h"
#include "World/Switches/MythicSwitchComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicSwitches)

void UMythicSwitches::Initialize(UMythicLivingWorldSubsystem& InLiving) {
    Living = &InLiving;
}

TArray<FGuid> UMythicSwitches::GetUsed() const {
    TArray<FGuid> Used;
    for (const auto& [Key, Record] : Records) {
        if (Record.bUsed) Used.Add(Key);
    }
    return Used;
}

const UMythicSwitchComponent* UMythicSwitches::ResolveSubject(FMythicEntityPresentationInstance Subject, FMythicEntityId& Id) const {
    const auto* Site = Living->GetSites()->Resolve(Subject, Id);
    return Site ? Cast<UMythicSwitchComponent>(Site->Settings.Get()) : nullptr;
}

bool UMythicSwitches::IsLocked(const UMythicSwitchComponent& Switch, const FGuid& Key) const {
    const auto* Record = Records.Find(Key);
    return Switch.bLocked && !(Record && Record->bUnlocked);
}

UMythicItemInstance* UMythicSwitches::FindKeyItem(const UMythicSwitchComponent& Switch, const AMythicPlayerController& Player) {
    if (!Switch.Key.IsValid()) return nullptr;
    return Player.FindCarriedItem([&Switch](UMythicItemInstance& Item) {
        FGameplayTagContainer Types;
        Item.GetTypeProbe(Types);
        return Types.HasTag(Switch.Key);
    });
}

void UMythicSwitches::GatherContextActions_Implementation(AController* Viewer, FMythicEntityPresentationInstance Subject,
    TArray<FMythicContextActionOffer>& Offers) const {
    FMythicEntityId Id;
    const auto* Switch = ResolveSubject(Subject, Id);
    const auto* Player = Cast<AMythicPlayerController>(Viewer);
    if (!Switch || !Player) return;
    const auto Key = Switch->FindKey(Id.GetAuthorityGuid());
    const auto* Record = Records.Find(Key);
    const auto& Action = Record && Record->bUsed ? Switch->ReturnAction : Switch->UseAction;
    const auto* Secret = Switch->Secret.GetPtr();
    if (!Action || (Secret && !FMythicSecretReveal::CanRevealSecret(Player, *Secret))) return;
    const bool bOpen = !IsLocked(*Switch, Key) || FindKeyItem(*Switch, *Player);
    auto& Offer = Offers.AddDefaulted_GetRef();
    Offer.Definition = Action;
    if (bOpen) {
        Offer.Availability = EMythicContextActionAvailability::Available;
        return;
    }
    Offer.Availability = EMythicContextActionAvailability::UnavailableWithReason;
    Offer.UnavailableReasonTag = CONTEXT_ACTION_REASON_LOCKED;
    if (!Switch->PickAction) return;
    auto& Picking = Offers.AddDefaulted_GetRef();
    Picking.Definition = Switch->PickAction;
    Picking.Availability = EMythicContextActionAvailability::Available;
}

bool UMythicSwitches::CanExecuteContextAction_Implementation(AController* Viewer, FMythicEntityPresentationInstance Subject,
    FGameplayTag Action, int64, FGameplayTag& Failure) const {
    TArray<FMythicContextActionOffer> Offers;
    GatherContextActions_Implementation(Viewer, Subject, Offers);
    const auto* Offer = Offers.FindByPredicate([&Action](const FMythicContextActionOffer& Row) { return Row.GetActionTag() == Action; });
    Failure = !Offer ? CONTEXT_ACTION_REASON_UNAVAILABLE.GetTag() : Offer->UnavailableReasonTag;
    if (!Offer || Offer->Availability != EMythicContextActionAvailability::Available) return false;
    FMythicEntityId Id;
    const auto* Switch = ResolveSubject(Subject, Id);
    const auto* Parts = GetWorld()->GetSubsystem<UMythicMovingPartSubsystem>();
    if (Offer->Definition == Switch->PickAction || !Parts || Parts->IsClear(Switch->FindKey(Id.GetAuthorityGuid()))) return true;
    Failure = CONTEXT_ACTION_REASON_OBSTRUCTED;
    return false;
}

bool UMythicSwitches::ExecuteContextAction_Implementation(AController* Viewer, FMythicEntityPresentationInstance Subject,
    FGameplayTag Action, int64 Revision, FGameplayTag& Failure) {
    if (!CanExecuteContextAction_Implementation(Viewer, Subject, Action, Revision, Failure)) return false;
    auto& Player = *CastChecked<AMythicPlayerController>(Viewer);
    FMythicEntityId Id;
    const auto* Switch = ResolveSubject(Subject, Id);
    if (Switch->PickAction && Switch->PickAction->ActionTag == Action) {
        Pick(*Switch, Id, Player);
        return true;
    }
    const auto Key = Switch->FindKey(Id.GetAuthorityGuid());
    if (IsLocked(*Switch, Key)) {
        if (Switch->bUsesUpKey) FindKeyItem(*Switch, Player)->ConsumeItem(1);
        Records.FindOrAdd(Key).bUnlocked = true;
    }
    if (const auto* Secret = Switch->Secret.GetPtr()) {
        FMythicSecretReveal::TryRevealSecret(&Player, *Secret, Living->GetSites()->Find(Id)->Anchor);
        // Each character finds it once, so it has to look the same to the next one.
        if (Secret->FoundTag.IsValid()) return true;
    }
    auto& Record = Records.FindOrAdd(Key);
    Record.bUsed = !Record.bUsed;
    const auto Used = GetUsed();
    if (auto* Parts = GetWorld()->GetSubsystem<UMythicMovingPartSubsystem>()) Parts->Follow(Used);
    if (auto* Host = AMythicLivingWorldReplicator::ForWorld(GetWorld())) Host->PublishSwitches(Used);
    return true;
}

void UMythicSwitches::Pick(const UMythicSwitchComponent& Switch, const FMythicEntityId& Id, AMythicPlayerController& Player) {
    // Trying is the crime, whether or not the lock gives way.
    MythicTheftCrime::TrySubmitTheft(&Player, Switch.Ownership, Living->GetSites()->Find(Id)->Anchor, Id);
    const auto Key = Switch.FindKey(Id.GetAuthorityGuid());
    auto& Record = Records.FindOrAdd(Key);
    // Every try has a roll of its own, and loading the world again does not change it.
    const FRandomStream Roll(HashCombineFast(GetTypeHash(Key), GetTypeHash(++Record.Tries)));
    const auto& Rules = UMythicRelationsAndLawSettings::Get().Locks;
    Record.bUnlocked = Roll.GetFraction() < Rules.FindChance(UProficiencyComponent::FindLevel(Player, Switch.PickProficiency) - Switch.PickLevel);
    FMythicHudNotice Notice;
    Notice.Kind = EMythicNoticeKind::Dialogue;
    Notice.Text = Record.bUnlocked ? Rules.GaveWay : Rules.Held;
    Player.ClientRaiseHudNotice(Notice);
}

bool UMythicSwitches::CaptureCheckpoint(FCheckpoint& Pending) const {
    Pending.Records = Records;
    return true;
}

void UMythicSwitches::SerializeCheckpoint(FArchive& Ar, FCheckpoint& Pending) {
    int32 Version = SaveVersion;
    Ar << Version;
    if (Version != SaveVersion) {
        Ar.SetError();
        return;
    }
    auto Rows = Pending.Records.Array();
    MythicArchive::VisitRows(Ar, Rows, sizeof(FGuid) + 2 * sizeof(uint32) + sizeof(int32), [&Ar](TPair<FGuid, FRecord>& Row) {
        auto& [Key, Record] = Row;
        Ar << Key << Record.bUsed << Record.bUnlocked << Record.Tries;
        if (!Key.IsValid() || Record.Tries < 0) Ar.SetError();
    });
    if (!Ar.IsLoading()) return;
    for (const auto& [Key, Record] : Rows) Pending.Records.Add(Key, Record);
}

void UMythicSwitches::InstallCheckpoint(FCheckpoint&& Pending) {
    Records = MoveTemp(Pending.Records);
    const auto Used = GetUsed();
    if (auto* Parts = GetWorld()->GetSubsystem<UMythicMovingPartSubsystem>()) Parts->Restore(Used);
    if (auto* Host = AMythicLivingWorldReplicator::ForWorld(GetWorld())) Host->PublishSwitches(Used);
}
