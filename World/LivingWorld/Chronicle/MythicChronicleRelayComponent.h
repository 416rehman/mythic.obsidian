
#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "World/LivingWorld/Chronicle/MythicWorldChronicleSubsystem.h"
#include "MythicChronicleRelayComponent.generated.h"

UCLASS(ClassGroup = (Custom), meta = (BlueprintSpawnableComponent))
class MYTHIC_API UMythicChronicleRelayComponent : public UActorComponent {
    GENERATED_BODY()

public:
    UMythicChronicleRelayComponent();

    UPROPERTY(BlueprintAssignable, Category = "Chronicle")
    FMythicOnChronicleEntry OnChronicleEntry;

    UFUNCTION(BlueprintPure, Category = "Chronicle")
    TArray<FMythicChronicleEntry> GetRecentChronicle(int32 MaxCount) const { return ReplicatedChronicle.Recent(MaxCount); }

    const FMythicChronicleProjection &GetProjection() const { return ReplicatedChronicle; }

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override;

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

    UFUNCTION()
    void OnRep_ReplicatedChronicle();

    UPROPERTY(ReplicatedUsing = OnRep_ReplicatedChronicle)
    FMythicChronicleProjection ReplicatedChronicle;

private:
    UMythicWorldChronicleSubsystem *ResolveChronicle() const;
    void UpdateProjection(const FGuid &Revision, uint32 ExpiredThrough, TConstArrayView<FMythicChronicleEntry> Changes);

    int32 MaxRelayEntries = 0;
    FGuid LastIngestedRevision;
    uint32 LastIngestedSequence = 0;
};
