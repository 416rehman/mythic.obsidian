#pragma once

#include "AttributeSet.h"
#include "Components/ActorComponent.h"
#include "MythicStatComponent.generated.h"

class UAbilitySystemComponent;

/** One stat as the server worked it out. */
USTRUCT()
struct MYTHIC_API FMythicStatValue {
    GENERATED_BODY()

    /** With rewards, gear and temporary bonuses. */
    UPROPERTY()
    float Value = 0.f;

    /** With rewards, before gear and temporary bonuses. */
    UPROPERTY()
    float BeforeGear = 0.f;

    /** With rewards and gear, before temporary bonuses. */
    UPROPERTY()
    float WithGear = 0.f;

    bool operator==(const FMythicStatValue &) const = default;
};

DECLARE_MULTICAST_DELEGATE_ThreeParams(FMythicStatChanged, const FGameplayAttribute & /* Stat */, float /* Before */, float /* After */);

/** A player's stats, read the same way on the server and by the player who owns them. Other players never receive them. */
UCLASS()
class MYTHIC_API UMythicStatComponent : public UActorComponent {
    GENERATED_BODY()

public:
    UMythicStatComponent();

    static UMythicStatComponent *Find(const UAbilitySystemComponent *Character);

    /** The character's stat with every bonus counted, or Missing when the character does not have it. */
    static float Read(const UAbilitySystemComponent *Character, const FGameplayAttribute &Stat, float Missing = 0.f);

    /**
     * Reads a character's current stat with rewards, gear and temporary bonuses included. Works on the server and for the player
     * who owns the character. Returns 0 for a stat the character does not have. Use it in stat summaries, menus and ability costs.
     */
    UFUNCTION(BlueprintPure, Category = "Mythic|Stats", meta = (DisplayName = "Get Stat"))
    static float GetStat(const UAbilitySystemComponent *Character, FGameplayAttribute Stat);

    /** Null until the server's numbers arrive, and for a stat no player has. */
    const FMythicStatValue *Find(const FGameplayAttribute &Stat) const;

    /** A bonus can move between gear and temporary effects, so Before and After can match. */
    FMythicStatChanged OnStatChanged;

    void Publish(const FGameplayAttribute &Stat, const FMythicStatValue &Next);

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override;

private:
    UFUNCTION()
    void OnRep_Stats(const TArray<FMythicStatValue> &Previous);

    /** In the order every machine derives from the stat classes, so a change sends numbers and no names. */
    UPROPERTY(Transient, ReplicatedUsing = OnRep_Stats)
    TArray<FMythicStatValue> Stats;
};
