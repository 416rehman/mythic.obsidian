
#include "MythicWarMapSubsystem.h"

#include "Engine/Texture2D.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "TextureResource.h"

#include "Settings/MythicDeveloperSettings.h"
#include "World/LivingWorld/LivingWorldSettings.h"
#include "World/LivingWorld/LivingWorldReplication.h"
#include "World/LivingWorld/Factions/FactionColor.h"
#include "Objectives/ObjectiveDefinition.h"
#include "Objectives/ObjectiveTracker.h"
#include "Player/MythicPlayerController.h"
#include "GameModes/GameState/MythicGameState.h"
#include "World/POI/MythicPOIReplicator.h"


UWorld *UMythicWarMapSubsystem::CurrentWorld() const {
    const ULocalPlayer *Player = GetLocalPlayer();
    return Player ? Player->GetWorld() : nullptr;
}

void UMythicWarMapSubsystem::PlayerControllerChanged(APlayerController *NewPlayerController) {
    Super::PlayerControllerChanged(NewPlayerController);
    if (!NewPlayerController || NewPlayerController->GetWorld() != BoundWorld.Get()) {
        BindWorld(nullptr);
    }
}

void UMythicWarMapSubsystem::Deinitialize() {
    BindWorld(nullptr);
    Super::Deinitialize();
}

void UMythicWarMapSubsystem::BindWorld(UWorld *World) {
    if (World && BoundWorld.Get() == World) {
        return;
    }
    if (UWorld *Previous = BoundWorld.Get()) {
        Previous->GameStateSetEvent.RemoveAll(this);
    }
    GridW = GridH = 0;
    BindState(nullptr);
    BoundWorld = World;
    PaintedSource.Reset();
    PaintedTerritory = INDEX_NONE;
    WarMapTexture = nullptr;
    CellWorldSize = 0.f;
    WorldOrigin = FVector2D::ZeroVector;
    DominantByCell.Reset();
    PixelBuffer.Reset();
    FactionColors.Reset();
    LastSettlementMarkerCount = LastEncounterMarkerCount = LastLegendEntryCount = ClaimedCellCount = 0;
    if (World) {
        World->GameStateSetEvent.AddUObject(this, &ThisClass::BindState);
        BindState(World->GetGameState());
    }
}

void UMythicWarMapSubsystem::BindState(AGameStateBase *State) {
    if (auto *Previous = BoundState.Get()) {
        Previous->OnPOIsChanged.RemoveAll(this);
        Previous->OnLivingWorldProxiesChanged.RemoveAll(this);
    }
    auto *Next = Cast<AMythicGameState>(State);
    BoundState = Next && Next->GetWorld() == BoundWorld.Get() ? Next : nullptr;
    if (auto *Source = BoundState.Get()) {
        Source->OnPOIsChanged.AddDynamic(this, &ThisClass::HandleLandmarksChanged);
        Source->OnLivingWorldProxiesChanged.AddDynamic(this, &ThisClass::HandleProxiesChanged);
    }
    if (GridW > 0) {
        HandleProxiesChanged();
    }
}

void UMythicWarMapSubsystem::HandleLandmarksChanged() {
    // A waypoint change leaves every territory texel intact.
    OnWarMapChanged.Broadcast();
}

bool UMythicWarMapSubsystem::EnsureGridResolved() {
    UWorld *World = CurrentWorld();
    BindWorld(World);
    if (!World) {
        return false;
    }
    if (GridW > 0 && GridH > 0) {
        return true;
    }
    const auto *LWSettings = GetDefault<UMythicDeveloperSettings>()->LivingWorldSettings.LoadSynchronous();
    if (!LWSettings) {
        return false;
    }

    const UMythicTerritoryGridSettings* TerritorySettings = LWSettings->TerritorySettings.LoadSynchronous();
    if (!TerritorySettings) {
        return false;
    }
    GridW = TerritorySettings->GridWidth;
    GridH = TerritorySettings->GridHeight;
    WorldOrigin = TerritorySettings->WorldOrigin;
    CellWorldSize = TerritorySettings->CellWorldSize;

    if (GridW <= 0 || GridH <= 0) {
        GridW = 0;
        GridH = 0;
        return false;
    }

    const int32 Count = GridW * GridH;
    for (int32 &Claims : ClaimCounts) {
        Claims = 0;
    }
    DominantByCell.Init(FMythicFactionId().Index, Count);
    PixelBuffer.Init(Style.UnclaimedColor, Count);

    return true;
}

FColor UMythicWarMapSubsystem::ResolveColor(uint8 FactionIndex) const {
    return FactionColors.IsValidIndex(FactionIndex) ? FactionColors[FactionIndex]
        : MythicFactionColor::DeterministicColorForId(FactionIndex);
}


void UMythicWarMapSubsystem::EnsureTexture() {
    if (WarMapTexture || GridW <= 0 || GridH <= 0) {
        return;
    }

    WarMapTexture = UTexture2D::CreateTransient(GridW, GridH, PF_B8G8R8A8);
    if (!WarMapTexture) {
        return;
    }
    WarMapTexture->SRGB = false;
    WarMapTexture->Filter = TextureFilter::TF_Bilinear;
    WarMapTexture->NeverStream = true;
}

void UMythicWarMapSubsystem::UploadTexture() {
    if (!WarMapTexture || PixelBuffer.Num() != GridW * GridH || GridW <= 0 || GridH <= 0) {
        return;
    }

    FTexturePlatformData* PlatformData = WarMapTexture->GetPlatformData();
    if (!PlatformData || PlatformData->Mips.Num() == 0) {
        return;
    }

    FTexture2DMipMap& Mip = PlatformData->Mips[0];
    void* Dest = Mip.BulkData.Lock(LOCK_READ_WRITE);
    if (Dest) {
        const int32 NumBytes = PixelBuffer.Num() * sizeof(FColor);
        FMemory::Memcpy(Dest, PixelBuffer.GetData(), NumBytes);
    }
    Mip.BulkData.Unlock();
    WarMapTexture->UpdateResource();
}

UTexture2D* UMythicWarMapSubsystem::GetWarMapTexture() {
    if (!EnsureGridResolved()) {
        return nullptr;
    }
    if (!WarMapTexture) {
        RefreshNow();
    }
    return WarMapTexture;
}


void UMythicWarMapSubsystem::HandleProxiesChanged() {
    UWorld *World = CurrentWorld();
    if (!World || BoundWorld.Get() != World) {
        return;
    }
    const auto *Projection = AMythicLivingWorldReplicator::ForWorld(World);
    if (Projection && Projection == PaintedSource.Get() && PaintedTerritory == Projection->GetTerritoryRevision()) {
        bool bSamePalette = Projection->GetAllFactionProxies().Num() == PaintedFactionCount;
        for (const auto &Faction : Projection->GetAllFactionProxies()) {
            if (!FactionColors.IsValidIndex(Faction.FactionId.Index)
                || FactionColors[Faction.FactionId.Index] != Faction.Color) {
                bSamePalette = false;
                break;
            }
        }
        if (bSamePalette) {
            LastSettlementMarkerCount = Projection->GetAllSettlementProxies().Num();
            LastEncounterMarkerCount = Projection->GetAllEncounterProxies().Num();
            OnWarMapChanged.Broadcast();
            return;
        }
    }
    RefreshNow();
}

void UMythicWarMapSubsystem::RefreshNow() {
    if (!EnsureGridResolved()) {
        return;
    }
    auto *Projection = AMythicLivingWorldReplicator::ForWorld(BoundWorld.Get());
    PaintedSource = Projection;
    PaintedTerritory = Projection ? Projection->GetTerritoryRevision() : INDEX_NONE;
    PaintedFactionCount = Projection ? Projection->GetAllFactionProxies().Num() : 0;
    const int32 Count = GridW * GridH;
    // The fast array may shrink after a world restore. Never leave an old claim in a removed cell.
    DominantByCell.Init(FMythicFactionId().Index, Count);
    FactionColors.Reset();
    if (Projection) {
        for (const auto &Faction : Projection->GetAllFactionProxies()) {
            while (FactionColors.Num() <= Faction.FactionId.Index) {
                FactionColors.Add(MythicFactionColor::DeterministicColorForId(FactionColors.Num()));
            }
            FactionColors[Faction.FactionId.Index] = Faction.Color;
        }
        for (const auto &Item : Projection->GetAllTerritoryProxies()) {
            const int32 X = Item.Cell.X;
            const int32 Y = Item.Cell.Y;
            if (X >= 0 && X < GridW && Y >= 0 && Y < GridH) {
                DominantByCell[MythicWarMap::CoordToTexelIndex(X, Y, GridW)] = Item.ControllingFaction.Index;
            }
        }
    }
    bool bUpload = !WarMapTexture;
    EnsureTexture();

    const FMythicWarMapStyle PODStyle = Style.ToPOD();

    auto FactionAt = [this](int32 X, int32 Y) -> uint8 {
        return DominantByCell[MythicWarMap::CoordToTexelIndex(X, Y, GridW)];
    };
    auto ColorFor = [this](uint8 Idx) -> FColor {
        return ResolveColor(Idx);
    };

    ClaimedCellCount = LastLegendEntryCount = 0;
    for (int32 &Claims : ClaimCounts) {
        Claims = 0;
    }
    for (int32 Y = 0; Y < GridH; ++Y) {
        for (int32 X = 0; X < GridW; ++X) {
            const int32 Idx = MythicWarMap::CoordToTexelIndex(X, Y, GridW);

            FMythicWarMapCell Cell;
            Cell.FactionIndex = DominantByCell[Idx];
            Cell.bPlayerOwned = false;
            if (Cell.FactionIndex != FMythicFactionId().Index) {
                ++ClaimedCellCount;
                if (ClaimCounts[Cell.FactionIndex]++ == 0) {
                    ++LastLegendEntryCount;
                }
            }

            FColor Px = MythicWarMap::CellToColor(Cell, ColorFor, PODStyle);

            if (PODStyle.bDrawBorders && Cell.FactionIndex != 0xFF &&
                MythicWarMap::IsBorderCell(X, Y, GridW, GridH, FactionAt)) {
                Px = MythicWarMap::ApplyBorder(Px, PODStyle);
            }

            bUpload |= PixelBuffer[Idx] != Px;
            PixelBuffer[Idx] = Px;
        }
    }

    if (bUpload) {
        UploadTexture();
    }
    LastSettlementMarkerCount = Projection ? Projection->GetAllSettlementProxies().Num() : 0;
    LastEncounterMarkerCount = Projection ? Projection->GetAllEncounterProxies().Num() : 0;
    OnWarMapChanged.Broadcast();
}


void UMythicWarMapSubsystem::GetLegendEntries(TArray<FMythicWarMapLegendEntry>& Out) const {
    Out.Reset();
    if (GridW <= 0 || GridH <= 0 || DominantByCell.Num() != GridW * GridH) {
        return;
    }

    const auto *Projection = AMythicLivingWorldReplicator::ForWorld(CurrentWorld());
    if (!Projection || BoundWorld.Get() != CurrentWorld()) {
        return;
    }
    Out.Reserve(LastLegendEntryCount);
    for (int32 Index = 0; Index < ClaimCounts.Num(); ++Index) {
        if (!ClaimCounts[Index]) {
            continue;
        }
        FMythicWarMapLegendEntry Entry;
        Entry.FactionId.Index = static_cast<uint8>(Index);
        Entry.Color = ResolveColor(Entry.FactionId.Index);
        Entry.ControlledCellCount = ClaimCounts[Index];
        if (const auto *Faction = Projection->GetFactionProxy(Entry.FactionId)) {
            Entry.DisplayName = Faction->DisplayName;
        }
        Out.Add(Entry);
    }

    Out.Sort([](const FMythicWarMapLegendEntry& A, const FMythicWarMapLegendEntry& B) {
        return A.ControlledCellCount > B.ControlledCellCount;
    });
}

bool UMythicWarMapSubsystem::GetMarkerWorldXY(const FMythicWarMapMarker& Marker, FVector2D& OutWorldXY) const {
    if (BoundWorld.Get() != CurrentWorld() || CellWorldSize <= 0.0f || GridW <= 0 || GridH <= 0) {
        OutWorldXY = FVector2D::ZeroVector;
        return false;
    }
    OutWorldXY = MythicWarMap::NormalizedToWorld(Marker.NormalizedPos, WorldOrigin, CellWorldSize, GridW, GridH);
    return true;
}

void UMythicWarMapSubsystem::GetMarkers(TArray<FMythicWarMapMarker>& Out) const {
    Out.Reset();
    if (GridW <= 0 || GridH <= 0) {
        return;
    }

    UWorld *World = CurrentWorld();
    if (!World || World != BoundWorld.Get()) {
        return;
    }
    if (const auto *Projection = AMythicLivingWorldReplicator::ForWorld(World)) {
        for (const FMythicSettlementProxyItem& S : Projection->GetAllSettlementProxies()) {
            FMythicWarMapMarker M;
            M.NormalizedPos = MythicWarMap::CellToNormalized(S.CenterCell.X, S.CenterCell.Y, GridW, GridH);
            M.Color = ResolveColor(S.GoverningFaction.Index);
            M.Label = S.DisplayName;
            M.bIsCapital = S.bIsCapital;
            M.Kind = S.bIsCapital ? EMythicWarMapMarkerKind::Capital : EMythicWarMapMarkerKind::Settlement;
            Out.Add(M);
        }

        for (const FMythicEncounterProxyItem& E : Projection->GetAllEncounterProxies()) {
            FMythicWarMapMarker M;
            M.NormalizedPos = MythicWarMap::CellToNormalized(E.Cell.X, E.Cell.Y, GridW, GridH);
            M.Color = ResolveColor(E.OriginFaction.Index);
            M.Kind = EMythicWarMapMarkerKind::Encounter;
            Out.Add(M);
        }
    }

    if (CellWorldSize > 0.0f) {
        if (const ULocalPlayer* LP = GetLocalPlayer()) {
            if (const AMythicPlayerController* PC = Cast<AMythicPlayerController>(LP->GetPlayerController(LP->GetWorld()))) {
                if (const UObjectiveTracker* Tracker = PC->GetObjectiveTracker()) {
                    for (const FObjectiveProgress& Prog : Tracker->GetActiveObjectives()) {
                        const UObjectiveDefinition* Def = Prog.Definition;
                        if (!Def || Prog.bCompleted || !Def->bShowOnMap || Def->WorldMarkerLocation.IsZero()) {
                            continue;
                        }
                        FMythicWarMapMarker M;
                        M.NormalizedPos = MythicWarMap::WorldToNormalized(
                            FVector2D(Def->WorldMarkerLocation.X, Def->WorldMarkerLocation.Y), WorldOrigin,
                            CellWorldSize, GridW, GridH);
                        M.Color = Style.ObjectiveColor;
                        M.Label = Def->DisplayText;
                        M.Kind = EMythicWarMapMarkerKind::Objective;
                        Out.Add(M);
                    }
                }
            }
        }
    }

    if (const auto *POI = AMythicPOIReplicator::ForWorld(World); POI && CellWorldSize > 0.0f) {
        const auto Points = POI->GetAllPOIs();
        Out.Reserve(Out.Num() + Points.Num());
        for (const auto &Point : Points) {
            auto &Marker = Out.AddDefaulted_GetRef();
            Marker.NormalizedPos = MythicWarMap::WorldToNormalized(FVector2D(Point.Anchor.X, Point.Anchor.Y), WorldOrigin,
                                                                   CellWorldSize, GridW, GridH);
            Marker.Color = Style.WaypointColor;
            Marker.Label = Point.DisplayName;
            Marker.Kind = EMythicWarMapMarkerKind::Waypoint;
            Marker.SourceId = Point.POIId;
        }
    }
}

FMythicWarMapMarker UMythicWarMapSubsystem::GetPlayerMarker() const {
    FMythicWarMapMarker M;
    M.Kind = EMythicWarMapMarkerKind::Player;
    M.Color = Style.PlayerOwnedColor;

    if (BoundWorld.Get() != CurrentWorld() || GridW <= 0 || GridH <= 0 || CellWorldSize <= 0.0f) {
        return M;
    }

    if (const ULocalPlayer* LP = GetLocalPlayer()) {
        if (const APlayerController* PC = LP->GetPlayerController(LP->GetWorld())) {
            if (const APawn* Pawn = PC->GetPawn()) {
                const FVector Loc = Pawn->GetActorLocation();
                M.NormalizedPos = MythicWarMap::WorldToNormalized(FVector2D(Loc.X, Loc.Y), WorldOrigin,
                                                                  CellWorldSize, GridW, GridH);
            }
        }
    }
    return M;
}

FVector2D UMythicWarMapSubsystem::CellToUV(FMythicCellCoord Cell) const {
    return MythicWarMap::CellToNormalized(Cell.X, Cell.Y, GridW, GridH);
}

int32 UMythicWarMapSubsystem::GetAccumulatedClaimedCellCount() const {
    return BoundWorld.Get() == CurrentWorld() ? ClaimedCellCount : 0;
}
