
#include "MythicCemeterySubsystem.h"

#include "MythicGrave.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

DEFINE_LOG_CATEGORY_STATIC(LogMythCemetery, Log, All);

void UMythicCemeterySubsystem::Initialize(FSubsystemCollectionBase &Collection) {
    Super::Initialize(Collection);

    LivingWorldSubsystem = Collection.InitializeDependency<UMythicLivingWorldSubsystem>();

    GraveClass = AMythicGrave::StaticClass();

    if (const UMythicWorldSimulationSettings *Settings = GetDefault<UMythicWorldSimulationSettings>()) {
        Config = Settings->Cemetery;
        EpitaphTemplates = Settings->EpitaphTemplates;
    } else {
        Config = FMythicCemeteryConfig{};
        EpitaphTemplates.Reset();
    }
}

void UMythicCemeterySubsystem::NotifyDeath(const FMythicCemeteryDeathRecord &Record) {
    UWorld *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client) {
        return;
    }
    if (!FMythicCemeteryRules::IsNotableDeath(Record.RoleTag, Record.Significance, Config)) {
        return;
    }

    FName CemeteryKey;
    FVector Anchor;
    ResolveCemeteryAnchor(Record, CemeteryKey, Anchor);

    EnsureCountsSeeded();
    int32 &Count = GraveCounts.FindOrAdd(CemeteryKey);
    if (Count >= Config.MaxGravesPerCemetery) {
        return;
    }

    const FVector SlotOffset = FMythicCemeteryRules::ComputeGraveSlotOffset(Count, Config.GraveSpacing, Config.GravesPerRow);
    const FTransform GraveTransform(FRotator::ZeroRotator, Anchor + SlotOffset);

    FMythicGraveIdentity Identity;
    Identity.SourceNameHash = Record.SourceNameHash;
    Identity.DisplayName = Record.DisplayName;
    Identity.Epitaph = ComposeEpitaph(Record);
    Identity.Faction = Record.Faction;
    Identity.RoleTag = Record.RoleTag;
    Identity.SourceTier = Record.SourceTier;
    Identity.DeathTime = static_cast<float>(Record.DeathTime);
    Identity.KillerNameHash = Record.KillerNameHash;
    Identity.CemeteryKey = CemeteryKey;

    const TSubclassOf<AMythicGrave> SpawnClass = GraveClass ? GraveClass : TSubclassOf<AMythicGrave>(AMythicGrave::StaticClass());
    FActorSpawnParameters SpawnParams;
    SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AMythicGrave *Grave = World->SpawnActor<AMythicGrave>(SpawnClass, GraveTransform, SpawnParams);
    if (!Grave) {
        return;
    }
    Grave->ServerInitializeFromDeath(Identity, GraveTransform);
    ++Count;

    UE_LOG(LogMythCemetery, Log, TEXT("Cemetery: grave #%d in '%s' for %s (%s)"), Count, *CemeteryKey.ToString(),
           *Record.DisplayName.ToString(), *Record.RoleTag.ToString());
}

void UMythicCemeterySubsystem::ResolveCemeteryAnchor(const FMythicCemeteryDeathRecord &Record, FName &OutKey, FVector &OutAnchor) const {
    if (LivingWorldSubsystem) {
        FMythicSettlementData Data;
        if (LivingWorldSubsystem->CopySettlementAtCell(Record.HomeCell, Data)) {
            OutKey = Data.SettlementTag.IsValid()
                ? Data.SettlementTag.GetTagName()
                : FName(*FString::Printf(TEXT("Settlement:%d"), Data.SettlementId));

            FVector Origin = Record.DeathLocation;
            if (AMythicSettlement *Actor = LivingWorldSubsystem->GetSettlementActorSafe(Data.SettlementId)) {
                Origin = Actor->GetActorLocation();
            }
            else if (const UMythicTerritoryGrid *Grid = LivingWorldSubsystem->GetTerritoryGrid()) {
                Origin = Grid->CellToWorld(Data.CenterCell);
            }
            OutAnchor = Origin + Config.CemeteryAnchorOffset;
            return;
        }
    }

    FMythicCellCoord DeathCell = Record.HomeCell;
    FVector Origin = Record.DeathLocation;
    if (LivingWorldSubsystem) {
        if (const UMythicTerritoryGrid *Grid = LivingWorldSubsystem->GetTerritoryGrid()) {
            DeathCell = Grid->WorldToCell(Record.DeathLocation);
            Origin = Grid->CellToWorld(DeathCell);
        }
    }
    OutKey = FName(*FString::Printf(TEXT("Wild:%d,%d"), DeathCell.X, DeathCell.Y));
    OutAnchor = Origin;
}

FText UMythicCemeterySubsystem::ComposeEpitaph(const FMythicCemeteryDeathRecord &Record) const {
    const UMythicClockSettings *ClockSettings = GetDefault<UMythicClockSettings>();
    const double SecondsPerDay = ClockSettings ? ClockSettings->DayLengthSeconds : 0.0;
    const int32 Day = FMythicCemeteryRules::WorldDayForSeconds(Record.DeathTime, SecondsPerDay);
    const FName NameKey(*Record.DisplayName.ToString());
    const int32 Index = FMythicEpitaph::SelectEpitaphTemplate(Record.RoleTag, Record.Faction, EpitaphTemplates);
    if (EpitaphTemplates.IsValidIndex(Index)) {
        return FMythicEpitaph::Compose(EpitaphTemplates[Index], NameKey, Record.RoleTag, Record.Faction, Day);
    }
    return FText::FromString(FString::Printf(TEXT("Here lies %s. Fallen on day %d."), *Record.DisplayName.ToString(), Day));
}

void UMythicCemeterySubsystem::EnsureCountsSeeded() {
    if (bCountsSeeded) {
        return;
    }
    bCountsSeeded = true;

    UWorld *World = GetWorld();
    if (!World) {
        return;
    }
    for (TActorIterator<AMythicGrave> It(World); It; ++It) {
        const AMythicGrave *Grave = *It;
        if (!IsValid(Grave)) {
            continue;
        }
        const FName Key = Grave->GetCemeteryKey();
        if (!Key.IsNone()) {
            ++GraveCounts.FindOrAdd(Key);
        }
    }
}
