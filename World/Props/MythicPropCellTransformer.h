#pragma once

#include "WorldPartition/WorldPartitionRuntimeCellTransformer.h"
#include "MythicPropCellTransformer.generated.h"

/**
 * Turns the props of a streaming cell into shared instances, both in Play In Editor and in a cook. A prop is a placed
 * mesh, or a Blueprint of meshes, lights, effects and a site with no graph. The level keeps the placed actors for editing.
 */
UCLASS(meta = (DisplayName = "Mythic Props"))
class MYTHIC_API UMythicPropCellTransformer final : public UWorldPartitionRuntimeCellTransformer {
    GENERATED_BODY()

#if WITH_EDITOR
public:
    virtual void Transform(ULevel* Level) override;

    /** Says what keeps every copy of this prop an actor in play, or gives each copy an unlimited light or effect. */
    static void FindProblems(const AActor& Prop, TArray<FText>& Problems);
    static void FindProblems(const UActorComponent& Part, TArray<FText>& Problems);

private:
    /** Empty when the prop can become instances. */
    FText FindObstacle(const AActor& Prop) const;

    TSet<AActor*> FindProps(const ULevel& Level) const;
#endif
};
