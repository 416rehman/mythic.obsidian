#pragma once

#include "Components/ActorComponent.h"
#include "Engine/AssetUserData.h"
#include "Engine/Level.h"
#include "World/Ownership/MythicOwnership.h"
#include "MythicSiteComponent.generated.h"

class UMythicEntityIdentityDefinition;
class UMythicLivingWorldSubsystem;
class UStaticMeshComponent;

/** One placed copy of a site, an area or a spawn point. */
USTRUCT()
struct MYTHIC_API FMythicSiteSpot {
    GENERATED_BODY()

    /** The placed copy's own identity. Saves refer to it. */
    UPROPERTY()
    FGuid Id;

    UPROPERTY()
    FTransform Pose;

    /** The world position players aim at. Only a site has one. */
    UPROPERTY()
    FVector Anchor = FVector::ZeroVector;
};

/**
 * Lets players act on a prop. In play a copy is one row in the world's list of sites and its meshes are shared, so a
 * thousand copies add no actors. Copies in a map without streaming cells stay actors and use the same row.
 */
UCLASS(Abstract)
class MYTHIC_API UMythicSiteComponent : public UActorComponent {
    GENERATED_BODY()

public:
    /** The name, icon and kind players read when they look at it. Its Stationary Mesh stays empty, because the prop brings its own meshes. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Site")
    TSoftObjectPtr<UMythicEntityIdentityDefinition> Identity;

    /**
     * Where players aim to get the prompt, in centimeters from the prop. Zero is just above its meshes and their
     * collision, which suits a chest. For something tall, drag the handle in the level to a point that can be seen from
     * every side people use it from, such as above a counter. Inside the collision, the prop hides its own prompt.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Site", meta = (MakeEditWidget))
    FVector AimPoint = FVector::ZeroVector;

    /**
     * Where players and NPCs stand while they use it, in centimeters from the prop. Drag the handles in the level onto
     * ground that people can walk to. Each spot holds one of them, and others wait until it is free. Leave it empty to
     * let any number use it from wherever they reach it. A bench with work for one needs one spot, and a trough needs several.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Site", meta = (MakeEditWidget))
    TArray<FVector> Places;

    /** Whose property it is. MythicProperty turns this into the present owner. */
    virtual FMythicOwnership GetOwnership() const { return {}; }

    /** The object that answers for the actions players can take here. */
    virtual UObject* FindProvider(const UMythicLivingWorldSubsystem& Living) const PURE_VIRTUAL(UMythicSiteComponent::FindProvider, return nullptr;);

    FMythicSiteSpot MakeSpot(const AActor& Prop) const;

    /** The world position players aim at. Body is around the meshes and collision of the copy that stands at Pose. */
    FVector FindAnchor(const FTransform& Pose, const FBox& Body) const;

    /** Around a mesh and its collision when it stands at Pose. */
    static FBox MeasureMesh(const UStaticMeshComponent& Mesh, const FTransform& Pose);

    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;

protected:
    /** Says what a designer still has to fill in. */
    virtual void FindProblems(TArray<FText>& Problems) const;
#endif
};

USTRUCT()
struct FMythicSiteSource {
    GENERATED_BODY()

    /** Settings shared by every spot. This component never joins a world. */
    UPROPERTY()
    TObjectPtr<UActorComponent> Settings;

    UPROPERTY()
    TArray<FMythicSiteSpot> Spots;
};

/** The sites, areas and spawn points taken from the props in one streaming cell. */
UCLASS()
class MYTHIC_API UMythicSiteCell final : public UAssetUserData {
    GENERATED_BODY()

public:
#if WITH_EDITOR
    /** Takes the component from its prop, or shares the settings of an equal one. */
    void Take(UActorComponent& Part, const FMythicSiteSpot& Spot);
#endif

    /** Calls Visit for every copy of one kind in a level. */
    template <typename T>
    static void VisitSpots(ULevel& Level, TFunctionRef<void(const T&, const FMythicSiteSpot&)> Visit) {
        const auto* Cell = Cast<UMythicSiteCell>(Level.GetAssetUserDataOfClass(StaticClass()));
        if (!Cell) return;
        for (const auto& Source : Cell->Sources) {
            const auto* Settings = Cast<T>(Source.Settings);
            if (!Settings) continue;
            for (const auto& Spot : Source.Spots) Visit(*Settings, Spot);
        }
    }

    UPROPERTY()
    TArray<FMythicSiteSource> Sources;
};
