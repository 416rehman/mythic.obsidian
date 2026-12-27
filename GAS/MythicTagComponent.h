#pragma once

#include "Components/ActorComponent.h"
#include "GAS/MythicEffectContext.h"
#include "GameplayTagContainer.h"
#include "MythicTagComponent.generated.h"

class FMythicVitalSchedule;
class UMythicCombatComponent;
struct FMythicControlMagnitudes;
struct FMythicEffectSpec;

DECLARE_MULTICAST_DELEGATE_TwoParams(FMythicTagCountChanged, FGameplayTag /* Tag */, int32 /* Sources */);

/** One state a character is in, such as Dead, In Combat or Slowed. */
USTRUCT()
struct MYTHIC_API FMythicHeldTag {
    GENERATED_BODY()

    UPROPERTY()
    FGameplayTag Tag;

    /** How many effects and actions hold the tag. It ends with the last one. */
    UPROPERTY()
    int32 Sources = 0;

    /**
     * What the timed statuses behind the tag multiply to, read as a penalty and as a bonus. Negative when none sets a strength.
     * Sending the products keeps the traffic independent of the number of attackers.
     */
    UPROPERTY()
    float Reduction = -1.f;
    UPROPERTY()
    float Bonus = -1.f;

    bool operator==(const FGameplayTag &Other) const { return Tag == Other; }
    bool operator==(const FMythicHeldTag &) const = default;
};

/**
 * The states a player is in, read the same way on the server and by the player who owns the character. A tag stays while
 * anything holds it, and asking for a parent tag also finds its children. Other players never receive them.
 */
UCLASS()
class MYTHIC_API UMythicTagComponent : public UActorComponent {
    GENERATED_BODY()

public:
    UMythicTagComponent();

    static UMythicTagComponent *Find(const UMythicCombatComponent *Character);
    static UMythicTagComponent &Get(const UMythicCombatComponent &Character);
    static const FGameplayTagContainer &Read(const UMythicCombatComponent *Character);
    static bool Has(const UMythicCombatComponent *Character, const FGameplayTag &Tag) { return Read(Character).HasTag(Tag); }
    static int32 Count(const UMythicCombatComponent &Character, const FGameplayTag &Tag);

    /**
     * True while the character is in this state, such as GAS.State.InCombat or GAS.Debuff.Slowed. A parent tag is true while
     * any of its children is. Works on the server and for the player who owns the character, and is false for other players'
     * characters. Use it in animation, menus and checks before an action.
     */
    UFUNCTION(BlueprintPure, Category = "Mythic|State", meta = (DisplayName = "Has State"))
    static bool HasState(const UMythicCombatComponent *Character, FGameplayTag State) { return Has(Character, State); }

    /** Server only. Each Add needs its own Remove. */
    static void Add(UMythicCombatComponent &Character, const FGameplayTagContainer &Added);
    static void Remove(UMythicCombatComponent &Character, const FGameplayTagContainer &Removed);
    /** Server only. Holds the tag once, or ends it whatever holds it. */
    static void Set(UMythicCombatComponent &Character, const FGameplayTag &Tag, bool bHeld);

    /** The first source of the tag or one of its children arrived, or the last one left. */
    static FMythicTagCountChanged &OnHeld(UMythicCombatComponent &Character, const FGameplayTag &Tag);
    /** A source of the tag or one of its children arrived or left, or their strength changed. */
    static FMythicTagCountChanged &OnSources(UMythicCombatComponent &Character, const FGameplayTag &Tag);
    /** Any tag was gained or lost. */
    static FMythicTagCountChanged &OnAny(UMythicCombatComponent &Character);

    void ReadControl(const FGameplayTag &State, FMythicControlMagnitudes &Out) const;

    virtual void OnRegister() override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override;

private:
    friend class FMythicVitalSchedule;
    friend class UMythicCombatComponent;

    struct FWatch {
        FMythicTagCountChanged Held;
        FMythicTagCountChanged Sources;
    };
    struct FChange {
        FGameplayTag Tag;
        int32 Delta = 0;
    };
    struct FNotice {
        TSharedPtr<FWatch> Watch;
        FGameplayTag Tag;
        int32 Sources = 0;
        bool bHeldChanged = false;
    };

    int32 CountSources(const FGameplayTag &Tag) const;
    FWatch &Watch(const FGameplayTag &Tag);
    FChange Change(const FGameplayTag &Tag, int32 Delta);
    void ChangeAll(const FGameplayTagContainer &Changed, int32 Delta);
    /** Count a timed status group in or out. Zero reads the strength of the groups again. */
    void ChangeStatus(const FGameplayTagContainer &Granted, int32 Delta, const FMythicVitalSchedule &Schedule,
        const FMythicEffectSpec *Spec);
    void SetHeld(const FGameplayTag &Tag, bool bHeld);
    void Queue(TConstArrayView<FChange> Changes);
    void Notify();

    UFUNCTION()
    void OnRep_Held(const TArray<FMythicHeldTag> &Previous);

    UPROPERTY(Transient, ReplicatedUsing = OnRep_Held)
    TArray<FMythicHeldTag> Held;

    UPROPERTY(Transient)
    TObjectPtr<UMythicCombatComponent> System;

    FGameplayTagContainer Tags;
    TMap<FGameplayTag, TSharedPtr<FWatch>> Watches;
    FMythicTagCountChanged AnyHeld;
    TArray<FNotice> Notices;
    bool bNotifying = false;
};
