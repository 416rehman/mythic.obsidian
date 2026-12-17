
#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "World/LivingWorld/Acquaintance/MythicAcquaintanceTypes.h"
#include "MythicAcquaintanceComponent.generated.h"

DECLARE_MULTICAST_DELEGATE_TwoParams(FMythicOnNpcRelationChangedNative, const FMythicNpcRelation &, EMythicNpcInteraction);

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FMythicOnAcquaintanceChanged);

USTRUCT()
struct FMythicNpcRelations : public FFastArraySerializer {
    GENERATED_BODY()

    UPROPERTY(SaveGame)
    TArray<FMythicNpcRelation> Items;

    FMythicContactIndex Index;
    void PreReplicatedRemove(const TArrayView<int32> &, int32) { Index.ById.Reset(); }

    bool NetDeltaSerialize(FNetDeltaSerializeInfo &Info) {
        return FastArrayDeltaSerialize<FMythicNpcRelation, FMythicNpcRelations>(Items, Info, *this);
    }
};

template<> struct TStructOpsTypeTraits<FMythicNpcRelations> : TStructOpsTypeTraitsBase2<FMythicNpcRelations> {
    enum { WithNetDeltaSerializer = true };
};

UCLASS(ClassGroup = (Mythic), meta = (BlueprintSpawnableComponent))
class MYTHIC_API UMythicAcquaintanceComponent : public UActorComponent {
    GENERATED_BODY()

public:
    UMythicAcquaintanceComponent();

    float ServerRecordInteraction(const FMythicEntityId &EntityId, FGameplayTag Faction, EMythicNpcInteraction Interaction);

    float ServerRecordInteractionForActor(const AActor *Npc, FGameplayTag Faction, EMythicNpcInteraction Interaction);

    void RestoreRelations(const TArray<FMythicNpcRelation> &InRelations);


    const TArray<FMythicNpcRelation> &GetRelations() const { return Relations.Items; }

    bool GetRelation(const FMythicEntityId &EntityId, FMythicNpcRelation &Out) const;

    const FMythicNpcRelation *FindContact(const FMythicEntityId &Id) const;
    float WarmthAt(const FMythicNpcRelation &Record, double Now) const;

    float GetCurrentWarmth(const FMythicEntityId &EntityId) const;

    EMythicWarmthTier GetWarmthTierForEntity(const FMythicEntityId &EntityId) const;

    /** Blueprint convenience: returns the warmth tier toward a live NPC or vendor resolved through typed entity identity. */
    UFUNCTION(BlueprintPure, Category = "Acquaintance")
    EMythicWarmthTier GetWarmthTierForActor(const AActor *Npc) const;

    /** Number of remembered NPCs (test/diagnostic read). */
    UFUNCTION(BlueprintPure, Category = "Acquaintance")
    int32 GetRelationCount() const { return Relations.Items.Num(); }

    FMythicOnNpcRelationChangedNative OnRelationChangedNative;

    UPROPERTY(BlueprintAssignable, Category = "Acquaintance")
    FMythicOnAcquaintanceChanged OnAcquaintanceChanged;

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override;

protected:
    UPROPERTY(ReplicatedUsing = OnRep_Relations, SaveGame)
    FMythicNpcRelations Relations;

    UFUNCTION()
    void OnRep_Relations();

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Acquaintance")
    FMythicAcquaintanceConfig Config;

private:
    double NowSeconds() const;
};
