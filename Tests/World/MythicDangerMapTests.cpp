
#include "Misc/AutomationTest.h"
#include "Engine/GameInstance.h"
#include "NativeGameplayTags.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Settings/MythicDeveloperSettings.h"
#include "UObject/UnrealType.h"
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

UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_TEST_DANGER_CAPITAL, "Test.DangerMap.Capital");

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

    UMythicLivingWorldSubsystem *MakeLivingWorld() {
        UGameInstance *GameInstance = NewObject<UGameInstance>(GetTransientPackage());
        return NewObject<UMythicLivingWorldSubsystem>(GameInstance);
    }

    UMythicTerritoryGrid *MakeGrid(UMythicLivingWorldSubsystem *LivingWorld, int32 Size, float CellWorldSize) {
        UMythicTerritoryGridSettings *Settings = NewObject<UMythicTerritoryGridSettings>();
        Settings->GridWidth = Size;
        Settings->GridHeight = Size;
        Settings->CellWorldSize = CellWorldSize;
        UMythicTerritoryGrid *Grid = NewObject<UMythicTerritoryGrid>(LivingWorld);
        Grid->Initialize(Settings);
        return Grid;
    }

    /** Three registered factions, of which only A and B are at war. */
    UMythicFactionDatabase *MakeFactions(UMythicLivingWorldSubsystem *LivingWorld, FMythicFactionId A, FMythicFactionId B) {
        UMythicFactionDatabaseSettings *Settings = NewObject<UMythicFactionDatabaseSettings>();
        Settings->MaxFactions = 4;
        Settings->InitialFactions.SetNum(3);
        UMythicFactionDatabase *Factions = NewObject<UMythicFactionDatabase>(LivingWorld);
        Factions->Initialize(Settings);
        Factions->SetRelationship(A, B, EMythicFactionRelation::Hostile);
        Factions->CommitWrites();
        return Factions;
    }

    /** The living world builds its grid and faction database in Initialize, which needs a world, so tests install their own. */
    bool Install(FAutomationTestBase &Test, UMythicLivingWorldSubsystem *LivingWorld, const TCHAR *Field, UObject *Value) {
        const FObjectProperty *Property = FindFProperty<FObjectProperty>(UMythicLivingWorldSubsystem::StaticClass(), Field);
        if (!Test.TestNotNull(*FString::Printf(TEXT("the living world keeps %s in a reflected field"), Field), Property)) {
            return false;
        }
        Property->SetObjectPropertyValue_InContainer(LivingWorld, Value);
        return true;
    }

    /** Settlements built outside a world never ran BeginPlay, so the raster and governor are written after registering. */
    int32 AddCapital(FAutomationTestBase &Test, UMythicLivingWorldSubsystem *LivingWorld, const FMythicCellCoord &Center,
                     FMythicFactionId Governor, TConstArrayView<FMythicCellCoord> ExtraCells = {}) {
        AMythicSettlement *Settlement = NewObject<AMythicSettlement>(GetTransientPackage());
        LivingWorld->RegisterSettlement(Settlement);
        UMythicSettlementRegistry *Registry = LivingWorld->GetSettlementRegistry();
        if (!Test.TestNotNull(TEXT("registering a settlement creates the registry"), Registry)) {
            return INDEX_NONE;
        }
        TArray<int32> Ids;
        Registry->GetAllSettlementIds(Ids);
        for (const int32 Id : Ids) {
            if (Registry->GetSettlementActor(Id) != Settlement) {
                continue;
            }
            FMythicSettlementData *Data = Registry->GetMutableSettlementData(Id);
            Data->bIsCapital = true;
            Data->CenterCell = Center;
            Data->GoverningFaction = Governor;
            for (int32 Y = Center.Y - 1; Y <= Center.Y + 1; ++Y) {
                for (int32 X = Center.X - 1; X <= Center.X + 1; ++X) {
                    Data->RasterizedCells.Add(FMythicCellCoord(X, Y));
                }
            }
            Data->RasterizedCells.Append(ExtraCells.GetData(), ExtraCells.Num());
            return Id;
        }
        return INDEX_NONE;
    }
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
    using MythicDangerMapTest::AddCapital;

    UMythicLivingWorldSubsystem *LivingWorld = MythicDangerMapTest::MakeLivingWorld();
    UMythicTerritoryGrid *Grid = MythicDangerMapTest::MakeGrid(LivingWorld, 64, 5000.0f);
    UMythicTerritoryGrid *FineGrid = MythicDangerMapTest::MakeGrid(LivingWorld, 128, 1000.0f);
    const auto TierAt = [](const UMythicTerritoryGrid *Target, int32 X, int32 Y) {
        return Target->GetCellDangerTier(FMythicCellCoord(X, Y));
    };

    Grid->CommitWrites();
    TestEqual(TEXT("with no capital the far corner is not frontier"), TierAt(Grid, 63, 63), EMythicDangerTier::Safe);

    AddExpectedError(TEXT("has no SettlementTag"), EAutomationExpectedErrorFlags::Contains, 2);
    const FMythicCellCoord OutlyingDistrict[] = {FMythicCellCoord(4, 8)};
    AddCapital(*this, LivingWorld, FMythicCellCoord(4, 4), FMythicFactionId(), OutlyingDistrict);
    Grid->CommitWrites();
    FineGrid->CommitWrites();

    TestEqual(TEXT("the capital centre is Safe"), TierAt(Grid, 4, 4), EMythicDangerTier::Safe);
    TestEqual(TEXT("the capital's edge is Safe"), TierAt(Grid, 5, 5), EMythicDangerTier::Safe);
    TestEqual(TEXT("a capital district 200 m from the centre is Safe"), TierAt(Grid, 4, 8), EMythicDangerTier::Safe);
    TestEqual(TEXT("open ground 200 m from the centre is Low"), TierAt(Grid, 8, 4), EMythicDangerTier::Low);
    TestEqual(TEXT("100 m out is Safe"), TierAt(Grid, 6, 4), EMythicDangerTier::Safe);
    TestEqual(TEXT("150 m out is Low"), TierAt(Grid, 7, 4), EMythicDangerTier::Low);
    TestEqual(TEXT("400 m out is Moderate"), TierAt(Grid, 12, 4), EMythicDangerTier::Moderate);
    TestEqual(TEXT("750 m out is High"), TierAt(Grid, 19, 4), EMythicDangerTier::High);
    TestEqual(TEXT("1250 m out is Extreme"), TierAt(Grid, 29, 4), EMythicDangerTier::Extreme);
    TestEqual(TEXT("300 m out on both axes is 424 m away, so Moderate"), TierAt(Grid, 10, 10), EMythicDangerTier::Moderate);
    TestEqual(TEXT("the far corner is Extreme"), TierAt(Grid, 63, 63), EMythicDangerTier::Extreme);

    TestEqual(TEXT("on 10 m cells, 140 m out is still Safe"), TierAt(FineGrid, 18, 4), EMythicDangerTier::Safe);
    TestEqual(TEXT("on 10 m cells, 150 m out is Low"), TierAt(FineGrid, 19, 4), EMythicDangerTier::Low);

    Grid->SetCellPlayerOwned(FMythicCellCoord(40, 40), true);
    Grid->CommitWrites();
    TestEqual(TEXT("a player-owned cell is Safe in Extreme country"), TierAt(Grid, 40, 40), EMythicDangerTier::Safe);
    TestEqual(TEXT("the cell beside it is still Extreme"), TierAt(Grid, 41, 40), EMythicDangerTier::Extreme);

    AddCapital(*this, LivingWorld, FMythicCellCoord(58, 58), FMythicFactionId());
    Grid->CommitWrites();
    TestEqual(TEXT("a capital registered later anchors its own surroundings"), TierAt(Grid, 60, 60), EMythicDangerTier::Safe);
    TestEqual(TEXT("the far corner now measures from the nearer capital"), TierAt(Grid, 63, 63), EMythicDangerTier::Low);
    TestEqual(TEXT("the first capital's surroundings are unchanged"), TierAt(Grid, 7, 4), EMythicDangerTier::Low);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicDangerMapHostileGridTest,
    "Mythic.World.DangerMap.HostileGrid",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicDangerMapHostileGridTest::RunTest(const FString &Parameters) {
    using MythicDangerMapTest::AddCapital;
    using MythicDangerMapTest::Faction;

    static constexpr uint8 Home = 0;
    static constexpr uint8 Bandits = 1;
    static constexpr uint8 Traders = 2;

    UMythicLivingWorldSubsystem *LivingWorld = MythicDangerMapTest::MakeLivingWorld();
    UMythicFactionDatabase *Factions = MythicDangerMapTest::MakeFactions(LivingWorld, Faction(Home), Faction(Bandits));
    if (!MythicDangerMapTest::Install(*this, LivingWorld, TEXT("FactionDB"), Factions)
        || !TestTrue(TEXT("the living world serves the test's faction database"), LivingWorld->GetFactionDatabase() == Factions)) {
        return false;
    }

    UMythicTerritoryGrid *Grid = MythicDangerMapTest::MakeGrid(LivingWorld, 64, 5000.0f);
    AddExpectedError(TEXT("has no SettlementTag"), EAutomationExpectedErrorFlags::Contains, 2);
    AddCapital(*this, LivingWorld, FMythicCellCoord(4, 4), Faction(Home));
    AddCapital(*this, LivingWorld, FMythicCellCoord(58, 58), Faction(Bandits));

    const FMythicCellCoord BanditCamp(6, 5);
    const FMythicCellCoord BorderField(6, 4);
    const FMythicCellCoord QuietField(6, 3);
    const FMythicCellCoord DiagonalField(7, 4);
    const FMythicCellCoord TradePost(4, 7);
    const FMythicCellCoord HomeOutpost(56, 58);
    const FMythicCellCoord BanditField(58, 56);
    Grid->SetCellInfluence(BanditCamp, Faction(Bandits), 0.6f);
    Grid->SetCellInfluence(BorderField, Faction(Home), 1.0f);
    Grid->SetCellInfluence(QuietField, Faction(Home), 1.0f);
    Grid->SetCellInfluence(DiagonalField, Faction(Home), 1.0f);
    Grid->SetCellInfluence(TradePost, Faction(Traders), 1.0f);
    Grid->SetCellInfluence(HomeOutpost, Faction(Home), 1.0f);
    Grid->SetCellInfluence(BanditField, Faction(Bandits), 1.0f);
    Grid->CommitWrites();

    TestEqual(TEXT("a bandit camp beside the home capital is Moderate"),
              Grid->GetCellDangerTier(BanditCamp), EMythicDangerTier::Moderate);
    TestEqual(TEXT("a home field bordering the camp reads the bandits' strength"),
              Grid->GetCellDangerTier(BorderField), EMythicDangerTier::Low);
    TestEqual(TEXT("a home field away from the camp stays Safe"),
              Grid->GetCellDangerTier(QuietField), EMythicDangerTier::Safe);
    TestEqual(TEXT("a diagonal neighbour is not a border, so 150 m out stays Low"),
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

    Factions->SetRelationship(Faction(Home), Faction(Bandits), EMythicFactionRelation::Neutral);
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
    UMythicLivingWorldSubsystem *LivingWorld = MythicDangerMapTest::MakeLivingWorld();
    UMythicTerritoryGrid *Grid = MythicDangerMapTest::MakeGrid(LivingWorld, 64, 5000.0f);
    if (!MythicDangerMapTest::Install(*this, LivingWorld, TEXT("TerritoryGrid"), Grid)
        || !TestTrue(TEXT("the living world serves the test's grid"), LivingWorld->GetTerritoryGrid() == Grid)) {
        return false;
    }

    AddExpectedError(TEXT("has no SettlementTag"), EAutomationExpectedErrorFlags::Contains, 2);
    MythicDangerMapTest::AddCapital(*this, LivingWorld, FMythicCellCoord(4, 4), FMythicFactionId());
    const FMythicCellCoord FarCorner(63, 63);
    TestEqual(TEXT("a capital written after its registration is not yet published"),
              Grid->GetCellDangerTier(FarCorner), EMythicDangerTier::Safe);

    LivingWorld->RegisterSettlement(NewObject<AMythicSettlement>(GetTransientPackage()));
    TestEqual(TEXT("registering a settlement with no governor publishes the capital at once"),
              Grid->GetCellDangerTier(FarCorner), EMythicDangerTier::Extreme);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicDangerMapLoadRestoresGovernorTest,
    "Mythic.World.DangerMap.LoadRestoresGovernor",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicDangerMapLoadRestoresGovernorTest::RunTest(const FString &Parameters) {
    using MythicDangerMapTest::Faction;

    static constexpr uint8 Home = 0;
    static constexpr uint8 Bandits = 1;

    UMythicLivingWorldSubsystem *LivingWorld = MythicDangerMapTest::MakeLivingWorld();
    UMythicFactionDatabase *Factions = MythicDangerMapTest::MakeFactions(LivingWorld, Faction(Home), Faction(Bandits));
    UMythicTerritoryGrid *Grid = MythicDangerMapTest::MakeGrid(LivingWorld, 64, 5000.0f);
    if (!MythicDangerMapTest::Install(*this, LivingWorld, TEXT("FactionDB"), Factions)
        || !MythicDangerMapTest::Install(*this, LivingWorld, TEXT("TerritoryGrid"), Grid)) {
        return false;
    }

    AddExpectedError(TEXT("has no SettlementTag"), EAutomationExpectedErrorFlags::Contains, 1);
    const int32 CapitalId = MythicDangerMapTest::AddCapital(*this, LivingWorld, FMythicCellCoord(4, 4), Faction(Home));
    FMythicSettlementData *Capital =
        CapitalId == INDEX_NONE ? nullptr : LivingWorld->GetSettlementRegistry()->GetMutableSettlementData(CapitalId);
    if (!TestNotNull(TEXT("the capital is registered"), Capital)) {
        return false;
    }
    Capital->SettlementTag = TAG_TEST_DANGER_CAPITAL;

    const FMythicCellCoord BanditCamp(6, 5);
    Grid->SetCellInfluence(BanditCamp, Faction(Bandits), 1.0f);
    Grid->CommitWrites();
    TestEqual(TEXT("a bandit camp beside the home capital is Moderate"),
              Grid->GetCellDangerTier(BanditCamp), EMythicDangerTier::Moderate);

    TArray<uint8> Saved;
    FMemoryWriter Writer(Saved);
    LivingWorld->SaveLivingWorld(Writer);
    if (!TestFalse(TEXT("the living world saves"), Writer.IsError())) {
        return false;
    }

    LivingWorld->TransferSettlement(CapitalId, Faction(Bandits));
    Grid->CommitWrites();
    TestEqual(TEXT("once the bandits hold the capital their camp is home ground"),
              Grid->GetCellDangerTier(BanditCamp), EMythicDangerTier::Safe);

    FMemoryReader Reader(Saved);
    LivingWorld->LoadLivingWorld(Reader);
    TestFalse(TEXT("the living world loads"), Reader.IsError());
    TestEqual(TEXT("a load hands the capital back to its saved governor, so the camp is enemy ground again"),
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
