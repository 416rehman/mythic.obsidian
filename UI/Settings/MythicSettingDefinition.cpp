
#include "UI/Settings/MythicSettingDefinition.h"

#include "UI/Settings/MythicSettingAccess.h"
#include "UI/Settings/MythicUserSettings.h"

#if WITH_EDITOR
#include "Misc/DataValidation.h"
#include "Settings/MythicSessionSettings.h"
#endif

#define LOCTEXT_NAMESPACE "MythicSettings"

float FMythicSettingDefinition::SliderPosition(float Value) const {
    const float Span = MaxValue - MinValue;
    if (Span <= KINDA_SMALL_NUMBER) return 0.f;
    const float Linear = FMath::Clamp((Value - MinValue) / Span, 0.f, 1.f);
    if (DisplayUnit != EMythicSettingUnit::FramesPerSecond) return Linear;
    return Value <= 0.f ? 1.f : FMath::Sqrt(Linear) * (1.f - EndStopWidth);
}

float FMythicSettingDefinition::SliderValue(float Position) const {
    const float Alpha = FMath::Clamp(Position, 0.f, 1.f);
    if (DisplayUnit != EMythicSettingUnit::FramesPerSecond) return FMath::Lerp(MinValue, MaxValue, Alpha);
    if (Alpha >= 1.f - EndStopWidth * .5f) return 0.f;
    // Give common play rates more of the track while keeping high-refresh monitors in reach.
    const float Linear = FMath::Square(FMath::Min(Alpha / (1.f - EndStopWidth), 1.f));
    return FMath::RoundToFloat(FMath::Lerp(MinValue, MaxValue, Linear));
}

float FMythicSettingDefinition::StepValue(float Value, int32 Steps, int32 Repeats) const {
    if (DisplayUnit == EMythicSettingUnit::FramesPerSecond) {
        if (Value <= 0.f) return Steps < 0 ? MaxValue : 0.f;
        if (Value >= MaxValue && Steps > 0) return 0.f;
        Value = FMath::RoundToFloat(Value);
        if (Repeats >= LongStep) Steps *= LongStep;
        else if (Repeats >= QuickStep) Steps *= QuickStep;
    }
    return FMath::Clamp(Value + StepSize * Steps, MinValue, MaxValue);
}

TArray<FMythicSettingOption> FMythicSettingDefinition::GetOptions() const {
    if (Control != EMythicSettingControl::Toggle || !Options.IsEmpty()) {
        return Options;
    }

    FMythicSettingOption Off;
    Off.Label = LOCTEXT("ToggleOff", "Off");
    FMythicSettingOption On;
    On.Label = LOCTEXT("ToggleOn", "On");
    On.Value = 1.0f;
    return {Off, On};
}

TArray<FMythicSettingDefinition> UMythicSettingsCatalog::GetSettingsInCategory(FGameplayTag CategoryId) const {
    TArray<FMythicSettingDefinition> Out;
    for (const FMythicSettingDefinition &Def : Settings) {
        if (Def.Category == CategoryId) {
            Out.Add(Def);
        }
    }
    return Out;
}

UMythicSettingsCatalog *UMythicSettingsCatalog::CreatePersonalView(UObject *Owner) const {
    auto *View = NewObject<UMythicSettingsCatalog>(Owner, NAME_None, RF_Transient);
    TSet<FGameplayTag> Visible;
    for (const auto &Setting : Settings) {
        if (Setting.Source == EMythicSettingSource::SessionRule) continue;
        View->Settings.Add(Setting);
        Visible.Add(Setting.Category);
    }
    for (const auto &Category : Categories) {
        if (Visible.Contains(Category.Id)) View->Categories.Add(Category);
    }
    return View;
}

#if WITH_EDITOR
EDataValidationResult UMythicSettingsCatalog::IsDataValid(FDataValidationContext &Context) const {
    EDataValidationResult Result = Super::IsDataValid(Context);

    TSet<FName> SeenSources;
    TSet<FGameplayTag> DeclaredCategories;
    for (const FMythicSettingCategory &Category : Categories) {
        if (!Category.Id.IsValid()) {
            Context.AddError(LOCTEXT("CategoryNoId", "A category has no Id, so nothing can belong to it."));
            Result = EDataValidationResult::Invalid;
        }
        if (!Category.Print || Category.Label.IsEmpty() || DeclaredCategories.Contains(Category.Id)) {
            Context.AddError(FText::Format(LOCTEXT("CategoryPrint",
                "Give category '{0}' a distinct identity, a label and a print."), FText::FromName(Category.Id.GetTagName())));
            Result = EDataValidationResult::Invalid;
        }
        DeclaredCategories.Add(Category.Id);
    }

    for (const FMythicSettingDefinition &Def : Settings) {
        const FText Named = Def.Label.IsEmpty() ? FText::FromString(Def.SourceName.ToString()) : Def.Label;

        // A setting nobody can reach is the failure this catalog exists to prevent: the ambient occlusion
        // setting had working code and no row for hours, and nothing could detect it.
        if (!DeclaredCategories.Contains(Def.Category)) {
            Context.AddError(FText::Format(
                LOCTEXT("NoCategory", "'{0}' names category '{1}', which no tab declares, so it can never be shown."),
                Named, FText::FromString(Def.Category.ToString())));
            Result = EDataValidationResult::Invalid;
        }

        // Staging is keyed on SourceName, so two settings sharing one would share a single pending
        // change - the second row would silently overwrite the first every time either was touched.
        if (SeenSources.Contains(Def.SourceName)) {
            Context.AddError(FText::Format(
                LOCTEXT("DupSource", "'{0}' writes '{1}', which another setting already writes."),
                Named, FText::FromString(Def.SourceName.ToString())));
            Result = EDataValidationResult::Invalid;
        }
        SeenSources.Add(Def.SourceName);

        // A setting whose source does not resolve reads back its default forever and silently ignores every
        // change the player makes. A mistyped cvar looks exactly like a working row.
        FString Why;
        if (!UMythicSettingAccess::ResolvesSource(Def, Why)) {
            Context.AddError(FText::Format(LOCTEXT("BadSource", "'{0}' cannot be read or written: {1}."),
                                           Named, FText::FromString(Why)));
            Result = EDataValidationResult::Invalid;
        }

        if (Def.Description.IsEmpty()) {
            Context.AddWarning(FText::Format(
                LOCTEXT("NoDesc", "'{0}' has no description, so the detail panel is blank when it is focused."), Named));
        }

        // A session row is a view over an authored rule. Anything it restates - default, range, control - must
        // agree with the rule, or Reset stages a value the server clamps away and the row lies about it.
        if (Def.Source == EMythicSettingSource::SessionRule) {
            const FMythicSessionRuleDefinition *Rule = FMythicSessionRules::FindDefinition(
                GetDefault<UMythicSessionSettings>()->Rules, UMythicSettingAccess::GetSessionRuleTag(Def));
            if (!UMythicSettingAccess::IsSessionAdminRequirement(Def.Requires)) {
                Context.AddError(FText::Format(
                    LOCTEXT("SessionRuleNotGated",
                            "'{0}' is a session rule but does not require Settings.Requires.SessionAdmin, so a guest could stage writes the server refuses."),
                    Named));
                Result = EDataValidationResult::Invalid;
            }
            if (Rule) {
                if (!FMath::IsNearlyEqual(Def.DefaultValue, Rule->DefaultValue, 0.001f)) {
                    Context.AddError(FText::Format(
                        LOCTEXT("SessionRuleDefaultMismatch",
                                "'{0}' authors default {1}, but the session rule defaults to {2}."),
                        Named, Def.DefaultValue, Rule->DefaultValue));
                    Result = EDataValidationResult::Invalid;
                }
                const EMythicSettingControl Expected = Rule->Kind == EMythicSessionRuleKind::Toggle
                                                           ? EMythicSettingControl::Toggle
                                                           : EMythicSettingControl::Slider;
                if (Def.Control != Expected) {
                    Context.AddError(FText::Format(
                        LOCTEXT("SessionRuleControlMismatch",
                                "'{0}' draws a control that does not match the session rule's kind."),
                        Named));
                    Result = EDataValidationResult::Invalid;
                }
                if (Def.Control == EMythicSettingControl::Slider &&
                    (!FMath::IsNearlyEqual(Def.MinValue, Rule->MinValue, 0.001f) ||
                     !FMath::IsNearlyEqual(Def.MaxValue, Rule->MaxValue, 0.001f))) {
                    Context.AddError(FText::Format(
                        LOCTEXT("SessionRuleRangeMismatch",
                                "'{0}' authors {1}..{2}, but the session rule is clamped to {3}..{4}."),
                        Named, Def.MinValue, Def.MaxValue, Rule->MinValue, Rule->MaxValue));
                    Result = EDataValidationResult::Invalid;
                }
            }
        }

        if (Def.Control == EMythicSettingControl::Select ||
            Def.Control == EMythicSettingControl::Toggle) {
            // Display sizes are supplied by the monitor when the menu opens.
            if (Def.Source == EMythicSettingSource::Special && Def.SourceName == FMythicDisplayMode::Resolution) continue;
            const TArray<FMythicSettingOption> Options = Def.GetOptions();
            if (Options.Num() < 2) {
                Context.AddError(FText::Format(
                    LOCTEXT("TooFewOptions", "'{0}' needs at least two options."), Named));
                Result = EDataValidationResult::Invalid;
            }
            int32 MarkedDefaults = 0;
            int32 ValueDefaults = 0;
            const FMythicSettingOption *ResolvedDefault = nullptr;
            for (const FMythicSettingOption &Option : Options) {
                if (Option.bIsDefault) {
                    ++MarkedDefaults;
                    ResolvedDefault = &Option;
                }
                if (FMath::IsNearlyEqual(Option.Value, Def.DefaultValue, 0.001f)) {
                    ++ValueDefaults;
                    if (MarkedDefaults == 0) {
                        ResolvedDefault = &Option;
                    }
                }
            }

            if (MarkedDefaults > 1) {
                Context.AddError(FText::Format(
                    LOCTEXT("MultipleOptionDefaults", "'{0}' marks more than one option as the default."), Named));
                Result = EDataValidationResult::Invalid;
            }
            else if (MarkedDefaults == 0 && ValueDefaults != 1) {
                Context.AddError(FText::Format(
                    LOCTEXT("AmbiguousOptionDefault",
                            "'{0}' needs exactly one option matching DefaultValue, or one option explicitly marked as default."),
                    Named));
                Result = EDataValidationResult::Invalid;
            }
            else if (MarkedDefaults == 1 && ResolvedDefault &&
                     !FMath::IsNearlyEqual(ResolvedDefault->Value, Def.DefaultValue, 0.001f)) {
                Context.AddError(FText::Format(
                    LOCTEXT("OptionDefaultValueMismatch",
                            "'{0}' marks a default option whose value disagrees with DefaultValue."), Named));
                Result = EDataValidationResult::Invalid;
            }

            if (ResolvedDefault && ResolvedDefault->Requires.IsValid()) {
                Context.AddError(FText::Format(
                    LOCTEXT("UnavailableOptionDefault",
                            "'{0}' has a hardware-gated default. Reset must be available on every supported machine."),
                    Named));
                Result = EDataValidationResult::Invalid;
            }
        }

        if (Def.Control == EMythicSettingControl::Slider && (Def.MaxValue <= Def.MinValue || Def.StepSize <= 0.f)) {
            Context.AddError(FText::Format(
                LOCTEXT("SliderRange", "Set a positive step and a maximum above the minimum for '{0}'."), Named));
            Result = EDataValidationResult::Invalid;
        }

        if (Def.DisplayUnit == EMythicSettingUnit::FramesPerSecond) {
            const auto IsRate = [](float Rate) { return Rate > 0.f && Rate == FMath::RoundToFloat(Rate); };
            const bool bValidDefault = Def.DefaultValue == 0.f || (IsRate(Def.DefaultValue)
                && FMath::IsWithinInclusive(Def.DefaultValue, Def.MinValue, Def.MaxValue));
            if (Def.Control != EMythicSettingControl::Slider || !Def.Options.IsEmpty() || Def.UncappedLabel.IsEmpty()
                || !IsRate(Def.MinValue) || !IsRate(Def.MaxValue) || !bValidDefault || Def.StepSize != 1.f
                || Def.DisplayDecimals != 0 || Def.DisplayBias != 0.f || Def.DisplayScale != 1.f
                || Def.EndStopWidth <= 0.f || Def.EndStopWidth >= 1.f || Def.QuickStep < 1 || Def.LongStep < Def.QuickStep) {
                Context.AddError(FText::Format(LOCTEXT("BadFrameSlider",
                    "'{0}' needs a whole FPS slider, positive rates, single steps, ordered repeat speeds and a named uncapped stop."), Named));
                Result = EDataValidationResult::Invalid;
            }
        }

        // A slider that offers what the setter's clamp refuses leaves the handle stuck short of the end
        // it just travelled to, and Reset lands somewhere the row never claimed was the default.
        float ClampMin = 0.0f;
        float ClampMax = 0.0f;
        float ClampDefault = 0.0f;
        if (Def.Control == EMythicSettingControl::Slider && Def.Source == EMythicSettingSource::Property &&
            UMythicUserSettings::GetClampedPropertyRange(Def.SourceName, ClampMin, ClampMax, ClampDefault) &&
            (!FMath::IsNearlyEqual(Def.MinValue, ClampMin, 0.001f) ||
             !FMath::IsNearlyEqual(Def.MaxValue, ClampMax, 0.001f) ||
             !FMath::IsNearlyEqual(Def.DefaultValue, ClampDefault, 0.001f))) {
            Context.AddError(FText::Format(
                LOCTEXT("SliderClampMismatch",
                        "'{0}' authors {1}..{2} default {3}, but '{4}' is clamped to {5}..{6} default {7}."),
                Named, Def.MinValue, Def.MaxValue, Def.DefaultValue,
                FText::FromString(Def.SourceName.ToString()), ClampMin, ClampMax, ClampDefault));
            Result = EDataValidationResult::Invalid;
        }
    }

    return Result;
}
#endif

#undef LOCTEXT_NAMESPACE
