#include "UI/Nameplate/MythicNameplateVisualStyle.h"

#include "Components/RichTextBlockImageDecorator.h"
#include "Engine/DataTable.h"
#include "Engine/Texture2D.h"
#include "Misc/DataValidation.h"
#include "UI/MythicUIStyle.h"

bool FMythicNameplateIconToken::IsRenderable() const {
    return SemanticIcon != EMythicSemanticIcon::None && Texture != nullptr
        && FMath::IsFinite(LogicalSize.X)
        && FMath::IsFinite(LogicalSize.Y)
        && LogicalSize.X >= 8.0f && LogicalSize.X <= 32.0f
        && LogicalSize.Y >= 8.0f && LogicalSize.Y <= 32.0f
        && FMath::IsFinite(Tint.R) && FMath::IsFinite(Tint.G)
        && FMath::IsFinite(Tint.B) && FMath::IsFinite(Tint.A)
        && Tint.A > 0.0f;
}

const FMythicNameplateProfileGeometry &
UMythicNameplateVisualStyle::ResolveGeometry(
    const EMythicNameplateDisclosureTier Disclosure,
    const EMythicNameplateVisualFamily Family,
    const EMythicPresentedCombatRank Rank) const {
    if (Family == EMythicNameplateVisualFamily::Boss) {
        return BossProfile;
    }
    if (Rank == EMythicPresentedCombatRank::Elite
        || Rank == EMythicPresentedCombatRank::Champion) {
        return EliteCombatProfile;
    }
    if (Family == EMythicNameplateVisualFamily::Combat
        || Family == EMythicNameplateVisualFamily::AllySafety
        || Disclosure == EMythicNameplateDisclosureTier::Focus) {
        return FocusCombatProfile;
    }
    return Disclosure == EMythicNameplateDisclosureTier::Context
        ? ContextProfile : IdentityProfile;
}

const FMythicNameplateIconToken *
UMythicNameplateVisualStyle::ResolveCueIcon(
    const EMythicNameplatePrimaryCue Cue) const {
    const FMythicNameplateCueIconBinding *Binding = CueIcons.FindByPredicate(
        [Cue](const FMythicNameplateCueIconBinding &Candidate) {
            return Candidate.Cue == Cue;
        });
    return Binding && Binding->Icon.IsRenderable()
        ? &Binding->Icon : nullptr;
}

const FMythicNameplateIconToken *
UMythicNameplateVisualStyle::ResolveTargetIcon(
    const EMythicNameplateAttentionState AttentionState) const {
    if (AttentionState == EMythicNameplateAttentionState::LockedCombatTarget) {
        return LockedTargetIcon.IsRenderable() ? &LockedTargetIcon : nullptr;
    }
    if (AttentionState == EMythicNameplateAttentionState::HardCombatTarget) {
        return HardTargetIcon.IsRenderable() ? &HardTargetIcon : nullptr;
    }
    return nullptr;
}

const FMythicNameplateIconToken *
UMythicNameplateVisualStyle::ResolveRankIcon(
    const EMythicPresentedCombatRank Rank) const {
    const FMythicNameplateRankIconBinding *Binding = RankIcons.FindByPredicate(
        [Rank](const FMythicNameplateRankIconBinding &Candidate) {
            return Candidate.Rank == Rank;
        });
    return Binding && Binding->Icon.IsRenderable()
        ? &Binding->Icon : nullptr;
}

const FMythicNameplateIconToken *
UMythicNameplateVisualStyle::ResolveThreatIcon(
    const EMythicThreatBand Threat) const {
    const FMythicNameplateThreatIconBinding *Binding =
        ThreatIcons.FindByPredicate(
            [Threat](const FMythicNameplateThreatIconBinding &Candidate) {
                return Candidate.Threat == Threat;
            });
    return Binding && Binding->Icon.IsRenderable()
        ? &Binding->Icon : nullptr;
}

#if WITH_EDITOR
EDataValidationResult UMythicNameplateVisualStyle::IsDataValid(
    FDataValidationContext &Context) const {
    EDataValidationResult Result = Super::IsDataValid(Context);
    auto Reject = [&Context, &Result](const FText &Message) {
        Context.AddError(Message);
        Result = EDataValidationResult::Invalid;
    };

    const auto ValidProfile = [](const FMythicNameplateProfileGeometry &Profile) {
        return Profile.MaximumSize.X > 0.0f && Profile.MaximumSize.Y >= Profile.IdentityFontSize
            && !Profile.MaximumSize.ContainsNaN() && Profile.IdentityFontSize > 0
            && Profile.HealthBandWidth >= 0.0f && Profile.HealthBandWidth <= Profile.MaximumSize.X
            && Profile.HealthBandHeight >= 0.0f && Profile.HealthBandHeight <= Profile.MaximumSize.Y;
    };
    if (!IdentityFont.HasValidFont() || !SecondaryFont.HasValidFont() || !ActionFont.HasValidFont()) {
        Reject(NSLOCTEXT("MythicNameplateVisualStyle", "Fonts",
                         "Choose a font for names, supporting text and interaction prompts."));
    }
    if (!ValidProfile(IdentityProfile) || !ValidProfile(ContextProfile) || !ValidProfile(FocusCombatProfile)
        || !ValidProfile(EliteCombatProfile) || !ValidProfile(BossProfile)) {
        Reject(NSLOCTEXT("MythicNameplateVisualStyle", "ProfileBounds",
                         "Check the space reserved for the name and health bar in each profile."));
    }
    const auto &Style = FMythicUIStyle::Get();
    const float ControlHeight = FMath::Max(Style.ActionRimSize, float(ActionFont.Size)) + 2.f * Style.SpaceXS;
    if (ActionRowSize.ContainsNaN() || ActionRowSize.X <= ControlHeight || ActionRowSize.Y < ControlHeight
        || !FMath::IsFinite(SubjectClearance) || SubjectClearance < 0.f) {
        Reject(NSLOCTEXT("MythicNameplateVisualStyle", "ActionBounds",
                         "Allow room for the gesture ring, its inset and the verb. The subject gap cannot be negative."));
    }
    if (!RichTextImageSet
        || RichTextImageSet->GetRowStruct() != FRichImageRow::StaticStruct()) {
        Reject(NSLOCTEXT("MythicNameplateVisualStyle", "RichTextImageSet",
                        "Nameplate visual style requires the project Rich Image Row table."));
    }

    const auto ValidateRichTextParity =
        [this, &Reject](const FMythicNameplateIconToken &Icon) {
            if (!RichTextImageSet || !Icon.IsRenderable()) {
                return;
            }
            const FName RowName =
                UMythicRichTextIconLibrary::GetSemanticIconRowName(
                    Icon.SemanticIcon);
            const FRichImageRow *Row = RowName.IsNone()
                ? nullptr
                : RichTextImageSet->FindRow<FRichImageRow>(
                      RowName, TEXT("Nameplate visual-style validation"),
                      false);
            if (!Row) {
                Reject(FText::Format(
                    NSLOCTEXT("MythicNameplateVisualStyle", "MissingRichTextRow",
                              "Semantic icon {0} has no Rich Text image row."),
                    FText::FromName(RowName)));
                return;
            }

            const FVector2D RowSize(Row->Brush.ImageSize.X,
                                    Row->Brush.ImageSize.Y);
            const FLinearColor RowTint =
                Row->Brush.TintColor.GetSpecifiedColor();
            if (Row->Brush.GetResourceObject() != Icon.Texture
                || !RowSize.Equals(Icon.LogicalSize, KINDA_SMALL_NUMBER)
                || !RowTint.Equals(Icon.Tint, KINDA_SMALL_NUMBER)) {
                Reject(FText::Format(
                    NSLOCTEXT("MythicNameplateVisualStyle", "RichTextDrift",
                              "Semantic icon {0} differs between its fixed HUD token and Rich Text row."),
                    FText::FromName(RowName)));
            }
        };

    ValidateRichTextParity(HardTargetIcon);
    ValidateRichTextParity(LockedTargetIcon);
    if (!HardTargetIcon.IsRenderable()
        || HardTargetIcon.SemanticIcon
            != EMythicSemanticIcon::AttentionHardTarget
        || !LockedTargetIcon.IsRenderable()
        || LockedTargetIcon.SemanticIcon
            != EMythicSemanticIcon::AttentionLockedTarget) {
        Reject(NSLOCTEXT(
            "MythicNameplateVisualStyle", "TargetIcons",
            "Nameplate visual style requires resident hard-target and locked-target chevrons; ordinary focus has no target icon."));
    }

    TSet<uint8> SeenCues;
    for (const FMythicNameplateCueIconBinding &Binding : CueIcons) {
        ValidateRichTextParity(Binding.Icon);
        const uint8 Key = static_cast<uint8>(Binding.Cue);
        if (Binding.Cue == EMythicNameplatePrimaryCue::None
            || SeenCues.Contains(Key) || !Binding.Icon.IsRenderable()) {
            Reject(NSLOCTEXT("MythicNameplateVisualStyle", "CueIcons",
                            "Cue icon bindings require unique non-None semantics and resident bounded textures."));
            break;
        }
        SeenCues.Add(Key);
    }
    const EMythicNameplatePrimaryCue RequiredCues[] = {
        EMythicNameplatePrimaryCue::Faction,
        EMythicNameplatePrimaryCue::Role,
        EMythicNameplatePrimaryCue::Service,
        EMythicNameplatePrimaryCue::QuestOffer,
        EMythicNameplatePrimaryCue::QuestTurnIn,
        EMythicNameplatePrimaryCue::DirectedTalk,
        EMythicNameplatePrimaryCue::Surrendering,
        EMythicNameplatePrimaryCue::Fleeing,
        EMythicNameplatePrimaryCue::AttackingViewer,
        EMythicNameplatePrimaryCue::Dying,
        EMythicNameplatePrimaryCue::Downed,
    };
    for (const EMythicNameplatePrimaryCue Cue : RequiredCues) {
        if (!ResolveCueIcon(Cue)) {
            Reject(NSLOCTEXT("MythicNameplateVisualStyle", "CueCoverage",
                            "The visual style is missing a required contextual cue icon."));
            break;
        }
    }

    TSet<uint8> SeenRanks;
    for (const FMythicNameplateRankIconBinding &Binding : RankIcons) {
        ValidateRichTextParity(Binding.Icon);
        const uint8 Key = static_cast<uint8>(Binding.Rank);
        if (Binding.Rank == EMythicPresentedCombatRank::Unknown
            || Binding.Rank == EMythicPresentedCombatRank::Standard
            || SeenRanks.Contains(Key) || !Binding.Icon.IsRenderable()) {
            Reject(NSLOCTEXT("MythicNameplateVisualStyle", "RankIcons",
                            "Rank icon bindings require unique presented ranks and resident bounded textures."));
            break;
        }
        SeenRanks.Add(Key);
    }
    const EMythicPresentedCombatRank RequiredRanks[] = {
        EMythicPresentedCombatRank::Superior,
        EMythicPresentedCombatRank::Elite,
        EMythicPresentedCombatRank::Champion,
        EMythicPresentedCombatRank::Boss,
        EMythicPresentedCombatRank::WorldBoss,
    };
    for (const EMythicPresentedCombatRank Rank : RequiredRanks) {
        if (!ResolveRankIcon(Rank)) {
            Reject(NSLOCTEXT("MythicNameplateVisualStyle", "RankCoverage",
                            "The visual style is missing a required presented-rank emblem."));
            break;
        }
    }

    TSet<uint8> SeenThreats;
    for (const FMythicNameplateThreatIconBinding &Binding : ThreatIcons) {
        ValidateRichTextParity(Binding.Icon);
        const uint8 Key = static_cast<uint8>(Binding.Threat);
        if (Binding.Threat == EMythicThreatBand::Unknown
            || Binding.Threat == EMythicThreatBand::None
            || SeenThreats.Contains(Key) || !Binding.Icon.IsRenderable()) {
            Reject(NSLOCTEXT("MythicNameplateVisualStyle", "ThreatIcons",
                            "Threat icon bindings require unique warning bands and resident bounded textures."));
            break;
        }
        SeenThreats.Add(Key);
    }
    const EMythicThreatBand RequiredThreats[] = {
        EMythicThreatBand::Risky,
        EMythicThreatBand::Deadly,
        EMythicThreatBand::Overwhelming,
    };
    for (const EMythicThreatBand Threat : RequiredThreats) {
        if (!ResolveThreatIcon(Threat)) {
            Reject(NSLOCTEXT("MythicNameplateVisualStyle", "ThreatCoverage",
                            "The visual style is missing a required viewer-relative danger icon."));
            break;
        }
    }

    return Result == EDataValidationResult::Invalid
        ? Result : EDataValidationResult::Valid;
}
#endif
