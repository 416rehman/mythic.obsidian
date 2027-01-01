// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "GameplayTagContainer.h"
#include "Styling/SlateBrush.h"
#include "UI/MythicSignalPalette.h"
#include "MythicUIKit.generated.h"

class UMaterialInterface;
class UTexture2D;
class UItemDefinition;
class USoundBase;
class USoundMix;
class USoundClass;
class USoundAttenuation;
class UMythicGameplayWheel;
enum class EMythicPingIntent : uint8;

/** One name and mark per socket family. More specific grades can inherit a parent's mark. */
USTRUCT(BlueprintType)
struct FMythicGemMark {
    GENERATED_BODY()

    /** Name of the required stone in empty wells, combinations and spoken cues. Omit the grade. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sockets")
    FText Family;

    /** One transparent stone or curio. Include its crop when several marks share a sheet. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sockets")
    FSlateBrush Portrait;

    /** Tint for the mark in a socket. White preserves all colours in the portrait. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sockets")
    FLinearColor Colour = FLinearColor::White;
};

USTRUCT(BlueprintType)
struct FMythicSignalArt {
    GENERATED_BODY()

    /** Short verb in the wheel centre and under the marker. Leave the key and sender out. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Signals")
    FText Command;

    /** A different silhouette per intent. The wheel and the HUD use the same painted crop. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Signals")
    FSlateBrush Symbol;

    /** Short arrival sound. Choose a dry, gentle tap that stays clear under the world mix. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Signals")
    TObjectPtr<USoundBase> Sound;
};

UENUM(BlueprintType)
enum class EMythicInterfaceSound : uint8 {
    Silent,
    Focus,
    FocusSoft,
    FocusLow,
    Press,
    Accept,
    Back,
    Change,
    Open,
    Close,
    Page,
    Leaf,
    LeafBack,
    Stroke,
    Seal,
    Denied,
    Receipt,
    Equip,
    HoldBrief,
    Hold,
    HoldLong,
    Adjust,
    Fasten,
    Release,
    Departure,
    Arrival,
    Quill,
    QuillLift,
    Knot,
    Gilt,
    SecondWind,
    Winded,
    WardBreak
};

/** One player level for one or more sound classes. The preview belongs to the interface. */
USTRUCT(BlueprintType)
struct FMythicListeningChannel {
    GENERATED_BODY()

    /** The class itself, without touching its children. Include related classes such as weather here. */
    UPROPERTY(EditAnywhere, Category = "Listening")
    TArray<TObjectPtr<USoundClass>> Classes;

    /** A short, nonverbal object sound, including for the music and dialogue levels. */
    UPROPERTY(EditAnywhere, Category = "Listening")
    TObjectPtr<class USoundWave> Sample;

    /** Preview strength from silent (0) to the recorded level (1), before master and UI volume. */
    UPROPERTY(EditAnywhere, Category = "Listening", meta = (ClampMin = "0", ClampMax = "1"))
    float Gain = 1.f;
};

/** The UI kit keeps these short recordings resident together. No disk access on a button event. */
USTRUCT(BlueprintType)
struct FMythicInterfaceAudio {
    GENERATED_BODY()

    /** One quiet double beat for the downed player. Use a dry recording shorter than the shortest interval. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Rescue")
    TObjectPtr<USoundBase> Heartbeat;

    /** Seconds between beats at the start and end of rescue. Raise the second value to slow the heart as time runs out. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Rescue", meta = (ClampMin = "0", Units = "s"))
    FVector2D PulseInterval = FVector2D::ZeroVector;

    /** Spatialise incoming calls without losing distant party members. Own signals stay centred. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Signals")
    TObjectPtr<USoundAttenuation> SignalDirection;

    /** Balance for continuous ambience while reading or downed. Keep combat, directional cues and speech at their normal levels. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sound")
    TObjectPtr<USoundMix> ReadingMix;

    /** Independent of the temporary mix that ducks the wind when a menu opens. */
    UPROPERTY(EditAnywhere, Category = "Listening")
    TObjectPtr<USoundMix> PlayerMix;

    /** Key each channel by the matching volume field in the settings catalogue. */
    UPROPERTY(EditAnywhere, Category = "Listening")
    TMap<FName, FMythicListeningChannel> Channels;

    /** Sound per gesture. Choose one short UI recording for each action except Silent. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sound")
    TMap<EMythicInterfaceSound, TObjectPtr<USoundBase>> Cues;

    /** Shortest gap between movement cues in seconds. Raise to soften rapid scanning. */
    UPROPERTY(EditAnywhere, Category = "Sound", meta = (ClampMin = "0", Units = "s"))
    float MovementInterval = 0.f;

    /** Shortest trip in seconds with a separate arrival sound. Raise to keep quick trips to a single cue. */
    UPROPERTY(EditAnywhere, Category = "Sound", meta = (ClampMin = "0", Units = "s"))
    float ArrivalAfter = 0.65f;

    /** Quiet navigation for this many seconds after switching layers or hearing a result. */
    UPROPERTY(EditAnywhere, Category = "Sound", meta = (ClampMin = "0", Units = "s"))
    float RestoreInterval = 0.f;

    /** Fade in seconds after starting halfway through a gesture. Larger values round off the attack. */
    UPROPERTY(EditAnywhere, Category = "Sustained", meta = (ClampMin = "0", Units = "s"))
    float Attack = 0.f;

    /** Fade in seconds on letting go early. Raise for a gentler cancellation. */
    UPROPERTY(EditAnywhere, Category = "Sustained", meta = (ClampMin = "0", Units = "s"))
    float Release = 0.f;

    /** Length of the natural finish after the peak of each recording in seconds. Excluded from the progress rise. */
    UPROPERTY(EditAnywhere, Category = "Sustained", meta = (ClampMin = "0", Units = "s"))
    float Tail = 0.f;

    /** Slowest and fastest playback rates allowed to match a gesture. One plays at the recorded pitch. */
    UPROPERTY(EditAnywhere, Category = "Sustained")
    FVector2D RateRange = FVector2D::UnitVector;
};


/** The interaction states a component can be asked for. Not every component answers all of them. */
UENUM(BlueprintType)
enum class EMythicUIState : uint8 {
    Normal,
    Hovered,
    Pressed,
    Disabled,
    Selected
};

/**
 * One entry in the kit: a thing you are allowed to draw, and what it is for.
 *
 * Purpose is not decoration. A catalogue that lists a hundred materials and says nothing about when to
 * reach for each one gets ignored, and the next person authors a flat colour instead - which is how the
 * settings scroll bar ended up hand-painted while three scroll-thumb materials already existed.
 */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicUIComponent {
    GENERATED_BODY()

    /** Unique name in the kit, such as Journey.Create or Scroll.Thumb. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Component")
    FName Id;

    /** When to reach for this one, in a sentence. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Component", meta = (MultiLine = true))
    FText Purpose;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "States")
    TSoftObjectPtr<UMaterialInterface> Normal;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "States")
    TSoftObjectPtr<UMaterialInterface> Hovered;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "States")
    TSoftObjectPtr<UMaterialInterface> Pressed;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "States")
    TSoftObjectPtr<UMaterialInterface> Disabled;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "States")
    TSoftObjectPtr<UMaterialInterface> Selected;

    const TSoftObjectPtr<UMaterialInterface> &ForState(EMythicUIState State) const;
};

/**
 * The catalogue of everything the UI is allowed to draw.
 *
 * Generated from the material kit rather than typed by hand, so it cannot describe a kit that no longer
 * exists. Validation runs both ways: an entry pointing at missing art fails, and kit art that no entry
 * claims fails too - unclaimed art is how a second, undocumented style grows beside the first.
 */
UCLASS(BlueprintType)
class MYTHIC_API UMythicUIKit : public UPrimaryDataAsset {
    GENERATED_BODY()

public:
    /** Local feedback for all screens, menus, prompts and receipts. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kit")
    FMythicInterfaceAudio Audio;

    /** Seconds to bring up the travelling lights before loading. Raise for a gentler change. Zero starts loading immediately. */
    UPROPERTY(EditAnywhere, Category = "Journey", meta = (ClampMin = "0", Units = "s"))
    float DepartureSeconds = 0.25f;

    /** The highest unit that fits the quantity supplies its short label. Use {0} for the whole part. Larger positive keys delay shortening. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kit")
    TMap<int32, FText> StockUnits;

    /** One local wheel for signals, mixtures and rest. The HUD prepares it before play. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kit")
    TSubclassOf<UMythicGameplayWheel> GameplayWheelClass;

    /** The party's shared commands. Set one mark, label and quiet sound per intent. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kit")
    TMap<EMythicPingIntent, FMythicSignalArt> Signals;

    /** The Original choice keeps the authored colours. Alternatives start at setting value 1. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Signals")
    TArray<FMythicSignalPalette> SignalPalettes;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kit")
    TArray<FMythicUIComponent> Components;

    /** Painted regions for existing item and category icons. Unlisted icons use their original texture. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kit")
    TMap<TSoftObjectPtr<UTexture2D>, FSlateBrush> Illustrations;

    /** Paintings for named items that share their source texture with another member of the family. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kit")
    TMap<TSoftObjectPtr<UItemDefinition>, FSlateBrush> ItemPortraits;

    /** The same small impression accompanies a gain in the book and on the HUD. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kit", meta = (Categories = "Stat.Attribute"))
    TMap<FGameplayTag, FSlateBrush> StatMarks;

    /** Socket requirements and combinations use the family. A fitted stone keeps its full item name. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kit", meta = (Categories = "Itemization.Gem"))
    TMap<FGameplayTag, FMythicGemMark> SocketMarks;

    /** Localised names on item cards. Include types, socket families, qualities, stations, bait and requirements.
     * The closest named parent supplies the label for an unlisted variant. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kit")
    TMap<FGameplayTag, FText> ItemKinds;

    /** Folder the catalogue is generated from and validated against. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kit")
    FString KitFolder = TEXT("/Game/Mythic/UI/Globals/materials/kit");

    /** The kit named by Mythic UI Style settings, or null if none is configured. */
    static const UMythicUIKit *Get();

    const FMythicUIComponent *Find(FName Id) const;
    FText ItemLabel(FGameplayTag Tag) const;
    const FMythicGemMark *SocketMark(FGameplayTag Tag) const;

    /**
     * A brush for a catalogued component. Returns a drawing-nothing brush and warns when the id is
     * unknown, so a typo shows up as a missing element plus a log line rather than the engine grey plate.
     */
    UFUNCTION(BlueprintCallable, Category = "Mythic|UI")
    FSlateBrush MakeBrush(FName Id, EMythicUIState State = EMythicUIState::Normal,
                          FVector2D Size = FVector2D(8.0, 8.0)) const;

#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(FDataValidationContext &Context) const override;
#endif
};
