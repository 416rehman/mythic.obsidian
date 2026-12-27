#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "World/LivingWorld/Relations/MythicReputationTypes.h"
#include "MythicReputationComponent.generated.h"

DECLARE_MULTICAST_DELEGATE(FMythicReputationChanged);

/** Shows a player what every faction thinks of them. The record itself is part of the world. */
UCLASS(ClassGroup = (Mythic))
class MYTHIC_API UMythicReputationComponent : public UActorComponent {
    GENERATED_BODY()

public:
    UMythicReputationComponent();

    /** Zero with a faction that knows nothing of this player. */
    UFUNCTION(BlueprintPure, Category = "Reputation")
    float GetStanding(FMythicFactionId Faction) const;

    /** Null with a faction that knows nothing of this player. */
    const FMythicReputationRow* Find(FMythicFactionId Faction) const;
    const FMythicStandingWord& GetWord(FMythicFactionId Faction) const;
    TConstArrayView<FMythicReputationRow> GetRows() const { return Rows; }

    /** Server only. Takes over what the world has on record. */
    void Mirror(TConstArrayView<FMythicReputationRow> Record);
    /** Server only. Reads the record of the world that the player is in. */
    void Refresh();

    FMythicReputationChanged OnChanged;

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

private:
    UFUNCTION()
    void OnRep_Rows();

    UPROPERTY(ReplicatedUsing = OnRep_Rows)
    TArray<FMythicReputationRow> Rows;
};
