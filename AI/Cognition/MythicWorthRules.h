#pragma once

#include "CoreMinimal.h"
#include "World/Entity/MythicEntityId.h"
#include "World/LivingWorld/LivingWorldTypes.h"

class UItemDefinition;
class UMythicLivingWorldSubsystem;
enum class EMythicSchedulePhase : uint8;
struct FMassEntityView;
struct FMythicActionEffect;
struct FMythicBelief;
struct FMythicCarriedStack;
struct FMythicErrandTuning;
struct FMythicItemBenefit;
struct FMythicNeededGoods;
struct FMythicOwner;
struct FMythicWant;

/** Goods that an NPC can hand in to its settlement. */
struct FMythicSpareGoods {
    int32 Stack = INDEX_NONE;
    int32 Count = 0;
    EMythicResourceType Reserve = EMythicResourceType::COUNT;
};

/**
 * What goods and actions are worth to one NPC at this moment, on the same scale from zero to one as its other desires. It
 * reads what a thing does and what the NPC lacks, so a new item or action needs no entry here.
 */
class MYTHIC_API FMythicWorthRules {
public:
    /** Whose goods they are and where they lie. */
    struct FSource {
        /** Property of the NPC's own faction, which is there to be used and not to be sold. */
        bool bOurs = false;
        bool bStored = false;
        bool bLater = false;
        /** True for goods that have to be paid for, so nobody takes more than they need. */
        bool bForSale = false;
    };

    /** Nothing for somebody who is not a living NPC with a body in the world. */
    static TOptional<FMythicWorthRules> Read(UMythicLivingWorldSubsystem& Living, const FMythicEntityId& Id);

    /** The most that food or a cure can be worth to the NPC now. It reads far less than the rest. */
    static float FindNeed(const UMythicLivingWorldSubsystem& Living, const FMassEntityView& View, const FMythicEntityId& Id, double Now);

    /** What an effect is worth in this part of the day. */
    float Weigh(const FMythicActionEffect& Effect, EMythicSchedulePhase Phase) const;
    /** The reluctance to wrong whoever owns it. */
    float WeighWrong(const FMythicActionEffect& Effect) const;
    /** What the NPC gives up for an effect: its coins, and food or cures that it would have to do without. */
    float WeighLoss(const FMythicActionEffect& Effect, TConstArrayView<FMythicNeededGoods> Needs, TConstArrayView<FMythicCarriedStack> Carried) const;
    float Weigh(const UItemDefinition& Goods, int32 Count, const FSource& Source) const;
    /** What using up one unit does for the body. */
    float WeighUse(const FMythicItemBenefit& Use) const;
    /** True when the NPC would use them up, rather than keep, sell or wear them. */
    bool IsForUse(const UItemDefinition& Goods, const FSource& Source) const;
    /** How many units the NPC wants, up to Available. */
    int32 CountWanted(const UItemDefinition& Goods, int32 Available, const FSource& Source) const;
    /** What the settlement needs more than the NPC does. Gear, food for a full meal and what is kept for a goal stay in the pack. */
    TArray<FMythicSpareGoods> FindSpare(TConstArrayView<FMythicCarriedStack> Carried, TArray<FMythicWant> Wants) const;

    /** True for property of the NPC, of whoever it travels with and of its own faction. */
    bool Shares(const FMythicOwner& Owner) const;
    /** Share of the combined strength that somebody else has, from zero to one. One means that a fight is hopeless. With
     * bWithWeapon, somebody unarmed counts as if they had found a weapon first. */
    float FindRisk(const FMythicEntityId& Other, bool bWithWeapon) const;
    /** The same between any two, players included. */
    static float FindRisk(UMythicLivingWorldSubsystem& Living, const FMythicEntityId& Who, const FMythicEntityId& Other, bool bWithWeapon = false);

    /** True while the NPC fights or runs away. Then only cures, gear and helping others are worth anything. */
    bool IsThreatened() const { return bThreatened; }
    /** The state and traits that everything is weighed with, for a debugging view. */
    FString Describe() const;

private:
    /** What one kind of goods is worth for each reason that does not depend on where they lie. */
    struct FGoodsWorth {
        float Use = 0.f;
        float Wear = 0.f;
        float Want = 0.f;
        float Supply = 0.f;
    };

    FMythicWorthRules(UMythicLivingWorldSubsystem& InLiving, const FMythicEntityId& InId);
    const FGoodsWorth& Judge(const UItemDefinition& Goods) const;

    void ReadShortage(const FMassEntityView& View);
    const FMythicWant* FindWant(const UItemDefinition& Goods) const;
    float WeighCoins(int32 Coins, float Weight) const;
    /** What something that fills a need of the body is worth. Missing and Gives are in the same units. */
    float WeighFill(float Need, float Missing, float Gives) const;
    float WeighHelp(const FMythicEntityId& Other) const;
    /** What the NPC gets out of words and gestures: company, somebody dear who feels better, or an old score settled. */
    float WeighManners(const FMythicActionEffect& Effect, EMythicSchedulePhase Phase) const;
    /** What the NPC makes of Other, from -1 to 1. */
    float ReadRegard(const FMythicEntityId& Other) const;
    /** What reading something is worth: news to the curious, and comfort to somebody at the grave of a person they miss. */
    float WeighLesson(const FMythicBelief& Lesson) const;

    UMythicLivingWorldSubsystem& Living;
    const FMythicErrandTuning& Tuning;
    FMythicEntityId Id;
    FMythicFactionId Faction;
    /** From zero to one. */
    float Hunger = 0.f;
    float Injury = 0.f;
    float MissingNourishment = 0.f;
    float MissingHealth = 0.f;
    float MaxHealth = 0.f;
    float Greed = 0.f;
    float Kindness = 0.f;
    float Courage = 0.f;
    float Temper = 0.f;
    float Humility = 0.f;
    /** The wish to gather others when something is wrong. */
    float Company = 0.f;
    /** The risk of the fight that the NPC is in or runs from. Zero in peace, and one when it cannot tell what it runs from. */
    float Danger = 0.f;
    bool bThreatened = false;
    /** How far each reserve of the settlement is below what people want it to hold, from zero to one. */
    float Shortage[ResourceTypeCount] = {};
    /** True for somebody whose work is not fighting. */
    bool bLabors = false;
    /** True during the working hours of a resident who does. */
    bool bSupplies = false;
    /** True for somebody who goes hungry because a famine stops the meals at home. */
    bool bStarves = false;
    /** The same goods lie in many places, so each kind is judged once. */
    mutable TMap<const UItemDefinition*, FGoodsWorth> Judged;
    /** Everything that can be done with one person comes in a row, so the last answer is kept. */
    mutable TPair<FMythicEntityId, float> Regarded;
};
