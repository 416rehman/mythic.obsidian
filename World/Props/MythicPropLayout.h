#pragma once

#include "AI/NavigationModifier.h"
#include "Components/StaticMeshComponent.h"
#include "ISMPartition/ISMComponentDescriptor.h"
#include "NavAreas/NavArea_Null.h"

class UInstancedStaticMeshComponent;
class UMythicInfluenceSourceComponent;
class UMythicPropScheduleComponent;
class UMythicSiteComponent;

/** Meshes that can share one component. The engine's description leaves out the last three settings. */
struct FMythicPropMeshKey {
    explicit FMythicPropMeshKey(const UStaticMeshComponent& Mesh);

    void InitComponent(UInstancedStaticMeshComponent& Instances) const;

    bool operator==(const FMythicPropMeshKey& Other) const = default;
    friend uint32 GetTypeHash(const FMythicPropMeshKey& Key) { return GetTypeHash(Key.Shared); }

    FISMComponentDescriptor Shared;
    TEnumAsByte<ECanBeCharacterBase> StepUp;
    float DrawDistance;
    TArray<FName> Tags;
};

/** What a prop Blueprint is made of, read from its class without an actor. Valid while the class is loaded. */
struct MYTHIC_API FMythicPropLayout {
    template <typename ComponentType>
    struct TPart {
        const ComponentType* Settings;
        /** The part's place in the prop. */
        FTransform Pose;
    };

    explicit FMythicPropLayout(UClass& Prop);

    /** True for the parts that a schedule switches. */
    static bool Burns(const UActorComponent& Part);
    /** True for the parts that a machine without a camera never needs: whatever burns, and decals. */
    static bool NeedsCamera(const UActorComponent& Part);

    /** Where nobody can walk while a copy stands at Pose. */
    TArray<FAreaNavModifier> FindObstacles(const FTransform& Pose) const;
    /** The same for one mesh, unless its collision lets walkers through. Area says who can still plan a route there. */
    static void AddObstacles(const UStaticMeshComponent& Mesh, const FTransform& Pose, TArray<FAreaNavModifier>& Obstacles,
        TSubclassOf<UNavArea> Area = UNavArea_Null::StaticClass());

    TArray<TPart<UStaticMeshComponent>> Meshes;
    TArray<TPart<USceneComponent>> Flames;
    const UMythicPropScheduleComponent* Schedule = nullptr;
    /** Null for a prop that does nothing to the place around it. */
    const UMythicInfluenceSourceComponent* Influence = nullptr;
    /** Null for a prop that players cannot act on. */
    const UMythicSiteComponent* Site = nullptr;
    /** Around every mesh and its collision, in the prop's own space. */
    FBox Body = FBox(ForceInit);
};
