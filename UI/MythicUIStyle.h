// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "Styling/SlateBrush.h"
#include "GameplayTagContainer.h"
#include "MythicUIStyle.generated.h"

class UCommonActivatableWidget;
class UCommonButtonBase;
class ULocalPlayer;
class UMaterialParameterCollection;
class UStaticMesh;
class UWidgetTree;
class UCommonButtonStyle;
class UCommonTextStyle;
class UCommonTextBlock;
class UMythicBoundActionButton;
class UMythicConfirmPromptWidget;
class UMythicDamageNumberConfig;
class UUserWidget;
class UWidget;

UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Mythic UI Style"))
class MYTHIC_API UMythicUIStyleSettings : public UDeveloperSettings {
    GENERATED_BODY()

public:
    /** Fraction of colour lost to the fallen player's camera at the start of a rescue. Zero keeps full colour. One drains it completely. */
    UPROPERTY(config, EditAnywhere, Category = "Rescue", meta = (ClampMin = "0", ClampMax = "1"))
    float RescueColourLoss;

    /** Light left at the end of a rescue. White keeps the brightness. Lower values darken that player's scene only. */
    UPROPERTY(config, EditAnywhere, Category = "Rescue")
    FLinearColor FallenLight;

    /** Seconds for the fallen player's camera to lose or regain all colour. Higher values ease the change. Zero applies it immediately. */
    UPROPERTY(config, EditAnywhere, Category = "Rescue", meta = (ClampMin = "0", Units = "s"))
    float RescueFadeSeconds;

    /** Name of the cloth scalar for seconds since the application started. A newer value restarts the focus wave. */
    UPROPERTY(config, EditAnywhere, Category = "Cloth")
    FName ClothFocusParameter;

    /** Name of the cloth scalar for button pressure, from zero at rest to one when held. Higher pressure darkens the weave. */
    UPROPERTY(config, EditAnywhere, Category = "Cloth")
    FName ClothPressParameter;

    /** Name of the material control that fades decorative motion from full at zero to still at one. */
    UPROPERTY(config, EditAnywhere, Category = "Cloth")
    FName ClothMotionParameter;

    /** Vector parameter holding the focal dye in linear RGB. Lighter dyes brighten the cloth without changing its silhouette. */
    UPROPERTY(config, EditAnywhere, Category = "Cloth")
    FName ClothDyeParameter;

    /** Focus dyes in settings order. The first preserves the authored colour of each mark. Each RGB channel runs from zero to one. */
    UPROPERTY(config, EditAnywhere, Category = "Cloth")
    TArray<FLinearColor> FocusDyes;

    /** Wind vector shared by cloth and sky. The first two channels hold the player's XY position in centimetres. The last two hold the camera's horizontal right axis. */
    UPROPERTY(config, EditAnywhere, Category = "Cloth")
    FName ClothWindViewParameter;

    /** Angle of the world sun in degrees. The HUD follows the sun across the horizon even when the night rules begin later. */
    UPROPERTY(config, EditAnywhere, Category = "Bearings")
    FName SkyPitchParameter;

    /** Sky scalar for progress through the lunar cycle. Zero starts the new moon and one half is full. */
    UPROPERTY(config, EditAnywhere, Category = "Bearings")
    FName SkyMoonParameter;

    /** Sky scalar for the season and progress into it. Zero starts spring and three starts winter. */
    UPROPERTY(config, EditAnywhere, Category = "Bearings")
    FName SkySeasonParameter;

    /** Sky scalar that changes from zero to one when the first weather reaches the local sky. Zero keeps uninitialised rain and snow out of the HUD. */
    UPROPERTY(config, EditAnywhere, Category = "Bearings")
    FName SkyReadyParameter;

    /** Compass scalar for the camera bearing in degrees clockwise from north. */
    UPROPERTY(config, EditAnywhere, Category = "Bearings")
    FName CompassYawParameter;

    /** Compass scalar for the degrees visible on either side of the needle. The compass supplies the angle. */
    UPROPERTY(config, EditAnywhere, Category = "Bearings")
    FName CompassArcParameter;

    /** Compass material scalar for the height of destination marks. Zero is the top and one is the bottom. */
    UPROPERTY(config, EditAnywhere, Category = "Bearings")
    FName CompassLaneParameter;

    /** Vector in the button light material. Red means focused, green hovered, blue selected and alpha enabled. */
    UPROPERTY(config, EditAnywhere, Category = "Buttons")
    FName ButtonStateParameter;

    /** Name of the button scalar in real seconds. Each new activation catches light on the selected action. */
    UPROPERTY(config, EditAnywhere, Category = "Buttons")
    FName ButtonActivationParameter;

    /** Seconds for button ink, type and the focus point to settle. Larger values slow the press and return. Zero is immediate. */
    UPROPERTY(config, EditAnywhere, Category = "Motion", meta = (ClampMin = "0", Units = "s"))
    float PressSeconds;

    /** Time in seconds to reveal a label, action or prompt. Increase for a slower fade. */
    UPROPERTY(config, EditAnywhere, Category = "Motion", meta = (ClampMin = "0.01"))
    float RevealSeconds;

    /** Time in seconds to fade a dismissed surface. Longer fades leave the old surface visible but inactive. */
    UPROPERTY(config, EditAnywhere, Category = "Motion", meta = (ClampMin = "0.01"))
    float RetireSeconds;

    /** Fade duration in seconds with reduced motion. Larger values take longer. */
    UPROPERTY(config, EditAnywhere, Category = "Motion", meta = (ClampMin = "0.01"))
    float ReducedFadeSeconds;

    /** Fewest updates for a full interface fade. More steps soften hitches at low frame rates.
     * Short reversals and reduced motion take proportionally fewer steps. */
    UPROPERTY(config, EditAnywhere, Category = "Motion", meta = (ClampMin = "1", ClampMax = "8"))
    int32 MinimumFadeSteps;

    /** Verb for putting the selected ability or rune into a socket. */
    UPROPERTY(config, EditAnywhere, Category = "Prompts")
    FText EquipLabel;

    /** Verb for removing a learned ability or rune without losing it. */
    UPROPERTY(config, EditAnywhere, Category = "Prompts")
    FText UnequipLabel;

    /** Verb for changing the destination in a picker. */
    UPROPERTY(config, EditAnywhere, Category = "Prompts")
    FText SelectLabel;

    /** Component in the interface kit for a key's circular ground and timed outer track. */
    UPROPERTY(config, EditAnywhere, Category = "Prompts")
    FName ActionRim;

    /** Outer diameter of the key mark in logical units. Increase to leave room for larger device art. */
    UPROPERTY(config, EditAnywhere, Category = "Prompts", meta = (ClampMin = "1"))
    float ActionRimSize;

    /** Material switch for a sustained press. One shows the progress track. Zero leaves just the key. */
    UPROPERTY(config, EditAnywhere, Category = "Prompts")
    FName HoldTrackParameter;

    /** Material fraction filled clockwise from zero at rest to one at completion. CommonUI supplies the actual time. */
    UPROPERTY(config, EditAnywhere, Category = "Prompts")
    FName HoldProgressParameter;

    /** Seconds to read a refused interaction before it fades. Raise for longer reasons or slow reading. */
    UPROPERTY(config, EditAnywhere, Category = "Interaction", meta = (ClampMin = "0"))
    float RefusalSeconds;

    /** Seconds to show a failed skill's reason above its button. Raise to keep the words readable for longer. */
    UPROPERTY(config, EditAnywhere, Category = "Interaction", meta = (ClampMin = "0.2", Units = "s"))
    float SkillRefusalSeconds = 1.25f;

    /** Length of the refusal pulse in seconds. Increase to soften both the press response and the return to the verb. */
    UPROPERTY(config, EditAnywhere, Category = "Interaction", meta = (ClampMin = "0.01"))
    float RefusalPulseSeconds;

    /** Number of visual updates per second during a refusal. Higher rates cost more while an action recovers. */
    UPROPERTY(config, EditAnywhere, Category = "Interaction", meta = (ClampMin = "1"))
    int32 RefusalFramesPerSecond;

    // ── Type ramp ──
    /** Screen and section titles. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Text")
    TSoftClassPtr<UCommonTextStyle> TitleStyle;

    /** Group headings inside a screen (a stat category, a word column). */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Text")
    TSoftClassPtr<UCommonTextStyle> HeadingStyle;

    /** Ordinary body text — the default for anything not called out. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Text")
    TSoftClassPtr<UCommonTextStyle> BodyStyle;

    /** Quieter text: hints, counts, "not yet spoken". */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Text")
    TSoftClassPtr<UCommonTextStyle> SubtleStyle;

    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Buttons")
    TSoftClassPtr<UCommonButtonBase> TabButtonClass;

    /** Button class used for screen-local and global action bindings. It must implement the bound-action contract. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Buttons")
    TSoftClassPtr<UMythicBoundActionButton> ActionButtonClass;

    /** High-emphasis compact style for the action that commits a screen transaction. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Buttons")
    TSoftClassPtr<UCommonButtonStyle> PrimaryActionButtonStyle;

    /** Prompt the game asks its questions with, such as quitting or turning on Player vs Player. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Prompts")
    TSoftClassPtr<UMythicConfirmPromptWidget> ConfirmPromptClass;

    /** Medium-emphasis compact style for reversible secondary actions. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Buttons")
    TSoftClassPtr<UCommonButtonStyle> SecondaryActionButtonStyle;

    /** Low-emphasis compact style for navigation such as Back or Cancel Changes. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Buttons")
    TSoftClassPtr<UCommonButtonStyle> QuietActionButtonStyle;

    /**
     * The button every C++-built row uses. Without this, hand-built rows fall back to a raw UButton, which draws the
     * engine's default grey plate and is most of why generated screens look unfinished next to authored ones.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Buttons")
    TSoftClassPtr<UCommonButtonBase> MenuButtonClass;

    /** Name of the text widget inside MenuButtonClass that carries its label. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Buttons")
    FName MenuButtonLabelName = TEXT("Text_ActionName");

    /**
     * Name of the OPTIONAL second text widget inside MenuButtonClass, right-aligned on the same line.
     *
     * A row that says "Kindling" on the left and "+15% Burn on Hit" on the right is scannable; the same two facts
     * joined into one centred sentence is not. It stays collapsed until a caller gives it something to say.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Buttons")
    FName MenuButtonValueName = TEXT("Text_ActionValue");

    /**
     * The component catalogue. Everything the UI is allowed to draw lives here, generated from the
     * material kit, so a screen picks a catalogued component instead of inventing a brush.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Kit")
    TSoftObjectPtr<class UMythicUIKit> Kit;

    // ── Metrics ──
    /**
     * One spacing scale for every generated screen.
     *
     * The steps grow rather than step evenly, because equal gaps read as one undifferentiated list: the eye
     * groups by relative distance, so a heading needs several times the gap of a row, not a little more.
     * Anything laying out a list in C++ takes its gaps from here so screens cannot drift apart.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Metrics")
    float SpaceXS = 4.0f;

    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Metrics")
    float SpaceS = 8.0f;

    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Metrics")
    float SpaceM = 14.0f;

    /** Diameter of each skill and remedy in Slate units. Larger values improve readability and widen the HUD row. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Slots", meta = (ClampMin = "1"))
    float HudSlotSize = 64.0f;

    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Metrics")
    float SpaceL = 24.0f;

    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Metrics")
    float SpaceXL = 40.0f;

    /** Gap above a section heading: wide, because a heading breaks from what came before. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Metrics")
    float SectionGap = 40.0f;

    /** Gap under a section heading: tight, because the heading belongs to the rows beneath it. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Metrics")
    float SectionHeadingGap = 6.0f;

    /** Preferred width of the Talk panel in Slate units. Raise it to wrap fewer words and cover more of the view. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Metrics", meta = (ClampMin = "1.0"))
    float DialogueWidth;

    /** Time in seconds to orbit into the pack. Longer moves are slower. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera", meta = (ClampMin = "0.01"))
    float CharacterOpenSeconds;

    /** Time in seconds to restore the normal view from the pack. Longer moves are slower. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera", meta = (ClampMin = "0.01"))
    float CharacterCloseSeconds;

    /** Time in seconds to frame a visible speaker or counter. Longer moves are slower. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera", meta = (ClampMin = "0.01"))
    float VisitOpenSeconds;

    /** Time in seconds to leave a visit. Longer moves are slower. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera", meta = (ClampMin = "0.01"))
    float VisitCloseSeconds;

    /** Local portrait grade. Follows the subject in camera space and leaves the world lights alone. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera")
    TSoftObjectPtr<UMaterialInterface> SubjectMaterial;

    /** Foreground grass whose material can lower individual blades along the view to the player's feet. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera")
    TSoftObjectPtr<UStaticMesh> PortraitGrass;

    /** Four local foot positions (XYZ in world space, W is the eased clearing depth in cm). */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera")
    TSoftObjectPtr<UMaterialParameterCollection> PortraitPositions;

    /** First view flag used by the grass material, from 0 to 30. Reserve one flag per local camera in collection order. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera", meta = (ClampMin = "0", ClampMax = "30"))
    int32 PortraitFirstViewBit;

    /** Scalar name on Subject Material. One lights only visible clothing, zero uses the fallback when custom depth is unavailable. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera")
    FName PortraitMaskParameter;

    /** Scalar name on Subject Material. Zero keeps the world view. One gives the subject the full portrait light. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera")
    FName PortraitAmountParameter;

    /** Vector name on Subject Material for the offset from the camera to the player in world centimetres. Alpha carries inverse half height. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera")
    FName PortraitAnchorParameter;

    /** Camera-relative centre of the visible speaker or merchant. Zero alpha leaves the room at ambient light. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera")
    FName PortraitCompanionParameter;

    /** Portrait material parameter for the left foot, relative to the player's centre in half heights. Alpha enables contact shade. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera")
    FName PortraitLeftFootParameter;

    /** Portrait material parameter for the right foot. Use the same scale as the left so each shadow follows its own ankle. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera")
    FName PortraitRightFootParameter;

    /** Vector name on Subject Material for the key light facing the player. Its direction follows the local camera. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera")
    FName PortraitLightParameter;

    /** Vector name on Subject Material for the back light that separates clothing from the landscape. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera")
    FName PortraitRimParameter;

    /** Starting aperture, f/0.5 to f/32. Higher values keep the landscape sharper at the start of a menu move. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera", meta = (ClampMin = "0.5", ClampMax = "32"))
    float PortraitRestFStop;

    /** First-person pullback as a fraction of travel from 0.01 to 1. Raise it to move away from the face more slowly. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera", meta = (ClampMin = "0.01", ClampMax = "1"))
    float PortraitPullFraction;

    /** Fraction of travel from 0.01 to 1 for clearing a nearby person. Higher values ease the camera up more slowly. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera", meta = (ClampMin = "0.01", ClampMax = "1"))
    float PortraitClearFraction;

    /** Minimum frames per second for menu camera movement. At least one. Higher values limit movement more after a stall. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera", meta = (ClampMin = "1"))
    float PortraitMinimumFPS;

    /** Aperture at the end of the move. Smaller numbers soften more of the distant landscape. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera", meta = (ClampMin = "0.5", ClampMax = "32"))
    float SubjectFStop;

    /** Horizontal angle in degrees for the character view. Larger angles take in more of the scene. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera", meta = (ClampMin = "20", ClampMax = "110"))
    float PackViewFOV;

    /** Part of the viewport height occupied by a standing body. Higher values bring the camera closer. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera", meta = (ClampMin = "0.3", ClampMax = "0.92"))
    float PackBodyFraction;

    /** Maximum width per unit of local viewport height, from 1 to 4. Raise for wider menus and more lateral camera travel. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera", meta = (ClampMin = "1", ClampMax = "4"))
    float ReadingAspect;

    /** Largest margin players can reserve on every edge, as a fraction of that axis. Raise for displays with more overscan. */
    UPROPERTY(config, EditAnywhere, Category = "Reading", meta = (ClampMin = "0", ClampMax = "0.10"))
    float ScreenInsetLimit = .05f;

    /** Smallest and largest subtitle size, relative to the authored type. Include the original size of one. */
    UPROPERTY(config, EditAnywhere, Category = "Reading", meta = (ClampMin = "0.75", ClampMax = "2"))
    FVector2f SubtitleSizes = FVector2f(.9f, 1.5f);

    /** Starting strength of the wash behind a spoken line. Zero leaves the paper untouched. */
    UPROPERTY(config, EditAnywhere, Category = "Reading", meta = (ClampMin = "0", ClampMax = "1"))
    float SubtitleBackingDefault = .4f;

    /** Horizontal position of the player from 0 at the left to 1 at the right. Leave space for the equipment on both sides. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera", meta = (ClampMin = "0", ClampMax = "1"))
    float PackSubjectX;

    /** Vertical position of the standing player, from 0 at the top to 1 at the bottom. Raise it to leave more headroom. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera", meta = (ClampMin = "0", ClampMax = "1"))
    float PackSubjectY;

    /** Angle in degrees to the right of a head-on portrait. Negative values favour the other side. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera", meta = (ClampMin = "-60", ClampMax = "60"))
    float PackViewYaw;

    /** Wider angle in degrees to try on both sides when an overhang blocks a portrait. Larger values show more profile. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera", meta = (ClampMin = "0", ClampMax = "90"))
    float PackSideAngle;

    /** Height angle in degrees. Raise it to see more of the ground behind the player. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera", meta = (ClampMin = "-30", ClampMax = "45"))
    float PackViewPitch;

    /** Horizontal angle in degrees for a conversation. Increase it to leave more of the scene visible. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera", meta = (ClampMin = "20", ClampMax = "110"))
    float VisitViewFOV;

    /** Height angle in degrees for a conversation or staffed counter. Raise it to see more ground and move the nearer person lower in the frame. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera", meta = (ClampMin = "-30", ClampMax = "45"))
    float VisitViewPitch;

    /** Speaker centre across the reading area, 0 at the left and 1 at the right. Increase to move the speaker toward the stock or replies. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera", meta = (ClampMin = "0", ClampMax = "1"))
    float VisitSubjectX;

    /** Fraction of the camera move before fading in the panel. Increase when early movement crosses the pack. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera", meta = (ClampMin = "0.1", ClampMax = "0.95"))
    float MenuClearFraction;

    /** Obstacle probe radius in centimetres. Larger radii stop farther from walls. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera", meta = (ClampMin = "1", ClampMax = "50"))
    float MenuCameraRadius;

    /** Height in centimetres above a container origin. Increase it to look higher on a stall. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera", meta = (ClampMin = "0", ClampMax = "300"))
    float CounterHeight;

    /** Distance in centimetres below the public nameplate anchor. Increase it to look lower on a speaker. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Camera", meta = (ClampMin = "0", ClampMax = "200"))
    float SpeakerDrop;

    /** Short marker range in centimetres above zero. Raise it to reveal more nearby opportunities. */
    UPROPERTY(config, EditAnywhere, Category = "HUD|Interaction", meta = (ClampMin = "1"))
    float MarkerNear;

    /** Standard range in centimetres between short and far. Raise it to show more at the default distance. */
    UPROPERTY(config, EditAnywhere, Category = "HUD|Interaction", meta = (ClampMin = "1"))
    float MarkerStandard;

    /** Long range in centimetres above Standard. Raising this includes more distant objects and costs more per scan. */
    UPROPERTY(config, EditAnywhere, Category = "HUD|Interaction", meta = (ClampMin = "1"))
    float MarkerFar;

    /** Maximum projected candidates per local scan. Raise it to consider more objects behind obstacles at a higher cost. */
    UPROPERTY(config, EditAnywhere, Category = "HUD|Interaction", meta = (ClampMin = "1"))
    int32 MarkerSamples;

    /** Maximum visibility tests per local scan. Raise it to refresh hidden markers sooner at a higher cost. */
    UPROPERTY(config, EditAnywhere, Category = "HUD|Interaction", meta = (ClampMin = "1"))
    int32 MarkerTraces;

    /** Maximum visible discovery rings per local player. Lower it to reduce clutter. Never limits action availability. */
    UPROPERTY(config, EditAnywhere, Category = "HUD|Interaction", meta = (ClampMin = "1"))
    int32 MarkerLimit;

    /** Minimum distance in UI units between discovery rings. Raise it to give each mark more space. */
    UPROPERTY(config, EditAnywhere, Category = "HUD|Interaction", meta = (ClampMin = "0"))
    float MarkerSpacing;

    /** Seconds between local visibility passes. A longer delay saves work and reacts more slowly to turning. */
    UPROPERTY(config, EditAnywhere, Category = "HUD|Interaction", meta = (ClampMin = "0.01"))
    float MarkerRefresh;

    /** Seconds until a visibility sample expires. Shorter lifetimes hide occluded rings sooner and can cause flicker. */
    UPROPERTY(config, EditAnywhere, Category = "HUD|Interaction", meta = (ClampMin = "0.01"))
    float MarkerLifetime;

    /** Camera or subject travel in centimetres that invalidates a visibility sample. Raise it to keep rings longer in motion. */
    UPROPERTY(config, EditAnywhere, Category = "HUD|Interaction", meta = (ClampMin = "0"))
    float MarkerDisplacement;

    /** Distance in centimetres from the pawn before rings begin to shrink. Raise it to keep nearby rings larger. */
    UPROPERTY(config, EditAnywhere, Category = "HUD|Interaction", meta = (ClampMin = "0"))
    float MarkerFullSize;

    /** Start of fade as a fraction of marker range from zero to one. Raise it to keep distant marks visible longer. */
    UPROPERTY(config, EditAnywhere, Category = "HUD|Interaction", meta = (ClampMin = "0", ClampMax = "1"))
    float MarkerFade;

    /** Distant ring size as a fraction of near size from zero to one. Raise it for more legible distant rings. */
    UPROPERTY(config, EditAnywhere, Category = "HUD|Interaction", meta = (ClampMin = "0", ClampMax = "1"))
    float MarkerSmallScale;

    /** Harvest sight point from ground to prompt as a fraction from zero to one. Raise it to see over low obstacles. */
    UPROPERTY(config, EditAnywhere, Category = "HUD|Interaction", meta = (ClampMin = "0", ClampMax = "1"))
    float MarkerSightLift;

    /** Reference distance in centimetres for comparing prompt angles. Raising it gives aim more influence over distance. */
    UPROPERTY(config, EditAnywhere, Category = "HUD|Interaction", meta = (ClampMin = "1"))
    float InteractionRankDistance;

    /** Minimum room in viewport units for stat values and gauges. Larger widths leave less space for labels. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Stats", meta = (ClampMin = "1"))
    float StatValueWidth;

    /** Reserve this many viewport units for stat bonuses, including rows without a bonus, to align amounts. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Stats", meta = (ClampMin = "0"))
    float StatBonusWidth;

    /** Spacing in viewport units between stat lines. Larger gaps also open up the headings between groups. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Stats", meta = (ClampMin = "0"))
    float StatRowGap;

    /** Maximum text travel per second in viewport units at full right stick. Raise it for faster reading. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Items", meta = (ClampMin = "10"))
    float DetailScrollSpeed;

    /** Smallest right stick deflection that scrolls an item or conversation. Raise it to reject more drift. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Items", meta = (ClampMin = "0", ClampMax = "1"))
    float DetailStickThreshold;

    /** How much body text colour to blend with the item dye. Higher values make dark tiers brighter. */
    UPROPERTY(config, EditAnywhere, Category = "Reading|Items", meta = (ClampMin = "0", ClampMax = "1"))
    float RarityInkMix;

    /** Every generated list scrolls with the same bar. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Metrics")
    float ScrollBarThickness = 6.0f;

    /** Minimum width of a compact footer action; wide enough for a glyph and localized verb. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Metrics", meta = (ClampMin = "1.0"))
    float ActionButtonMinWidth = 200.0f;

    /** Minimum height of a footer action, preserving a clear mouse/touch target at the 10-foot scale. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Metrics", meta = (ClampMin = "1.0"))
    float ActionButtonMinHeight = 48.0f;

    /** Horizontal separation between independent footer actions. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Metrics", meta = (ClampMin = "0.0"))
    float ActionButtonGap = 12.0f;

    // ── Semantic colours ──
    // Kept separate from the accent hue on purpose: these mean something, they are not decoration.
    /** An improvement: a bonus, a completed objective, a repair. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Colours")
    FLinearColor Positive = FLinearColor(0.45f, 0.72f, 0.42f, 1.0f);

    /** A cost, a refusal, a break. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Colours")
    FLinearColor Negative = FLinearColor(0.78f, 0.35f, 0.30f, 1.0f);

    /**
     * Item-comparison improvement green. Kept separate from Positive so rarity gold and broad success styling cannot
     * dilute the immediate candidate-versus-equipped meaning of a stat delta.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Colours|Item Comparison")
    FLinearColor ComparisonBetter = FLinearColor(0.10f, 0.70f, 0.16f, 1.0f);

    /** Item-comparison downgrade red; every worsening candidate delta uses this exact semantic color. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Colours|Item Comparison")
    FLinearColor ComparisonWorse = FLinearColor(0.90f, 0.07f, 0.045f, 1.0f);

    /** Item-comparison neutral used for mixed or semantically unresolved changes. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Colours|Item Comparison")
    FLinearColor ComparisonNeutral = FLinearColor(0.50f, 0.46f, 0.39f, 1.0f);

    /** Caution without refusal: nearly broken, hazard incoming. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Colours")
    FLinearColor Caution = FLinearColor(0.85f, 0.70f, 0.30f, 1.0f);

    /** Deliberately unknown — an unrevealed weave. Reads as withheld, not as broken. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Colours")
    FLinearColor Mystery = FLinearColor(0.58f, 0.54f, 0.66f, 1.0f);

    /** The warm parchment ink the type ramp sits in, for anything that has to tint text directly. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Colours")
    FLinearColor Ink = FLinearColor(0.93f, 0.88f, 0.76f, 1.0f);

    /**
     * The rest of the neutral ramp, so a screen never has to invent one.
     *
     * Every widget that hardcoded its own greys drifted from every other: the settings rows alone carried
     * eight literals that duplicated Ink and then disagreed with it. Naming them by ROLE rather than by
     * value is what lets a retune land everywhere at once.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Colours")
    FLinearColor InkLabel = FLinearColor(0.386f, 0.333f, 0.254f, 1.0f);

    /** The one accent. Selection, focus, a filled bar - and nothing else, or it stops meaning "here". */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Colours")
    FLinearColor Accent = FLinearColor(0.584f, 0.361f, 0.020f, 1.0f);

    /** The brighter accent, for the moving part of a control: a switch knob, a slider handle. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Colours")
    FLinearColor AccentBright = FLinearColor(0.807f, 0.558f, 0.102f, 1.0f);

    /** One-pixel rules and control outlines. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Colours")
    FLinearColor Hairline = FLinearColor(0.016f, 0.013f, 0.010f, 1.0f);

    /** The band a row sits on so its label holds contrast against whatever is behind the screen. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Colours")
    FLinearColor Surface = FLinearColor(0.0065f, 0.0056f, 0.0052f, 1.0f);

    /** The empty half of a track or an unlit switch. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Colours")
    FLinearColor Trough = FLinearColor(0.0176f, 0.0137f, 0.0097f, 1.0f);

    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Colours")
    FLinearColor InkSubtle = FLinearColor(0.68f, 0.62f, 0.52f, 1.0f);

    /** Style asset defining screen-space damage number fonts, element colors, scale curves, and pooling budget loaded by UMythicDamageNumberSubsystem. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Combat Feedback")
    TSoftObjectPtr<UMythicDamageNumberConfig> DamageNumberConfig;

    virtual FName GetCategoryName() const override { return FName(TEXT("Game")); }
};

UENUM()
enum class EMythicTextRole : uint8 {
    Title,
    Heading,
    Body,
    Subtle,
};

struct MYTHIC_API FMythicUIStyle {
    static const UMythicUIStyleSettings &Get();

    /** The game camera, UI layers and comparison cards share the same usable frame. */
    static double SafeFraction();
    static double ReadingFraction(double Aspect, double Usable = 1.) {
        const double Limit = Get().ReadingAspect;
        return Usable * (Limit > 0. && Aspect > Limit ? Limit / Aspect : 1.);
    }

    static UCommonTextBlock *MakeText(UWidget *Owner, EMythicTextRole Role);

    static void ApplyTextStyle(UCommonTextBlock *Text, EMythicTextRole Role);

    /** Name a pictorial control without opening a desktop tooltip over the player. */
    static void Describe(UWidget &Widget, const FText &Label);

    static UObject *WidgetOuterFor(UWidget *Owner);

    static UWidget *MakeButton(UWidget *Owner, EMythicTextRole LabelRole, UCommonTextBlock *&OutLabel,
                               UCommonTextBlock **OutValue = nullptr);

    static void SetCommand(UCommonButtonBase *Button, const FText &Caption, bool bEnabled = true,
                           FName LabelName = NAME_None);
    static void SetOptionalText(UCommonTextBlock *Text, const FText &Value, FLinearColor Colour);

    static void ShowEmptyState(UUserWidget *Page, FName BlockName, bool bEmpty);

    static UWidget *FindFirstFocusable(UUserWidget *Root);

    static void BindButtonClicked(UWidget *Button, UObject *Handler, FName FunctionName);

    /** Opens the kit's prompt over everything else for this player. Null when the player has no screen to show it on. */
    static UMythicConfirmPromptWidget *PushConfirmPrompt(ULocalPlayer *LocalPlayer);
};
