#include "MythicAppearanceWidget.h"
#include "MythicCharacterPageWidget.h"
#include "Character/Appearance/MythicAppearanceComponent.h"
#include "Character/Appearance/MythicAppearancePreview.h"
#include "Player/MythicCharacter.h"
#include "Player/MythicPlayerState.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/MythicUIStyle.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UI/Settings/MythicSettingRowBase.h"
#include "Settings/MythicPopulationSettings.h"
#include "UI/FrontEnd/MythicTitleScreen.h"
#include "Subsystem/SaveSystem/MythicSaveGameSubsystem.h"
#include "UI/Widgets/MythicClothImage.h"
#include "UI/Widgets/MythicHoldIndicator.h"
#include "UI/Widgets/MythicIllustration.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"
#include "CommonActionWidget.h"
#include "Components/EditableText.h"
#include "Components/SizeBox.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/SkeletalMesh.h"
#include "UI/Widgets/MythicTextEntry.h"
#include "CommonInputSettings.h"
#include "Components/Button.h"
#include "ICommonInputModule.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UI/Widgets/MythicBoundActionButton.h"
#include "UI/Controls/MythicModalInputProcessor.h"
#include "CommonInputSubsystem.h"
#include "Engine/LocalPlayer.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "CommonTextBlock.h"
#include "Input/CommonUIInputTypes.h"
#include "InputAction.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "Widgets/CommonActivatableWidgetContainer.h"
#include "Components/VerticalBox.h"
#include "Components/ScrollBox.h"
#include "Components/Image.h"
#include "Engine/TextureRenderTarget2D.h"
#include "TimerManager.h"

namespace {
FGameplayTag AppearanceLayer() { return FGameplayTag::RequestGameplayTag(TEXT("UI.Layer.Modal")); }
FText OriginalColor() { return NSLOCTEXT("Appearance","Original","Original"); }

void SelectChoiceButton(UCommonButtonBase& Button, bool bCurrent) {
    // SetIsSelected(false) only clears toggle buttons. These choices are exclusive.
    if (Button.GetSelected() == bCurrent) return;
    if (bCurrent) Button.SetIsSelected(true, false);
    else Button.ClearSelection();
}

void RevealPart(UWidget* Part, bool bShow) {
    UMythicUIManagerSubsystem::Transition(Part, bShow ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
}

void ShowValue(UCommonTextBlock& Block, const FText& Value) {
    if (!Value.IsEmpty()) Block.SetText(Value);
    RevealPart(&Block, !Value.IsEmpty());
}
}
UMythicAppearanceWidget::UMythicAppearanceWidget(const FObjectInitializer& Initializer):Super(Initializer) {
    InputConfig=EMythicWidgetInputMode::Menu; bIsBackHandler=true; bIsModal=true;
}
void UMythicDyeSample::Show(const FMythicAppearancePalette* Palette, bool bOriginal) {
    SetIsFocusable(false);
    SetIsSelectable(true);
    SetIsInteractableWhenSelected(true);
    Dye->SetVisibility(Palette ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    Original->SetVisibility(bOriginal ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    if (Palette) {
        if (auto* Ink = Dye->GetDynamicMaterial()) Ink->SetVectorParameterValue(SwatchParameter, Palette->Swatch);
    }
}

void UMythicDyeSample::NativeOnSelected(bool bBroadcast) {
    Super::NativeOnSelected(bBroadcast);
    RevealPart(SelectedMark, true);
}

void UMythicDyeSample::NativeOnDeselected(bool bBroadcast) {
    Super::NativeOnDeselected(bBroadcast);
    RevealPart(SelectedMark, false);
}

void UMythicAppearanceChoice::ReleaseSlateResources(bool bReleaseChildren) {
    Super::ReleaseSlateResources(bReleaseChildren);
    ColorPool.ReleaseAllSlateResources();
}

void UMythicAppearanceChoice::NativeOnInitialized() {
    Super::NativeOnInitialized();
    Earlier->OnClicked.AddDynamic(this, &UCommonRotator::ShiftTextLeft);
    Later->OnClicked.AddDynamic(this, &UCommonRotator::ShiftTextRight);
    OnClicked().AddUObject(this, &UCommonRotator::ShiftTextRight);
}

void UMythicAppearanceChoice::Populate(const FText& Caption, const UItemDefinition* Garment, TArray<FText> Names,
                                       const TArray<const FMythicAppearancePalette*>& Colors, bool bFirstIsOriginal) {
    Field->SetText(Caption);
    PopulateTextLabels(MoveTemp(Names));
    EquipmentTitle->SetVisibility(Garment ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    GarmentIcon->SetItem(Garment);
    if (Garment) GarmentName->SetText(Garment->Name);
    Swatches->SetVisibility(Colors.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::SelfHitTestInvisible);
    for (int32 I = 0; I < Colors.Num(); ++I) {
        auto* Sample = Cast<UMythicDyeSample>(Samples->GetChildAt(I));
        if (!Sample) {
            if (!ensure(SampleClass)) return;
            Sample = ColorPool.GetOrCreateInstance<UMythicDyeSample>(SampleClass);
            Samples->AddChild(Sample);
            Sample->OnClicked().AddUObject(this, &ThisClass::Pick, I);
        }
        Sample->SetVisibility(ESlateVisibility::Visible);
        Sample->Show(Colors[I], bFirstIsOriginal && I == 0);
    }
    for (int32 I = Colors.Num(); I < Samples->GetChildrenCount(); ++I) {
        Samples->GetChildAt(I)->SetVisibility(ESlateVisibility::Collapsed);
    }
}

void UMythicAppearanceChoice::Pick(int32 Index) {
    if (!IsInteractionEnabled()) return;
    SetUserFocus(GetOwningPlayer());
    SetSelectedItem(Index);
    OnRotatedEvent.Broadcast(Index, false);
}

void UMythicAppearanceChoice::Display(int32 Index, bool bChanged) {
    if (Index != INDEX_NONE) SetSelectedItem(Index);
    else MyText->SetText(NSLOCTEXT("Appearance", "Unavailable", "Unavailable saved choice"));
    for (int32 I = 0; I < Samples->GetChildrenCount(); ++I) {
        SelectChoiceButton(*CastChecked<UMythicDyeSample>(Samples->GetChildAt(I)), I == Index);
    }
    RevealPart(Changed, bChanged);
#if WITH_ACCESSIBILITY
    if (auto Widget = GetCachedWidget()) {
        Widget->SetAccessibleBehavior(EAccessibleBehavior::Custom,
            FText::Format(NSLOCTEXT("Appearance", "Choice", "{0}: {1}"), Field->GetText(), MyText->GetText()));
    }
#endif
}

void UMythicAppearanceWidget::ReleaseSlateResources(bool bReleaseChildren) {
    Super::ReleaseSlateResources(bReleaseChildren);
    ChoicePool.ReleaseAllSlateResources();
}

void UMythicAppearanceWidget::NativePreConstruct() {
    Super::NativePreConstruct();
    if (NewName && NewName->Editor) NewName->Editor->SetHintText(NSLOCTEXT("Appearance", "NameHint", "Your name"));
    if (Randomise) Randomise->SetChoice(NSLOCTEXT("Appearance", "Randomise", "Randomise"), Randomise->Print);
    if (ZoomOut) ZoomOut->SetChoice(INVTEXT("−"), nullptr);
    if (ZoomIn) ZoomIn->SetChoice(INVTEXT("+"), nullptr);

    if (!IsDesignTime()) return;
    if (LightChoice && !Lighting.IsEmpty()) LightChoice->SetChoice(Lighting[0].Label, LightChoice->Print);
    if (CancelButton) CancelButton->SetLabelOverride(NSLOCTEXT("Appearance", "Back", "Back"));
    if (ApplyButton) ApplyButton->SetLabelOverride(CreateLabel);
}

void UMythicAppearanceWidget::NativeOnInitialized() {
    Super::NativeOnInitialized();
    BindActions();
    BindTools();
    TArray<FText> Labels = {NSLOCTEXT("Appearance", "Style", "Style and colours")};
    for (const auto& Group : Sections) Labels.Add(Group.Label);
    RegionChoice->Populate(NSLOCTEXT("Appearance", "Edit", "Adjust"), nullptr, MoveTemp(Labels), {}, false);
    RegionChoice->OnRotatedEvent.AddUObject(this, &ThisClass::SetSection);
    RegionChoice->OnFocusReceived().AddWeakLambda(this, [this] { LastFocus = RegionChoice; });
    NewName->Editor->OnTextCommitted.AddDynamic(this, &ThisClass::NameEntered);
    NewName->Editor->OnTextChanged.AddDynamic(this, &ThisClass::NameChanged);
    Randomise->OnClicked().AddUObject(this, &ThisClass::TryNewLook);
    LightChoice->OnClicked().AddUObject(this, &ThisClass::ChangeLight);
}

void UMythicAppearanceWidget::BindActions() {
    const auto BindTab = [this](UMythicJourneyButton& Button, UCommonActionWidget& Cue, UInputAction* Action,
                                const FText& Caption, bool bEquipment) {
        Button.SetChoice(Caption, Button.Print);
        Button.SetIsSelectable(true);
        Button.SetIsToggleable(false);
        Button.SetShouldSelectUponReceivingFocus(false);
        Button.MuteClick();
        Button.OnClicked().AddUObject(this, &ThisClass::SetTab, bEquipment);
        FMythicActionRim::Attach(Cue);
        Cue.SetEnhancedInputAction(Action);
    };
    BindTab(*BodyTab, *PreviousCue, PreviousTab, NSLOCTEXT("Appearance","BodyTab","Body"), false);
    BindTab(*GearTab, *NextCue, NextTab, NSLOCTEXT("Appearance","GearTab","Equipment"), true);

    const auto Bind = [this](UMythicBoundActionButton& Button, FText Label, auto Action) {
        Button.SetActionBarPromptOnly(false);
        Button.SetLabelOverride(Label);
        Button.bNavigateToNextWidgetOnDisable = true;
        Button.OnClicked().AddWeakLambda(this, MoveTemp(Action));
    };
    Bind(*ApplyButton, NSLOCTEXT("Appearance", "Apply", "Apply"), [this] { Apply(); });
    Bind(*RestoreSection, NSLOCTEXT("Appearance", "RestoreGroup", "Restore section"), [this] { RestoreFeatures(); });
    Bind(*RetryButton, NSLOCTEXT("Appearance", "RetrySave", "Retry save"), [this] { RetrySave(); });
    Bind(*ReloadButton, NSLOCTEXT("Appearance", "Reload", "Review current"), [this] {
        if (!IsConflict()) {
            ReleasePortrait();
            RequestPortrait();
            RefreshChoices();
            RequestRefreshFocus();
            return;
        }
        ReadAccepted();
        BuildChoices();
        RefreshPreview();
        SetNotice(FText::GetEmpty());
        RequestRefreshFocus();
    });
    Bind(*CancelButton, NSLOCTEXT("Appearance", "Back", "Back"), [this] { Close(); });
    CancelButton->SetGlyphEnhancedAction(ICommonInputModule::GetSettings().GetEnhancedInputBackAction());
    Bind(*SaveAndExit, NSLOCTEXT("Appearance", "ApplyAndClose", "Apply and close"), [this] {
        SetExitPrompt(false);
        Apply(true);
    });
    Bind(*Discard, NSLOCTEXT("Appearance", "Discard", "Discard changes"), [this] {
        if (Creation.IsBound()) Creation.Execute(false);
        else ForceClose();
    });
    Bind(*KeepEditing, NSLOCTEXT("Appearance", "KeepEditing", "Keep editing"), [this] { SetExitPrompt(false); });
}

void UMythicAppearanceWidget::BindTools() {
    const auto Bind = [this](UMythicJourneyButton& Button, const FText& Hint, auto Action) {
        ToolLabels.Add(&Button, Hint);
        Button.OnClicked().AddWeakLambda(this, [this, Action] {
            if (Preview && !bConfirming) Action(*Preview);
        });
        Button.OnHovered().AddUObject(this, &ThisClass::ShowToolHint);
        Button.OnUnhovered().AddUObject(this, &ThisClass::ShowToolHint);
        Button.OnFocusReceived().AddUObject(this, &ThisClass::ShowToolHint);
        Button.OnFocusLost().AddUObject(this, &ThisClass::ShowToolHint);
    };
    Bind(*TurnLeft, NSLOCTEXT("Appearance","RotateLeft","Rotate left"), [this](auto& View) { View.Orbit(-Lens.TurnStep); });
    Bind(*TurnRight, NSLOCTEXT("Appearance","RotateRight","Rotate right"), [this](auto& View) { View.Orbit(Lens.TurnStep); });
    Bind(*ResetView, NSLOCTEXT("Appearance","ResetView","Reset view"), [](auto& View) { View.ResetView(); });
    Bind(*ZoomOut, NSLOCTEXT("Appearance","ZoomOut","Zoom out"), [](auto& View) { View.Zoom(-1.f); });
    Bind(*ZoomIn, NSLOCTEXT("Appearance","ZoomIn","Zoom in"), [](auto& View) { View.Zoom(1.f); });
}

void UMythicAppearanceWidget::ShowPortraitTools(bool bShow) {
    // Keep the portrait the same size while the decision replaces the controls.
    if (bShow) ToolShelf->ClearMinDesiredHeight();
    else ToolShelf->SetMinDesiredHeight(ToolShelf->GetDesiredSize().Y);
    ViewControls->SetIsEnabled(bShow);
    UMythicUIManagerSubsystem::Transition(ViewControls,
        bShow ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
    ShowToolHint();
}

void UMythicAppearanceWidget::ShowToolHint() {
    if (bConfirming) {
        ShowValue(*ToolHint, FText::GetEmpty());
        return;
    }
    const FText* Hover = nullptr;
    const FText* Focus = nullptr;
    for (const auto& Pair : ToolLabels) {
        if (const auto* Tool = Pair.Key.Get()) {
            if (Tool->IsHovered()) Hover = &Pair.Value;
            if (Tool->HasUserFocus(GetOwningPlayer())) Focus = &Pair.Value;
        }
    }
    ShowValue(*ToolHint, Hover ? *Hover : Focus ? *Focus : FText::GetEmpty());
}

void UMythicAppearanceWidget::BeginCreation(FMythicFirstAppearance OnDecision) {
    Creation = MoveTemp(OnDecision);
    Catalog = UMythicAppearanceCatalog::Get();
    NameProblem = FText::GetEmpty();
    NewName->Editor->SetText(FText::GetEmpty());
    Baseline = {};
    if (Catalog) Baseline.Recipe = Catalog->DefaultRecipe;
    Draft = Baseline.Recipe;
    bGearTab = bConfirming = false;
    PersonalRow = Section = 0;
    LastFocus.Reset();
    LightIndex = 0;
    SetNotice(FText::GetEmpty());
    BuildChoices();
    ActivateWidget();
}

FString UMythicAppearanceWidget::ChosenName() const {
    return NewName->Editor->GetText().ToString().TrimStartAndEnd();
}

void UMythicAppearanceWidget::CreationFailed(const FText& Error) {
    SetNotice(Error);
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Denied);
    NewName->Editor->SetUserFocus(GetOwningPlayer());
}

void UMythicAppearanceWidget::NameEntered(const FText&, ETextCommit::Type Method) {
    if (Method != ETextCommit::OnEnter || !Creation.IsBound() || bConfirming) return;
    if (ApplyButton->GetIsEnabled()) ApplyButton->SetUserFocus(GetOwningPlayer());
    else if (ChosenName().IsEmpty() || !NameProblem.IsEmpty()) {
        CreationFailed(UMythicSaveGameSubsystem::LocalNameError(NewName->Editor->GetText().ToString()));
    }
}

void UMythicAppearanceWidget::NameChanged(const FText& Text) {
    if (!Creation.IsBound() || !IsActivated()) return;
    NameProblem = Text.IsEmpty() ? FText::GetEmpty() : UMythicSaveGameSubsystem::LocalNameError(Text.ToString());
    SetNotice(FText::GetEmpty());
    RefreshChoices();
}

void UMythicAppearanceWidget::SetUpActions() {
    const bool bNew = Creation.IsBound();
    Topics->SetVisibility(bNew ? ESlateVisibility::Collapsed : ESlateVisibility::SelfHitTestInvisible);
    Introduction->SetVisibility(bNew ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
    ExitPrompt->SetIsEnabled(bConfirming);
    ShowPortraitTools(!bConfirming);
    Options->SetIsEnabled(!bConfirming);
    if (bNew) {
        ApplyButton->SetLabelOverride(CreateLabel);
        SaveAndExit->SetLabelOverride(CreateLabel);
    } else {
        for (auto* Action : {PreviousTab.Get(), NextTab.Get()}) {
            FBindUIActionArgs Args(Action, false, FSimpleDelegate::CreateWeakLambda(this, [this] { SetTab(!bGearTab); }));
            Args.InputMode = ECommonInputMode::Menu;
            TabBindings.Add(RegisterUIActionBinding(Args));
        }
    }
}

void UMythicAppearanceWidget::TryNewLook() {
    if (!Creation.IsBound() || bConfirming || !Catalog) return;
    const auto Original = Draft;
    Draft.Body = UMythicPopulationSettings::Get().BodyShapes.Sample(static_cast<uint32>(FMath::Rand()));
    for (auto& Row : Rows) {
        if (Row.Values.Num() > 1) Row.Write(Row.Values[FMath::RandHelper(Row.Values.Num())]);
    }
    if (Original == Draft && Rows.Num() > 0) {
        auto& Body = Rows[0];
        if (Body.Values.Num() > 1) Body.Write(Body.Values[0] == Body.Read() ? Body.Values[1] : Body.Values[0]);
    }
    SetNotice(FText::GetEmpty());
    BuildFeatures();
    RefreshPreview();
}

void UMythicAppearanceWidget::ChangeLight() {
    if (Lighting.IsEmpty() || bConfirming) return;
    LightIndex = (LightIndex + 1) % Lighting.Num();
    LightPortrait(true);
}

void UMythicAppearanceWidget::LightPortrait(bool bFade) {
    if (!Lighting.IsValidIndex(LightIndex)) {
        LightChoice->SetVisibility(ESlateVisibility::Collapsed);
        return;
    }
    const auto& Light = Lighting[LightIndex];
    LightChoice->SetChoice(Light.Label, LightChoice->Print);
    const auto* Settings = UMythicUserSettings::Get();
    const bool bDirect = Settings && Settings->GetReducedInterfaceMotion();
    if (Preview) Preview->Light(Light, bFade && !bDirect ? FMythicUIStyle::Get().RevealSeconds : 0.f);
}

void UMythicAppearanceWidget::Open(UMythicCharacterPageWidget* InPage,UWidget* InReturn) {
    Page=InPage; ReturnFocus=InReturn; Catalog=UMythicAppearanceCatalog::Get();
    auto* PS=GetOwningPlayer()?GetOwningPlayer()->GetPlayerState<AMythicPlayerState>():nullptr;
    Appearance=PS?PS->FindComponentByClass<UMythicAppearanceComponent>():nullptr;
    if (!Appearance.IsValid() || !Catalog) return;
    Appearance->MarkEquipmentDirty();
    Appearance->OnAppearanceChanged.AddUniqueDynamic(this,&ThisClass::StateChanged);
    Appearance->OnAppearanceResult.AddUniqueDynamic(this,&ThisClass::Result);
    bCloseAfter = bAwaiting = bUncertain = bCommitReconciled = bConfirming = false;
    Request.Invalidate();
    SubmittedItemRevisions.Reset();
    AppliedRevision = INDEX_NONE;
    LastFocus.Reset();
    SetNotice(FText::GetEmpty());
    ReadAccepted();
    BuildChoices();
    if (!bOnLayer) if (auto* Manager=GetGameInstance()->GetSubsystem<UMythicUIManagerSubsystem>()) {
        bOnLayer=true;
        if (!Manager->TryAddWidgetInstanceToPlayerLayer(AppearanceLayer(),GetOwningPlayer(),this,AttachedLayer)) { bOnLayer=false; StopLocalWork(); return; }
    }
    if (!bOnLayer) { StopLocalWork(); return; }
    if (!IsActivated()) ActivateWidget();
    if (Appearance->GetLastReceipt().Session==Baseline.Session) Result(Appearance->GetLastReceipt());
    RefreshChoices();
}
void UMythicAppearanceWidget::NativeOnActivated() {
    Super::NativeOnActivated();
    if (auto* Input = UCommonInputSubsystem::Get(GetOwningLocalPlayer())) {
        DeviceHandle = Input->OnInputMethodChangedNative.AddWeakLambda(this, [this](ECommonInputType) {
            ResetPreviewAxes();
            CancelTurn();
        });
    }
    if (FSlateApplication::IsInitialized()) {
        InputActivationHandle = FSlateApplication::Get().OnApplicationActivationStateChanged().AddWeakLambda(this, [this](bool bActive) {
            if (bActive && PreviewInput) PreviewInput->Start();
            if (!bActive) {
                ResetPreviewAxes();
                CancelTurn();
            }
        });
    }
    DeviceConnectionHandle=IPlatformInputDeviceMapper::Get().GetOnInputDeviceConnectionChange().AddWeakLambda(this,[this](EInputDeviceConnectionState,FPlatformUserId User,FInputDeviceId){if(const auto* Local=GetOwningLocalPlayer();Local && Local->GetPlatformUserId()==User)ResetPreviewAxes();});
    if (!Creation.IsBound()) UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Open);
    SetUpActions();
    UMythicUIManagerSubsystem::Transition(bConfirming ? ExitPrompt.Get() : Options.Get(), ESlateVisibility::SelfHitTestInvisible);
    RequestPortrait();
}

void UMythicAppearanceWidget::RequestPortrait() {
    Preview = NewObject<UMythicAppearancePreview>(this);
    bPreviewResolved = false;
    UpdatePortrait(EPortrait::Loading);
    if (!Creation.IsBound()) {
        auto* Character = Cast<AMythicCharacter>(GetOwningPlayerPawn());
        StartPortrait(Character && Character->GetMesh() ? Character->GetMesh()->GetSkeletalMeshAsset() : nullptr);
        return;
    }
    if (StartingBody.Get() || StartingBody.IsNull()) {
        StartPortrait(StartingBody.Get());
        return;
    }
    LoadingBody = UAssetManager::GetStreamableManager().RequestAsyncLoad(StartingBody.ToSoftObjectPath(),
        FStreamableDelegate::CreateWeakLambda(this, [this, Active = TWeakObjectPtr<UMythicAppearancePreview>(Preview)] {
            if (!Active.IsValid() || Preview != Active.Get() || !IsActivated()) return;
            LoadingBody.Reset();
            StartPortrait(StartingBody.Get());
        }));
    if (!LoadingBody) StartPortrait(nullptr);
}

void UMythicAppearanceWidget::StartPortrait(USkeletalMesh* Mesh) {
    if (Preview->Start(Mesh, Lens)) {
        if (auto* Ink = PreviewImage->GetDynamicMaterial()) Ink->SetTextureParameterValue(PortraitParameter, Preview->GetTexture());
        LightPortrait(false);
        Preview->FrameFace(IsCloseUp());
    }
    RefreshPreview();
}

void UMythicAppearanceWidget::ReadAccepted() {
    if (!Appearance.IsValid()) return;
    Baseline=Appearance->GetState(); Draft=Baseline.Recipe; Appearance->GetEquipment(Equipment); DraftItems.Reset();
    for (const auto& Item:Equipment) if (Catalog->FindGear(Item.Item)) DraftItems.Add(Item.ItemGuid,Item.Appearance);
}
void UMythicAppearanceWidget::AddChoice(FChoiceRow Row, const UItemDefinition* Garment) {
    const int32 Index = Rows.Num();
    if (!ensure(ChoiceClass && !Row.Values.IsEmpty() && Row.Values.Num() == Row.Names.Num())) return;
    auto* Choice = Cast<UMythicAppearanceChoice>(Choices->GetChildAt(Index));
    if (!Choice) {
        Choice = ChoicePool.GetOrCreateInstance<UMythicAppearanceChoice>(ChoiceClass);
        Choices->AddChild(Choice);
        Choice->OnRotatedEvent.AddWeakLambda(this, [this, Index](int32 Value, bool) { SelectChoice(Value, Index); });
        Choice->OnFocusReceived().AddUObject(this, &ThisClass::RememberChoice, Index);
    }
    TArray<const FMythicAppearancePalette*> Colors;
    if (Row.bPalette) {
        for (const FName Value : Row.Values) {
            Colors.Add(Catalog->FindPalette(Value.IsNone() ? Row.OriginalPalette : Value));
        }
    }
    Choice->Populate(Row.Label, Garment, MoveTemp(Row.Names), Colors, Row.Values[0].IsNone());
    Choice->SetVisibility(ESlateVisibility::Visible);
    Row.Widget = Choice;
    Rows.Add(MoveTemp(Row));
}

void UMythicAppearanceWidget::RememberChoice(int32 Row) {
    if (!Rows.IsValidIndex(Row)) return;
    if (bGearTab) GearRow = Row;
    else PersonalRow = Row;
    LastFocus = Rows[Row].Widget.Get();
    ChoiceScroll->ScrollWidgetIntoView(LastFocus.Get(), false, EDescendantScrollDestination::IntoView);
}

void UMythicAppearanceWidget::BuildChoices() {
    if (!Catalog) return;
    Rows.Reset();
    const auto Personal = [this](const FText& Label, FName FMythicAppearanceRecipe::* Field, FName Domain) {
        FChoiceRow Row;
        Row.Label = Label;
        Row.BaselineValue = Baseline.Recipe.*Field;
        Row.Read = [this, Field] { return Draft.*Field; };
        Row.Write = [this, Field](FName Value) { Draft.*Field = Value; };
        Row.bPalette = true;
        Row.bHairColor = Field == &FMythicAppearanceRecipe::HairPalette;
        for (const auto& Palette : Catalog->Palettes) {
            if (Palette.Domain == Domain) {
                Row.Values.Add(Palette.Id);
                Row.Names.Add(Palette.Label);
            }
        }
        AddChoice(MoveTemp(Row));
    };
    if (!bGearTab) {
        FChoiceRow Body;
        Body.Label = NSLOCTEXT("Appearance", "BodyStyle", "Body style");
        Body.BaselineValue = Baseline.Recipe.Frame;
        Body.Read = [this] { return Draft.Frame; };
        Body.Write = [this](FName Frame) {
            Draft.Frame = Frame;
            if (const auto* Match = Catalog->FindFrame(Frame)) Draft.Head = Match->HeadId;
        };
        for (const auto& Frame : Catalog->Frames) {
            Body.Values.Add(Frame.Id);
            Body.Names.Add(Frame.Label);
        }
        AddChoice(MoveTemp(Body));

        FChoiceRow Hair;
        Hair.Label = NSLOCTEXT("Appearance", "Hair", "Hair");
        Hair.BaselineValue = Baseline.Recipe.Hair;
        Hair.Values = {FName("Adventurer"), FName("Bald")};
        Hair.Names = {NSLOCTEXT("Appearance","Adventurer","Adventurer"), NSLOCTEXT("Appearance","Bald","Bald")};
        Hair.Read = [this] { return Draft.Hair; };
        Hair.Write = [this](FName Value) { Draft.Hair = Value; };
        AddChoice(MoveTemp(Hair));

        Personal(NSLOCTEXT("Appearance","Skin","Skin"), &FMythicAppearanceRecipe::SkinPalette, TEXT("Skin"));
        Personal(NSLOCTEXT("Appearance","EyeColor","Eye colour"), &FMythicAppearanceRecipe::EyePalette, TEXT("Eyes"));
        Personal(NSLOCTEXT("Appearance","HairColor","Hair colour"), &FMythicAppearanceRecipe::HairPalette, TEXT("Hair"));
    } else {
        for (const auto& Item : Equipment) {
            const auto* Gear = Catalog->FindGear(Item.Item);
            if (!Gear) continue;
            const auto* Fit = Gear->Fits.FindByPredicate([this](const auto& F) { return F.Frame == Draft.Frame; });
            if (!Fit) continue;
            TSet<FName> Added;
            for (FName Id : Fit->Parts) {
                const auto* Part = Catalog->FindPart(Id);
                if (!Part) continue;
                for (const auto& Binding : Part->Materials) {
                    const FName Channel = Binding.Channel;
                    if (Channel == "Skin" || Channel == "Hair" || Channel == "Eyes"
                        || Channel.IsNone() || Added.Contains(Channel)) continue;
                    const FGuid Guid = Item.ItemGuid;
                    const auto Matches = [Channel](const auto& Dye) { return Dye.Channel == Channel; };
                    FChoiceRow Row;
                    Row.Label = Binding.Label;
                    Row.bPalette = true;
                    if (const auto* Dye = Item.Appearance.Colors.FindByPredicate(Matches)) Row.BaselineValue = Dye->Palette;
                    if (const auto* Original = Item.Item->OriginalDyes.FindByPredicate(Matches)) Row.OriginalPalette = Original->Palette;
                    Row.Values.Add(NAME_None);
                    Row.Names.Add(OriginalColor());
                    for (const auto& Palette : Catalog->Palettes) {
                        if (Palette.Domain != Binding.PaletteDomain) continue;
                        Row.Values.Add(Palette.Id);
                        Row.Names.Add(Palette.Label);
                    }
                    Row.Read = [this, Guid, Matches] {
                        const auto* ItemDraft = DraftItems.Find(Guid);
                        const auto* Dye = ItemDraft ? ItemDraft->Colors.FindByPredicate(Matches) : nullptr;
                        return Dye ? Dye->Palette : FName();
                    };
                    Row.Write = [this, Guid, Channel, Matches](FName Value) {
                        if (auto* ItemDraft = DraftItems.Find(Guid)) {
                            ItemDraft->Colors.RemoveAll(Matches);
                            if (!Value.IsNone()) ItemDraft->Colors.Add({Channel, Value});
                        }
                    };
                    AddChoice(MoveTemp(Row), Added.IsEmpty() ? Item.Item : nullptr);
                    Added.Add(Channel);
                }
            }
        }
    }
    for (int32 I = Rows.Num(); I < Choices->GetChildrenCount(); ++I) {
        Choices->GetChildAt(I)->SetVisibility(ESlateVisibility::Collapsed);
    }
    NoGear->SetVisibility(Rows.IsEmpty() ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    ChoiceScroll->SetVisibility(Rows.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
    BuildFeatures();
    RefreshChoices();
}

void UMythicAppearanceWidget::SelectChoice(int32 Index, int32 Row) {
    if (!Rows.IsValidIndex(Row) || !Rows[Row].Values.IsValidIndex(Index)) return;
    auto& Choice = Rows[Row];
    if (!bAwaiting && !bUncertain && !bConfirming && !IsConflict() && Choice.Read() != Choice.Values[Index]) {
        bCloseAfter = false;
        Choice.Write(Choice.Values[Index]);
        UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Adjust);
        SetNotice(!Creation.IsBound() && IsDirty() ? NSLOCTEXT("Appearance", "Draft", "Unapplied changes") : FText::GetEmpty());
        RefreshPreview();
    } else {
        RefreshChoices();
    }
}

bool UMythicAppearanceWidget::IsDirty() const {
    if (Creation.IsBound() && !ChosenName().IsEmpty()) return true;
    if (Draft != Baseline.Recipe) return true;
    for(const auto& Item:Equipment)if(const auto* D=DraftItems.Find(Item.ItemGuid);D && !D->HasSameColors(Item.Appearance))return true;
    return false;
}
bool UMythicAppearanceWidget::IsConflict() const {
    if (Creation.IsBound()) return !Catalog;
    if (!Appearance.IsValid() || !Appearance->IsReady()) return true;
    const auto Current=Appearance->GetState();return Current.Session!=Baseline.Session || Current.Revision!=Baseline.Revision;
}
void UMythicAppearanceWidget::RefreshChoices() {
    const bool bConflict = IsConflict();
    const bool bEditable = !bAwaiting && !bUncertain && !bConflict;
    const bool bNew = Creation.IsBound();
    auto* Current = bGearTab ? GearTab.Get() : BodyTab.Get();
    SelectChoiceButton(*BodyTab, !bGearTab);
    SelectChoiceButton(*GearTab, bGearTab);
    UWidget* Prior = bNew ? static_cast<UWidget*>(NewName->Editor.Get()) : Current;
    UWidget* First = nullptr;
    const auto Link = [&First, &Prior](UWidget* Next) {
        if (!First) First = Next;
        Next->SetNavigationRuleExplicit(EUINavigation::Up, Prior);
        Prior->SetNavigationRuleExplicit(EUINavigation::Down, Next);
        Prior = Next;
    };
    if (RegionChoice->IsVisible()) Link(RegionChoice);
    if (IsShaping()) {
        bool bChanged = false;
        for (auto* Child : Features->GetAllChildren()) {
            auto* Row = CastChecked<UMythicSettingRowBase>(Child);
            if (!Row->IsVisible()) continue;
            Row->SetIsEnabled(bEditable);
            if (const auto* Field = FindFProperty<FFloatProperty>(FMythicBodyShape::StaticStruct(), Row->GetDefinition().SourceName)) {
                bChanged |= !FMath::IsNearlyEqual(Field->GetPropertyValue_InContainer(&Draft.Body),
                    Field->GetPropertyValue_InContainer(&Baseline.Recipe.Body));
            }
            Link(Row);
        }
        RestoreSection->SetIsEnabled(bEditable && bChanged);
    } else {
        for (const auto& Row : Rows) {
            auto* Choice = Row.Widget.Get();
            if (!Choice) continue;
            const FName Value = Row.Read();
            Choice->Display(Row.Values.IndexOfByKey(Value), Value != Row.BaselineValue);
            Choice->SetIsInteractionEnabled(bEditable);
            if (!bGearTab && Row.bHairColor && Draft.Hair == "Bald") {
                Choice->SetVisibility(ESlateVisibility::Collapsed);
                continue;
            }
            Choice->SetVisibility(ESlateVisibility::Visible);
            Link(Choice);
        }
    }
    const bool bReady = Preview && Preview->IsReady();
    const bool bCanApply = bEditable && bPreviewResolved && bReady &&
        (bNew ? NameProblem.IsEmpty() && !ChosenName().IsEmpty() : IsDirty());
    ApplyButton->SetIsEnabled(bCanApply);
    if (bNew) {
        SaveTitle->SetText(bCanApply
            ? NSLOCTEXT("Appearance", "ConfirmCreation", "Create this character?")
            : NSLOCTEXT("Appearance", "AbandonCreation", "Discard this draft?"));
    }
    if (bConfirming) {
        if (!bCanApply && (SaveAndExit->HasUserFocus(GetOwningPlayer()) || SaveAndExit->HasFocusedDescendants())) {
            KeepEditing->SetUserFocus(GetOwningPlayer());
        }
        UMythicUIManagerSubsystem::Transition(SaveAndExit,
            bCanApply ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
    } else {
        UMythicUIManagerSubsystem::CancelTransition(SaveAndExit);
        SaveAndExit->SetVisibility(bCanApply ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
        SaveAndExit->SetRenderOpacity(1.f);
    }
    SaveAndExit->SetIsEnabled(bCanApply);
    const bool bReload = !bNew && bConflict && !bAwaiting;
    const bool bTryAgain = PortraitState == EPortrait::Failed && bEditable;
    if (bReload || bTryAgain) {
        ReloadButton->SetLabelOverride(bReload
            ? NSLOCTEXT("Appearance", "Reload", "Review current")
            : NSLOCTEXT("Appearance", "RetryPreview", "Retry preview"));
    }
    ReloadButton->SetVisibility(bReload || bTryAgain ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
    const auto Last = Appearance.IsValid() ? Appearance->GetLastReceipt() : FMythicAppearanceReceipt{};
    const bool bRetry = !bNew && Last.Session == Baseline.Session && Last.Result == EMythicAppearanceResult::SaveFailed;
    RetryButton->SetVisibility(bRetry ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);

    UWidget* Bottom = bCanApply ? ApplyButton.Get() : bRetry ? RetryButton.Get()
        : ReloadButton->IsVisible() ? ReloadButton.Get() : CancelButton.Get();
    BodyTab->SetNavigationRuleExplicit(EUINavigation::Down, First ? First : Bottom);
    GearTab->SetNavigationRuleExplicit(EUINavigation::Down, First ? First : Bottom);
    Prior->SetNavigationRuleExplicit(EUINavigation::Down, Bottom);
    if (bNew) Randomise->SetNavigationRuleExplicit(EUINavigation::Down, First ? First : Bottom);
    for (auto* Command : {ApplyButton.Get(), CancelButton.Get(), RetryButton.Get(), ReloadButton.Get(), RestoreSection.Get()}) {
        Command->SetNavigationRuleExplicit(EUINavigation::Up, Prior);
    }
}

void UMythicAppearanceWidget::RefreshPreview() {
    if(!Preview || !Catalog)return;
    auto Items=Equipment;for(auto& Item:Items)if(const auto* D=DraftItems.Find(Item.ItemGuid))Item.Appearance=*D;
    FMythicAppearancePublicState Plan; bPreviewResolved=Catalog->ResolveOutfit(Draft,Items,Plan);
    if(bPreviewResolved)Preview->Apply(Plan);
    RefreshChoices();
}
void UMythicAppearanceWidget::SetTab(bool bGear) {
    if (!IsActivated() || bConfirming || Creation.IsBound() || bGearTab == bGear) return;
    bGearTab = bGear;
    if (Preview) Preview->FrameFace(IsCloseUp());
    LastFocus.Reset();
    BuildChoices();
    UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Page);
    RequestRefreshFocus();
}
void UMythicAppearanceWidget::Apply(bool bInCloseAfter) {
    if (Creation.IsBound()) {
        if (ApplyButton->GetIsEnabled() && Preview && Preview->IsReady() && bPreviewResolved) Creation.Execute(true);
        return;
    }
    if (bAwaiting || bUncertain || IsConflict() || !IsDirty() || !bPreviewResolved || !Preview || !Preview->IsReady()) return;
    FMythicAppearanceEditRequest Edit; Edit.RequestId=FGuid::NewGuid(); Edit.Session=Baseline.Session; Edit.ExpectedRevision=Baseline.Revision;
    Edit.bChangePersonal=Draft!=Baseline.Recipe;Edit.Personal=Draft;
    for(const auto& Item:Equipment)if(const auto* D=DraftItems.Find(Item.ItemGuid);D && !D->HasSameColors(Item.Appearance)) {
        FMythicAppearanceItemEdit E; E.ItemGuid=Item.ItemGuid;E.ExpectedRevision=Item.Appearance.Revision;
        TSet<FName> Channels;for(const auto& C:D->Colors)Channels.Add(C.Channel);for(const auto& C:Item.Appearance.Colors)Channels.Add(C.Channel);
        for(FName Channel:Channels){const auto* Old=Item.Appearance.Colors.FindByPredicate([Channel](const auto& C){return C.Channel==Channel;});const auto* New=D->Colors.FindByPredicate([Channel](const auto& C){return C.Channel==Channel;});if((Old?Old->Palette:NAME_None)!=(New?New->Palette:NAME_None))E.Changes.Add({Channel,New?New->Palette:NAME_None});}
        Edit.Items.Add(MoveTemp(E));
    }
    SubmittedItemRevisions.Reset(); for(const auto& Item:Edit.Items)SubmittedItemRevisions.Add(Item.ItemGuid,Item.ExpectedRevision+1);
    Request=Edit.RequestId;bAwaiting=true;bCloseAfter=bInCloseAfter;bCommitReconciled=false;AppliedRevision=INDEX_NONE;
    SetNotice(NSLOCTEXT("Appearance","Applying","Applying…"));RefreshChoices();
    GetWorld()->GetTimerManager().SetTimer(ResponseDeadline,FTimerDelegate::CreateWeakLambda(this,[this](){
        bAwaiting=false;bUncertain=true;bCloseAfter=false;
        SetNotice(NSLOCTEXT("Appearance","Uncertain","Server response delayed. You can close this window; the submitted change may still complete."));RefreshChoices();
    }),10.f,false);
    Appearance->ServerApplyAppearance(Edit);
}
void UMythicAppearanceWidget::RetrySave() {
    if(!Appearance.IsValid())return;const auto Last=Appearance->GetLastReceipt();
    Appearance->ServerRetryAppearanceSave(Last.RequestId,Last.Session,Last.Revision);SetNotice(NSLOCTEXT("Appearance","Retrying","Retrying save…"));
}
void UMythicAppearanceWidget::Result(const FMythicAppearanceReceipt& Receipt) {
    if(Receipt.Session!=Baseline.Session || (Request.IsValid() && Receipt.RequestId!=Request))return;
    SetNotice(UMythicAppearanceComponent::DescribeResult(Receipt.Result));
    if (Receipt.RequestId == Request && Receipt.Result == EMythicAppearanceResult::SaveFailed) {
        bCloseAfter = false;
        UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Denied);
    }
    if(Receipt.RequestId==Request && !bCommitReconciled) {
        bUncertain=false;
        if(Receipt.Result==EMythicAppearanceResult::Applied || Receipt.Result==EMythicAppearanceResult::Saved || Receipt.Result==EMythicAppearanceResult::SaveFailed){AppliedRevision=Receipt.Revision;bAwaiting=true;}
        else {GetWorld()->GetTimerManager().ClearTimer(ResponseDeadline);bAwaiting=false;Request.Invalidate();bCloseAfter=false;}
    }
    StateChanged();
}
void UMythicAppearanceWidget::StateChanged() {
    if(!Appearance.IsValid())return;
    const auto Current=Appearance->GetState();
    if(Current.Session!=Baseline.Session){bAwaiting=false;bUncertain=false;bCloseAfter=false;Request.Invalidate();GetWorld()->GetTimerManager().ClearTimer(ResponseDeadline);}
    TArray<FMythicAppearanceEquippedItem> Arrived; Appearance->GetEquipment(Arrived);
    bool bItemsArrived=true;
    for(const auto& Expected:SubmittedItemRevisions) bItemsArrived &= Arrived.ContainsByPredicate([&Expected](const auto& Item){return Item.ItemGuid==Expected.Key && Item.Appearance.Revision>=Expected.Value;});
    if((bAwaiting || bUncertain) && AppliedRevision!=INDEX_NONE && Current.Session==Baseline.Session && Current.Revision>=AppliedRevision && bItemsArrived) {
        GetWorld()->GetTimerManager().ClearTimer(ResponseDeadline);
        bAwaiting = bUncertain = false;
        bCommitReconciled = true;
        AppliedRevision = INDEX_NONE;
        SubmittedItemRevisions.Reset();
        ReadAccepted();
        BuildChoices();
        RefreshPreview();
        RequestRefreshFocus();
    } else if(IsConflict() && !bAwaiting)SetNotice(NSLOCTEXT("Appearance","Conflict","Your character or gear changed. Review current appearance before applying."));
    // Saving and replicating an accepted outfit can finish in either order.
    const auto Last = Appearance->GetLastReceipt();
    if (bCloseAfter && bCommitReconciled && Last.RequestId == Request && Last.Session == Baseline.Session
        && Last.Result == EMythicAppearanceResult::Saved && !IsDirty()) {
        ForceClose();
        return;
    }
    RefreshChoices();
}

void UMythicAppearanceWidget::SetNotice(const FText& Text) {
    ShowValue(*Notice, Creation.IsBound() && !NameProblem.IsEmpty() ? NameProblem : Text);
}
void UMythicAppearanceWidget::SetExitPrompt(bool bShow) {
    if (bShow == bConfirming) return;
    bConfirming = bShow;
    CancelTurn();
    ResetPreviewAxes();
    Options->SetIsEnabled(!bShow);
    ShowPortraitTools(!bShow);
    ExitPrompt->SetIsEnabled(bShow);
    const auto Visible = ESlateVisibility::SelfHitTestInvisible;
    const auto Hidden = ESlateVisibility::Collapsed;
    UMythicUIManagerSubsystem::Transition(Options, bShow ? Hidden : Visible);
    UMythicUIManagerSubsystem::Transition(ExitPrompt, bShow ? Visible : Hidden);
    UMythicInterfaceAudioSubsystem::Respond(this, bShow ? EMythicInterfaceSound::Page : EMythicInterfaceSound::Back);
    if (bShow) KeepEditing->SetUserFocus(GetOwningPlayer());
    else RequestRefreshFocus();
}

void UMythicAppearanceWidget::Close() {
    if (!bConfirming && IsEditingNumber()) {
        CastChecked<UMythicSettingRowBase>(LastFocus.Get())->CancelNumberEdit();
        return;
    }
    if (bConfirming) SetExitPrompt(false);
    else if (!bAwaiting && !bUncertain && IsDirty()) SetExitPrompt(true);
    else if (Creation.IsBound()) Creation.Execute(false);
    else ForceClose();
}

void UMythicAppearanceWidget::ForceClose() {
    const bool bShown = bOnLayer;
    bOnLayer = bConfirming = false;
    if (bShown) UMythicInterfaceAudioSubsystem::Respond(this, EMythicInterfaceSound::Close);
    UMythicUIManagerSubsystem::CancelTransition(ExitPrompt);
    ExitPrompt->SetVisibility(ESlateVisibility::Collapsed);
    UMythicUIManagerSubsystem::CancelTransition(Options);
    Options->SetVisibility(ESlateVisibility::Collapsed);
    Options->SetIsEnabled(true);
    ViewControls->SetIsEnabled(true);
    if(auto* Layer=AttachedLayer.Get())Layer->RemoveWidget(*this);
    AttachedLayer.Reset();
    if(IsActivated())DeactivateWidget();else StopLocalWork();
    if(bShown && Page.IsValid() && Page->IsActivated() && ReturnFocus.IsValid())ReturnFocus->SetUserFocus(GetOwningPlayer());
}
bool UMythicAppearanceWidget::NativeOnHandleBackAction() {
    Close();
    return true;
}

FReply UMythicAppearanceWidget::NativeOnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) {
    if (Creation.IsBound() && !bConfirming
        && FSlateApplication::Get().GetNavigationActionFromKey(Event) == EUINavigationAction::Back) {
        if (!Event.IsRepeat()) Close();
        return FReply::Handled();
    }
    return Super::NativeOnPreviewKeyDown(Geometry, Event);
}

UWidget* UMythicAppearanceWidget::NativeGetDesiredFocusTarget() const {
    if (bConfirming) return KeepEditing;
    if (ReloadButton && ReloadButton->IsVisible()) return ReloadButton;
    if (RetryButton && RetryButton->IsVisible()) return RetryButton;
    if (auto* Focus = LastFocus.Get(); Focus && Focus->GetIsEnabled() && Focus->IsVisible()) return Focus;
    if (Creation.IsBound()) return NewName->Editor.Get();
    if (IsShaping()) return RegionChoice;
    const int32 Selected = bGearTab ? GearRow : PersonalRow;
    if (Rows.IsValidIndex(Selected)) {
        if (auto* Choice = Rows[Selected].Widget.Get(); Choice && Choice->IsVisible()) return Choice;
    }
    if (!Rows.IsEmpty()) return Rows[0].Widget.Get();
    return bGearTab ? GearTab.Get() : BodyTab.Get();
}

void UMythicAppearanceWidget::ReleasePortrait() {
    if (LoadingBody) {
        LoadingBody->CancelHandle();
        LoadingBody.Reset();
    }
    if (!Preview) return;
    for (UWidget* Part : {static_cast<UWidget*>(PreviewImage.Get()), PreviewBusy.Get(), static_cast<UWidget*>(PreviewStatus.Get())}) {
        UMythicUIManagerSubsystem::CancelTransition(Part);
        Part->SetVisibility(ESlateVisibility::Collapsed);
    }
    PortraitState = EPortrait::Closed;
    LastCloseWeight = -1.f;
    LastFootprints = FLinearColor::Transparent;
    if (auto* Ink = PreviewImage->GetDynamicMaterial()) Ink->SetTextureParameterValue(PortraitParameter, nullptr);
    Preview->Stop();
    Preview = nullptr;
}

void UMythicAppearanceWidget::StopLocalWork() {
    StopPreviewInput();
    if (GetWorld()) GetWorld()->GetTimerManager().ClearTimer(ResponseDeadline);
    CancelTurn();
    ReleasePortrait();
    if (Appearance.IsValid()) {
        Appearance->OnAppearanceChanged.RemoveDynamic(this, &ThisClass::StateChanged);
        Appearance->OnAppearanceResult.RemoveDynamic(this, &ThisClass::Result);
    }
    Appearance.Reset();
    Rows.Reset();
    DraftItems.Reset();
    Equipment.Reset();
}

void UMythicAppearanceWidget::NativeOnDeactivated() {
    for (auto& Binding : TabBindings) Binding.Unregister();
    TabBindings.Reset();
    if (Creation.IsBound()) {
        Creation.Unbind();
        UMythicUIManagerSubsystem::CancelTransition(ExitPrompt);
        ExitPrompt->SetVisibility(ESlateVisibility::Collapsed);
        bConfirming = false;
    }
    if (bOnLayer) {
        StopPreviewInput();
        CancelTurn();
        ReleasePortrait();
    } else {
        StopLocalWork();
    }
    Super::NativeOnDeactivated();
}
void UMythicAppearanceWidget::NativeDestruct(){StopLocalWork();Super::NativeDestruct();}
void UMythicAppearanceWidget::UpdatePortrait(EPortrait State) {
    if (State == PortraitState) return;
    PortraitState = State;
    const bool bFailed = State == EPortrait::Failed;
    const bool bLoading = State == EPortrait::Loading;
    // Keep the previous capture in view until all the replacement parts have arrived.
    if (!bLoading) RevealPart(PreviewImage, !bFailed);
    UMythicUIManagerSubsystem::Transition(PreviewBusy,
        bLoading ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed, {}, 1.f, FMythicUIStyle::Get().RevealSeconds);
    ShowValue(*PreviewStatus, bFailed
        ? NSLOCTEXT("Appearance", "PreviewFailed", "Could not show this look. Retry or choose another.")
        : FText::GetEmpty());
}

void UMythicAppearanceWidget::NativeTick(const FGeometry& Geometry,float Delta){
    Super::NativeTick(Geometry,Delta);
    if(!FSlateApplication::IsInitialized() || !FSlateApplication::Get().IsActive())OrbitAxis=ZoomAxis=LeftZoom=RightZoom=0;
    if(IsActivated() && Preview){
        if (!FMath::IsNearlyZero(OrbitAxis)) Preview->Orbit(OrbitAxis * Lens.TurnSpeed * Delta);
        if (!FMath::IsNearlyZero(ZoomAxis)) Preview->Zoom(ZoomAxis * Lens.ZoomSteps * Delta / Lens.ZoomSeconds);
        const auto* Preferences = UMythicUserSettings::Get();
        const bool bDirect = TurningPointer.IsSet() || (Preferences && Preferences->GetReducedInterfaceMotion());
        Preview->Tick(Delta, bDirect ? 0.f : FMythicUIStyle::Get().RevealSeconds);
        const bool bFailed = !LoadingBody && (!bPreviewResolved || Preview->HasFailed());
        const bool bReady = bPreviewResolved && Preview->IsReady();
        ZoomOut->AllowStep(bReady && Preview->CanZoom(-1.f));
        ZoomIn->AllowStep(bReady && Preview->CanZoom(1.f));
        if (bReady && (!FMath::IsNearlyEqual(LastCloseWeight, Preview->GetCloseWeight())
            || !LastFootprints.Equals(Preview->GetFootprints()))) {
            LastCloseWeight = Preview->GetCloseWeight();
            LastFootprints = Preview->GetFootprints();
            if (auto* Ink = PreviewImage->GetDynamicMaterial()) {
                Ink->SetScalarParameterValue(CloseParameter, LastCloseWeight);
                Ink->SetVectorParameterValue(FootprintParameter, LastFootprints);
            }
        }
        const auto State = bFailed ? EPortrait::Failed : bReady ? EPortrait::Ready : EPortrait::Loading;
        if (State == PortraitState) return;
        UpdatePortrait(State);
        RefreshChoices();
    }
}
FReply UMythicAppearanceWidget::NativeOnAnalogValueChanged(const FGeometry& Geometry, const FAnalogInputEvent& Event) {
    if (bConfirming) return FReply::Handled();
    const float Value = FMath::Abs(Event.GetAnalogValue()) > Lens.DeadZone ? Event.GetAnalogValue() : 0.f;
    const auto Key = Event.GetKey();
    if (Key == EKeys::Gamepad_RightX) OrbitAxis = Value;
    else if (Key == EKeys::Gamepad_LeftTriggerAxis) LeftZoom = Value;
    else if (Key == EKeys::Gamepad_RightTriggerAxis) RightZoom = Value;
    else return Super::NativeOnAnalogValueChanged(Geometry, Event);
    ZoomAxis = RightZoom - LeftZoom;
    return FReply::Handled();
}

bool UMythicAppearanceWidget::OverModel(const FPointerEvent& Event) const {
    return IsActivated() && !bConfirming && Preview && PreviewImage->IsVisible()
        && PreviewImage->GetCachedGeometry().IsUnderLocation(Event.GetScreenSpacePosition());
}

FReply UMythicAppearanceWidget::BeginTurn(const FPointerEvent& Event) {
    ResetPreviewAxes();
    TurningPointer = Event.GetPointerIndex();
    return FReply::Handled().CaptureMouse(TakeWidget());
}

FReply UMythicAppearanceWidget::Turn(const FPointerEvent& Event) {
    if (!Preview || bConfirming) return EndTurn();
    const FGeometry& Image = PreviewImage->GetCachedGeometry();
    const auto Width = Image.GetLocalSize().X;
    if (Width > 0.f) {
        const auto Travel = Image.AbsoluteToLocal(Event.GetScreenSpacePosition()).X
            - Image.AbsoluteToLocal(Event.GetLastScreenSpacePosition()).X;
        Preview->Orbit(static_cast<float>(Lens.DragAngle * Travel / Width));
    }
    return FReply::Handled();
}

FReply UMythicAppearanceWidget::EndTurn() {
    TurningPointer.Reset();
    return FReply::Handled().ReleaseMouseCapture();
}

void UMythicAppearanceWidget::CancelTurn() {
    if (!TurningPointer) return;
    const uint32 Pointer = TurningPointer.GetValue();
    TurningPointer.Reset();
    if (auto* Local = GetOwningLocalPlayer()) {
        const auto User = Local->GetSlateUser();
        if (User && User->DoesWidgetHaveCapture(GetCachedWidget(), Pointer)) User->ReleaseCapture(Pointer);
    }
}

FReply UMythicAppearanceWidget::NativeOnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) {
    if (!TurningPointer && Event.GetEffectingButton() == EKeys::LeftMouseButton && OverModel(Event)) return BeginTurn(Event);
    return Super::NativeOnMouseButtonDown(Geometry, Event);
}

FReply UMythicAppearanceWidget::NativeOnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event) {
    if (TurningPointer.IsSet() && TurningPointer.GetValue() == Event.GetPointerIndex() && Event.GetEffectingButton() == EKeys::LeftMouseButton) return EndTurn();
    return Super::NativeOnMouseButtonUp(Geometry, Event);
}

FReply UMythicAppearanceWidget::NativeOnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event) {
    if (TurningPointer.IsSet() && TurningPointer.GetValue() == Event.GetPointerIndex()) return Turn(Event);
    return Super::NativeOnMouseMove(Geometry, Event);
}

FReply UMythicAppearanceWidget::NativeOnMouseWheel(const FGeometry& Geometry, const FPointerEvent& Event) {
    if (!OverModel(Event)) return Super::NativeOnMouseWheel(Geometry, Event);
    Preview->Zoom(Event.GetWheelDelta());
    return FReply::Handled();
}

FReply UMythicAppearanceWidget::NativeOnTouchStarted(const FGeometry& Geometry, const FPointerEvent& Event) {
    if (!TurningPointer && OverModel(Event)) return BeginTurn(Event);
    return Super::NativeOnTouchStarted(Geometry, Event);
}

FReply UMythicAppearanceWidget::NativeOnTouchMoved(const FGeometry& Geometry, const FPointerEvent& Event) {
    if (TurningPointer.IsSet() && TurningPointer.GetValue() == Event.GetPointerIndex()) return Turn(Event);
    return Super::NativeOnTouchMoved(Geometry, Event);
}

FReply UMythicAppearanceWidget::NativeOnTouchEnded(const FGeometry& Geometry, const FPointerEvent& Event) {
    if (TurningPointer.IsSet() && TurningPointer.GetValue() == Event.GetPointerIndex()) return EndTurn();
    return Super::NativeOnTouchEnded(Geometry, Event);
}

void UMythicAppearanceWidget::NativeOnMouseCaptureLost(const FCaptureLostEvent& Event) {
    TurningPointer.Reset();
    Super::NativeOnMouseCaptureLost(Event);
}

void UMythicAppearanceWidget::ResetPreviewAxes(){
    if(OrbitAxis!=0)AxesAwaitingNeutral.Add(EKeys::Gamepad_RightX);
    if(LeftZoom!=0)AxesAwaitingNeutral.Add(EKeys::Gamepad_LeftTriggerAxis);
    if(RightZoom!=0)AxesAwaitingNeutral.Add(EKeys::Gamepad_RightTriggerAxis);
    OrbitAxis=ZoomAxis=LeftZoom=RightZoom=0;
}
void UMythicAppearanceWidget::StopPreviewInput(){
    ResetPreviewAxes();auto Old=MoveTemp(PreviewInput);if(Old)Old->Stop();
    if(auto* Input=UCommonInputSubsystem::Get(GetOwningLocalPlayer()))Input->OnInputMethodChangedNative.Remove(DeviceHandle);
    DeviceHandle.Reset();
    if(FSlateApplication::IsInitialized())FSlateApplication::Get().OnApplicationActivationStateChanged().Remove(InputActivationHandle);
    InputActivationHandle.Reset();
    IPlatformInputDeviceMapper::Get().GetOnInputDeviceConnectionChange().Remove(DeviceConnectionHandle);DeviceConnectionHandle.Reset();
}
void UMythicAppearanceWidget::NativeOnAddedToFocusPath(const FFocusEvent& Event){
    Super::NativeOnAddedToFocusPath(Event);
    if(!PreviewInput){
        const TWeakObjectPtr<UMythicAppearanceWidget> Weak(this);
        FMythicModalInputProcessor::FRoutes Routes;
        Routes.Analog=[Weak](const FAnalogInputEvent& Axis){
            auto* Self=Weak.Get();if(!Self)return false;
            const auto Key=Axis.GetKey();
            if(Key!=EKeys::Gamepad_RightX && Key!=EKeys::Gamepad_RightY && Key!=EKeys::Gamepad_LeftTriggerAxis && Key!=EKeys::Gamepad_RightTriggerAxis)return false;
            if(Self->AxesAwaitingNeutral.Contains(Key)){if(FMath::Abs(Axis.GetAnalogValue())<=Self->Lens.DeadZone)Self->AxesAwaitingNeutral.Remove(Key);return true;}
            if(Self->bConfirming){Self->ResetPreviewAxes();return true;}
            if(Key!=EKeys::Gamepad_RightY)Self->NativeOnAnalogValueChanged(Self->GetCachedGeometry(),Axis);
            return true;
        };
        Routes.FocusLost=[Weak](){if(auto* Self=Weak.Get())Self->ResetPreviewAxes();};
        PreviewInput=MakeShared<FMythicModalInputProcessor>(this,MoveTemp(Routes));
    }
    PreviewInput->Start();
}
