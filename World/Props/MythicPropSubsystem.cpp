#include "World/Props/MythicPropSubsystem.h"

#include "AI/Navigation/NavigationRelevantData.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/LocalLightComponent.h"
#include "Engine/Level.h"
#include "FXSystemComponent.h"
#include "GameFramework/WorldSettings.h"
#include "Itemization/Inventory/Fragments/Passive/PlaceableFragment.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Mythic.h"
#include "NavigationSystem.h"
#include "Replication/MythicMassViewers.h"
#include "Settings/MythicClockSettings.h"
#include "System/MythicAssetManager.h"
#include "UnrealEngine.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Props/MythicPropLayout.h"
#include "World/Props/MythicPropScheduleComponent.h"
#include "World/Sites/MythicSiteComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicPropSubsystem)

namespace {
float DrawDistanceScale(const USceneComponent& Settings) {
    static const auto* LightScale = IConsoleManager::Get().FindConsoleVariable(TEXT("r.LightMaxDrawDistanceScale"));
    return Settings.IsA<ULightComponent>() ? LightScale->GetFloat() : GetCachedScalabilityCVars().ViewDistanceScale;
}

bool IsNear(TConstArrayView<FVector> Eyes, const FVector& Location, double Range) {
    return Eyes.ContainsByPredicate([&](const FVector& Eye) { return FVector::DistSquared(Eye, Location) <= FMath::Square(Range); });
}

void Discard(FMythicPropFlame& Flame) {
    if (IsValid(Flame.Component)) Flame.Component->DestroyComponent();
    Flame = {};
}

FSoftObjectPath FindItemPath(FName Item) {
    return UMythicAssetManager::Get().GetPrimaryAssetPath(FPrimaryAssetId(UMythicAssetManager::ItemDefinitionType, Item));
}

const UPlaceableFragment* FindPlaceable(const FSoftObjectPath& ItemPath) {
    auto* Definition = Cast<UItemDefinition>(ItemPath.ResolveObject());
    return Definition ? UItemDefinition::GetFragment<UPlaceableFragment>(Definition) : nullptr;
}
}

bool UMythicPropSubsystem::DoesSupportWorldType(EWorldType::Type Type) const {
    return Type == EWorldType::Game || Type == EWorldType::PIE;
}

TStatId UMythicPropSubsystem::GetStatId() const {
    RETURN_QUICK_DECLARE_CYCLE_STAT(UMythicPropSubsystem, STATGROUP_Tickables);
}

void UMythicPropSubsystem::OnWorldBeginPlay(UWorld& World) {
    Super::OnWorldBeginPlay(World);
    if (World.GetNetMode() == NM_DedicatedServer) return;
    FWorldDelegates::LevelAddedToWorld.AddUObject(this, &ThisClass::AddLevel);
    FWorldDelegates::PreLevelRemovedFromWorld.AddUObject(this, &ThisClass::RemoveLevel);
    for (auto* Level : World.GetLevels()) AddLevel(Level, &World);
}

void UMythicPropSubsystem::Deinitialize() {
    FWorldDelegates::LevelAddedToWorld.RemoveAll(this);
    FWorldDelegates::PreLevelRemovedFromWorld.RemoveAll(this);
    Cells.Reset();
    Copies.Reset();
    Super::Deinitialize();
}

void UMythicPropSubsystem::AddLevel(ULevel* Level, UWorld* World) {
    if (World != GetWorld() || !Level) return;
    const auto* Cell = Cast<UMythicPropCell>(Level->GetAssetUserDataOfClass(UMythicPropCell::StaticClass()));
    if (Cell && !Cells.ContainsByPredicate([Cell](const FMythicShownPropCell& Row) { return Row.Cell == Cell; })) AddCell(*Cell);
}

void UMythicPropSubsystem::RemoveLevel(ULevel* Level, UWorld* World) {
    if (World != GetWorld() || !Level) return;
    if (const auto* Cell = Cast<UMythicPropCell>(Level->GetAssetUserDataOfClass(UMythicPropCell::StaticClass()))) RemoveCell(*Cell);
}

void UMythicPropSubsystem::AddCell(const UMythicPropCell& Cell) {
    auto& Shown = Cells.AddDefaulted_GetRef();
    Shown.Cell = &Cell;
    for (const auto& Source : Cell.Sources) Shown.Flames.AddDefaulted(Source.Spots.Num());
}

void UMythicPropSubsystem::RemoveCell(const UMythicPropCell& Cell) {
    const int32 Index = Cells.IndexOfByPredicate([&Cell](const FMythicShownPropCell& Row) { return Row.Cell == &Cell; });
    if (Index == INDEX_NONE) return;
    for (auto& Flame : Cells[Index].Flames) Discard(Flame);
    Cells.RemoveAtSwap(Index);
}

const FMythicPropLayout* UMythicPropSubsystem::FindLayout(FName Item) {
    if (const auto* Kind = Kinds.Find(Item)) return Kind->Layout.Get();
    const auto* Placeable = FindPlaceable(FindItemPath(Item));
    auto* Prop = Placeable ? Placeable->DeployedActorClass.Get() : nullptr;
    if (!Prop) return nullptr;
    auto& Kind = Kinds.Add(Item);
    Kind.Prop = Prop;
    Kind.Layout = MakeShared<FMythicPropLayout>(*Prop);
    return Kind.Layout.Get();
}

void UMythicPropSubsystem::Load(FName Item, FSimpleDelegate Ready) {
    if (FindLayout(Item)) {
        Ready.ExecuteIfBound();
        return;
    }
    auto Missing = FindItemPath(Item);
    if (const auto* Placeable = FindPlaceable(Missing)) Missing = Placeable->DeployedActorClass.ToSoftObjectPath();
    if (Missing.IsNull() || Missing.ResolveObject()) {
        UE_LOG(Myth, Error, TEXT("Item %s does not become a prop"), *Item.ToString());
        return;
    }
    UAssetManager::GetStreamableManager().RequestAsyncLoad(Missing, FStreamableDelegate::CreateWeakLambda(this, [this, Item, Missing, Ready] {
        if (Missing.ResolveObject()) Load(Item, Ready);
        else UE_LOG(Myth, Error, TEXT("%s, the prop of item %s, did not load"), *Missing.ToString(), *Item.ToString());
    }));
}

void UMythicPropSubsystem::Show(FMassEntityHandle Row, FName Item, const FTransform& Stand) {
    Copies.Add(Row, {Item, Stand});
    Load(Item, FSimpleDelegate::CreateWeakLambda(this, [this, Row] { Build(Row); }));
}

void UMythicPropSubsystem::Build(FMassEntityHandle Row) {
    auto* Copy = Copies.Find(Row);
    // The row can leave while its prop loads, or come back and ask twice.
    if (!Copy || !Copy->Instances.IsEmpty()) return;
    auto* World = GetWorld();
    auto& Kind = Kinds.FindChecked(Copy->Item);
    const auto& Layout = *Kind.Layout;
    if (Kind.Meshes.IsEmpty()) {
        for (const auto& Part : Layout.Meshes) {
            auto* Shared = NewObject<UInstancedStaticMeshComponent>(World->GetWorldSettings(), NAME_None, RF_Transient);
            FMythicPropMeshKey(*Part.Settings).InitComponent(*Shared);
            Shared->SetMobility(EComponentMobility::Static);
            // Only obstacles change the navigation mesh in play.
            Shared->SetCanEverAffectNavigation(false);
            Shared->RegisterComponentWithWorld(World);
            Kind.Meshes.Add(Shared);
        }
    }
    // The row stands under the point players aim at.
    auto Pose = Copy->Row;
    if (Layout.Site) Pose.AddToTranslation(-Pose.TransformVector(FVector(FVector2D(Layout.Site->AimPoint), 0.)));
    for (int32 Index = 0; Index < Kind.Meshes.Num(); ++Index) {
        Copy->Instances.Add(Kind.Meshes[Index]->AddInstanceById(Layout.Meshes[Index].Pose * Pose, true));
    }
    if (!World->IsNetMode(NM_Client)) Copy->Obstacle = BlockRoutes(Layout.FindObstacles(Pose));
    if (World->IsNetMode(NM_DedicatedServer) || Layout.Flames.IsEmpty()) return;
    Copy->Flames.Reset(NewObject<UMythicPropCell>(this));
    for (const auto& Part : Layout.Flames) {
        const bool bTimed = Layout.Schedule && FMythicPropLayout::Burns(*Part.Settings);
        auto Spot = bTimed ? Layout.Schedule->MakeSpot(Pose.GetLocation()) : FMythicPropSpot();
        Spot.Pose = Part.Pose * Pose;
        auto& Source = Copy->Flames->Sources.AddDefaulted_GetRef();
        Source.Settings = const_cast<USceneComponent*>(Part.Settings);
        Source.Spots.Add(Spot);
    }
    AddCell(*Copy->Flames);
}

FNavigationElementHandle UMythicPropSubsystem::BlockRoutes(TArray<FAreaNavModifier> Obstacles) {
    if (Obstacles.IsEmpty()) return {};
    FBox Bounds(ForceInit);
    for (const auto& Obstacle : Obstacles) Bounds += Obstacle.GetBounds();
    FNavigationElement Element(*this, NextObstacle++);
    Element.SetBounds(Bounds);
    Element.NavigationDataExportDelegate.BindLambda([Obstacles = MoveTemp(Obstacles)](const FNavigationElement&, FNavigationRelevantData& Data) {
        for (const auto& Obstacle : Obstacles) Data.Modifiers.Add(Obstacle);
    });
    return UNavigationSystemV1::AddNavigationElement(GetWorld(), MoveTemp(Element));
}

void UMythicPropSubsystem::Hide(FMassEntityHandle Row) {
    FMythicPlacedPropCopy Copy;
    if (!Copies.RemoveAndCopyValue(Row, Copy) || Copy.Instances.IsEmpty()) return;
    const auto& Meshes = Kinds.FindChecked(Copy.Item).Meshes;
    for (int32 Index = 0; Index < Meshes.Num(); ++Index) Meshes[Index]->RemoveInstanceById(Copy.Instances[Index]);
    if (Copy.Obstacle.IsValid()) UNavigationSystemV1::RemoveNavigationElement(GetWorld(), Copy.Obstacle);
    if (Copy.Flames) RemoveCell(*Copy.Flames);
}

void UMythicPropSubsystem::AddActor(const UMythicPropScheduleComponent& Schedule) {
    if (GetWorld()->GetNetMode() == NM_DedicatedServer) return;
    auto* Prop = Schedule.GetOwner();
    Actors.Add({Prop, Schedule.MakeSpot(Prop->GetActorLocation())});
}

float UMythicPropSubsystem::ReadDrawDistance(const USceneComponent& Settings) {
    if (const auto* Light = Cast<ULightComponent>(&Settings)) return Light->MaxDrawDistance;
    // Unreal fades a decal by its size on screen, so it has no distance of its own.
    const auto* Effect = Cast<UPrimitiveComponent>(&Settings);
    return Effect ? Effect->LDMaxDrawDistance : 0.f;
}

void UMythicPropSubsystem::Tick(float DeltaSeconds) {
    Super::Tick(DeltaSeconds);
    if (const auto* Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>()) {
        Refresh(FMythicMassViewers::Read(*GetWorld()).LocalEyes(), Clock->GetWorldTime());
    }
}

void UMythicPropSubsystem::Refresh(TConstArrayView<FVector> Eyes, double WorldTime) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicProps);
    const auto& Clock = *GetDefault<UMythicClockSettings>();
    for (auto It = Actors.CreateIterator(); It; ++It) {
        const auto* Prop = It->Actor.Get();
        const bool bBurns = It->Spot.Burns(Clock, WorldTime);
        if (!Prop) It.RemoveCurrentSwap();
        else if (It->bBurning != bBurns) {
            It->bBurning = bBurns;
            Prop->ForEachComponent<ULocalLightComponent>(false, [bBurns](auto* Light) { Light->SetVisibility(bBurns); });
            Prop->ForEachComponent<UFXSystemComponent>(false, [bBurns](auto* Effect) { Effect->SetActive(bBurns); });
        }
    }
    for (auto& Shown : Cells) {
        const auto* Cell = Shown.Cell.Get();
        if (!Cell) continue;
        int32 Index = 0;
        for (const auto& Source : Cell->Sources) {
            const auto* Light = Cast<ULocalLightComponent>(Source.Settings);
            const float Limit = ReadDrawDistance(*Source.Settings);
            const double Range = Limit > 0.f ? Limit * DrawDistanceScale(*Source.Settings) : UE_BIG_NUMBER;
            for (const auto& Spot : Source.Spots) {
                auto& Flame = Shown.Flames[Index++];
                // A camera that sways at the edge would otherwise rebuild the same light every frame.
                const double Slack = !IsValid(Flame.Component) ? 0. : Light ? Light->AttenuationRadius : Flame.Component->Bounds.SphereRadius;
                if (!IsNear(Eyes, Spot.Pose.GetLocation(), Range + Slack)) {
                    if (Flame.Component || Flame.bBurning) Discard(Flame);
                    continue;
                }
                if (Spot.Burns(Clock, WorldTime) == Flame.bBurning) continue;
                Flame.bBurning = !Flame.bBurning;
                if (!Flame.bBurning) {
                    if (Light) Discard(Flame);
                    else if (IsValid(Flame.Component)) Flame.Component->Deactivate();
                } else if (IsValid(Flame.Component)) {
                    Flame.Component->Activate(true);
                } else {
                    auto* Part = NewObject<USceneComponent>(GetWorld()->GetWorldSettings(), Source.Settings->GetClass(), NAME_None,
                        RF_Transient, Source.Settings);
                    Part->SetMobility(EComponentMobility::Movable);
                    // The settings come from a Blueprint. A copy belongs to its actor only when it counts as native.
                    Part->CreationMethod = EComponentCreationMethod::Native;
                    Part->SetWorldTransform(Spot.Pose);
                    Part->RegisterComponentWithWorld(GetWorld());
                    Flame.Component = Part;
                }
            }
        }
    }
}
