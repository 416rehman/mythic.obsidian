#pragma once

#include "InstanceDataTypes.h"
#include "Mass/EntityHandle.h"
#include "Mass/MythicNpcFlightPath.h"
#include "Subsystems/WorldSubsystem.h"
#include "MythicWorldItemVisualSubsystem.generated.h"

class UInstancedStaticMeshComponent;
class UItemDefinition;
class UNiagaraComponent;
class UStaticMesh;
class UStaticMeshComponent;
struct FMythicNpcView;

/** One item on the ground, while its row is near. */
struct FMythicShownItem {
    TWeakObjectPtr<const UItemDefinition> Definition;
    FTransform Rest;
    /** Set until the item lands. */
    TOptional<FMythicNpcFlightPath> Throw;
    /** Null while the mesh loads, or when the item has none. */
    TWeakObjectPtr<UStaticMesh> Mesh;
    FPrimitiveInstanceId Instance;
};

/** Draws the items on the ground from their rows. Items with the same mesh share one component, and all glows share one effect. */
UCLASS()
class MYTHIC_API UMythicWorldItemVisualSubsystem final : public UTickableWorldSubsystem {
    GENERATED_BODY()

public:
    virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
    virtual bool DoesSupportWorldType(EWorldType::Type Type) const override;
    virtual void Deinitialize() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual bool IsTickable() const override { return !Items.IsEmpty() || bGlows; }
    virtual TStatId GetStatId() const override;

    void Show(FMassEntityHandle Row, const FMythicNpcView& View);
    void Hide(FMassEntityHandle Row);
    /** Marks the one item a local player looks at. An empty row clears the mark. */
    void Highlight(FMassEntityHandle Row);

    const TMap<FMassEntityHandle, FMythicShownItem>& GetItems() const { return Items; }
    const UNiagaraComponent* GetLootGlows() const { return Effect.Get(); }

    /** Puts a mesh on the ground with its middle over the origin. A tall and narrow one lies on its broad side. */
    static FTransform LayDown(const FBox& Bounds, float UprightRatio);

private:
    void Build(FMassEntityHandle Row);
    void Land(const FMythicShownItem& Item);
    void Glow();

    TMap<FMassEntityHandle, FMythicShownItem> Items;
    TSet<FMassEntityHandle> Flying;

    UPROPERTY(Transient)
    TMap<TObjectPtr<UStaticMesh>, TObjectPtr<UInstancedStaticMeshComponent>> Shared;

    UPROPERTY(Transient)
    TObjectPtr<UStaticMeshComponent> Mark;

    UPROPERTY(Transient)
    TObjectPtr<UNiagaraComponent> Effect;

    FMassEntityHandle Marked;
    bool bGlows = false;
    double NextGlow = 0.;
};
