
#include "Misc/AutomationTest.h"
#include "Engine/World.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Async/Async.h"
#include "Components/SplineComponent.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Engine/GameInstance.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Settings/MythicDeveloperSettings.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UObject/StrongObjectPtr.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Settlements/SettlementRegistry.h"
#include "World/LivingWorld/Territory/MythicDanger.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

#if WITH_EDITOR
#include "Misc/DataValidation.h"
#endif

namespace MythicDangerMapTest {
    FMythicFactionId Faction(uint8 Index) {
        FMythicFactionId Id;
        Id.Index = Index;
        return Id;
    }

    FMythicTerritoryCell Held(uint8 FactionIndex, float Influence) {
        FMythicTerritoryCell Cell;
        Cell.DominantFaction = Faction(FactionIndex);
        Cell.Influence = Influence;
        return Cell;
    }

    struct FAuthority {
        TStrongObjectPtr<UGameInstance> Game{NewObject<UGameInstance>(GEngine)};
        UWorld *World = nullptr;
        UMythicLivingWorldSubsystem *Living = nullptr;
        UMythicTerritoryGrid *Grid = nullptr;
        UMythicFactionDatabase *Factions = nullptr;
        const UMythicTerritoryGridSettings *Settings = nullptr;
        TArray<FMythicFactionId> Nations;

        ~FAuthority() {
            if (World) {
                DestroyOwnedAbilityTestWorld(Game.Get());
            }
        }

        bool Open(FAutomationTestBase &Test) {
            Game->InitializeStandalone();
            World = Game->GetWorld();
            if (!Test.TestTrue(TEXT("standalone authority starts"), World && World->SetGameMode(FURL()))) {
                return false;
            }
            World->InitializeActorsForPlay(FURL());
            Living = Game->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
            if (!Test.TestTrue(TEXT("the shipped simulation is running"), Living && Living->IsSystemActive() && Living->GetSettings())) {
                return false;
            }
            Grid = Living->GetTerritoryGrid();
            Factions = Living->GetFactionDatabase();
            Settings = Living->GetSettings()->TerritorySettings.Get();
            if (!Test.TestTrue(TEXT("the simulation owns the grid, factions and settlements"),
                               Grid && Settings && Factions && Living->GetSettlementRegistry())) {
                return false;
            }
            Factions->ForEachAliveFaction([&](FMythicFactionId Id, const FMythicFactionData &Data) {
                if (Data.FactionTag.IsValid()) {
                    Nations.Add(Id);
                }
            });
            return Test.TestTrue(TEXT("the shipped factions include two rivals and a neutral neighbour"), Nations.Num() >= 3);
        }

        int32 Cells(float Distance) const {
            return FMath::CeilToInt(Distance / Grid->GetCellSize());
        }

        int32 AddCapital(FAutomationTestBase &Test, FName Name, FMythicCellCoord Center, FMythicFactionId Governor = {},
                         int32 HalfLength = 1) const {
            AMythicSettlement *Town = World->SpawnActor<AMythicSettlement>();
            if (!Test.TestNotNull(TEXT("the capital spawns on the authority"), Town)) {
                return INDEX_NONE;
            }
            Town->SettlementTag = FGameplayTag::RequestGameplayTag(Name);
            Town->bIsCapital = true;
            FMythicFactionData Data;
            if (Governor.IsValid() && Factions->GetFaction(Governor, Data)) {
                Town->InitialFactionTag = Data.FactionTag;
            }

            // Put each edge between cell centres so the registered raster has a unique middle cell.
            Town->SetActorLocation(Grid->CellToWorld(Center));
            const double X = Grid->GetCellSize() * 1.5;
            const double Y = Grid->GetCellSize() * (HalfLength + 0.5);
            USplineComponent *Boundary = Town->GetBoundarySpline();
            Boundary->SetSplinePoints({{-X, -Y, 0}, {X, -Y, 0}, {X, Y, 0}, {-X, Y, 0}}, ESplineCoordinateSpace::Local, false);
            for (int32 Point = 0; Point < Boundary->GetNumberOfSplinePoints(); ++Point) {
                Boundary->SetSplinePointType(Point, ESplinePointType::Linear, false);
            }
            Boundary->SetClosedLoop(true);
            Town->DispatchBeginPlay();

            const auto *Registered = Living->GetSettlementRegistry()->GetSettlementAtCell(Center);
            if (!Test.TestTrue(TEXT("the settlement registered its actual footprint and governor"),
                               Registered && Registered->CenterCell == Center && Registered->GoverningFaction == Governor
                                   && Registered->SettlementTag == Town->SettlementTag && Registered->bIsCapital)) {
                return INDEX_NONE;
            }
            return Registered->SettlementId;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicDangerMapBandsTest,
    "Mythic.World.DangerMap.Bands",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicDangerMapBandsTest::RunTest(const FString &Parameters) {
    const FMythicDangerTierParams P;
    TestTrue(TEXT("authored defaults rise from Low to Extreme"), P.AreBandsAscending());

    TestEqual(TEXT("a safe zone is Safe however far and however hostile"),
              FMythicDanger::ComputeDangerTier(1000000.0f, 1.0f, true, P), EMythicDangerTier::Safe);
    TestEqual(TEXT("beside the capital is Safe"),
              FMythicDanger::ComputeDangerTier(0.0f, 0.0f, false, P), EMythicDangerTier::Safe);
    TestEqual(TEXT("just short of 150 m is Safe"),
              FMythicDanger::ComputeDangerTier(14999.0f, 0.0f, false, P), EMythicDangerTier::Safe);
    TestEqual(TEXT("150 m is Low"),
              FMythicDanger::ComputeDangerTier(15000.0f, 0.0f, false, P), EMythicDangerTier::Low);
    TestEqual(TEXT("400 m is Moderate"),
              FMythicDanger::ComputeDangerTier(40000.0f, 0.0f, false, P), EMythicDangerTier::Moderate);
    TestEqual(TEXT("750 m is High"),
              FMythicDanger::ComputeDangerTier(75000.0f, 0.0f, false, P), EMythicDangerTier::High);
    TestEqual(TEXT("1250 m is Extreme"),
              FMythicDanger::ComputeDangerTier(125000.0f, 0.0f, false, P), EMythicDangerTier::Extreme);
    TestEqual(TEXT("far and fully hostile clamps to Extreme"),
              FMythicDanger::ComputeDangerTier(1000000.0f, 1.0f, false, P), EMythicDangerTier::Extreme);

    TestEqual(TEXT("a full hostile hold adds two tiers"),
              FMythicDanger::ComputeDangerTier(0.0f, 1.0f, false, P), EMythicDangerTier::Moderate);
    TestEqual(TEXT("a faint hostile hold rounds to nothing"),
              FMythicDanger::ComputeDangerTier(0.0f, 0.2f, false, P), EMythicDangerTier::Safe);
    TestEqual(TEXT("a modest hostile hold adds one tier"),
              FMythicDanger::ComputeDangerTier(15000.0f, 0.3f, false, P), EMythicDangerTier::Moderate);

    {
        uint8 Previous = 0;
        bool bMonotonic = true;
        for (int32 Step = 0; Step <= 40; ++Step) {
            const uint8 Current = static_cast<uint8>(
                FMythicDanger::ComputeDangerTier(static_cast<float>(Step) * 5000.0f, 0.4f, false, P));
            bMonotonic &= Current >= Previous;
            Previous = Current;
        }
        TestTrue(TEXT("danger never falls with distance"), bMonotonic);
    }

    {
        uint8 Previous = 0;
        bool bMonotonic = true;
        for (int32 Step = 0; Step <= 20; ++Step) {
            const uint8 Current = static_cast<uint8>(
                FMythicDanger::ComputeDangerTier(50000.0f, static_cast<float>(Step) / 20.0f, false, P));
            bMonotonic &= Current >= Previous;
            Previous = Current;
        }
        TestTrue(TEXT("danger never falls as a hostile hold strengthens"), bMonotonic);
    }

    FMythicDangerTierParams Zero;
    Zero.LowTierDistance = 0.0f;
    TestFalse(TEXT("a Low band at the capital itself is rejected"), Zero.AreBandsAscending());

    FMythicDangerTierParams Flat;
    Flat.HighTierDistance = Flat.ModerateTierDistance;
    TestFalse(TEXT("two bands at the same distance are rejected"), Flat.AreBandsAscending());

    FMythicDangerTierParams Reversed;
    Reversed.ExtremeTierDistance = Reversed.HighTierDistance - 1.0f;
    TestFalse(TEXT("Extreme nearer than High is rejected"), Reversed.AreBandsAscending());

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicDangerMapHostileHoldTest,
    "Mythic.World.DangerMap.HostileHold",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicDangerMapHostileHoldTest::RunTest(const FString &Parameters) {
    using MythicDangerMapTest::Faction;
    using MythicDangerMapTest::Held;

    static constexpr uint8 Home = 0;
    static constexpr uint8 Bandits = 1;
    static constexpr uint8 Traders = 2;
    static constexpr uint8 Rivals = 3;
    const auto AreHostile = [](FMythicFactionId A, FMythicFactionId B) {
        const auto IsPair = [A, B](uint8 X, uint8 Y) {
            return (A.Index == X && B.Index == Y) || (A.Index == Y && B.Index == X);
        };
        return IsPair(Home, Bandits) || IsPair(Bandits, Rivals);
    };
    const auto EveryoneHostile = [](FMythicFactionId, FMythicFactionId) { return true; };

    const FMythicTerritoryCell Unheld;
    const FMythicTerritoryCell Quiet[4] = {Unheld, Unheld, Unheld, Unheld};
    const FMythicTerritoryCell BanditBorder[4] = {Held(Bandits, 0.3f), Unheld, Held(Home, 1.0f), Unheld};
    const FMythicTerritoryCell TwoBandits[4] = {Held(Bandits, 0.3f), Held(Bandits, 0.7f), Unheld, Unheld};
    const FMythicTerritoryCell RivalFront[4] = {Held(Bandits, 0.4f), Unheld, Unheld, Unheld};
    const FMythicTerritoryCell HomeGround[4] = {Held(Home, 1.0f), Held(Home, 0.5f), Unheld, Unheld};

    TestFalse(TEXT("an unheld cell is never a contested border"),
              FMythicDanger::StrongestHostileNeighbour(Unheld, BanditBorder, AreHostile).IsSet());
    TestFalse(TEXT("a quiet cell is not a contested border"),
              FMythicDanger::StrongestHostileNeighbour(Held(Home, 1.0f), Quiet, AreHostile).IsSet());
    TestFalse(TEXT("a faction never borders itself"),
              FMythicDanger::StrongestHostileNeighbour(Held(Home, 1.0f), HomeGround, EveryoneHostile).IsSet());
    TestTrue(TEXT("a cell beside a hostile hold is a contested border"),
             FMythicDanger::StrongestHostileNeighbour(Held(Home, 1.0f), BanditBorder, AreHostile).IsSet());

    TestEqual(TEXT("an unheld cell faces no hold, even beside bandits"),
              FMythicDanger::HostileHoldStrength(Unheld, BanditBorder, Faction(Home), AreHostile), 0.0f);
    TestEqual(TEXT("the capital's own hold never raises danger"),
              FMythicDanger::HostileHoldStrength(Held(Home, 1.0f), Quiet, Faction(Home), AreHostile), 0.0f);
    TestEqual(TEXT("a faction at peace with the capital is no threat"),
              FMythicDanger::HostileHoldStrength(Held(Traders, 0.8f), Quiet, Faction(Home), AreHostile), 0.0f);
    TestEqual(TEXT("an enemy-held cell reads its holder's strength"),
              FMythicDanger::HostileHoldStrength(Held(Bandits, 0.6f), Quiet, Faction(Home), AreHostile), 0.6f);
    TestEqual(TEXT("without a capital an uncontested hold is no threat"),
              FMythicDanger::HostileHoldStrength(Held(Bandits, 0.6f), Quiet, FMythicFactionId(), AreHostile), 0.0f);
    TestEqual(TEXT("a contested border reads the enemy's strength, not the defender's"),
              FMythicDanger::HostileHoldStrength(Held(Home, 1.0f), BanditBorder, Faction(Home), AreHostile), 0.3f);
    TestEqual(TEXT("the strongest hostile neighbour sets the threat"),
              FMythicDanger::HostileHoldStrength(Held(Home, 1.0f), TwoBandits, Faction(Home), AreHostile), 0.7f);
    TestEqual(TEXT("a front between two other factions is still contested"),
              FMythicDanger::HostileHoldStrength(Held(Rivals, 0.5f), RivalFront, Faction(Home), AreHostile), 0.4f);

    const FMythicDangerTierParams P;
    TestEqual(TEXT("a fully held home cell beside the capital stays Safe"),
              FMythicDanger::ComputeDangerTier(
                  0.0f, FMythicDanger::HostileHoldStrength(Held(Home, 1.0f), Quiet, Faction(Home), AreHostile), false, P),
              EMythicDangerTier::Safe);
    TestEqual(TEXT("a fully held bandit cell beside the capital is Moderate"),
              FMythicDanger::ComputeDangerTier(
                  0.0f, FMythicDanger::HostileHoldStrength(Held(Bandits, 1.0f), Quiet, Faction(Home), AreHostile), false, P),
              EMythicDangerTier::Moderate);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicDangerMapCapitalAnchorTest,
    "Mythic.World.DangerMap.CapitalAnchor",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicDangerMapCapitalAnchorTest::RunTest(const FString &Parameters) {
    MythicDangerMapTest::FAuthority Server;
    if (!Server.Open(*this)) {
        return false;
    }
    auto *Grid = Server.Grid;
    const auto &Bands = Server.Settings->DangerTiers;
    const int32 Low = Server.Cells(Bands.LowTierDistance);
    const int32 District = Low + 1;
    const FMythicCellCoord Center(1, District);
    const FMythicCellCoord FarCorner(Grid->GetWidth() - 1, Grid->GetHeight() - 1);
    const auto TierAt = [&](int32 X, int32 Y) {
        return Grid->GetCellDangerTier({Center.X + X, Center.Y + Y});
    };

    TestEqual(TEXT("with no capital the far corner is not frontier"), Grid->GetCellDangerTier(FarCorner), EMythicDangerTier::Safe);
    if (Server.AddCapital(*this, TEXT("Settlement.IronHill"), Center, {}, District) == INDEX_NONE) {
        return false;
    }
    TestEqual(TEXT("the capital centre is Safe"), TierAt(0, 0), EMythicDangerTier::Safe);
    TestEqual(TEXT("the capital's edge is Safe"), TierAt(1, District), EMythicDangerTier::Safe);
    TestEqual(TEXT("an outlying district stays Safe beyond the Low band"), TierAt(0, District), EMythicDangerTier::Safe);
    TestEqual(TEXT("open ground at the same distance is Low"), TierAt(District, 0), EMythicDangerTier::Low);
    TestEqual(TEXT("the cell before the Low band stays Safe"), TierAt(Low - 1, 0), EMythicDangerTier::Safe);
    TestEqual(TEXT("the first Low cell reads Low"), TierAt(Low, 0), EMythicDangerTier::Low);
    TestEqual(TEXT("the first Moderate cell reads Moderate"), TierAt(Server.Cells(Bands.ModerateTierDistance), 0), EMythicDangerTier::Moderate);
    TestEqual(TEXT("the first High cell reads High"), TierAt(Server.Cells(Bands.HighTierDistance), 0), EMythicDangerTier::High);
    TestEqual(TEXT("the first Extreme cell reads Extreme"), TierAt(Server.Cells(Bands.ExtremeTierDistance), 0), EMythicDangerTier::Extreme);
    const int32 Diagonal = Server.Cells(Bands.ModerateTierDistance / UE_SQRT_2);
    TestEqual(TEXT("diagonal distance also reaches Moderate"), TierAt(Diagonal, Diagonal), EMythicDangerTier::Moderate);
    TestEqual(TEXT("the far corner is Extreme"), Grid->GetCellDangerTier(FarCorner), EMythicDangerTier::Extreme);

    const FMythicCellCoord Claim(FarCorner.X - 1, FarCorner.Y);
    Grid->SetCellPlayerOwned(Claim, true);
    Grid->CommitWrites();
    TestEqual(TEXT("a player-owned cell is Safe in Extreme country"), Grid->GetCellDangerTier(Claim), EMythicDangerTier::Safe);
    TestEqual(TEXT("the cell beside it is still Extreme"), Grid->GetCellDangerTier(FarCorner), EMythicDangerTier::Extreme);

    const FMythicCellCoord Second(FarCorner.X - Low, FarCorner.Y - Low);
    if (Server.AddCapital(*this, TEXT("Settlement.JoesVillage"), Second) == INDEX_NONE) {
        return false;
    }
    TestEqual(TEXT("a capital registered later anchors its own surroundings"),
              Grid->GetCellDangerTier({Second.X + 2, Second.Y}), EMythicDangerTier::Safe);
    TestEqual(TEXT("the far corner now measures from the nearer capital"), Grid->GetCellDangerTier(FarCorner), EMythicDangerTier::Low);
    TestEqual(TEXT("the first capital's surroundings are unchanged"), TierAt(Low, 0), EMythicDangerTier::Low);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicDangerMapHostileGridTest,
    "Mythic.World.DangerMap.HostileGrid",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicDangerMapHostileGridTest::RunTest(const FString &Parameters) {
    MythicDangerMapTest::FAuthority Server;
    if (!Server.Open(*this)) {
        return false;
    }
    const auto Home = Server.Nations[0];
    const auto Bandits = Server.Nations[1];
    const auto Traders = Server.Nations[2];
    auto *Factions = Server.Factions;
    Factions->SetRelationship(Home, Bandits, EMythicFactionRelation::Hostile);
    Factions->SetRelationship(Home, Traders, EMythicFactionRelation::Neutral);
    Factions->CommitWrites();

    auto *Grid = Server.Grid;
    const FMythicCellCoord First(1, 1);
    const FMythicCellCoord Second(Grid->GetWidth() - 2, Grid->GetHeight() - 2);
    if (Server.AddCapital(*this, TEXT("Settlement.IronHill"), First, Home) == INDEX_NONE
        || Server.AddCapital(*this, TEXT("Settlement.JoesVillage"), Second, Bandits) == INDEX_NONE) {
        return false;
    }

    const int32 Low = Server.Cells(Server.Settings->DangerTiers.LowTierDistance);
    const FMythicCellCoord BorderField(First.X + Low - 1, First.Y);
    const FMythicCellCoord BanditCamp(BorderField.X, BorderField.Y + 1);
    const FMythicCellCoord QuietField(BorderField.X, BorderField.Y - 1);
    const FMythicCellCoord DiagonalField(BorderField.X + 1, BorderField.Y);
    const FMythicCellCoord TradePost(First.X, First.Y + Low);
    const FMythicCellCoord HomeOutpost(Second.X - 2, Second.Y);
    const FMythicCellCoord BanditField(Second.X, Second.Y - 2);
    Grid->SetCellInfluence(BanditCamp, Bandits, 0.6f);
    Grid->SetCellInfluence(BorderField, Home, 1.0f);
    Grid->SetCellInfluence(QuietField, Home, 1.0f);
    Grid->SetCellInfluence(DiagonalField, Home, 1.0f);
    Grid->SetCellInfluence(TradePost, Traders, 1.0f);
    Grid->SetCellInfluence(HomeOutpost, Home, 1.0f);
    Grid->SetCellInfluence(BanditField, Bandits, 1.0f);
    Grid->CommitWrites();

    TestEqual(TEXT("a bandit camp beside the home capital is Moderate"),
              Grid->GetCellDangerTier(BanditCamp), EMythicDangerTier::Moderate);
    TestEqual(TEXT("a home field bordering the camp reads the bandits' strength"),
              Grid->GetCellDangerTier(BorderField), EMythicDangerTier::Low);
    TestEqual(TEXT("a home field away from the camp stays Safe"),
              Grid->GetCellDangerTier(QuietField), EMythicDangerTier::Safe);
    TestEqual(TEXT("a diagonal neighbour is not a border, so the edge of the Low band stays Low"),
              Grid->GetCellDangerTier(DiagonalField), EMythicDangerTier::Low);
    TestEqual(TEXT("a faction at peace with the capital holds ground without raising it"),
              Grid->GetCellDangerTier(TradePost), EMythicDangerTier::Low);
    TestEqual(TEXT("a home outpost beside the bandit capital is enemy ground"),
              Grid->GetCellDangerTier(HomeOutpost), EMythicDangerTier::Moderate);
    TestEqual(TEXT("the bandits' own ground beside their capital is not raised"),
              Grid->GetCellDangerTier(BanditField), EMythicDangerTier::Safe);

    TestTrue(TEXT("the bandit camp is a contested border"), Grid->IsContestedBorder(BanditCamp));
    TestTrue(TEXT("the home field facing it is a contested border"), Grid->IsContestedBorder(BorderField));
    TestFalse(TEXT("a field behind the line is not"), Grid->IsContestedBorder(QuietField));
    TestFalse(TEXT("a field touching the camp only at a corner is not"), Grid->IsContestedBorder(DiagonalField));
    TestFalse(TEXT("unheld ground is not"), Grid->IsContestedBorder(FMythicCellCoord(30, 30)));
    TestFalse(TEXT("off the grid is not"), Grid->IsContestedBorder(FMythicCellCoord(-1, -1)));

    Factions->SetRelationship(Home, Bandits, EMythicFactionRelation::Neutral);
    Factions->CommitWrites();
    TestEqual(TEXT("peace calms the camp without waiting for a territory commit"),
              Grid->GetCellDangerTier(BanditCamp), EMythicDangerTier::Safe);
    TestEqual(TEXT("peace calms the border field"), Grid->GetCellDangerTier(BorderField), EMythicDangerTier::Safe);
    TestFalse(TEXT("peace ends the contested border"), Grid->IsContestedBorder(BorderField));

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicDangerMapRegistrationPublishesTest,
    "Mythic.World.DangerMap.RegistrationPublishes",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicDangerMapRegistrationPublishesTest::RunTest(const FString &Parameters) {
    MythicDangerMapTest::FAuthority Server;
    if (!Server.Open(*this)) {
        return false;
    }
    auto *Grid = Server.Grid;
    const FMythicCellCoord FarCorner(Grid->GetWidth() - 1, Grid->GetHeight() - 1);
    TestEqual(TEXT("without a capital the far corner is Safe"), Grid->GetCellDangerTier(FarCorner), EMythicDangerTier::Safe);
    if (Server.AddCapital(*this, TEXT("Settlement.IronHill"), {1, 1}) == INDEX_NONE) {
        return false;
    }
    TestEqual(TEXT("registration with no governor publishes the capital before the next tick"),
              Grid->GetCellDangerTier(FarCorner), EMythicDangerTier::Extreme);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicTownPublicationTest,
    "Mythic.LivingWorld.Settlement.Publication",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicTownPublicationTest::RunTest(const FString &Parameters) {
    MythicDangerMapTest::FAuthority Server;
    if (!Server.Open(*this)) {
        return false;
    }
    const auto Home = Server.Nations[0];
    const auto Next = Server.Nations[1];
    const auto Third = Server.Nations[2];
    const FMythicCellCoord Center(1, 1);
    const int32 Id = Server.AddCapital(*this, TEXT("Settlement.IronHill"), Center, Home);
    if (Id == INDEX_NONE) {
        return false;
    }
    auto *Registry = Server.Living->GetSettlementRegistry();
    TestEqual(TEXT("negative X never aliases the preceding row"), Registry->SettlementAt({-1, Center.Y}), INDEX_NONE);
    TestEqual(TEXT("the first cell outside the grid is excluded"), Registry->SettlementAt({Server.Grid->GetWidth(), 0}), INDEX_NONE);
    const uint64 Before = Registry->GetPublicRevision();
    {
        const UMythicSettlementRegistry::FReadScope Read(*Registry);
        const auto *Pinned = Registry->GetSettlementAtCell(Center);
        Async(EAsyncExecution::ThreadPool, [&, Registry] {
            for (const auto Governor : {Next, Home, Next, Third}) {
                Registry->TransferSettlement(Id, Governor, Server.Grid, Server.Factions, Server.Living->GetCausalFabric());
                Registry->CommitWrites();
            }
        }).Get();
        TestTrue(TEXT("nested reads preserve the entire publication"),
                 Pinned && Pinned->GoverningFaction == Home && Registry->GetSettlementData(Id)->GoverningFaction == Home);
    }
    TestTrue(TEXT("the next read adopts the last of several transfers"),
             Registry->GetSettlementAtCell(Center)->GoverningFaction == Third && Registry->GetPublicRevision() > Before);
    const uint64 Current = Registry->GetPublicRevision();
    Registry->CommitWrites();
    TestEqual(TEXT("idle commits leave the public revision alone"), Registry->GetPublicRevision(), Current);

    int32 Reads = 0;
    if (FParse::Value(FCommandLine::Get(), TEXT("MythicSettlementReads="), Reads) && Reads > 0) {
        int32 Hits = 0;
        FMythicSettlementData Copy;
        const double Start = FPlatformTime::Seconds();
        for (int32 Index = 0; Index < Reads; ++Index) {
            Hits += Server.Living->CopySettlementAtCell(Center, Copy);
        }
        const double Middle = FPlatformTime::Seconds();
        for (int32 Index = 0; Index < Reads; ++Index) {
            Hits -= Server.Living->IsSettlementCell(Center);
        }
        const double End = FPlatformTime::Seconds();
        TestEqual(TEXT("membership and full reads agree"), Hits, 0);
        AddInfo(FString::Printf(TEXT("Settlement reads=%d full_ms=%.4f membership_ms=%.4f"), Reads,
                                (Middle - Start) * 1000., (End - Middle) * 1000.));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicDangerMapLoadRestoresGovernorTest,
    "Mythic.World.DangerMap.LoadRestoresGovernor",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicDangerMapLoadRestoresGovernorTest::RunTest(const FString &Parameters) {
    MythicDangerMapTest::FAuthority Server;
    if (!Server.Open(*this)) {
        return false;
    }
    const auto Home = Server.Nations[0];
    const auto Bandits = Server.Nations[1];
    Server.Factions->SetRelationship(Home, Bandits, EMythicFactionRelation::Hostile);
    Server.Factions->CommitWrites();
    const FMythicCellCoord Center(1, 1);
    const int32 CapitalId = Server.AddCapital(*this, TEXT("Settlement.IronHill"), Center, Home);
    if (CapitalId == INDEX_NONE) {
        return false;
    }

    auto *Grid = Server.Grid;
    const FMythicCellCoord BanditCamp(Center.X + 2, Center.Y + 1);
    Grid->SetCellInfluence(BanditCamp, Bandits, 1.0f);
    Grid->CommitWrites();
    TestEqual(TEXT("a bandit camp beside the home capital is Moderate"),
              Grid->GetCellDangerTier(BanditCamp), EMythicDangerTier::Moderate);

    TArray<uint8> Saved;
    FMemoryWriter Writer(Saved);
    Server.Living->SaveLivingWorld(Writer);
    if (!TestFalse(TEXT("the living world saves"), Writer.IsError())) {
        return false;
    }

    Server.Living->TransferSettlement(CapitalId, Bandits);
    const auto *Registry = Server.Living->GetSettlementRegistry();
    TestTrue(TEXT("a request leaves the current publication intact"),
             Registry->GetSettlementData(CapitalId)->GoverningFaction == Home);
    TArray<uint8> Changed;
    FMemoryWriter Checkpoint(Changed);
    Server.Living->SaveLivingWorld(Checkpoint);
    TestTrue(TEXT("the checkpoint drains the request before saving"),
             !Checkpoint.IsError() && Registry->GetSettlementData(CapitalId)->GoverningFaction == Bandits);
    TestEqual(TEXT("once the bandits hold the capital their camp is home ground"),
              Grid->GetCellDangerTier(BanditCamp), EMythicDangerTier::Safe);

    FMemoryReader Reader(Saved);
    Server.Living->LoadLivingWorld(Reader);
    if (!TestTrue(TEXT("the complete world save loads"), !Reader.IsError() && Reader.AtEnd())) {
        return false;
    }
    const auto *Restored = Server.Living->GetSettlementRegistry()->GetSettlementAtCell(Center);
    TestTrue(TEXT("the saved governor is restored"), Restored && Restored->GoverningFaction == Home);
    TestEqual(TEXT("the restored governor makes the camp enemy ground again"),
              Grid->GetCellDangerTier(BanditCamp), EMythicDangerTier::Moderate);
    return true;
}

#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicDangerMapSettlementsAlwaysLoadTest,
    "Mythic.World.DangerMap.SettlementsAlwaysLoad",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicDangerMapSettlementsAlwaysLoadTest::RunTest(const FString &Parameters) {
    const AMythicSettlement *Settlement = GetDefault<AMythicSettlement>();
    TestFalse(TEXT("a settlement loads with its world, so a capital anchors danger before any player streams it in"),
              Settlement->GetIsSpatiallyLoaded());
    TestFalse(TEXT("a placed settlement cannot be switched back to streaming"), Settlement->CanChangeIsSpatiallyLoadedFlag());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicDangerMapSettingsValidationTest,
    "Mythic.World.DangerMap.SettingsValidation",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicDangerMapSettingsValidationTest::RunTest(const FString &Parameters) {
    const UMythicLivingWorldSettings *LivingWorldSettings =
        GetDefault<UMythicDeveloperSettings>()->LivingWorldSettings.LoadSynchronous();
    const UMythicTerritoryGridSettings *Shipped =
        LivingWorldSettings ? LivingWorldSettings->TerritorySettings.LoadSynchronous() : nullptr;
    if (!TestNotNull(TEXT("the shipped territory grid settings load"), Shipped)) {
        return false;
    }
    FDataValidationContext ShippedContext;
    TestEqual(TEXT("the shipped danger tiers pass their authoring rules"),
              Shipped->IsDataValid(ShippedContext), EDataValidationResult::Valid);

    UMythicTerritoryGridSettings *Broken = NewObject<UMythicTerritoryGridSettings>();
    Broken->DangerTiers.HighTierDistance = Broken->DangerTiers.ExtremeTierDistance;
    FDataValidationContext BrokenContext;
    TestEqual(TEXT("a High band that meets Extreme is rejected"),
              Broken->IsDataValid(BrokenContext), EDataValidationResult::Invalid);
    TestEqual(TEXT("the rejection says what is wrong"), static_cast<int32>(BrokenContext.GetNumErrors()), 1);

    return true;
}
#endif

#endif
