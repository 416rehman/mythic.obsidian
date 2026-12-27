#pragma once

#include "CoreMinimal.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/MythicWorldFlagTypes.h"
#include "MythicWorldStateSubsystem.generated.h"

class UMythicLivingWorldSubsystem;

/** The flags of the world. The World Flags rules raise and clear them as things happen, and stories can do the same. */
UCLASS()
class MYTHIC_API UMythicWorldStateSubsystem : public UMythicAuthorityWorldSubsystem {
    GENERATED_BODY()

public:
    virtual void Initialize(FSubsystemCollectionBase &Collection) override;
    virtual void Deinitialize() override;

    /** SERVER: raises a flag for a faction, or for no faction in particular. */
    void ServerSetFlag(FGameplayTag Flag, FMythicFactionId Faction = FMythicFactionId());

    /** SERVER: takes a flag down, whatever raised it. */
    void ServerClearFlag(FGameplayTag Flag);

    bool HasFlag(FGameplayTag Flag) const { return WorldFlags.HasTag(Flag); }

    const FGameplayTagContainer &GetWorldFlags() const { return WorldFlags; }

    /** Why each flag is up, for saving and for a debugging view. */
    const TArray<FMythicRaisedWorldFlag> &GetRaised() const { return Raised; }
    /** SERVER: replaces every flag with what was saved. */
    void Restore(const TArray<FMythicRaisedWorldFlag> &Saved);

private:
    void ReadRecord();
    void Answer(const FGameplayTag &Event, FMythicFactionId Faction);
    void Refresh();

    UPROPERTY()
    TObjectPtr<UMythicLivingWorldSubsystem> Living;

    TArray<FMythicRaisedWorldFlag> Raised;
    /** Every flag in Raised, once. */
    FGameplayTagContainer WorldFlags;
    TArray<FMythicWorldEvent> Fresh;
    TArray<FMythicWorldEventSummary> Missed;
};
