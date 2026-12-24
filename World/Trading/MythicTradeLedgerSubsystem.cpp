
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
#include "World/POI/MythicPOIDiscoverySubsystem.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Player/MythicFactionStandingComponent.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Storage/MythicWorldStorage.h"
#include "Itemization/Vendor/MythicPlayerStallComponent.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "GameFramework/Pawn.h"
#include "Engine/World.h"
#include "Mythic.h"

bool UMythicTradeLedgerSubsystem::ShouldCreateAuthoritySubsystem(const UWorld &World) const {
    const UMythicWorldSimulationSettings *Sim = GetDefault<UMythicWorldSimulationSettings>();
    return Sim && Sim->bEnableTrading;
}

void UMythicTradeLedgerSubsystem::OnWorldBeginPlay(UWorld &InWorld) {
    Super::OnWorldBeginPlay(InWorld);
    if (!IsAuthority()) {
        return;
    }
    if (UMythicLivingWorldSubsystem *LWS = InWorld.GetSubsystem<UMythicLivingWorldSubsystem>()) {
        LivingWorld = LWS;
        CommitHandle = LWS->OnWorldSimCommitted.AddUObject(this, &UMythicTradeLedgerSubsystem::HandleWorldSimCommitted);
    }
    UE_LOG(Myth, Log, TEXT("TradeLedger: subsystem live (trading enabled)"));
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
    RumorSnapshot.Reset();
    OpenOffers.Reset();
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

    SampleLedger(NowSeconds);
    EmitRumorBeat(NowSeconds);
    ShopAtStalls(NowSeconds);

    for (int32 i = OpenOffers.Num() - 1; i >= 0; --i) {
        if (NowSeconds >= OpenOffers[i].ExpireTimeSeconds) {
            OpenOffers.RemoveAt(i);
        }
    }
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

void UMythicTradeLedgerSubsystem::SampleLedger(double NowSeconds) {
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
        Entry.SampledAtSeconds = NowSeconds;
        LiveLedger.Add(Id, Entry);
    }

    const UMythicWorldSimulationSettings *Sim = GetDefault<UMythicWorldSimulationSettings>();
    const float RefreshSeconds = Sim ? FMath::Max(Sim->Trading.RumorSnapshotRefreshSeconds, 1.0f) : 300.0f;
    if (NowSeconds - LastRumorSnapshotSeconds >= RefreshSeconds) {
        RumorSnapshot = LiveLedger;
        LastRumorSnapshotSeconds = NowSeconds;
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


bool UMythicTradeLedgerSubsystem::GetLedgerViewForPlayer(int32 SettlementId, AMythicPlayerController *Reader,
                                                         FMythicTradeLedgerView &OutView) const {
    const FMythicTradeLedgerEntry *Live = LiveLedger.Find(SettlementId);
    if (!Live) {
        return false;
    }
    FMythicFactionId Faction;
    Faction.Index = Live->GoverningFactionIndex;

    bool bPOIUnlocked = false;
    FVector Anchor;
    if (ResolveSettlementAnchor(SettlementId, Anchor)) {
        if (const auto *POI = GetWorld()->GetSubsystem<UMythicPOIDiscoverySubsystem>()) {
            bPOIUnlocked = POI->ResolveCurrentPOI(Anchor) != INDEX_NONE;
        }
    }

    bool bStandingOk = false;
    if (Reader && Faction.IsValid()) {
        const AMythicPlayerState *PS = Reader->GetPlayerState<AMythicPlayerState>();
        if (const UMythicFactionStandingComponent *Standing = PS ? PS->GetFactionStanding() : nullptr) {
            bStandingOk = Standing->TierForStanding(Standing->GetStanding(Faction)) != EMythicStandingTier::Hostile;
        }
    }

    OutView = FMythicTradeLedgerView();
    OutView.SettlementId = SettlementId;
    OutView.GoverningFaction = Faction;

    if (MythicTradeLedger::IsLedgerLiveForReader(bPOIUnlocked, bStandingOk)) {
        OutView.bLive = true;
        OutView.Staleness = 0.0f;
        OutView.Prices = Live->Prices;
        OutView.Reserves = Live->Reserves;
        return true;
    }

    const FMythicTradeLedgerEntry *Rumor = RumorSnapshot.Find(SettlementId);
    if (!Rumor) {
        return false;
    }
    const UMythicWorldSimulationSettings *Sim = GetDefault<UMythicWorldSimulationSettings>();
    const float HalfLife = Sim ? Sim->Trading.LedgerStalenessHalfLifeSeconds : 600.0f;
    const double Now = GetWorld() ? UMythicClockSubsystem::Now(*GetWorld()) : Rumor->SampledAtSeconds;
    const float Staleness = MythicTradeLedger::ComputeStaleness(Now - Rumor->SampledAtSeconds, HalfLife);
    OutView.bLive = false;
    OutView.Staleness = Staleness;
    for (int32 AxisOrd = 0; AxisOrd < ResourceTypeCount; ++AxisOrd) {
        const EMythicResourceType Axis = MythicResources::All[AxisOrd];
        OutView.Prices.GetResourceMutable(Axis) =
            MythicTradeLedger::QuantizeStalePrice(Rumor->Prices.GetResource(Axis), Staleness);
    }
    return true;
}

TArray<int32> UMythicTradeLedgerSubsystem::GetLedgerSettlementIds() const {
    TArray<int32> Ids;
    LiveLedger.GenerateKeyArray(Ids);
    return Ids;
}


int32 UMythicTradeLedgerSubsystem::RegisterContractOffer(FMythicTradeContractOffer Offer) {
    if (!IsAuthority() || !Offer.FactionId.IsValid() || Offer.Units <= 0 || !Offer.DeliveryItemTag.IsValid()) {
        return INDEX_NONE;
    }
    for (const FMythicTradeContractOffer &Open : OpenOffers) {
        if (Open.QuestKind == Offer.QuestKind && Open.FactionId == Offer.FactionId) {
            return INDEX_NONE;
        }
    }
    const UMythicWorldSimulationSettings *Sim = GetDefault<UMythicWorldSimulationSettings>();
    const float Lifetime = Sim ? Sim->Trading.ContractOfferLifetimeSeconds : 900.0f;
    const UWorld *World = GetWorld();
    Offer.OfferId = NextOfferId++;
    Offer.ExpireTimeSeconds = (World ? UMythicClockSubsystem::Now(*World) : 0.0) + Lifetime;
    const int32 OfferId = Offer.OfferId;
    const int32 SettlementId = Offer.SettlementId;
    const FMythicFactionId Faction = Offer.FactionId;
    OpenOffers.Add(MoveTemp(Offer));

    FVector Anchor = FVector::ZeroVector;
    ResolveSettlementAnchor(SettlementId, Anchor);
    SubmitTradeBeat(TAG_TRADING_EVENT_CONTRACT_POSTED, Faction, Anchor);
    UE_LOG(Myth, Log, TEXT("TradeLedger: contract offer %d posted (faction %d, settlement %d)"), OfferId,
           static_cast<int32>(Faction.Index), SettlementId);
    return OfferId;
}

const FMythicTradeContractOffer *UMythicTradeLedgerSubsystem::FindOffer(int32 OfferId) const {
    for (const FMythicTradeContractOffer &Open : OpenOffers) {
        if (Open.OfferId == OfferId) {
            return &Open;
        }
    }
    return nullptr;
}

void UMythicTradeLedgerSubsystem::GetOpenOfferKinds(TArray<FGameplayTag> &OutKinds) const {
    for (const FMythicTradeContractOffer &Open : OpenOffers) {
        OutKinds.Add(Open.QuestKind);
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

float UMythicTradeLedgerSubsystem::GetCargoHeatForPlayer(AMythicPlayerController *PC) const {
    UMythicLivingWorldSubsystem *LWS = LivingWorld.Get();
    const APawn *Pawn = PC ? PC->GetPawn() : nullptr;
    UMythicTerritoryGrid *Grid = LWS ? LWS->GetTerritoryGrid() : nullptr;
    if (!Pawn || !Grid) {
        return 0.0f;
    }
    const int32 DangerTier = static_cast<int32>(Grid->GetCellDangerTier(Grid->WorldToCell(Pawn->GetActorLocation())));
    const UMythicWorldSimulationSettings *Sim = GetDefault<UMythicWorldSimulationSettings>();
    const float ValueRef = Sim ? Sim->Trading.CargoHeatValueReference : 2000.0f;
    const int32 MinTier = Sim ? Sim->Trading.CargoHeatMinDangerTier : 2;
    if (DangerTier < MinTier) {
        return 0.0f;
    }
    return MythicCargoRisk::ComputeCargoHeat(ComputeCargoValueForPlayer(PC), DangerTier, ValueRef, MinTier);
}

float UMythicTradeLedgerSubsystem::GetMaxCargoHeatAt(const FVector &Location, float Radius) const {
    UWorld *World = GetWorld();
    if (!World) {
        return 0.0f;
    }
    const float RadiusSq = FMath::Square(FMath::Max(Radius, 0.0f));
    float MaxHeat = 0.0f;
    for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It) {
        AMythicPlayerController *PC = Cast<AMythicPlayerController>(It->Get());
        const APawn *Pawn = PC ? PC->GetPawn() : nullptr;
        if (!Pawn || FVector::DistSquared(Pawn->GetActorLocation(), Location) > RadiusSq) {
            continue;
        }
        MaxHeat = FMath::Max(MaxHeat, GetCargoHeatForPlayer(PC));
    }
    return MaxHeat;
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
