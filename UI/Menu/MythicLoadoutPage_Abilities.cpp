#include "MythicLoadoutPage.h"
#include "MythicAbilityPickerWidget.h"
#include "MythicRuneSocketWidget.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/PanelWidget.h"
#include "Input/MythicInputConfig.h"
#include "Player/MythicCharacter.h"
#include "Player/MythicPlayerState.h"
#include "Progression/Skills/MythicSkillComponent.h"
#include "Progression/Skills/MythicSkillDefinition.h"

void UMythicLoadoutPage::BuildAbilitySockets() {
    if (!AbilitySocketStrip || !AbilitySocketClass || !GetOwningPlayer() || !AbilitySockets.IsEmpty()) return;
    for (int32 Index = 0; Index < UMythicSkillComponent::SlotCount; ++Index) {
        auto *Socket = CharacterPool.GetOrCreateInstance<UMythicRuneSocketWidget>(AbilitySocketClass);
        Socket->SetSlotIndex(Index);
        Socket->BindAbilityKey();
        Socket->SetInteractive(true);
        Socket->OnPressed.AddUniqueDynamic(this, &ThisClass::OpenAbilityPicker);
        Socket->OnFocusChanged.AddUniqueDynamic(this, &ThisClass::PreviewBinding);
        if (auto *Cell = Cast<UHorizontalBoxSlot>(AbilitySocketStrip->AddChild(Socket))) {
            Cell->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
            Cell->SetHorizontalAlignment(HAlign_Center);
            Cell->SetVerticalAlignment(VAlign_Center);
        }
        AbilitySockets.Add(Socket);
    }
    RefreshAbilitySockets();
}
void UMythicLoadoutPage::UnbindSkills() {
    if (BoundSkills.IsValid()) BoundSkills->OnSkillsChanged.RemoveDynamic(this,&ThisClass::RefreshAbilitySockets);
    BoundSkills.Reset();
}
void UMythicLoadoutPage::RefreshAbilitySockets() {
    // The first icon request can complete before the picker has ever opened.
    if (AbilityPicker) AbilityPicker->SetCharacterPage(this);
    const auto* PS=GetOwningPlayer() ? GetOwningPlayer()->GetPlayerState<AMythicPlayerState>():nullptr;
    auto* Skills=PS ? PS->GetSkillComponent():nullptr;
    if (BoundSkills.Get()!=Skills) { UnbindSkills(); BoundSkills=Skills; if (Skills) Skills->OnSkillsChanged.AddUniqueDynamic(this,&ThisClass::RefreshAbilitySockets); }
    for (int32 i=0;i<AbilitySockets.Num();++i) {
        auto* Definition=Skills ? Skills->GetSkillInSlot(i):nullptr;
        const bool Unlocked=Skills && Skills->IsSlotUnlocked(i);
        AbilitySockets[i]->PresentBinding(Unlocked, Definition, AbilityPicker ? AbilityPicker->FindPreloadedIcon(Definition) : nullptr,
                                          FLinearColor::White, bSocketsDrawn && bPresented && !HasPicker() && Skills);
    }
    if (BindingSlot != INDEX_NONE) UpdatePreview();
}

void UMythicLoadoutPage::PreviewBinding(int32 Index, bool bOn) {
    if (!bPresented || HasPicker() || !AbilitySockets.IsValidIndex(Index)) return;
    if (!bOn && BindingSlot != Index) return;

    BindingSlot = bOn ? Index : INDEX_NONE;
    if (bOn) {
        FocusedSocket = INDEX_NONE;
        LeaveAttributes();
    }
    UpdatePreview();
    RefreshActions();
}

void UMythicLoadoutPage::ReadAbility(int32 Index) {
    if (!AbilitySockets.IsValidIndex(Index)) return DismissPreview();
    const auto &Mark = *AbilitySockets[Index];
    const auto *Skills = BoundSkills.Get();
    const auto *Ability = Skills ? Skills->GetSkillInSlot(Index) : nullptr;
    if (!Ability) {
        if (Mark.GetState() == EMythicRuneSocketState::Sealed) {
            SetPreview(Mark, NSLOCTEXT("MythicLoadout", "ClosedAbility", "Locked ability slot"), {});
        } else {
            UMythicUIManagerSubsystem::Transition(KitPreview, ESlateVisibility::Collapsed);
        }
        return;
    }
    const auto Level = FText::Format(NSLOCTEXT("MythicLoadout", "AbilityRank", "Level {0}"),
                                     FText::AsNumber(Skills->GetSkillLevel(Ability)));
    SetPreview(Mark, Ability->Name, Ability->Description, Level);
}

void UMythicLoadoutPage::OpenAbilityPicker(int32 Index) {
    if (!bPresented || HasPicker() || !AbilityPicker || !AbilitySockets.IsValidIndex(Index)) return;
    if (AbilitySockets[Index]->GetState() == EMythicRuneSocketState::Sealed) {
        AbilitySockets[Index]->PlayRefuse();
        PreviewBinding(Index, true);
        return;
    }
    LastOpenedAbilitySocket = Index;
    LastOpenedSocket = INDEX_NONE;
    AbilityPicker->ConfigureMenuDismissAction();
    AbilityPicker->OpenForSlot(Index, this);
}
void UMythicLoadoutPage::FocusAbilitySocket(int32 Index) {
    if (!bPresented || !GetOwningPlayer() || (AbilityPicker && AbilityPicker->IsOnLayer())) return;
    LastOpenedAbilitySocket=Index;
    if (AbilitySockets.IsValidIndex(Index)) if (auto* Hit=AbilitySockets[Index]->GetFocusWidget()) Hit->SetUserFocus(GetOwningPlayer());
}
