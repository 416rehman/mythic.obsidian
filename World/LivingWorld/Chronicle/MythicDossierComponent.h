
#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "World/LivingWorld/Acquaintance/MythicAcquaintanceTypes.h"
#include "MythicDossierComponent.generated.h"

USTRUCT(BlueprintType)
struct FMythicNpcDossier : public FFastArraySerializerItem {
    GENERATED_BODY()

    UPROPERTY(SaveGame)
    FMythicEntityId EntityId;

    UPROPERTY(BlueprintReadOnly, SaveGame, Category = "Dossier")
    FText DisplayName;

    UPROPERTY(BlueprintReadOnly, SaveGame, Category = "Dossier")
    FGameplayTag Faction;

    UPROPERTY(BlueprintReadOnly, SaveGame, Category = "Dossier")
    FGameplayTag RoleTag;

    // How many conversations this player has had with the NPC.
    UPROPERTY(BlueprintReadOnly, SaveGame, Category = "Dossier")
    int32 TimesMet = 0;

    // Non-Met interactions witnessed/performed involving this NPC (trades, quest help, wrongs...).
    UPROPERTY(BlueprintReadOnly, SaveGame, Category = "Dossier")
    int32 DeedsWitnessed = 0;

    // The relation's warmth as of the last acquaintance event (display snapshot — the live value is the ledger's).
    UPROPERTY(BlueprintReadOnly, SaveGame, Category = "Dossier")
    float LastKnownWarmth = 0.0f;

    UPROPERTY(BlueprintReadOnly, SaveGame, Category = "Dossier")
    bool bDead = false;

    UPROPERTY(SaveGame)
    uint32 KillerNameHash = 0;

    UPROPERTY(SaveGame)
    double LastUpdateTime = 0.0;
};

USTRUCT()
struct FMythicNpcDossiers : public FFastArraySerializer {
    GENERATED_BODY()

    UPROPERTY(SaveGame)
    TArray<FMythicNpcDossier> Items;

    FMythicContactIndex Index;
    void PreReplicatedRemove(const TArrayView<int32> &, int32) { Index.ById.Reset(); }

    bool NetDeltaSerialize(FNetDeltaSerializeInfo &Info) {
        return FastArrayDeltaSerialize<FMythicNpcDossier, FMythicNpcDossiers>(Items, Info, *this);
    }
};

template<> struct TStructOpsTypeTraits<FMythicNpcDossiers> : TStructOpsTypeTraitsBase2<FMythicNpcDossiers> {
    enum { WithNetDeltaSerializer = true };
};

struct FMythicDossierRules {
    static void ApplyRelationEvent(FMythicNpcDossier &Row, const FMythicNpcRelation &Relation, EMythicNpcInteraction Interaction) {
        if (Interaction != EMythicNpcInteraction::Met) ++Row.DeedsWitnessed;
        Row.LastKnownWarmth = Relation.Warmth;
        if (Relation.Faction.IsValid()) {
            Row.Faction = Relation.Faction;
        }
    }
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FMythicOnDossiersChanged);

UCLASS(ClassGroup = (Mythic), meta = (BlueprintSpawnableComponent))
class MYTHIC_API UMythicDossierComponent : public UActorComponent {
    GENERATED_BODY()

public:
    UMythicDossierComponent();

    void ServerObserveNpc(const FMythicEntityId &EntityId, const FText &DisplayName, FGameplayTag Faction, FGameplayTag RoleTag);

    void ServerRecordNpcDeath(const FMythicEntityId &EntityId, uint32 KillerNameHash, const FText &DisplayName, FGameplayTag Faction,
                              FGameplayTag RoleTag, bool bUpsertIfMissing);

    void RestoreDossiers(const TArray<FMythicNpcDossier> &InDossiers);


    /** All dossier rows (the dossier UI's list source). */
    UFUNCTION(BlueprintPure, Category = "Dossier")
    const TArray<FMythicNpcDossier> &GetDossiers() const { return Dossiers.Items; }

    bool GetDossier(const FMythicEntityId &EntityId, FMythicNpcDossier &Out) const;

    UFUNCTION(BlueprintPure, Category = "Dossier")
    int32 GetDossierCount() const { return Dossiers.Items.Num(); }

    UPROPERTY(BlueprintAssignable, Category = "Dossier")
    FMythicOnDossiersChanged OnDossiersChanged;

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override;

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

    UPROPERTY(ReplicatedUsing = OnRep_Dossiers, SaveGame)
    FMythicNpcDossiers Dossiers;

    UFUNCTION()
    void OnRep_Dossiers();

private:
    void HandleRelationChanged(const FMythicNpcRelation &Relation, EMythicNpcInteraction Interaction);
    FDelegateHandle RelationChangedHandle;

    FMythicNpcDossier *Edit(const FMythicEntityId &Id, bool bCreate);
    void Publish(FMythicNpcDossier &Row);
};
