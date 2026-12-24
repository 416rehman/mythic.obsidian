#pragma once

#include "Itemization/Inventory/ItemDefinition.h"
#include "MythicWorldItemConfig.generated.h"

class UMythicEntityIdentityDefinition;
class UNiagaraSystem;
class USoundAttenuation;
class USoundBase;

/** How one rarity stands out on the ground. */
USTRUCT()
struct FMythicWorldItemRarity {
    GENERATED_BODY()

    /** Color of the glow. Brighter colors show from farther away. Keep it close to the color the item windows use. */
    UPROPERTY(EditAnywhere, Category = "World Items")
    FLinearColor Glow = FLinearColor::Black;

    /** Height of the light beam as a multiple of the one in the effect, from 0 up. Raise it for rarer loot so players
     * notice it first. Zero leaves only the glow on the ground. */
    UPROPERTY(EditAnywhere, Category = "World Items", meta = (ClampMin = "0.0"))
    float BeamHeight = 0.f;

    /** Extra landing sound, played with the common one. Clear it to add nothing. */
    UPROPERTY(EditAnywhere, Category = "World Items")
    TSoftObjectPtr<USoundBase> LandingSound;
};

/** How items land, look and sound when they lie on the ground. */
USTRUCT()
struct FMythicWorldItemConfig {
    GENERATED_BODY()

    /** What an item on the ground is to players and to the Living World. Choose an identity of the World Object kind.
     * Without one, nothing can be dropped. */
    UPROPERTY(EditAnywhere, Category = "World Items")
    TSoftObjectPtr<UMythicEntityIdentityDefinition> Identity;

    /** Height of the name and the prompt above the ground, in centimeters from 1 up. Raise it when names sink into tall
     * items. Players must see this point to pick the item up. */
    UPROPERTY(EditAnywhere, Category = "World Items", meta = (ClampMin = "1.0", Units = "cm"))
    float PromptHeight = 0.f;

    /** Farthest distance an item lands from where it was dropped, in centimeters from 0 up. It never lands behind a wall.
     * Raise it to spread out loot. Zero drops items straight down. */
    UPROPERTY(EditAnywhere, Category = "World Items", meta = (ClampMin = "0.0", Units = "cm"))
    float ThrowDistance = 0.f;

    /** Seconds that a dropped item is in the air, above 0. Raise it for a slower throw. Players who walk over
     * the item take it only after it lands. */
    UPROPERTY(EditAnywhere, Category = "World Items", meta = (ClampMin = "0.05", Units = "s"))
    float ThrowSeconds = 0.f;

    /** How far a throw rises above the straight line to its landing place, in centimeters from 0 up. Raise it for a
     * higher arc. Zero slides the item to its place. */
    UPROPERTY(EditAnywhere, Category = "World Items", meta = (ClampMin = "0.0", Units = "cm"))
    float ThrowHeight = 0.f;

    /** Distance from a player's feet at which coins and materials are taken without a key press, in centimeters above 0.
     * Raise it so players can pass farther away. Weapons and other single items always wait for the key. */
    UPROPERTY(EditAnywhere, Category = "World Items", meta = (ClampMin = "1.0", Units = "cm"))
    float WalkOverReach = 0.f;

    /** Name of the Clock cadence that looks for items under each player's feet. The cadence is in the Clock settings. */
    UPROPERTY(EditAnywhere, Category = "World Items")
    FName WalkOverCadence;

    /** How many times taller than its narrowest side a mesh may be and still stand upright, from 1 up. A mesh above this
     * lies on its broad side, as an axe does. Raise it to keep more items upright. */
    UPROPERTY(EditAnywhere, Category = "World Items", meta = (ClampMin = "1.0"))
    float UprightRatio = 0.f;

    /** Effect that draws the glow of every nearby item at once. It reads the user arrays Places, Colors and Heights, with
     * one entry for each item. Clear it for no glow. */
    UPROPERTY(EditAnywhere, Category = "World Items")
    TSoftObjectPtr<UNiagaraSystem> Glow;

    /** Farthest distance in centimeters at which an item glows for a player, from 0 up. Raise it so loot shows from
     * farther away at a higher rendering cost. Zero turns the glow off. */
    UPROPERTY(EditAnywhere, Category = "World Items", meta = (ClampMin = "0.0", Units = "cm"))
    float GlowDistance = 0.f;

    /** Seconds between two checks of which items are close enough to glow, from 0 up. Raise it to save time on the CPU.
     * The glow of a nearby item then starts later. */
    UPROPERTY(EditAnywhere, Category = "World Items", meta = (ClampMin = "0.0", Units = "s"))
    float GlowInterval = 0.f;

    /** Glow and sound of each rarity. A rarity without an entry lies there with no glow. */
    UPROPERTY(EditAnywhere, Category = "World Items")
    TMap<TEnumAsByte<EItemRarity>, FMythicWorldItemRarity> Rarities;

    /** Sound of any item landing on the ground near a player. Clear it for a silent landing. */
    UPROPERTY(EditAnywhere, Category = "World Items")
    TSoftObjectPtr<USoundBase> LandingSound;

    /** How the landing sounds fade with distance from the player's ears. Clear it to use the settings in each sound. */
    UPROPERTY(EditAnywhere, Category = "World Items")
    TSoftObjectPtr<USoundAttenuation> SoundAttenuation;

    /** Sound for the player who picks an item up. Nobody else hears it. Clear it for silence. */
    UPROPERTY(EditAnywhere, Category = "World Items")
    TSoftObjectPtr<USoundBase> PickupSound;

    /** Sounds for the player who dismantles an item, one of them each time. The same one never plays twice in a row
     * unless it is the only one. Leave the list empty for silence. */
    UPROPERTY(EditAnywhere, Category = "World Items")
    TArray<TSoftObjectPtr<USoundBase>> DismantleSounds;
};
