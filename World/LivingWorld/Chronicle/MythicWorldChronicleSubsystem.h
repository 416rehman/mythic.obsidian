
#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "GameplayTagContainer.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "MythicWorldChronicleSubsystem.generated.h"

class UMythicLivingWorldSubsystem;
class UMythicChronicleRelayComponent;

USTRUCT(BlueprintType)
struct FMythicChronicleEntry {
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Chronicle")
    FText Text;

    UPROPERTY(BlueprintReadOnly, Category = "Chronicle")
    FGameplayTag EventTag;

    UPROPERTY(BlueprintReadOnly, Category = "Chronicle")
    float WorldTime = 0.0f;

    UPROPERTY(BlueprintReadOnly, Category = "Chronicle")
    float Significance = 0.0f;

    UPROPERTY()
    uint32 Sequence = 0;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FMythicOnChronicleEntry, const FMythicChronicleEntry &, Entry);

/** A restore may reuse every sequence in the previous publication, including the newest one. */
USTRUCT()
struct FMythicChronicleProjection {
    GENERATED_BODY()

    UPROPERTY()
    FGuid Revision;

    UPROPERTY()
    TArray<FMythicChronicleEntry> Entries;

    UPROPERTY()
    int32 Oldest = 0;

    UPROPERTY()
    int32 VisibleCount = 0;

    const FMythicChronicleEntry &At(int32 Index) const;
    void Append(const FMythicChronicleEntry &Entry, int32 Limit);
    void ExpireThrough(uint32 Sequence);
    TArray<FMythicChronicleEntry> Recent(int32 MaxCount) const;
};

UCLASS()
class MYTHIC_API UMythicWorldChronicleSubsystem : public UGameInstanceSubsystem {
    GENERATED_BODY()

public:
    virtual void Initialize(FSubsystemCollectionBase &Collection) override;
    virtual void Deinitialize() override;

    // Fired (game thread) when a new significant world event is chronicled — for a UI toast / news ticker.
    UPROPERTY(BlueprintAssignable, Category = "World Chronicle")
    FMythicOnChronicleEntry OnChronicleEntry;

    // The most recent chronicle entries, oldest-first (for a chronicle / world-news panel).
    UFUNCTION(BlueprintCallable, Category = "World Chronicle")
    TArray<FMythicChronicleEntry> GetRecentChronicle(int32 MaxCount = 20) const;

    void OnRecordRestored();

    DECLARE_MULTICAST_DELEGATE_ThreeParams(FProjectionUpdate, const FGuid &, uint32, TConstArrayView<FMythicChronicleEntry>);
    FProjectionUpdate OnProjectionUpdate;
    FMythicChronicleProjection MakeProjection() const;
    void IngestReplicatedProjection(UMythicChronicleRelayComponent &Relay);

    static FString EventTagToReadable(const FGameplayTag &Tag);

protected:
    void HandleWorldSimCommitted();

    FText FormatEvent(const FMythicWorldEvent &Event, UMythicLivingWorldSubsystem *LWS) const;

    FMythicChronicleEntry Project(const FMythicWorldEvent &Event, UMythicLivingWorldSubsystem *LWS) const;

private:
    void ReadRecord(bool bRestored);

    TWeakObjectPtr<UMythicLivingWorldSubsystem> LivingWorld;
    FDelegateHandle CommitHandle;

    TArray<FMythicWorldEvent> Fresh;
    TArray<FMythicChronicleEntry> Changes;
    FGuid Revision;

    TWeakObjectPtr<UMythicChronicleRelayComponent> ClientRelay;
    FGuid LastIngestedRevision;
    uint32 LastIngestedSequence = 0;
};
