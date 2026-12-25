
#pragma once

#include "CoreMinimal.h"
#include "Net/Serialization/FastArraySerializer.h"
#include "LivingWorldTypes.h"
#include "Factions/FactionDatabase.h"
#include "GameFramework/Info.h"
#include "World/LivingWorld/Encounters/EncounterTemplate.h"
#include "World/LivingWorld/Simulation/MythicWeatherState.h"
#include "LivingWorldReplication.generated.h"

class AGameStateBase;
class AMythicGameState;

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicFactionProxyItem : public FFastArraySerializerItem {
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Living World|Faction")
    FMythicFactionId FactionId;

    UPROPERTY(BlueprintReadOnly, Category = "Living World|Faction")
    FGameplayTag FactionTag;

    UPROPERTY(BlueprintReadOnly, Category = "Living World|Faction")
    FText DisplayName;

    UPROPERTY(BlueprintReadOnly, Category = "Living World|Faction")
    FColor Color = FColor::Transparent;

    UPROPERTY(BlueprintReadOnly, Category = "Living World|Faction")
    EMythicFactionStatus Status = EMythicFactionStatus::Dormant;

    // Approximated population for UI / client logic
    UPROPERTY(BlueprintReadOnly, Category = "Living World|Faction")
    int32 Population = 0;

    // Total controlled cells
    UPROPERTY(BlueprintReadOnly, Category = "Living World|Faction")
    int32 ControlledCellCount = 0;

    // Relative wealth level [0-255 mapped to 0-max] for UI
    UPROPERTY(BlueprintReadOnly, Category = "Living World|Faction")
    uint8 WealthLevel = 0;

    // Relative military strength [0-255 mapped to 0-1] for UI
    UPROPERTY(BlueprintReadOnly, Category = "Living World|Faction")
    uint8 MilitaryStrength = 0;
};

USTRUCT()
struct MYTHIC_API FMythicFactionProxyArray : public FFastArraySerializer {
    GENERATED_BODY()

    UPROPERTY()
    TArray<FMythicFactionProxyItem> Items;

    bool NetDeltaSerialize(FNetDeltaSerializeInfo &DeltaParms) {
        return FFastArraySerializer::FastArrayDeltaSerialize<FMythicFactionProxyItem, FMythicFactionProxyArray>(Items, DeltaParms, *this);
    }
};

template <>
struct TStructOpsTypeTraits<FMythicFactionProxyArray> : public TStructOpsTypeTraitsBase2<FMythicFactionProxyArray> {
    enum { WithNetDeltaSerializer = true };
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicTerritoryProxyItem : public FFastArraySerializerItem {
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Living World|Territory")
    FMythicCellCoord Cell;

    UPROPERTY(BlueprintReadOnly, Category = "Living World|Territory")
    FMythicFactionId ControllingFaction;

    UPROPERTY(BlueprintReadOnly, Category = "Living World|Territory")
    uint8 ContestedLevel = 0;
};

USTRUCT()
struct MYTHIC_API FMythicTerritoryProxyArray : public FFastArraySerializer {
    GENERATED_BODY()

    UPROPERTY()
    TArray<FMythicTerritoryProxyItem> Items;

    bool bRemovedCells = false;
    void PreReplicatedRemove(const TArrayView<int32> &RemovedIndices, int32) {
        bRemovedCells |= !RemovedIndices.IsEmpty();
    }

    bool NetDeltaSerialize(FNetDeltaSerializeInfo &DeltaParms) {
        return FFastArraySerializer::FastArrayDeltaSerialize<FMythicTerritoryProxyItem, FMythicTerritoryProxyArray>(Items, DeltaParms, *this);
    }
};

template <>
struct TStructOpsTypeTraits<FMythicTerritoryProxyArray> : public TStructOpsTypeTraitsBase2<FMythicTerritoryProxyArray> {
    enum { WithNetDeltaSerializer = true };
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicEncounterProxyItem : public FFastArraySerializerItem {
    GENERATED_BODY()

    UPROPERTY()
    uint32 EncounterId = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Living World|Encounter")
    FGameplayTag TemplateTag;

    UPROPERTY(BlueprintReadOnly, Category = "Living World|Encounter")
    EMythicEncounterState State = EMythicEncounterState::Pending;

    UPROPERTY(BlueprintReadOnly, Category = "Living World|Encounter")
    FMythicCellCoord Cell;

    UPROPERTY(BlueprintReadOnly, Category = "Living World|Encounter")
    FMythicFactionId OriginFaction;
};

USTRUCT()
struct MYTHIC_API FMythicEncounterProxyArray : public FFastArraySerializer {
    GENERATED_BODY()

    UPROPERTY()
    TArray<FMythicEncounterProxyItem> Items;

    bool NetDeltaSerialize(FNetDeltaSerializeInfo &DeltaParms) {
        return FFastArraySerializer::FastArrayDeltaSerialize<FMythicEncounterProxyItem, FMythicEncounterProxyArray>(Items, DeltaParms, *this);
    }
};

template <>
struct TStructOpsTypeTraits<FMythicEncounterProxyArray> : public TStructOpsTypeTraitsBase2<FMythicEncounterProxyArray> {
    enum { WithNetDeltaSerializer = true };
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicSettlementProxyItem : public FFastArraySerializerItem {
    GENERATED_BODY()

    UPROPERTY()
    int32 SettlementId = INDEX_NONE;

    UPROPERTY(BlueprintReadOnly, Category = "Living World|Settlement")
    FMythicCellCoord CenterCell;

    UPROPERTY(BlueprintReadOnly, Category = "Living World|Settlement")
    FMythicFactionId GoverningFaction;

    UPROPERTY(BlueprintReadOnly, Category = "Living World|Settlement")
    FText DisplayName;

    UPROPERTY(BlueprintReadOnly, Category = "Living World|Settlement")
    bool bIsCapital = false;
};

USTRUCT()
struct MYTHIC_API FMythicSettlementProxyArray : public FFastArraySerializer {
    GENERATED_BODY()

    UPROPERTY()
    TArray<FMythicSettlementProxyItem> Items;

    bool NetDeltaSerialize(FNetDeltaSerializeInfo &DeltaParms) {
        return FFastArraySerializer::FastArrayDeltaSerialize<FMythicSettlementProxyItem, FMythicSettlementProxyArray>(Items, DeltaParms, *this);
    }
};

template <>
struct TStructOpsTypeTraits<FMythicSettlementProxyArray> : public TStructOpsTypeTraitsBase2<FMythicSettlementProxyArray> {
    enum { WithNetDeltaSerializer = true };
};

UCLASS(NotBlueprintable, Transient)
class MYTHIC_API AMythicLivingWorldReplicator : public AInfo {
    GENERATED_BODY()

public:
    AMythicLivingWorldReplicator();

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override;
    virtual void BeginPlay() override;
    virtual void PostNetReceive() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
    UPROPERTY(Replicated)
    FMythicFactionProxyArray FactionProxies;

    UPROPERTY(Replicated)
    FMythicTerritoryProxyArray TerritoryProxies;

    UPROPERTY(Replicated)
    FMythicEncounterProxyArray EncounterProxies;

    UPROPERTY(Replicated)
    FMythicSettlementProxyArray SettlementProxies;

    uint64 SettlementRevision = 0;

    TMap<FMythicFactionId, int32> FactionProxyIndex;

    TMap<FMythicCellCoord, int32> TerritoryProxyIndex;

    TMap<FGameplayTag, int32> FactionTagIndex;
    int32 FactionKey = INDEX_NONE;
    int32 TerritoryKey = INDEX_NONE;
    int32 SettlementKey = INDEX_NONE;
    int32 EncounterKey = INDEX_NONE;

public:
    void SyncProxies(class UMythicLivingWorldSubsystem *Subsystem);

    UFUNCTION(BlueprintPure, Category = "Living World", meta = (WorldContext = "WorldContextObject"))
    static AMythicLivingWorldReplicator *GetWorldProjection(const UObject *WorldContextObject);

    static AMythicLivingWorldReplicator *ForWorld(const UWorld *World);
    const FMythicFactionProxyItem *FindFactionByTag(FGameplayTag Tag) const;
    int32 GetTerritoryRevision() const { return TerritoryKey; }
    int32 GetFactionRevision() const { return FactionKey; }

    static bool TerritoryProxyNeedsUpdate(const FMythicTerritoryProxyItem &Existing, FMythicFactionId NewFaction, uint8 NewContestedLevel);

    const FMythicFactionProxyItem *GetFactionProxy(FMythicFactionId FactionId) const;

    const TArray<FMythicFactionProxyItem> &GetAllFactionProxies() const { return FactionProxies.Items; }

    bool GetTerritoryProxy(FMythicCellCoord Cell, FMythicTerritoryProxyItem &OutProxy) const;

    const TArray<FMythicTerritoryProxyItem> &GetAllTerritoryProxies() const { return TerritoryProxies.Items; }

    const TArray<FMythicEncounterProxyItem> &GetAllEncounterProxies() const { return EncounterProxies.Items; }

    const TArray<FMythicSettlementProxyItem> &GetAllSettlementProxies() const { return SettlementProxies.Items; }

    UFUNCTION(BlueprintPure, Category = "Living World", meta = (DisplayName = "Get Faction Proxy"))
    bool K2_GetFactionProxy(FMythicFactionId FactionId, FMythicFactionProxyItem &OutProxy) const;

    UFUNCTION(BlueprintPure, Category = "Living World", meta = (DisplayName = "Get All Faction Proxies"))
    TArray<FMythicFactionProxyItem> K2_GetAllFactionProxies() const;

    UFUNCTION(BlueprintPure, Category = "Living World", meta = (DisplayName = "Get Territory Proxy"))
    bool K2_GetTerritoryProxy(FMythicCellCoord Cell, FMythicTerritoryProxyItem &OutProxy) const;

    UFUNCTION(BlueprintPure, Category = "Living World", meta = (DisplayName = "Get All Encounter Proxies"))
    TArray<FMythicEncounterProxyItem> K2_GetAllEncounterProxies() const;
    void PublishWeather(const FMythicWeatherProjection &State);
    void PublishSwitches(const TArray<FGuid> &Used);

private:
    /** Every door, gate and lever that is not as its level placed it. */
    UPROPERTY(ReplicatedUsing = OnRep_UsedSwitches)
    TArray<FGuid> UsedSwitches;

    UFUNCTION()
    void OnRep_UsedSwitches();

    UPROPERTY(ReplicatedUsing = OnRep_Weather)
    FMythicWeatherProjection Weather;

    UFUNCTION()
    void OnRep_Weather();

    void SetGameState(AGameStateBase *NewState);
    void PublishChanges();
    TWeakObjectPtr<AMythicGameState> BoundState;
};
