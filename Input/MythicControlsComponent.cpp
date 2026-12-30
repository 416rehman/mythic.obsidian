#include "MythicControlsComponent.h"
#include "Input/MythicControllerData.h"
#include "CommonInputSubsystem.h"
#include "AI/Mounts/MythicRiddenPawn.h"
#include "MythicQuickUseComponent.h"
#include "MythicControlUserSettings.h"
#include "MythicTags_Input.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "InputMappingContext.h"
#include "InputAction.h"
#include "InputTriggers.h"
#include "PlayerMappableKeySettings.h"
#include "UserSettings/EnhancedInputUserSettings.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "Itemization/Inventory/Fragments/Actionable/MythicWeaponActionContract.h"
#include "Itemization/Inventory/Fragments/Actionable/WeaponBlockFragment.h"
#include "Player/MythicCharacter_Player.h"
#include "GAS/Life/MythicLifeComponent.h"
#include "Settings/MythicCombatSettings.h"
#include "GAS/MythicTagComponent.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Progression/Skills/MythicSkillComponent.h"
#include "Player/MythicAbilityIntentComponent.h"
#include "Input/MythicTraversalComponent.h"
#include "Input/MythicCombatUtilityComponent.h"
#include "UI/Controls/MythicGameplayWheel.h"
#include "UI/Controls/MythicControlsPage.h"
#include "UI/MythicHUDLayout.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/Nameplate/MythicNameplateDirector.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UI/Widgets/MythicConfirmPromptWidget.h"
#include "UI/MythicUIStyle.h"
#include "Replication/MythicNpcReplication.h"
#include "World/Harvesting/MythicHarvestFocusComponent.h"
#include "Itemization/MythicLootSettings.h"
#include "Resources/MythicResourceISM.h"
#include "TimerManager.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace {
constexpr float InteractionTapWindowSeconds = 0.22f;
constexpr float PrimaryCombatAimRange = 1400.f;

bool OnePressActions() {
    const auto *Settings = UMythicUserSettings::Get();
    return Settings && Settings->GetOnePressActions();
}

bool IsPrimaryCombatTarget(const APawn &Pawn, const AActor *Target) {
    const UMythicLifeComponent *Life = Target && Target != &Pawn && !Target->IsHidden()
        ? UMythicLifeComponent::FindHealthComponent(Target) : nullptr;
    return Life && Life->IsInitialized() && !Life->IsDead() && !Life->IsDowned()
        && UMythicCombatRelationshipLibrary::CanHarm(&Pawn, Target);
}

float GetInteractionTapWindow(const float HoldSeconds) {
    return FMath::Min(InteractionTapWindowSeconds, HoldSeconds * 0.5f);
}

float GetContextInteractionFillDuration(const float HoldSeconds, const FGameplayTag TapAction) {
    return TapAction.IsValid() ? HoldSeconds - GetInteractionTapWindow(HoldSeconds) : HoldSeconds;
}
}

UMythicControlsComponent::UMythicControlsComponent() { PrimaryComponentTick.bCanEverTick=false; }
AMythicPlayerController* UMythicControlsComponent::Player() const { return Cast<AMythicPlayerController>(GetOwner()); }
UMythicCombatComponent* UMythicControlsComponent::AbilitySystem() const { auto* PC=Player(); return PC ? PC->GetCombatComponent():nullptr; }
void UMythicControlsComponent::BeginPlay() {
    Super::BeginPlay();
    if (auto* PC=Player()) PC->OnPossessedPawnChanged.AddDynamic(this,&ThisClass::HandlePawnChanged);
    InitializeLocalInput();
}
void UMythicControlsComponent::EndPlay(const EEndPlayReason::Type Reason) {
    Placement.Cancel();
    CancelHeldInput(); CloseWheel(false);
    if (UEnhancedInputComponent *Component = InteractionInputComponent.Get()) {
        Component->ClearBindingsForObject(this);
    }
    if (auto* PC=Player()) PC->OnPossessedPawnChanged.RemoveDynamic(this,&ThisClass::HandlePawnChanged);
    if (InputSubsystem.IsValid()) { InputSubsystem->ControlMappingsRebuiltDelegate.RemoveDynamic(this,&ThisClass::HandleMappingsRebuilt); if (MappingContext) InputSubsystem->RemoveMappingContext(MappingContext); }
    // LocalPlayer settings survive controller replacement; retain profile rows, not retired contexts.
    if (UserSettings.IsValid() && MappingContext) UserSettings->UnregisterInputMappingContext(MappingContext);
    Super::EndPlay(Reason);
}
void UMythicControlsComponent::HandlePawnChanged(APawn*,APawn*) { Placement.Cancel(); CancelHeldInput(); CloseWheel(false); InitializeLocalInput(); }
void UMythicControlsComponent::InitializeLocalInput() {
    auto* PC=Player(); if (!PC || !PC->IsLocalController() || !PC->GetLocalPlayer()) return;
    if (bInitialized) { BindInteractionInput(); return; }
    auto* Subsystem=PC->GetLocalPlayer()->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(); if (!Subsystem) return;
    // SetPlayer calls SetupInputComponent before ReceivedPlayer initializes the subsystem's settings.
    // An earlier BeginPlay must leave this pending until the real Enhanced PlayerInput exists.
    if (!Subsystem->GetPlayerInput()) return;
    if (!Subsystem->GetUserSettings()) Subsystem->InitalizeUserSettings();
    auto* Settings=Subsystem->GetUserSettings();
    if (!Settings || !Settings->GetActiveKeyProfile()) return;
    InputSubsystem=Subsystem; UserSettings=Settings;
    MappingContext=NewObject<UInputMappingContext>(this,TEXT("CombatControlMappings"));
    const UMythicControlsSettings *ControlsSettings = GetDefault<UMythicControlsSettings>();
    for (const auto& Binding:ControlsSettings->Bindings) {
        if (!UMythicControlsSettings::IsAvailable(Binding.Control)) continue;
        UInputAction *Action = nullptr;
        if (Binding.Control == EMythicControl::Interact) {
            Action = ControlsSettings->InteractAction.LoadSynchronous();
            if (!ensureMsgf(Action, TEXT("Mythic Combat Controls requires an authored Interact Input Action"))) {
                continue;
            }
        } else {
            Action=NewObject<UInputAction>(this,*FString::Printf(TEXT("Control_%d"),static_cast<int32>(Binding.Control)));
            Action->ValueType=EInputActionValueType::Boolean;
            // Gameplay handles these keys before Enhanced Input. Keep shared CommonUI bindings available.
            Action->bConsumeInput=false;
        }
        Actions.Add(Binding.Control,Action);
        for (bool bGamepad:{false,true}) {
            const FKey Key=bGamepad ? Binding.Gamepad:Binding.Keyboard; if (!Key.IsValid()) continue;
            auto& Mapping=MappingContext->MapKey(Action,Key);
            ensure(MythicControlMapping::Configure(Mapping,MappingContext,UMythicControlsSettings::MappingName(Binding.Control,bGamepad),Binding.Label));
        }
    }
    if (UserSettings.IsValid()) UserSettings->RegisterInputMappingContext(MappingContext);
    Subsystem->ControlMappingsRebuiltDelegate.AddUniqueDynamic(this,&ThisClass::HandleMappingsRebuilt);
    FModifyContextOptions Options; Options.bNotifyUserSettings=true; Options.bIgnoreAllPressedKeysUntilRelease=true;
    Subsystem->AddMappingContext(MappingContext,1000,Options);
    bInitialized=true; RefreshMappings(); BindInteractionInput();
}

void UMythicControlsComponent::BindInteractionInput() {
    AMythicPlayerController *PC = Player();
    UEnhancedInputComponent *Component = PC ? Cast<UEnhancedInputComponent>(PC->InputComponent) : nullptr;
    const UInputAction *Action = GetInputAction(EMythicControl::Interact);
    if (Component == InteractionInputComponent.Get() || !Component || !Action) {
        return;
    }
    if (UEnhancedInputComponent *Previous = InteractionInputComponent.Get()) {
        Previous->ClearBindingsForObject(this);
    }
    InteractionInputComponent = Component;
    Component->BindAction(Action, ETriggerEvent::Started, this, &ThisClass::BeginInteraction);
    Component->BindAction(Action, ETriggerEvent::Ongoing, this, &ThisClass::UpdateInteraction);
    Component->BindAction(Action, ETriggerEvent::Triggered, this, &ThisClass::TriggerInteraction);
    Component->BindAction(Action, ETriggerEvent::Canceled, this, &ThisClass::ReleaseInteraction);
    Component->BindAction(Action, ETriggerEvent::Completed, this, &ThisClass::ReleaseInteraction);
}
void UMythicControlsComponent::HandleMappingsRebuilt() { if (bEditingMappings) return; RefreshMappings(); }
void UMythicControlsComponent::RefreshMappings() {
    auto Resolved=GetDefault<UMythicControlsSettings>()->Bindings;
    Resolved.RemoveAll([](const auto& Binding) { return !UMythicControlsSettings::IsAvailable(Binding.Control); });
    const auto* Profile=UserSettings.IsValid() ? UserSettings->GetActiveKeyProfile():nullptr;
    if (Profile) for (auto& Binding:Resolved) for (bool bGamepad:{false,true}) {
        if (!(bGamepad ? Binding.Gamepad : Binding.Keyboard).IsValid()) continue;
        const auto* Row=Profile->FindKeyMappingRow(UMythicControlsSettings::MappingName(Binding.Control,bGamepad));
        if (Row) for (const auto& Mapping:Row->Mappings) if (Mapping.GetSlot()==EPlayerMappableKeySlot::First) { (bGamepad ? Binding.Gamepad:Binding.Keyboard)=Mapping.GetCurrentKey(); break; }
    }
    // UI/camera context changes also rebuild Enhanced Input. They do not reassign
    // the physical press already owned by this router, including a wheel opener.
    bool bPhysicalBindingsChanged=Resolved.Num()!=EffectiveBindings.Num();
    for (int32 Index=0;!bPhysicalBindingsChanged && Index<Resolved.Num();++Index) {
        const auto& Before=EffectiveBindings[Index]; const auto& After=Resolved[Index];
        bPhysicalBindingsChanged=Before.Control!=After.Control || Before.Keyboard!=After.Keyboard
            || Before.Gamepad!=After.Gamepad;
    }
    // Cancellation finishes before publishing the new mapping to observers.
    if (bPhysicalBindingsChanged) CancelHeldInput();
    EffectiveBindings=MoveTemp(Resolved);
    OnControlsChanged.Broadcast();
}
bool UMythicControlsComponent::IsSkill(EMythicControl C) { return C>=EMythicControl::SkillQ && C<=EMythicControl::SkillT; }
bool UMythicControlsComponent::IsMovement(EMythicControl C) { return C>=EMythicControl::MoveForward && C<=EMythicControl::MoveRight; }
bool UMythicControlsComponent::IsWheel(EMythicControl C) {
    return C == EMythicControl::Heal || C == EMythicControl::Ping || C == EMythicControl::Inspect;
}

EMythicControl UMythicControlsComponent::ResolvePress(const TArray<FMythicControlBinding> &Bindings, FKey Key) {
    if (!Key.IsValid()) return EMythicControl::Count;
    const bool bGamepad = Key.IsGamepadKey();
    for (const auto &Binding : Bindings) {
        if ((bGamepad ? Binding.Gamepad : Binding.Keyboard) == Key) return Binding.Control;
    }
    return EMythicControl::Count;
}

FKey UMythicControlsComponent::GetEffectiveKey(EMythicControl C,bool bGamepad) const { const auto* B=EffectiveBindings.FindByPredicate([C](const auto& B){return B.Control==C;}); return B ? (bGamepad ? B->Gamepad:B->Keyboard):EKeys::Invalid; }
FText UMythicControllerData::DescribeKey(FKey Key, FName Gamepad) {
    if (!Key.IsValid()) return FText::GetEmpty();
    if (!Key.IsGamepadKey()) return Key.GetDisplayName();
    const auto *Platform = UCommonInputPlatformSettings::Get();
    const auto Device = Gamepad.IsNone() ? Platform->GetDefaultGamepadName() : Gamepad;
    for (const auto *Entry : Platform->GetControllerDataForInputType(ECommonInputType::Gamepad, Device)) {
        if (const auto *Data = Cast<UMythicControllerData>(Entry)) {
            if (const FText *Label = Data->KeyLabels.Find(Key)) return *Label;
        }
    }
    return NSLOCTEXT("Controls", "OtherButton", "Controller button");
}

FText UMythicControlsComponent::DescribeKey(FKey Key) const {
    const auto *PC = Player();
    const auto *Input = PC && PC->GetLocalPlayer() ? UCommonInputSubsystem::Get(PC->GetLocalPlayer()) : nullptr;
    return UMythicControllerData::DescribeKey(Key, Input ? Input->GetCurrentGamepadName() : NAME_None);
}

FText UMythicControlsComponent::GetBindingLabel(EMythicControl Control, bool bGamepad) const {
    return DescribeKey(GetEffectiveKey(Control, bGamepad));
}

const UInputAction* UMythicControlsComponent::GetInputAction(EMythicControl C) const { const auto* Found=Actions.Find(C); return Found ? Found->Get():nullptr; }
bool UMythicControlsComponent::KeepsKeyOnWheel(FKey Key) const {
    const auto Action = ResolvePress(EffectiveBindings, Key);
    return IsMovement(Action) || Action == EMythicControl::SystemMenu || Action == EMythicControl::CharacterMenu
        || Action == EMythicControl::Jump || Action == EMythicControl::Dash;
}

bool UMythicControlsComponent::IsControlKey(FKey Key,EMythicControl C) const { return Key.IsValid() && Key==GetEffectiveKey(C,Key.IsGamepadKey()); }
FGameplayTag UMythicControlsComponent::GetAbilityInputTag(EMythicControl C) const {
    switch(C) {
    case EMythicControl::Primary:return INPUT_ACTION_ATTACK; case EMythicControl::Secondary:return INPUT_ACTION_ATTACK_ALT;
    case EMythicControl::SkillQ:return INPUT_ACTION_SKILL_Q; case EMythicControl::SkillE:return INPUT_ACTION_SKILL_E;
    case EMythicControl::SkillR:return INPUT_ACTION_SKILL_R; case EMythicControl::SkillT:return INPUT_ACTION_SKILL_T;
    default:return FGameplayTag();
    }
}
bool UMythicControlsComponent::IsGameplayWheelOpen() const { return bOpeningWheel || (Wheel && Wheel->IsActivated()); }
bool UMythicControlsComponent::HandleKey(FKey Key,EInputEvent Event) {
    if (!bInitialized) InitializeLocalInput();
    // A synchronous UI callback may reenter input while this key has no owner yet.
    if (bTraversalCloseHandoff && Key==TraversalCloseKey) {
        if (Event==IE_Released) bTraversalCloseReleased=true;
        return true;
    }
    if (Event==IE_Released) {
        if (ReleaseCancelledKey(Key)) return true;
        FMythicControlPress Press; if (!Presses.RemoveAndCopyValue(Key,Press)) return false;
        int32& Count=HeldActions.FindOrAdd(Press.Control); Count=FMath::Max(0,Count-1);
        if (Count==0) {
            if (!IsWheel(Press.Control)) DispatchRelease(Press.Control, false);
            else if (Press.bWheelOpened) CloseWheel(true);
            else if (!IsGameplayWheelOpen() &&
                FPlatformTime::Seconds() - Press.StartedAt < GetDefault<UMythicControlsSettings>()->WheelHoldSeconds) {
                if (Press.Alternate.IsValid()) StartAlternate(Press);
                else DispatchRelease(Press.Control, false);
            }
        }
        return true;
    }
    // Cancellation may synchronously close UI or dispatch gameplay callbacks.
    // New presses cannot replace owners while their old releases are pending.
    // Real releases above still drain quarantine, including reentrant releases.
    if (bCancelingInput) {
        const auto Control=ResolvePress(EffectiveBindings, Key);
        if (Control==EMythicControl::Count || Control==EMythicControl::Interact) return false;
        SuppressedKeys.Add(Key); return true;
    }
    if (Event!=IE_Pressed || Presses.Contains(Key) || SuppressedKeys.Contains(Key)) return Presses.Contains(Key) || SuppressedKeys.Contains(Key);
    if (Wheel && Wheel->HandlePageKey(Key)) { SuppressedKeys.Add(Key); return true; }
    const auto Control=ResolvePress(EffectiveBindings, Key); if (Control==EMythicControl::Count || Control==EMythicControl::Interact) return false;
    auto* PC=Player(); if (!PC) return false;
    if (Control == EMythicControl::Ping && DownedOwner()) {
        if (IsContinuingGiveIn()) CancelInteraction();
        SuppressedKeys.Add(Key);
        if (auto *Utility = PC->FindComponentByClass<UMythicCombatUtilityComponent>()) Utility->CallForHelp();
        return true;
    }
    if (Placement.IsActive() && !IsMovement(Control)) {
        const bool bConfirm = Control == EMythicControl::Primary;
        if (bConfirm && !PC->IsGameplayAbilityInputBlocked()) Placement.Update(*PC, true);
        else Placement.Cancel();
        if (bConfirm || Control == EMythicControl::Secondary || Control == EMythicControl::SystemMenu) {
            SuppressedKeys.Add(Key);
            return true;
        }
    }
    if ((bCameraAdjustment || IsGameplayWheelOpen()) && (Control==EMythicControl::Jump || Control==EMythicControl::Dash)) {
        if (!CloseOverlayForTraversal(Key)) return true;
        // Continue into the ordinary physical-key owner below. Release only on the real edge.
    }
    if (bCameraAdjustment) {
        if (Control==EMythicControl::CameraMode) { EndCameraAdjustment(); SuppressedKeys.Add(Key); return true; }
        if (Control==EMythicControl::CharacterMenu || Control==EMythicControl::SystemMenu) EndCameraAdjustment();
        else if (Control==EMythicControl::Primary || Control==EMythicControl::Secondary || IsMovement(Control)) {
            FMythicControlPress Press; Press.Control=Control; Press.StartedAt=FPlatformTime::Seconds(); Presses.Add(Key,Press); ++HeldActions.FindOrAdd(Control); return true;
        } else { SuppressedKeys.Add(Key); return true; }
    }
    if (IsGameplayWheelOpen() && Control == EMythicControl::SystemMenu) {
        SuppressedKeys.Add(Key);
        CloseWheel(false);
        return true;
    }
    if (IsGameplayWheelOpen() && Control == EMythicControl::CharacterMenu) CloseWheel(false);
    if (IsGameplayWheelOpen()) {
        if (!IsMovement(Control)) { SuppressedKeys.Add(Key); return true; }
    } else if (PC->IsGameplayAbilityInputBlocked() && Control!=EMythicControl::SystemMenu && Control!=EMythicControl::CharacterMenu) { SuppressedKeys.Add(Key); return true; }
    FMythicControlPress Press;
    Press.Control = Control;
    Press.StartedAt = FPlatformTime::Seconds();
    if (Control == EMythicControl::Inspect) CaptureAlternate(Press);
    Presses.Add(Key, Press);
    if (++HeldActions.FindOrAdd(Control)==1) DispatchPress(Control);
    if (IsWheel(Control)) GetWorld()->GetTimerManager().SetTimer(HoldTimer,this,&ThisClass::AdvanceHoldActions,.01f,true);
    return true;
}
void UMythicControlsComponent::DispatchPress(EMythicControl C) {
    auto* PC=Player(); if (!PC) return;
    if (PC->GetPawn<AMythicRiddenPawn>() && (C == EMythicControl::Whistle || C == EMythicControl::Crouch
        || C == EMythicControl::Jump || C == EMythicControl::Dash || GetAbilityInputTag(C).IsValid())) return;
    if (C == EMythicControl::Whistle) {
        PC->ServerCallMount();
        return;
    }
    if (IsSkill(C)) {
        if (PC->AbilityIntentComponent) PC->AbilityIntentComponent->PresentAimPoint();
        if (auto *Layout = PC->FindLocalHUDLayout()) Layout->PokeElementByName(TEXT("AbilityRow"));
        if (auto *State = PC->GetPlayerState<AMythicPlayerState>()) {
            HeldSkills = State->GetSkillComponent();
            if (HeldSkills.IsValid()) HeldSkills->QueueSkill(UMythicSkillComponent::SlotForInput(GetAbilityInputTag(C)));
        }
        return;
    }
    if (C == EMythicControl::Secondary) {
        BeginWeaponInput(true);
        return;
    }
    if (C == EMythicControl::Primary) {
        if (auto *ASC = AbilitySystem()) DispatchPrimaryAttack(*ASC);
        return;
    }
    auto* Character=Cast<ACharacter>(PC->GetPawn());
    auto* Traversal=Character ? Character->FindComponentByClass<UMythicTraversalComponent>():nullptr;
    switch(C) {
    case EMythicControl::Jump: HeldJumpCharacter=Character; if (Traversal) Traversal->Jump(); else if (Character) Character->Jump(); break;
    case EMythicControl::Dash:
        HeldDash = Traversal;
        if (Traversal) Traversal->Dash();
        break;
    case EMythicControl::Crouch:
        if (Character) {
            const auto* Settings=UMythicUserSettings::Get();
            if (Settings && Settings->GetHoldToCrouch()) { HeldCrouchCharacter=Character; Character->Crouch(); }
            else if (Character->bIsCrouched) Character->UnCrouch(); else Character->Crouch();
        }
        break;
    case EMythicControl::CameraMode: if (auto* Intent=PC->FindComponentByClass<UMythicAbilityIntentComponent>()) Intent->CycleCameraMode(); break;
    case EMythicControl::LockTarget: if (auto* Utility=PC->FindComponentByClass<UMythicCombatUtilityComponent>()) Utility->ToggleTargetLock(); break;
    case EMythicControl::ShowHUD:
        if (auto *HUD = PC->FindLocalHUDLayout()) HUD->HandleRevealHUD();
        break;
    case EMythicControl::WorldMap:
    case EMythicControl::Journal:
        if (auto *HUD = PC->FindLocalHUDLayout()) {
            HUD->OpenMenuOnPage(C == EMythicControl::WorldMap ? TEXT("Map") : TEXT("Journal"));
        }
        break;
    case EMythicControl::CharacterMenu: if (auto* HUD=PC->FindLocalHUDLayout()) HUD->HandleMenuAction(); break;
    case EMythicControl::SystemMenu: if (auto* HUD=PC->FindLocalHUDLayout()) HUD->HandleEscapeAction(); break;
    default:break;
    }
}

bool UMythicControlsComponent::BeginWeaponInput(bool bSecondary, FGuid Tool) {
    auto *PC = Player();
    auto *Pawn = PC ? PC->GetPawn<AMythicCharacter_Player>() : nullptr;
    if (!Pawn) return false;
    auto &Held = bSecondary ? HeldHeavy : HeldPrimary;
    if (bSecondary) {
        FGuid Item;
        const auto *Action = MythicWeaponAction::EquippedSecondary(PC->GetEquipmentInventory(), Item);
        if (!Action) return false;
        if (Action->IsA<UWeaponBlockFragment>()) {
            HeldDefense = Pawn;
            Pawn->ServerSetWeaponDefense(Item);
            return true;
        }
        Held = Item;
    } else {
        const auto *Attack = MythicWeaponAction::EquippedAttack(PC->GetEquipmentInventory(), false, Tool);
        if (!Attack) return false;
        Held = Attack->GetOwningItemInstance()->GetItemInstanceGuid();
    }
    if (Pawn->CanStartSwing() && !Pawn->TryWeaponSwing(Held, bSecondary, Tool.IsValid() ? PrimaryHarvestNode.GetGuid() : FGuid{}))
        Held.Invalidate();
    return true;
}

void UMythicControlsComponent::RepeatWeaponInput(AMythicPlayerController &PC) {
    auto *Pawn = PC.GetPawn<AMythicCharacter_Player>();
    if (!Pawn || !Pawn->CanStartSwing() || PC.IsGameplayAbilityInputBlocked()) return;
    const bool bHeavy = HeldHeavy.IsValid();
    auto &Held = bHeavy ? HeldHeavy : HeldPrimary;
    FGuid Node;
    if (!bHeavy && PrimaryHarvestNode.IsValid()) {
        FGuid Tool;
        auto *Focus = PC.HarvestFocusComponent.Get();
        if (!Focus || Focus->GetReadyHarvestTarget(Tool, bExplicitPrimaryHarvestAim) != PrimaryHarvestNode || Tool != Held) {
            Held.Invalidate();
            return;
        }
        Node = PrimaryHarvestNode.GetGuid();
    }
    // A held button cannot transfer to a replacement weapon.
    if (!Pawn->TryWeaponSwing(Held, bHeavy, Node)) Held.Invalidate();
}

bool UMythicControlsComponent::ShouldRoutePrimaryToHarvest(
    bool bCombatTarget, bool bRecentCombat, bool bExactResource, bool bFocusedResource) {
    return !bCombatTarget && (bExactResource || (!bRecentCombat && bFocusedResource));
}

void UMythicControlsComponent::DispatchPrimaryAttack(UMythicCombatComponent &ASC) {
    AMythicPlayerController *PC = Player();
    const APawn *Pawn = PC->GetPawn();
    if (!Pawn || !GetWorld()) {
        return;
    }
    PrimaryHarvestNode = {};
    bExplicitPrimaryHarvestAim = false;
    UMythicHarvestFocusComponent *Focus = PC->HarvestFocusComponent;
    if (Focus) {
        Focus->CancelAutoEquipHarvest();
    }

    const UMythicCombatUtilityComponent *Combat = PC->FindComponentByClass<UMythicCombatUtilityComponent>();
    bool bCombatTarget = Combat && Combat->GetVisibleLockedInstance().IsValid();
    const bool bRecentCombat = UMythicTagComponent::Has(&ASC, GAS_STATE_INCOMBAT);
    if (!bCombatTarget && Focus) {
        FVector Origin;
        FVector Direction;
        UMythicAbilityIntentComponent *Intent = PC->FindComponentByClass<UMythicAbilityIntentComponent>();
        bool bHasAim = Intent && Intent->TryGetAimRay(Origin, Direction);
        if (!bHasAim && (!Intent || Intent->GetSelectedCameraMode().AbilityAimPolicy == EMythicAbilityAimPolicy::ViewCenter)) {
            FRotator Rotation;
            PC->GetPlayerViewPoint(Origin, Rotation);
            Direction = Rotation.Vector();
            bHasAim = true;
        }
        if (bHasAim) {
            FHitResult AimHit;
            const double TraceLength = FVector::Dist(Origin, Pawn->GetActorLocation())
                + FMath::Max(PrimaryCombatAimRange, GetDefault<UMythicLootSettings>()->AuthoritativeRangeCentimeters);
            const FCollisionQueryParams Query(SCENE_QUERY_STAT(MythicPrimaryAttackAim), false, Pawn);
            GetWorld()->LineTraceSingleByChannel(AimHit, Origin, Origin + Direction * TraceLength, ECC_Visibility, Query);
            bCombatTarget = IsPrimaryCombatTarget(*Pawn, AimHit.GetActor());
            const bool bHitResource = AimHit.GetComponent() && AimHit.GetComponent()->IsA<UMythicResourceISM>();
            const bool bFocusedResource = !AimHit.bBlockingHit && Focus->IsFocusedResourceNearAim(Origin, Direction);
            if (!bCombatTarget && (bHitResource || bFocusedResource)) {
                // Instanced bodies do not block the camera channel. A node behind a body must not steal primary.
                const auto* Npcs = GetWorld()->GetSubsystem<UMythicNpcReplicationSubsystem>();
                bCombatTarget = Npcs && Npcs->HasVisibleContact(Pawn->GetActorLocation(), Origin, Direction,
                    AimHit.bBlockingHit ? AimHit.Distance : TraceLength);
            }
            const bool bExactResource = !bCombatTarget && bHitResource && Focus->FocusPrimaryHit(AimHit);
            if (ShouldRoutePrimaryToHarvest(bCombatTarget, bRecentCombat, bExactResource, bFocusedResource)) {
                FGuid ToolGuid;
                bExplicitPrimaryHarvestAim = bExactResource;
                PrimaryHarvestNode = Focus->GetReadyHarvestTarget(ToolGuid, bExactResource);
                if (PrimaryHarvestNode.IsValid() && BeginWeaponInput(false, ToolGuid)) {
                    LastPrimaryInputRoute = TEXT("Harvest");
                    return;
                }
                if (Focus->TryAutoEquipForPrimaryPress(bExactResource)) {
                    PrimaryHarvestNode = Focus->GetFocusedHarvestNode();
                    LastPrimaryInputRoute = TEXT("EquipHarvestTool");
                    return;
                }
                Focus->PlayUnavailablePrimaryFeedback();
                PrimaryHarvestNode = {};
                bExplicitPrimaryHarvestAim = false;
            }
        }
    }

    LastPrimaryInputRoute = bCombatTarget ? TEXT("CombatTarget") : bRecentCombat ? TEXT("RecentCombat") : TEXT("Weapon");
    BeginWeaponInput(false);
}
void UMythicControlsComponent::DispatchRelease(EMythicControl C,bool bCanceled) {
    if (C == EMythicControl::Primary) HeldPrimary.Invalidate();
    if (C == EMythicControl::Secondary) {
        HeldHeavy.Invalidate();
        auto *Pawn = HeldDefense.Get();
        HeldDefense.Reset();
        if (Pawn && Pawn->GetController() == Player()) Pawn->ServerSetWeaponDefense(FGuid{});
        return;
    }
    if (C==EMythicControl::Crouch) {
        auto* Character=HeldCrouchCharacter.Get(); HeldCrouchCharacter.Reset();
        if (Character && (!Character->GetController() || Character->GetController()==Player())) Character->UnCrouch();
    }
    if (C == EMythicControl::Dash) {
        auto *Traversal = HeldDash.Get();
        HeldDash.Reset();
        if (bCanceled && Traversal) Traversal->CancelDash();
        return;
    }
    if (IsSkill(C)) {
        if (auto *Skills = HeldSkills.Get()) Skills->ReleaseSkill(UMythicSkillComponent::SlotForInput(GetAbilityInputTag(C)), bCanceled);
        return;
    }
    auto* PC=Player();
    if (C==EMythicControl::Jump) {
        auto* Character=HeldJumpCharacter.Get(); HeldJumpCharacter.Reset();
        if (Character && (!IsValid(Character->GetController()) || Character->GetController()==PC)) {
            if (auto* Traversal=Character->FindComponentByClass<UMythicTraversalComponent>()) {
                if (bCanceled) Traversal->CancelTraversal(); else Traversal->ReleaseJump();
            } else Character->StopJumping();
        }
    }
    if (!PC) return;
    if (bCanceled) return;
    if (C == EMythicControl::Inspect) {
        if (auto *Director = GetNameplateDirector()) Director->ToggleFocusedEntityInspect();
        return;
    }
    if (C == EMythicControl::Heal) {
        if (auto *Layout = PC->FindLocalHUDLayout()) Layout->PokeElementByName(TEXT("AbilityRow"));
        if (auto *Quick = PC->FindComponentByClass<UMythicQuickUseComponent>()) Quick->UseSelected(true);
    }
    if (C == EMythicControl::Ping) {
        if (auto *Utility = PC->FindComponentByClass<UMythicCombatUtilityComponent>()) {
            FMythicEntityPresentationInstance Subject;
            FVector Point;
            if (Utility->TryCapturePingIntent(Subject, Point)) Utility->SubmitPing(EMythicPingIntent::GoHere, Subject, Point);
        }
    }
}
void UMythicControlsComponent::CancelHeldInput() {
    ++InputEpoch; // Even nested explicit cancellation defeats an in-flight handoff.
    if (bCancelingInput) return;
    TGuardValue<bool> CancelGuard(bCancelingInput,true);
    if (auto* PC=Player(); PC && PC->HarvestFocusComponent) {
        PC->HarvestFocusComponent->CancelAutoEquipHarvest();
    }
    HeldPrimary.Invalidate();
    HeldHeavy.Invalidate();
    PrimaryHarvestNode = {};
    bExplicitPrimaryHarvestAim = false;
    const auto Old=MoveTemp(Presses); Presses.Reset(); HeldActions.Reset();
    // Quarantine every old key before UI deactivation or gameplay callbacks can
    // reenter. A canceled opener can never leave a modal wheel without an owner.
    for (const auto& Pair:Old) SuppressedKeys.Add(Pair.Key);
    CloseWheel(false);
    TSet<EMythicControl> Canceled;
    for (const auto& Pair:Old) {
        if (!Canceled.Contains(Pair.Value.Control)) { Canceled.Add(Pair.Value.Control); DispatchRelease(Pair.Value.Control,true); }
    }
    if (GetWorld()) GetWorld()->GetTimerManager().ClearTimer(HoldTimer);
    CancelInteraction(); EndCameraAdjustment();
}
FVector UMythicControlsComponent::GetMovementIntent() const {
    const float Forward=(HeldActions.FindRef(EMythicControl::MoveForward)>0 ? 1.f:0.f)-(HeldActions.FindRef(EMythicControl::MoveBackward)>0 ? 1.f:0.f);
    const float Right=(HeldActions.FindRef(EMythicControl::MoveRight)>0 ? 1.f:0.f)-(HeldActions.FindRef(EMythicControl::MoveLeft)>0 ? 1.f:0.f);
    const auto* PC=Player(); if (!PC) return FVector::ZeroVector;
    const FRotator Yaw(0,PC->PlayerCameraManager ? PC->PlayerCameraManager->GetCameraRotation().Yaw:PC->GetControlRotation().Yaw,0);
    return (Yaw.Vector()*Forward+FRotationMatrix(Yaw).GetUnitAxis(EAxis::Y)*Right).GetClampedToMaxSize(1);
}
void UMythicControlsComponent::AdvanceInput(float DeltaSeconds) {
    if (AssistedStart || GiveInQuestion.IsValid()) AdvanceAssistance();
    auto* PC=Player(); if (!PC) return;
    auto* ASC=AbilitySystem();
    if (!PC->GetPawn() || (ASC && (UMythicTagComponent::Has(ASC, GAS_STATE_DEAD) || UMythicTagComponent::Has(ASC, GAS_STATE_DOWNED)))) {
        Placement.Cancel();
        if (!Presses.IsEmpty() || IsGameplayWheelOpen() || bCameraAdjustment ||
            (InteractionHoldSeconds > 0.f && (!GivingIn.IsValid() || GivingIn.Get() != DownedOwner()))) CancelHeldInput();
        return;
    }
    if (Placement.IsActive()) Placement.Update(*PC);
    if (PC->HarvestFocusComponent) {
        const FGuid Tool = PC->HarvestFocusComponent->TakeAutoEquippedHarvestTool();
        if (Tool.IsValid() && BeginWeaponInput(false, Tool)) {
            LastPrimaryInputRoute = TEXT("Harvest");
            if (HeldActions.FindRef(EMythicControl::Primary) == 0) HeldPrimary.Invalidate();
        }
    }
    if (HeldPrimary.IsValid() || HeldHeavy.IsValid()) RepeatWeaponInput(*PC);
    if (InteractionHoldSeconds > 0.0f && PC->IsGameplayAbilityInputBlocked()) {
        CancelInteraction();
    }
    if (bCameraAdjustment) {
        const float Zoom=(HeldActions.FindRef(EMythicControl::Primary)>0 ? 1.f:0.f)-(HeldActions.FindRef(EMythicControl::Secondary)>0 ? 1.f:0.f);
        // The authored ZoomCamera function lives on the possessed player pawn (the IA_Zoom receiver),
        // not its controller. Never search another pawn/CDO or retain this receiver across possession.
        APawn* CameraPawn=PC->GetPawn();
        if (Zoom!=0 && PC->IsLocalController() && IsValid(CameraPawn) && CameraPawn->IsLocallyControlled()
            && CameraPawn->GetController()==PC && FMath::IsFinite(DeltaSeconds) && DeltaSeconds>0) {
            if (UFunction* Function=CameraPawn->FindFunction(TEXT("ZoomCamera"))) {
                if (auto* Property=CastField<FNumericProperty>(Function->FindPropertyByName(TEXT("InOutScalar")));
                    Property && Property->HasAnyPropertyFlags(CPF_Parm) && !Property->HasAnyPropertyFlags(CPF_ReturnParm)
                    && Property->IsFloatingPoint()) {
                    FStructOnScope Params(Function);
                    Property->SetFloatingPointPropertyValue(Property->ContainerPtrToValuePtr<void>(Params.GetStructMemory()),Zoom*DeltaSeconds*8.f);
                    CameraPawn->ProcessEvent(Function,Params.GetStructMemory());
                }
            }
        }
    }
    if (PC->IsGameplayAbilityInputBlocked() && !IsGameplayWheelOpen() && !bCameraAdjustment) return;
    if (APawn* Pawn=PC->GetPawn()) if (!PC->IsMoveInputIgnored()) Pawn->AddMovementInput(GetMovementIntent(),1);
}
void UMythicControlsComponent::AdvanceHoldActions() {
    bool bPending=false; const double Now=FPlatformTime::Seconds();
    for (auto& Pair:Presses) if (IsWheel(Pair.Value.Control) && !Pair.Value.bWheelOpened) {
        bPending=true;
        if (Now-Pair.Value.StartedAt>=GetDefault<UMythicControlsSettings>()->WheelHoldSeconds) { Pair.Value.bWheelOpened=true; StartWheel(Pair.Key); break; }
    }
    if (!bPending) GetWorld()->GetTimerManager().ClearTimer(HoldTimer);
}
bool UMythicControlsComponent::IsWheelOpenCurrent(const FMythicWheelOpenToken& Token) const {
    auto* PC=Player(); const auto* ASC=AbilitySystem();
    const auto* Press=Presses.Find(Token.Key);
    return bInitialized && !bClosingWheel && Token.InputEpoch==InputEpoch && IsWheel(Token.Control)
        && PC && PC->IsLocalController() && Token.Pawn.IsValid() && PC->GetPawn()==Token.Pawn.Get()
        && Token.Pawn->GetController()==PC && ASC && !UMythicTagComponent::Has(ASC, GAS_STATE_DEAD)
        && !UMythicTagComponent::Has(ASC, GAS_STATE_DOWNED) && Press && Press->bWheelOpened
        && Press->Control==Token.Control && Press->StartedAt==Token.StartedAt
        && HeldActions.FindRef(Token.Control)>0 && !SuppressedKeys.Contains(Token.Key);
}
void UMythicControlsComponent::StartWheel(FKey OpenerKey) {
    if (IsGameplayWheelOpen() || bClosingWheel || !Player()) return;
    const auto* OpeningPress=Presses.Find(OpenerKey);
    if (!OpeningPress || !OpeningPress->bWheelOpened || !IsWheel(OpeningPress->Control)) return;
    FMythicWheelOpenToken Token; Token.InputEpoch=InputEpoch; Token.Key=OpenerKey;
    Token.StartedAt=OpeningPress->StartedAt; Token.Control=OpeningPress->Control; Token.Pawn=Player()->GetPawn();
    if (!IsWheelOpenCurrent(Token)) return;
    const EMythicControl C=Token.Control;
    // Cancel combat owners, retaining movement and the original physical opener.
    TArray<FKey> Cancel;
    for (const auto& Pair:Presses) if (!IsMovement(Pair.Value.Control) && Pair.Value.Control!=C) Cancel.Add(Pair.Key);
    TSet<EMythicControl> Canceled;
    for (FKey Key:Cancel) {
        FMythicControlPress Press;
        if (!Presses.RemoveAndCopyValue(Key,Press)) continue;
        HeldActions.Remove(Press.Control); SuppressedKeys.Add(Key);
        if (!Canceled.Contains(Press.Control)) { Canceled.Add(Press.Control); DispatchRelease(Press.Control,true); }
        if (!IsWheelOpenCurrent(Token)) return;
    }
    CancelInteraction();
    if (!IsWheelOpenCurrent(Token)) return;
    if (C == EMythicControl::Ping) {
        if (auto *Utility = Player()->FindComponentByClass<UMythicCombatUtilityComponent>()) {
            FVector Aim;
            if (Utility->TryCapturePingIntent(Token.Subject, Aim)) Token.Point = Aim;
        }
    }
    if (!IsWheelOpenCurrent(Token)) return;
    auto *HUD = Player()->FindLocalHUDLayout();
    Wheel = HUD ? HUD->GameplayWheel : nullptr;
    if (Wheel && IsWheelOpenCurrent(Token)) {
        // CommonUI may flush before activation; only this exact retained opener can survive the transition.
        TGuardValue<bool> OpeningGuard(bOpeningWheel,true);
        Wheel->OpenFor(this,Token);
    }
}
bool UMythicControlsComponent::CanUseRoadAction(EMythicControl Control) const {
    const auto *PC = Player();
    if (!PC || !PC->IsLocalController() || DownedOwner()) return false;
    return Control == EMythicControl::CameraMode || Control == EMythicControl::ShowHUD
        || (Control == EMythicControl::Whistle && !PC->GetPawn<AMythicRiddenPawn>());
}

void UMythicControlsComponent::UseRoadAction(EMythicControl Control) {
    if (CanUseRoadAction(Control) && !Player()->IsGameplayAbilityInputBlocked()) DispatchPress(Control);
}

void UMythicControlsComponent::CloseWheel(bool bCommit) {
    if (!bCommit) ++InputEpoch; // Explicit cancellation cannot be undone by an in-flight OpenFor.
    if (!Wheel || bClosingWheel) return;
    TGuardValue<bool> Guard(bClosingWheel,true);
    auto* Closing=Wheel.Get();
    if (bCommit) Closing->CommitHighlighted(); else Closing->CloseWithoutCommit();
}
bool UMythicControlsComponent::CloseOverlayForTraversal(FKey Key) {
    const TWeakObjectPtr<AMythicPlayerController> Owner=Player();
    const TWeakObjectPtr<APawn> Pawn=Owner.IsValid() ? Owner->GetPawn():nullptr;
    const TWeakObjectPtr<UMythicCombatComponent> ASC=AbilitySystem();
    const bool bCloseWheel=IsGameplayWheelOpen();
    // CloseWheel(false) owns exactly one epoch advance. Any additional explicit cancellation wins.
    const uint64 ExpectedEpoch=InputEpoch+(bCloseWheel ? 1:0);
    TGuardValue<bool> Handoff(bTraversalCloseHandoff,true);
    TGuardValue<bool> Released(bTraversalCloseReleased,false);
    TGuardValue<FKey> PhysicalKey(TraversalCloseKey,Key);
    EndCameraAdjustment();
    if (bCloseWheel) CloseWheel(false);
    const auto IsCurrent=[&]() {
        return InputEpoch==ExpectedEpoch && !bTraversalCloseReleased
            && Owner.IsValid() && Owner.Get()==Player() && Owner->IsLocalController()
            && Pawn.IsValid() && Owner->GetPawn()==Pawn.Get() && Pawn->GetController()==Owner.Get()
            && ASC.IsValid() && AbilitySystem()==ASC.Get() && ASC->GetAvatarActor()==Pawn.Get()
            && !bCameraAdjustment && !IsGameplayWheelOpen() && !Owner->IsGameplayAbilityInputBlocked();
    };
    // The previous input frame cached the overlay's suppression. Refresh its actual
    // controller-owned gate before the same physical press reaches a skill, then validate
    // again: projection observers may cancel input, replace the pawn, or open another UI.
    if (IsCurrent()) ASC->SetAbilityInputSuppressed(Owner->IsGameplayAbilityInputBlocked());
    const bool bCurrent=IsCurrent();
    if (!bCurrent && !bTraversalCloseReleased) SuppressedKeys.Add(Key);
    return bCurrent;
}
void UMythicControlsComponent::BeginCameraAdjustment() {
    if (bCameraAdjustment || !Player() || !Player()->IsLocalController()) return;
    CancelHeldInput(); bCameraAdjustment=true;
    if (auto* ASC=AbilitySystem()) ASC->ClearAbilityInput();
    OnCameraAdjustmentChanged.Broadcast(true);
}
void UMythicControlsComponent::EndCameraAdjustment() {
    if (!bCameraAdjustment) return; bCameraAdjustment=false;
    TArray<FKey> Remove; for (const auto& Pair:Presses) if (Pair.Value.Control==EMythicControl::Primary || Pair.Value.Control==EMythicControl::Secondary) Remove.Add(Pair.Key);
    for (const FKey Key:Remove) { HeldActions.Remove(Presses.FindChecked(Key).Control); Presses.Remove(Key); SuppressedKeys.Add(Key); }
    OnCameraAdjustmentChanged.Broadcast(false);
}
UMythicNameplateDirector *UMythicControlsComponent::GetNameplateDirector() const {
    const AMythicPlayerController *PC = Player();
    ULocalPlayer *LocalPlayer = PC ? PC->GetLocalPlayer() : nullptr;
    return LocalPlayer ? LocalPlayer->GetSubsystem<UMythicNameplateDirector>() : nullptr;
}

bool UMythicControlsComponent::BeginPlacement(UMythicInventoryComponent& From, int32 Slot) {
    auto* PC = Player();
    auto* Layout = PC ? PC->FindLocalHUDLayout() : nullptr;
    if (!Layout || !Placement.Begin(*PC, From, Slot)) return false;
    Layout->HandleMenuAction();
    return true;
}

bool UMythicControlsComponent::SplitsInteraction(const FMythicNameplateActionRailProjection &Rail) const {
    if (!OnePressActions() || !Rail.ShowsSecondVerb() || !Rail.FindInteractionAction(true)
        || !Rail.FindInteractionAction(false)) return false;
    const auto *PC = Player();
    const auto *Input = PC && PC->GetLocalPlayer() ? UCommonInputSubsystem::Get(PC->GetLocalPlayer()) : nullptr;
    const bool bPad = Input && Input->GetCurrentInputType() == ECommonInputType::Gamepad;
    return GetEffectiveKey(EMythicControl::Inspect, bPad).IsValid();
}

void UMythicControlsComponent::CaptureAlternate(FMythicControlPress &Press) const {
    const auto *Director = GetNameplateDirector();
    const auto *Rail = Director ? Director->GetDisplayedInteractionActionRail() : nullptr;
    if (!Rail || !SplitsInteraction(*Rail)) return;
    const auto *Action = Rail->FindInteractionAction(true);
    Press.Subject = Rail->Instance;
    Press.Alternate = Action->ActionTag;
    Press.Revision = Action->OfferRevision;
}

void UMythicControlsComponent::StartAlternate(const FMythicControlPress &Press) {
    if (AssistedStart) {
        CancelInteraction();
        return;
    }
    const auto *PC = Player();
    if (!PC || PC->IsGameplayAbilityInputBlocked() || InteractionHoldSeconds > 0.f) return;
    auto *Director = GetNameplateDirector();
    const auto *Rail = Director ? Director->GetDisplayedInteractionActionRail() : nullptr;
    if (!Rail || Rail->Instance != Press.Subject || !SplitsInteraction(*Rail)) return;
    const auto *Action = Rail->FindInteractionAction(true);
    if (Action->ActionTag != Press.Alternate || Action->OfferRevision != Press.Revision) return;
    if (!Action->bAvailable) {
        Director->ExecuteDisplayedInteractionAction(true, Press.Subject, Press.Alternate, Press.Revision);
        return;
    }

    InteractionSubject = Press.Subject;
    HoldInteractionAction = Press.Alternate;
    HoldInteractionRevision = Press.Revision;
    InteractionHoldSeconds = Action->HoldDurationSeconds;
    if (!Director->BeginDisplayedInteractionHold() || !HoldInteractionAction.IsValid()) {
        CancelInteraction();
        return;
    }
    bInteractionHoldStarted = true;
    AssistedStart = FPlatformTime::Seconds();
}

void UMythicControlsComponent::BeginInteraction(const FInputActionInstance &Instance) {
    if (AssistedStart) {
        CancelInteraction();
        return;
    }
    const float ElapsedAtStart = Instance.GetElapsedTime();
    const float FirstFrameHoldSeconds = ElapsedAtStart - InteractionTapReleaseElapsedTime.Get(0.0f);
    CancelInteraction();
    AMythicPlayerController *PC = Player();
    if (!PC || bCancelingInput || IsGameplayWheelOpen() || bCameraAdjustment) return;
    if (auto *Life = DownedOwner()) {
        if (OnePressActions()) AskToGiveIn(*Life);
        else {
            BeginGivingIn(Life);
            SetHoldTiming(Instance, FirstFrameHoldSeconds);
        }
        return;
    }
    if (PC->IsGameplayAbilityInputBlocked()) return;

    if (Placement.IsActive()) {
        Placement.Update(*PC, true);
        return;
    }

    if (auto* Seat = PC->GetPawn<AMythicRiddenPawn>()) {
        Seat->ServerDismount();
        return;
    }
    UMythicNameplateDirector *Director = GetNameplateDirector();
    const FMythicNameplateActionRailProjection *Rail = Director ? Director->GetDisplayedInteractionActionRail() : nullptr;
    if (!Rail) {
        return;
    }
    const FMythicNameplateActionProjection *Tap = Rail->FindInteractionAction(false);
    const FMythicNameplateActionProjection *Hold = Rail->FindInteractionAction(true);
    if (!Hold || (!Hold->bAvailable && !Tap) || SplitsInteraction(*Rail)) {
        if (const FMythicNameplateActionProjection *Action = Tap ? Tap : Hold) {
            Director->ExecuteDisplayedInteractionAction(!Tap, Rail->Instance, Action->ActionTag, Action->OfferRevision);
        }
        return;
    }
    if (Tap) {
        TapInteractionAction = Tap->ActionTag;
        TapInteractionRevision = Tap->OfferRevision;
    }
    InteractionSubject = Rail->Instance;
    HoldInteractionAction = Hold->ActionTag;
    HoldInteractionRevision = Hold->OfferRevision;
    InteractionHoldSeconds = Hold->HoldDurationSeconds;
    const bool bHoldAvailable = Hold->bAvailable;
    if (bHoldAvailable && (!Director->BeginDisplayedInteractionHold() || !HoldInteractionAction.IsValid())) {
        CancelInteraction();
        return;
    }
    bInteractionHoldStarted = bHoldAvailable;
    if (bHoldAvailable && !TapInteractionAction.IsValid() && OnePressActions()) {
        AssistedStart = FPlatformTime::Seconds();
    }
    SetHoldTiming(Instance, FirstFrameHoldSeconds);
}

UMythicLifeComponent *UMythicControlsComponent::DownedOwner() const {
    const auto *PC = Player();
    if (!PC || PC->IsWorldInputBlocked()) return nullptr;
    auto *Life = UMythicLifeComponent::FindHealthComponent(PC->GetPawn());
    return Life && Life->IsDowned() && Life->GetLifeState().BleedOutAt > 0. ? Life : nullptr;
}

void UMythicControlsComponent::BeginGivingIn(UMythicLifeComponent *Life) {
    if (!Life || Life != DownedOwner()) return;
    GivingIn = Life;
    FallDeadline = Life->GetLifeState().BleedOutAt;
    InteractionHoldSeconds = GetDefault<UMythicCombatSettings>()->GiveInHoldSeconds;
    Life->ServerStartGivingIn(FallDeadline);
}

void UMythicControlsComponent::AskToGiveIn(UMythicLifeComponent &Life) {
    if (GiveInQuestion.IsValid()) return;
    auto *Prompt = FMythicUIStyle::PushConfirmPrompt(Player()->GetLocalPlayer());
    if (!Prompt) return;
    GiveInQuestion = Prompt;
    AskedLife = &Life;
    AskedDeadline = Life.GetLifeState().BleedOutAt;
    Prompt->Ask(NSLOCTEXT("Mythic", "SurrenderQuestion", "Give in?"),
        NSLOCTEXT("Mythic", "SurrenderCost", "You will die when the circle fills. Press the same button again to cancel."),
        NSLOCTEXT("Mythic", "GiveIn", "Give in"), NSLOCTEXT("Mythic", "WaitForRescue", "Wait for help"),
        FMythicPromptAnswered::CreateWeakLambda(this, [this](EMythicPromptAnswer Answer) {
            GiveInQuestion.Reset();
            const auto Body = AskedLife;
            const double Deadline = AskedDeadline;
            AskedLife.Reset();
            AskedDeadline = 0.;
            if (Answer != EMythicPromptAnswer::Confirmed || !GetWorld()) return;
            // CommonUI reports the answer before returning game input.
            GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this, Body, Deadline] {
                if (!OnePressActions() || !Body.IsValid() || DownedOwner() != Body.Get()
                    || Body->GetLifeState().BleedOutAt != Deadline || InteractionHoldSeconds > 0.f) return;
                BeginGivingIn(Body.Get());
                AssistedStart = FPlatformTime::Seconds();
            }));
        }));
}

void UMythicControlsComponent::FinishGivingIn(bool bCompleted) {
    auto *Life = GivingIn.Get();
    const double Deadline = FallDeadline;
    GivingIn.Reset();
    FallDeadline = 0.;
    bCompleted = bCompleted && Life && Life == DownedOwner() && Life->GetLifeState().BleedOutAt == Deadline;
    if (bCompleted) OnGiveInProgress.Broadcast(1.f, InteractionHoldSeconds);
    OnGiveInProgress.Broadcast(0.f, InteractionHoldSeconds);
    if (Life) Life->ServerFinishGivingIn(Deadline, bCompleted);
}

void UMythicControlsComponent::SetHoldTiming(const FInputActionInstance &Instance, float FirstFrameHoldSeconds) {
    // Enhanced Input has counted this frame already.
    InteractionElapsedAtStart = Instance.GetElapsedTime();
    const float FirstFrameSeconds = FMath::Max(0.0f, FirstFrameHoldSeconds);
    for (UInputTrigger *Trigger : Instance.GetTriggers()) {
        if (auto *HoldTrigger = Cast<UInputTriggerHold>(Trigger)) {
            HoldTrigger->HoldTimeThreshold = FirstFrameSeconds + InteractionHoldSeconds;
        } else if (auto *TapTrigger = Cast<UInputTriggerTap>(Trigger)) {
            TapTrigger->TapReleaseTimeThreshold = FirstFrameSeconds + GetInteractionTapWindow(InteractionHoldSeconds);
        }
    }
}

bool UMythicControlsComponent::IsCapturedContextActionCurrent(const FMythicNameplateActionRailProjection &Rail) const {
    if (Rail.Instance != InteractionSubject) {
        return false;
    }
    const auto ContainsOffer = [&Rail](FGameplayTag Tag, uint32 Revision) {
        return Rail.Actions.ContainsByPredicate([Tag, Revision](const FMythicNameplateActionProjection &Action) {
            return Action.ActionTag == Tag && Action.OfferRevision == Revision;
        });
    };
    return ContainsOffer(HoldInteractionAction, HoldInteractionRevision)
        && (!TapInteractionAction.IsValid() || ContainsOffer(TapInteractionAction, TapInteractionRevision));
}

void UMythicControlsComponent::UpdateInteraction(const FInputActionInstance &Instance) {
    if (InteractionTapReleaseElapsedTime.IsSet()) {
        // A press on the frame after a Tap goes straight from Triggered to Ongoing.
        BeginInteraction(Instance);
        return;
    }
    if (InteractionHoldSeconds <= 0.0f) {
        return;
    }
    if (!AssistedStart) ReportInteraction(FMath::Max(0.0f, Instance.GetElapsedTime() - InteractionElapsedAtStart));
}

void UMythicControlsComponent::AdvanceAssistance() {
    if (auto *Prompt = GiveInQuestion.Get()) {
        const auto *Life = AskedLife.Get();
        if (!Life || !Life->IsDowned() || Life->GetLifeState().BleedOutAt != AskedDeadline
            || !Player() || UMythicLifeComponent::FindHealthComponent(Player()->GetPawn()) != Life) {
            Prompt->Answer(EMythicPromptAnswer::Dismissed);
        }
        return;
    }
    if (!AssistedStart) return;
    if (!OnePressActions() || !Player() || Player()->IsWorldInputBlocked() || InteractionHoldSeconds <= 0.f) {
        CancelInteraction();
        return;
    }
    const double Start = *AssistedStart;
    const float Elapsed = float(FPlatformTime::Seconds() - Start);
    ReportInteraction(Elapsed);
    if (!AssistedStart || *AssistedStart != Start || Elapsed < InteractionHoldSeconds) return;
    if (FallDeadline > 0.) FinishGivingIn(true);
    else FinishAction(true);
    CancelInteraction();
}

void UMythicControlsComponent::ReportInteraction(float HeldSeconds) {
    if (FallDeadline > 0.) {
        const auto *Life = DownedOwner();
        if (!Life || Life != GivingIn.Get() || Life->GetLifeState().BleedOutAt != FallDeadline) CancelInteraction();
        else OnGiveInProgress.Broadcast(FMath::Min(1.f, HeldSeconds / InteractionHoldSeconds), InteractionHoldSeconds);
        return;
    }
    AMythicPlayerController *PC = Player();
    if (!PC || PC->IsGameplayAbilityInputBlocked()) {
        CancelInteraction();
        return;
    }
    UMythicNameplateDirector *Director = GetNameplateDirector();
    const FMythicNameplateActionRailProjection *Rail = Director ? Director->GetDisplayedInteractionActionRail() : nullptr;
    if (!Rail) {
        CancelInteraction();
        return;
    }
    if (bInteractionHoldStarted && Rail->Instance == InteractionSubject) {
        const FMythicNameplateActionProjection *BlockedHold = Rail->Actions.FindByPredicate(
            [this](const FMythicNameplateActionProjection &Action) {
                return Action.ActionTag == HoldInteractionAction && !Action.bAvailable;
            });
        if (BlockedHold) {
            PC->PresentContextActionRejection(Rail->Instance, BlockedHold->ActionTag, BlockedHold->UnavailableReason);
            CancelInteraction();
            return;
        }
    }
    if (!IsCapturedContextActionCurrent(*Rail)) {
        CancelInteraction();
        return;
    }
    const float FillDurationSeconds = GetContextInteractionFillDuration(InteractionHoldSeconds, TapInteractionAction);
    const float ProgressStart = InteractionHoldSeconds - FillDurationSeconds;
    const float Progress = FMath::Clamp((HeldSeconds - ProgressStart) / FillDurationSeconds, 0.0f, 1.0f);
    OnInteractionHoldProgress.Broadcast(InteractionSubject, HoldInteractionAction, Progress, FillDurationSeconds);
}

void UMythicControlsComponent::TriggerInteraction(const FInputActionInstance &Instance) {
    // The hold trigger fires while pressed and the tap trigger on release.
    const bool bHeld = Instance.GetValue().Get<bool>();
    if (!AssistedStart) {
        if (FallDeadline > 0.) FinishGivingIn(bHeld);
        else FinishAction(bHeld);
        CancelInteraction();
    }
    if (!bHeld) InteractionTapReleaseElapsedTime = Instance.GetElapsedTime();
}

void UMythicControlsComponent::ReleaseInteraction() {
    if (AssistedStart) InteractionTapReleaseElapsedTime.Reset();
    else CancelInteraction();
}

void UMythicControlsComponent::FinishAction(bool bHeld) {
    const auto *PC = Player();
    if (!PC || PC->IsGameplayAbilityInputBlocked() || InteractionHoldSeconds <= 0.f) return;
    auto *Director = GetNameplateDirector();
    const auto *Rail = Director ? Director->GetDisplayedInteractionActionRail() : nullptr;
    const FGameplayTag Action = bHeld ? HoldInteractionAction : TapInteractionAction;
    if (!Action.IsValid() || !Rail || !IsCapturedContextActionCurrent(*Rail)) return;
    const FMythicEntityPresentationInstance Subject = InteractionSubject;
    const uint32 OfferRevision = bHeld ? HoldInteractionRevision : TapInteractionRevision;
    if (bHeld && bInteractionHoldStarted) {
        const float FillDurationSeconds = GetContextInteractionFillDuration(InteractionHoldSeconds, TapInteractionAction);
        OnInteractionHoldProgress.Broadcast(Subject, Action, 1.f, FillDurationSeconds);
    }
    Director->ExecuteDisplayedInteractionAction(bHeld, Subject, Action, OfferRevision);
}

bool UMythicControlsComponent::InterruptInteraction(const FMythicEntityPresentationInstance &Subject, FGameplayTag Action, uint32 Revision) {
    if (InteractionSubject != Subject || HoldInteractionAction != Action || HoldInteractionRevision != Revision) return false;
    CancelInteraction();
    return true;
}

void UMythicControlsComponent::CancelInteraction() {
    AssistedStart.Reset();
    if (FallDeadline > 0.) FinishGivingIn(false);
    const float FillDurationSeconds = GetContextInteractionFillDuration(InteractionHoldSeconds, TapInteractionAction);
    const FMythicEntityPresentationInstance Subject = InteractionSubject;
    InteractionSubject.Reset();
    const FGameplayTag Hold = HoldInteractionAction;
    HoldInteractionAction = FGameplayTag();
    TapInteractionAction = FGameplayTag();
    InteractionTapReleaseElapsedTime.Reset();
    HoldInteractionRevision = 0;
    bInteractionHoldStarted = false;
    InteractionElapsedAtStart = 0.0f;
    TapInteractionRevision = 0;
    InteractionHoldSeconds = 0.0f;

    if (Hold.IsValid()) {
        if (UMythicNameplateDirector *Director = GetNameplateDirector()) {
            Director->CancelFocusedContextActionHold(Hold);
        }
        OnInteractionHoldProgress.Broadcast(Subject, Hold, 0.0f, FillDurationSeconds);
    }
}
FText UMythicControlsComponent::ReviewBinding(EMythicControl Control, bool bGamepad, FKey Key, EMythicControl &Swap) const {
    Swap = EMythicControl::Count;
    const auto *Settings = GetDefault<UMythicControlsSettings>();
    if (!UserSettings.IsValid() || !UserSettings->GetActiveKeyProfile()
        || !UserSettings->GetActiveKeyProfile()->FindKeyMappingRow(UMythicControlsSettings::MappingName(Control, bGamepad))) {
        return NSLOCTEXT("Controls", "NoProfile", "The input profile is unavailable.");
    }
    if (!Settings->CanAssign(Control, bGamepad) || Key.IsAxis1D() || Key.IsAxis2D() || Key.IsAxis3D()
        || (Key.IsValid() && Key.IsGamepadKey() != bGamepad)) {
        return NSLOCTEXT("Controls", "InvalidKey", "Choose a button on the same input device.");
    }
    if (!Key.IsValid()) {
        if (bGamepad && Control == EMythicControl::CharacterMenu) {
            return NSLOCTEXT("Controls", "KeepGear", "Choose a replacement so you can reach Gear, Map and Journal.");
        }
        if (bGamepad && Control == EMythicControl::Inspect) {
            return NSLOCTEXT("Controls", "KeepRoad", "Choose a replacement so you can open Road.");
        }
        return Control == EMythicControl::SystemMenu
            ? NSLOCTEXT("Controls", "KeepSystemMenu", "Choose a replacement so you can open Settings again.")
            : FText::GetEmpty();
    }
    const FKey Previous = GetEffectiveKey(Control, bGamepad);
    if (Previous == Key) return FText::GetEmpty();

    const auto Conflict = [this, bGamepad](EMythicControl C, FKey Proposed, EMythicControl Except) {
        return EffectiveBindings.FindByPredicate([&](const FMythicControlBinding &Other) {
            return Other.Control != C && Other.Control != Except && (bGamepad ? Other.Gamepad : Other.Keyboard) == Proposed;
        });
    };
    const auto *Other = Conflict(Control, Key, EMythicControl::Count);
    if (!Other) return FText::GetEmpty();
    if (!Previous.IsValid() || Conflict(Control, Key, Other->Control) || Conflict(Other->Control, Previous, Control)) {
        return FText::Format(NSLOCTEXT("Controls", "Conflict", "Already assigned to {0}."), Other->Label);
    }
    Swap = Other->Control;
    return FText::GetEmpty();
}

bool UMythicControlsComponent::RemapControl(EMythicControl C, bool bGamepad, FKey Key, FText &Error) {
    EMythicControl Swap;
    Error = ReviewBinding(C, bGamepad, Key, Swap);
    if (!Error.IsEmpty()) return false;
    if (const auto *Other = GetDefault<UMythicControlsSettings>()->Find(Swap)) {
        Error = FText::Format(NSLOCTEXT("Controls", "Conflict", "Already assigned to {0}."), Other->Label);
        return false;
    }
    CancelHeldInput(); FMapPlayerKeyArgs Args; Args.MappingName=UMythicControlsSettings::MappingName(C,bGamepad); Args.Slot=EPlayerMappableKeySlot::First;
    Args.NewKey=Key; Args.ProfileIdString=UserSettings->GetActiveKeyProfileId(); Args.bCreateMatchingSlotIfNeeded=false;
    FGameplayTagContainer Failures; UserSettings->MapPlayerKey(Args,Failures);
    if (!Failures.IsEmpty()) { Error=NSLOCTEXT("Controls","Rejected","The input profile could not apply this binding."); return false; }
    RefreshMappings(); UserSettings->AsyncSaveSettings(); return true;
}
void UMythicControlsComponent::ResetMappings() {
    if (!UserSettings.IsValid()) return; CancelHeldInput();
    for (const auto& Binding:GetDefault<UMythicControlsSettings>()->Bindings) if (UMythicControlsSettings::IsAvailable(Binding.Control)) for (bool bGamepad:{false,true}) if ((bGamepad ? Binding.Gamepad:Binding.Keyboard).IsValid()) {
        FMapPlayerKeyArgs Args; Args.MappingName=UMythicControlsSettings::MappingName(Binding.Control,bGamepad); Args.Slot=EPlayerMappableKeySlot::First; Args.ProfileIdString=UserSettings->GetActiveKeyProfileId();
        FGameplayTagContainer Failures; UserSettings->ResetAllPlayerKeysInRow(Args,Failures);
    }
    RefreshMappings(); UserSettings->AsyncSaveSettings();
}
bool UMythicControlsComponent::SwapControls(EMythicControl First,EMythicControl Second,bool bGamepad,FText& Error) {
    const FKey A = GetEffectiveKey(First, bGamepad);
    const FKey B = GetEffectiveKey(Second, bGamepad);
    EMythicControl Swap;
    Error = ReviewBinding(First, bGamepad, B, Swap);
    if (!Error.IsEmpty()) return false;
    if (Swap != Second || !B.IsValid() || Swap == EMythicControl::Count) {
        Error = NSLOCTEXT("Controls", "SwapChanged", "The binding changed. Choose the key again.");
        return false;
    }
    CancelHeldInput();
    bool bSucceeded=false;
    {
        // Both profile writes finish before Enhanced Input's deferred rebuild can expose either mapping.
        TGuardValue<bool> Guard(bEditingMappings,true);
        auto Map=[&](EMythicControl C,FKey Key) {
            FMapPlayerKeyArgs Args; Args.MappingName=UMythicControlsSettings::MappingName(C,bGamepad); Args.Slot=EPlayerMappableKeySlot::First;
            Args.NewKey=Key; Args.ProfileIdString=UserSettings->GetActiveKeyProfileId(); Args.bCreateMatchingSlotIfNeeded=false;
            FGameplayTagContainer Failures; UserSettings->MapPlayerKey(Args,Failures); return Failures.IsEmpty();
        };
        bSucceeded=Map(First,B) && Map(Second,A);
        if (!bSucceeded) { Map(First,A); Map(Second,B); }
    }
    RefreshMappings();
    if (bSucceeded) UserSettings->AsyncSaveSettings(); else Error=NSLOCTEXT("Controls","SwapFailed","Could not swap the two bindings. Your previous choices are still active.");
    return bSucceeded;
}
void UMythicControlsComponent::OpenControlsPage() { if (auto* PC=Player()) if (auto* HUD=PC->FindLocalHUDLayout()) HUD->OpenMenuOnPage(TEXT("Settings")); }
