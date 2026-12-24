#include "Itemization/Loot/MythicWorldItemVisualSubsystem.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/MythicLootSettings.h"
#include "Kismet/GameplayStatics.h"
#include "Mythic.h"
#include "NiagaraComponent.h"
#include "NiagaraDataInterfaceArrayFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Replication/MythicMassViewers.h"
#include "Replication/MythicNpcReplication.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundBase.h"
#include "World/Clock/MythicClockSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicWorldItemVisualSubsystem)

namespace {
FTransform FindPose(const FMythicShownItem& Item, double Now) {
    auto Pose = Item.Rest;
    if (Item.Throw) Pose.SetLocation(Item.Throw->Sample(Now));
    return UMythicWorldItemVisualSubsystem::LayDown(Item.Mesh->GetBoundingBox(), GetDefault<UMythicLootSettings>()->WorldItems.UprightRatio) * Pose;
}

/** The mesh has no collision, because players aim at the row, and nothing walks around an item. */
template<typename T>
T* AddPart(UWorld& World) {
    auto* Part = NewObject<T>(World.GetWorldSettings(), NAME_None, RF_Transient);
    Part->SetMobility(EComponentMobility::Movable);
    Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Part->SetCanEverAffectNavigation(false);
    return Part;
}
}

bool UMythicWorldItemVisualSubsystem::ShouldCreateSubsystem(UObject* Outer) const {
    return !IsRunningDedicatedServer() && Super::ShouldCreateSubsystem(Outer);
}

bool UMythicWorldItemVisualSubsystem::DoesSupportWorldType(EWorldType::Type Type) const {
    return Type == EWorldType::Game || Type == EWorldType::PIE;
}

TStatId UMythicWorldItemVisualSubsystem::GetStatId() const {
    RETURN_QUICK_DECLARE_CYCLE_STAT(UMythicWorldItemVisualSubsystem, STATGROUP_Tickables);
}

void UMythicWorldItemVisualSubsystem::Deinitialize() {
    Items.Reset();
    Flying.Reset();
    Super::Deinitialize();
}

FTransform UMythicWorldItemVisualSubsystem::LayDown(const FBox& Bounds, float UprightRatio) {
    const FVector Size = Bounds.GetSize();
    FQuat Turn = FQuat::Identity;
    if (Size.Z > UprightRatio * FMath::Min(Size.X, Size.Y)) {
        const FVector Narrow = Size.X < Size.Y ? FVector::ForwardVector : FVector::RightVector;
        Turn = FQuat::FindBetweenNormals(Narrow, FVector::UpVector);
    }
    const FBox Turned = Bounds.TransformBy(FTransform(Turn));
    return FTransform(Turn, -FVector(FVector2D(Turned.GetCenter()), Turned.Min.Z));
}

void UMythicWorldItemVisualSubsystem::Show(FMassEntityHandle Row, const FMythicNpcView& View) {
    if (GetWorld()->IsNetMode(NM_DedicatedServer)) return;
    const auto* Definition = UItemDefinition::FindLoaded(View.Frame.Item);
    if (!Definition) {
        UE_LOG(Myth, Error, TEXT("Item %s on the ground is not loaded"), *View.Frame.Item.ToString());
        return;
    }
    auto& Item = Items.Add(Row);
    Item.Definition = Definition;
    Item.Rest = View.Frame.Pose();
    const auto& Throw = View.Frame.Motion.Flight;
    if (Throw && UMythicClockSubsystem::Now(*GetWorld()) < Throw->Takeoff + Throw->Duration) {
        Item.Throw = Throw;
        Flying.Add(Row);
    }
    NextGlow = 0.;
    const auto& Mesh = Definition->WorldMesh;
    if (Mesh.IsNull()) return;
    if (Mesh.IsValid()) {
        Item.Mesh = Mesh.Get();
        Build(Row);
        return;
    }
    UAssetManager::GetStreamableManager().RequestAsyncLoad(Mesh.ToSoftObjectPath(), FStreamableDelegate::CreateWeakLambda(this, [this, Row, Mesh] {
        // The item can leave while its mesh loads.
        auto* Waiting = Items.Find(Row);
        if (!Waiting || Waiting->Mesh.IsValid()) return;
        Waiting->Mesh = Mesh.Get();
        if (Waiting->Mesh.IsValid()) Build(Row);
        else UE_LOG(Myth, Error, TEXT("%s, the mesh of an item on the ground, did not load"), *Mesh.ToString());
    }));
}

void UMythicWorldItemVisualSubsystem::Build(FMassEntityHandle Row) {
    auto& Item = Items.FindChecked(Row);
    auto& Meshes = Shared.FindOrAdd(Item.Mesh.Get());
    if (!Meshes) {
        Meshes = AddPart<UInstancedStaticMeshComponent>(*GetWorld());
        Meshes->SetStaticMesh(Item.Mesh.Get());
        Meshes->RegisterComponentWithWorld(GetWorld());
    }
    Item.Instance = Meshes->AddInstanceById(FindPose(Item, UMythicClockSubsystem::Now(*GetWorld())), true);
    if (Marked == Row) Highlight(Row);
}

void UMythicWorldItemVisualSubsystem::Hide(FMassEntityHandle Row) {
    FMythicShownItem Item;
    if (!Items.RemoveAndCopyValue(Row, Item)) return;
    Flying.Remove(Row);
    NextGlow = 0.;
    if (Marked == Row) Highlight({});
    if (Item.Instance.IsValid()) Shared.FindChecked(Item.Mesh.Get())->RemoveInstanceById(Item.Instance);
}

void UMythicWorldItemVisualSubsystem::Highlight(FMassEntityHandle Row) {
    Marked = Row;
    const auto* Item = Items.Find(Row);
    auto* Overlay = GetDefault<UMythicLootSettings>()->WorldItemFocusOverlayMaterial.Get();
    if (!Item || !Item->Instance.IsValid() || !Overlay) {
        if (Mark) Mark->SetVisibility(false);
        return;
    }
    if (!Mark) {
        Mark = AddPart<UStaticMeshComponent>(*GetWorld());
        Mark->SetCastShadow(false);
        Mark->SetOverlayMaterial(Overlay);
        Mark->RegisterComponentWithWorld(GetWorld());
    }
    Mark->SetStaticMesh(Item->Mesh.Get());
    Mark->SetWorldTransform(FindPose(*Item, UMythicClockSubsystem::Now(*GetWorld())));
    Mark->SetVisibility(true);
}

void UMythicWorldItemVisualSubsystem::Tick(float DeltaSeconds) {
    Super::Tick(DeltaSeconds);
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicWorldItemVisuals);
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    for (auto It = Flying.CreateIterator(); It; ++It) {
        auto& Item = Items.FindChecked(*It);
        if (Now >= Item.Throw->Takeoff + Item.Throw->Duration) {
            Item.Throw.Reset();
            Land(Item);
        }
        if (Item.Instance.IsValid()) {
            const auto Pose = FindPose(Item, Now);
            Shared.FindChecked(Item.Mesh.Get())->UpdateInstanceTransformById(Item.Instance, Pose, true);
            if (Marked == *It && Mark) Mark->SetWorldTransform(Pose);
        }
        if (!Item.Throw) It.RemoveCurrent();
    }
    if (GetWorld()->GetRealTimeSeconds() >= NextGlow) Glow();
}

void UMythicWorldItemVisualSubsystem::Land(const FMythicShownItem& Item) {
    const auto& Settings = GetDefault<UMythicLootSettings>()->WorldItems;
    auto* Attenuation = Settings.SoundAttenuation.Get();
    const auto Play = [&](USoundBase* Sound) {
        if (Sound) UGameplayStatics::PlaySoundAtLocation(this, Sound, Item.Rest.GetLocation(), 1.f, 1.f, 0.f, Attenuation);
    };
    Play(Settings.LandingSound.Get());
    const auto* Rarity = Item.Definition.IsValid() ? Settings.Rarities.Find(Item.Definition->Rarity) : nullptr;
    if (Rarity) Play(Rarity->LandingSound.Get());
}

void UMythicWorldItemVisualSubsystem::Glow() {
    const auto& Settings = GetDefault<UMythicLootSettings>()->WorldItems;
    NextGlow = GetWorld()->GetRealTimeSeconds() + Settings.GlowInterval;
    TArray<FVector> Places;
    TArray<FLinearColor> Colors;
    TArray<float> Heights;
    const auto& Viewers = FMythicMassViewers::Read(*GetWorld());
    for (const auto& [Row, Item] : Items) {
        const auto* Rarity = !Item.Throw && Item.Definition.IsValid() ? Settings.Rarities.Find(Item.Definition->Rarity) : nullptr;
        const FVector Place = Item.Rest.GetLocation();
        if (!Rarity || Viewers.LocalEyeDistanceSquared(Place) > FMath::Square(Settings.GlowDistance)) continue;
        Places.Add(Place);
        Colors.Add(Rarity->Glow);
        Heights.Add(Rarity->BeamHeight);
    }
    if (Places.IsEmpty() && !bGlows) return;
    if (!Effect) {
        auto* System = Settings.Glow.Get();
        if (!System) return;
        Effect = NewObject<UNiagaraComponent>(GetWorld()->GetWorldSettings(), NAME_None, RF_Transient);
        Effect->SetAsset(System);
        Effect->SetAutoActivate(false);
        // One effect covers the whole world, so its own distance from the camera says nothing about the items.
        Effect->SetAllowScalability(false);
        Effect->RegisterComponentWithWorld(GetWorld());
    }
    UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayPosition(Effect, TEXT("Places"), Places);
    UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayColor(Effect, TEXT("Colors"), Colors);
    UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayFloat(Effect, TEXT("Heights"), Heights);
    if (Places.IsEmpty()) Effect->Deactivate();
    else if (!bGlows) Effect->Activate();
    bGlows = !Places.IsEmpty();
}
