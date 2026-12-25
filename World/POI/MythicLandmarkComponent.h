#pragma once

#include "GameplayTagContainer.h"
#include "World/Areas/MythicAreaComponent.h"
#include "MythicLandmarkComponent.generated.h"

/** A landmark. The first player to reach it puts it on everybody's map in this world. */
UCLASS(ClassGroup = "Mythic", meta = (BlueprintSpawnableComponent, DisplayName = "Mythic Landmark"))
class MYTHIC_API UMythicLandmarkComponent final : public UMythicAreaComponent {
    GENERATED_BODY()

public:
    UMythicLandmarkComponent();

    /** The kind of place, such as a ruin or a shrine. It sets the map icon, and quests can ask players to reach a kind. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Landmark", meta = (Categories = "POI"))
    FGameplayTag Kind;

    /** What players read on the map and when they discover it, such as Sunken Temple. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Landmark")
    FText DisplayName;

    virtual bool Visit(AMythicPlayerController& Visitor, const FMythicEntityId& Id, const FSphere& Place, UMythicAreas& Areas) const override;

protected:
#if WITH_EDITOR
    virtual void FindProblems(TArray<FText>& Problems) const override;
#endif
};
