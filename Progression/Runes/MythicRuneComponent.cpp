
#include "MythicRuneComponent.h"

#include "MythicRuneDefinition.h"

#include "GAS/Abilities/MythicGA_Rune.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicTagComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "MassAbilityCooldown.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "GameFramework/GameStateBase.h"
#include "Mythic/Mythic.h"
#include "Mythic/Narrative/MythicNarrativeStateComponent.h"
#include "Mythic/Player/MythicPlayerState.h"
#include "Mythic/Progression/MythicAchievementComponent.h"
#include "Mythic/Progression/MythicUnlockComponent.h"
#include "Net/UnrealNetwork.h"

void FMythicRuneHudStateArray::PostReplicatedReceive(const FFastArraySerializer::FPostReplicatedReceiveParameters & /*Parameters*/) {
    if (Owner) {
        Owner->HandleHudStatesReceived();
    }
}

UMythicRuneComponent::UMythicRuneComponent() {
    PrimaryComponentTick.bCanEverTick = false;
    SetIsReplicatedByDefault(true);
    HudStates.SetOwner(this);
}

void UMythicRuneComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(UMythicRuneComponent, EquippedRunes, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UMythicRuneComponent, UnlockedSlots, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UMythicRuneComponent, HudStates, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UMythicRuneComponent, RuneRolls, COND_OwnerOnly);
}

void UMythicRuneComponent::BeginPlay() {
    Super::BeginPlay();
    HudStates.SetOwner(this);

    const AActor *Owner = GetOwner();
    if (Owner && Owner->HasAuthority()) {
        SizeSlots();
    }
}

void UMythicRuneComponent::EndPlay(const EEndPlayReason::Type EndPlayReason) {
    for (int32 Index = 0; Index < ActiveRunes.Num(); ++Index) ClearSlot(Index);
    Super::EndPlay(EndPlayReason);
}

UMythicCombatComponent *UMythicRuneComponent::ResolveASC() const {
    return UMythicCombatComponent::Find(GetOwner());
}

void UMythicRuneComponent::SizeSlots() {
    const int32 Slots = FMath::Max(MaxSlots, 1);
    for (int32 Index = Slots; Index < ActiveRunes.Num(); ++Index) ClearSlot(Index);
    EquippedRunes.SetNum(Slots);
    ActiveRunes.SetNum(Slots);
    const int32 Dropped = HudStates.Items.RemoveAll([Slots](const FMythicRuneHudStateItem &Item) { return Item.SlotIndex >= Slots; });
    if (Dropped > 0) {
        HudStates.MarkArrayDirty();
        OnRuneHudStateChanged.Broadcast();
    }
}

FMythicRuneHudStateItem *UMythicRuneComponent::FindHudItem(int32 SlotIndex) {
    return HudStates.Items.FindByPredicate([SlotIndex](const FMythicRuneHudStateItem &Item) { return Item.SlotIndex == SlotIndex; });
}

const FMythicRuneHudStateItem *UMythicRuneComponent::FindHudItem(int32 SlotIndex) const {
    return HudStates.Items.FindByPredicate([SlotIndex](const FMythicRuneHudStateItem &Item) { return Item.SlotIndex == SlotIndex; });
}

bool UMythicRuneComponent::ClearHudItem(int32 SlotIndex) {
    const int32 Dropped = HudStates.Items.RemoveAll([SlotIndex](const FMythicRuneHudStateItem &Item) { return Item.SlotIndex == SlotIndex; });
    if (Dropped == 0) {
        return false;
    }
    HudStates.MarkArrayDirty();
    return true;
}

void UMythicRuneComponent::HandleHudStatesReceived() {
    OnRuneHudStateChanged.Broadcast();
}

double UMythicRuneComponent::GetServerWorldTimeSeconds() const {
    const UWorld *World = GetWorld();
    return World ? UMythicClockSubsystem::ServerSeconds(*World) : 0.;
}

int32 UMythicRuneComponent::FindSlotOfRune(const UMythicRuneDefinition *Rune) const {
    if (!Rune) {
        return INDEX_NONE;
    }
    const FSoftObjectPath RunePath(Rune);
    for (int32 SlotIndex = 0; SlotIndex < EquippedRunes.Num(); SlotIndex++) {
        if (EquippedRunes[SlotIndex].ToSoftObjectPath() == RunePath) {
            return SlotIndex;
        }
    }
    return INDEX_NONE;
}

const FMythicRuneRollSet *UMythicRuneComponent::FindRollSet(const UMythicRuneDefinition *Rune) const {
    if (!Rune) {
        return nullptr;
    }
    // Compare by path: the owning client reads a replicated set whose asset may not be loaded.
    const FSoftObjectPath RunePath(Rune);
    return RuneRolls.FindByPredicate([&RunePath](const FMythicRuneRollSet &Set) { return Set.Rune.ToSoftObjectPath() == RunePath; });
}

bool UMythicRuneComponent::GetRolledRuneValue(const UMythicRuneDefinition *Rune, FGameplayTag Parameter, float &OutValue) const {
    OutValue = 0.0f;
    const FMythicRuneRollSet *Set = FindRollSet(Rune);
    const FMythicRuneRollValue *Value = Set ? Set->Find(Parameter) : nullptr;
    if (!Value) {
        return false;
    }
    OutValue = Value->Value;
    return true;
}

bool UMythicRuneComponent::EnsureRuneRolled(const UMythicRuneDefinition *Rune) {
    if (!Rune || Rune->Parameters.Num() == 0 || FindRollSet(Rune)) {
        return false;
    }
    FMythicRuneRollSet &Set = RuneRolls.AddDefaulted_GetRef();
    Set.Rune = TSoftObjectPtr<UMythicRuneDefinition>(FSoftObjectPath(Rune));
    Set.Values.Reserve(Rune->Parameters.Num());
    for (const TPair<FGameplayTag, FRollDefinition> &Param : Rune->Parameters) {
        if (!Param.Key.IsValid()) {
            continue;
        }
        FMythicRuneRollValue &Value = Set.Values.AddDefaulted_GetRef();
        Value.Parameter = Param.Key;
        Value.Value = FMath::FRandRange(Param.Value.Min, Param.Value.Max);
        if (Param.Value.bWholeNumber) {
            Value.Value = FMath::RoundToFloat(Value.Value);
        }
        UE_LOG(Myth, Log, TEXT("Runes: %s rolled %s = %g [%g-%g] for %s."), *GetNameSafe(GetOwner()), *Param.Key.ToString(),
               Value.Value, Param.Value.Min, Param.Value.Max, *GetNameSafe(Rune));
    }
    return true;
}

void UMythicRuneComponent::RestoreRuneRolls(const TArray<FMythicRuneRollSet> &SavedRolls) {
    const AActor *Owner = GetOwner();
    if (!Owner || !Owner->HasAuthority()) {
        return;
    }

    RuneRolls.Reset();
    for (const FMythicRuneRollSet &Saved : SavedRolls) {
        const FSoftObjectPath SavedPath = Saved.Rune.ToSoftObjectPath();
        if (SavedPath.IsNull()) {
            UE_LOG(Myth, Warning, TEXT("Runes: dropped a saved roll set that names no rune."));
            continue;
        }
        if (RuneRolls.ContainsByPredicate([&SavedPath](const FMythicRuneRollSet &Set) { return Set.Rune.ToSoftObjectPath() == SavedPath; })) {
            UE_LOG(Myth, Warning, TEXT("Runes: dropped a second saved roll set for '%s'."), *SavedPath.ToString());
            continue;
        }
        FMythicRuneRollSet &Set = RuneRolls.AddDefaulted_GetRef();
        Set.Rune = Saved.Rune;
        for (const FMythicRuneRollValue &Value : Saved.Values) {
            if (!Value.Parameter.IsValid() || !FMath::IsFinite(Value.Value)) {
                UE_LOG(Myth, Warning, TEXT("Runes: dropped saved roll '%s' = %g on '%s'."), *Value.Parameter.ToString(), Value.Value,
                       *SavedPath.ToString());
                continue;
            }
            if (!Set.Find(Value.Parameter)) {
                Set.Values.Add(Value);
            }
        }
    }
    OnRuneRollsChanged.Broadcast();
}

EMythicRuneHudState UMythicRuneComponent::GetRuneHudState(int32 SlotIndex) const {
    const FMythicRuneHudStateItem *Item = FindHudItem(SlotIndex);
    return Item ? Item->State : EMythicRuneHudState::Hidden;
}

float UMythicRuneComponent::GetRuneHudRemainingSeconds(int32 SlotIndex) const {
    const FMythicRuneHudStateItem *Item = FindHudItem(SlotIndex);
    if (!Item || Item->ServerEndTimeSeconds <= 0.0) {
        return 0.f;
    }
    return static_cast<float>(FMath::Max(0.0, Item->ServerEndTimeSeconds - GetServerWorldTimeSeconds()));
}

void UMythicRuneComponent::SetRuneHudState(int32 SlotIndex, EMythicRuneHudState State, float DurationSeconds, int32 Stacks) {
    const AActor *Owner = GetOwner();
    if (!Owner || !Owner->HasAuthority()) {
        return;
    }
    if (SlotIndex < 0 || SlotIndex >= FMath::Max(MaxSlots, 1)) {
        UE_LOG(Myth, Warning, TEXT("Runes: HUD state for slot %d ignored — %s has %d sockets."), SlotIndex, *GetNameSafe(Owner),
               MaxSlots);
        return;
    }
    if (State == EMythicRuneHudState::Hidden) {
        if (ClearHudItem(SlotIndex)) {
            OnRuneHudStateChanged.Broadcast();
        }
        return;
    }

    const double Now = GetServerWorldTimeSeconds();
    const uint8 StackCount = static_cast<uint8>(FMath::Clamp(Stacks, 0, 255));
    SetHudWindow(SlotIndex, State, Now, DurationSeconds > 0.f ? Now + DurationSeconds : 0., StackCount);
}

void UMythicRuneComponent::ShowCooldown(const UMythicRuneDefinition &Rune, const FMassAbilityCooldown &Timer) {
    if (!GetOwner() || !GetOwner()->HasAuthority()) return;
    const int32 Slot = FindSlotOfRune(&Rune);
    if (Slot == INDEX_NONE) return;
    const double End = Timer.GetDeadline().GetTotalSeconds();
    SetHudWindow(Slot, EMythicRuneHudState::Cooldown, End - Timer.GetDuration().GetTotalSeconds(), End, 0);
}

void UMythicRuneComponent::SetHudWindow(int32 SlotIndex, EMythicRuneHudState State, double Start, double End, uint8 Stacks) {
    auto *Item = FindHudItem(SlotIndex);
    if (!Item) {
        Item = &HudStates.Items.AddDefaulted_GetRef();
        Item->SlotIndex = SlotIndex;
    } else if (Item->State == State && Item->Stacks == Stacks && Item->ServerEndTimeSeconds == End
               && (End == 0. || Item->ServerStartTimeSeconds == Start)) {
        return;
    }
    Item->State = State;
    Item->Stacks = Stacks;
    Item->ServerStartTimeSeconds = Start;
    Item->ServerEndTimeSeconds = End;
    HudStates.MarkItemDirty(*Item);
    OnRuneHudStateChanged.Broadcast();
}

void UMythicRuneComponent::SetRuneHudStateForRune(const UMythicRuneDefinition *Rune, EMythicRuneHudState State, float DurationSeconds,
                                                  int32 Stacks) {
    const int32 SlotIndex = FindSlotOfRune(Rune);
    if (SlotIndex == INDEX_NONE) {
        return;
    }
    SetRuneHudState(SlotIndex, State, DurationSeconds, Stacks);
}

UMythicGA_Rune *UMythicRuneComponent::GetActiveRune(int32 SlotIndex) const {
    return ActiveRunes.IsValidIndex(SlotIndex) ? ActiveRunes[SlotIndex].Get() : nullptr;
}

void UMythicRuneComponent::BindAvatar(AActor *Avatar) {
    for (const auto &Rune : ActiveRunes) {
        if (Rune) Rune->BindAvatar(Avatar);
    }
}

void UMythicRuneComponent::ClearSlot(int32 SlotIndex) {
    if (auto *Rune = GetActiveRune(SlotIndex)) {
        ActiveRunes[SlotIndex] = nullptr;
        Rune->Detach();
    }
}

bool UMythicRuneComponent::FillSlot(int32 SlotIndex, UMythicRuneDefinition &Rune, UMythicCombatComponent &System) {
    // The Blueprint can read the socket and publish a badge during its first callback.
    const bool bRolled = EnsureRuneRolled(&Rune);
    auto *Active = NewObject<UMythicGA_Rune>(this, Rune.Ability, NAME_None, RF_Transient);
    EquippedRunes[SlotIndex] = &Rune;
    ActiveRunes[SlotIndex] = Active;
    Active->Attach(System, Rune);
    return bRolled;
}

bool UMythicRuneComponent::IsSlotUnlocked(int32 SlotIndex) const {
    return SlotIndex >= 0 && SlotIndex < GetUnlockedSlots();
}

bool UMythicRuneComponent::IsRuneUnlocked(const UMythicRuneDefinition *Rune) const {
    if (!Rune) {
        return false;
    }
    if (!Rune->RequiredTag.IsValid()) {
        return true;
    }
    if (const AMythicPlayerState *PS = Cast<AMythicPlayerState>(GetOwner())) {
        if (const UMythicAchievementComponent *Achievements = PS->GetAchievementComponent()) {
            if (Achievements->IsAchievementUnlocked(Rune->RequiredTag)) {
                return true;
            }
        }
        if (const UMythicUnlockComponent *Unlocks = PS->GetUnlockComponent()) {
            if (Unlocks->HasUnlockTag(Rune->RequiredTag)) {
                return true;
            }
        }
        if (const UMythicNarrativeStateComponent *Narrative = PS->GetNarrativeState()) {
            if (Narrative->HasStoryTag(Rune->RequiredTag)) {
                return true;
            }
        }
    }
    return UMythicTagComponent::Has(ResolveASC(), Rune->RequiredTag);
}

UMythicRuneDefinition *UMythicRuneComponent::GetRuneInSlot(int32 SlotIndex) const {
    return EquippedRunes.IsValidIndex(SlotIndex) ? EquippedRunes[SlotIndex].LoadSynchronous() : nullptr;
}

void UMythicRuneComponent::GrantSlot() {
    const AActor *Owner = GetOwner();
    if (!Owner || !Owner->HasAuthority()) {
        return;
    }
    if (UnlockedSlots >= MaxSlots) {
        UE_LOG(Myth, Verbose, TEXT("Runes: slot grant ignored — all %d sockets are already open."), MaxSlots);
        return;
    }
    UnlockedSlots++;
    OnRunesChanged.Broadcast();
}

void UMythicRuneComponent::RevokeSlot() {
    const AActor *Owner = GetOwner();
    if (!Owner || !Owner->HasAuthority()) {
        return;
    }
    // One socket always stays open: it is the floor RestoreRunes clamps a save to.
    if (UnlockedSlots <= 1) {
        UE_LOG(Myth, Verbose, TEXT("Runes: slot revoke ignored — the first socket never closes."));
        return;
    }

    const int32 Closing = UnlockedSlots - 1;
    if (IsCommitted(Closing)) return;
    if (GetRuneInSlot(Closing)) {
        if (ChangesBlocked()) return;
        ServerUnequipRune(Closing);
    }
    UnlockedSlots--;
    OnRunesChanged.Broadcast();
}

void UMythicRuneComponent::RestoreRunes(const TArray<TSoftObjectPtr<UMythicRuneDefinition>> &SavedRunes, int32 SavedUnlockedSlots) {
    const AActor *Owner = GetOwner();
    if (!Owner || !Owner->HasAuthority()) {
        return;
    }

    UnlockedSlots = FMath::Clamp(SavedUnlockedSlots, 1, FMath::Max(MaxSlots, 1));
    SizeSlots();

    for (int32 SlotIndex = 0; SlotIndex < EquippedRunes.Num(); SlotIndex++) {
        ClearSlot(SlotIndex);
        EquippedRunes[SlotIndex].Reset();
    }
    bool bHudChanged = HudStates.Items.Num() > 0;
    if (bHudChanged) {
        HudStates.Items.Reset();
        HudStates.MarkArrayDirty();
    }

    auto *ASC = ResolveASC();
    bool bRolled = false;
    for (int32 SlotIndex = 0; SlotIndex < SavedRunes.Num(); SlotIndex++) {
        const FSoftObjectPath SavedPath = SavedRunes[SlotIndex].ToSoftObjectPath();
        if (SavedPath.IsNull()) {
            continue;
        }
        if (!EquippedRunes.IsValidIndex(SlotIndex) || !IsSlotUnlocked(SlotIndex)) {
            UE_LOG(Myth, Warning, TEXT("Runes: dropped saved rune '%s' — slot %d is no longer open (%d of %d)."),
                   *SavedPath.ToString(), SlotIndex, GetUnlockedSlots(), MaxSlots);
            continue;
        }

        bool bAlreadyWorn = false;
        for (int32 Other = 0; Other < SlotIndex && !bAlreadyWorn; Other++) {
            bAlreadyWorn = EquippedRunes[Other].ToSoftObjectPath() == SavedPath;
        }
        if (bAlreadyWorn) {
            UE_LOG(Myth, Warning, TEXT("Runes: dropped saved rune '%s' — already worn in an earlier slot."), *SavedPath.ToString());
            continue;
        }

        UMythicRuneDefinition *Rune = SavedRunes[SlotIndex].LoadSynchronous();
        if (!Rune || !Rune->HasPayload()) {
            UE_LOG(Myth, Warning, TEXT("Runes: dropped saved rune '%s' — it no longer resolves to a rune with an ability."),
                   *SavedPath.ToString());
            continue;
        }
        if (!IsRuneUnlocked(Rune)) {
            UE_LOG(Myth, Warning, TEXT("Runes: dropped saved rune '%s' — %s is no longer earned."), *GetNameSafe(Rune),
                   *Rune->RequiredTag.ToString());
            continue;
        }
        if (!ASC || !ASC->IsOwnerActorAuthoritative()) {
            UE_LOG(Myth, Error, TEXT("Runes: restore failed — %s has no ability system."), *GetNameSafe(GetOwner()));
            break;
        }

        bRolled |= FillSlot(SlotIndex, *Rune, *ASC);
    }

    if (bRolled) {
        OnRuneRollsChanged.Broadcast();
    }
    if (bHudChanged) {
        OnRuneHudStateChanged.Broadcast();
    }
    OnRunesChanged.Broadcast();
}

bool UMythicRuneComponent::IsCommitted(int32 SlotIndex) const {
    if (GetRuneHudState(SlotIndex) != EMythicRuneHudState::Active || !EquippedRunes.IsValidIndex(SlotIndex)) return false;
    const auto *Rune = EquippedRunes[SlotIndex].Get();
    return Rune && Rune->bLockSocketWhileActive;
}

bool UMythicRuneComponent::ChangesBlocked() const {
    const auto *Combat = ResolveASC();
    return Combat && (Combat->IsDead() || UMythicTagComponent::Has(Combat, GAS_STATE_INCOMBAT)
        || UMythicTagComponent::Has(Combat, GAS_STATE_DOWNED) || UMythicTagComponent::Has(Combat, GAS_STATE_DYING)
        || UMythicTagComponent::Has(Combat, GAS_STATE_DEAD));
}

EMythicRuneRefusal UMythicRuneComponent::CanRemoveRune(int32 SlotIndex) const {
    if (!EquippedRunes.IsValidIndex(SlotIndex)) return EMythicRuneRefusal::SlotOutOfRange;
    if (EquippedRunes[SlotIndex].IsNull()) return EMythicRuneRefusal::NoRune;
    if (IsCommitted(SlotIndex)) return EMythicRuneRefusal::ActiveCommitment;
    return ChangesBlocked() ? EMythicRuneRefusal::Busy : EMythicRuneRefusal::None;
}

EMythicRuneRefusal UMythicRuneComponent::CanEquipRune(int32 SlotIndex, const UMythicRuneDefinition *Rune,
                                                      int32 &OutOtherSlot) const {
    OutOtherSlot = INDEX_NONE;

    // Range is judged against MaxSlots, not the array: a client asks before its first replication lands.
    if (SlotIndex < 0 || SlotIndex >= FMath::Max(MaxSlots, 1)) {
        return EMythicRuneRefusal::SlotOutOfRange;
    }
    if (!IsSlotUnlocked(SlotIndex)) {
        return EMythicRuneRefusal::SlotLocked;
    }
    if (!Rune) {
        return EMythicRuneRefusal::NoRune;
    }
    if (!Rune->HasPayload()) {
        return EMythicRuneRefusal::NoPayload;
    }
    if (!IsRuneUnlocked(Rune)) {
        return EMythicRuneRefusal::DeedMissing;
    }

    // Compare by path: a rune can be worn while its asset is unloaded, and a null Get() would read as a free slot.
    const FSoftObjectPath RunePath(Rune);
    if (EquippedRunes.IsValidIndex(SlotIndex) && EquippedRunes[SlotIndex].ToSoftObjectPath() == RunePath) {
        return EMythicRuneRefusal::AlreadyWornHere;
    }
    if (IsCommitted(SlotIndex)) return EMythicRuneRefusal::ActiveCommitment;
    if (ChangesBlocked()) return EMythicRuneRefusal::Busy;
    for (int32 Other = 0; Other < EquippedRunes.Num(); Other++) {
        if (Other != SlotIndex && EquippedRunes[Other].ToSoftObjectPath() == RunePath) {
            OutOtherSlot = Other;
            return EMythicRuneRefusal::WornElsewhere;
        }
    }
    const auto *System = ResolveASC();
    if (!System || (GetOwner()->HasAuthority() && !System->IsOwnerActorAuthoritative())) {
        return EMythicRuneRefusal::NoAbilitySystem;
    }
    return EMythicRuneRefusal::None;
}

FText UMythicRuneComponent::DescribeRefusal(EMythicRuneRefusal Reason, int32 OtherSlot) {
    switch (Reason) {
    case EMythicRuneRefusal::None:
        return FText::GetEmpty();
    case EMythicRuneRefusal::SlotOutOfRange:
    case EMythicRuneRefusal::SlotLocked:
        return NSLOCTEXT("Mythic", "RuneRefusedSealed", "That socket is sealed");
    case EMythicRuneRefusal::DeedMissing:
        return NSLOCTEXT("Mythic", "RuneRefusedDeed", "Not earned yet");
    case EMythicRuneRefusal::Busy:
        return NSLOCTEXT("Mythic", "RuneRefusedBusy", "Change runes when safe");
    case EMythicRuneRefusal::Changed:
        return NSLOCTEXT("Mythic", "RuneSlotsChanged", "These runes have changed");
    case EMythicRuneRefusal::ActiveCommitment:
        return NSLOCTEXT("Mythic", "RuneRefusedActive", "Settle this rune's debt or wager first");
    case EMythicRuneRefusal::AlreadyWornHere:
        return NSLOCTEXT("Mythic", "RuneRefusedWornHere", "Already worn here");
    case EMythicRuneRefusal::WornElsewhere:
        // The refusal RPC carries no other slot; only a local CanEquipRune can name the socket.
        if (OtherSlot < 0) {
            return NSLOCTEXT("Mythic", "RuneRefusedWornElsewhereUnknown", "Worn in another socket");
        }
        return FText::Format(NSLOCTEXT("Mythic", "RuneRefusedWornElsewhere", "Worn in socket {0}"),
                             FText::AsNumber(OtherSlot + 1));
    default:
        return NSLOCTEXT("Mythic", "RuneRefusedGeneric", "Could not equip");
    }
}

void UMythicRuneComponent::Refuse(const TCHAR *Verb, int32 SlotIndex, EMythicRuneRefusal Reason,
                                  const UMythicRuneDefinition *Rune, int32 OtherSlot) {
    UE_LOG(Myth, Warning, TEXT("Runes: %s refused for slot %d — %s (%s, other slot %d, %s, %d of %d open)."), Verb,
           SlotIndex, *UEnum::GetValueAsString(Reason), *GetNameSafe(Rune), OtherSlot, *GetNameSafe(GetOwner()),
           GetUnlockedSlots(), MaxSlots);
    ClientRuneRequestRefused(SlotIndex, Reason);
}

void UMythicRuneComponent::ClientRuneRequestRefused_Implementation(int32 SlotIndex, EMythicRuneRefusal Reason) {
    OnRuneRefused.Broadcast(SlotIndex, Reason);
}

void UMythicRuneComponent::ServerEquipRune_Implementation(int32 SlotIndex, UMythicRuneDefinition *Rune) {
    const AActor *Owner = GetOwner();
    if (!Owner || !Owner->HasAuthority()) {
        return;
    }
    SizeSlots();

    int32 OtherSlot = INDEX_NONE;
    const EMythicRuneRefusal Reason = CanEquipRune(SlotIndex, Rune, OtherSlot);
    if (Reason != EMythicRuneRefusal::None) {
        Refuse(TEXT("equip"), SlotIndex, Reason, Rune, OtherSlot);
        return;
    }

    auto *System = ResolveASC();
    ClearSlot(SlotIndex);
    const bool bHudCleared = ClearHudItem(SlotIndex);
    const bool bRolled = FillSlot(SlotIndex, *Rune, *System);
    if (bRolled) {
        OnRuneRollsChanged.Broadcast();
    }
    if (bHudCleared) {
        OnRuneHudStateChanged.Broadcast();
    }
    OnRunesChanged.Broadcast();
}

void UMythicRuneComponent::ServerUnequipRune_Implementation(int32 SlotIndex) {
    const AActor *Owner = GetOwner();
    if (!Owner || !Owner->HasAuthority() || !EquippedRunes.IsValidIndex(SlotIndex)) {
        return;
    }
    if (EquippedRunes[SlotIndex].IsNull()) {
        return;
    }
    const auto Reason = CanRemoveRune(SlotIndex);
    if (Reason != EMythicRuneRefusal::None) {
        Refuse(TEXT("remove"), SlotIndex, Reason, EquippedRunes[SlotIndex].Get(), INDEX_NONE);
        return;
    }

    ClearSlot(SlotIndex);
    EquippedRunes[SlotIndex].Reset();
    if (ClearHudItem(SlotIndex)) {
        OnRuneHudStateChanged.Broadcast();
    }
    OnRunesChanged.Broadcast();
}

EMythicRuneRefusal UMythicRuneComponent::CanMoveRune(int32 FromSlot, int32 ToSlot) const {
    if (!EquippedRunes.IsValidIndex(FromSlot) || !EquippedRunes.IsValidIndex(ToSlot)) return EMythicRuneRefusal::SlotOutOfRange;
    if (!IsSlotUnlocked(FromSlot)) return EMythicRuneRefusal::SlotLocked;
    const auto *Rune = GetRuneInSlot(FromSlot);
    int32 OtherSlot = INDEX_NONE;
    const auto Forward = CanEquipRune(ToSlot, Rune, OtherSlot);
    if (Forward != EMythicRuneRefusal::WornElsewhere || OtherSlot != FromSlot) return Forward;

    // Both positions must accept the exchange. An active effect such as debt moves with its rune.
    const auto *Other = GetRuneInSlot(ToSlot);
    if (!Other) return EquippedRunes[ToSlot].IsNull() ? EMythicRuneRefusal::None : EMythicRuneRefusal::Changed;
    const auto Back = CanEquipRune(FromSlot, Other, OtherSlot);
    return Back == EMythicRuneRefusal::WornElsewhere && OtherSlot == ToSlot ? EMythicRuneRefusal::None : Back;
}

void UMythicRuneComponent::MoveRune(int32 FromSlot, int32 ToSlot) {
    ServerMoveRune(FromSlot, ToSlot, GetRuneInSlot(FromSlot), GetRuneInSlot(ToSlot));
}

void UMythicRuneComponent::ServerMoveRune_Implementation(int32 FromSlot, int32 ToSlot, UMythicRuneDefinition *ExpectedSource,
                                                        UMythicRuneDefinition *ExpectedDestination) {
    if (!GetOwner() || !GetOwner()->HasAuthority()) return;
    SizeSlots();
    const auto Reason = ExpectedSource == GetRuneInSlot(FromSlot) && ExpectedDestination == GetRuneInSlot(ToSlot)
        ? CanMoveRune(FromSlot, ToSlot) : EMythicRuneRefusal::Changed;
    if (Reason != EMythicRuneRefusal::None) {
        Refuse(TEXT("move"), ToSlot, Reason, ExpectedSource, FromSlot);
        return;
    }

    ActiveRunes.Swap(FromSlot, ToSlot);
    EquippedRunes.Swap(FromSlot, ToSlot);
    bool bHudChanged = false;
    for (auto &State : HudStates.Items) {
        if (State.SlotIndex != FromSlot && State.SlotIndex != ToSlot) continue;
        State.SlotIndex = State.SlotIndex == FromSlot ? ToSlot : FromSlot;
        HudStates.MarkItemDirty(State);
        bHudChanged = true;
    }
    if (bHudChanged) OnRuneHudStateChanged.Broadcast();
    OnRunesChanged.Broadcast();
}

void UMythicRuneComponent::OnRep_Runes() {
    OnRunesChanged.Broadcast();
}

void UMythicRuneComponent::OnRep_RuneRolls() {
    OnRuneRollsChanged.Broadcast();
}
