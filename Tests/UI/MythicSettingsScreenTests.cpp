#include "Misc/AutomationTest.h"

#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Image.h"
#include "UI/Widgets/MythicMenuFrame.h"
#include "UI/Widgets/MythicSignalSample.h"
#include "UI/Menu/MythicEscapeMenuWidget.h"
#include "UI/Menu/MythicMenuShell.h"
#include "CommonActionWidget.h"
#include "InputMappingContext.h"
#include "InputAction.h"
#include "CommonButtonBase.h"
#include "Components/Button.h"
#include "Components/ButtonSlot.h"
#include "CommonTextBlock.h"
#include "Materials/MaterialInterface.h"
#include "UI/MythicUIStyle.h"
#include "UI/MythicUIKit.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Components/UniformGridPanel.h"
#include "Engine/Engine.h"
#include "Engine/LocalPlayer.h"
#include "UI/Settings/MythicSettingAccess.h"
#include "UI/Controls/MythicControlsPage.h"
#include "UI/Widgets/MythicListEntry.h"
#include "Components/ScrollBox.h"
#include "Components/ScrollBoxSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Spacer.h"
#include "Components/StackBox.h"
#include "Components/ScaleBox.h"
#include "UI/FrontEnd/MythicTitleScreen.h"
#include "Components/WrapBox.h"
#include "Components/OverlaySlot.h"
#include "Components/SizeBox.h"
#include "Components/EditableTextBox.h"
#include "UI/Controls/MythicControlGlyph.h"
#include "UI/Widgets/MythicButtonFeedback.h"
#include "UI/Settings/MythicSettingRowBase.h"
#include "UI/Settings/MythicSettingsScreenBase.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UI/MythicHUDLayout.h"
#include "UI/HUD/MythicHudFeedWidget.h"
#include "UI/Widgets/MythicCombatUtilityOverlay.h"
#include "UI/Dialogue/MythicSubtitleWidget.h"
#include "UI/Widgets/MythicBoundActionButton.h"
#include "UObject/UnrealType.h"
#if WITH_EDITOR
#include "Engine/TextureRenderTarget2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MaterialShared.h"
#include "Misc/App.h"
#include "Misc/ScopeExit.h"
#include "RHIGlobals.h"
#include "Slate/WidgetRenderer.h"
#include "TextureResource.h"
#endif

namespace {
const TCHAR *ShellPath = TEXT("/Game/Mythic/UI/Menu/WBP_MenuShell.WBP_MenuShell_C");
const TCHAR *EscapePath = TEXT("/Game/Mythic/UI/Widgets/EscapeMenu/WBP_EscapeMenu.WBP_EscapeMenu_C");

template <typename T>
const T *LoadDefaults(const TCHAR *Path) {
    const UClass *Loaded = LoadClass<UObject>(nullptr, Path);
    return Loaded ? Cast<T>(Loaded->GetDefaultObject()) : nullptr;
}

/** The settings screen, resolved the way the game resolves it: through the escape menu. */
const UMythicSettingsScreenBase *ResolveSettingsScreen() {
    const UMythicEscapeMenuWidget *Escape = LoadDefaults<UMythicEscapeMenuWidget>(EscapePath);
    const TSubclassOf<UCommonActivatableWidget> Screen = Escape ? Escape->GetSettingsScreenClass() : nullptr;
    return Screen && Screen->IsChildOf(UMythicSettingsScreenBase::StaticClass())
               ? Cast<UMythicSettingsScreenBase>(Screen->GetDefaultObject())
               : nullptr;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSettingsReachableTest,
    "Mythic.UI.SettingsReachable",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSettingsReachableTest::RunTest(const FString &Parameters) {
    // THE REGRESSION THIS EXISTS FOR: the settings screen was built, compiled, saved and verified by
    // readback - and nothing referenced it, so none of the work was reachable from the game. Asserting
    // the asset is correct cannot catch that.
    //
    // The route has since changed, and the test with it. Settings must NOT be a page of the player menu:
    // that menu is character, inventory and map, and it does not exist while the player is dead. Settings
    // has to work from the death screen, so it lives on the escape menu and nowhere else.
    const UMythicEscapeMenuWidget *Escape = LoadDefaults<UMythicEscapeMenuWidget>(EscapePath);
    if (!TestNotNull(TEXT("the escape menu Blueprint loads"), Escape)) {
        return false;
    }
    const auto *Tree = CastChecked<UWidgetBlueprintGeneratedClass>(Escape->GetClass())->GetWidgetTreeArchetype();
    const auto *Blur = Tree ? Tree->FindWidget(TEXT("PlayerBackdrop")) : nullptr;
    TestTrue(TEXT("Opening a page takes the pause blur with the commands"),
        Blur && Blur->GetParent() && Blur->GetParent() == Tree->FindWidget(TEXT("PausePlate")));
    const TSubclassOf<UCommonActivatableWidget> EscapePage = Escape->GetSettingsScreenClass();
    TestNotNull(TEXT("Escape offers a settings screen"), EscapePage.Get());
    TestTrue(TEXT("and it really is a settings screen"),
             EscapePage && EscapePage->IsChildOf(UMythicSettingsScreenBase::StaticClass()));

    if (const UMythicMenuShell *Shell = LoadDefaults<UMythicMenuShell>(ShellPath)) {
        TestNull(TEXT("the player menu does NOT carry a Settings tab"),
                 Shell->GetRegisteredPageClass(TEXT("Settings")).Get());
    }

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicControlsPresentationTest, "Mythic.Arch.UI.BindingPage",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMythicControlsPresentationTest::RunTest(const FString &Parameters) {
    const auto *Screen = ResolveSettingsScreen();
    if (!TestNotNull(TEXT("Settings opens from Pause"), Screen)) return false;
    auto *PageType = Cast<UWidgetBlueprintGeneratedClass>(Screen->GetClass());
    auto *ScreenTree = PageType ? PageType->GetWidgetTreeArchetype() : nullptr;
    const auto *Page = ScreenTree ? Cast<UMythicControlsPage>(ScreenTree->FindWidget(TEXT("ControlsPage"))) : nullptr;
    if (!TestNotNull(TEXT("A designer owns the Controls page"), Page)) return false;
    const auto *Bindings = Cast<UWidgetBlueprintGeneratedClass>(Page->GetClass());
    const auto *Tree = Bindings ? Bindings->GetWidgetTreeArchetype() : nullptr;
    if (!TestNotNull(TEXT("Bindings open a widget layout"), Tree)) return false;
    TestNotNull(TEXT("The current key uses a live glyph"), Cast<UMythicControlGlyph>(Tree->FindWidget(TEXT("CurrentKey"))));
    TestNotNull(TEXT("The proposed key uses the same glyph"), Cast<UMythicControlGlyph>(Tree->FindWidget(TEXT("ProposedKey"))));
    const auto *List = Cast<UScrollBox>(Tree->FindWidget(TEXT("ReadingScroll")));
    const auto *Question = Cast<UScrollBox>(Tree->FindWidget(TEXT("ReviewScroll")));
    const auto *Options = ScreenTree->FindWidget(TEXT("ListScroll"));
    TestTrue(TEXT("Review sits outside the scrolling settings"), Options && Page->GetParent() == Options->GetParent());
    TestTrue(TEXT("The question names the input device in pictures"), Tree->FindWidget(TEXT("PadDevice"))
        && Tree->FindWidget(TEXT("KeysDevice")));
    const auto *Retry = Tree->FindWidget(TEXT("Retry"));
    if (!TestTrue(TEXT("Retry stays outside the long list"), List && Retry && List->GetParent()
        && List->GetParent() == Retry->GetParent())) return false;
    TestTrue(TEXT("The question replaces the long list"), Question && List->GetParent()->GetParent() == Question->GetParent());
    const UScrollBox *Lists[] = {List, Cast<UScrollBox>(Options), Cast<UScrollBox>(ScreenTree->FindWidget(TEXT("LensOptions")))};
    for (const UScrollBox *Scroll : Lists) {
        if (!TestNotNull(TEXT("A scrolling settings column"), Scroll)) return false;
        TestTrue(TEXT("Navigation leaves room for the focus mark"), Scroll->GetNavigationScrollPadding() > 0.f);
        const auto &Style = Scroll->GetWidgetStyle();
        TestTrue(TEXT("Rows fade without darkening the world"), Style.TopShadowBrush.DrawAs == ESlateBrushDrawType::NoDrawType
            && Style.BottomShadowBrush.DrawAs == ESlateBrushDrawType::NoDrawType);
        const auto &Bar = Scroll->GetWidgetBarStyle();
        TestTrue(TEXT("The scroll thumb has a wide hit area and no track"), Scroll->GetScrollbarThickness().X >= 12.f
            && Bar.VerticalBackgroundImage.DrawAs == ESlateBrushDrawType::NoDrawType);
        const auto *Rows = Scroll->GetChildAt(0);
        const auto *Content = Rows ? Cast<UScrollBoxSlot>(Rows->Slot) : nullptr;
        if (!TestNotNull(TEXT("The scrolling rows reserve a gutter"), Content)) return false;
        const float Width = FMath::Max(float(Bar.VerticalTopSlotImage.GetImageSize().X), float(Scroll->GetScrollbarThickness().X));
        const FMargin Margin = Scroll->GetScrollbarPadding();
        TestTrue(TEXT("Showing the thumb never shifts the controls or covers a button"),
            FMath::IsNearlyZero(Width + Margin.Left + Margin.Right) && Content->GetPadding().Right >= Width);
        const auto *Rest = Bar.NormalThumbImage.GetResourceObject();
        const auto *Hover = Bar.HoveredThumbImage.GetResourceObject();
        const auto *Drag = Bar.DraggedThumbImage.GetResourceObject();
        TestTrue(TEXT("Scrolling uses distinct resting, hover and drag paint"),
            Rest && Hover && Drag && Rest != Hover && Hover != Drag && Drag != Rest);
    }
    auto *Type = Cast<UWidgetBlueprintGeneratedClass>(Page->RowClass.Get());
    const auto *RowTree = Type ? Type->GetWidgetTreeArchetype() : nullptr;
    if (!TestNotNull(TEXT("The two devices share a row"), RowTree)) return false;
    TestNotNull(TEXT("A key fades with its action"), Cast<UMythicScrollRow>(RowTree->RootWidget));
    for (const auto *Name : {TEXT("Reset"), TEXT("Confirm"), TEXT("Cancel"), TEXT("Retry")}) {
        const auto *Command = Cast<UMythicJourneyButton>(Tree->FindWidget(Name));
        TestTrue(Name, Command && Command->Print && Command->GetIsFocusable());
    }
    for (const auto *Name : {TEXT("Confirm"), TEXT("Cancel")}) {
        const auto *Button = Cast<UMythicJourneyButton>(Tree->FindWidget(Name));
        const auto *CommandType = Button ? Cast<UWidgetBlueprintGeneratedClass>(Button->GetClass()) : nullptr;
        const auto *CommandTree = CommandType ? CommandType->GetWidgetTreeArchetype() : nullptr;
        TestTrue(TEXT("Review shows the device controls"), CommandTree &&
                 Cast<UCommonActionWidget>(CommandTree->FindWidget(TEXT("Shortcut"))));
    }
    const auto *Legend = Tree->FindWidget(TEXT("DeviceLegend"));
    if (!TestTrue(TEXT("The device key stays above the list"), Legend && Legend->GetParent() &&
        Legend->GetParent()->GetParent() == List->GetParent())) return false;
    for (const auto *Mark : {TEXT("KeyboardPrint"), TEXT("GamepadPrint")}) {
        const auto *Symbol = Tree->FindWidget(Mark);
        TestTrue(Mark, Symbol && Symbol->GetParent() == Legend && !RowTree->FindWidget(Mark));
    }
    const auto *Reset = Tree->FindWidget(TEXT("Reset"));
    TestTrue(TEXT("Reset fades at the last line"), Reset && Cast<UMythicScrollRow>(Reset->GetParent()));
    using EControl = EMythicSettingControl;
    for (const auto &Class : {Screen->GetGroupHeadingClass(), Screen->GetRowClassFor(EControl::Toggle),
                              Screen->GetRowClassFor(EControl::Select), Screen->GetRowClassFor(EControl::Slider)}) {
        const auto *Row = Cast<UWidgetBlueprintGeneratedClass>(Class.Get());
        const auto *Column = Row ? Row->GetWidgetTreeArchetype() : nullptr;
        if (!TestTrue(GetNameSafe(Class.Get()), Column && Cast<UMythicScrollRow>(Column->RootWidget))) return false;
        for (FName Field : {FName(TEXT("Text_Label")), FName(TEXT("Text_Value"))}) {
            const auto *Text = Cast<UCommonTextBlock>(Column->FindWidget(Field));
            if (!Text) continue;
            const auto *Policy = CastFieldChecked<FEnumProperty>(Text->GetClass()->FindPropertyByName(TEXT("WrappingPolicy")));
            const bool bMeasured = Text->GetParent() && Text->GetParent()->IsA<UMythicRowWindow>();
            TestTrue(Field.ToString(), *Policy->ContainerPtrToValuePtr<ETextWrappingPolicy>(Text) ==
                ETextWrappingPolicy::AllowPerCharacterWrapping && (bMeasured || Text->GetAutoWrapText() || Text->GetWrapTextAt() > 0.f));
        }
    }
    for (FName Field : {FName(TEXT("Keyboard")), FName(TEXT("Gamepad"))}) {
        const auto *Cell = Cast<UMythicBindingKey>(RowTree->FindWidget(Field));
        const auto *KeyClass = Cell ? Cast<UWidgetBlueprintGeneratedClass>(Cell->GetClass()) : nullptr;
        const auto *Key = KeyClass ? KeyClass->GetWidgetTreeArchetype() : nullptr;
        TestTrue(Field.ToString(), Key && Cast<UMythicControlGlyph>(Key->FindWidget(TEXT("KeyMark")))
            && Cast<UImage>(Key->FindWidget(TEXT("FixedMark"))) && Cast<UMythicButtonFeedback>(Key->FindWidget(TEXT("ChoiceLight"))));
    }

    const auto *Sliders = Cast<UWidgetBlueprintGeneratedClass>(Screen->GetRowClassFor(EMythicSettingControl::Slider).Get());
    const auto *Slider = Sliders ? Sliders->GetWidgetTreeArchetype() : nullptr;
    const auto *Editor = Slider ? Cast<UEditableTextBox>(Slider->FindWidget(TEXT("Edit_Value"))) : nullptr;
    TestTrue(TEXT("Numeric selection uses the painted ink"), Editor &&
        Editor->GetWidgetStyle().TextStyle.SelectedBackgroundColor.IsColorSpecified());

    const auto *Unbound = Screen->GetRowClassFor(EMythicSettingControl::Toggle).GetDefaultObject();
    if (!TestNotNull(TEXT("A designer can inspect a toggle before binding it"), Unbound)) return false;
    TestTrue(TEXT("An unbound row has no edits or formatting"), !Unbound->IsAvailable() && !Unbound->IsChangedFromDefault()
        && Unbound->GetValueText().IsEmpty() && Unbound->GetOptionLabels().IsEmpty()
        && Unbound->GetOptionIndex() == INDEX_NONE && Unbound->GetNormalisedValue() == 0.f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSettingMarksTest,
    "Mythic.Arch.UI.Settings.FieldMarks",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMythicSettingMarksTest::RunTest(const FString &Parameters) {
    const auto *Screen = ResolveSettingsScreen();
    if (!TestNotNull(TEXT("Settings has a screen"), Screen)) return false;
    const auto *Class = Cast<UWidgetBlueprintGeneratedClass>(Screen->GetClass());
    const auto *Tree = Class ? Class->GetWidgetTreeArchetype() : nullptr;
    if (!TestNotNull(TEXT("Settings has a designer tree"), Tree)) return false;
    const auto Asset = [Class, Screen](FName Name) -> UObject * {
        const auto *Field = FindFProperty<FObjectPropertyBase>(Class, Name);
        return Field ? Field->GetObjectPropertyValue_InContainer(Screen) : nullptr;
    };
    const auto *Context = Cast<UInputMappingContext>(Asset(TEXT("InputMapping")));
    if (!TestNotNull(TEXT("The screen supplies the input context"), Context)) return false;
    const auto CheckBinding = [this, Context, &Asset](FName Name, const FKey &Keyboard, const FKey &Controller) {
        const auto *Action = Cast<UInputAction>(Asset(Name));
        if (!TestNotNull(Name.ToString(), Action)) return;
        TArray<FKey> Keys;
        for (const auto &Mapping : Context->GetMappings()) {
            if (Mapping.Action == Action) Keys.Add(Mapping.Key);
        }
        TestTrue(Name.ToString(), Keys.Num() == 2 && Keys.Contains(Keyboard) && Keys.Contains(Controller));
    };
    CheckBinding(TEXT("PreviousCategoryAction"), EKeys::Q, EKeys::Gamepad_LeftShoulder);
    CheckBinding(TEXT("NextCategoryAction"), EKeys::E, EKeys::Gamepad_RightShoulder);
    CheckBinding(TEXT("SectionAction"), EKeys::Tab, EKeys::Gamepad_Special_Left);

    const auto *Tabs = Cast<UWrapBox>(Tree->FindWidget(TEXT("Tabs")));
    const auto *Sections = Tree->FindWidget(TEXT("Rail"));
    const auto Column = [Tree](FName Name) {
        const auto *Part = Tree->FindWidget(Name);
        return Part ? Cast<UHorizontalBoxSlot>(Part->Slot) : nullptr;
    };
    const auto *Rail = Column(TEXT("RailBox"));
    const auto *Page = Column(TEXT("Choices"));
    const auto *Body = Column(TEXT("StandardBody"));
    const auto *Outside = Column(TEXT("OpenView"));
    if (!TestTrue(TEXT("The page and its fields have adjustable margins"), Rail && Page && Body && Outside)) return false;
    for (const auto *Panel : {Rail, Page, Body, Outside}) {
        TestTrue(TEXT("Settings share available width"), Panel->GetSize().SizeRule == ESlateSizeRule::Fill);
    }
    const auto Margins = FMythicSettingsMargins::Read(*Rail, *Page, *Body, *Outside);
    TestTrue(TEXT("The index and open view both leave room for the settings"),
             Margins.Index > 0.f && Margins.View > 0.f && Margins.Index + Margins.View < 1.f);
    const auto *WidthBox = Cast<USizeBox>(Tree->FindWidget(TEXT("PageWidth")));
    TestTrue(TEXT("The designer sets the preferred reading width"), WidthBox && WidthBox->GetWidthOverride() > 0.f);
    const float Reading = 1.f - Margins.Index - Margins.View;
    const float Narrow = (1.f - Margins.Index) / Reading;
    for (const float Ratio : {1.f, (1.f + Narrow) * .5f, Narrow, Narrow * 2.f}) {
        const auto Indexed = Margins.Fit(true, Ratio);
        const auto Single = Margins.Fit(false, Ratio);
        TestTrue(TEXT("A page without sections centres the same width of controls"),
                 Single.Index == Single.View && FMath::IsNearlyEqual(Single.Index + Single.View, Indexed.Index + Indexed.View));
        TestTrue(TEXT("Full and compact tabs give the fields room before they take space from the section list"),
                 Indexed.Index == Margins.Index && FMath::IsNearlyEqual(1.f - Indexed.Index - Indexed.View,
                 FMath::Min(Reading * Ratio, 1.f - Margins.Index)));
    }
    TestTrue(TEXT("Categories can wrap and the section rail can scroll independently"),
        Tabs && Sections && Tabs->GetParent() == Tree->FindWidget(TEXT("TabCues"))
        && Sections->GetParent() == Tree->FindWidget(TEXT("SectionScroll")));

    const FClassProperty *Field = FindFProperty<FClassProperty>(Class, TEXT("SectionButtonClass"));
    const auto *Section = Field ? Cast<UWidgetBlueprintGeneratedClass>(Field->GetObjectPropertyValue_InContainer(Screen)) : nullptr;
    const auto *SectionTree = Section ? Section->GetWidgetTreeArchetype() : nullptr;
    TestTrue(TEXT("A section has a device shortcut next to its own selection"),
        SectionTree && Cast<UCommonActionWidget>(SectionTree->FindWidget(TEXT("Shortcut")))
        && SectionTree->FindWidget(TEXT("ChoiceLight")) && SectionTree->FindWidget(TEXT("FocusMark")));

    const auto Material = [](const UImage *Image) {
        return Image ? Cast<UMaterialInterface>(Image->GetBrush().GetResourceObject()) : nullptr;
    };
    using EControl = EMythicSettingControl;
    for (const auto Kind : {EControl::Slider, EControl::Toggle, EControl::Select}) {
        const auto *RowClass = Cast<UWidgetBlueprintGeneratedClass>(Screen->GetRowClassFor(Kind).Get());
        const auto *Row = RowClass ? RowClass->GetWidgetTreeArchetype() : nullptr;
        if (!TestNotNull(TEXT("A field is authored in UMG"), Row)) return false;
#if WITH_EDITORONLY_DATA
        const auto *Preview = RowClass->GetDefaultObject<UUserWidget>();
        TestTrue(RowClass->GetName() + TEXT(" opens at row size in Designer"),
            Preview && Preview->DesignSizeMode == EDesignPreviewSizeMode::Custom
            && Preview->DesignTimeSize.X > Preview->DesignTimeSize.Y && Preview->DesignTimeSize.Y > 0.);
#endif
        const auto *Fields = Cast<UStackBox>(Row->FindWidget(TEXT("FieldLayout")));
        const UWidget *Label = Row->FindWidget(TEXT("Text_Label"));
        if (Kind == EControl::Select) {
            const auto *Name = Cast<UHorizontalBox>(Row->FindWidget(TEXT("FieldName")));
            const auto *Mark = Cast<UImage>(Row->FindWidget(TEXT("FieldMark")));
            TestTrue(TEXT("The group symbol stays beside its label at either width"),
                Name && Mark && Label && Name->GetChildrenCount() == 2
                && Name->GetChildAt(0) == Mark && Name->GetChildAt(1) == Label);
            Label = Name;
        }
        TestTrue(TEXT("The preview can stack the control below its label"),
            Label && Fields && Fields->GetChildrenCount() == 2 && Fields->GetChildAt(0) == Label
            && Fields->GetChildAt(1) == Row->FindWidget(TEXT("Cell")));
        const auto Image = [Row](FName Name) { return Cast<UImage>(Row->FindWidget(Name)); };
        const auto *Pointer = Image(TEXT("Img_FocusBar"));
        const auto *Pending = Image(TEXT("Img_Pending"));
        TestTrue(TEXT("Focus and unsaved work have different marks"),
            Material(Pointer) && Material(Pending) && Material(Pointer) != Material(Pending));
        if (const auto *Edit = Row->FindWidget(TEXT("Edit_Value"))) {
            TestFalse(TEXT("A numeric field keeps its type size"), Edit->GetParent()->IsA<UScaleBox>());
        }
        if (Kind == EControl::Select) {
            const auto *Value = Cast<UCommonTextBlock>(Row->FindWidget(TEXT("Text_Value")));
            const auto *Fit = Value ? Cast<UMythicRowWindow>(Value->GetParent()) : nullptr;
            const auto *Face = Image(TEXT("OptionFace"));
            const auto *Guide = Row->FindWidget(TEXT("PaletteGuide"));
            TestTrue(TEXT("Focus and the change mark belong to the control, clear of the samples"),
                Pointer && Pending && Guide && Pointer->GetParent() == Fields->GetParent()
                && Pending->GetParent() == Fields->GetParent() && Guide->GetParent() != Fields->GetParent());
            TestTrue(TEXT("Choices wrap in their measured width without shrinking the type"), Fit && !Value->GetAutoWrapText());
            TestNotNull(TEXT("An unavailable choice has its own mark"), Material(Image(TEXT("ReadOnlyMark"))));
            TestTrue(TEXT("The painted current choice is a direct target"), Fit && Material(Face) && Fit->GetParent()
                && Fit->GetParent() == Face->GetParent() && Cast<UButton>(Fit->GetParent()->GetParent()));
            TestTrue(TEXT("Each direction has independent feedback"),
                Material(Image(TEXT("Img_Left"))) && Material(Image(TEXT("Img_Right"))));
            continue;
        }
        const auto *Track = Image(TEXT("Img_Track"));
        if (!TestNotNull(TEXT("The field has a live material"), Material(Track))) return false;
        if (Kind == EControl::Toggle) {
            const auto *Space = Cast<UOverlaySlot>(Track->Slot);
            TestTrue(TEXT("The switch keeps its own proportions inside a larger target"),
                Space && Space->GetHorizontalAlignment() == HAlign_Center && Space->GetVerticalAlignment() == VAlign_Center
                && Track->GetBrush().GetImageSize().X > Track->GetBrush().GetImageSize().Y);
        }
        if (Kind == EControl::Slider) {
            const auto *Grip = Image(TEXT("Img_Knob"));
            const auto *Place = Cast<UOverlaySlot>(Track->Slot);
            if (!TestNotNull(TEXT("The fill is under the grip"), Place) ||
                !TestNotNull(TEXT("The grip has a face"), Material(Grip))) return false;
            const FVector2D Size = Grip->GetBrush().GetImageSize();
            TestEqual(TEXT("A grip is square at rest"), Size.X, Size.Y);
            const float Radius = Size.X * .5f;
            TestTrue(TEXT("Both ends of the stroke agree with the hit test"),
                Radius > 0.f && Place->GetPadding().Left == Radius && Place->GetPadding().Right == Radius);
        }
    }
    return true;
}

#if WITH_EDITOR
namespace {
UImage *ControlPaint(const UMythicSettingsScreenBase &Screen, EMythicSettingControl Kind, FName Name) {
    const auto *Class = Cast<UWidgetBlueprintGeneratedClass>(Screen.GetRowClassFor(Kind).Get());
    const auto *Tree = Class ? Class->GetWidgetTreeArchetype() : nullptr;
    const auto *Source = Tree ? Cast<UImage>(Tree->FindWidget(Name)) : nullptr;
    if (!Source) return nullptr;
    auto *Image = NewObject<UImage>();
    Image->SetBrush(Source->GetBrush());
    auto *Ink = Image->GetDynamicMaterial();
    if (!Ink) return nullptr;
    Ink->EnsureIsComplete();
    auto *Shader = Ink->GetMaterialResource(GMaxRHIShaderPlatform);
    if (!Shader) return nullptr;
    Shader->FinishCompilation();
    Ink->SetScalarParameterValue(FMythicUIStyle::Get().ClothMotionParameter, 1.f);
    return Image;
}

// The switch track spans the full width. Only the raised stud covers more than half the height.
int32 PaintSpan(FWidgetRenderer &Renderer, UImage &Image, FIntPoint Size, bool bStud, int32 &Left) {
    auto *Target = Renderer.DrawWidget(Image.TakeWidget(), FVector2D(Size.X, Size.Y));
    auto *Resource = Target ? Target->GameThread_GetRenderTargetResource() : nullptr;
    TArray<FColor> Pixels;
    if (!Resource || !Resource->ReadPixels(Pixels) || Pixels.Num() != Size.X * Size.Y) return 0;
    Left = Size.X;
    int32 Right = 0;
    for (int32 X = 0; X < Size.X; ++X) {
        int32 Depth = 0;
        for (int32 Y = 0; Y < Size.Y; ++Y) {
            if (Pixels[Y * Size.X + X].A >= 128) ++Depth;
        }
        if (Depth > (bStud ? Size.Y / 2 : 0)) {
            Left = FMath::Min(Left, X);
            Right = X + 1;
        }
    }
    return FMath::Max(0, Right - Left);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSwitchShapeTest, "Mythic.Arch.UI.Settings.PaintedSwitch",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMythicSwitchShapeTest::RunTest(const FString &) {
    if (!FApp::CanEverRender() || GUsingNullRHI) {
        AddInfo(TEXT("A rendering editor is required to measure the switch."));
        return true;
    }

    const auto *Screen = ResolveSettingsScreen();
    if (!TestNotNull(TEXT("Settings"), Screen)) return false;
    const auto Field = [Screen](EMythicSettingControl Kind, FName Name) -> UWidget * {
        const auto *Class = Cast<UWidgetBlueprintGeneratedClass>(Screen->GetRowClassFor(Kind).Get());
        const auto *Tree = Class ? Class->GetWidgetTreeArchetype() : nullptr;
        return Tree ? Tree->FindWidget(Name) : nullptr;
    };
    using EControl = EMythicSettingControl;
    const auto *Number = Cast<USizeBox>(Field(EControl::Slider, TEXT("ValueBox")));
    const auto *Word = Cast<USizeBox>(Field(EControl::Toggle, TEXT("ValueSize")));
    if (!TestTrue(TEXT("Switch words and slider values use the same column"),
                  Word && Number && Word->IsWidthOverride() && Number->IsWidthOverride()
                  && Word->GetWidthOverride() == Number->GetWidthOverride())) return false;

    const auto *Button = Cast<UButton>(Field(EControl::Toggle, TEXT("Btn_Switch")));
    const auto *Mark = Field(EControl::Toggle, TEXT("Switch"));
    const auto *Padding = Mark ? Cast<UButtonSlot>(Mark->Slot) : nullptr;
    const auto *Box = Cast<UHorizontalBoxSlot>(Number->Slot);
    const auto *Knob = Cast<UImage>(Field(EControl::Slider, TEXT("Img_Knob")));
    if (!TestTrue(TEXT("Both stops have a visible target"), Button && Padding && Box && Knob)) return false;
    const float SliderInset = Number->GetWidthOverride() + Box->GetPadding().Left + .5f * Knob->GetBrush().GetImageSize().X;
    const float SwitchInset = Button->GetStyle().NormalPadding.Right + Padding->GetPadding().Right;
    auto *Track = ControlPaint(*Screen, EControl::Toggle, TEXT("Img_Track"));
    if (!TestNotNull(TEXT("The switch has an adjustable brush and compiled shader"), Track)) return false;
    auto *Renderer = new FWidgetRenderer();
    ON_SCOPE_EXIT { BeginCleanup(Renderer); };
    const auto &Style = FMythicUIStyle::Get();
    const auto Fill = Track->GetBrush().GetImageSize();
    const FIntPoint Size(FMath::RoundToInt(Fill.X), FMath::RoundToInt(Fill.Y));
    for (const bool bOn : {false, true}) {
        Track->GetDynamicMaterial()->SetVectorParameterValue(Style.ButtonStateParameter, FLinearColor(bOn, 0.f, 0.f, 1.f));
        int32 Left = 0;
        const int32 Span = PaintSpan(*Renderer, *Track, Size, true, Left);
        TestTrue(TEXT("The stud fits its height"), Span > Size.Y / 4 && Span <= Size.Y);
        TestTrue(bOn ? TEXT("Closed on the right") : TEXT("Open on the left"),
            bOn ? Left >= Size.X / 2 : Left + Span <= Size.X / 2);
        if (bOn) {
            const float StudInset = SwitchInset + Size.X - Left - .5f * Span;
            TestTrue(FString::Printf(TEXT("On and full volume align (%g and %g from the right)"), StudInset, SliderInset),
                     FMath::IsNearlyEqual(StudInset, SliderInset, 2.f));
        }
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicControlAspectTest, "Mythic.Arch.UI.Settings.FixedMarks",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMythicControlAspectTest::RunTest(const FString &) {
    if (!FApp::CanEverRender() || GUsingNullRHI) {
        AddInfo(TEXT("A rendering editor is required to measure the grip and steps."));
        return true;
    }
    const auto *Screen = ResolveSettingsScreen();
    if (!TestNotNull(TEXT("Settings"), Screen)) return false;
    auto *Renderer = new FWidgetRenderer();
    ON_SCOPE_EXIT { BeginCleanup(Renderer); };
    const auto &Style = FMythicUIStyle::Get();
    const auto Compare = [this, Screen, Renderer, &Style](EMythicSettingControl Kind, FName Name) {
        auto *Mark = ControlPaint(*Screen, Kind, Name);
        if (!TestNotNull(Name.ToString(), Mark)) return;
        for (const bool bPressed : {false, true}) {
            auto *Ink = Mark->GetDynamicMaterial();
            Ink->SetVectorParameterValue(Style.ButtonStateParameter, FLinearColor(0.f, bPressed, 0.f, 1.f));
            Ink->SetScalarParameterValue(Style.ClothPressParameter, bPressed);
            for (const int32 Height : {24, 48}) {
                int32 Left = 0;
                const int32 Square = PaintSpan(*Renderer, *Mark, {Height, Height}, false, Left);
                const int32 Wide = PaintSpan(*Renderer, *Mark, {2 * Height, Height}, false, Left);
                TestTrue(FString::Printf(TEXT("%s at %d px, pressed %d, width %d then %d"), *Name.ToString(),
                    Height, bPressed, Square, Wide), Square >= Height / 5 && FMath::Abs(Square - Wide) <= 2);
            }
        }
    };
    Compare(EMythicSettingControl::Slider, TEXT("Img_Knob"));
    Compare(EMythicSettingControl::Select, TEXT("Img_Left"));
    Compare(EMythicSettingControl::Select, TEXT("Img_Right"));
    return !HasAnyErrors();
}
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSettingsPresentationTest,
    "Mythic.Arch.UI.Settings.ReadOnlyAndCamera",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMythicSettingsPresentationTest::RunTest(const FString &Parameters) {
    const auto *Screen = ResolveSettingsScreen();
    if (!TestNotNull(TEXT("Pause can open settings"), Screen)) return false;
    auto *Type = Cast<UWidgetBlueprintGeneratedClass>(Screen->GetClass());
    const auto *Tree = Type ? Type->GetWidgetTreeArchetype() : nullptr;
    if (!TestNotNull(TEXT("Settings is authored in UMG"), Tree)) return false;
    const auto *Columns = Cast<UHorizontalBox>(Tree->FindWidget(TEXT("CameraColumns")));
    const auto *Spacer = Columns ? Cast<USpacer>(Columns->GetChildAt(0)) : nullptr;
    const auto *Room = Spacer ? Cast<UHorizontalBoxSlot>(Spacer->Slot) : nullptr;
    TestTrue(TEXT("Camera controls leave a growing space for the player"),
        Room && Room->GetSize().SizeRule == ESlateSizeRule::Fill && Room->GetSize().Value > 0.f
        && Columns->GetChildAt(1) == Tree->FindWidget(TEXT("LensOptions")));

    const auto *Washes = Cast<UHorizontalBox>(Tree->FindWidget(TEXT("CameraWashes")));
    const auto *Space = Washes ? Cast<USpacer>(Washes->GetChildAt(1)) : nullptr;
    const auto *Opening = Space ? Cast<UHorizontalBoxSlot>(Space->Slot) : nullptr;
    const auto *Sky = Cast<UImage>(Tree->FindWidget(TEXT("OpenSky")));
    const auto *Roof = Sky ? Cast<UMythicMenuFrame>(Sky->GetParent()) : nullptr;
    const auto *Ground = Sky ? Cast<UMaterialInterface>(Sky->GetBrush().GetResourceObject()) : nullptr;
    TestTrue(TEXT("The camera reads the opening between the two wings"),
        Opening && Opening->GetSize().SizeRule == ESlateSizeRule::Fill && Opening->GetSize().Value > 0.f
        && Washes->GetChildrenCount() == 3);
    TestTrue(TEXT("The shade extends past both sides of the reading frame on ultrawide displays"),
        Roof && Roof->bExtendBackdrop && !Roof->bAnchorLeft && Washes && Roof->GetParent() == Washes->GetParent());
    if (!TestNotNull(TEXT("The camera opening has a separate shade for tabs and commands"), Ground)) return false;
    float Shade = 0.f;
    TestTrue(TEXT("The tabs have backing in daylight"), Ground->GetScalarParameterValue(FName(TEXT("Canopy")), Shade) && Shade > 0.f);
    for (const FName Parameter : {FName(TEXT("Edge")), FName(TEXT("Body")), FName(TEXT("Veil"))}) {
        TestTrue(Parameter.ToString(), Ground->GetScalarParameterValue(Parameter, Shade) && FMath::IsNearlyZero(Shade));
    }
    for (const FString &Side : {FString(TEXT("Left")), FString(TEXT("Right"))}) {
        const auto *Frame = Cast<UMythicMenuFrame>(Tree->FindWidget(FName(TEXT("Edge") + Side)));
        const auto *Wing = Frame ? Frame->GetParent() : nullptr;
        const auto *Wash = Frame ? Frame->GetContent() : nullptr;
        const float Direction = Side == TEXT("Left") ? 1.f : -1.f;
        TestTrue(Side, Frame && Frame->bExtendBackdrop && Frame->bAnchorLeft && Wing && Wash
            && Wing->GetRenderTransform().Scale.X == Direction && Wash->GetRenderTransform().Scale.X == 1.f);
    }
    const auto *Catalog = Screen->GetCatalog();
    if (!TestNotNull(TEXT("Camera settings require a catalog"), Catalog)) return false;
    const auto *Shoulder = Catalog->Settings.FindByPredicate([](const FMythicSettingDefinition &Def) {
        return Def.SourceName == TEXT("bLeftShoulder");
    });
    TestTrue(TEXT("Left steps to the left shoulder, right to the right"),
        Shoulder && Shoulder->Options.Num() == 2 && Shoulder->Options[0].Value == 1.f && Shoulder->Options[1].Value == 0.f);
    auto *Toggle = Cast<UWidgetBlueprintGeneratedClass>(Screen->GetRowClassFor(EMythicSettingControl::Toggle).Get());
    const auto *Row = Toggle ? Toggle->GetWidgetTreeArchetype() : nullptr;
    const auto *Mark = Row ? Cast<UImage>(Row->FindWidget(TEXT("ReadOnlyMark"))) : nullptr;
    const auto *Switch = Row ? Row->FindWidget(TEXT("Btn_Switch")) : nullptr;
    TestTrue(TEXT("The lock fits in the switch's place without shifting the value"),
        Mark && Mark->GetBrush().GetResourceObject() && Switch && Switch->GetParent() == Mark->GetParent());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicHUDPresetTest, "Mythic.UI.Settings.HUDPreset",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicHUDPresetTest::RunTest(const FString &) {
    const auto *Screen = ResolveSettingsScreen();
    const auto *Catalog = Screen ? Screen->GetCatalog() : nullptr;
    const auto *Settings = UMythicUserSettings::Get();
    if (!TestNotNull(TEXT("Settings"), Settings) || !TestNotNull(TEXT("HUD choices"), Catalog)) return false;
    const auto Find = [Catalog](FName Key) {
        return Catalog->Settings.FindByPredicate([Key](const auto &Row) { return Row.SourceName == Key; });
    };
    const auto *Preset = Find(Settings->HUDPresetKey());
    if (!TestNotNull(TEXT("HUD preset"), Preset)) return false;
    auto *Draft = NewObject<UMythicSettingAccess>(NewObject<ULocalPlayer>(GEngine));
    const int32 Original = Draft->ReadOptionIndex(*Preset);
    TArray<const FMythicSettingDefinition *> Groups;
    for (FName Key : Settings->HUDKeys()) {
        const auto *Row = Find(Key);
        if (!TestNotNull(Key.ToString(), Row)) return false;
        TestTrue(Key.ToString(), Row->Source == EMythicSettingSource::Property && Row->Group.EqualTo(Preset->Group)
            && Row->Symbol.GetResourceObject() && Draft->IsSettingAvailable(*Row)
            && Row->DefaultValue == 0.f && Row->GetOptions().Num() == 3);
        Groups.Add(Row);
    }
    if (!TestEqual(TEXT("Separate groups"), Groups.Num(), 8)) return false;
    Draft->WriteOptionIndex(*Preset, int32(EMythicHUDMode::Always));
    for (const auto *Row : Groups) TestEqual(Row->Label.ToString(), Draft->ReadOptionIndex(*Row), 1);
    Draft->WriteOptionIndex(*Groups[0], int32(EMythicHUDMode::Off));
    TestEqual(TEXT("A single override reads Custom"), Draft->ReadOptionIndex(*Preset), INDEX_NONE);
    TestFalse(TEXT("Custom is spelled out"), Draft->GetDisplayText(*Preset).IsEmpty());
    TestEqual(TEXT("A sibling keeps its choice"), Draft->ReadOptionIndex(*Groups[1]), 1);
    Draft->WriteOptionIndex(*Preset, int32(EMythicHUDMode::Off));
    for (const auto *Row : Groups) TestEqual(Row->Label.ToString(), Draft->ReadOptionIndex(*Row), 2);
    TestEqual(TEXT("The reset prompt counts actual changes"), Draft->ChangedDefaults(Catalog, *Preset,
        EMythicDefaultScope::Section).Num(), Groups.Num());
    Draft->RestoreDefaults(Catalog, *Preset, EMythicDefaultScope::Section);
    TestTrue(TEXT("The full section returns to contextual"), Draft->IsAtDefault(*Preset));
    Draft->RevertStaged();
    TestEqual(TEXT("Discard returns to the saved view"), Draft->ReadOptionIndex(*Preset), Original);
    TestFalse(TEXT("No hidden preset remains in the batch"), Draft->HasStagedChanges());

    auto *Previous = NewObject<UMythicUserSettings>();
    Previous->SetAlwaysShowHUD(true);
    TestTrue(TEXT("The previous always command sets all groups"), Previous->GetAlwaysShowHUD());
    Previous->SetToDefaults();
    TestFalse(TEXT("Restoring removes the old override"), Previous->GetAlwaysShowHUD());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicEssentialHUDTest, "Mythic.UI.HUD.EssentialSignals",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicEssentialHUDTest::RunTest(const FString &) {
    using Mode = EMythicHUDMode;
    using Light = EMythicHUDSalience;
    FMythicHUDElementRule Rule;
    TestEqual(TEXT("Off survives an explicit glance"), Rule.Resolve(Light::Lit, Mode::Off, true, false).Salience(), Light::Hidden);
    TestEqual(TEXT("A recent hit survives Off"), Rule.Resolve(Light::Lit, Mode::Off, false, true).Salience(), Light::Lit);
    TestEqual(TEXT("Always raises a quiet group"), Rule.Resolve(Light::Hidden, Mode::Always, false, false).Salience(), Light::Lit);
    Rule.bShowOnRequest = false;
    TestEqual(TEXT("A glance cannot aim a skill"), Rule.Resolve(Light::Hidden, Mode::Always, true, false).Salience(), Light::Hidden);
    FMythicPartyPing Call;
    Call.Intent = EMythicPingIntent::Loot;
    TestFalse(TEXT("Optional call retires"), UMythicPartySignalWidget::ShouldShow(Call, Mode::Off));
    Call.Intent = EMythicPingIntent::Danger;
    TestTrue(TEXT("Danger remains"), UMythicPartySignalWidget::ShouldShow(Call, Mode::Off));
    Call.Intent = EMythicPingIntent::NeedHelp;
    TestTrue(TEXT("A request for help remains"), UMythicPartySignalWidget::ShouldShow(Call, Mode::Off));
    Call.bRescue = true;
    Call.bOwn = true;
    TestFalse(TEXT("Never duplicate the downed receipt"), UMythicPartySignalWidget::ShouldShow(Call, Mode::Always));

    FMythicFeedEntry Entry;
    FMythicHudNotice Pickup;
    Pickup.Count = 4;
    Entry.Update(Pickup, 10., false);
    TestTrue(TEXT("Off suppresses passive loot"), Entry.ShouldRetire(10., Mode::Off, true));
    const double Later = Entry.ExpiresAt + 1.;
    TestFalse(TEXT("Only the latest pickup stays"), Entry.ShouldRetire(Later, Mode::Always, true));
    TestTrue(TEXT("Older pickups expire"), Entry.ShouldRetire(Later, Mode::Always, false));
    Entry.Update(Pickup, Later, Entry.ExpiresAt > Later);
    TestEqual(TEXT("Keeping a receipt cannot extend its stack"), Entry.Notice.Count, 4);
    Entry.Notice.Kind = EMythicNoticeKind::Receipt;
    TestFalse(TEXT("A real transaction survives Off"), Entry.ShouldRetire(Later, Mode::Off, false));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicReadingPreviewTest, "Mythic.UI.Settings.SubtitlePreview",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicReadingPreviewTest::RunTest(const FString &) {
    const auto *Screen = ResolveSettingsScreen();
    const auto *Catalog = Screen ? Screen->GetCatalog() : nullptr;
    const auto *Settings = UMythicUserSettings::Get();
    if (!TestNotNull(TEXT("Settings"), Settings) || !TestNotNull(TEXT("Reading choices"), Catalog)) return false;
    const auto *Type = Cast<UWidgetBlueprintGeneratedClass>(Screen->GetClass());
    const auto *Tree = Type ? Type->GetWidgetTreeArchetype() : nullptr;
    TestTrue(TEXT("The preview uses the dialogue widget"), Tree && Cast<UMythicSubtitleWidget>(Tree->FindWidget(TEXT("ReadingSample"))));
    auto *Draft = NewObject<UMythicSettingAccess>(NewObject<ULocalPlayer>(GEngine));
    const auto Saved = Settings->SubtitleStyle();
    for (FName Key : {Settings->SubtitleScaleKey(), Settings->SubtitleBackingKey(), Settings->SpeakersKey(), Settings->CaptionsKey()}) {
        const auto *Option = Catalog->Settings.FindByPredicate([Key](const FMythicSettingDefinition &Row) {
            return Row.SourceName == Key && Row.Source == EMythicSettingSource::Property;
        });
        if (!TestNotNull(Key.ToString(), Option)) return false;
        TestTrue(Key.ToString(), UMythicSubtitleWidget::IsReadingOption(Key));
        if (Option->Control == EMythicSettingControl::Slider) {
            float Min, Max, Reset;
            if (!TestTrue(TEXT("The slider is bounded"), Settings->GetClampedPropertyRange(Key, Min, Max, Reset))) return false;
            TestTrue(TEXT("The slider covers the saved range"), Option->MinValue == Min && Option->MaxValue == Max && Option->DefaultValue == Reset);
            Draft->WriteValue(*Option, Max);
        } else {
            TestTrue(TEXT("Two-state switch"), Option->Control == EMythicSettingControl::Toggle);
            Draft->WriteValue(*Option, Draft->ReadCommittedValue(*Option) > .5f ? 0.f : 1.f);
        }
    }
    const auto Proposed = Settings->SubtitleStyle(Draft);
    TestTrue(TEXT("A line can grow while the menu stays put"), Proposed.Scale > 1.f && Proposed.Backing == 1.f);
    TestTrue(TEXT("Sound descriptions and speaker names can both change"),
        Proposed.bShowSpeaker != Saved.bShowSpeaker && Proposed.bSounds != Saved.bSounds);
    Draft->PreviewDrag(Settings->SubtitleBackingKey(), 0.f);
    TestEqual(TEXT("A held drag reaches clear paper"), Settings->SubtitleStyle(Draft).Backing, 0.f);
    TestEqual(TEXT("No saved line changes during a preview"), Settings->SubtitleStyle().Scale, Saved.Scale);
    Draft->RevertStaged();
    const auto Returned = Settings->SubtitleStyle(Draft);
    TestTrue(TEXT("Discard restores all four choices during a drag"), Returned.Scale == Saved.Scale && Returned.Backing == Saved.Backing
        && Returned.bShowSpeaker == Saved.bShowSpeaker && Returned.bSounds == Saved.bSounds);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicPalettePreviewTest,
    "Mythic.UI.Settings.SignalPreview",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPalettePreviewTest::RunTest(const FString &Parameters) {
    const auto *Screen = ResolveSettingsScreen();
    const auto *Catalog = Screen ? Screen->GetCatalog() : nullptr;
    const auto *Kit = UMythicUIKit::Get();
    if (!TestNotNull(TEXT("The settings catalog is available"), Catalog) || !TestNotNull(TEXT("There is a UI kit"), Kit)) return false;
    const auto *Choice = Catalog->Settings.FindByPredicate([](const FMythicSettingDefinition &Def) {
        return Def.SourceName == UMythicUserSettings::SignalPaletteKey();
    });
    if (!TestNotNull(TEXT("Signal colour is selectable"), Choice)) return false;
    const auto *Type = Cast<UWidgetBlueprintGeneratedClass>(Screen->GetRowClassFor(Choice->Control).Get());
    const auto *Tree = Type ? Type->GetWidgetTreeArchetype() : nullptr;
    TestTrue(TEXT("The same choice field can show the ten real samples"),
        Tree && Cast<UUniformGridPanel>(Tree->FindWidget(TEXT("PaletteGuide"))));
    auto *Draft = NewObject<UMythicSettingAccess>(NewObject<ULocalPlayer>(GEngine));
    const auto *Row = Type ? Type->GetDefaultObject<UMythicSettingRowBase>() : nullptr;
    const auto *Swatch = Row ? Row->SignalExampleClass.GetDefaultObject() : nullptr;
    const auto *Portrait = Swatch ? Kit->ItemPortraits.Find(Swatch->GradeExample) : nullptr;
    TestTrue(TEXT("Even an unmarked common pocket has a real item"), Portrait && Portrait->GetResourceObject());
    const int32 Saved = FMythicSignalPalette::Selected();
    const auto Options = Draft->GetAvailableOptions(*Choice);
    TestTrue(TEXT("Original plus a choice of palettes"), Kit->SignalPalettes.Num() >= 2 && Options.Num() == 1 + Kit->SignalPalettes.Num());
    TestNull(TEXT("Original respects the authored colours"), FMythicSignalPalette::Find(0));
    TestNull(TEXT("A retired option preserves the authored colours"), FMythicSignalPalette::Find(Options.Num()));
    for (int32 Index = 1; Index < Options.Num(); ++Index) {
        Draft->WriteOptionIndex(*Choice, Index);
        const auto *Scheme = FMythicSignalPalette::Find(Index);
        if (!TestNotNull(Options[Index].Label.ToString(), Scheme)) return false;
        TestEqual(TEXT("Preview reads this player's draft"), Draft->ReadValue(*Choice), float(Index));
        TestEqual(TEXT("Preview does not commit"), FMythicSignalPalette::Selected(), Saved);
        TestEqual(TEXT("All five tiers have ink"), Scheme->Ranks.Num(), 5);
        const FLinearColor Sample(1.f, 1.f, 1.f, .37f);
        TestTrue(TEXT("A missing tier falls back"), Scheme->Grade(INDEX_NONE, Sample).Equals(Sample));
        for (auto Role : {EMythicSignalRole::Harm, EMythicSignalRole::Recovery, EMythicSignalRole::Ward,
                          EMythicSignalRole::Ally, EMythicSignalRole::Danger}) {
            TestTrue(TEXT("Role can be previewed and retains fade"), Scheme->Marks.Contains(Role) && Scheme->Ink(Role, Sample).A == Sample.A);
        }
    }
    Draft->StageDefault(*Choice);
    TestEqual(TEXT("Reset stages the original colours"), Draft->ReadValue(*Choice), 0.f);
    Draft->RevertStaged();
    TestEqual(TEXT("Back restores the saved choice"), Draft->ReadValue(*Choice), float(Saved));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSettingsCatalogDrawableTest,
    "Mythic.UI.SettingsCatalogDrawable",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSettingsCatalogDrawableTest::RunTest(const FString &Parameters) {
    const UMythicSettingsScreenBase *Screen = ResolveSettingsScreen();
    if (!TestNotNull(TEXT("Escape resolves to a settings screen"), Screen)) {
        return false;
    }

    const UMythicSettingsCatalog *Catalog = Screen->GetCatalog();
    if (!TestNotNull(TEXT("the screen points at a catalog"), Catalog)) {
        return false;
    }
    TestTrue(TEXT("the catalog is not empty"), Catalog->Settings.Num() > 0);
    TestTrue(TEXT("the catalog declares tabs"), Catalog->Categories.Num() > 0);

    const auto *Title = Catalog->CreatePersonalView(GetTransientPackage());
    int32 Personal = 0;
    for (const auto &Setting : Catalog->Settings) {
        if (Setting.Source == EMythicSettingSource::SessionRule) continue;
        if (!TestTrue(TEXT("A local choice is present on the title"), Title->Settings.IsValidIndex(Personal))) return false;
        TestEqual(TEXT("Personal settings keep their order"), Title->Settings[Personal++].SourceName, Setting.SourceName);
    }
    TestEqual(TEXT("Session rules stay in the world"), Title->Settings.Num(), Personal);
    for (const auto &Category : Title->Categories) {
        TestFalse(Category.Label.ToString(), Title->GetSettingsInCategory(Category.Id).IsEmpty());
    }

    for (const auto &Category : Catalog->Categories) {
        TestNotNull(Category.Label.ToString(), Category.Print.Get());
    }

    // A control kind with no row Blueprint draws nothing: the setting exists in data, the page looks
    // fine, and the row is simply absent. That is exactly how Ambient Occlusion went missing before.
    TestNotNull(TEXT("group headings have a row Blueprint"), Screen->GetGroupHeadingClass().Get());
    for (const FMythicSettingDefinition &Def : Catalog->Settings) {
        if (!Screen->GetRowClassFor(Def.Control)) {
            AddError(FString::Printf(TEXT("setting '%s' uses a control the screen cannot draw"),
                                     *Def.Label.ToString()));
        }
    }

    // Every authored setting must land on exactly one tab, or it is unreachable however good the row is.
    int32 Reachable = 0;
    for (int32 Index = 0; Index < Catalog->Categories.Num(); ++Index) {
        for (const FMythicSettingDefinition &Row : Screen->GetRowsForCategory(Index)) {
            if (!UMythicSettingsScreenBase::IsGroupHeading(Row)) {
                ++Reachable;
            }
        }
    }
    TestEqual(TEXT("every catalog setting appears under some tab"), Reachable, Catalog->Settings.Num());

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSettingsEntryTest, "Mythic.Arch.UI.Settings.NumericInput",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSettingsEntryTest::RunTest(const FString &) {
    const auto *Screen = ResolveSettingsScreen();
    const auto *Catalog = Screen ? Screen->GetCatalog() : nullptr;
    if (!TestNotNull(TEXT("Settings catalogue"), Catalog)) return false;
    bool bCheckedUnit = false;
    for (const auto &Row : Catalog->Settings) {
        if (Row.Control != EMythicSettingControl::Slider) continue;
        const FString Label = Row.Label.ToString();
        TestTrue(Label + TEXT(" responds to each step"), Row.StepSize > 0.f);
        for (const float Raw : {Row.MinValue, Row.DefaultValue, Row.MaxValue}) {
            const FText Shown = UMythicSettingAccess::FormatNumber(Row, Raw);
            FString Number = Shown.ToString();
            const auto WithUnit = UMythicSettingAccess::ParseNumber(Row, Number);
            if (!TestTrue(Label + TEXT(" accepts its own units"), WithUnit.IsSet())) continue;
            TestTrue(Label + TEXT(" round trips its displayed precision"),
                Shown.EqualTo(UMythicSettingAccess::FormatNumber(Row, *WithUnit)));
            if (Row.DisplayUnit != EMythicSettingUnit::Number) {
                bCheckedUnit = true;
                auto Plain = Row;
                Plain.DisplayUnit = EMythicSettingUnit::Number;
                // Zero is the bare form of an uncapped rate, below the first finite value.
                Plain.MinValue = FMath::Min(Plain.MinValue, Raw);
                const FString Digits = UMythicSettingAccess::FormatNumber(Plain, Raw).ToString();
                TestTrue(Label + TEXT(" accepts a bare value"), UMythicSettingAccess::ParseNumber(Row, Digits) == WithUnit);
            }
            TestFalse(Label + TEXT(" rejects trailing text"),
                UMythicSettingAccess::ParseNumber(Row, Number + TEXT("other")).IsSet());
        }
    }
    return TestTrue(TEXT("Exercised the units used on sliders"), bCheckedUnit);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSettingsInteractionMarkersTest,
    "Mythic.UI.SettingsInteractionMarkers",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSettingsInteractionMarkersTest::RunTest(const FString &Parameters) {
    auto *Draft = NewObject<UMythicSettingAccess>(NewObject<ULocalPlayer>(GEngine));
    const UMythicSettingsScreenBase *Screen = ResolveSettingsScreen();
    if (!TestNotNull(TEXT("settings screen is reachable"), Screen)) {
        return false;
    }
    const TArray<FMythicSettingCategory> Categories = Screen->GetCategories();
    const int32 CategoryIndex = Categories.IndexOfByPredicate([](const FMythicSettingCategory &Category) {
        return Category.Id.GetTagName() == FName(TEXT("Settings.Category.Accessibility"));
    });
    const FName MarkersName(TEXT("InteractionMarkerRange"));
    const TArray<FMythicSettingDefinition> Rows = Screen->GetRowsForCategory(CategoryIndex);
    const auto *Labels = Rows.FindByPredicate([](const FMythicSettingDefinition &Definition) {
        return Definition.SourceName == FName(TEXT("bNavigationLabels"));
    });
    TestTrue(TEXT("A short compass is the default and captions are optional"), Labels
        && Labels->Control == EMythicSettingControl::Toggle && Labels->DefaultValue == 0.f && Draft->IsSettingAvailable(*Labels));
    const FMythicSettingDefinition *Row = Rows.FindByPredicate([MarkersName](const FMythicSettingDefinition &Definition) {
        return Definition.SourceName == MarkersName;
    });
    if (!TestNotNull(TEXT("Accessibility includes the interaction markers row"), Row)) {
        return false;
    }
    TestTrue(TEXT("the markers row is an available selector"), Row->Control == EMythicSettingControl::Select
        && Draft->IsSettingAvailable(*Row));
    const TArray<FMythicSettingOption> Options = Draft->GetAvailableOptions(*Row);
    const float Distances[] = {0.0f, 1000.0f, 2000.0f, 3000.0f};
    if (!TestEqual(TEXT("the selector has Off and three distance options"), Options.Num(), static_cast<int32>(UE_ARRAY_COUNT(Distances)))) {
        return false;
    }
    TestEqual(TEXT("Standard is the authored default"), Row->DefaultValue, 2.0f);
    FString Why;
    TestTrue(TEXT("the authored marker choices fit their native property"), UMythicSettingAccess::ResolvesSource(*Row, Why));

    const FByteProperty *Property = FindFProperty<FByteProperty>(UMythicUserSettings::StaticClass(), Row->SourceName);
    if (!TestNotNull(TEXT("the row uses a reflected range property"), Property)) {
        return false;
    }
    TestNull(TEXT("only the distance selector controls rings"),
        FindFProperty<FBoolProperty>(UMythicUserSettings::StaticClass(), TEXT("bShowInteractionMarkers")));
    if (!TestTrue(TEXT("the property calls the native setter"), Property->HasSetter())) {
        return false;
    }
    UMythicUserSettings *Settings = NewObject<UMythicUserSettings>();
    TestEqual(TEXT("fresh preferences start at Standard"), Settings->GetInteractionMarkerRangeCentimeters(),
        Distances[static_cast<int32>(Row->DefaultValue)]);

    int32 Notifications = 0;
    Settings->OnInterfaceChanged.AddLambda([&Notifications] { ++Notifications; });
    for (int32 Index = 0; Index < Options.Num(); ++Index) {
        TestEqual(TEXT("option values follow the access order"), Options[Index].Value, static_cast<float>(Index));
        Property->SetValue_InContainer(Settings, static_cast<uint8>(Options[Index].Value));
        TestEqual(TEXT("the selected marker range is live"), Settings->GetInteractionMarkerRangeCentimeters(), Distances[Index]);
    }
    Settings->OnInterfaceChanged.Clear();
    TestEqual(TEXT("each distance change notifies the interface"), Notifications, Options.Num());
    Settings->SetInteractionMarkerRange(MAX_uint8);
    TestEqual(TEXT("an invalid saved index stays within the selector"), Settings->GetInteractionMarkerRangeCentimeters(),
        Distances[Options.Num() - 1]);

    const int32 LiveIndex = Draft->ReadOptionIndex(*Row);
    const int32 NextIndex = (LiveIndex + 1) % Options.Num();
    Draft->WriteOptionIndex(*Row, NextIndex);
    TestTrue(TEXT("selecting a distance stages the setting"), Draft->HasStagedChanges());
    TestEqual(TEXT("the selector previews the staged range"), Draft->ReadOptionIndex(*Row), NextIndex);
    Draft->RevertStaged();
    TestEqual(TEXT("cancel restores the committed range"), Draft->ReadOptionIndex(*Row), LiveIndex);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSettingsPropertyTypesTest,
    "Mythic.UI.SettingsPropertyTypes",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSettingsPropertyTypesTest::RunTest(const FString &Parameters) {
    FMythicSettingDefinition Def;
    Def.Source = EMythicSettingSource::Property;
    Def.SourceName = TEXT("DamageNumberMode");
    Def.Control = EMythicSettingControl::Slider;
    Def.MaxValue = 2.0f;
    FString Why;
    TestTrue(TEXT("a byte-backed setting accepts a representable range"), UMythicSettingAccess::ResolvesSource(Def, Why));
    Def.MaxValue = 256.0f;
    TestFalse(TEXT("a byte-backed setting rejects a range that would overflow"), UMythicSettingAccess::ResolvesSource(Def, Why));
    Def.SourceName = TEXT("DamageNumberScale");
    Def.MaxValue = 2.5f;
    TestTrue(TEXT("a float-backed setting accepts fractional bounds"), UMythicSettingAccess::ResolvesSource(Def, Why));
    Def.SourceName = TEXT("bShowHarvestPrompts");
    Def.Control = EMythicSettingControl::Select;
    FMythicSettingOption Fractional;
    Fractional.Value = 0.5f;
    Def.Options.Add(Fractional);
    TestFalse(TEXT("a fractional candidate cannot bind to a bool property"), UMythicSettingAccess::ResolvesSource(Def, Why));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSettingsGroupingTest,
    "Mythic.UI.SettingsGrouping",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSettingsGroupingTest::RunTest(const FString &Parameters) {
    const UMythicSettingsScreenBase *Screen = ResolveSettingsScreen();
    if (!Screen || !Screen->GetCatalog()) {
        AddError(TEXT("no settings screen with a catalog is reachable"));
        return false;
    }

    for (int32 Index = 0; Index < Screen->GetCategories().Num(); ++Index) {
        const TArray<FMythicSettingDefinition> Rows = Screen->GetRowsForCategory(Index);
        if (Rows.Num() == 0) {
            AddError(FString::Printf(TEXT("tab %d has no rows, so it opens onto nothing"), Index));
            continue;
        }
        // A tab with several groups introduces each one. A tab with a SINGLE group shows no heading at
        // all, because that heading would only restate the tab - a section inside a section of one.
        int32 Headings = 0;
        for (const FMythicSettingDefinition &Row : Rows) {
            if (UMythicSettingsScreenBase::IsGroupHeading(Row)) {
                ++Headings;
            }
        }
        if (Headings > 0) {
            TestTrue(FString::Printf(TEXT("tab %d starts with a group heading"), Index),
                     UMythicSettingsScreenBase::IsGroupHeading(Rows[0]));
            TestTrue(FString::Printf(TEXT("tab %d has more than one group to tell apart"), Index),
                     Headings > 1);
        }

        TSet<FString> SeenGroups;
        FString Current;
        for (const FMythicSettingDefinition &Row : Rows) {
            if (UMythicSettingsScreenBase::IsGroupHeading(Row)) {
                Current = Row.Group.ToString();
                // A group appearing twice means the list was assembled in the wrong order and the
                // player sees the same heading further down with more settings under it.
                TestFalse(FString::Printf(TEXT("group '%s' appears once"), *Current),
                          SeenGroups.Contains(Current));
                SeenGroups.Add(Current);
            }
            else if (Headings > 0) {
                // Only meaningful where headings are drawn. A single-group tab shows none by design, so
                // there is no heading for its settings to sit under.
                TestEqual(FString::Printf(TEXT("setting '%s' sits under its own heading"),
                                          *Row.Label.ToString()),
                          Row.Group.ToString(), Current);
            }
        }
    }

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSettingsActionFooterContractTest,
    "Mythic.UI.SettingsActionFooterContract",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSettingsActionFooterContractTest::RunTest(const FString &Parameters) {
    const UMythicUIStyleSettings &Style = FMythicUIStyle::Get();

    TestFalse(TEXT("footer actions have a bound-action button class"), Style.ActionButtonClass.IsNull());
    TestFalse(TEXT("Apply has a primary button style"), Style.PrimaryActionButtonStyle.IsNull());
    TestFalse(TEXT("Reset has a secondary button style"), Style.SecondaryActionButtonStyle.IsNull());
    TestFalse(TEXT("Back and Cancel have a quiet button style"), Style.QuietActionButtonStyle.IsNull());

    TSet<FSoftObjectPath> SemanticStyles;
    SemanticStyles.Add(Style.PrimaryActionButtonStyle.ToSoftObjectPath());
    SemanticStyles.Add(Style.SecondaryActionButtonStyle.ToSoftObjectPath());
    SemanticStyles.Add(Style.QuietActionButtonStyle.ToSoftObjectPath());
    TestEqual(TEXT("primary, secondary, and quiet actions remain visually distinct"), SemanticStyles.Num(), 3);

    TestTrue(TEXT("footer buttons meet the 44 px minimum interaction target"),
             Style.ActionButtonMinHeight >= 44.0f);
    TestTrue(TEXT("footer buttons stay compact instead of becoming full-width menu rows"),
             Style.ActionButtonMinWidth >= 160.0f && Style.ActionButtonMinWidth <= 280.0f);
    TestTrue(TEXT("footer actions retain visible separation"), Style.ActionButtonGap >= 8.0f);

    const auto *Screen = ResolveSettingsScreen();
    const auto *Layout = Screen ? Cast<UWidgetBlueprintGeneratedClass>(Screen->GetClass()) : nullptr;
    const auto *Form = Layout ? Layout->GetWidgetTreeArchetype() : nullptr;
    if (!TestNotNull(TEXT("Authored settings screen"), Form)) return false;
    const auto *Bar = Form->FindWidget(TEXT("ActionBar"));
    for (const TCHAR *Name : {TEXT("BackButton"), TEXT("ResetButton"), TEXT("ApplyButton")}) {
        const auto *Button = Cast<UMythicBoundActionButton>(Form->FindWidget(FName(Name)));
        const auto *Space = Button ? Cast<USizeBox>(Button->GetParent()) : nullptr;
        TestTrue(FString::Printf(TEXT("%s keeps its own place on the footer"), Name),
            Bar && Space && Space->GetParent() == Bar);
    }
    UClass *ActionClass = Style.ActionButtonClass.LoadSynchronous();
    TestNotNull(TEXT("the configured action button class resolves"), ActionClass);
    if (ActionClass) {
        TestTrue(TEXT("the configured action button executes represented CommonUI bindings"),
                 ActionClass->IsChildOf(UMythicBoundActionButton::StaticClass()));
        const auto *Blueprint = Cast<UWidgetBlueprintGeneratedClass>(ActionClass);
        const UWidgetTree *Tree = Blueprint ? Blueprint->GetWidgetTreeArchetype() : nullptr;
        const auto *Paint = Tree ? Cast<UMythicButtonFeedback>(Tree->FindWidget(TEXT("ChoiceLight"))) : nullptr;
        const auto *Material = Paint ? Cast<UMaterialInterface>(Paint->GetBrush().GetResourceObject()) : nullptr;
        if (TestNotNull(TEXT("The action owns its feedback material"), Material)) {
            FLinearColor State;
            TestTrue(TEXT("The paint responds to focus, hover, selection and enabled state"),
                Material->GetVectorParameterValue(Style.ButtonStateParameter, State));
            for (FName Name : {Style.ClothPressParameter, Style.ButtonActivationParameter, Style.ClothMotionParameter}) {
                float Value;
                TestTrue(Name.ToString(), Material->GetScalarParameterValue(Name, Value));
            }
        }

        if (UMythicBoundActionButton *Button =
                NewObject<UMythicBoundActionButton>(GetTransientPackage(), ActionClass)) {
            Button->SetActionBarPromptOnly(false);
            TestEqual(TEXT("screen-local footer buttons accept pointer input"),
                      Button->GetVisibility(), ESlateVisibility::Visible);
            Button->SetActionBarPromptOnly(true);
            TestEqual(TEXT("global action-bar prompts stay outside the hit-test grid"),
                      Button->GetVisibility(), ESlateVisibility::SelfHitTestInvisible);
        }
        else {
            AddError(TEXT("the configured action button could not be instantiated"));
        }
    }

    const auto ValidateRoleStyle = [this](const TCHAR *Role,
                                          const TSoftClassPtr<UCommonButtonStyle> &SoftStyle) {
        UClass *StyleClass = SoftStyle.LoadSynchronous();
        TestNotNull(*FString::Printf(TEXT("%s style resolves"), Role), StyleClass);
        if (!StyleClass) {
            return;
        }

        const UCommonButtonStyle *ButtonStyle = StyleClass->GetDefaultObject<UCommonButtonStyle>();
        TestNotNull(*FString::Printf(TEXT("%s style has a CDO"), Role), ButtonStyle);
        if (!ButtonStyle) {
            return;
        }

        for (const auto *Layer : {&ButtonStyle->NormalBase, &ButtonStyle->NormalHovered,
                                  &ButtonStyle->NormalPressed, &ButtonStyle->Disabled, &ButtonStyle->SelectedBase,
                                  &ButtonStyle->SelectedHovered, &ButtonStyle->SelectedPressed}) {
            TestTrue(FString::Printf(TEXT("%s leaves the paint to the action widget"), Role),
                Layer->DrawAs == ESlateBrushDrawType::NoDrawType && !Layer->GetResourceObject());
        }
        TestTrue(*FString::Printf(TEXT("%s style keeps an accessible height"), Role),
                 ButtonStyle->MinHeight >= 44);
    };

    ValidateRoleStyle(TEXT("Apply"), Style.PrimaryActionButtonStyle);
    ValidateRoleStyle(TEXT("Reset"), Style.SecondaryActionButtonStyle);
    ValidateRoleStyle(TEXT("Back/Cancel"), Style.QuietActionButtonStyle);

    return true;
}
