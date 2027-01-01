// Copyright Stellar Games. All Rights Reserved.

#include "MythicAppearanceWidget.h"
#include "CommonTextBlock.h"
#include "Components/ScrollBox.h"
#include "Components/EditableText.h"
#include "UI/Widgets/MythicTextEntry.h"
#include "Components/VerticalBox.h"
#include "Settings/MythicPopulationSettings.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/Settings/MythicSettingRowBase.h"
#include "UI/Widgets/MythicBoundActionButton.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"

namespace {
using FFigure = FMythicBodyShape;

const FFloatProperty* FeatureField(FName Feature) {
    return FindFProperty<FFloatProperty>(FFigure::StaticStruct(), Feature);
}

// The rig uses zero for the sculpted model. That stop belongs in the middle of the control.
float ReadFeature(const FFloatProperty& Field, const FFigure& Figure) {
    const float Value = Field.GetPropertyValue_InContainer(&Figure);
    if (Field.GetFName() != GET_MEMBER_NAME_CHECKED(FFigure, BodyMassIndex) || Value == 0.f) return Value;
    const auto& Tuning = UMythicPopulationSettings::Get().BodyShapes;
    const float Centre = Tuning.TypicalWeight;
    if (Value < Centre) return -FMath::GetRangePct(Centre, Tuning.WeightRange.X, Value);
    return FMath::GetRangePct(Centre, Tuning.WeightRange.Y, Value);
}

float ShapeValue(FName Feature, float Position) {
    Position = FMath::Clamp(Position, -1.f, 1.f);
    if (Feature != GET_MEMBER_NAME_CHECKED(FFigure, BodyMassIndex)) return Position;
    if (FMath::IsNearlyZero(Position, .005f)) return 0.f;
    const auto& Tuning = UMythicPopulationSettings::Get().BodyShapes;
    return FMath::Lerp(Tuning.TypicalWeight, Position < 0.f ? Tuning.WeightRange.X : Tuning.WeightRange.Y, FMath::Abs(Position));
}
}

bool UMythicAppearanceWidget::IsShaping() const {
    return !bGearTab && Sections.IsValidIndex(Section - 1);
}

bool UMythicAppearanceWidget::IsCloseUp() const {
    return IsShaping() && Sections[Section - 1].bCloseUp;
}

bool UMythicAppearanceWidget::IsEditingNumber() const {
    const auto* Row = Cast<UMythicSettingRowBase>(LastFocus.Get());
    return Row && Row->FocusedNumber();
}

void UMythicAppearanceWidget::SetSection(int32 Index, bool) {
    if (bConfirming || bGearTab || !IsActivated() || Section == Index || Index < 0 || Index > Sections.Num()) return;
    const bool bReusingSliders = IsShaping() && Index > 0;
    Section = Index;
    if (Preview) Preview->FrameFace(IsCloseUp());
    LastFocus = RegionChoice;
    RegionChoice->SetUserFocus(GetOwningPlayer());
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Leaf);
    if (bReusingSliders) {
        Features->SetIsEnabled(false);
        UMythicUIManagerSubsystem::Transition(Features, ESlateVisibility::Collapsed,
            FSimpleDelegate::CreateWeakLambda(this, [this] {
                if (IsActivated() && IsShaping()) {
                    BuildFeatures();
                    RefreshChoices();
                }
            }));
        return;
    }
    BuildFeatures();
    RefreshChoices();
}

void UMythicAppearanceWidget::BuildFeatures() {
    const bool bFeatures = IsShaping();
    RegionChoice->SetVisibility(bGearTab || Sections.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
    RegionChoice->Display(Section, false);
    ChoiceScroll->ScrollToStart();
    const auto Swap = [](UWidget* Panel, bool bShow) {
        Panel->SetIsEnabled(bShow);
        UMythicUIManagerSubsystem::Transition(Panel, bShow ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
    };
    Swap(Choices, !bFeatures);
    Swap(Features, bFeatures);
    RestoreSection->SetVisibility(bFeatures ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
    if (!bFeatures || !SliderClass) return;
    int32 Index = 0;
    for (const auto& Description : Sections[Section - 1].Fields) {
        const FName Feature = Description.Feature;
        const auto* Field = FeatureField(Feature);
        if (!ensure(Field)) continue;
        const bool bHair = Feature == GET_MEMBER_NAME_CHECKED(FFigure, HairLength)
            || Feature == GET_MEMBER_NAME_CHECKED(FFigure, HairVolume) || Feature == GET_MEMBER_NAME_CHECKED(FFigure, HairTone);
        if (bHair && Draft.Hair == "Bald") continue;
        auto* Slider = Cast<UMythicSettingRowBase>(Features->GetChildAt(Index++));
        if (!Slider) {
            Slider = ChoicePool.GetOrCreateInstance<UMythicSettingRowBase>(SliderClass);
            Features->AddChild(Slider);
            Slider->OnLocalFocus.BindUObject(this, &ThisClass::FocusFeature, Slider);
            Slider->CanFollowPointer.BindWeakLambda(this, [this] {
                return !bConfirming && !IsEditingNumber() &&
                    (!Creation.IsBound() || !NewName->Editor->HasUserFocus(GetOwningPlayer()));
            });
        }
        Slider->SetVisibility(ESlateVisibility::Visible);
        FMythicSettingDefinition Def;
        Def.Label = Description.Label;
        Def.Control = EMythicSettingControl::Slider;
        Def.SourceName = Feature;
        Def.MinValue = -1.f;
        Def.MaxValue = 1.f;
        Def.DisplayScale = 100.f;
        Def.StepSize = .02f;
        Slider->SetLocalSlider(Def, ReadFeature(*Field, Draft.Body), ReadFeature(*Field, Baseline.Recipe.Body),
            FMythicNumberSample::CreateUObject(this, &ThisClass::ChangeFeature, Feature));
    }
    for (; Index < Features->GetChildrenCount(); ++Index) {
        Features->GetChildAt(Index)->SetVisibility(ESlateVisibility::Collapsed);
    }
}

void UMythicAppearanceWidget::FocusFeature(UMythicSettingRowBase* Control) {
    LastFocus = Control;
    ChoiceScroll->ScrollWidgetIntoView(Control, false, EDescendantScrollDestination::IntoView);
}

void UMythicAppearanceWidget::ChangeFeature(float Value, bool bCommit, FName Feature) {
    if (!IsActivated() || !IsShaping() || bConfirming || bAwaiting || bUncertain || IsConflict()) return;
    const auto* Field = FeatureField(Feature);
    if (!Field || !FMath::IsFinite(Value)) return;
    FFigure Body = Draft.Body;
    Field->SetPropertyValue_InContainer(&Body, ShapeValue(Feature, Value));
    if (!Body.IsValid()) return;
    if (Preview) Preview->TryBody(Body);
    if (bCommit) {
        Draft.Body = Body;
        RefreshChoices();
    }
}

void UMythicAppearanceWidget::RestoreFeatures() {
    if (!IsShaping() || bConfirming || bAwaiting || bUncertain || IsConflict()) return;
    for (const auto& Description : Sections[Section - 1].Fields) {
        if (const auto* Field = FeatureField(Description.Feature)) {
            Field->SetPropertyValue_InContainer(&Draft.Body, Field->GetPropertyValue_InContainer(&Baseline.Recipe.Body));
        }
    }
    BuildFeatures();
    RefreshPreview();
    RegionChoice->SetUserFocus(GetOwningPlayer());
}
