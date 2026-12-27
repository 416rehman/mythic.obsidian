#pragma once

#include "CoreMinimal.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/EmergentQuests/MythicEmergentQuestRules.h"
#include "MythicEmergentQuestSubsystem.generated.h"

class UItemDefinition;
class UMythicLivingWorldSubsystem;
class UObjectiveDefinition;

/**
 * Quests that factions ask for when something happens to them. The faction sets the reward aside when it asks and gets it back
 * when nobody helps. Players and NPCs from outside the faction work on the same quest and share its reward.
 */
UCLASS()
class MYTHIC_API UMythicEmergentQuestSubsystem : public UMythicAuthorityWorldSubsystem {
    GENERATED_BODY()

public:
    /** Bump with LivingWorldSaveVersion on any change to the serialized layout. */
    static constexpr int32 SaveVersion = 1;
    using FCheckpoint = TArray<FMythicQuestOffer>;

    virtual void Initialize(FSubsystemCollectionBase &Collection) override;
    virtual void Deinitialize() override;

    TConstArrayView<FMythicQuestOffer> GetOffers() const { return Offers; }
    /** Kind, giver, target, progress and coins of each quest in plain words, for a debugging view. */
    TArray<FString> Describe() const;

    /** Answers new events, counts new deaths, tells players nearby and settles what is done or too late. */
    void Step();

    bool CaptureCheckpoint(FCheckpoint &Pending) const {
        Pending = Offers;
        return true;
    }
    static void SerializeCheckpoint(FArchive &Ar, FCheckpoint &Pending);
    void InstallCheckpoint(FCheckpoint &&Pending);

private:
    void CountDeath(const FMythicWorldEvent &Death);
    void CountGoods(FMythicFactionId Side, const UItemDefinition &Goods, int32 Units, const FMythicEntityId &Who);
    void Ask(const FMythicEmergentQuestRule &Rule, const FMythicWorldEvent &Event);
    void AskForWar(const FMythicEmergentQuestRule &Rule, FMythicFactionId Side, FMythicFactionId Enemy, double Since);
    /** Sets the reward aside and offers the task, unless the giver asks for the same already. */
    void Post(const FMythicEmergentQuestRule &Rule, FMythicQuestOffer &&Offer, double Since);
    void TellPlayers();
    /** Pays the helpers who can be found. True when nobody is left to pay. */
    bool PayHelpers(FMythicQuestOffer &Offer, const FMythicEmergentQuestRule &Rule);
    /** Ends the offer for everybody who heard of it and gives what is left of the coins back. */
    void Close(int32 Index);
    void ShowProgress(const FMythicQuestOffer &Offer) const;

    bool MayHelp(const FMythicQuestOffer &Offer, const FMythicEntityId &Who) const;
    FMythicWorldCause MakeCause(const FMythicQuestOffer &Offer, const FMythicEntityId &Who) const;
    UObjectiveDefinition &MakeObjective(const FMythicQuestOffer &Offer, const FMythicEmergentQuestRule &Rule);

    UPROPERTY()
    TObjectPtr<UMythicLivingWorldSubsystem> Living;

    /** What the players' quest lists show, by offer. It is made again after a load. */
    UPROPERTY()
    TMap<FGuid, TObjectPtr<UObjectiveDefinition>> Objectives;

    TArray<FMythicQuestOffer> Offers;
    TArray<FMythicWorldEvent> Fresh;
    TArray<FMythicWorldEventSummary> Missed;
    uint64 CadenceHandle = 0;
};
