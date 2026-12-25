#pragma once

#include "Interaction/ContextActions/MythicContextActionProvider.h"
#include "Mass/EntityHandle.h"
#include "World/Entity/MythicEntityId.h"
#include "MythicSpoor.generated.h"

class UMythicEntityIdentityDefinition;
class UMythicLivingWorldSubsystem;

/** The trails of hunted NPCs. A trail is one record with one set of tracks, which moves closer to the quarry each time somebody reads it. */
UCLASS()
class MYTHIC_API UMythicSpoor final : public UObject, public IMythicContextActionProvider {
    GENERATED_BODY()

public:
    void Initialize(UMythicLivingWorldSubsystem& InLiving);

    /** Leaves the first tracks on the way from a hunter to the quarry. The id is not valid when no ground there can hold them. */
    FMythicEntityId Leave(const FVector& Hunter, FMassEntityHandle Quarry);
    void Forget(const FMythicEntityId& Trail);

    /** Where the tracks of a trail are now, or null once it is read to its end or has faded. */
    const FVector* Find(const FMythicEntityId& Trail) const;

    virtual void GatherContextActions_Implementation(AController* Viewer, FMythicEntityPresentationInstance Subject,
        TArray<FMythicContextActionOffer>& Offers) const override;
    virtual bool CanExecuteContextAction_Implementation(AController* Viewer, FMythicEntityPresentationInstance Subject,
        FGameplayTag Action, int64 Revision, FGameplayTag& Failure) const override;
    virtual bool ExecuteContextAction_Implementation(AController* Viewer, FMythicEntityPresentationInstance Subject,
        FGameplayTag Action, int64 Revision, FGameplayTag& Failure) override;

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend struct FMythicSpoorTestAccess;
#endif
    struct FTrail {
        FMassEntityHandle Quarry;
        FVector Tracks = FVector::ZeroVector;
        /** World time in seconds. */
        double FadesAt = 0.;
    };

    /** The ground one step closer to the quarry. Not set when nobody could walk there. */
    TOptional<FVector> FindNext(const FMythicEntityId& Id, const FTrail& Trail, const FVector& From) const;
    void Show(const FMythicEntityId& Id, FTrail& Trail, const FVector& Tracks);
    TOptional<FVector> FindQuarry(const FTrail& Trail) const;
    void Fade();
    void ScheduleFade();

    UPROPERTY(Transient)
    TObjectPtr<UMythicLivingWorldSubsystem> Living;

    UPROPERTY(Transient)
    TObjectPtr<UMythicEntityIdentityDefinition> Look;

    UPROPERTY(Transient)
    TObjectPtr<UMythicContextActionDefinition> ReadAction;

    TMap<FMythicEntityId, FTrail> Trails;
    uint64 FadeHandle = 0;
};
