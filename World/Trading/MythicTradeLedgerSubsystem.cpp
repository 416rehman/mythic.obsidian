
#include "World/Trading/MythicTradeLedgerSubsystem.h"
#include "World/Clock/MythicClockSubsystem.h"

#include "World/Trading/MythicTags_Trading.h"
#include "World/Trading/MythicCargoRisk.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/Props/MythicPlacedProps.h"
#include "World/Sites/MythicWorldSites.h"
#include "Player/MythicPlayerController.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Storage/MythicWorldStorage.h"
#include "Itemization/Vendor/MythicPlayerStallComponent.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "GameFramework/Pawn.h"
#include "Engine/World.h"
#include "Mythic.h"

void UMythicTradeLedgerSubsystem::OnWorldBeginPlay(UWorld &InWorld) {
    Super::OnWorldBeginPlay(InWorld);
    if (!IsAuthority()) {
        return;
    }
    if (UMythicLivingWorldSubsystem *LWS = InWorld.GetSubsystem<UMythicLivingWorldSubsystem>()) {
        LivingWorld = LWS;
        CommitHandle = LWS->OnWorldSimCommitted.AddUObject(this, &UMythicTradeLedgerSubsystem::HandleWorldSimCommitted);
    }
}

void UMythicTradeLedgerSubsystem::Deinitialize() {
    if (UMythicLivingWorldSubsystem *LWS = LivingWorld.Get()) {
        if (CommitHandle.IsValid()) {
            LWS->OnWorldSimCommitted.Remove(CommitHandle);
        }
    }
    CommitHandle.Reset();
    LivingWorld = nullptr;
    LiveLedger.Reset();
    Super::Deinitialize();
}

bool UMythicTradeLedgerSubsystem::IsAuthority() const {
    const UWorld *World = GetWorld();
    return World && World->IsGameWorld() && World->GetNetMode() != NM_Client;
}


void UMythicTradeLedgerSubsystem::HandleWorldSimCommitted() {
    if (!IsAuthority()) {
        return;
    }
    UMythicLivingWorldSubsystem *LWS = LivingWorld.Get();
    UWorld *World = GetWorld();
    if (!LWS || !LWS->IsSystemActive() || !World) {
        return;
    }
    const double NowSeconds = UMythicClockSubsystem::Now(*World);

    SampleLedger();
    EmitRumorBeat(NowSeconds);
    ShopAtStalls(NowSeconds);
}

void UMythicTradeLedgerSubsystem::ShopAtStalls(double NowSeconds) {
    const int64 Round = UMythicPlayerStallInventory::GetShoppingRound(NowSeconds);
    if (Round == LastShoppingRound) return;
    LastShoppingRound = Round;
    for (const auto &[Id, Record] : LivingWorld->GetPlacedProps()->GetRecords()) {
        const auto *Site = LivingWorld->GetSites()->Find(Id);
        if (!Site || !Site->Settings.IsValid() || !Site->Settings->IsA<UMythicPlayerStallComponent>()) continue;
        // Opening a stall settles its sales.
        if (auto *Goods = LivingWorld->GetStorage()->Open(Id)) Goods->PutAwayIfUnused();
    }
}

void UMythicTradeLedgerSubsystem::SampleLedger() {
    UMythicLivingWorldSubsystem *LWS = LivingWorld.Get();
    UMythicFactionDatabase *FactionDB = LWS ? LWS->GetFactionDatabase() : nullptr;
    if (!FactionDB) {
        return;
    }

    TArray<int32> SettlementIds;
    LWS->CopyAllSettlementIds(SettlementIds);

    LiveLedger.Reset();
    for (const int32 Id : SettlementIds) {
        FMythicSettlementData Data;
        if (!LWS->CopySettlementById(Id, Data) || !Data.GoverningFaction.IsValid()) {
            continue;
        }
        FMythicFactionData Faction;
        if (!FactionDB->GetFaction(Data.GoverningFaction, Faction) || !Faction.bHasEconomy) {
            continue;
        }
        FMythicTradeLedgerEntry Entry;
        Entry.SettlementId = Id;
        Entry.GoverningFactionIndex = Data.GoverningFaction.Index;
        Entry.Prices = Faction.Prices;
        Entry.Reserves = Faction.Reserves;
        LiveLedger.Add(Id, Entry);
    }
}

void UMythicTradeLedgerSubsystem::EmitRumorBeat(double NowSeconds) {
    if (LiveLedger.Num() < 2) {
        return;
    }
    const UMythicWorldSimulationSettings *Sim = GetDefault<UMythicWorldSimulationSettings>();
    const float MinDifferential = Sim ? Sim->Trading.RumorMinDifferential : 0.4f;
    const float Cooldown = Sim ? Sim->Trading.RumorCooldownSeconds : 600.0f;

    TArray<FMythicTradeLedgerEntry> Entries;
    LiveLedger.GenerateValueArray(Entries);

    for (int32 AxisOrd = 0; AxisOrd < ResourceTypeCount; ++AxisOrd) {
        if (NowSeconds - LastRumorBeatSeconds[AxisOrd] < Cooldown) {
            continue;
        }
        const EMythicResourceType Axis = MythicResources::All[AxisOrd];
        int32 FromIdx = INDEX_NONE, ToIdx = INDEX_NONE;
        float Differential = 0.0f;
        if (!MythicTradeLedger::FindBestArbitrage(Entries, Axis, FromIdx, ToIdx, Differential) ||
            Differential < MinDifferential) {
            continue;
        }
        FVector Anchor = FVector::ZeroVector;
        ResolveSettlementAnchor(Entries[ToIdx].SettlementId, Anchor);
        FMythicFactionId Faction;
        Faction.Index = Entries[ToIdx].GoverningFactionIndex;
        SubmitTradeBeat(TAG_TRADING_EVENT_RUMOR, Faction, Anchor);
        LastRumorBeatSeconds[AxisOrd] = NowSeconds;
        UE_LOG(Myth, Log, TEXT("TradeLedger: rumor beat axis %d — settlement %d buys dear (+%.2f over settlement %d)"),
               AxisOrd, Entries[ToIdx].SettlementId, Differential, Entries[FromIdx].SettlementId);
    }
}


void UMythicTradeLedgerSubsystem::SubmitTradeBeat(const FGameplayTag &EventTag, FMythicFactionId PrimaryFaction,
                                                  const FVector &Location, const FMythicEntityId &Trader) {
    UMythicLivingWorldSubsystem *LWS = LivingWorld.Get();
    UWorld *World = GetWorld();
    if (!LWS || !World || !EventTag.IsValid()) {
        return;
    }
    FMythicWorldEvent Event;
    Event.EventTag = EventTag;
    Event.PrimaryFaction = PrimaryFaction;
    Event.PerpEntityId = Trader;
    Event.CategoryFlags = EMythicEventCategory::Trade;
    if (UMythicTerritoryGrid *Grid = LWS->GetTerritoryGrid()) {
        Event.Cell = Grid->WorldToCell(Location);
    }
    LWS->SubmitWorldEvent(Event);
}


float UMythicTradeLedgerSubsystem::ComputeCargoValueForPlayer(AMythicPlayerController *PC) const {
    if (!PC) {
        return 0.0f;
    }
    float Total = 0.0f;
    for (UMythicInventoryComponent *Inv : PC->GetInventoryView()) {
        if (!Inv) {
            continue;
        }
        for (int32 Slot = 0; Slot < Inv->GetNumSlots(); ++Slot) {
            if (UMythicItemInstance *Item = Inv->GetItem(Slot)) {
                if (const UItemDefinition *Def = Item->GetItemDefinition()) {
                    Total += static_cast<float>(FMath::Max(Def->Value, 0)) * static_cast<float>(FMath::Max(Item->GetStacks(), 0));
                }
            }
        }
    }
    return Total;
}

float UMythicTradeLedgerSubsystem::FindRaidTemptation(AMythicPlayerController *PC) const {
    UMythicLivingWorldSubsystem *LWS = LivingWorld.Get();
    const APawn *Pawn = PC ? PC->GetPawn() : nullptr;
    UMythicTerritoryGrid *Grid = LWS ? LWS->GetTerritoryGrid() : nullptr;
    if (!Pawn || !Grid) {
        return 0.0f;
    }
    const int32 DangerTier = static_cast<int32>(Grid->GetCellDangerTier(Grid->WorldToCell(Pawn->GetActorLocation())));
    const auto &Trading = GetDefault<UMythicWorldSimulationSettings>()->Trading;
    if (DangerTier < Trading.RaidMinDangerTier) {
        return 0.0f;
    }
    return MythicCargoRisk::ComputeRaidTemptation(ComputeCargoValueForPlayer(PC), DangerTier, Trading.RaidTemptationValue, Trading.RaidMinDangerTier);
}

float UMythicTradeLedgerSubsystem::FindRaidTemptationAt(const FVector &Location) const {
    UWorld *World = GetWorld();
    if (!World) {
        return 0.0f;
    }
    const float ReachSq = FMath::Square(GetDefault<UMythicWorldSimulationSettings>()->Trading.RaidReach);
    float Highest = 0.0f;
    for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It) {
        AMythicPlayerController *PC = Cast<AMythicPlayerController>(It->Get());
        const APawn *Pawn = PC ? PC->GetPawn() : nullptr;
        if (!Pawn || FVector::DistSquared(Pawn->GetActorLocation(), Location) > ReachSq) {
            continue;
        }
        Highest = FMath::Max(Highest, FindRaidTemptation(PC));
    }
    return Highest;
}

bool UMythicTradeLedgerSubsystem::ResolveSettlementAnchor(int32 SettlementId, FVector &OutAnchor) const {
    UMythicLivingWorldSubsystem *LWS = LivingWorld.Get();
    if (!LWS || SettlementId == INDEX_NONE) {
        return false;
    }
    FMythicSettlementData Data;
    if (!LWS->CopySettlementById(SettlementId, Data)) {
        return false;
    }
    if (UMythicTerritoryGrid *Grid = LWS->GetTerritoryGrid()) {
        OutAnchor = Grid->CellToWorld(Data.CenterCell);
        return true;
    }
    return false;
}
