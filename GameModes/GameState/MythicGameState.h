
#pragma once

#include "CoreMinimal.h"
#include "ModularGameState.h"
#include "Containers/ArrayView.h"
#include "GameplayTagContainer.h"
#include "GameModes/GameState/MythicSessionRuleValues.h"
#include "GameModes/GameState/MythicWorldTier.h"
#include "World/Harvesting/MythicHarvestReplicationTypes.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "MythicGameState.generated.h"

class AMythicLivingWorldReplicator;
class AMythicPOIReplicator;
class AMythicPlayerState;
class URewardManager;
class UMythicHarvestWorldSubsystem;

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FMythicOnLivingWorldProxiesChanged);
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FMythicOnPOIsChanged);

DECLARE_MULTICAST_DELEGATE(FMythicRosterChanged);
DECLARE_MULTICAST_DELEGATE_ThreeParams(FMythicSessionRuleChangedNative, FGameplayTag /*Rule*/, float /*OldValue*/, float /*NewValue*/);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FMythicSessionRuleChanged, FGameplayTag, Rule, float, NewValue);

#if WITH_DEV_AUTOMATION_TESTS
namespace MythicSessionFixture { struct FNetworkFrame; }
#endif

UCLASS(Config = Game, Abstract, Blueprintable, BlueprintType)
class MYTHIC_API AMythicGameState : public AGameStateBase {
    GENERATED_BODY()

    friend class UMythicHarvestWorldSubsystem;
#if WITH_DEV_AUTOMATION_TESTS
    friend class FMythicClockServerTimeFilterTest;
    friend class FMythicHarvestPresentationStreamRestoreTest;
    friend struct MythicSessionFixture::FNetworkFrame;
#endif

    /**
     * Always-relevant coordinator for one opaque client harvest-presentation stream.
     * It contains no destroyed-node state and is deliberately unrelated to the authority-only durable WorldEpoch.
     */
    UPROPERTY(ReplicatedUsing = OnRep_HarvestPresentationStreamToken)
    FMythicHarvestPresentationStreamToken HarvestPresentationStreamToken;

    /** Activates a received presentation stream only through the client harvest subsystem's reset/replay barrier. */
    UFUNCTION()
    void OnRep_HarvestPresentationStreamToken();

    /** Returns whether authority can publish this same or strictly newer token without stream regression. */
    bool CanSetHarvestPresentationStreamToken(
        const FMythicHarvestPresentationStreamToken &Token) const;

    /** Publishes an opaque stream token from the sole authority harvest subsystem and forces a GameState update. */
    bool SetHarvestPresentationStreamToken(
        const FMythicHarvestPresentationStreamToken &Token);

    friend class AMythicLivingWorldReplicator;
    TWeakObjectPtr<AMythicLivingWorldReplicator> LivingProjection;

    friend class AMythicPOIReplicator;
    TWeakObjectPtr<AMythicPOIReplicator> POIProjection;

    friend class UMythicClockSubsystem;
    void PublishClock(const FMythicClockAnchor &Anchor);

    UPROPERTY(ReplicatedUsing = OnRep_ClockAnchor)
    FMythicClockAnchor ClockAnchor;

    UFUNCTION()
    void OnRep_ClockAnchor();

protected:
    /** How each world tier changes enemies and rewards. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic | World Tier")
    FMythicWorldTierCurves WorldTierCurves;

    FMythicWorldTierRates WorldTierRates;

    UFUNCTION()
    void OnRep_WorldTier();

public:
    /** Fires after a complete public world update arrives or the projection changes worlds. */
    UPROPERTY(BlueprintAssignable, Category = "Living World")
    FMythicOnLivingWorldProxiesChanged OnLivingWorldProxiesChanged;

    /** Map and compass refresh once when this world's complete set of visible landmarks changes. */
    UPROPERTY(BlueprintAssignable, Category = "POI")
    FMythicOnPOIsChanged OnPOIsChanged;

    /** Authored raw-armor mitigation curve used by both damage execution and UI; output units are a [0,1] fraction. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic | Baseline")
    FCurveTableRowHandle ArmorMitigationCurveRowHandle;

    /**
     * The one authored armor curve, readable by UI and summary calculations so a displayed mitigation can
     * never drift from what the damage execution applies. Returns the same clamped fraction it uses.
     */
    UFUNCTION(BlueprintPure, Category = "Mythic|Combat", meta = (WorldContext = "WorldContextObject"))
    static float EvaluateArmorMitigation(const UObject *WorldContextObject, float Armor);
    float GetArmorMitigation(float Armor) const;

    /** Authored minimum-health-by-level curve for NPC initialization; curve outputs use health points. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic | Baseline")
    FCurveTableRowHandle HealthMinCurveRowHandle;

    /** Authored maximum-health-by-level curve for NPC initialization; curve outputs use health points. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic | Baseline")
    FCurveTableRowHandle HealthMaxCurveRowHandle;

    /** Authored minimum-damage-by-level curve for NPC initialization; curve outputs use damage points. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic | Baseline")
    FCurveTableRowHandle DamageMinCurveRowHandle;

    /** Authored maximum-damage-by-level curve for NPC initialization; curve outputs use damage points. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic | Baseline")
    FCurveTableRowHandle DamageMaxCurveRowHandle;

    /** Authored common-loot chance-by-level curve; curve outputs use probability fractions. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic | Loot")
    FCurveTableRowHandle CommonLootChanceCurveRowHandle;

    /** Authored rare-loot chance-by-level curve; curve outputs use probability fractions. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic | Loot")
    FCurveTableRowHandle RareLootChanceCurveRowHandle;

    /** Authored epic-loot chance-by-level curve; curve outputs use probability fractions. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic | Loot")
    FCurveTableRowHandle EpicLootChanceCurveRowHandle;

    /** Authored legendary-loot chance-by-level curve; curve outputs use probability fractions. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic | Loot")
    FCurveTableRowHandle LegendaryLootChanceCurveRowHandle;

    /** Authored mythic-loot chance-by-level curve; curve outputs use probability fractions. */
    UPROPERTY(EditDefaultsOnly, Category = "Mythic | Loot")
    FCurveTableRowHandle MythicLootChanceCurveRowHandle;

    /**
     * The world tier a new world starts at, from 1 to Max World Tier. A higher tier uses later columns of World Tier
     * Curves, so enemies and rewards both change. The server raises it as players advance.
     */
    UPROPERTY(ReplicatedUsing = OnRep_WorldTier, EditDefaultsOnly, BlueprintReadOnly, Category = "Mythic")
    uint8 WorldTier = 1;

    /**
     * Authored upper bound for WorldTier; Blueprint may inspect it read-only, values below one are invalid content,
     * and units are discrete progression tiers.
     */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Mythic")
    uint8 MaxWorldTier = 4;

    /**
     * Highest authority tier ever reached, replicated for UI; Blueprint may inspect it read-only, it never decreases
     * or falls below WorldTier, and units are discrete progression tiers.
     */
    UPROPERTY(BlueprintReadOnly, Replicated, Category = "Mythic")
    uint8 HighestWorldTier = 0;

    void SetWorldTier(uint8 NewWorldTier);

    const FMythicWorldTierRates &GetWorldTierRates() const { return WorldTierRates; }
    const FMythicWorldTierCurves &GetWorldTierCurves() const { return WorldTierCurves; }

    static uint8 ComputeAdvancedWorldTier(uint8 CurrentTier, uint8 MaxTier) {
        return FMath::Min<uint8>(static_cast<uint8>(CurrentTier + 1), MaxTier);
    }

    static uint8 ComputeHighestTier(uint8 PrevHighest, uint8 NewTier) { return FMath::Max(PrevHighest, NewTier); }

    /**
     * Advances the authority world tier once, clamped at MaxWorldTier, updates HighestWorldTier, and rereads the
     * World Tier Curves. Non-authority calls are rejected; the function has no return value or units.
     */
    UFUNCTION(BlueprintCallable, Category = "Mythic")
    void AdvanceWorldTier();

    AMythicGameState(const FObjectInitializer &ObjectInitializer = FObjectInitializer::Get());

    virtual void PostInitializeComponents() override;
    virtual void BeginPlay() override;
    virtual void PreReplication(IRepChangedPropertyTracker& Tracker) override;
    virtual void Tick(float DeltaSeconds) override;
    virtual double GetServerWorldTimeSeconds() const override;

    /** Seconds since this client last received a replicated server time sample, or 0 on authority. */
    double GetServerTimeSampleAgeSeconds() const;

    FMythicRosterChanged OnRosterChanged;
    void AdmitPlayer(AController &Controller);
    void RefreshRoster();
    const TArray<TObjectPtr<AMythicPlayerState>> &GetRoster() const { return Roster; }

    virtual void AddPlayerState(APlayerState *PlayerState) override;
    virtual void RemovePlayerState(APlayerState *PlayerState) override;

#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(FDataValidationContext &Context) const override;
#endif

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override;

    // ---- Session rules ----
    // The host-set rule table. Seeded from UMythicSessionSettings on authority, replicated to every client, and
    // restored from the world save on top of the seed. Consumers never read the struct; they call the resolvers.

    /** Fires on every machine after a rule lands: authority in the setter, clients in OnRep. */
    FMythicSessionRuleChangedNative OnSessionRuleChangedNative;

    UPROPERTY(BlueprintAssignable, Category = "Mythic|Session")
    FMythicSessionRuleChanged OnSessionRuleChanged;

    /** Live value, else the authored default, else 0. */
    UFUNCTION(BlueprintPure, Category = "Mythic|Session")
    float GetSessionRule(FGameplayTag Rule) const;

    UFUNCTION(BlueprintPure, Category = "Mythic|Session")
    bool GetSessionRuleBool(FGameplayTag Rule) const;

    /** The one way any consumer reads a rule: the GameState table when present, else the authored defaults. */
    static float ResolveSessionRule(const UWorld *World, const FGameplayTag &Rule);
    static bool ResolveSessionRuleBool(const UWorld *World, const FGameplayTag &Rule);

    /**
     * Authority write. Refuses without a definition, clamps to it, and returns false when nothing changed.
     * Requester is for the log only; admin and rate gates run in the RPC before this.
     */
    bool AuthoritySetSessionRule(const FGameplayTag &Rule, float Value, const AController *Requester);

    /** Authority restore from a world save. Unknown tags are dropped and values clamped; changed rows notify. */
    void AuthorityRestoreSessionRules(TConstArrayView<FMythicSessionRuleValue> Saved);

    /** The rows whose definition persists with the world, for the world save. */
    TArray<FMythicSessionRuleValue> GetPersistentSessionRules() const;

    uint32 GetSessionRulesRevision() const { return SessionRules.Revision; }

protected:
    virtual void OnRep_ReplicatedWorldTimeSecondsDouble() override;

    UPROPERTY(ReplicatedUsing = OnRep_SessionRules, Transient)
    FMythicSessionRuleSet SessionRules;

    UFUNCTION()
    void OnRep_SessionRules();

private:
    UPROPERTY(Transient)
    TArray<TObjectPtr<AMythicPlayerState>> Roster;
    uint32 LastSeat = 0;

    /** What this machine last acted on, so OnRep can name exactly the rows that moved. */
    UPROPERTY(Transient)
    FMythicSessionRuleSet LastSeenSessionRules;

    struct FServerTimeSample {
        double RawDelta = 0.0;
        double OneWayLag = 0.0;
    };
    TArray<FServerTimeSample> ServerTimeSamples;
    int32 ServerTimeSampleCursor = 0;
    int32 ConsecutiveSnapOutliers = 0;
    double PendingSnapDelta = 0.0;
    double PreciseServerTimeDelta = 0.0;
    double LastServerTimeSampleRealTime = 0.0;
    bool bUseAuthorityFrameTime = false;
    bool bServerTimePending = false;
    bool bHasPreciseServerTimeDelta = false;

    void ApplyReceivedServerTime();
    void RecordServerTimeSample(double ReplicatedSeconds, double LocalSeconds, double OneWayLagSeconds);

    void SeedSessionRules();
    void PublishSessionRules();
    void NotifySessionRuleChanged(const FGameplayTag &Rule, float OldValue, float NewValue, bool bRaiseNotice);
};
