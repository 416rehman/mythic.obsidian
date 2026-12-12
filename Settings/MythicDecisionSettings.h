#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "MythicDecisionSettings.generated.h"

UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Mythic Decision"))
class MYTHIC_API UMythicDecisionSettings : public UDeveloperSettings {
    GENERATED_BODY()

public:
    /** Friendship required for recruitment, from 0 to 1. Raise to require a closer bond or lower to let weaker friendships count. */
    UPROPERTY(Config, EditAnywhere, Category = "Recruitment", meta = (ClampMin = "0", ClampMax = "1"))
    float JoinFriendshipThreshold;

    /** Weakest bond that qualifies for recruitment, from 0 to 1. Raise to exclude distant contacts or lower to retain old debts. */
    UPROPERTY(Config, EditAnywhere, Category = "Recruitment", meta = (ClampMin = "0", ClampMax = "1"))
    float JoinMinimumStrength;

    /** Recruitment score for a life debt, zero or higher. Raise to encourage repayment or lower to favour independent action. */
    UPROPERTY(Config, EditAnywhere, Category = "Recruitment", meta = (ClampMin = "0"))
    float DebtUtility;

    /** Recruitment score per point of friendship, zero or higher. Raise to favour loyal friends or lower to reduce their advantage. */
    UPROPERTY(Config, EditAnywhere, Category = "Recruitment", meta = (ClampMin = "0"))
    float FriendUtility;

    /** Maximum controlled cells for a displaced faction, zero or higher. Raise to include larger holdings or lower to limit the recruitment bonus. */
    UPROPERTY(Config, EditAnywhere, Category = "Recruitment", meta = (ClampMin = "0"))
    int32 FewCells;

    /** Recruitment bonus in score points for displaced factions, zero or higher. Raise to encourage joining or lower to retain allegiance. */
    UPROPERTY(Config, EditAnywhere, Category = "Recruitment", meta = (ClampMin = "0"))
    float DisplacedUtility;

    /** Population below which a faction is small, zero or more NPCs. Raise to include more factions or lower to restrict recruitment. */
    UPROPERTY(Config, EditAnywhere, Category = "Recruitment", meta = (ClampMin = "0"))
    int32 FewMembers;

    /** Recruitment bonus in points for a small faction, zero or higher. Raise to encourage joining or lower for stronger allegiance. */
    UPROPERTY(Config, EditAnywhere, Category = "Recruitment", meta = (ClampMin = "0"))
    float SmallFactionUtility;

    /** Recruitment points per unit of threat or grief, zero or higher. Raise to seek company sooner or lower to resist pressure. */
    UPROPERTY(Config, EditAnywhere, Category = "Recruitment", meta = (ClampMin = "0"))
    float PressureUtility;

    /** Maximum recruitment points from pressure, zero or higher. Raise to allow larger swings or lower to limit the effect of combat. */
    UPROPERTY(Config, EditAnywhere, Category = "Recruitment", meta = (ClampMin = "0"))
    float PressureLimit;

    /** Recruitment multiplier before personality, zero or higher. Raise to favour joining or lower to rely more on personality. */
    UPROPERTY(Config, EditAnywhere, Category = "Recruitment", meta = (ClampMin = "0"))
    float BaseAffinity;

    /** Recruitment multiplier per unit of tending preference, zero or higher. Raise to attract carers or lower for less influence. */
    UPROPERTY(Config, EditAnywhere, Category = "Recruitment", meta = (ClampMin = "0"))
    float TendAffinity;

    /** Recruitment multiplier per unit of rally preference, zero or higher. Raise to attract leaders or lower for less influence. */
    UPROPERTY(Config, EditAnywhere, Category = "Recruitment", meta = (ClampMin = "0"))
    float RallyAffinity;

    /** Fraction of flight utility lost per unit of fight preference, from 0 to 1. Raise to stand longer or lower to flee sooner. */
    UPROPERTY(Config, EditAnywhere, Category = "Flight", meta = (ClampMin = "0", ClampMax = "1"))
    float FightSuppression;

    /** Flight score per weighted threat, zero or higher. Raise to flee sooner or lower to stay longer. */
    UPROPERTY(Config, EditAnywhere, Category = "Flight", meta = (ClampMin = "0"))
    float ThreatFlightScale;

    /** Fraction of flight score kept when protecting a close contact, from 0 to 1. Raise to favour escape or lower to favour protection. */
    UPROPERTY(Config, EditAnywhere, Category = "Flight", meta = (ClampMin = "0", ClampMax = "1"))
    float ProtectFlightScale;

    virtual FName GetCategoryName() const override { return FName("Game"); }
};
