#include "MythicSkillComponent.h"
#include "MythicAbilityCatalog.h"
#include "GAS/Abilities/MythicGA_AbilityWindow.h"
#include "Engine/GameInstance.h"
#include "MassAbilityProfile.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Mythic/Input/MythicTags_Input.h"
#include "Mythic/Narrative/MythicNarrativeStateComponent.h"
#include "Mythic/Player/MythicPlayerState.h"
#include "Mythic/Progression/MythicAchievementComponent.h"
#include "Mythic/Progression/MythicStatLedgerComponent.h"
#include "Mythic/Progression/MythicTags_MetaProgression.h"
#include "Mythic/Progression/MythicUnlockComponent.h"
#include "Mythic/Settings/MythicValuesSettings.h"
#include "System/MythicAssetManager.h"
#include "Net/UnrealNetwork.h"
#include "Stats/MythicTags_Stats.h"

void FMythicSkillProgressArray::PostReplicatedReceive(const FFastArraySerializer::FPostReplicatedReceiveParameters&) {
    if (Owner) { Owner->RebuildProgressIndex(); Owner->OnSkillsChanged.Broadcast(); }
}

UMythicSkillComponent::UMythicSkillComponent() {
    PrimaryComponentTick.bCanEverTick = false;
    SetIsReplicatedByDefault(true);
    for (int32 Slot=0; Slot<SlotCount; ++Slot) SlotInputTags.Add(CanonicalSlotInputTag(Slot));
    Progress.Owner = this;
}
void UMythicSkillComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(UMythicSkillComponent, EquippedSkills, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UMythicSkillComponent, UnlockedSlots, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UMythicSkillComponent, Progress, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UMythicSkillComponent, Cooldowns, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UMythicSkillComponent, ModifierCapacity, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UMythicSkillComponent, bStateReady, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UMythicSkillComponent, StateRevision, COND_OwnerOnly);
}
UMythicAbilityCatalog* UMythicSkillComponent::GetCatalog() const {
    const UGameInstance* GI = GetWorld() ? GetWorld()->GetGameInstance() : nullptr;
    return GI ? GI->GetSubsystem<UMythicAbilityCatalog>() : nullptr;
}
bool UMythicSkillComponent::IsCatalogued(const UMythicSkillDefinition* Skill) const {
    const auto* Catalog = GetCatalog();
    return Catalog && Catalog->Contains(Skill);
}
bool UMythicSkillComponent::IsReady() const {
    const auto* Catalog = GetCatalog();
    return bStateReady && !bRestoring && PendingRestoreLoads == 0 && Catalog && Catalog->IsReady();
}
void UMythicSkillComponent::BeginPlay() {
    Super::BeginPlay();
    Progress.Owner = this;
    MaxSlots = UnlockedSlots = SlotCount;
    SlotInputTags.Reset(SlotCount);
    for (int32 Slot=0; Slot<SlotCount; ++Slot) SlotInputTags.Add(CanonicalSlotInputTag(Slot));
    if (auto *State = Cast<APlayerState>(GetOwner())) State->OnPawnSet.AddUniqueDynamic(this, &ThisClass::HandlePawnSet);
    if (GetOwner()->HasAuthority()) {
        SizeSlots();
        if (auto* PS = Cast<AMythicPlayerState>(GetOwner())) {
            if (auto* A = PS->GetAchievementComponent()) A->OnAchievementUnlocked.AddUniqueDynamic(this, &ThisClass::HandlePermanentTag);
            if (auto* N = PS->GetNarrativeState()) N->OnStoryTagEarned.AddUniqueDynamic(this, &ThisClass::HandlePermanentTag);
        }
    }
    if (auto* Catalog = GetCatalog()) {
        Catalog->OnReady.AddUObject(this, &ThisClass::ReconcilePrerequisites);
        if (Catalog->IsReady()) ReconcilePrerequisites();
    }
}
void UMythicSkillComponent::EndPlay(const EEndPlayReason::Type Reason) {
    ++RestoreGeneration;
    if (auto *State = Cast<APlayerState>(GetOwner())) State->OnPawnSet.RemoveDynamic(this, &ThisClass::HandlePawnSet);
    if (auto* Catalog = GetCatalog()) Catalog->OnReady.RemoveAll(this);
    if (auto* PS = Cast<AMythicPlayerState>(GetOwner())) {
        if (auto* A = PS->GetAchievementComponent()) A->OnAchievementUnlocked.RemoveDynamic(this, &ThisClass::HandlePermanentTag);
        if (auto* N = PS->GetNarrativeState()) N->OnStoryTagEarned.RemoveDynamic(this, &ThisClass::HandlePermanentTag);
    }
    CancelWindows();
    Super::EndPlay(Reason);
}
void UMythicSkillComponent::HandlePawnSet(APlayerState *Player, APawn *NewPawn, APawn *OldPawn) {
    if (NewPawn == OldPawn) return;
    CancelWindows();
    if (!NewPawn || !Player->HasAuthority()) return;
    // A press sent before respawn may arrive after possession of the next body.
    for (int32 Slot = 0; Slot < EquippedSkills.Num(); ++Slot) {
        if (auto *Skill = GetSkillInSlot(Slot)) SetSlot(Slot, Skill);
    }
}

void UMythicSkillComponent::SizeSlots() {
    MaxSlots = UnlockedSlots = SlotCount;
    EquippedSkills.SetNum(SlotCount);
    Windows.SetNum(SlotCount);
}
FGameplayTag UMythicSkillComponent::CanonicalSlotInputTag(int32 Slot) {
    switch (Slot) {
    case 0: return INPUT_ACTION_SKILL_Q;
    case 1: return INPUT_ACTION_SKILL_E;
    case 2: return INPUT_ACTION_SKILL_R;
    case 3: return INPUT_ACTION_SKILL_T;
    default: return FGameplayTag();
    }
}
bool UMythicSkillComponent::SetSlot(int32 Slot, UMythicSkillDefinition *Definition) {
    auto *Runtime = Definition ? Definition->RuntimeAbility.Get() : nullptr;
    if (Definition && (!Runtime || Runtime->HasAnyClassFlags(CLASS_Abstract) || !Runtime->IsChildOf(UMythicGA_AbilityWindow::StaticClass()))) return false;
    auto &Entry = EquippedSkills[Slot];
    Entry.Definition = Definition;
    Entry.Runtime = Runtime;
    Entry.Binding = ++NextBinding;
    RefreshWindow(Slot);
    return true;
}

void UMythicSkillComponent::RefreshWindow(int32 Slot) {
    const auto Entry = EquippedSkills[Slot];
    auto *Old = Windows[Slot].Get();
    if (Old && Old->Binding == Entry.Binding && Old->GetClass() == Entry.Runtime && Old->GetSkillDefinition() == Entry.Definition) return;
    Windows[Slot] = nullptr;
    HeldSkills[Slot].Reset();
    if (Old) {
        Old->AbortCast();
        // Finishing a cast can synchronously replace this slot.
        if (EquippedSkills[Slot].Binding != Entry.Binding) return;
    }
    if (!Entry.Definition || !Entry.Runtime || Entry.Runtime.Get() != Entry.Definition->RuntimeAbility.Get()) return;
    auto *Window = NewObject<UMythicGA_AbilityWindow>(this, Entry.Runtime);
    Window->Slot = Slot;
    Window->Binding = Entry.Binding;
    Window->Skill = Entry.Definition;
    Windows[Slot] = Window;
}

void UMythicSkillComponent::OnRep_EquippedSkills() {
    Windows.SetNum(EquippedSkills.Num());
    for (int32 Slot = 0; Slot < EquippedSkills.Num(); ++Slot) RefreshWindow(Slot);
    OnSkillsChanged.Broadcast();
}

TArray<TSoftObjectPtr<UMythicSkillDefinition>> UMythicSkillComponent::GetEquippedSkillsForSave() const {
    if (bHasPendingEquippedRestore) return PendingEquippedSkills;
    TArray<TSoftObjectPtr<UMythicSkillDefinition>> Saved;
    Saved.Reserve(EquippedSkills.Num());
    for (const auto &Entry : EquippedSkills) Saved.Emplace(Entry.Definition.Get());
    return Saved;
}

UMythicGA_AbilityWindow *UMythicSkillComponent::GetWindow(int32 Slot) const {
    return Windows.IsValidIndex(Slot) ? Windows[Slot].Get() : nullptr;
}

int32 UMythicSkillComponent::SlotForInput(FGameplayTag Input) {
    for (int32 Slot = 0; Slot < SlotCount; ++Slot)
        if (CanonicalSlotInputTag(Slot) == Input) return Slot;
    return INDEX_NONE;
}

void UMythicSkillComponent::QueueSkill(int32 Slot) {
    auto *Window = GetWindow(Slot);
    if (!Window || HeldSkills[Slot].IsValid()) return;
    HeldSkills[Slot] = Window;
    PendingPresses.Add(Window);
}

void UMythicSkillComponent::ReleaseSkill(int32 Slot, bool bCanceled) {
    if (Slot < 0 || Slot >= SlotCount) return;
    auto Held = HeldSkills[Slot];
    HeldSkills[Slot].Reset();
    if (bCanceled && Held.IsValid()) {
        PendingPresses.Remove(Held);
        Held->InterruptInput();
    }
}

void UMythicSkillComponent::ProcessSkillInput(bool bBlocked) {
    const bool bJustBlocked = bBlocked && !bInputBlocked;
    bInputBlocked = bBlocked;
    if (bBlocked) {
        if (bJustBlocked || !PendingPresses.IsEmpty()) ClearSkillInput();
        return;
    }
    if (PendingPresses.IsEmpty()) return;
    const uint32 Epoch = InputEpoch;
    const auto Inputs = MoveTemp(PendingPresses);
    for (const auto &Input : Inputs) {
        if (InputEpoch != Epoch) break;
        if (auto *Window = Input.Get(); Window && GetWindow(Window->Slot) == Window) PressSkill(Window->Slot);
    }
}

void UMythicSkillComponent::ClearSkillInput() {
    ++InputEpoch;
    PendingPresses.Reset();
    for (int32 Slot = 0; Slot < SlotCount; ++Slot) {
        HeldSkills[Slot].Reset();
        if (auto *Window = GetWindow(Slot)) Window->InterruptInput();
    }
}

void UMythicSkillComponent::ReportPress(const UMythicGA_AbilityWindow &Window, uint32 Press, EMythicSkillRefusal Reason) {
    if (!OnLocalSkillPress.IsBound() || GetWindow(Window.Slot) != &Window || Window.LastPress != Press) return;
    const auto *Pawn = Window.CurrentPawn();
    if (!Pawn || !Pawn->IsLocallyControlled()) return;
    OnLocalSkillPress.Broadcast(Window.Slot, Window.Skill, Reason);
}

bool UMythicSkillComponent::PressSkill(int32 Slot) {
    auto *Window = GetWindow(Slot);
    auto *Pawn = Window ? Window->CurrentPawn() : nullptr;
    if (!Pawn) return false;
    const bool bServer = GetOwner()->HasAuthority();
    if (!bServer && !Pawn->IsLocallyControlled()) return false;
    // A repeat that never leaves the client cannot supersede the server's answer to the first press.
    if (Window->IsActive() && (!Window->bAcceptRecast || Window->bEnding)) {
        ReportPress(*Window, Window->LastPress, EMythicSkillRefusal::AlreadyActive);
        return false;
    }
    uint32 Press = ++Window->LastPress;
    if (!Press) Press = ++Window->LastPress;
    if (!Window->IsActive()) {
        const uint32 Epoch = InputEpoch;
        const auto Reason = Window->StartCast(Press, nullptr);
        // An immediate rejection at release already replied through FinishCast.
        if (InputEpoch == Epoch && (Reason != EMythicSkillRefusal::None || Window->ActivePress == Press)) {
            ReportPress(*Window, Press, Reason);
        }
        return Reason == EMythicSkillRefusal::None;
    }
    if (!bServer) ServerPressSkill(Slot, Window->Binding, Press, Window->ActivePress, {});
    else if (Window->IsWindowAuthority()) Window->DispatchSignal(TEXT("Recast"), {});
    ReportPress(*Window, Press, EMythicSkillRefusal::None);
    return true;
}

void UMythicSkillComponent::ServerPressSkill_Implementation(uint8 Slot, uint32 Binding, uint32 Press, uint32 Recast,
                                                            const FMythicAbilityIntentTargetData &Intent) {
    auto *Window = GetWindow(Slot);
    if (!Window || Window->Binding != Binding || !Press) {
        ClientFinishSkill(Slot, Binding, Press, true, EMythicSkillRefusal::None);
        return;
    }
    if (int32(Press - Window->LastPress) <= 0) return;
    Window->LastPress = Press;
    if (Recast) {
        if (Window->ActivePress == Recast && Window->bAcceptRecast && Window->IsWindowAuthority() && !Window->bEnding)
            Window->DispatchSignal(TEXT("Recast"), {});
        return;
    }
    const auto Reason = Window->StartCast(Press, &Intent);
    if (Reason != EMythicSkillRefusal::None) ClientFinishSkill(Slot, Binding, Press, true, Reason);
}

void UMythicSkillComponent::ServerCancelSkill_Implementation(uint8 Slot, uint32 Binding, uint32 Press) {
    auto *Window = GetWindow(Slot);
    if (Window && Window->Binding == Binding && Window->ActivePress == Press) Window->AbortCast();
}

void UMythicSkillComponent::ClientFinishSkill_Implementation(uint8 Slot, uint32 Binding, uint32 Press, bool bCancelled,
                                                               EMythicSkillRefusal Reason) {
    auto *Window = GetWindow(Slot);
    if (Window && Window->Binding == Binding && Window->ActivePress == Press) Window->FinishCast(bCancelled, Reason);
}

void UMythicSkillComponent::CancelWindows(bool bOnlyBeforeCommit) {
    if (!bOnlyBeforeCommit) {
        ++InputEpoch;
        PendingPresses.Reset();
        for (auto &Held : HeldSkills) Held.Reset();
    }
    for (int32 Slot = 0; Slot < Windows.Num(); ++Slot) {
        auto *Window = GetWindow(Slot);
        if (Window && (!bOnlyBeforeCommit || Window->IsAwaitingCommit())) Window->AbortCast();
    }
}

FGameplayTag UMythicSkillComponent::GetSlotInputTag(int32 Slot) const { return CanonicalSlotInputTag(Slot); }
bool UMythicSkillComponent::IsSlotUnlocked(int32 Slot) const { return Slot >= 0 && Slot < GetUnlockedSlots(); }
int32 UMythicSkillComponent::FindEquippedSlot(const UMythicSkillDefinition *Skill) const {
    if (!Skill) return INDEX_NONE;
    return EquippedSkills.IndexOfByPredicate([Skill](const FMythicEquippedSkill &Entry) {
        return Entry.Definition == Skill;
    });
}

UMythicSkillDefinition* UMythicSkillComponent::GetSkillInSlot(int32 Slot) const { return EquippedSkills.IsValidIndex(Slot) ? EquippedSkills[Slot].Definition.Get() : nullptr; }
bool UMythicSkillComponent::HasPermanentPrerequisite(const UMythicSkillDefinition* Skill) const {
    return Skill && HasPermanentFact(Skill->RequiredTag);
}
bool UMythicSkillComponent::HasPermanentFact(FGameplayTag Tag) const {
    if (!Tag.IsValid()) return false;
    if (const auto* PS = Cast<AMythicPlayerState>(GetOwner())) {
        if (auto* A = PS->GetAchievementComponent(); A && A->IsAchievementUnlocked(Tag)) return true;
        if (auto* U = PS->GetUnlockComponent(); U && U->HasUnlockTag(Tag)) return true;
        if (auto* N = PS->GetNarrativeState(); N && N->HasStoryTag(Tag)) return true;
    }
    return false;
}
bool UMythicSkillComponent::IsSkillUnlocked(const UMythicSkillDefinition* Skill) const {
    if (!IsCatalogued(Skill)) return false;
    const auto* Entry = FindProgress(FSoftObjectPath(Skill));
    return Entry && Entry->bLearned;
}
void UMythicSkillComponent::ReconcilePrerequisites() {
    auto* Catalog = GetCatalog();
    if (!Catalog || !Catalog->IsReady()) return;
    PrerequisiteIndex.Reset();
    RefinementPrerequisiteTags.Reset();
    bool bChanged = false;
    for (const auto& Skill : Catalog->GetDefinitions()) {
        for (const auto& Modifier:Skill->Modifiers) if (Modifier.RequiredUnlockTag.IsValid()) RefinementPrerequisiteTags.Add(Modifier.RequiredUnlockTag);
        if (Skill->Acquisition == EMythicAbilityAcquisition::Prerequisite)
            PrerequisiteIndex.FindOrAdd(Skill->RequiredTag).Add(Skill);
        if (GetOwner()->HasAuthority() && !bRestoring && !IsSkillUnlocked(Skill)
            && (Skill->Acquisition == EMythicAbilityAcquisition::Starter
                || (Skill->Acquisition == EMythicAbilityAcquisition::Prerequisite && HasPermanentPrerequisite(Skill))))
            bChanged |= LearnSkill(Skill, false);
    }
    if (bChanged || (GetOwner()->HasAuthority() && !bRestoring && !bStateReady && PendingRestoreLoads==0)) Changed(); else OnSkillsChanged.Broadcast();
}
void UMythicSkillComponent::HandlePermanentTag(FGameplayTag Tag) {
    if (!GetOwner()->HasAuthority() || bRestoring) return;
    FGameplayTagContainer Parents = Tag.GetSingleTagContainer().GetGameplayTagParents();
    bool bChanged = false;
    for (auto Parent:Parents) bChanged |= RefinementPrerequisiteTags.Contains(Parent);
    for (const FGameplayTag& Parent : Parents) if (const auto* Entries = PrerequisiteIndex.Find(Parent))
        for (const auto& Skill : *Entries) if (Skill.IsValid() && !IsSkillUnlocked(Skill.Get()) && HasPermanentPrerequisite(Skill.Get()))
            bChanged |= LearnSkill(Skill.Get(), false);
    if (bChanged) Changed();
}
bool UMythicSkillComponent::LearnSkill(UMythicSkillDefinition* Skill, bool bNotify) {
    if (!GetOwner() || !GetOwner()->HasAuthority() || !IsCatalogued(Skill)) return false;
    auto& Entry = FindOrAddProgress(Skill);
    if (Entry.bLearned) return true;
    Entry.bLearned = true;
    MarkProgress(FSoftObjectPath(Skill));
    if (bNotify) Changed();
    return true;
}
bool UMythicSkillComponent::AcceptRewardSkill(UMythicSkillDefinition* Skill) {
    auto* Catalog=GetCatalog();
    if (!GetOwner() || !GetOwner()->HasAuthority() || !Catalog || !Skill) return false;
    if (Catalog->IsReady()) return LearnSkill(Skill);
    if (!Catalog->IsConfigured(Skill)) return false;
    if (auto* Staged=UnavailableProgress.FindByPredicate([&](const auto& Row) { return Row.Skill.ToSoftObjectPath()==FSoftObjectPath(Skill); })) {
        if (!Staged->bLearned) { Staged->bLearned=true; Changed(); }
        return true;
    }
    auto& Entry=FindOrAddProgress(Skill);
    if (!Entry.bLearned) { Entry.bLearned=true; MarkProgress(FSoftObjectPath(Skill)); Changed(); }
    return true;
}
void UMythicSkillComponent::Changed() {
    if (GetOwner() && GetOwner()->HasAuthority()) bStateReady=!bRestoring && PendingRestoreLoads==0 && GetCatalog() && GetCatalog()->IsReady();
    if (bRestoring) return;
    ++StateRevision;
    OnSkillsChanged.Broadcast();
    if (GetOwner()) GetOwner()->ForceNetUpdate();
}
void UMythicSkillComponent::OnRep_Skills() { OnSkillsChanged.Broadcast(); }
void UMythicSkillComponent::RebuildProgressIndex() {
    ProgressIndex.Reset();
    for (int32 i = 0; i < Progress.Items.Num(); ++i) ProgressIndex.Add(Progress.Items[i].Data.Skill.ToSoftObjectPath(), i);
}
FMythicSkillProgress* UMythicSkillComponent::FindProgress(const FSoftObjectPath& Path) {
    const int32* Index = ProgressIndex.Find(Path);
    return Index && Progress.Items.IsValidIndex(*Index) ? &Progress.Items[*Index].Data : nullptr;
}
const FMythicSkillProgress* UMythicSkillComponent::FindProgress(const FSoftObjectPath& Path) const { return const_cast<ThisClass*>(this)->FindProgress(Path); }
FMythicSkillProgress& UMythicSkillComponent::FindOrAddProgress(UMythicSkillDefinition* Skill) {
    const FSoftObjectPath Path(Skill);
    if (auto* Existing = FindProgress(Path)) return *Existing;
    const int32 Index = Progress.Items.AddDefaulted();
    auto& Item = Progress.Items[Index];
    Item.Data.Skill = Skill;
    ProgressIndex.Add(Path, Index);
    Progress.MarkItemDirty(Item);
    return Item.Data;
}
void UMythicSkillComponent::MarkProgress(const FSoftObjectPath& Path) {
    if (const int32* Index = ProgressIndex.Find(Path)) Progress.MarkItemDirty(Progress.Items[*Index]);
}
TArray<FMythicSkillProgress> UMythicSkillComponent::GetSkillProgress() const {
    TArray<FMythicSkillProgress> Result = UnavailableProgress;
    Result.Reserve(Result.Num() + Progress.Items.Num());
    for (const auto& Item : Progress.Items) Result.Add(Item.Data);
    return Result;
}
void UMythicSkillComponent::GrantSlot() {
    // Preserve legacy unlock receipts without changing the four-socket baseline.
    if (!GetOwner() || !GetOwner()->HasAuthority() || UnlockedSlots == SlotCount) return;
    UnlockedSlots = SlotCount; Changed();
}
int32 UMythicSkillComponent::GetModifierCapacity() const { return FMath::Clamp(ModifierCapacity, FMath::Clamp(BaseModifierCapacity,1,8), FMath::Clamp(MaxModifierCapacity,1,8)); }
void UMythicSkillComponent::GrantModifierCapacity() {
    if (!GetOwner() || !GetOwner()->HasAuthority() || GetModifierCapacity() >= FMath::Clamp(MaxModifierCapacity,1,8)) return;
    ModifierCapacity = GetModifierCapacity() + 1; Changed();
}
int32 UMythicSkillComponent::PointCostOf(const UMythicSkillDefinition* Skill, int32 Index) { return Skill && Skill->Modifiers.IsValidIndex(Index) ? FMath::Clamp(Skill->Modifiers[Index].PointCost,1,50) : 0; }
int32 UMythicSkillComponent::GetMaxSkillLevel(const UMythicSkillDefinition* Skill) const {
    if (!Skill) return 0;
    if (Skill->bUseLegacyModifierProgression) return FMath::Clamp(Skill->Modifiers.Num(),1,FMath::Clamp(MaxSkillLevel,1,50));
    return Skill->bHasMasteryTrack ? FMath::Clamp(Skill->MasteryUseThresholds.Num()+1,1,50) : 1;
}
int32 UMythicSkillComponent::GetSkillLevel(const UMythicSkillDefinition* Skill) const {
    const auto* Entry = Skill ? FindProgress(FSoftObjectPath(Skill)) : nullptr;
    return Skill ? FMath::Clamp(Entry ? Entry->Level : 1,1,GetMaxSkillLevel(Skill)) : 0;
}
int32 UMythicSkillComponent::GetSkillUses(const UMythicSkillDefinition* Skill) const {
    const auto* Entry = Skill ? FindProgress(FSoftObjectPath(Skill)) : nullptr;
    return Entry ? FMath::Max(Entry->Uses,0) : 0;
}
int32 UMythicSkillComponent::GetUsesForNextLevel(const UMythicSkillDefinition* Skill) const {
    if (!Skill || GetSkillLevel(Skill) >= GetMaxSkillLevel(Skill)) return 0;
    TArray<int32> Thresholds; float Growth; ResolveUseLadder(Skill,Thresholds,Growth);
    const int64 Needed = UsesToReachLevel(Thresholds,Growth,GetSkillLevel(Skill)+1);
    return Needed >= MAX_int32 ? 0 : static_cast<int32>(Needed);
}
TArray<int32> UMythicSkillComponent::GetActiveModifiers(const UMythicSkillDefinition* Skill) const {
    TArray<int32> Result;
    if (const auto* Entry = Skill ? FindProgress(FSoftObjectPath(Skill)) : nullptr)
        for (FName Id : Entry->ActiveModifierIds) { const int32 Index = Skill->FindModifier(Id); if (Index != INDEX_NONE) Result.Add(Index); }
    return Result;
}
bool UMythicSkillComponent::IsModifierActive(const UMythicSkillDefinition* Skill, int32 Index) const {
    const auto* Entry = Skill ? FindProgress(FSoftObjectPath(Skill)) : nullptr;
    return Entry && Skill->Modifiers.IsValidIndex(Index) && Entry->ActiveModifierIds.Contains(Skill->Modifiers[Index].ModifierId);
}
int32 UMythicSkillComponent::GetGrantedPoints(const UMythicSkillDefinition* Skill) const { return Skill && Skill->bUseLegacyModifierProgression ? GetSkillLevel(Skill) : 0; }
int32 UMythicSkillComponent::GetSpentPoints(const UMythicSkillDefinition* Skill) const {
    int32 Spent = 0; for (int32 Index : GetActiveModifiers(Skill)) Spent += PointCostOf(Skill,Index); return Spent;
}
int32 UMythicSkillComponent::GetAvailablePoints(const UMythicSkillDefinition* Skill) const { return FMath::Max(0,GetGrantedPoints(Skill)-GetSpentPoints(Skill)); }
FGameplayTagContainer UMythicSkillComponent::GetEffectiveClassification(const UMythicSkillDefinition* Skill) const {
    FGameplayTagContainer Result = Skill ? Skill->ClassificationTags : FGameplayTagContainer();
    for (int32 Index : GetActiveModifiers(Skill)) {
        Result.RemoveTags(Skill->Modifiers[Index].RemoveClassificationTags);
        Result.AppendTags(Skill->Modifiers[Index].AddClassificationTags);
    }
    return Result;
}
void UMythicSkillComponent::ResolveUseLadder(const UMythicSkillDefinition* Skill,TArray<int32> &OutThresholds, float &OutTailGrowth) {
    OutThresholds.Reset();
    OutTailGrowth = 1.0f;
    if (Skill && !Skill->bUseLegacyModifierProgression) {
        if (Skill->bHasMasteryTrack) OutThresholds=Skill->MasteryUseThresholds;
        return;
    }
    if (const UMythicValuesSettings *Settings = GetDefault<UMythicValuesSettings>()) {
        OutThresholds = Settings->SkillLevelUseThresholds;
        OutTailGrowth = Settings->SkillLevelUseTailGrowth;
    }
}

int64 UMythicSkillComponent::UsesToReachLevel(const TArray<int32> &Thresholds, float TailGrowth, int32 Level) {
    if (Level <= 1) {
        return 0;
    }
    if (Thresholds.Num() == 0) {
        return TNumericLimits<int64>::Max();
    }

    const double Growth = FMath::Clamp(static_cast<double>(TailGrowth), 1.0, 100.0);
    int64 Running = 0;
    for (int32 Step = 0; Step < Level - 1; Step++) {
        // +1 every rung whatever the table says, so a row authored flat or backwards still costs practice.
        const double Grown = FMath::Min(Running * Growth, static_cast<double>(MAX_int32));
        Running = Thresholds.IsValidIndex(Step)
                      ? FMath::Max<int64>(Running + 1, Thresholds[Step])
                      : FMath::Max<int64>(Running + 1, static_cast<int64>(FMath::CeilToDouble(Grown)));
    }
    return Running;
}

int32 UMythicSkillComponent::LevelFromUses(const TArray<int32> &Thresholds, float TailGrowth, int32 Ceiling, int64 Uses) {
    const int32 Top = FMath::Max(Ceiling, 1);
    int32 Level = 1;
    while (Level < Top && Uses >= UsesToReachLevel(Thresholds, TailGrowth, Level + 1)) {
        Level++;
    }
    return Level;
}

UMythicStatLedgerComponent *UMythicSkillComponent::ResolveStatLedger() const {
    const AMythicPlayerState *PS = Cast<AMythicPlayerState>(GetOwner());
    return PS ? PS->GetStatLedgerComponent() : nullptr;
}


void UMythicSkillComponent::RecordSkillUse(UMythicSkillDefinition* Skill) {
    if (!GetOwner() || !GetOwner()->HasAuthority() || !IsSkillUnlocked(Skill)) return;
    TArray<int32> Thresholds; float Growth; ResolveUseLadder(Skill,Thresholds,Growth);
    auto& Entry = FindOrAddProgress(Skill);
    Entry.Uses = static_cast<int32>(FMath::Min<int64>(static_cast<int64>(Entry.Uses)+1,MAX_int32));
    Entry.Level = FMath::Max(Entry.Level,LevelFromUses(Thresholds,Growth,GetMaxSkillLevel(Skill),Entry.Uses));
    MarkProgress(FSoftObjectPath(Skill));
    if (auto* Ledger = ResolveStatLedger()) Ledger->RecordStat(STAT_SKILL_USED);
    Changed();
}
void UMythicSkillComponent::GrantSkillLevel(UMythicSkillDefinition* Skill, int32 Levels) {
    if (!GetOwner() || !GetOwner()->HasAuthority() || Levels <= 0 || !IsSkillUnlocked(Skill)) return;
    auto& Entry = FindOrAddProgress(Skill);
    Entry.Level = static_cast<int32>(FMath::Min<int64>(static_cast<int64>(Entry.Level)+Levels,GetMaxSkillLevel(Skill)));
    TArray<int32> Thresholds; float Growth; ResolveUseLadder(Skill,Thresholds,Growth);
    const int64 Uses = UsesToReachLevel(Thresholds,Growth,Entry.Level);
    if (Uses < TNumericLimits<int64>::Max()) Entry.Uses = FMath::Max(Entry.Uses,static_cast<int32>(FMath::Min<int64>(Uses,MAX_int32)));
    MarkProgress(FSoftObjectPath(Skill)); Changed();
}
bool UMythicSkillComponent::IsActive(const UMythicSkillDefinition *Skill) const {
    if (!Skill) return false;
    for (const auto &Window : Windows)
        if (Window && Window->GetSkillDefinition() == Skill && Window->IsActive()) return true;
    return false;
}
EMythicAbilityResult UMythicSkillComponent::Preflight(EMythicAbilityAction Action,int32 Slot,const UMythicSkillDefinition* Skill,FName ModifierId,bool bActive) const {
    if (Action!=EMythicAbilityAction::Equip && Action!=EMythicAbilityAction::Unequip && Action!=EMythicAbilityAction::Modifier &&
        Action!=EMythicAbilityAction::Move) return EMythicAbilityResult::InvalidAbility;
    if (!IsReady()) return EMythicAbilityResult::NotReady;
    if (Action != EMythicAbilityAction::Modifier) {
        if (Slot < 0 || Slot >= SlotCount) return EMythicAbilityResult::InvalidSlot;
        if (!IsSlotUnlocked(Slot)) return EMythicAbilityResult::LockedSlot;
        if (!GetSlotInputTag(0).IsValid() || !GetSlotInputTag(1).IsValid() || GetSlotInputTag(0) == GetSlotInputTag(1)) return EMythicAbilityResult::MissingInput;
        if (IsActive(GetSkillInSlot(Slot))) return EMythicAbilityResult::ActiveAbility;
        if (Action == EMythicAbilityAction::Unequip) return EMythicAbilityResult::Success;
    }
    if (!IsCatalogued(Skill) || !Skill->HasPayload()) return EMythicAbilityResult::InvalidAbility;
    if (!IsSkillUnlocked(Skill)) return EMythicAbilityResult::LockedAbility;
    if (IsActive(Skill)) return EMythicAbilityResult::ActiveAbility;
    if (Action == EMythicAbilityAction::Equip || Action == EMythicAbilityAction::Move) {
        const int32 From = FindEquippedSlot(Skill);
        if (Action == EMythicAbilityAction::Equip) {
            return From != INDEX_NONE && From != Slot ? EMythicAbilityResult::EquippedElsewhere : EMythicAbilityResult::Success;
        }
        if (From == INDEX_NONE || From == Slot) return EMythicAbilityResult::InvalidSlot;
        if (!IsSlotUnlocked(From)) return EMythicAbilityResult::LockedSlot;
        if (!GetSlotInputTag(From).IsValid() || !GetSlotInputTag(Slot).IsValid() || GetSlotInputTag(From) == GetSlotInputTag(Slot)) {
            return EMythicAbilityResult::MissingInput;
        }
        return EMythicAbilityResult::Success;
    }
    const int32 Index = Skill->FindModifier(ModifierId);
    if (Index == INDEX_NONE || !Skill->Modifiers[Index].HasEffect()) return EMythicAbilityResult::InvalidModifier;
    if (!bActive || IsModifierActive(Skill,Index)) return EMythicAbilityResult::Success;
    const auto& Modifier = Skill->Modifiers[Index];
    if (Modifier.RequiredUnlockTag.IsValid() && !HasPermanentFact(Modifier.RequiredUnlockTag)) return EMythicAbilityResult::LockedAbility;
    for (int32 Active : GetActiveModifiers(Skill))
        if (!Modifier.ExclusiveBehaviorGroup.IsNone() && Skill->Modifiers[Active].ExclusiveBehaviorGroup == Modifier.ExclusiveBehaviorGroup)
            return EMythicAbilityResult::IncompatibleModifier;
    if (Skill->bUseLegacyModifierProgression) {
        if (GetActiveModifiers(Skill).Num() >= GetModifierCapacity()) return EMythicAbilityResult::Capacity;
        if (PointCostOf(Skill,Index) > GetAvailablePoints(Skill)) return EMythicAbilityResult::Points;
    } else if (Skill->RefinementSelectionLimit>0 && GetActiveModifiers(Skill).Num()>=Skill->RefinementSelectionLimit) return EMythicAbilityResult::Capacity;
    return EMythicAbilityResult::Success;
}
EMythicAbilityResult UMythicSkillComponent::ExecuteAction(EMythicAbilityAction Action,int32 Slot,UMythicSkillDefinition* Skill,FName ModifierId,bool bActive) {
    const auto Result = Preflight(Action,Slot,Skill,ModifierId,bActive);
    if (Result != EMythicAbilityResult::Success) return Result;
    SizeSlots();
    if (Action == EMythicAbilityAction::Modifier) {
        auto& Entry = FindOrAddProgress(Skill);
        const bool Had = Entry.ActiveModifierIds.Contains(ModifierId);
        if (Had == bActive) return Result;
        if (bActive) Entry.ActiveModifierIds.Add(ModifierId); else Entry.ActiveModifierIds.Remove(ModifierId);
        MarkProgress(FSoftObjectPath(Skill));
    } else if (Action == EMythicAbilityAction::Move) {
        const int32 From = FindEquippedSlot(Skill);
        // Invalidate pending loads and held presses on both keys before either window can call back.
        ++SlotRequestSerial[From];
        EquippedSkills.Swap(From, Slot);
        EquippedSkills[From].Binding = ++NextBinding;
        EquippedSkills[Slot].Binding = ++NextBinding;
        RefreshWindow(From);
        RefreshWindow(Slot);
    } else {
        auto *Replacement = Action == EMythicAbilityAction::Equip ? Skill : nullptr;
        if (GetSkillInSlot(Slot) == Replacement) return Result;
        if (!SetSlot(Slot, Replacement)) return EMythicAbilityResult::GrantFailed;
    }
    Changed(); return Result;
}
void UMythicSkillComponent::ServerRequestAbilityAction_Implementation(FGuid Id, EMythicAbilityAction Action, int32 Slot,
    UMythicSkillDefinition *Skill, FName ModifierId, bool bActive, int32 ExpectedRevision) {
    if (!GetOwner() || !GetOwner()->HasAuthority()) return;
    if (Action == EMythicAbilityAction::Move && ExpectedRevision != StateRevision) {
        ClientAbilityActionResult(Id, EMythicAbilityResult::NotReady, StateRevision);
        return;
    }
    const auto Result = Preflight(Action,Slot,Skill,ModifierId,bActive);
    if (Result != EMythicAbilityResult::Success) { ClientAbilityActionResult(Id,Result,StateRevision); return; }
    if (Action != EMythicAbilityAction::Modifier) ++SlotRequestSerial[Slot];
    if (Action == EMythicAbilityAction::Equip && !Skill->RuntimeAbility.IsNull() && !Skill->RuntimeAbility.IsValid()) {
        UMythicAssetManager::LoadAsync(this, Skill->RuntimeAbility,
            [this, Id, Slot, Skill, Serial = SlotRequestSerial[Slot], Generation = RestoreGeneration](TSubclassOf<UMythicGA_AbilityWindow>) {
                const bool bCurrent = Generation == RestoreGeneration && Serial == SlotRequestSerial[Slot];
                const auto Reply = bCurrent ? ExecuteAction(EMythicAbilityAction::Equip, Slot, Skill, NAME_None, false)
                                            : EMythicAbilityResult::NotReady;
                ClientAbilityActionResult(Id, Reply, StateRevision);
            });
        return;
    }
    ClientAbilityActionResult(Id,ExecuteAction(Action,Slot,Skill,ModifierId,bActive),StateRevision);
}
void UMythicSkillComponent::ServerEquipSkill_Implementation(int32 Slot,UMythicSkillDefinition* Skill) { ServerRequestAbilityAction(FGuid::NewGuid(),EMythicAbilityAction::Equip,Slot,Skill,NAME_None,false, StateRevision); }
void UMythicSkillComponent::ServerUnequipSkill_Implementation(int32 Slot) { ServerRequestAbilityAction(FGuid::NewGuid(),EMythicAbilityAction::Unequip,Slot,nullptr,NAME_None,false, StateRevision); }
void UMythicSkillComponent::ServerSetModifierActive_Implementation(UMythicSkillDefinition* Skill,int32 Index,bool bActive) {
    ServerRequestAbilityAction(FGuid::NewGuid(),EMythicAbilityAction::Modifier,INDEX_NONE,Skill,Skill && Skill->Modifiers.IsValidIndex(Index) ? Skill->Modifiers[Index].ModifierId : NAME_None,bActive, StateRevision);
}
void UMythicSkillComponent::ClientAbilityActionResult_Implementation(FGuid Id,EMythicAbilityResult Result,int32 Revision) { OnActionResult.Broadcast(Id,Result,Revision); }

void UMythicSkillComponent::SetRestoring(bool bValue) {
    if (!GetOwner() || !GetOwner()->HasAuthority()) return;
    bRestoring = bValue; bStateReady = !bValue && PendingRestoreLoads==0 && GetCatalog() && GetCatalog()->IsReady();
    GetOwner()->ForceNetUpdate();
    if (!bValue) { ReconcilePrerequisites(); Changed(); }
}
void UMythicSkillComponent::DeferCatalogueRestore() {
    auto* Catalog=GetCatalog();
    if (!Catalog || Catalog->IsReady() || PendingCatalogueReadyHandle.IsValid()) return;
    ++PendingRestoreLoads; bStateReady=false;
    // The callback unregisters itself. A member binding keeps its execution independent of
    // the delegate storage, which Remove may destroy before restoration completes.
    PendingCatalogueReadyHandle=Catalog->OnReady.AddUObject(this,&ThisClass::HandleDeferredCatalogueReady);
}
void UMythicSkillComponent::HandleDeferredCatalogueReady() {
    if (auto* Ready=GetCatalog()) Ready->OnReady.Remove(PendingCatalogueReadyHandle);
    PendingCatalogueReadyHandle.Reset();
    if (const auto *Ready = GetCatalog()) {
        for (auto &Row : Cooldowns.Items) {
            if (Row.Source.IsNull() || Row.Group.IsValid()) continue;
            const auto *Skill = Ready->Find(Row.Source);
            if (Skill && Skill->HasTimedCooldown()) {
                Row.Group = Skill->CooldownTag;
                Cooldowns.MarkItemDirty(Row);
            }
        }
    }
    // A restored slot must see the saved level and modifiers on its first cast.
    if (bPendingProgressMaterialization) { bPendingProgressMaterialization=false; RestoreSkillProgress({},ModifierCapacity); }
    if (bHasPendingEquippedRestore) RestoreSkills(MoveTemp(PendingEquippedSkills));
    --PendingRestoreLoads; Changed();
}
void UMythicSkillComponent::RestoreSkillProgress(const TArray<FMythicSkillProgress>& Saved,int32 Capacity) {
    if (!GetOwner() || !GetOwner()->HasAuthority()) return;
    auto* Catalog = GetCatalog();
    const bool bCataloguePending=Catalog && !Catalog->IsReady();
    if (bCataloguePending) { bPendingProgressMaterialization=true; DeferCatalogueRestore(); }
    ModifierCapacity = FMath::Clamp(Capacity,FMath::Clamp(BaseModifierCapacity,1,8),FMath::Clamp(MaxModifierCapacity,1,8));
    TArray<FMythicSkillProgress> Combined = Saved;
    // Reward replay and a repeated load cannot revoke an ownership already accepted by the server.
    for (auto Current:GetSkillProgress()) {
        if (Saved.ContainsByPredicate([&Current](const auto& Row){ return Row.Skill==Current.Skill; })) Current.ActiveModifierIds.Reset();
        Combined.Add(Current);
    }
    Progress.Items.Reset(); ProgressIndex.Reset(); UnavailableProgress.Reset();
    for (const auto& Row : Combined) {
        if (Row.Skill.IsNull()) continue;
        UMythicSkillDefinition* Skill = Catalog && !bCataloguePending ? Catalog->Find(Row.Skill.ToSoftObjectPath()) : nullptr;
        if (!Skill) {
            auto* Existing = UnavailableProgress.FindByPredicate([&Row](const auto& E){ return E.Skill == Row.Skill; });
            if (!Existing) UnavailableProgress.Add(Row);
            else { Existing->bLearned |= Row.bLearned; Existing->Uses = FMath::Max(Existing->Uses,Row.Uses); Existing->Level = FMath::Max(Existing->Level,Row.Level); }
            continue;
        }
        auto& Entry = FindOrAddProgress(Skill);
        Entry.bLearned |= Row.bLearned;
        Entry.Uses = FMath::Max(Entry.Uses,FMath::Max(0,Row.Uses));
        TArray<int32> Thresholds; float Growth; ResolveUseLadder(Skill,Thresholds,Growth);
        Entry.Level = FMath::Clamp(FMath::Max3(Entry.Level,Row.Level,LevelFromUses(Thresholds,Growth,GetMaxSkillLevel(Skill),Entry.Uses)),1,Skill->bUseLegacyModifierProgression ? GetMaxSkillLevel(Skill) : 50);
        int32 Budget = Entry.Level;
        for (FName Id : Entry.ActiveModifierIds) Budget -= PointCostOf(Skill,Skill->FindModifier(Id));
        for (FName Id : Row.ActiveModifierIds) {
            int32 Index = Skill->FindModifier(Id);
            if (Index == INDEX_NONE || Entry.ActiveModifierIds.Contains(Id) || !Skill->Modifiers[Index].HasEffect()) continue;
            const auto& M = Skill->Modifiers[Index];
            bool Conflict = false;
            for (FName ActiveId : Entry.ActiveModifierIds) {
                const int32 ActiveIndex = Skill->FindModifier(ActiveId);
                Conflict |= ActiveIndex != INDEX_NONE && !M.ExclusiveBehaviorGroup.IsNone() && M.ExclusiveBehaviorGroup == Skill->Modifiers[ActiveIndex].ExclusiveBehaviorGroup;
            }
            const int32 Cost = PointCostOf(Skill,Index);
            const bool Eligible=!M.RequiredUnlockTag.IsValid() || HasPermanentFact(M.RequiredUnlockTag);
            const bool HasCapacity=Skill->bUseLegacyModifierProgression ? Entry.ActiveModifierIds.Num()<GetModifierCapacity() && Cost<=Budget
                : Skill->RefinementSelectionLimit==0 || Entry.ActiveModifierIds.Num()<Skill->RefinementSelectionLimit;
            if (!Conflict && Eligible && HasCapacity) { Entry.ActiveModifierIds.Add(Id); Budget-=Cost; }
        }
        MarkProgress(FSoftObjectPath(Skill));
    }
    Progress.MarkArrayDirty(); Changed();
}
void UMythicSkillComponent::RestoreSkills(TArray<TSoftObjectPtr<UMythicSkillDefinition>> Saved) {
    if (!GetOwner() || !GetOwner()->HasAuthority()) return;
    PendingEquippedSkills = MoveTemp(Saved);
    PendingEquippedSkills.SetNum(SlotCount, EAllowShrinking::No);
    bHasPendingEquippedRestore = true;
    auto* Catalog = GetCatalog();
    if (Catalog && !Catalog->IsReady()) {
        UnlockedSlots=SlotCount; bStateReady=false;
        DeferCatalogueRestore();
        return;
    }
    const uint32 Serial = ++RestoreGeneration;
    UnlockedSlots = SlotCount; SizeSlots();
    for (int32 i = 0; i < SlotCount; ++i) {
        SetSlot(i, nullptr);
        if (Serial != RestoreGeneration) return;
    }
    TArray<FSoftObjectPath> Classes;
    TArray<TObjectPtr<UMythicSkillDefinition>> Definitions;
    Definitions.SetNum(SlotCount);
    for (int32 i = 0; i < SlotCount; ++i) {
        auto* Skill = Catalog ? Catalog->Find(PendingEquippedSkills[i].ToSoftObjectPath()) : nullptr;
        if (!Skill || !IsSkillUnlocked(Skill) || !Skill->HasPayload() || !GetSlotInputTag(i).IsValid() || Definitions.Contains(Skill)) continue;
        Definitions[i]=Skill;
        if (!Skill->RuntimeAbility.IsNull()) Classes.AddUnique(Skill->RuntimeAbility.ToSoftObjectPath());
    }
    ++PendingRestoreLoads;
    bStateReady=false;
    UMythicAssetManager::LoadAsync(this,Classes,[this, Definitions = MoveTemp(Definitions), Serial](const TArray<UObject*>&) {
        --PendingRestoreLoads;
        if (Serial != RestoreGeneration) { Changed(); return; }
        for (int32 i=0;i<SlotCount;++i) if (Definitions[i]) SetSlot(i, Definitions[i]);
        PendingEquippedSkills.Reset(); bHasPendingEquippedRestore=false;
        Changed();
    });
}

FMassAbilityCooldown FMythicSkillCooldownArray::Read(FGameplayTag Group) const {
    if (Group.IsValid()) for (const auto &Row : Items) if (Row.Group == Group) return Row.Timer;
    return {};
}

FMassAbilityCooldown FMythicSkillCooldownArray::ReadSource(const FSoftObjectPath &Source) const {
    for (const auto &Row : Items) if (!Row.Group.IsValid() && Row.Source == Source) return Row.Timer;
    return {};
}

bool FMythicSkillCooldownArray::Extend(FGameplayTag Group, const FSoftObjectPath &Source, FTimespan Now, float Seconds, float Duration) {
    FTimespan Delay, Original;
    if ((!Group.IsValid() && Source.IsNull()) || !FMassAbilityAmount::ReadTime(Seconds, Delay)
        || !FMassAbilityAmount::ReadTime(Duration, Original)) return false;

    FMassAbilityCooldown Timer;
    if (!Timer.Extend(Now, Delay, Original)) return false;
    Record(Group, Source, Now, Timer);
    return true;
}

void FMythicSkillCooldownArray::Record(FGameplayTag Group, const FSoftObjectPath &Source, FTimespan Now,
                                        const FMassAbilityCooldown &Timer, bool bRestart) {
    if (Items.RemoveAllSwap([&](const FMythicSkillCooldown &Row) {
        return Row.Timer.GetDeadline() <= Now || (bRestart && !Row.Group.IsValid() && Row.Source == Source);
    }, EAllowShrinking::No)) MarkArrayDirty();
    if (Timer.GetDeadline() <= Now) return;
    auto *Existing = Items.FindByPredicate([&](const FMythicSkillCooldown &Row) {
        return Group.IsValid() ? Row.Group == Group : !Row.Group.IsValid() && Row.Source == Source;
    });
    if (Existing && Existing->Timer.GetDeadline() >= Timer.GetDeadline()) return;
    auto &Row = Existing ? *Existing : Items.AddDefaulted_GetRef();
    Row.Source = Source;
    Row.Group = Group;
    Row.Timer = Timer;
    if (!Group.IsValid()) return;
    MarkItemDirty(Row);
    OnChanged.Broadcast();
}

bool UMythicSkillComponent::RestartSourceCooldown(const FSoftObjectPath &Source, float Seconds, FMassAbilityCooldown &Timer) {
    if (!GetOwner() || !GetOwner()->HasAuthority() || Source.IsNull()) return false;
    const auto Now = FTimespan::FromSeconds(UMythicClockSubsystem::ServerSeconds(*GetWorld()));
    FTimespan Duration;
    if (!FMassAbilityAmount::ReadTime(Seconds, Duration)) return false;
    Timer = {};
    if (!Duration.IsZero() && !Timer.Extend(Now, Duration)) return false;
    Cooldowns.Record({}, Source, Now, Timer, true);
    return true;
}

FMassAbilityCooldown UMythicSkillComponent::GetCooldown(const UMythicSkillDefinition *Skill) const {
    return Skill && Skill->HasTimedCooldown() ? Cooldowns.Read(Skill->CooldownTag) : FMassAbilityCooldown();
}

float UMythicSkillComponent::GetCooldownRemaining(const UMythicSkillDefinition *Skill) const {
    const auto Timer = GetCooldown(Skill);
    if (Timer.GetDuration().IsZero()) return 0.f;
    const FTimespan Now = FTimespan::FromSeconds(UMythicClockSubsystem::ServerSeconds(*GetWorld()));
    return Timer.Remaining(Now).GetTotalSeconds();
}

bool UMythicSkillComponent::TryReleaseSkill(const UMythicSkillDefinition *Skill, float Seconds, TFunctionRef<bool()> Pay) {
    if (!GetOwner() || !GetOwner()->HasAuthority() || !IsReady() || !IsSkillUnlocked(Skill)) return false;
    if (!Skill->HasTimedCooldown()) return Pay();

    const auto Now = FTimespan::FromSeconds(UMythicClockSubsystem::ServerSeconds(*GetWorld()));
    FTimespan Duration;
    if (!Skill->CooldownTag.IsValid() || GetCooldown(Skill).GetDeadline() > Now
        || !FMassAbilityAmount::ReadTime(Seconds, Duration)) return false;

    FMassAbilityCooldown Timer;
    if (!Duration.IsZero() && !Timer.Extend(Now, Duration)) return false;
    if (!Pay()) return false;
    if (!Duration.IsZero()) Cooldowns.Record(Skill->CooldownTag, FSoftObjectPath(Skill), Now, Timer);
    return true;
}

bool UMythicSkillComponent::StartCooldown(UMythicSkillDefinition *Skill, float Seconds) {
    if (!Skill || !GetOwner() || !GetOwner()->HasAuthority() || !IsCatalogued(Skill)
        || !Skill->HasTimedCooldown() || !Skill->CooldownTag.IsValid()) return false;
    const auto Now = FTimespan::FromSeconds(UMythicClockSubsystem::ServerSeconds(*GetWorld()));
    return Cooldowns.Extend(Skill->CooldownTag, FSoftObjectPath(Skill), Now, Seconds);
}

void UMythicSkillComponent::RecordCooldown(FGameplayTag Group, const FMassAbilityCooldown &Timer) {
    if (!GetOwner() || !GetOwner()->HasAuthority() || !Group.IsValid()) return;
    const auto Now = FTimespan::FromSeconds(UMythicClockSubsystem::ServerSeconds(*GetWorld()));
    if (Timer.GetDeadline() > Now) Cooldowns.Record(Group, {}, Now, Timer);
}

TArray<FMythicAbilityCooldownSave> UMythicSkillComponent::CaptureAbilityCooldowns() const {
    TArray<FMythicAbilityCooldownSave> Saved;
    if (Cooldowns.Items.IsEmpty()) return Saved;
    const auto *Catalog = GetCatalog();
    const FTimespan Now = FTimespan::FromSeconds(UMythicClockSubsystem::ServerSeconds(*GetWorld()));
    const auto Utc = FDateTime::UtcNow();
    for (const auto &Row : Cooldowns.Items) {
        const auto Remaining = Row.Timer.Remaining(Now);
        if (Remaining.IsZero()) continue;
        const auto *Skill = Catalog && Catalog->IsReady() ? Catalog->Find(Row.Source) : nullptr;
        if (Skill && !Skill->HasTimedCooldown()) continue;
        auto &Entry = Saved.AddDefaulted_GetRef();
        Entry.Source = Row.Source;
        if (Row.Source.IsNull()) Entry.Group = Row.Group;
        Entry.RemainingSeconds = Remaining.GetTotalSeconds();
        Entry.DurationSeconds = Row.Timer.GetDuration().GetTotalSeconds();
        Entry.SavedAtUtc = Utc;
    }
    return Saved;
}

void UMythicSkillComponent::RestoreAbilityCooldowns(const TArray<FMythicAbilityCooldownSave> &Saved) {
    if (!GetOwner() || !GetOwner()->HasAuthority() || Saved.IsEmpty()) return;
    const auto *Catalog = GetCatalog();
    const FTimespan Now = FTimespan::FromSeconds(UMythicClockSubsystem::ServerSeconds(*GetWorld()));
    const auto Utc = FDateTime::UtcNow();
    for (const auto &Row : Saved) {
        const auto *Skill = Catalog && Catalog->IsReady() ? Catalog->Find(Row.Source) : nullptr;
        if (Skill && !Skill->HasTimedCooldown()) continue;
        const double Elapsed = Row.SavedAtUtc > FDateTime::MinValue() && Row.SavedAtUtc < Utc
            ? (Utc - Row.SavedAtUtc).GetTotalSeconds() : 0.;
        if (Row.RemainingSeconds > Elapsed) {
            const FGameplayTag Group = Skill ? Skill->CooldownTag : Row.Group;
            if (!Group.IsValid() && !Row.Source.IsNull()) DeferCatalogueRestore();
            Cooldowns.Extend(Group, Row.Source, Now, Row.RemainingSeconds - Elapsed, Row.DurationSeconds);
        }
    }
}

FText UMythicSkillComponent::DescribeResult(EMythicAbilityResult Result) {
    switch(Result) {
        case EMythicAbilityResult::Success:return FText::GetEmpty();
        case EMythicAbilityResult::NotReady:return NSLOCTEXT("Mythic","AbilityNotReady","Abilities are still loading.");
        case EMythicAbilityResult::LockedAbility:return NSLOCTEXT("Mythic","AbilityLocked","Earn this ability before equipping it.");
        case EMythicAbilityResult::LockedSlot:return NSLOCTEXT("Mythic","AbilitySlotLocked","This ability socket is still sealed.");
        case EMythicAbilityResult::EquippedElsewhere:return NSLOCTEXT("Mythic","AbilityElsewhere","This ability is already assigned to another slot.");
        case EMythicAbilityResult::ActiveAbility:return NSLOCTEXT("Mythic","AbilityActive","Wait for the active ability to end.");
        case EMythicAbilityResult::IncompatibleModifier:return NSLOCTEXT("Mythic","AbilityIncompatible","Remove the other behavior modifier first.");
        case EMythicAbilityResult::Capacity:return NSLOCTEXT("Mythic","AbilityCapacity","No modifier capacity remains.");
        case EMythicAbilityResult::Points:return NSLOCTEXT("Mythic","AbilityPoints","More practice is needed for this modifier.");
        default:return NSLOCTEXT("Mythic","AbilityUnavailable","This ability choice is unavailable.");
    }
}
