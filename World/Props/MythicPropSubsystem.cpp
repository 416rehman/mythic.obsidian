#include "World/Props/MythicPropSubsystem.h"

#include "Components/LocalLightComponent.h"
#include "Engine/Level.h"
#include "FXSystemComponent.h"
#include "GameFramework/WorldSettings.h"
#include "Replication/MythicMassViewers.h"
#include "Settings/MythicClockSettings.h"
#include "UnrealEngine.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Props/MythicPropScheduleComponent.h"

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
    Super::Deinitialize();
}

void UMythicPropSubsystem::AddLevel(ULevel* Level, UWorld* World) {
    if (World != GetWorld() || !Level) return;
    const auto* Cell = Cast<UMythicPropCell>(Level->GetAssetUserDataOfClass(UMythicPropCell::StaticClass()));
    if (!Cell || Cells.ContainsByPredicate([Cell](const FMythicShownPropCell& Row) { return Row.Cell == Cell; })) return;
    auto& Shown = Cells.AddDefaulted_GetRef();
    Shown.Cell = Cell;
    for (const auto& Source : Cell->Sources) Shown.Flames.AddDefaulted(Source.Spots.Num());
}

void UMythicPropSubsystem::RemoveLevel(ULevel* Level, UWorld* World) {
    if (World != GetWorld() || !Level) return;
    const int32 Index = Cells.IndexOfByPredicate([Level](const FMythicShownPropCell& Row) {
        return Row.Cell.IsValid() && Row.Cell->GetOuter() == Level;
    });
    if (Index == INDEX_NONE) return;
    for (auto& Flame : Cells[Index].Flames) Discard(Flame);
    Cells.RemoveAtSwap(Index);
}

void UMythicPropSubsystem::AddActor(const UMythicPropScheduleComponent& Schedule) {
    if (GetWorld()->GetNetMode() == NM_DedicatedServer) return;
    auto* Prop = Schedule.GetOwner();
    Actors.Add({Prop, Schedule.MakeSpot(Prop->GetActorLocation())});
}

float UMythicPropSubsystem::ReadDrawDistance(const USceneComponent& Settings) {
    const auto* Light = Cast<ULightComponent>(&Settings);
    return Light ? Light->MaxDrawDistance : CastChecked<UPrimitiveComponent>(&Settings)->LDMaxDrawDistance;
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
                    Part->SetWorldTransform(Spot.Pose);
                    Part->RegisterComponentWithWorld(GetWorld());
                    Flame.Component = Part;
                }
            }
        }
    }
}
