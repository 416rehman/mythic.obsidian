#pragma once

#include "GameplayTagContainer.h"
#include "World/Areas/MythicAreaComponent.h"
#include "MythicQuestLocationComponent.generated.h"

/** A place that quests can send players to. */
UCLASS(ClassGroup = "Mythic", meta = (BlueprintSpawnableComponent, DisplayName = "Mythic Quest Location"))
class MYTHIC_API UMythicQuestLocationComponent final : public UMythicAreaComponent {
    GENERATED_BODY()

public:
    /** The name quests use for this place. An objective counts an arrival here when its Required Payload Tag is the same. Every visit counts, so a quest taken later still works. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Quest Location")
    FGameplayTag Location;

    virtual bool Visit(AMythicPlayerController& Visitor, const FMythicEntityId& Id, const FSphere& Place, UMythicAreas& Areas) const override;

protected:
#if WITH_EDITOR
    virtual void FindProblems(TArray<FText>& Problems) const override;
#endif
};
