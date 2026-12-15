#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "World/Camping/MythicCampsiteCore.h"
#include "World/GameDirector/MythicDirectorPacing.h"
#include "World/LivingWorld/Acquaintance/MythicMourningRules.h"
#include "World/LivingWorld/Bounty/MythicBountyRules.h"
#include "World/LivingWorld/EmergentQuests/MythicApexHuntRules.h"
#include "World/LivingWorld/Pressure/MythicRegionalPressureRules.h"
#include "World/Hunting/MythicSpoorRules.h"
#include "Settings/MythicClockSettings.h"
#include "MythicDirectorSettings.generated.h"

class UObjectiveDefinition;

UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Mythic Director"))
class MYTHIC_API UMythicDirectorSettings : public UDeveloperSettings {
    GENERATED_BODY()

public:
    static const UMythicDirectorSettings &Get() { return *GetDefault<UMythicDirectorSettings>(); }

    /** Clock row for server pacing. Choose a shorter interval for faster encounter reactions or a longer one to reduce sampling work. The interval in seconds must fit the memory window. */
    UPROPERTY(Config, EditAnywhere, Category = "Pacing")
    FName PacingCadenceId;

    const FMythicCadence *PacingCadence() const {
        const auto *Clock = GetDefault<UMythicClockSettings>();
        const int32 Index = Clock->FindCadence(PacingCadenceId);
        return Clock->Cadences.IsValidIndex(Index) ? &Clock->Cadences[Index] : nullptr;
    }

    /** Seconds of recent damage, downs and kills to consider, above zero. Raise to remember earlier fights or lower to let their effect fade sooner. */
    UPROPERTY(Config, EditAnywhere, Category = "Pacing", meta = (Units = "s", ClampMin = "0"))
    float PacingWindowSeconds;

    /** Party intensity, recovery and phase times. Raise pressure weights or dwell times to prolong busy phases and lower them for earlier relief. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Pacing")
    FMythicDirectorConfig Pacing;

    /** Enable standing checks for encounter templates that name a reputation band. Disable to let any reputation qualify. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Encounters")
    bool bReputationEncountersEnabled;

    /** Enable bounty hunters for players who reach the first pursuit tier. Disable to stop dispatch without changing faction standing. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Pursuit")
    bool bEnableBountyHunters;

    /** Bounty checks use the pursuit tier and Director pacing. Raise the thresholds for fewer hunts or lower them to send hunters sooner. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Pursuit", meta = (EditCondition = "bEnableBountyHunters"))
    FMythicBountyConfig BountyHunters;

    /** Enable retaliation after a notable NPC death. Disable to leave mourning and the death record intact without dispatching pursuers. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Pursuit")
    bool bEnableAvengers;

    /** Retaliation chance and limits. Raise the chance for more vengeance after notable deaths or lower it for fewer pursuits. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Pursuit", meta = (EditCondition = "bEnableAvengers"))
    FMythicAvengerConfig Avengers;

    /** Enable nearby camp ambushes and merchant visits. Disable to retain camp comfort and sleep without rolling these events. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Camps")
    bool bEnableCampEvents;

    /** Camp events use local danger and party proximity. Raise their chances for more visitors or lower them for quieter nights. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Camps", meta = (EditCondition = "bEnableCampEvents"))
    FMythicCampEventConfig CampEvents;

    /** Enable raids when mature crops attract enough pressure. Disable to keep regional pressure active without sending raiders. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Raids")
    bool bEnableFarmRaids;

    /** Farm raid gates and consequences. Raise the threshold to protect more plots or lower it for earlier warnings. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Raids", meta = (EditCondition = "bEnableFarmRaids"))
    FMythicFarmRaidConfig FarmRaids;

    /** Reserve homestead retaliation for worlds permitting raids. No homestead targets are dispatched until their encounter rules are authored. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Raids")
    bool bEnableHomesteadRaids;

    /** Enable hunt offers for known species with low hunting pressure. Disable to continue recording kills without making offers. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Hunting")
    bool bEnableApexHunts;

    /** Hunt availability and kill pressure. Raise pressure per kill to close local offers faster or lower it for longer hunting seasons. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Hunting")
    FMythicApexHuntConfig ApexHunts;

    /** Spoor trail lifetime, rain washout multiplier, staleness floor, node stride, heading jitter, and per-region node caps used by apex hunts. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Hunting")
    FMythicSpoorConfig Spoor;

    /** Maximum concurrent world encounters overseen by EncounterDirector at once, 1 to 20. Raise for denser world crises or lower to cap concurrent scripted beats. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Encounters", meta = (ClampMin = "1", ClampMax = "20"))
    int32 MaxActiveEncounters = 10;

    /** Pursuit or visit lifetime in world seconds, above zero. Longer keeps a party in play and occupies one encounter slot longer. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Encounters", meta = (ClampMin = "1"))
    float DispatchLifetime;

    /** Distance from the fire in cm, above zero. Raise for a longer approach or lower to bring visiting merchants closer to camp. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Encounters", meta = (ClampMin = "1"))
    float MerchantArrivalDistance;

    /** Optional quest objective offered when a player clears an encounter. Clear to disable post-encounter objective prompts. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Encounters")
    TSoftObjectPtr<UObjectiveDefinition> EncounterClearObjective;
};
