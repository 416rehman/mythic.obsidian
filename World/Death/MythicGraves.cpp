#include "World/Death/MythicGraves.h"

#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Mythic.h"
#include "Player/MythicPlayerController.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicIdentitySettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "UI/HUD/MythicHudNotice.h"
#include "Utility/MythicArchive.h"
#include "World/Death/MythicCorpses.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/Sites/MythicWorldSites.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicGraves)

namespace {
const FMythicCemeteryConfig& GetCemeteryRules() {
    return GetDefault<UMythicWorldSimulationSettings>()->Cemetery;
}
}

void UMythicGraves::Initialize(UMythicLivingWorldSubsystem& InLiving) {
    Living = &InLiving;
    Stone = GetCemeteryRules().Stone.LoadSynchronous();
    ReadAction = GetCemeteryRules().ReadAction.LoadSynchronous();
}

void UMythicGraves::Bury(const FMythicEntityId& Id, FRecord Record, const FMythicCellCoord& Home) {
    if (!Id.IsValid()) return;
    FindPlot(Home, Record);
    Records.Add(Id, MoveTemp(Record));
    if (!Living->GetCorpses()->Find(Id)) PlaceStone(Id);
}

void UMythicGraves::FindPlot(const FMythicCellCoord& Home, FRecord& Grave) const {
    FMythicSettlementData Settlement;
    if (!Living->CopySettlementAtCell(Home, Settlement) || !Settlement.SettlementTag.IsValid()) return;
    const FName Name = Settlement.SettlementTag.GetTagName();
    int32 Plot = 0;
    for (const auto& [Id, Record] : Records) Plot += Record.Cemetery == Name;

    const auto& Rules = GetCemeteryRules();
    const auto* Town = Living->GetSettlementActorSafe(Settlement.SettlementId);
    const FVector Center = Town ? Town->GetActorLocation() : Living->GetTerritoryGrid()->CellToWorld(Settlement.CenterCell);
    FMythicPlacementParams Search;
    Search.CellCenterXY = Center + Rules.CemeteryAnchorOffset
        + FMythicCemeteryRules::ComputeGraveSlotOffset(Plot, Rules.GraveSpacing, Rules.GravesPerRow);
    Search.ScatterRadius = 0.f;
    Search.bRequireReachability = false;
    Search.bRequireConcealment = false;
    Search.bRespectSpawnProtection = false;
    Search.bFindOutdoorGround = true;
    FTransform Ground;
    if (!MythicPlacement::FindValidSpawn(GetWorld(), Search, Ground)) return;
    Grave.Cemetery = Name;
    Grave.Place = Ground.GetLocation() - FVector::UpVector * (Search.CapsuleHalfHeight + UMythicIdentitySettings::Get().GroundClearance);
}

void UMythicGraves::PlaceStone(const FMythicEntityId& Id) {
    const auto* Record = Records.Find(Id);
    if (Record && Stone) Living->GetSites()->Add(Id, FMythicWorldSite::MakeStone(*Stone, Record->Place, *this));
}

FText UMythicGraves::Inscribe(const FRecord& Record, const FString& Faction) {
    const int32 Day = FMythicCemeteryRules::WorldDayForSeconds(Record.DiedAt, GetDefault<UMythicClockSettings>()->DayLengthSeconds);
    const auto& Lines = GetDefault<UMythicWorldSimulationSettings>()->EpitaphTemplates;
    const int32 Line = FMythicEpitaph::SelectEpitaphTemplate(Record.Role, Record.Faction, Lines);
    if (!Lines.IsValidIndex(Line)) return FText();
    const FString Name = Record.Name.IsEmpty() ? GetCemeteryRules().Nameless.ToString() : Record.Name;
    return FMythicEpitaph::Compose(Lines[Line], Name, Record.Role, Faction, Day);
}

void UMythicGraves::GatherContextActions_Implementation(AController*, FMythicEntityPresentationInstance Subject,
    TArray<FMythicContextActionOffer>& Offers) const {
    FMythicEntityId Id;
    if (!ReadAction || !Living->GetSites()->Resolve(Subject, Id) || !Records.Contains(Id)) return;
    auto& Offer = Offers.AddDefaulted_GetRef();
    Offer.Definition = ReadAction;
    Offer.Availability = EMythicContextActionAvailability::Available;
}

bool UMythicGraves::CanExecuteContextAction_Implementation(AController*, FMythicEntityPresentationInstance Subject,
    FGameplayTag Action, int64, FGameplayTag& Failure) const {
    FMythicEntityId Id;
    const bool bCanRead = ReadAction && ReadAction->ActionTag == Action && Living->GetSites()->Resolve(Subject, Id) && Records.Contains(Id);
    Failure = bCanRead ? FGameplayTag() : CONTEXT_ACTION_REASON_UNAVAILABLE;
    return bCanRead;
}

bool UMythicGraves::ExecuteContextAction_Implementation(AController* Viewer, FMythicEntityPresentationInstance Subject,
    FGameplayTag Action, int64 Revision, FGameplayTag& Failure) {
    auto* Player = Cast<AMythicPlayerController>(Viewer);
    if (!Player || !CanExecuteContextAction_Implementation(Viewer, Subject, Action, Revision, Failure)) return false;
    FMythicEntityId Id;
    Living->GetSites()->Resolve(Subject, Id);
    FMythicHudNotice Notice;
    Notice.Kind = EMythicNoticeKind::Dialogue;
    const auto& Record = Records.FindChecked(Id);
    FMythicFactionData Faction;
    Living->GetFactionDatabase()->FindFactionByTag(Record.Faction, Faction);
    Notice.Text = Inscribe(Record, Faction.DisplayName.ToString());
    Player->ClientRaiseHudNotice(Notice);
    return true;
}

bool UMythicGraves::CaptureCheckpoint(FCheckpoint& Pending) const {
    Pending.Records = Records;
    return true;
}

void UMythicGraves::SerializeCheckpoint(FArchive& Ar, FCheckpoint& Pending) {
    int32 Version = SaveVersion;
    int32 Count = Pending.Records.Num();
    Ar << Version << Count;
    // An identity, the lengths of four names, the time of death and the place.
    constexpr int64 MinimumBytes = sizeof(uint8) + sizeof(FGuid) + 4 * sizeof(int32) + 4 * sizeof(double);
    if (Version != SaveVersion || Count < 0 || (Ar.IsLoading() && Count > (Ar.TotalSize() - Ar.Tell()) / MinimumBytes)) {
        Ar.SetError();
        return;
    }
    const auto Visit = [&Ar](FMythicEntityId& Id, FRecord& Record) {
        Id.SerializeAuthority(Ar);
        Ar << Record.Name << Record.DiedAt << Record.Place;
        MythicArchive::VisitTag(Ar, Record.Role);
        MythicArchive::VisitTag(Ar, Record.Faction);
        MythicArchive::VisitName(Ar, Record.Cemetery);
        if (!Id.IsValid() || !FMath::IsFinite(Record.DiedAt) || Record.Place.ContainsNaN()) Ar.SetError();
        return !Ar.IsError();
    };
    if (Ar.IsLoading()) {
        Pending.Records.Reserve(Count);
        for (int32 Index = 0; Index < Count; ++Index) {
            FMythicEntityId Id;
            FRecord Record;
            if (!Visit(Id, Record)) return;
            Pending.Records.Add(Id, MoveTemp(Record));
        }
    } else {
        for (auto& [Id, Record] : Pending.Records) {
            if (!Visit(const_cast<FMythicEntityId&>(Id), Record)) return;
        }
    }
}

void UMythicGraves::InstallCheckpoint(FCheckpoint&& Pending) {
    for (const auto& [Id, Record] : Records) {
        if (!Living->GetCorpses()->Find(Id)) Living->GetSites()->Remove(Id);
    }
    Records = MoveTemp(Pending.Records);
    for (const auto& [Id, Record] : Records) {
        if (!Living->GetCorpses()->Find(Id)) PlaceStone(Id);
    }
}

#if WITH_EDITOR
void FMythicCemeteryConfig::FindProblems(TArray<FText>& Problems) const {
    const auto* Grave = Stone.LoadSynchronous();
    if (!Grave || !Grave->StationaryMesh) {
        Problems.Add(NSLOCTEXT("MythicCemetery", "NoStone", "Cemetery needs a Stone with a Stationary Mesh, or graves stay invisible."));
    }
    if (!ReadAction.LoadSynchronous()) {
        Problems.Add(NSLOCTEXT("MythicCemetery", "NoReading", "Cemetery needs a Read Action, or nobody can read a grave."));
    }
    if (Nameless.IsEmpty()) {
        Problems.Add(NSLOCTEXT("MythicCemetery", "NoNameless", "Cemetery needs Nameless, the words for the dead whose name nobody knew."));
    }
}
#endif
