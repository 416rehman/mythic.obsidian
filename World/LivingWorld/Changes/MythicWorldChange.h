#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "StructUtils/InstancedStruct.h"
#include "World/Entity/MythicEntityId.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "MythicWorldChange.generated.h"

class UMythicLivingWorldSubsystem;

/** Who changed the world, by which act, where and on whose behalf. */
struct FMythicWorldCause {
    FMythicEntityId Who;
    FGameplayTag Act;
    /** The faction that asked for it, such as the giver of a quest. */
    FMythicFactionId Giver;
    FVector Place = FVector::ZeroVector;
};

UENUM(BlueprintType)
enum class EMythicSidePick : uint8 {
    /** The faction that gave the quest or whose person is talking. */
    Giver,
    /** Whoever holds the land where it happens. */
    Ruler,
    /** One faction by name. */
    Named
};

/** The faction that a change is about. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicSide {
    GENERATED_BODY()

    /** Giver follows whoever gave the quest, Ruler follows whoever holds the land at that moment, and Named is always the same faction. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "World Change")
    EMythicSidePick Who = EMythicSidePick::Giver;

    /** The faction to change when Who is Named. A faction that has fallen by then is left alone. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "World Change", meta = (Categories = "Faction", EditCondition = "Who == EMythicSidePick::Named", EditConditionHides))
    FGameplayTag Faction;

    FMythicFactionId Find(const UMythicLivingWorldSubsystem &Living, const FMythicWorldCause &Cause) const;
};

/** One thing that a deed changes about the world. Each kind hands its change to the system that owns the number. */
USTRUCT()
struct MYTHIC_API FMythicWorldChange {
    GENERATED_BODY()

    virtual ~FMythicWorldChange() = default;

    /** SERVER: true when something changed. */
    virtual bool Apply(UMythicLivingWorldSubsystem &Living, const FMythicWorldCause &Cause) const { return false; }
    virtual FString Describe(const UMythicLivingWorldSubsystem &Living, const FMythicWorldCause &Cause) const { return FString(); }
    /** What is wrong with the row, or empty. */
    virtual FString FindMistake() const { return FString(); }
};

/** Adds goods or coins to a faction's stores, or takes them away. */
USTRUCT(BlueprintType, meta = (DisplayName = "Stores"))
struct MYTHIC_API FMythicStoresChange : public FMythicWorldChange {
    GENERATED_BODY()

    /** The faction whose stores change. One without an economy has none, so nothing happens. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "World Change")
    FMythicSide Side;

    /** Food feeds its people, Materials become Arms, Arms keep its soldiers, and Wealth pays for goods and rewards. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "World Change")
    EMythicResourceType Resource = EMythicResourceType::Food;

    /** Units of the stores, which run from zero to Max Reserve. Below zero takes away, down to what is there. A large amount arrives over several steps of the simulation. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "World Change")
    float Amount = 0.f;

    virtual bool Apply(UMythicLivingWorldSubsystem &Living, const FMythicWorldCause &Cause) const override;
    virtual FString Describe(const UMythicLivingWorldSubsystem &Living, const FMythicWorldCause &Cause) const override;
    virtual FString FindMistake() const override;
};

/** A favour or an insult between two factions. Everybody hears of it, and it wears off with time. */
USTRUCT(BlueprintType, meta = (DisplayName = "Relations"))
struct MYTHIC_API FMythicRelationsChange : public FMythicWorldChange {
    GENERATED_BODY()

    /** One of the two factions. The order makes no difference. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "World Change")
    FMythicSide Side;

    /** The faction on the other side. Naming the same one twice does nothing. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "World Change")
    FMythicSide Other;

    /** From -1 for a deadly insult to 1 for a great favour. Favor Weight under Diplomacy says how far that moves the two, and Favor Half Life Seconds for how long. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "World Change", meta = (ClampMin = "-1", ClampMax = "1"))
    float Favor = 0.f;

    virtual bool Apply(UMythicLivingWorldSubsystem &Living, const FMythicWorldCause &Cause) const override;
    virtual FString Describe(const UMythicLivingWorldSubsystem &Living, const FMythicWorldCause &Cause) const override;
    virtual FString FindMistake() const override;
};

/** What a faction thinks of whoever did it. */
USTRUCT(BlueprintType, meta = (DisplayName = "Standing"))
struct MYTHIC_API FMythicStandingChange : public FMythicWorldChange {
    GENERATED_BODY()

    /** The faction that remembers the deed, and treats whoever did it accordingly. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "World Change")
    FMythicSide Side;

    /** Points on the scale of the standing words in Mythic Relations and Law. Friends and enemies of the faction follow by their Standing Spill. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "World Change")
    float Standing = 0.f;

    virtual bool Apply(UMythicLivingWorldSubsystem &Living, const FMythicWorldCause &Cause) const override;
    virtual FString Describe(const UMythicLivingWorldSubsystem &Living, const FMythicWorldCause &Cause) const override;
    virtual FString FindMistake() const override;
};

/** How strongly a faction holds the land around the place. */
USTRUCT(BlueprintType, meta = (DisplayName = "Influence"))
struct MYTHIC_API FMythicInfluenceChange : public FMythicWorldChange {
    GENERATED_BODY()

    /** The faction that gains hold of the land or loses it. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "World Change")
    FMythicSide Side;

    /** Share of the hold on each cell, from -1 to 1. Enough of it flips the cell, and enough cells take a town. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "World Change", meta = (ClampMin = "-1", ClampMax = "1"))
    float Influence = 0.f;

    /** Cells in every direction around the place, from zero for the cell alone. Raise it to move a border instead of a spot. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "World Change", meta = (ClampMin = "0", ClampMax = "16"))
    int32 Reach = 1;

    virtual bool Apply(UMythicLivingWorldSubsystem &Living, const FMythicWorldCause &Cause) const override;
    virtual FString Describe(const UMythicLivingWorldSubsystem &Living, const FMythicWorldCause &Cause) const override;
    virtual FString FindMistake() const override;
};

/** Hands a town to another faction, with everything a conquest does to its people. */
USTRUCT(BlueprintType, meta = (DisplayName = "Town"))
struct MYTHIC_API FMythicTownChange : public FMythicWorldChange {
    GENERATED_BODY()

    /** Tag of the town. Leave it empty for the town where it happens. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "World Change", meta = (Categories = "Settlement"))
    FGameplayTag Town;

    /** The faction that governs it from then on. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "World Change")
    FMythicSide NewRuler;

    virtual bool Apply(UMythicLivingWorldSubsystem &Living, const FMythicWorldCause &Cause) const override;
    virtual FString Describe(const UMythicLivingWorldSubsystem &Living, const FMythicWorldCause &Cause) const override;
    virtual FString FindMistake() const override;
};

/** Raises or clears a fact about the whole world that encounters, schemes and stories can wait for. */
USTRUCT(BlueprintType, meta = (DisplayName = "World flag"))
struct MYTHIC_API FMythicFlagChange : public FMythicWorldChange {
    GENERATED_BODY()

    /** The fact. It holds for every player and is saved with the world. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "World Change", meta = (Categories = "World.Flag"))
    FGameplayTag Flag;

    /** Set it to say that the fact no longer holds. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "World Change")
    bool bClear = false;

    virtual bool Apply(UMythicLivingWorldSubsystem &Living, const FMythicWorldCause &Cause) const override;
    virtual FString Describe(const UMythicLivingWorldSubsystem &Living, const FMythicWorldCause &Cause) const override;
    virtual FString FindMistake() const override;
};

/** Writes an event into the World Record, for NPCs to talk about and other systems to answer. */
USTRUCT(BlueprintType, meta = (DisplayName = "News"))
struct MYTHIC_API FMythicNewsChange : public FMythicWorldChange {
    GENERATED_BODY()

    /** What happened. Its row in Mythic World Record says how far the news carries. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "World Change", meta = (Categories = "LivingWorld.Event,World.Event"))
    FGameplayTag Event;

    /** The faction that it happened to. Talk about the news names it. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "World Change")
    FMythicSide Side;

    /** From 0 for gossip to 1 for something the whole island hears about. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "World Change", meta = (ClampMin = "0", ClampMax = "1"))
    float Significance = 0.5f;

    virtual bool Apply(UMythicLivingWorldSubsystem &Living, const FMythicWorldCause &Cause) const override;
    virtual FString Describe(const UMythicLivingWorldSubsystem &Living, const FMythicWorldCause &Cause) const override;
    virtual FString FindMistake() const override;
};

using FMythicWorldChangeRow = TInstancedStruct<FMythicWorldChange>;

/** One change that took effect, for the console and the debugger. */
struct FMythicWorldChangeNote {
    double Time = 0.;
    FMythicWorldCause Cause;
    FMythicWorldChangeRow Row;

    FString Describe(const UMythicLivingWorldSubsystem &Living) const;
};
