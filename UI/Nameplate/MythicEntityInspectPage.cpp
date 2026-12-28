#include "UI/Nameplate/MythicEntityInspectPage.h"

#include "Components/TextBlock.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/PlayerController.h"
#include "Input/MythicControlsComponent.h"
#include "UI/Controls/MythicModalInputProcessor.h"
#include "Components/PanelWidget.h"
#include "UI/Nameplate/MythicNameplateDirector.h"
#include "UI/Nameplate/MythicEntityInspectViewModel.h"

#define LOCTEXT_NAMESPACE "MythicEntityInspectPage"

namespace {
void ApplyInspectOptionalText(UTextBlock *Widget, const FText &Text) {
    if (!Widget) {
        return;
    }
    Widget->SetText(Text);
    Widget->SetVisibility(Text.IsEmpty() ? ESlateVisibility::Collapsed
                                        : ESlateVisibility::HitTestInvisible);
}

void ReadFacts(UTextBlock *Body, const TArray<FMythicEntityInspectFactProjection> &Facts) {
    TArray<FText> Rows;
    Rows.Reserve(Facts.Num());
    for (const FMythicEntityInspectFactProjection &Fact : Facts) {
        if (Fact.ResolvedLabel.IsEmpty()) {
            continue;
        }
        Rows.Add(Fact.ResolvedDescription.IsEmpty()
                     ? Fact.ResolvedLabel
                     : FText::Format(LOCTEXT("FactDescriptionFormat", "{0} — {1}"),
                                     Fact.ResolvedLabel,
                                     Fact.ResolvedDescription));
    }
    // Keep a heading with its facts, including when knowledge is withdrawn.
    Body->GetParent()->SetVisibility(Rows.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
    Body->SetText(FText::Join(LOCTEXT("FactSeparator", "\n"), Rows));
}

FText BuildThreatText(const FMythicEntityInspectProjection &Projection) {
    if (Projection.bBoss) {
        return LOCTEXT("BossThreat", "Boss");
    }
    if (!Projection.bCombatCapable) {
        return FText::GetEmpty();
    }
    switch (Projection.ThreatBand) {
    case EMythicThreatBand::None:
        return LOCTEXT("ThreatNone", "Combat capable");
    case EMythicThreatBand::Risky:
        return LOCTEXT("ThreatRisky", "Risky");
    case EMythicThreatBand::Deadly:
        return LOCTEXT("ThreatDeadly", "Deadly");
    case EMythicThreatBand::Overwhelming:
        return LOCTEXT("ThreatOverwhelming", "Overwhelming");
    default:
        return LOCTEXT("ThreatUnknown", "Combat capable");
    }
}
}

UMythicEntityInspectPage::UMythicEntityInspectPage(const FObjectInitializer &Initializer) : Super(Initializer) {
    GameMouseCaptureMode = EMouseCaptureMode::NoCapture;
    bAutoRestoreFocus = false;
}

void UMythicEntityInspectPage::NativeOnInitialized() {
    Super::NativeOnInitialized();
    ViewModel = NewObject<UMythicEntityInspectViewModel>(this);
}

void UMythicEntityInspectPage::NativeDestruct() {
    StopInspectInput();
    if (ViewModel) {
        ViewModel->Reset();
        RefreshNativeBindings();
    }
    Super::NativeDestruct();
}

TOptional<FUIInputConfig> UMythicEntityInspectPage::GetDesiredInputConfig() const {
    FUIInputConfig Config(ECommonInputMode::Menu,EMouseCaptureMode::NoCapture);
    Config.bIgnoreLookInput=true; Config.bIgnoreMoveInput=true; return Config;
}
void UMythicEntityInspectPage::BeginInspectInputOwnership() {
    StopInspectInput();
    if (!IsActivated() || !GetOwningLocalPlayer() || !GetOwningPlayer()) { RequestInspectClose(); return; }
    BeginReading(ViewModel->GetProjection().Instance);
    NativeGetDesiredFocusTarget()->SetUserFocus(GetOwningPlayer());
    const TWeakObjectPtr<UMythicEntityInspectPage> Weak(this);
    FMythicModalInputProcessor::FRoutes Routes;
    Routes.Key=[Weak](FKey Key,EInputEvent Event,bool Repeat) { auto* Page=Weak.Get(); return Page && Page->RouteInspectKey(Key,Event,Repeat); };
    Routes.FocusLost=[Weak]() { if (auto* Page=Weak.Get()) Page->RequestInspectClose(); };
    InspectInput=MakeShared<FMythicModalInputProcessor>(this,MoveTemp(Routes));
    if (!InspectInput->Start()) RequestInspectClose();
}
void UMythicEntityInspectPage::StopInspectInput() {
    auto Previous=MoveTemp(InspectInput); InspectInput.Reset(); if (Previous) Previous->Stop();
}
void UMythicEntityInspectPage::RequestInspectClose() {
    StopInspectInput();
    if (auto* LP=GetOwningLocalPlayer()) if (auto* Director=LP->GetSubsystem<UMythicNameplateDirector>())
        if (Director->CloseEntityInspectForPage(this)) return;
    // A stale page may deactivate itself, but may never clear another page's viewer projection.
    if (IsActivated()) DeactivateWidget();
}
void UMythicEntityInspectPage::NativeOnDeactivated() { StopInspectInput(); Super::NativeOnDeactivated(); }
bool UMythicEntityInspectPage::NativeOnHandleBackAction() { RequestInspectClose(); return true; }
bool UMythicEntityInspectPage::RouteInspectKey(FKey Key, EInputEvent Event, bool bRepeat) {
    auto *PC = GetOwningPlayer();
    auto *Controls = PC ? PC->FindComponentByClass<UMythicControlsComponent>() : nullptr;
    if (!Controls) return false;

    // Escape is Back here. Passing it on as a gameplay shortcut opens Pause in the same press.
    const bool bGear = Controls->IsControlKey(Key, EMythicControl::CharacterMenu);
    if (!bGear && !Controls->IsControlKey(Key, EMythicControl::Inspect)) return false;
    if (Event == IE_Released) {
        Controls->HandleKey(Key, Event);
    } else if (Event == IE_Pressed && !bRepeat) {
        RequestInspectClose();
        if (bGear) Controls->HandleKey(Key, Event);
    }
    return true;
}

void UMythicEntityInspectPage::ApplyInspectProjection(
    const FMythicEntityInspectProjection &Projection) {
    ViewModel->Apply(Projection);
    RefreshNativeBindings();
    OnInspectProjectionChanged();
}

void UMythicEntityInspectPage::RefreshNativeBindings() {
    const auto &Projection = ViewModel->GetProjection();
    ApplyInspectOptionalText(NameText, Projection.ResolvedName);
    ApplyInspectOptionalText(RoleText, Projection.ResolvedRole);
    ApplyInspectOptionalText(FactionText, Projection.ResolvedFaction);
    ApplyInspectOptionalText(RelationshipText, Projection.ResolvedRelationship);
    ApplyInspectOptionalText(StandingText, Projection.ResolvedStanding);
    ApplyInspectOptionalText(ThreatText, BuildThreatText(Projection));
    ApplyInspectOptionalText(
        LevelText,
        Projection.bShowExactCombatLevel
            ? FText::Format(LOCTEXT("LevelFormat", "Level {0}"),
                            FText::AsNumber(Projection.ExactCombatLevel))
            : FText::GetEmpty());
    ReadFacts(TraitsText, Projection.Traits);
    ReadFacts(HistoryText, Projection.History);
    ReadFacts(LikesText, Projection.Likes);
    ReadFacts(DislikesText, Projection.Dislikes);
    ReadFacts(ConnectionsText, Projection.Connections);
}

#undef LOCTEXT_NAMESPACE
