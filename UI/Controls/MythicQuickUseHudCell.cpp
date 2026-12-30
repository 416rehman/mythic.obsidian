#include "MythicQuickUseHudCell.h"

#include "Animation/WidgetAnimation.h"
#include "CommonTextBlock.h"
#include "Components/SizeBox.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Engine/Texture2D.h"
#include "GameFramework/PlayerController.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Progression/Skills/MythicSkillDefinition.h"
#include "UI/Controls/MythicControlGlyph.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/MythicUIKit.h"
#include "UI/MythicUIStyle.h"
#include "Misc/App.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UI/Widgets/MythicIllustration.h"

void UMythicQuickUseHudCell::InitializePurpose(EMythicControl Control) {
    bHealing = Control == EMythicControl::Heal;
    const float Diameter = FMythicUIStyle::Get().HudSlotSize;
    Well->SetWidthOverride(Diameter);
    Well->SetHeightOverride(Diameter);
    ControlHint->SetControl(Control);
    ControlHint->SetBindingHint(true);
    SetVisibility(ESlateVisibility::Collapsed);
}

void UMythicQuickUseHudCell::NativeConstruct() {
    Super::NativeConstruct();
    if (bHealing && GetOwningPlayer()) {
        QuickUse = GetOwningPlayer()->FindComponentByClass<UMythicQuickUseComponent>();
        if (QuickUse.IsValid()) EntriesChanged = QuickUse->OnEntriesChanged.AddUObject(this, &ThisClass::Refresh);
        Refresh();
    }
}

void UMythicQuickUseHudCell::ClearDefinition() {
    if (DefinitionLoad) DefinitionLoad->CancelHandle();
    DefinitionLoad.Reset();
    ShownKey = {};
    Illustration->SetIcon(nullptr);
    FMythicUIStyle::Describe(*Illustration, FText::GetEmpty());
}

void UMythicQuickUseHudCell::NativeDestruct() {
    if (QuickUse.IsValid()) QuickUse->OnEntriesChanged.Remove(EntriesChanged);
    EntriesChanged.Reset();
    QuickUse.Reset();
    ShownSkill.Reset();
    ClearDefinition();
    UMythicUIManagerSubsystem::CancelTransition(CostMark);
    UMythicUIManagerSubsystem::CancelTransition(Countdown);
    UMythicUIManagerSubsystem::CancelTransition(Sweep);
    ShownSeconds = INDEX_NONE;
    UMythicUIManagerSubsystem::CancelTransition(this);
    Super::NativeDestruct();
}

FText UMythicQuickUseHudCell::StockLabel(int32 Quantity) {
    // Leave the exact count in the preview. Never round up to a unit the player does not have.
    if (const auto *Kit = UMythicUIKit::Get()) {
        int32 Unit = 0;
        const FText *Format = nullptr;
        for (const auto &Pair : Kit->StockUnits) {
            if (Pair.Key > Unit && Pair.Key <= Quantity && !Pair.Value.IsEmpty()) {
                Unit = Pair.Key;
                Format = &Pair.Value;
            }
        }
        if (Format) return FText::Format(*Format, FText::AsNumber(Quantity / Unit));
    }
    return FText::AsNumber(Quantity);
}

void UMythicQuickUseHudCell::Refresh() {
    if (!QuickUse.IsValid()) return;
    const auto Key = QuickUse->GetSelected(true);
    const auto *Entry = QuickUse->GetEntries(true).FindByPredicate([&](const auto &Row) { return Row.Key == Key; });
    UMythicUIManagerSubsystem::Transition(this, Key.IsValid() ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    if (!(Key == ShownKey)) {
        ClearDefinition();
        ShownKey = Key;
        if (!Key.IsValid()) return;
        if (Entry) {
            FMythicUIStyle::Describe(*Illustration, Entry->Name);
            if (!UMythicIllustration::Paint(Illustration, Key.Definition)) Illustration->SetIcon(Entry->Icon);
        } else if (Key.Definition.ResolveObject()) {
            ResolveSelectedDefinition();
        } else {
            DefinitionLoad = UAssetManager::GetStreamableManager().RequestAsyncLoad(Key.Definition,
                FStreamableDelegate::CreateUObject(this, &ThisClass::ResolveSelectedDefinition));
        }
    }
    const int32 Quantity = Entry ? Entry->Quantity : 0;
    Stock->SetText(StockLabel(Quantity));
    Illustration->SetColorAndOpacity(Quantity > 0 ? FLinearColor::White : FMythicUIStyle::Get().InkLabel);
}

void UMythicQuickUseHudCell::ResolveSelectedDefinition() {
    if (const auto *Definition = Cast<UItemDefinition>(ShownKey.Definition.ResolveObject())) {
        FMythicUIStyle::Describe(*Illustration, Definition->Name);
        Illustration->SetItem(Definition);
    }
}

void UMythicQuickUseHudCell::ShowSkill(UMythicSkillDefinition *Skill, bool bAvailable, bool bActive, bool bNeedsCost) {
    const bool bChanged = ShownSkill.Get() != Skill;
    if (bChanged) {
        if (Refuse && IsAnimationPlaying(Refuse)) StopAnimation(Refuse);
        ShownSkill = Skill;
        Illustration->SetIcon(Skill ? Skill->Icon : TSoftObjectPtr<UTexture2D>());
        FMythicUIStyle::Describe(*Illustration, Skill ? Skill->Name : FText::GetEmpty());
    }
    if (auto *Paint = Activation->GetDynamicMaterial()) {
        if (bChanged) Paint->SetScalarParameterValue(TEXT("PressTime"), -10.f);
        Paint->SetScalarParameterValue(TEXT("Sustained"), bActive ? 1.f : 0.f);
        const auto *Settings = UMythicUserSettings::Get();
        Paint->SetScalarParameterValue(TEXT("QuietFlashes"), Settings && Settings->GetQuietFlashes());
        Paint->SetScalarParameterValue(FMythicUIStyle::Get().ClothMotionParameter, Settings && Settings->GetReducedInterfaceMotion() ? 1.f : 0.f);
    }
    UMythicUIManagerSubsystem::Transition(this, Skill ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    Illustration->SetColorAndOpacity(bAvailable ? FLinearColor::White : FMythicUIStyle::Get().InkLabel);
    UMythicUIManagerSubsystem::Transition(CostMark, bNeedsCost ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
}

bool UMythicQuickUseHudCell::Respond(const UMythicSkillDefinition *Skill, bool bAccepted) {
    if (!Skill || ShownSkill.Get() != Skill) return false;
    const auto *Settings = UMythicUserSettings::Get();
    const bool bStill = Settings && Settings->GetReducedInterfaceMotion();
    if (Refuse) {
        if (IsAnimationPlaying(Refuse)) StopAnimation(Refuse);
        if (!bStill && !bAccepted) PlayAnimation(Refuse, 0.f, 1, EUMGSequencePlayMode::Forward, 1.f, true);
    }
    if (auto *Paint = Activation->GetDynamicMaterial()) {
        Paint->SetScalarParameterValue(TEXT("QuietFlashes"), Settings && Settings->GetQuietFlashes());
        Paint->SetScalarParameterValue(FMythicUIStyle::Get().ClothMotionParameter, bStill ? 1.f : 0.f);
        Paint->SetScalarParameterValue(TEXT("Accepted"), bAccepted ? 1.f : 0.f);
        Paint->SetScalarParameterValue(TEXT("PressTime"), static_cast<float>(FApp::GetCurrentTime() - GStartTime));
    }
    return true;
}

void UMythicQuickUseHudCell::SetCountdown(int32 Seconds, float Progress) {
    const bool bTimed = Seconds > 0;
    if (ShownSeconds != Seconds) {
        if (bTimed != (ShownSeconds > 0)) {
            const auto Target = bTimed ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed;
            UMythicUIManagerSubsystem::Transition(Sweep, Target);
            UMythicUIManagerSubsystem::Transition(Countdown, Target);
            Sweep->ForceVolatile(bTimed);
        }
        ShownSeconds = Seconds;
        if (bTimed) Countdown->SetText(FText::AsNumber(Seconds));
    }
    if (bTimed) {
        if (auto *Material = Sweep->GetDynamicMaterial()) Material->SetScalarParameterValue(ProgressParameter, Progress);
    }
}
