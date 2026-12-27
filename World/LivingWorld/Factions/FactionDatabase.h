
#pragma once

#include "CoreMinimal.h"
#include "Containers/TripleBuffer.h"
#include "GameplayTagContainer.h"
#include "GenericTeamAgentInterface.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/Entity/MythicEntityId.h"

#include "Engine/DataAsset.h"
#include "World/LivingWorld/Factions/MythicKindRelations.h"
#include "FactionDatabase.generated.h"

struct FMythicNpcAssignment;

UENUM(BlueprintType)
enum class EMythicFactionRelation : uint8 {
    Allied UMETA(DisplayName = "Allied"),
    Friendly UMETA(DisplayName = "Friendly"),
    Neutral UMETA(DisplayName = "Neutral"),
    Unfriendly UMETA(DisplayName = "Unfriendly"),
    Hostile UMETA(DisplayName = "Hostile")
};


UENUM(BlueprintType)
enum class EMythicFactionStatus : uint8 {
    Active UMETA(DisplayName = "Active"),

    Annihilated UMETA(DisplayName = "Annihilated"),

    Resistance UMETA(DisplayName = "Resistance"),

    Dormant UMETA(DisplayName = "Dormant")
};


USTRUCT(BlueprintType)
struct MYTHIC_API FMythicIdeologyProfile {
    GENERATED_BODY()

    /**
     * +1.0 = glorifies combat (won't punish murder, NPCs cheer killing).
     * -1.0 = total pacifism (any kill near territory triggers hostility, guards attack killers).
     *  0.0 = pragmatic (self-defense OK, unprovoked murder still condemned).
     * Sim effect: when a kill event occurs near this faction's territory, the severity
     * is (event.Violence × this.Violence). Negative result = faction disapproves.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, meta = (ClampMin = "-1.0", ClampMax = "1.0"))
    float Violence = 0.0f;

    /**
     * +1.0 = theft is honorable (faction members steal openly, won't report theft).
     * -1.0 = theft is unforgivable (pickpocket → criminal charge, looting → hostile response).
     *  0.0 = indifferent.
     * Sim effect: factions with Theft > RaidIdeologyThreshold (default 0.3) earn raid income
     * by stealing from nearby trade routes. Higher Theft → more profitable raiding.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, meta = (ClampMin = "-1.0", ClampMax = "1.0"))
    float Theft = 0.0f;

    /**
     * +1.0 = cunning and manipulation are virtues (fraud goes unpunished).
     * -1.0 = absolute intolerance for lies (forged documents → death sentence).
     *  0.0 = neutral.
     * Sim effect: primarily affects NPC reaction severity to deception-tagged events.
     * Two factions with opposing Deception values will have high ideology distance → diplomatic friction.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, meta = (ClampMin = "-1.0", ClampMax = "1.0"))
    float Deception = 0.0f;

    /**
     * +1.0 = always spare the fallen (executing prisoners → max severity reaction).
     * -1.0 = no quarter given (showing mercy is weakness, faction kills prisoners on sight).
     *  0.0 = practical (won't punish either choice).
     * Sim effect: affects reaction to death/combat events. A Mercy=-1.0 faction won't penalize
     * you for killing surrendered enemies; a Mercy=+1.0 faction treats it as a grave offense.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, meta = (ClampMin = "-1.0", ClampMax = "1.0"))
    float Mercy = 0.0f;

    /**
     * +1.0 = oaths are absolute (betrayal = death, desertion = hunt-on-sight).
     * -1.0 = every person for themselves (betrayal is just business).
     *  0.0 = moderate expectations.
     * Sim effect: high Loyalty increases faction cohesion — SchismIdeologyThreshold effectively
     * needs more divergence to trigger a split. Low Loyalty → factions fracture more easily.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, meta = (ClampMin = "-1.0", ClampMax = "1.0"))
    float Loyalty = 0.0f;

    /**
     * +1.0 = zealously protects sacred sites (defiling a temple → instant war).
     * -1.0 = nothing is sacred (grave robbing, blood rituals all acceptable).
     *  0.0 = secular, no strong opinion.
     * Sim effect: affects reaction severity to sanctity-tagged events (shrine desecration,
     * cannibalism, necromancy). High Sanctity factions will condemn necromancer factions.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, meta = (ClampMin = "-1.0", ClampMax = "1.0"))
    float Sanctity = 0.0f;

    /**
     * +1.0 = absolute rule, strict hierarchy (rebellion → instant hostile response).
     * -1.0 = anarchist (no laws, anti-government, won't enforce order).
     *  0.0 = moderate governance.
     * Sim effect: factions with Authority > TaxAuthorityThreshold (default -0.5) earn tax
     * income from their population. Also affects reaction to authority-tagged events
     * (assassinating leaders, freeing prisoners, inciting rebellion).
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, meta = (ClampMin = "-1.0", ClampMax = "1.0"))
    float Authority = 0.0f;

    /**
     * +1.0 = embraces all magic (mages welcomed, enchanting encouraged).
     * -1.0 = magic is abomination (mages hunted, enchanted items destroyed on sight).
     *  0.0 = neutral on magic.
     * Sim effect: affects reaction to arcane-tagged events (spellcasting, enchanting, potions).
     * Two factions at opposite Arcane extremes will have large ideology distance → diplomatic hostility.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, meta = (ClampMin = "-1.0", ClampMax = "1.0"))
    float Arcane = 0.0f;

    float GetAxis(EMythicMoralAxis Axis) const {
        switch (Axis) {
        case EMythicMoralAxis::Violence:
            return Violence;
        case EMythicMoralAxis::Theft:
            return Theft;
        case EMythicMoralAxis::Deception:
            return Deception;
        case EMythicMoralAxis::Mercy:
            return Mercy;
        case EMythicMoralAxis::Loyalty:
            return Loyalty;
        case EMythicMoralAxis::Sanctity:
            return Sanctity;
        case EMythicMoralAxis::Authority:
            return Authority;
        case EMythicMoralAxis::Arcane:
            return Arcane;
        default:
            return 0.0f;
        }
    }

    float &GetAxisMutable(EMythicMoralAxis Axis) {
        switch (Axis) {
        case EMythicMoralAxis::Violence:
            return Violence;
        case EMythicMoralAxis::Theft:
            return Theft;
        case EMythicMoralAxis::Deception:
            return Deception;
        case EMythicMoralAxis::Mercy:
            return Mercy;
        case EMythicMoralAxis::Loyalty:
            return Loyalty;
        case EMythicMoralAxis::Sanctity:
            return Sanctity;
        case EMythicMoralAxis::Authority:
            return Authority;
        case EMythicMoralAxis::Arcane:
            return Arcane;
        default:
            static float Dummy = 0.0f;
            return Dummy;
        }
    }
};


/** What happens to the people of a town when it changes hands. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicConquestRules {
    GENERATED_BODY()

    /** Share of a taken town's people whom this faction kills, 0 to 1. Those who can fight die first. Raise it for a crueler conqueror. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "As conqueror", meta = (ClampMin = "0", ClampMax = "1"))
    float Killed = .05f;

    /** Share of a taken town's homes that this faction fills with its own armed people, 0 to 1. They come from its people outside the
     * towns. Raise it for a stronger hold on what it takes. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "As conqueror", meta = (ClampMin = "0", ClampMax = "1"))
    float Garrison = .15f;

    /** Share of this faction's people who stay loyal to it in a town it loses, 0 to 1. They keep their homes and fight the new rulers
     * when the two factions are enemies. Those who can fight resist first. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "As loser", meta = (ClampMin = "0", ClampMax = "1"))
    float Resist = .1f;

    /** Share of this faction's people who leave for another town when theirs is lost, 0 to 1. Families leave together. Everybody else
     * changes sides, and so does whoever finds no town that takes them. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "As loser", meta = (ClampMin = "0", ClampMax = "1"))
    float Flee = .25f;

    bool IsValid() const;
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicFactionData {
    GENERATED_BODY()

    /** Faction display name */
    UPROPERTY(EditAnywhere, BlueprintReadOnly)
    FText DisplayName;

    /** Gameplay tag identifying this faction (e.g. "Faction.Imperials") */
    UPROPERTY(EditAnywhere, BlueprintReadOnly)
    FGameplayTag FactionTag;


    /**
     * If set, FactionColor below is used as this faction's display color (war-map, minimap, NPC appearance tint) instead
     * of the deterministic-from-id color. Lets designers pin iconic factions to brand colors while every other faction
     * still gets a stable, hue-separated automatic color. Resolved via MythicFactionColor::GetFactionColor.
     */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Display")
    bool bOverrideFactionColor = false;

    /** Authored display color, used only when bOverrideFactionColor is true. Otherwise the deterministic color applies. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Display", meta = (EditCondition = "bOverrideFactionColor"))
    FColor FactionColor = FColor::Transparent;

    /** Is this faction still alive? False = annihilated */
    UPROPERTY(BlueprintReadOnly)
    bool bAlive = true;

    /** Current lifecycle status (Active, Annihilated, Resistance, Dormant) */
    UPROPERTY(BlueprintReadOnly)
    EMythicFactionStatus Status = EMythicFactionStatus::Active;

    /**
     * This faction's moral stance on each axis.
     * Compared against player/NPC moral signatures to determine reaction severity.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ideology")
    FMythicIdeologyProfile Ideology;

    /**
     * How severe must an action be before the faction disapproves?
     * Actions scoring above this threshold trigger mild reputation loss, suspicious NPC dialogue, etc.
     * Lower values = faction is more easily offended. Range: 0.0 - 1.0.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ideology", meta = (ClampMin = "0.0", ClampMax = "1.0",
        Tooltip = "Severity threshold for mild disapproval (suspicious dialogue, minor rep loss). Lower = more easily offended."))
    float DisapproveThreshold = 0.2f;

    /**
     * Actions scoring above this threshold are considered criminal by this faction.
     * Triggers bounty, guard alerts, faction reputation penalties.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ideology", meta = (ClampMin = "0.0", ClampMax = "1.0",
        Tooltip = "Severity threshold for criminal condemnation (bounties, guard alerts, major rep loss)."))
    float CondemnThreshold = 0.5f;

    /**
     * Actions scoring above this threshold provoke an immediate hostile response.
     * Faction members will attack on sight, declare war, or escalate to lethal force.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ideology", meta = (ClampMin = "0.0", ClampMax = "1.0",
        Tooltip = "Severity threshold for hostile response (attack on sight, war declaration, lethal force)."))
    float HostileThreshold = 0.8f;


    /**
     * Faction produces resources from territory cells and expands/defends via influence.
     * TRUE: Kingdom, Empire, Religious order. FALSE: Bandit roamers, merchant guilds.
     * Controls: territory-based production scaling, influence propagation, governance evolution.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Behavior")
    bool bControlsTerritory = true;

    /**
     * Faction participates in resource production, consumption, and trade.
     * TRUE: Any faction with an economy. FALSE: Mindless creatures, undead hordes.
     * When false: pop grows only via spawning (SpawnRatePerCell), no resource tracking.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Behavior")
    bool bHasEconomy = true;

    /**
     * Population grows organically via births/deaths/migration (vs spawning or recruitment).
     * TRUE: Kingdoms, settlements, villages. FALSE: Mercenary bands (recruitment), creature packs (spawning).
     * Affects: birth/death/migration formulas, food sufficiency impact.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Behavior")
    bool bHasCivilianPopulation = true;

    /**
     * Faction can buy/sell resources with other factions via natural trade.
     * TRUE: Kingdoms, merchants, mercenaries. FALSE: Bandits, creatures.
     * Trade only occurs with Neutral-or-better relationships.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Behavior")
    bool bParticipatesInTrade = true;

    /**
     * Faction relationships can shift via diplomacy scoring each tick.
     * TRUE: All sentient factions. FALSE: Creatures, undead (locked to Hostile forever).
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Behavior")
    bool bCanNegotiate = true;


    /**
     * Designer-set production profile. Defines this faction's economic identity.
     * Units per game day from Reference Cell Count cells where every home is lived in. Fewer cells or people produce less.
     * Two thousand people fill twenty cells and eat five units of food a day.
     * Ex: Farming kingdom: Food=8, Mat=2, Arms=0, Wealth=1
     * Ex: Mining hold:     Food=5, Mat=8, Arms=2, Wealth=3
     * Ex: Bandits:         All 0.0 (they steal, not produce)
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy")
    FMythicResourceStock BaseProduction;

    /** Computed supply per game day. Territory production + income sources (tax/raid/contract). Sim-written. */
    UPROPERTY(BlueprintReadOnly, Category = "Economy")
    FMythicResourceStock Supply;

    /** Computed demand per game day. Population food + military upkeep. Sim-written. */
    UPROPERTY(BlueprintReadOnly, Category = "Economy")
    FMythicResourceStock Demand;

    /**
     * What the faction owns when a new world begins, from zero to Max Reserve. From then on harvests, meals, trade, theft and
     * raids change it. It fills the shelves and chests of its towns, pays for goods and rewards, feeds its people and arms its
     * soldiers. At zero the shelves stay empty and nobody buys from players, and Food below the famine threshold starves its people.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy")
    FMythicResourceStock Reserves;

    /** Market prices = Demand / max(Supply, 0.01). High demand + low supply = expensive. Sim-written. */
    UPROPERTY(BlueprintReadOnly, Category = "Economy")
    FMythicResourceStock Prices;

    /**
     * Aggregate military strength 0.0-1.0. Derived: (Arms*0.6 + Wealth*0.4) / MaxReserve, clamped.
     * 0.0 = defenseless. 0.5 = moderate. 1.0 = fully armed. Affects contract income, diplo weight.
     */
    UPROPERTY(BlueprintReadOnly, Category = "Economy")
    float MilitaryStrength = 0.5f;


    /**
     * People of this faction. Set the number it starts with here, such as 500 for a kingdom, 40 for a guild or 0 for a faction that
     * grows by itself. Its towns take their first residents from it. Raise it for more taxes, recruits and food demand.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Population")
    int32 Population = 0;

    /** What happens to the people of a town that this faction takes, or loses. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Population")
    FMythicConquestRules Conquest;

    /** People who live outside the towns, or in a town that has no home for them. Together with the residents they make up Population. */
    double Unsettled = 0.;

    /** People of this faction who are known by name and have a home. */
    int32 Residents = 0;

    /** Residents whom raids have killed so far. The towns answer for the difference since they last looked. */
    uint32 RaidToll = 0;

    /** Who raided this faction last. */
    FMythicFactionId Raider;

    /** The leader whom assassins have reached and who is about to die. */
    FMythicEntityId Marked;

    /** The faction this one split from. */
    FMythicFactionId Parent;


    UPROPERTY(Transient)
    int32 LastAlivePopulation = 0;

    UPROPERTY(Transient)
    bool bHasBeenPopulated = false;

    /** A zero-cell observation is a loss only after the authority has observed owned territory. */
    bool bHasHeldTerritory = false;

    /** Last founding event already accounted for by this faction's ideological split. */
    uint32 LastSchismEventId = 0;

    UPROPERTY(Transient)
    bool bIdeologyDirty = false;

    UPROPERTY(Transient)
    bool bFamineActive = false;

    UPROPERTY(Transient)
    bool bWeaknessActive = false;

    /** Authority/private canonical identity of the current leader; invalid means no leader. */
    FMythicEntityId LeaderEntityId;

    /** Significance score of the current leader. Used for leadership succession on leader death. */
    UPROPERTY(BlueprintReadOnly, Category = "Population")
    float LeaderSignificanceScore = 0.0f;

    void ClearLeader() {
        LeaderEntityId.Reset();
        LeaderSignificanceScore = 0.f;
        Marked.Reset();
    }


    /** Number of territory grid cells this faction currently dominates. Sim-written from territory propagation. */
    UPROPERTY(BlueprintReadOnly, Category = "Territory")
    int32 ControlledCellCount = 0;
};


struct FMythicFactionMoralProfile {
    FMythicIdeologyProfile Ideology;
    float DisapproveThreshold = 0.2f;
    float CondemnThreshold = 0.5f;
    float HostileThreshold = 0.8f;
};


struct FMythicFactionPopulation {
    int32 Population;
    int32 ControlledCellCount;
};


struct FMythicFactionSnapshot {
    TArray<FMythicFactionData> Factions;
    TArray<EMythicFactionRelation> Relationships;
    /** What favours and insults are left between each pair, in points. It wears off with time. */
    TArray<float> Favor;
    int32 Capacity = 0;

    int32 RelationIndex(FMythicFactionId A, FMythicFactionId B) const;
    EMythicFactionRelation GetRelationship(FMythicFactionId A, FMythicFactionId B) const;
    FMythicFactionId FindFactionId(const FGameplayTag &Tag) const;
};


UCLASS(BlueprintType, Const)
class MYTHIC_API UMythicFactionDatabaseSettings : public UDataAsset {
    GENERATED_BODY()

public:
    /** Maximum number of factions the system supports. Drives array sizing. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta = (ClampMin = "2", ClampMax = "64"))
    int32 MaxFactions = 20;

    /** Initial faction definitions. Loaded at startup. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
    TArray<FMythicFactionData> InitialFactions;

    /**
     * What each diplomatic relation is worth on the -100..+100 standing scale. Per-NPC affiliation
     * deltas add on top of this baseline before banding, so authored personality biases the living
     * diplomacy without ever replacing it.
     */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Relations")
    TMap<EMythicFactionRelation, float> RelationStandingBaselines = {
        {EMythicFactionRelation::Allied, 75.0f},
        {EMythicFactionRelation::Friendly, 60.0f},
        {EMythicFactionRelation::Neutral, 0.0f},
        {EMythicFactionRelation::Unfriendly, -60.0f},
        {EMythicFactionRelation::Hostile, -75.0f},
    };

#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(FDataValidationContext &Context) const override;
#endif
};


UCLASS()
class MYTHIC_API UMythicFactionDatabase : public UObject {
    GENERATED_BODY()

public:
    /** Bump with LivingWorldSaveVersion on any change to the serialized layout. */
    static constexpr int32 SaveVersion = 8;

    void Initialize(const UMythicFactionDatabaseSettings *Settings);

    FMythicFactionData *GetFactionMutable(FMythicFactionId Id);

    void SetRelationship(FMythicFactionId A, FMythicFactionId B, EMythicFactionRelation Relation);

    /** One faction did the other a favour, or insulted it when Points is below zero. */
    void AddFavor(FMythicFactionId A, FMythicFactionId B, float Points);

    /** Lets Share of every favour and insult remain. */
    void FadeFavor(float Share);

    float GetWriteFavor(FMythicFactionId A, FMythicFactionId B) const { return Simulation.Favor[Simulation.RelationIndex(A, B)]; }

    FMythicFactionId RegisterFaction(const FMythicFactionData &Data);

    FMythicFactionId CreateFactionFromConquest(FMythicFactionId OriginalFaction, int32 SurvivorCount, float MilitaryStrength);

    /** The people around a town that changes hands follow the same rules as its residents. HeldCells of its Cells still belonged to
     * the loser. */
    void ConquerCountry(FMythicFactionId Loser, FMythicFactionId Taker, int32 Cells, int32 HeldCells);

    /** Population is always this sum, so no other code may write it. */
    void CountPeople(FMythicFactionData &Faction) const {
        const double People = Faction.Unsettled + static_cast<double>(Faction.Residents) * PeoplePerResident;
        Faction.Population = static_cast<int32>(FMath::Min<double>(MAX_int32, FMath::RoundToDouble(People)));
    }
    void CountPeople() {
        for (auto &Faction : Simulation.Factions) CountPeople(Faction);
    }

    void AnnihilateFaction(FMythicFactionId Id);

    void RestoreResistanceToFaction(FMythicFactionId Id);

    /** Simulation count, including factions created in the current tick. */
    int32 GetRegisteredCount() const { return Simulation.Factions.Num(); }

    FMythicFactionData *GetFactionMutableByIndex(int32 Index);

    EMythicFactionRelation GetWriteRelationship(FMythicFactionId A, FMythicFactionId B) const;

    void ForEachAliveFactionMutable(TFunctionRef<void(FMythicFactionId, FMythicFactionData &)> Callback);

    void CommitWrites();


    /** Published queries run on the game thread. Workers take copies of the fields they need before launch. */
    /** A game-thread batch holds one publication through nested reads. Row references expire with the scope. */
    class FReadScope {
    public:
        explicit FReadScope(const UMythicFactionDatabase &Database)
            : Rows(Database.AdoptPublished().Factions), Visiting(Database.bVisitingPublished, true) {}
        FReadScope(const FReadScope &) = delete;
        FReadScope &operator=(const FReadScope &) = delete;

        const FMythicFactionData *Find(FMythicFactionId Id) const {
            return Rows.IsValidIndex(Id.Index) ? &Rows[Id.Index] : nullptr;
        }

        TConstArrayView<FMythicFactionData> Rows;

    private:
        TGuardValue<bool> Visiting;
    };

    bool GetFaction(FMythicFactionId Id, FMythicFactionData &OutData) const;

    TOptional<FMythicFactionPopulation> GetFactionPopulation(FMythicFactionId Id) const;

    bool HasEconomy(FMythicFactionId Id) const;

    bool GetFactionMoralProfile(FMythicFactionId Id, FMythicFactionMoralProfile &Out) const;

    bool FindFactionByTag(const FGameplayTag &Tag, FMythicFactionData &OutData, FMythicFactionId *OutId = nullptr) const;

    FMythicFactionId FindFactionId(const FGameplayTag &Tag) const;

    EMythicFactionRelation GetRelationship(FMythicFactionId A, FMythicFactionId B) const;

    /** Points of favour that are left between two factions, below zero for insults. */
    float GetFavor(FMythicFactionId A, FMythicFactionId B) const;

    /** Unset for a faction that does not exist. */
    FGameplayTag FindTag(FMythicFactionId Id) const;

    /**
     * What a member of Observer makes of somebody from Target. Pass no Target for somebody without a side, such as a player.
     * Standing is what that person has earned with Observer themselves.
     */
    FMythicRegard RegardBetween(FMythicFactionId Observer, FMythicFactionId Target, const FMythicNpcAssignment* Job, float Standing = 0.f) const;

    /** The authored standing value a diplomatic relation contributes (see RelationStandingBaselines). */
    float GetRelationStandingBaseline(EMythicFactionRelation Relation) const;

    int32 GetActiveFactionCount() const;

    int32 GetMaxFactions() const { return Simulation.Capacity; }

    void ForEachAliveFaction(TFunctionRef<void(FMythicFactionId, const FMythicFactionData &)> Callback) const;

    void ReportLeaderCandidate(FMythicFactionId FactionId,
                               const FMythicEntityId &EntityId, float Score, const TMap<FMythicEntityId, double> *Deaths = nullptr);

    /** Game thread only. The last published leaders retain their identities until succession. */
    bool ReferencesEntityIdentity(const FMythicEntityId &EntityId) const;

    /** Clears an exact current leader assignment without implying why that logical reference became invalid. */
    bool ClearLeaderReference(const FMythicEntityId &EntityId);

    /**
     * Clears loaded leader assignments whose logical person cannot be rehydrated after an in-place world restore.
     * The caller must hold the LivingWorld simulation lock and commit the write snapshot before retiring identities.
     */
    int32 ClearUnrestorableLeaderReferences(
        const TSet<FMythicEntityId> &RestorableEntityIds);


    virtual void Serialize(FArchive &Ar) override;

    using FCheckpoint = FMythicFactionSnapshot;
    void SerializeCheckpoint(FArchive &Ar, FCheckpoint &Pending);
    void InstallCheckpoint(FCheckpoint &&Pending);

private:
    const FMythicFactionSnapshot &AdoptPublished() const;
    const FMythicFactionData *FindPublished(FMythicFactionId Id) const;

    FMythicFactionSnapshot Simulation;
    mutable TTripleBuffer<FMythicFactionSnapshot> Published;
    mutable bool bVisitingPublished = false;

    UPROPERTY(Transient)
    TMap<EMythicFactionRelation, float> RelationStandingBaselines;
    int32 PeoplePerResident = 1;
};
