#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Itemization/Inventory/MythicConsumableRoll.h"
#include "MythicQuickUseComponent.generated.h"

class UMythicInventoryComponent;
class UTexture2D;

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicQuickUseKey {
    GENERATED_BODY()
    UPROPERTY(BlueprintReadOnly, SaveGame) FSoftObjectPath Definition;
    UPROPERTY(BlueprintReadOnly, SaveGame) FName Variant;
    UPROPERTY(SaveGame) TArray<FMythicConsumableRoll> Rolls;

    bool operator==(const FMythicQuickUseKey &Other) const {
        return Definition == Other.Definition && Variant == Other.Variant && Rolls == Other.Rolls;
    }
    friend uint32 GetTypeHash(const FMythicQuickUseKey &Key) {
        uint32 Hash = HashCombineFast(GetTypeHash(Key.Definition), GetTypeHash(Key.Variant));
        for (const auto &Roll : Key.Rolls) Hash = HashCombineFast(Hash, GetTypeHash(Roll));
        return Hash;
    }
    bool IsValid() const { return Definition.IsValid(); }
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicQuickUseEntry {
    GENERATED_BODY()
    UPROPERTY(BlueprintReadOnly) FMythicQuickUseKey Key;
    UPROPERTY(BlueprintReadOnly) FText Name;
    UPROPERTY(BlueprintReadOnly) FText Description;
    UPROPERTY(BlueprintReadOnly) int32 Quantity = 0;
    UPROPERTY(BlueprintReadOnly) TSoftObjectPtr<UTexture2D> Icon;
    int32 SortPriority = 0;
    // One surviving stack supplies batch values on demand. Rebuilding the catalogue need not format every recipe.
    TWeakObjectPtr<class UConsumableEffectFragment> Effect;
};

DECLARE_MULTICAST_DELEGATE(FMythicQuickUseEntriesChanged);

/** Inventory events update a compact local catalogue. Selection never substitutes a depleted item. */
UCLASS(ClassGroup=(Input), meta=(BlueprintSpawnableComponent))
class MYTHIC_API UMythicQuickUseComponent : public UActorComponent {
    GENERATED_BODY()
public:
    UMythicQuickUseComponent();
    const TArray<FMythicQuickUseEntry>& GetEntries(bool bHealing) const { return bHealing ? HealingEntries : UtilityEntries; }
    FMythicQuickUseKey GetSelected(bool bHealing) const { return bHealing ? SelectedHealing : SelectedUtility; }
    bool Select(bool bHealing, const FMythicQuickUseKey& Key);
    void UseSelected(bool bHealing);
    void RestoreSelections(const FMythicQuickUseKey& Healing, const FMythicQuickUseKey& Utility);
    void RefreshInventories();
    FMythicQuickUseEntriesChanged OnEntriesChanged;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
private:
    UFUNCTION(Server,Reliable) void ServerSelect(bool bHealing, FMythicQuickUseKey Key);
    UFUNCTION() void RebuildEntries();
    void UnbindInventories();
    UFUNCTION() void HandlePawn(APawn* OldPawn,APawn* NewPawn);
    UPROPERTY(ReplicatedUsing=RebuildEntries) FMythicQuickUseKey SelectedHealing;
    UPROPERTY(ReplicatedUsing=RebuildEntries) FMythicQuickUseKey SelectedUtility;
    UPROPERTY(Transient) TArray<FMythicQuickUseEntry> HealingEntries;
    UPROPERTY(Transient) TArray<FMythicQuickUseEntry> UtilityEntries;
    TArray<TWeakObjectPtr<UMythicInventoryComponent>> BoundInventories;
};
