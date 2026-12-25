#include "World/Switches/MythicSwitches.h"

#include "Engine/World.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Interaction/WorldActions/MythicParticipant.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "Utility/MythicArchive.h"
#include "World/LivingWorld/LivingWorldReplication.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/Sites/MythicWorldSites.h"
#include "World/Switches/MythicMovingPartSubsystem.h"
#include "World/Switches/MythicSwitchComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicSwitches)

void UMythicSwitches::Initialize(UMythicLivingWorldSubsystem& InLiving) {
    Living = &InLiving;
    Living->GetSites()->OnArrived.AddUObject(this, &ThisClass::ShowLock);
}

TArray<FGuid> UMythicSwitches::GetUsed() const {
    TArray<FGuid> Used;
    for (const auto& [Key, Record] : Records) {
        if (Record.bUsed) Used.Add(Key);
    }
    return Used;
}

const UMythicSwitchComponent* UMythicSwitches::FindSwitch(const FMythicEntityId& Subject) const {
    const auto* Site = Living->GetSites()->Find(Subject);
    return Site ? Cast<UMythicSwitchComponent>(Site->Settings.Get()) : nullptr;
}

bool UMythicSwitches::IsLocked(const UMythicSwitchComponent& Switch, const FGuid& Key) const {
    const auto* Record = Records.Find(Key);
    return Switch.bLocked && !(Record && Record->bUnlocked);
}

void UMythicSwitches::ShowLock(const FMythicEntityId& Subject) {
    const auto* Switch = FindSwitch(Subject);
    auto* Parts = Switch ? GetWorld()->GetSubsystem<UMythicMovingPartSubsystem>() : nullptr;
    if (!Parts) return;
    const auto Key = Switch->FindKey(Subject.GetAuthorityGuid());
    Parts->SetLocked(Key, IsLocked(*Switch, Key));
}

TOptional<FMythicCarriedStack> UMythicSwitches::FindKeyItem(const UMythicSwitchComponent& Switch, const FMythicParticipant& User) {
    if (!Switch.Key.IsValid()) return {};
    return User.FindCarried([&Switch](const FMythicCarriedStack& Stack) { return Stack.Types.HasTag(Switch.Key); });
}

void UMythicSwitches::GatherActions(const FMythicParticipant& User, const FMythicEntityId& Subject,
    TArray<FMythicWorldActionOffer>& Offers) const {
    const auto* Switch = FindSwitch(Subject);
    if (!Switch || !User.HasHands()) return;
    const auto Key = Switch->FindKey(Subject.GetAuthorityGuid());
    const auto* Record = Records.Find(Key);
    const auto& Action = Record && Record->bUsed ? Switch->ReturnAction : Switch->UseAction;
    const auto* Secret = Switch->Secret.GetPtr();
    if (!Action || (Secret && !User.CanDiscover(*Secret))) return;
    auto& Use = Offers.Emplace_GetRef(*Action, FMythicActionEffect::MovesSwitch(Key));
    if (!IsLocked(*Switch, Key)) return;
    const auto Opens = [Fits = Switch->Key](const FMythicCarriedStack& Stack) { return Stack.Types.HasTag(Fits); };
    if (!Switch->Key.IsValid()) Use.Refuse(CONTEXT_ACTION_REASON_LOCKED);
    else if (Switch->bUsesUpKey) Use.Require(User, Opens, 1, CONTEXT_ACTION_REASON_LOCKED);
    else Use.RequireTool(User, Opens, CONTEXT_ACTION_REASON_LOCKED);
    if (!Use.IsAvailable() && Switch->PickAction) Offers.Emplace(*Switch->PickAction, FMythicActionEffect::MovesSwitch(Key).Against(Switch->Ownership));
}

bool UMythicSwitches::Perform(FMythicParticipant& User, const FMythicEntityId& Subject, const FMythicWorldActionOffer& Offer,
    FGameplayTag& Failure) {
    const auto& Switch = *FindSwitch(Subject);
    if (Offer.Definition == Switch.PickAction) {
        Pick(Switch, Subject, User);
        return true;
    }
    const auto Key = Switch.FindKey(Subject.GetAuthorityGuid());
    auto* Parts = GetWorld()->GetSubsystem<UMythicMovingPartSubsystem>();
    if (Parts && !Parts->IsClear(Key)) {
        Failure = CONTEXT_ACTION_REASON_OBSTRUCTED;
        return false;
    }
    if (IsLocked(Switch, Key)) {
        if (Switch.bUsesUpKey && !User.Consume(*FindKeyItem(Switch, User), 1)) {
            Failure = CONTEXT_ACTION_REASON_NO_ITEM;
            return false;
        }
        Records.FindOrAdd(Key).bUnlocked = true;
        ShowLock(Subject);
    }
    if (const auto* Secret = Switch.Secret.GetPtr()) {
        User.Discover(*Secret, Living->GetSites()->Find(Subject)->Anchor);
        // Each character finds it once, so it has to look the same to the next one.
        if (Secret->FoundTag.IsValid()) return true;
    }
    auto& Record = Records.FindOrAdd(Key);
    Record.bUsed = !Record.bUsed;
    const auto Used = GetUsed();
    if (Parts) Parts->Follow(Used);
    if (auto* Host = AMythicLivingWorldReplicator::ForWorld(GetWorld())) Host->PublishSwitches(Used);
    return true;
}

void UMythicSwitches::Pick(const UMythicSwitchComponent& Switch, const FMythicEntityId& Subject, FMythicParticipant& User) {
    // Trying is the crime, whether or not the lock gives way.
    User.Steal(Switch.Ownership, Living->GetSites()->Find(Subject)->Anchor, Subject);
    const auto Key = Switch.FindKey(Subject.GetAuthorityGuid());
    auto& Record = Records.FindOrAdd(Key);
    // Every try has a roll of its own, and loading the world again does not change it.
    const FRandomStream Roll(HashCombineFast(GetTypeHash(Key), GetTypeHash(++Record.Tries)));
    const auto& Rules = UMythicRelationsAndLawSettings::Get().Locks;
    Record.bUnlocked = Roll.GetFraction() < Rules.FindChance(User.GetLevel(Switch.PickProficiency) - Switch.PickLevel);
    ShowLock(Subject);
    User.Tell(Record.bUnlocked ? Rules.GaveWay : Rules.Held, Record.bUnlocked ? EMythicNews::Progress : EMythicNews::Trouble);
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
    Living->GetSites()->VisitAll([this](const FMythicEntityId& Id, const FMythicWorldSite&) { ShowLock(Id); });
    if (auto* Host = AMythicLivingWorldReplicator::ForWorld(GetWorld())) Host->PublishSwitches(Used);
}
