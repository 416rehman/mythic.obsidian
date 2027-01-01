#include "MythicGameplayWheel.h"
#include "UI/MythicSignalPalette.h"
#include "UI/Controls/MythicModalInputProcessor.h"
#include "Input/MythicControlsComponent.h"
#include "Player/MythicPlayerState.h"
#include "World/Camping/MythicTags_Camping.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Engine/World.h"
#include "UnrealClient.h"
#include "TimerManager.h"
#include "CommonInputSubsystem.h"
#include "CommonTextBlock.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Image.h"
#include "Components/RichTextBlock.h"
#include "Itemization/Affixes/MythicItemizationDataRegistrySubsystem.h"
#include "Itemization/Inventory/Fragments/Actionable/ConsumableEffectFragment.h"
#include "UI/Inventory/MythicItemComparisonPresentation.h"
#include "Components/SizeBox.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Framework/Application/SlateUser.h"
#include "GameFramework/PlayerController.h"
#include "Input/MythicCombatUtilityComponent.h"
#include "GameFramework/Pawn.h"
#include "UI/Widgets/MythicClothImage.h"
#include "UI/Widgets/MythicIllustration.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"
#include "UI/MythicTags_UI.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "Widgets/CommonActivatableWidgetContainer.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UI/Controls/MythicControlGlyph.h"
#include "UI/Controls/MythicQuickUseHudCell.h"
#include "Components/HorizontalBox.h"
#include "Components/VerticalBox.h"
#include "GAS/MythicTagComponent.h"

namespace {
constexpr int32 SleepHoursPerDay = ETimespan::TicksPerDay / ETimespan::TicksPerHour;

constexpr int32 Directions = static_cast<int32>(EMythicPingIntent::Acknowledge) + 1;
constexpr double SectorDegrees = 360. / Directions;
constexpr int32 CardinalStep = Directions / 4;

void PaintRemedy(UMythicIllustration *Image, const FMythicQuickUseEntry &Entry) {
    if (!UMythicIllustration::Paint(Image, Entry.Key.Definition)) Image->SetIcon(Entry.Icon);
}

void ShowChoicePart(UWidget *Part, bool bShow) {
    UMythicUIManagerSubsystem::Transition(Part, bShow ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
}
}

void UMythicWheelChoice::Clear() {
    UMythicUIManagerSubsystem::CancelTransition(Stamp);
    Stamp->SetVisibility(ESlateVisibility::Collapsed);
    Pin->SetVisibility(ESlateVisibility::Collapsed);
    Icon->SetIcon(nullptr);
    Icon->SetVisibility(ESlateVisibility::Collapsed);
    Count->SetText(FText::GetEmpty());
    Hour->SetText(FText::GetEmpty());
    SetRenderOpacity(1.f);
}

void UMythicWheelChoice::ShowMark(const FSlateBrush &Mark) {
    Icon->SetBrush(Mark);
    Icon->SetVisibility(ESlateVisibility::HitTestInvisible);
}

void UMythicWheelChoice::ShowHour(int32 Value) {
    FNumberFormattingOptions Digits;
    Digits.SetMinimumIntegralDigits(2);
    Hour->SetText(FText::AsNumber(Value, &Digits));
}

void UMythicWheelChoice::ShowEntry(const FMythicQuickUseEntry &Entry) {
    PaintRemedy(Icon, Entry);
    Icon->SetVisibility(ESlateVisibility::HitTestInvisible);
    SetStock(Entry.Quantity);
}

void UMythicWheelChoice::SetStock(int32 Quantity) {
    Count->SetText(UMythicQuickUseHudCell::StockLabel(Quantity));
    SetRenderOpacity(Quantity > 0 ? 1.f : SpentOpacity);
}

void UMythicWheelChoice::SetSelected(bool bSelected) {
    ShowChoicePart(Stamp, bSelected);
}

void UMythicWheelChoice::SetPinned(bool bPinned) {
    Pin->SetVisibility(bPinned ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
}

UMythicGameplayWheel::UMythicGameplayWheel(const FObjectInitializer& Initializer):Super(Initializer) {
    SetIsFocusable(true);
    InputConfig=EMythicWidgetInputMode::GameAndMenu;
    GameMouseCaptureMode=EMouseCaptureMode::NoCapture;
}

void UMythicGameplayWheel::NativeOnInitialized() { Super::NativeOnInitialized(); BindChoices(); }

TOptional<FUIInputConfig> UMythicGameplayWheel::GetDesiredInputConfig() const {
    FUIInputConfig Config(ECommonInputMode::All,EMouseCaptureMode::NoCapture);
    Config.bIgnoreLookInput=true; Config.bIgnoreMoveInput=false;
    return Config;
}

bool UMythicGameplayWheel::BindChoices() {
    if (!Cells.IsEmpty()) return Cells.Num() == Directions && AuthoredDiameter > 0;
    if (!WheelCanvas || !WheelSize || !ItemPreview) return false;
    // Clockwise from north. Decoration can move anywhere in the designer's tree.
    for (int32 Index = 0; Index < WheelCanvas->GetChildrenCount(); ++Index) {
        if (auto *Choice = Cast<UMythicWheelChoice>(WheelCanvas->GetChildAt(Index))) Cells.Add(Choice);
    }
    if (Cells.Num() != Directions) return false;
    ChoiceSize = CastChecked<UCanvasPanelSlot>(Cells[0]->Slot)->GetSize();
    AuthoredDiameter = WheelSize->GetWidthOverride();
    PreviewWidth = ItemPreview->GetWidthOverride();
    PreviewHeight = ItemPreview->GetMaxDesiredHeight();
    return AuthoredDiameter > 0;
}

void UMythicGameplayWheel::HandleViewportResize(FViewport*,uint32) { QueueLayout(); }
void UMythicGameplayWheel::QueueLayout() {
    if (!bOpen || !GetWorld()) return;
    GetWorld()->GetTimerManager().ClearTimer(LayoutTimer);
    LayoutTimer=GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateUObject(this,&ThisClass::RefreshLayout));
}
void UMythicGameplayWheel::RefreshLayout() {
    if (!bOpen || !WheelSize || !SafeContent) return;
    FVector2D Available=SafeContent->GetCachedGeometry().GetLocalSize();
    if (Available.X<=0 || Available.Y<=0) Available=UWidgetLayoutLibrary::GetPlayerScreenWidgetGeometry(GetOwningPlayer()).GetLocalSize();
    if (Available.X<=0 || Available.Y<=0) return;
    // Keep both panels anchored while the player is steering, even when a new preview is much taller.
    Face->ForceLayoutPrepass();
    const double Foot = FMath::Max(0., Face->GetDesiredSize().Y - WheelSize->GetHeightOverride());
    const auto *Rules = GetDefault<UMythicControlsSettings>();
    const double Side = Available.X * .5;
    // Keep effects beside the gesture. On a very short screen use the free flank instead.
    const bool bStack = Opener == EMythicControl::Heal && !Entries.IsEmpty()
        && Available.Y >= PreviewHeight + Foot + AuthoredDiameter * Rules->WheelMinimumScale;
    const double Reserve = bStack ? PreviewHeight : 0.;
    const double Scale = FMath::Clamp(FMath::Min(Side, Available.Y - Foot - Reserve) / AuthoredDiameter,
                                       double(Rules->WheelMinimumScale), 1.);
    const double Diameter = AuthoredDiameter * Scale;
    WheelCenter = FVector2D(Diameter * .5);
    PointerNeutralRadius = WheelCenter.X * Rules->WheelNeutralRadius;
    WheelSize->SetWidthOverride(Diameter);
    WheelSize->SetHeightOverride(Diameter);
    for (UMythicWheelChoice *Cell : Cells) CastChecked<UCanvasPanelSlot>(Cell->Slot)->SetSize(ChoiceSize * Scale);

    const double Offset = FMath::Min(Side * .5, FMath::Max(0., Side - Diameter * .5));
    const double X = bWheelRight ? Offset : -Offset;
    const double Width = FMath::Min(double(PreviewWidth), Side);
    const double Y = bStack ? (Diameter + Foot - Reserve) * .5 : -PreviewHeight * .5;
    CastChecked<UCanvasPanelSlot>(Face->Slot)->SetPosition({X, -Reserve * .5});
    CastChecked<UCanvasPanelSlot>(ItemPreview->Slot)->SetPosition({bStack ? X : -X, Y});
    ItemPreview->SetWidthOverride(Width);
    ShowChoicePart(SafeContent, true);
    if (!bAcceptPointer) UMythicUIManagerSubsystem::NextFrame(FSimpleDelegate::CreateUObject(this, &ThisClass::PlaceCursor));
}

void UMythicGameplayWheel::PlaceCursor() {
    if (!bOpen || bAcceptPointer || !GetOwningLocalPlayer()) return;
    bAcceptPointer = true;
    if (!bCentreCursor) return;
    bCentreCursor = false;
    // Only touch our user's pointer in a focused game. Never pull it back on a page or window change.
    const auto *Input = UCommonInputSubsystem::Get(GetOwningLocalPlayer());
    if ((Input && !Input->IsUsingPointerInput()) || !HasUserFocus(GetOwningPlayer()) || !GetOwningPlayer()->ShouldShowMouseCursor()) return;
    if (const auto User = GetOwningLocalPlayer()->GetSlateUser()) {
        const auto &Geometry = WheelCanvas->GetCachedGeometry();
        if (!Geometry.GetLocalSize().IsNearlyZero()) User->SetCursorPosition(Geometry.LocalToAbsolute(WheelCenter));
    }
}

void UMythicGameplayWheel::OpenFor(UMythicControlsComponent* Owner,const FMythicWheelOpenToken& Token) {
    CloseWithoutCommit();
    if (!IsValid(Owner) || !Owner->IsWheelOpenCurrent(Token)
        || !UMythicControlsComponent::IsWheel(Token.Control)) return;
    Controls=Owner; Opener=Token.Control;
    const uint64 OpeningSerial=++OpenSerial;
    const TWeakObjectPtr<UMythicControlsComponent> ExpectedOwner=Owner;
    const auto Current=[this,ExpectedOwner,Token,OpeningSerial]() {
        return IsValid(this) && OpenSerial==OpeningSerial && ExpectedOwner.IsValid() && Controls==ExpectedOwner
            && ExpectedOwner->IsWheelOpenCurrent(Token);
    };
    if (!BindChoices()) return;
    AimSubject = Token.Subject;
    Aim = Token.Point;
    OpeningKey = Token.Key;
    bCentreCursor = !OpeningKey.IsGamepadKey();
    bAcceptPointer = false;
    bWheelRight = true;
    FVector2D Position;
    if (const auto *Pawn = Token.Pawn.Get(); Pawn && GetOwningPlayer()->ProjectWorldLocationToScreen(Pawn->GetActorLocation(), Position, true)) {
        const auto View = UWidgetLayoutLibrary::GetPlayerScreenWidgetGeometry(GetOwningPlayer());
        bWheelRight = Position.X <= FVector2D(View.GetAbsoluteSize()).X * .5;
    }
    UMythicUIManagerSubsystem::CancelTransition(SafeContent);
    SafeContent->SetRenderOpacity(0.f);
    if (!Current()) { CloseWithoutCommit(); return; }
    QuickUse = Opener == EMythicControl::Heal && GetOwningPlayer()
        ? GetOwningPlayer()->FindComponentByClass<UMythicQuickUseComponent>() : nullptr;
    Entries.Reset();
    if (QuickUse.IsValid()) Entries = QuickUse->GetEntries(true);
    Page=0; Selected=INDEX_NONE;
    FirstWakeHour=INDEX_NONE;
    bGetUp=false;
    if (Opener==EMythicControl::Heal && GetOwningPlayer()) {
        const auto* Player=GetOwningPlayer()->GetPlayerState<AMythicPlayerState>();
        const auto* Clock=GetWorld()->GetSubsystem<UMythicClockSubsystem>();
        if (Clock && Player && Player->GetCombatComponent()) {
            FirstWakeHour=Clock->NextLightHour();
            // Keep the sector's action stable until release, even if we cross dawn or wake in the meantime.
            bGetUp=UMythicTagComponent::Has(Player->GetCombatComponent(), TAG_Status_Sleeping);
            if (bGetUp) Page=HealingPages();
        }
    }
    Stick=GetOwningPlayer() ? FVector2D(GetOwningPlayer()->GetInputAnalogKeyState(EKeys::Gamepad_RightX),-GetOwningPlayer()->GetInputAnalogKeyState(EKeys::Gamepad_RightY)):FVector2D::ZeroVector;
    PageDirection = FilterStick();
    LastSelectionDirection=PageDirection;
    bAwaitFreshDirection=true; bCommitted=false; bOpen=true;
    if (QuickUse.IsValid()) {
        InventoryChanged = QuickUse->OnEntriesChanged.AddUObject(this, &ThisClass::RefreshCounts);
        if (auto *Items = UGameInstance::GetSubsystem<UMythicItemizationDataRegistrySubsystem>(GetGameInstance())) {
            if (!Items->IsCoreSemanticReady()) {
                Items->OnReadinessChanged().AddWeakLambda(this, [this](EMythicItemizationReadiness Stage) {
                    if (Stage == EMythicItemizationReadiness::CoreSemanticReady) RefreshPreviewEffect();
                });
            }
            Items->OnSemanticDataChanged().AddWeakLambda(this, [this](uint64) { RefreshPreviewEffect(); });
        }
    }
    if (auto* Input=UCommonInputSubsystem::Get(GetOwningLocalPlayer())) DeviceHandle=Input->OnInputMethodChangedNative.AddUObject(this,&ThisClass::DeviceChanged);
    RefreshHints(OpeningKey.IsGamepadKey() ? ECommonInputType::Gamepad : ECommonInputType::MouseAndKeyboard);
    RefreshPage();
    if (!Current() || !bOpen) { CloseWithoutCommit(); return; }
    bool Attached=false;
    if (auto* GI=GetGameInstance()) if (auto* Manager=GI->GetSubsystem<UMythicUIManagerSubsystem>()) {
        bOnLayer=true; // Provisional; the exact layer is recorded before activation can call CloseWithoutCommit.
        Attached=Manager->TryAddWidgetInstanceToPlayerLayer(UI_LAYER_GAME_MENU,
            GetOwningPlayer(),this,AttachedLayer);
    }
    if (!Attached || !Current() || !bOpen || !bOnLayer) { CloseWithoutCommit(); return; }
    if (!IsActivated()) ActivateWidget();
    if (!Current() || !bOpen || !IsActivated()) { CloseWithoutCommit(); return; }
    SetUserFocus(GetOwningPlayer());
    if (!Current() || !bOpen) { CloseWithoutCommit(); return; }
    if (!StartModalInput() || !Current() || !bOpen) {
        if (Controls.IsValid()) Controls->CloseWheel(false); else CloseWithoutCommit(); return;
    }
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Open);
    ViewportHandle=FViewport::ViewportResizedEvent.AddUObject(this,&ThisClass::HandleViewportResize); QueueLayout();
}

bool UMythicGameplayWheel::StartModalInput() {
    const TWeakObjectPtr<UMythicGameplayWheel> Weak(this);
    FMythicModalInputProcessor::FRoutes Routes;
    Routes.Key=[Weak](FKey Key,EInputEvent Event,bool Repeat) {
        auto* Self=Weak.Get(); return Self && Self->RouteKey(Key,Event,Repeat).IsEventHandled();
    };
    Routes.Analog=[Weak](const FAnalogInputEvent& Event) {
        auto* Self=Weak.Get(); if (!Self) return false;
        // The original Enhanced Input/navigation path receives left-stick input; do not synthesize or duplicate it.
        if (Event.GetKey()==EKeys::Gamepad_LeftX || Event.GetKey()==EKeys::Gamepad_LeftY) return false;
        return Self->NativeOnAnalogValueChanged(Self->GetCachedGeometry(),Event).IsEventHandled();
    };
    Routes.MouseMove=[Weak](const FPointerEvent& Event) {
        auto* Self=Weak.Get(); return Self && Self->HandlePointer(Event);
    };
    Routes.MouseWheel=[Weak](const FPointerEvent& Event) {
        auto* Self=Weak.Get(); return Self && Self->NativeOnMouseWheel(Self->GetCachedGeometry(),Event).IsEventHandled();
    };
    Routes.FocusLost=[Weak]() {
        if (auto* Self=Weak.Get()) {
            if (auto* Owner=Self->Controls.Get()) { Owner->CloseWheel(false); Owner->CancelHeldInput(); }
            else Self->CloseWithoutCommit();
        }
    };
    ModalProcessor=MakeShared<FMythicModalInputProcessor>(this,MoveTemp(Routes));
    return ModalProcessor->Start();
}
void UMythicGameplayWheel::ReleaseObservers() {
    auto Previous=MoveTemp(ModalProcessor); ModalProcessor.Reset(); if (Previous) Previous->Stop();
    FViewport::ViewportResizedEvent.Remove(ViewportHandle); ViewportHandle.Reset();
    if (GetWorld()) GetWorld()->GetTimerManager().ClearTimer(LayoutTimer);
    if (InventoryChanged.IsValid()) {
        if (QuickUse.IsValid()) QuickUse->OnEntriesChanged.Remove(InventoryChanged);
        if (auto *Items = UGameInstance::GetSubsystem<UMythicItemizationDataRegistrySubsystem>(GetGameInstance())) {
            Items->OnReadinessChanged().RemoveAll(this);
            Items->OnSemanticDataChanged().RemoveAll(this);
        }
    }
    if (auto* Input=UCommonInputSubsystem::Get(GetOwningLocalPlayer())) Input->OnInputMethodChangedNative.Remove(DeviceHandle);
    InventoryChanged.Reset();
    DeviceHandle.Reset();
    Aim.Reset();
    AimSubject = {};
    if (!bOnLayer && ItemPreview) ResetPreview();
}
void UMythicGameplayWheel::CloseWithoutCommit() {
    if (bOpen && !bCommitted) UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Back);
    ++OpenSerial;
    bOpen = false;
    ReleaseObservers();
    const bool WasOnLayer=bOnLayer; bOnLayer=false;
    auto* Layer=AttachedLayer.Get(); AttachedLayer.Reset();
    // Cleanup uses the actual accepted local layer even if possession or the manager's primary player changed.
    if (WasOnLayer && Layer && Layer->GetWidgetList().Contains(this)) Layer->RemoveWidget(*this);
    if (IsActivated()) DeactivateWidget();
}
void UMythicGameplayWheel::NativeOnDeactivated() { ++OpenSerial; const bool WasOpen=bOpen; bOpen=false; ReleaseObservers(); Super::NativeOnDeactivated(); if (WasOpen && Controls.IsValid()) Controls->CloseWheel(false); }
void UMythicGameplayWheel::NativeDestruct() { ReleaseObservers(); Super::NativeDestruct(); }
UWidget* UMythicGameplayWheel::NativeGetDesiredFocusTarget() const { return const_cast<UMythicGameplayWheel*>(this); }
bool UMythicGameplayWheel::NativeOnHandleBackAction() { if (Controls.IsValid()) Controls->CloseWheel(false); else CloseWithoutCommit(); return true; }

int32 UMythicGameplayWheel::HealingPages() const {
    if (Cells.IsEmpty()) return 0;
    if (Entries.IsEmpty()) return FirstWakeHour == INDEX_NONE ? 1 : 0;
    return FMath::DivideAndRoundUp(Entries.Num(), Cells.Num());
}

int32 UMythicGameplayWheel::PageCount() const {
    if (Opener != EMythicControl::Heal || Cells.IsEmpty()) return 1;
    if (FirstWakeHour==INDEX_NONE) return HealingPages();
    return HealingPages() + (bGetUp ? 1 : FMath::DivideAndRoundUp(SleepHoursPerDay,Cells.Num()));
}

int32 UMythicGameplayWheel::ItemIndex(int32 Sector) const {
    if (!Cells.IsValidIndex(Sector) || Opener!=EMythicControl::Heal || Page>=HealingPages()) return INDEX_NONE;
    return Page*Cells.Num()+Sector;
}

int32 UMythicGameplayWheel::SleepHour(int32 Sector) const {
    if (!Cells.IsValidIndex(Sector) || FirstWakeHour==INDEX_NONE || bGetUp) return INDEX_NONE;
    const int32 Offset=(Page-HealingPages())*Cells.Num()+Sector;
    return Offset>=0 && Offset<SleepHoursPerDay ? (FirstWakeHour+Offset)%SleepHoursPerDay : INDEX_NONE;
}

void UMythicGameplayWheel::RefreshCounts() {
    if (!bOpen || !QuickUse.IsValid()) return;
    TMap<FMythicQuickUseKey, const FMythicQuickUseEntry *> Stock;
    for (const auto &Entry : QuickUse->GetEntries(true)) Stock.Add(Entry.Key, &Entry);
    for (auto &Entry : Entries) {
        const auto *Current = Stock.FindRef(Entry.Key);
        Entry.Quantity = Current ? Current->Quantity : 0;
        Entry.Effect = Current ? Current->Effect.Get() : nullptr;
    }
    for (int32 Index = 0; Index < Cells.Num(); ++Index) {
        if (const int32 Item = ItemIndex(Index); Entries.IsValidIndex(Item)) {
            Cells[Index]->SetStock(Entries[Item].Quantity);
        }
    }
    Highlight(Selected);
}

bool UMythicGameplayWheel::IsRestPage() const {
    return FirstWakeHour != INDEX_NONE && Page >= HealingPages();
}

const FSlateBrush *UMythicGameplayWheel::RoadMark(EMythicControl Control, FKey *Direction) {
    if (Direction) *Direction = EKeys::Invalid;
    const auto *Kit = UMythicUIKit::Get();
    const auto *Wheel = Kit ? Kit->GameplayWheelClass.GetDefaultObject() : nullptr;
    if (!Wheel) return nullptr;
    for (const auto &Pair : Wheel->Road) {
        if (Pair.Value.Control != Control) continue;
        if (Direction) {
            switch (Pair.Key) {
            case 0: *Direction = EKeys::Gamepad_RightStick_Up; break;
            case CardinalStep: *Direction = EKeys::Gamepad_RightStick_Right; break;
            case 2 * CardinalStep: *Direction = EKeys::Gamepad_RightStick_Down; break;
            case 3 * CardinalStep: *Direction = EKeys::Gamepad_RightStick_Left; break;
            }
        }
        return &Pair.Value.Symbol;
    }
    return nullptr;
}

bool UMythicGameplayWheel::HasChoice(int32 Index) const {
    if (!Cells.IsValidIndex(Index)) return false;
    if (Opener == EMythicControl::Inspect) {
        const auto *Choice = Road.Find(Index);
        return Choice && Controls.IsValid() && Controls->CanUseRoadAction(Choice->Control)
            && GetDefault<UMythicControlsSettings>()->Find(Choice->Control);
    }
    if (Opener == EMythicControl::Ping) {
        const auto *Kit = UMythicUIKit::Get();
        return Kit && Kit->Signals.Contains(static_cast<EMythicPingIntent>(Index));
    }
    if (IsRestPage()) return bGetUp ? Index == 0 : SleepHour(Index) != INDEX_NONE;
    return Entries.IsValidIndex(ItemIndex(Index));
}

bool UMythicGameplayWheel::CanChoose(int32 Index) const {
    if (!HasChoice(Index)) return false;
    if (Opener == EMythicControl::Ping) return Aim.IsSet();
    if (Opener == EMythicControl::Inspect || IsRestPage()) return true;
    return Entries[ItemIndex(Index)].Quantity > 0;
}

bool UMythicGameplayWheel::CanUseKey(FKey Key) const {
    return Key.IsValid() && OpeningKey != Key && (!Controls.IsValid() || !Controls->KeepsKeyOnWheel(Key));
}

FMythicWheelPageKeys UMythicGameplayWheel::PageKeys(bool bGamepad) const {
    FMythicWheelPageKeys Free;
    for (const auto &Pair : GetDefault<UMythicControlsSettings>()->WheelPageKeys) {
        if (Pair.Previous.IsGamepadKey() != bGamepad || Pair.Next.IsGamepadKey() != bGamepad || Pair.Previous == Pair.Next) continue;
        const bool bPrevious = CanUseKey(Pair.Previous);
        const bool bNext = CanUseKey(Pair.Next);
        if (bPrevious && bNext) return Pair;
        // A custom layout can reserve one button of every pair.
        if (bPrevious && !Free.Previous.IsValid() && Pair.Previous != Free.Next) Free.Previous = Pair.Previous;
        if (bNext && !Free.Next.IsValid() && Pair.Next != Free.Previous) Free.Next = Pair.Next;
    }
    return Free;
}

void UMythicGameplayWheel::RefreshHints(ECommonInputType Device) {
    const bool bPad = Device == ECommonInputType::Gamepad;
    const auto Keys = PageKeys(bPad);
    PreviousPage->ShowKey(EMythicControl::Count, bPad, Keys.Previous);
    NextPage->ShowKey(EMythicControl::Count, bPad, Keys.Next);
    PreviousPage->SetVisibility(Keys.Previous.IsValid() ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    NextPage->SetVisibility(Keys.Next.IsValid() ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    CancelGlyph->SetControl(EMythicControl::SystemMenu);
    CancelGlyph->SetDisplayInputType(Device);
    OpenerGlyph->ShowKey(Opener, OpeningKey.IsGamepadKey(), OpeningKey);
    OpenerGlyph->SetGesture(true, true);
}

void UMythicGameplayWheel::RefreshPage() {
    const bool bSignals = Opener == EMythicControl::Ping;
    const auto *Kit = UMythicUIKit::Get();
    const auto Held = QuickUse.IsValid() ? QuickUse->GetSelected(true) : FMythicQuickUseKey{};
    const bool bRest = IsRestPage();
    const int32 Pages = PageCount();
    PageRow->SetVisibility(Pages > 1 ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    if (Pages > 1) {
        PageLabel->SetText(FText::Format(NSLOCTEXT("Mythic", "WheelPage", "{0} / {1}"),
                                        FText::AsNumber(Page + 1), FText::AsNumber(Pages)));
    }
    Verb->SetText(bSignals ? NSLOCTEXT("Mythic", "WheelSend", "Send")
                  : !bRest ? NSLOCTEXT("Mythic", "WheelSelect", "Select")
                  : bGetUp ? NSLOCTEXT("Mythic", "WheelGetUp", "Get up") : NSLOCTEXT("Mythic", "WheelSleep", "Sleep"));
    for (int32 Index = 0; Index < Cells.Num(); ++Index) {
        auto &Cell = *Cells[Index];
        Cell.Clear();
        if (!HasChoice(Index)) continue;
        if (bSignals) {
            const auto Intent = static_cast<EMythicPingIntent>(Index);
            Cell.ShowMark(FMythicSignalPalette::PartyMark(Intent, Kit->Signals.FindChecked(Intent).Symbol));
            Cell.SetPinned(Index == LastSignal);
        } else if (Opener == EMythicControl::Inspect) {
            Cell.ShowMark(Road.FindChecked(Index).Symbol);
        } else if (bRest) {
            if (bGetUp) Cell.ShowMark(Dawn);
            else Cell.ShowHour(SleepHour(Index));
        } else {
            const auto &Entry = Entries[ItemIndex(Index)];
            Cell.ShowEntry(Entry);
            Cell.SetPinned(Held.IsValid() && Entry.Key == Held);
        }
    }
    Highlight(INDEX_NONE);
}

FText UMythicGameplayWheel::WakeTime(int32 Hour) const {
    FNumberFormattingOptions Digits;
    Digits.SetMinimumIntegralDigits(2);
    return FText::Format(NSLOCTEXT("Mythic", "WheelHour", "Wake at {0}:{1}"),
        FText::AsNumber(Hour, &Digits), FText::AsNumber(0, &Digits));
}

void UMythicGameplayWheel::Highlight(int32 Index) {
    if (!HasChoice(Index)) Index = INDEX_NONE;
    const bool bChanged = Selected != Index;
    if (bChanged && Cells.IsValidIndex(Selected)) Cells[Selected]->SetSelected(false);
    Selected = Index;
    const bool bReady = CanChoose(Index);
    if (Index != INDEX_NONE) {
        Cells[Index]->SetSelected(bReady);
        if (bChanged) {
            Hand->SetRenderTransformAngle(Index * SectorDegrees);
            Hand->Reveal();
            UMythicInterfaceAudioSubsystem::Respond(this, bReady ? EMythicInterfaceSound::FocusSoft : EMythicInterfaceSound::FocusLow);
            const auto *Input = UCommonInputSubsystem::Get(GetOwningLocalPlayer());
            const auto *Rules = GetDefault<UMythicControlsSettings>();
            if (bReady && GetOwningPlayer() && Input && Input->GetCurrentInputType() == ECommonInputType::Gamepad
                && Rules->WheelPulseSeconds > 0) {
                GetOwningPlayer()->PlayDynamicForceFeedback(Rules->WheelPulseStrength, Rules->WheelPulseSeconds, false, false, false, true);
            }
        }
    }
    ShowChoicePart(Hand, bReady);
    ShowChoicePart(Offer, bReady);

    Detail->SetText(CaptionFor(Index, bReady));
    RefreshItemPreview(bReady);
}

FText UMythicGameplayWheel::CaptionFor(int32 Index, bool bReady) const {
    if (Opener == EMythicControl::Ping) {
        if (!Aim.IsSet()) return NSLOCTEXT("Mythic", "WheelOutOfSight", "No clear target");
        if (bReady) return UMythicUIKit::Get()->Signals.FindChecked(static_cast<EMythicPingIntent>(Index)).Command;
        return NSLOCTEXT("Mythic", "WheelSignals", "Signals");
    }
    if (Opener == EMythicControl::Inspect) {
        return bReady ? GetDefault<UMythicControlsSettings>()->Find(Road.FindChecked(Index).Control)->Label
            : NSLOCTEXT("Mythic", "WheelRoad", "Road");
    }
    if (IsRestPage()) {
        if (bGetUp) return NSLOCTEXT("Mythic", "WheelSleeping", "Sleeping");
        return bReady ? WakeTime(SleepHour(Index)) : NSLOCTEXT("Mythic", "WheelSleep", "Sleep");
    }
    if (Index != INDEX_NONE && !bReady) return NSLOCTEXT("Mythic", "WheelSpent", "Used up");
    if (Entries.IsEmpty()) return NSLOCTEXT("Mythic", "NoHealingItems", "No healing items");
    return NSLOCTEXT("Mythic", "WheelHealing", "Healing");
}

void UMythicGameplayWheel::ResetPreview() {
    UMythicUIManagerSubsystem::CancelTransition(ItemPreview);
    ItemPreview->SetVisibility(ESlateVisibility::Collapsed);
    PreviewIcon->SetIcon(nullptr);
    PreviewName->SetText(FText::GetEmpty());
    PreviewCount->SetText(FText::GetEmpty());
    UMythicUIManagerSubsystem::CancelTransition(PreviewEffect);
    PreviewEffect->SetText(FText::GetEmpty());
    PreviewEffect->SetVisibility(ESlateVisibility::Collapsed);
    PreviewDescription->SetText(FText::GetEmpty());
}

void UMythicGameplayWheel::RefreshItemPreview(bool bReady) {
    const int32 Index = ItemIndex(Selected);
    if (!bReady || !Entries.IsValidIndex(Index)) {
        UMythicUIManagerSubsystem::Transition(ItemPreview, ESlateVisibility::Collapsed,
            FSimpleDelegate::CreateUObject(this, &ThisClass::ResetPreview));
        return;
    }
    const auto& Entry=Entries[Index];
    PreviewName->SetText(Entry.Name);
    PreviewCount->SetText(FText::Format(NSLOCTEXT("Mythic", "WheelStock", "×{0}"),FText::AsNumber(Entry.Quantity)));
    RefreshPreviewEffect();
    PreviewDescription->SetText(Entry.Description);
    PaintRemedy(PreviewIcon, Entry);
    ShowChoicePart(ItemPreview, true);
}

void UMythicGameplayWheel::RefreshPreviewEffect() {
    // The player may have moved to another stack while the stat definitions were loading.
    const int32 Index = ItemIndex(Selected);
    if (!bOpen || !Entries.IsValidIndex(Index) || !CanChoose(Selected)) return;
    const auto *Use = Entries[Index].Effect.Get();
    const auto *Items = UGameInstance::GetSubsystem<UMythicItemizationDataRegistrySubsystem>(GetGameInstance());
    const auto *Settings = UMythicUserSettings::Get();
    const FText Effect = Use && Items && Items->IsCoreSemanticReady()
        ? FMythicItemFacts::ReadConsumable(*Use, Items, Settings && Settings->GetShowItemRollRanges())
        : FText::GetEmpty();
    PreviewEffect->SetText(Effect);
    UMythicUIManagerSubsystem::Transition(PreviewEffect,
        Effect.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
}

void UMythicGameplayWheel::ChangePage(int32 Delta) {
    const int32 Pages = PageCount();
    if (Pages < 2) return;
    Page = (Page + Delta + Pages) % Pages;
    bAwaitFreshDirection = true;
    PageDirection = LastSelectionDirection;
    WheelCanvas->SetRenderOpacity(0.f);
    ShowChoicePart(WheelCanvas, true);
    RefreshPage();
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Page);
}

void UMythicGameplayWheel::DeviceChanged(ECommonInputType Type) {
    // Keep both axes so replaying just one cannot invent a new direction.
    PageDirection = LastSelectionDirection;
    bAwaitFreshDirection = true;
    if (Type == ECommonInputType::Gamepad) bCentreCursor = false;
    RefreshHints(Type);
    Highlight(INDEX_NONE);
}

FVector2D UMythicGameplayWheel::FilterStick() const {
    const auto *Settings = UMythicUserSettings::Get();
    if (!Settings) Settings = GetDefault<UMythicUserSettings>();
    const double Deadzone = FMath::Clamp(Settings->GetGamepadDeadzoneRight(), 0.f, 1.f);
    const double Size = Stick.Size();
    if (Size <= Deadzone || Deadzone >= 1.) return FVector2D::ZeroVector;
    return Stick / Size * FMath::Min(1., (Size - Deadzone) / (1. - Deadzone));
}

bool UMythicGameplayWheel::WantsStick(FVector2D Direction) {
    // Common Input switches on a button, but steering may be the first controller input.
    // A returning thumb must not erase a mouse choice or take control back.
    const auto &Rules = *GetDefault<UMythicControlsSettings>();
    const double Travel = Direction.Size();
    if (Travel <= Rules.WheelStickRange.X) LastSelectionDirection = FVector2D::ZeroVector;
    return Travel >= Rules.WheelStickRange.Y && Travel >= LastSelectionDirection.Size()
        && !Direction.Equals(LastSelectionDirection, Rules.WheelFreshTravel);
}

void UMythicGameplayWheel::SelectDirection(FVector2D Direction, bool bStick) {
    if (bStick) LastSelectionDirection = Direction;
    const auto &Rules = *GetDefault<UMythicControlsSettings>();
    const double Size = Direction.Size();
    if (Size <= (bStick ? Rules.WheelStickRange.X : PointerNeutralRadius)) {
        if (Selected != INDEX_NONE) Highlight(INDEX_NONE);
        if (bStick) bAwaitFreshDirection = false;
        return;
    }
    if (bStick && (Size < Rules.WheelStickRange.Y ||
                   (bAwaitFreshDirection && Direction.Equals(PageDirection, Rules.WheelFreshTravel)))) return;
    bAwaitFreshDirection = false;
    const double Degrees = FMath::RadiansToDegrees(FMath::Atan2(Direction.X, -Direction.Y));
    // Road has cardinal actions only. Leave the downward sector clear for cancellation.
    const int32 StepSize = Opener == EMythicControl::Inspect ? CardinalStep : 1;
    const double Arc = SectorDegrees * StepSize;
    const double Offset = FMath::Abs(FMath::FindDeltaAngleDegrees(Selected * SectorDegrees, Degrees));
    if (Selected != INDEX_NONE && Offset < Arc * .5 + (bStick ? Rules.WheelStickMargin : 0.)) return;
    const int32 Index = (FMath::RoundToInt(Degrees / Arc) * StepSize + Directions) % Directions;
    if (Selected != Index && (Selected != INDEX_NONE || HasChoice(Index))) Highlight(Index);
}

void UMythicGameplayWheel::Step(int32 Delta) {
    int32 Next = Selected == INDEX_NONE && Delta < 0 ? 0 : Selected;
    for (int32 Visited = 0; Visited < Cells.Num(); ++Visited) {
        Next = (Next + Delta + Cells.Num()) % Cells.Num();
        if (HasChoice(Next)) {
            Highlight(Next);
            break;
        }
    }
}

bool UMythicGameplayWheel::OwnsUser(int32 UserIndex) const { const auto* LP=GetOwningLocalPlayer(); const auto User=LP ? LP->GetSlateUser():nullptr; return User && User->GetUserIndex()==UserIndex; }
FReply UMythicGameplayWheel::RouteKey(FKey Key,EInputEvent Event,bool bRepeat) {
    if (!bOpen || !Controls.IsValid()) return FReply::Unhandled();
    // Injected keys reach the controls component without passing this widget, so the wheel's key rules live there.
    if (!bRepeat || Event==IE_Released) Controls->HandleKey(Key,Event);
    return FReply::Handled();
}
bool UMythicGameplayWheel::HandlePageKey(FKey Key) {
    if (!bOpen || !CanUseKey(Key)) return false;
    if (PageCount() > 1) {
        const auto Keys = PageKeys(Key.IsGamepadKey());
        if (Key == Keys.Previous) { ChangePage(-1); return true; }
        if (Key == Keys.Next) { ChangePage(1); return true; }
    }
    if (Key == EKeys::Up || Key == EKeys::Right) { Step(1); return true; }
    if (Key == EKeys::Down || Key == EKeys::Left) { Step(-1); return true; }
    return false;
}
FReply UMythicGameplayWheel::NativeOnPreviewKeyDown(const FGeometry&,const FKeyEvent& Event) { return OwnsUser(Event.GetUserIndex()) ? RouteKey(Event.GetKey(),IE_Pressed,Event.IsRepeat()):FReply::Unhandled(); }
FReply UMythicGameplayWheel::NativeOnKeyUp(const FGeometry&,const FKeyEvent& Event) { return OwnsUser(Event.GetUserIndex()) ? RouteKey(Event.GetKey(),IE_Released):FReply::Unhandled(); }
FReply UMythicGameplayWheel::NativeOnMouseButtonDown(const FGeometry&,const FPointerEvent& Event) { return OwnsUser(Event.GetUserIndex()) ? RouteKey(Event.GetEffectingButton(),IE_Pressed):FReply::Unhandled(); }
FReply UMythicGameplayWheel::NativeOnMouseButtonUp(const FGeometry&,const FPointerEvent& Event) { return OwnsUser(Event.GetUserIndex()) ? RouteKey(Event.GetEffectingButton(),IE_Released):FReply::Unhandled(); }
FReply UMythicGameplayWheel::NativeOnAnalogValueChanged(const FGeometry&,const FAnalogInputEvent& Event) {
    if (!OwnsUser(Event.GetUserIndex())) return FReply::Unhandled();
    const FKey Key=Event.GetKey(); if (Key==EKeys::Gamepad_LeftX || Key==EKeys::Gamepad_LeftY) return FReply::Unhandled();
    if (Key==EKeys::Gamepad_RightX || Key==EKeys::Gamepad_RightY) {
        if (Key==EKeys::Gamepad_RightX) Stick.X=Event.GetAnalogValue(); else Stick.Y=-Event.GetAnalogValue();
        const FVector2D Direction = FilterStick();
        auto *Input = UCommonInputSubsystem::Get(GetOwningLocalPlayer());
        if (Input && Input->IsUsingPointerInput()) {
            if (!WantsStick(Direction)) return FReply::Handled();
            Input->SetCurrentInputType(ECommonInputType::Gamepad);
            if (Input->IsUsingPointerInput() || !bOpen) return FReply::Handled();
        }
        SelectDirection(Direction, true);
    }
    return FReply::Handled();
}
bool UMythicGameplayWheel::HandlePointer(const FPointerEvent &Event) {
    if (!OwnsUser(Event.GetUserIndex())) return false;
    // CommonInput ignores the cursor warp on a device switch. Do not read it as steering.
    const auto *Input = UCommonInputSubsystem::Get(GetOwningLocalPlayer());
    if (bOpen && bAcceptPointer && (!Input || Input->IsUsingPointerInput()) && !Event.GetCursorDelta().IsNearlyZero()) {
        const auto &Geometry = WheelCanvas->GetCachedGeometry();
        if (!Geometry.GetLocalSize().IsNearlyZero()) SelectDirection(Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition()) - WheelCenter, false);
    }
    return true;
}

FReply UMythicGameplayWheel::NativeOnMouseWheel(const FGeometry&,const FPointerEvent& Event) { if (!OwnsUser(Event.GetUserIndex())) return FReply::Unhandled(); ChangePage(Event.GetWheelDelta()>0 ? -1:1); return FReply::Handled(); }
void UMythicGameplayWheel::CommitHighlighted() {
    if (!bOpen || bCommitted || !Controls.IsValid() || !CanChoose(Selected)) {
        CloseWithoutCommit();
        return;
    }
    bCommitted = true;
    if (Opener == EMythicControl::Ping) {
        // Closing discards this press's aim. Keep a local copy only for the release that owns it.
        const int32 Sector = Selected;
        const FVector Point = Aim.GetValue();
        const auto Subject = AimSubject;
        CloseWithoutCommit();
        auto *PC = GetOwningPlayer();
        auto *Utility = PC ? PC->FindComponentByClass<UMythicCombatUtilityComponent>() : nullptr;
        if (Utility && Utility->SubmitPing(static_cast<EMythicPingIntent>(Sector), Subject, Point)) LastSignal = Sector;
    } else if (Opener == EMythicControl::Inspect) {
        const auto Choice = Road.FindChecked(Selected).Control;
        const auto OwnerControls = Controls;
        CloseWithoutCommit();
        if (OwnerControls.IsValid()) OwnerControls->UseRoadAction(Choice);
    } else if (IsRestPage()) {
        const int32 Hour = SleepHour(Selected);
        const bool bWake = bGetUp;
        TWeakObjectPtr<AMythicPlayerState> Player = GetOwningPlayer() ? GetOwningPlayer()->GetPlayerState<AMythicPlayerState>() : nullptr;
        CloseWithoutCommit();
        if (!Player.IsValid()) return;
        if (bWake) Player->ServerWakeUp();
        else Player->ServerSleepUntil(Hour);
    } else {
        const bool bChosen = QuickUse.IsValid() && QuickUse->Select(true, Entries[ItemIndex(Selected)].Key);
        UMythicInterfaceAudioSubsystem::Respond(this, bChosen ? EMythicInterfaceSound::Equip : EMythicInterfaceSound::Denied);
        CloseWithoutCommit();
    }
}
