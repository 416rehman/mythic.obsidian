#pragma once

#include "Components/SphereComponent.h"
#include "GameplayTagContainer.h"
#include "World/Entity/MythicEntityId.h"
#include "MythicAreaComponent.generated.h"

class AMythicPlayerController;
class UMythicAreas;

/**
 * A place that answers when a player walks into its sphere. It has no prompt, and players are not told where it is. In
 * play a copy is one row in the world's list of areas, so a thousand copies add no actors. Copies in a map without
 * streaming cells stay actors and use the same row.
 */
UCLASS(Abstract, HideCategories = (Collision, HLOD, Lighting, Navigation, Physics, Rendering, TextureStreaming))
class MYTHIC_API UMythicAreaComponent : public USphereComponent {
    GENERATED_BODY()

public:
    UMythicAreaComponent();

    /** Acts on a player who is inside. False to be asked again while they stay, true when this visit is over for them. */
    virtual bool Visit(AMythicPlayerController& Visitor, const FMythicEntityId& Id, const FSphere& Place, UMythicAreas& Areas) const
        PURE_VIRTUAL(UMythicAreaComponent::Visit, return true;);

    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif

protected:
    /** Tells quests and perks that the player reached a place. */
    static void Report(AMythicPlayerController& Visitor, FGameplayTag Place);

#if WITH_EDITOR
    /** Says what a designer still has to fill in. */
    virtual void FindProblems(TArray<FText>& Problems) const;
#endif
};
