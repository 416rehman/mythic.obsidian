// Copyright Stellar Games. All Rights Reserved.

#include "MythicAwardReading.h"
#include "MythicHudNotice.h"
#include "GAS/Progression/MythicTitleTypes.h"
#include "Itemization/Conversion/ConversionRecipe.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Player/Proficiency/ProficiencyDefinition.h"
#include "Progression/MythicAchievementDefinition.h"
#include "Progression/MythicUnlockRule.h"
#include "Settings/MythicIdentitySettings.h"

#define LOCTEXT_NAMESPACE "MythicAwards"

FMythicAwardReading::FMythicAwardReading(const FMythicHudNotice &Notice) {
    if (const auto *Trade = Notice.Proficiency.Get()) {
        Mark = EMythicAwardMark::Proficiency;
        const auto &Award = Notice.Award;
        Grant = UProficiencyComponent::ReadAward(*Trade, Award, Detail, Icon);
        if (Award.Grant != INDEX_NONE) {
            Portrait = Grant.Portrait;
            Detail = FText::Format(LOCTEXT("Source", "{0} · Level {1}"), Trade->Name, FText::AsNumber(Award.Level));
            Title = Grant.Description.IsEmptyOrWhitespace() ? LOCTEXT("Reward", "Reward earned") : Grant.Description;
            Grant.Description = FText::GetEmpty();
        } else {
            Title = Trade->Name;
            Rank = FText::Format(NSLOCTEXT("MythicProficiencies", "Level", "Level {0}"), FText::AsNumber(Award.Level));
            bMajor = !Detail.IsEmptyOrWhitespace();
        }
        return;
    }
    if (const auto *Item = Notice.Pickup.Get()) {
        Mark = EMythicAwardMark::Item;
        Icon = Item->Icon2d;
        Portrait = FSoftObjectPath(Item);
        Title = Item->Name;
        if (Notice.Count > 1) Rank = FText::Format(LOCTEXT("Copies", "× {0}"), FText::AsNumber(Notice.Count));
        Detail = Notice.bDroppedNearby ? LOCTEXT("Dropped", "Dropped nearby") : LOCTEXT("Pack", "Added to backpack");
        return;
    }
    const auto *Source = Notice.Discovery.Get();
    if (const auto *Achievement = Cast<UMythicAchievementDefinition>(Source)) {
        Icon = Achievement->Icon;
        Title = Achievement->DisplayName;
        Detail = LOCTEXT("Achievement", "Achievement");
    } else if (const auto *Recipe = Cast<UConversionRecipe>(Source)) {
        Mark = EMythicAwardMark::Recipe;
        Icon = Recipe->Icon;
        if (Recipe->Products.Num() == 1) {
            const auto &Output = Recipe->Products[0];
            if (Output.Mode == EConversionProductMode::Create && Output.Probability >= 1.f) {
                Portrait = Output.ItemDefinition.ToSoftObjectPath();
            }
        }
        Title = Recipe->DisplayName;
        Detail = LOCTEXT("Recipe", "Recipe learned");
    } else if (const auto *Rule = Cast<UMythicUnlockRule>(Source)) {
        ReadRule(*Rule, Notice.Count);
    } else {
        Title = Notice.Text;
        Detail = Notice.Detail;
    }
    if (Title.IsEmptyOrWhitespace()) {
        Title = Detail.IsEmptyOrWhitespace() ? LOCTEXT("Reward", "Reward earned") : Detail;
        Detail = FText::GetEmpty();
    }
}

void FMythicAwardReading::ReadRule(const UMythicUnlockRule &Rule, int32 Capacity) {
    Icon = Rule.Icon;
    Title = Rule.DisplayName;
    using EEffect = EMythicUnlockEffect;
    switch (Rule.Effect) {
        case EEffect::GrantSkillSlot:
            Mark = EMythicAwardMark::Ability;
            Title = FText::Format(LOCTEXT("SkillSlot", "Ability slot {0}"), FText::AsNumber(Capacity));
            Detail = LOCTEXT("AssignSkill", "Assign an ability in Gear");
            break;
        case EEffect::GrantSkillModifierSlot:
            Mark = EMythicAwardMark::Modifier;
            Title = FText::Format(LOCTEXT("ModifierSlot", "Modifier slot {0}"), FText::AsNumber(Capacity));
            Detail = LOCTEXT("SetModifier", "Choose a modifier in Gear");
            break;
        case EEffect::GrantPerkSlot:
            Mark = EMythicAwardMark::Rune;
            Title = FText::Format(LOCTEXT("RuneSlot", "Rune slot {0}"), FText::AsNumber(Capacity));
            Detail = LOCTEXT("AssignRune", "Set a rune in Gear");
            break;
        case EEffect::GrantTitle: {
            Mark = EMythicAwardMark::Title;
            const auto *Registry = GetDefault<UMythicIdentitySettings>()->DefaultTitleRegistry.Get();
            if (Title.IsEmptyOrWhitespace() && Registry) {
                if (const auto *Entry = Registry->Find(Rule.EffectPayloadTag)) Title = Entry->Display;
            }
            Detail = LOCTEXT("Title", "Title earned");
            break;
        }
        case EEffect::UnlockSkill:
            Mark = EMythicAwardMark::Ability;
            Detail = LOCTEXT("Ability", "Ability unlocked");
            break;
        case EEffect::UnlockPerk:
            Mark = EMythicAwardMark::Rune;
            Detail = LOCTEXT("Rune", "Rune unlocked");
            break;
        case EEffect::GrantCosmetic:
            Mark = EMythicAwardMark::Cosmetic;
            Detail = LOCTEXT("Cosmetic", "Appearance unlocked");
            break;
        case EEffect::UnlockRecipe:
            Mark = EMythicAwardMark::Recipe;
            Detail = LOCTEXT("Recipe", "Recipe learned");
            break;
        default:
            break;
    }
}

#undef LOCTEXT_NAMESPACE
