#include "World/Areas/MythicAreas.h"

#include "Engine/Level.h"
#include "Engine/World.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GameFramework/Pawn.h"
#include "Player/MythicPlayerController.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicPopulationSettings.h"
#include "Utility/MythicArchive.h"
#include "World/Areas/MythicAreaComponent.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/Sites/MythicSiteComponent.h"
#include "World/Sites/MythicWorldSites.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicAreas)

namespace {
FIntPoint FindAreaSector(const FVector& Place) {
    const double Width = UMythicPopulationSettings::Get().MaxDistance;
    return {FMath::FloorToInt32(Place.X / Width), FMath::FloorToInt32(Place.Y / Width)};
}

void VisitSectors(const FSphere& Place, TFunctionRef<void(const FIntPoint&)> Visit) {
    const auto First = FindAreaSector(Place.Center - FVector(Place.W));
    const auto Last = FindAreaSector(Place.Center + FVector(Place.W));
    for (int32 X = First.X; X <= Last.X; ++X) {
        for (int32 Y = First.Y; Y <= Last.Y; ++Y) Visit({X, Y});
    }
}

/** Calls Visit for each area taken from the props of a streaming cell. */
void VisitCell(ULevel& Level, TFunctionRef<void(const FMythicEntityId&, const UMythicAreaComponent&, const FTransform&)> Visit) {
    const auto* Cell = Cast<UMythicSiteCell>(Level.GetAssetUserDataOfClass(UMythicSiteCell::StaticClass()));
    if (!Cell) return;
    for (const auto& Source : Cell->Sources) {
        const auto* Settings = Cast<UMythicAreaComponent>(Source.Settings);
        if (!Settings) continue;
        for (const auto& Spot : Source.Spots) Visit(UMythicWorldSites::MakeId(Spot.Id), *Settings, Spot.Pose);
    }
}
}

UMythicAreas* UMythicAreas::Find(const UWorld* World) {
    const auto* Living = World && World->GetNetMode() != NM_Client ? World->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
    return Living ? Living->GetAreas() : nullptr;
}

void UMythicAreas::Start() {
    FWorldDelegates::LevelAddedToWorld.AddUObject(this, &ThisClass::AddLevel);
    FWorldDelegates::PreLevelRemovedFromWorld.AddUObject(this, &ThisClass::RemoveLevel);
    auto* World = GetWorld();
    for (auto* Level : World->GetLevels()) AddLevel(Level, World);
}

void UMythicAreas::Stop() {
    FWorldDelegates::LevelAddedToWorld.RemoveAll(this);
    FWorldDelegates::PreLevelRemovedFromWorld.RemoveAll(this);
    UMythicClockSubsystem::CancelHandle(GetWorld(), Cadence);
    Areas.Reset();
    Sectors.Reset();
    Finished.Reset();
}

void UMythicAreas::AddLevel(ULevel* Level, UWorld* World) {
    if (World != GetWorld() || !Level) return;
    VisitCell(*Level, [this](const FMythicEntityId& Id, const UMythicAreaComponent& Settings, const FTransform& Pose) { Add(Id, Settings, Pose); });
}

void UMythicAreas::RemoveLevel(ULevel* Level, UWorld* World) {
    if (World != GetWorld() || !Level) return;
    VisitCell(*Level, [this](const FMythicEntityId& Id, const UMythicAreaComponent&, const FTransform&) { Remove(Id); });
}

void UMythicAreas::Add(const FMythicEntityId& Id, const UMythicAreaComponent& Settings, const FTransform& Pose) {
    if (!Id.IsValid() || Areas.Contains(Id)) return;
    const FArea Area{&Settings, FSphere(Pose.GetLocation(), Settings.GetUnscaledSphereRadius() * Pose.GetMinimumAxisScale())};
    Areas.Add(Id, Area);
    VisitSectors(Area.Place, [this, &Id](const FIntPoint& Sector) { Sectors.Add(Sector, Id); });
    if (Cadence) return;
    Cadence = UMythicClockSubsystem::RegisterWorldCadence(GetWorld(), GetDefault<UMythicClockSettings>()->AreaCadenceId, {},
        FSimpleDelegate::CreateUObject(this, &ThisClass::VisitAreas));
}

void UMythicAreas::Remove(const FMythicEntityId& Id) {
    FArea Area;
    if (!Areas.RemoveAndCopyValue(Id, Area)) return;
    VisitSectors(Area.Place, [this, &Id](const FIntPoint& Sector) { Sectors.RemoveSingle(Sector, Id); });
    if (Areas.IsEmpty()) UMythicClockSubsystem::CancelHandle(GetWorld(), Cadence);
}

void UMythicAreas::VisitAreas() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicAreas_VisitAreas);
    TArray<TPair<AMythicPlayerController*, FMythicEntityId>> Pending;
    decltype(Finished) Next;
    for (auto It = GetWorld()->GetPlayerControllerIterator(); It; ++It) {
        auto* Player = Cast<AMythicPlayerController>(It->Get());
        const auto* Pawn = Player ? Player->GetPawn().Get() : nullptr;
        const auto* Life = Pawn ? UMythicLifeComponent::FindHealthComponent(Pawn) : nullptr;
        if (!Pawn || (Life && Life->IsDead())) continue;
        const FVector Location = Pawn->GetActorLocation();
        const auto* Before = Finished.Find(Player);
        for (auto Near = Sectors.CreateConstKeyIterator(FindAreaSector(Location)); Near; ++Near) {
            if (!Areas.FindChecked(Near.Value()).Place.IsInside(Location)) continue;
            if (Before && Before->Contains(Near.Value())) {
                Next.FindOrAdd(Player).Add(Near.Value());
            } else {
                Pending.Emplace(Player, Near.Value());
            }
        }
    }
    Finished = MoveTemp(Next);
    for (const auto& [Player, Id] : Pending) {
        // A reward can load or unload a level.
        const auto* Area = Areas.Find(Id);
        const auto* Settings = Area ? Area->Settings.Get() : nullptr;
        if (!Settings) continue;
        const FSphere Place = Area->Place;
        if (Settings->Visit(*Player, Id, Place, *this)) Finished.FindOrAdd(Player).Add(Id);
    }
}

bool UMythicAreas::CaptureCheckpoint(FCheckpoint& Pending) const {
    Pending.Spent = Spent;
    return true;
}

void UMythicAreas::SerializeCheckpoint(FArchive& Ar, FCheckpoint& Pending) {
    int32 Version = SaveVersion;
    Ar << Version;
    if (Version != SaveVersion) {
        Ar.SetError();
        return;
    }
    auto Rows = Pending.Spent.Array();
    MythicArchive::VisitRows(Ar, Rows, sizeof(uint8) + sizeof(FGuid), [&Ar](FMythicEntityId& Id) {
        Id.SerializeAuthority(Ar);
        if (!Id.IsValid()) Ar.SetError();
    });
    if (Ar.IsLoading()) Pending.Spent = TSet<FMythicEntityId>(Rows);
}

void UMythicAreas::InstallCheckpoint(FCheckpoint&& Pending) {
    Spent = MoveTemp(Pending.Spent);
    // A loaded world may have something for a player who is already inside.
    Finished.Reset();
}
