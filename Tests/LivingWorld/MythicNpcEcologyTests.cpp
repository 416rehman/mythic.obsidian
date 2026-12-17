#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/Reverse.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Mass/Processors/MythicNpcEcologyProcessor.h"
#include "Mass/Processors/MythicHabitatProcessor.h"
#include "Settings/MythicIdentitySettings.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "Settings/MythicPopulationSettings.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindTypes.h"
#include "World/LivingWorld/Encounters/EncounterTemplate.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"

namespace {
enum class EKindDensity { Isolated, Habitat, Crowded };

bool ProfileKindPressure(FAutomationTestBase &Test, const MythicNpcSpawner::FSpawnCatalog &Catalog,
                         EKindDensity Density, int32 Sites, int32 Passes) {
    const auto &Matrix = Catalog.KindRelations;
    struct FMember {
        FMythicCellCoord Cell;
        FMythicKindId Kind;
    };
    TArray<FMember> Members;
    // Repeat the same shipped roster at independent sites. Each kind brings its authored pack or anchor count.
    for (int32 Site = 0; Site < Sites; ++Site) {
        for (const auto Key : Matrix.GetTags()) {
            const auto Source = Matrix.Find(Key);
            const auto* Definition = Catalog.Find(Source);
            if (!Definition || Definition == Catalog.RoleKind) continue;
            const auto* Row = &Definition->Profile;
            const bool bDomestic = Row->Habitat == EMythicNpcHabitat::Domestic;
            const int32 Habitat = static_cast<int32>(bDomestic ? EMythicBiome::COUNT : Row->Biome);
            const int32 Cell = Density == EKindDensity::Isolated ? Source.GetIndex() : Density == EKindDensity::Habitat ? Habitat : 0;
            const int32 Count = bDomestic ? Row->DomesticAnimalsPerAnchor : Row->bIsPackAnimal ? Row->MaxPackSize : 1;
            for (int32 Member = 0; Member < Count; ++Member) {
                Members.Add({FMythicCellCoord(Site, Cell), Source});
            }
        }
    }
    if (!Test.TestFalse(TEXT("Kind pressure has an authored population"), Members.IsEmpty())) return false;

    struct FPressure {
        float Threat;
        float Competition;
        bool operator==(const FPressure &) const = default;
    };
    TArray<FPressure> Reference, Measured;
    Reference.SetNumUninitialized(Members.Num());
    Measured.SetNumUninitialized(Members.Num());
    // Both paths read the same compiled relations. The old scan retained eight kinds inline per cell.
    const auto Scan = [&]() {
        TMap<FMythicCellCoord, TArray<FMythicKindId, TInlineAllocator<8>>> Local;
        for (const auto &Member : Members) Local.FindOrAdd(Member.Cell).AddUnique(Member.Kind);
        for (int32 Index = 0; Index < Members.Num(); ++Index) {
            const auto &Member = Members[Index];
            FPressure Scores{};
            for (const auto Other : Local.FindChecked(Member.Cell)) {
                if (Other == Member.Kind) continue;
                const auto Stance = Matrix.Get(Member.Kind, Other);
                Scores.Threat = FMath::Max(Scores.Threat, Stance.Threat);
                Scores.Competition = FMath::Max(Scores.Competition, Stance.Competition);
            }
            Reference[Index] = Scores;
        }
    };
    FMythicNpcCellPressure Pressure;
    const auto Batch = [&]() {
        Pressure.Reset();
        for (const auto &Member : Members) Pressure.Add(Member.Cell, Member.Kind, Matrix);
        for (int32 Index = 0; Index < Members.Num(); ++Index) {
            const auto &Member = Members[Index];
            const auto *Entry = Pressure.Find(Member.Cell, Member.Kind);
            if (!Entry) return false;
            Measured[Index] = {Entry->Threat, Entry->Competition};
        }
        return true;
    };
    Scan();
    if (!Test.TestTrue(TEXT("Each member sees the same pressure after grouping"), Batch() && Reference == Measured)) return false;
    if (!Passes) return true;
    TArray<uint64> Scans, Batches;
    Scans.Reserve(Passes);
    Batches.Reserve(Passes);
    const auto TimeScan = [&]() {
        const uint64 Start = FPlatformTime::Cycles64();
        Scan();
        Scans.Add(FPlatformTime::Cycles64() - Start);
    };
    const auto TimeBatch = [&]() {
        const uint64 Start = FPlatformTime::Cycles64();
        const bool bComplete = Batch();
        Batches.Add(FPlatformTime::Cycles64() - Start);
        return bComplete;
    };
    for (int32 Pass = 0; Pass < Passes; ++Pass) {
        if (Pass & 1) TimeScan();
        if (!TimeBatch()) return false;
        if (!(Pass & 1)) TimeScan();
        if (Reference != Measured) return false;
    }
    Scans.Sort();
    Batches.Sort();
    const auto Micros = [](uint64 Cycles) { return FPlatformTime::ToMilliseconds64(Cycles) * 1000.; };
    const int32 Median = (Passes - 1) / 2;
    const int32 P95 = FMath::CeilToInt(.95 * Passes) - 1;
    const TCHAR *Scenario = Density == EKindDensity::Isolated ? TEXT("isolated")
        : Density == EKindDensity::Habitat ? TEXT("habitat") : TEXT("crowded");
    Test.AddInfo(FString::Printf(TEXT("Kind pressure scenario=%s sites=%d members=%d occupied_kinds=%d paired_passes=%d ")
        TEXT("scan_us_p50=%.3f scan_us_p95=%.3f batch_us_p50=%.3f batch_us_p95=%.3f"),
        Scenario, Sites, Members.Num(), Pressure.Num(), Passes, Micros(Scans[Median]), Micros(Scans[P95]),
        Micros(Batches[Median]), Micros(Batches[P95])));
    return true;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicKindRelationsTest, "Mythic.LivingWorld.Relations.KindPairs",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicKindRelationsTest::RunTest(const FString &) {
    using namespace MythicNpcSpawner;
    const auto Catalog = LoadKinds(EAudit::References);
    AddInfo(Catalog.Report());
    for (const auto &Error : Catalog.Errors) AddError(Error);
    if (!Catalog.Errors.IsEmpty()) return false;
    const auto &Matrix = Catalog.KindRelations;
    int32 Sites = 1;
    int32 Passes = 0;
    const bool bSites = FParse::Value(FCommandLine::Get(), TEXT("MythicKindPressureSites="), Sites);
    const bool bPasses = FParse::Value(FCommandLine::Get(), TEXT("MythicKindPressurePasses="), Passes);
    if (!TestTrue(TEXT("To profile, supply both a positive site count and a positive pass count"),
        (!bSites && !bPasses) || (bSites && bPasses && Sites > 0 && Passes > 0))) return false;
    for (auto Density : {EKindDensity::Isolated, EKindDensity::Habitat, EKindDensity::Crowded}) {
        if (!ProfileKindPressure(*this, Catalog, Density, Sites, Passes)) return false;
    }
    const auto &Rules = UMythicRelationsAndLawSettings::Get().KindRules;
    const auto Role = UMythicIdentitySettings::Get().RoleKind;
    const auto Human = Matrix.Find(Role);
    if (!TestTrue(TEXT("The player and role kind is registered"), Human.IsValid())) return false;
    TestEqual(TEXT("All directed pairs have a single winner"), Matrix.ResolvedPairs(), FMath::Square(Matrix.NumKinds()));
    TestEqual(TEXT("Every authored row participates"), Matrix.UsedRules(), Rules.Num());
    for (const auto Tag : Matrix.GetTags()) {
        const auto* Definition = Catalog.Find(Matrix.Find(Tag));
        if (!TestTrue(*Tag.ToString(), Definition && Definition->Profile.KindTag == Tag)) return false;
    }

    const auto Key = [&Matrix](const TCHAR *Name) {
        return Matrix.Find(FGameplayTag::RequestGameplayTag(FName(Name), false));
    };
    const auto Wolf = Key(TEXT("Npc.Kind.Wolf"));
    const auto Bear = Key(TEXT("Npc.Kind.Bear"));
    const auto Goat = Key(TEXT("Npc.Kind.Goat.Plains"));
    const auto Sheep = Key(TEXT("Npc.Kind.Sheep"));
    const auto Cow = Key(TEXT("Npc.Kind.Cow"));
    const auto Cat = Key(TEXT("Npc.Kind.Cat"));
    const auto Chicken = Key(TEXT("Npc.Kind.Chicken"));
    const auto Plains = Key(TEXT("Npc.Kind.Boar.Plains"));
    const auto Wetland = Key(TEXT("Npc.Kind.Boar.Wetland"));
    TestTrue(TEXT("Wolves hunt sheep and wild goats flee wolves"), Matrix.Get(Wolf, Sheep).Predation > 0.f
        && Matrix.Get(Wolf, Goat).Predation > .8f && Matrix.Get(Goat, Wolf).Threat > .8f && !Matrix.Hunts(Goat));
    TestTrue(TEXT("Wolves and bears compete with unequal risk"), Matrix.Get(Wolf, Bear).Competition > 0.f
        && Matrix.Get(Bear, Wolf).Competition > 0.f && Matrix.Get(Wolf, Bear).Threat > Matrix.Get(Bear, Wolf).Threat);
    TestTrue(TEXT("Predation includes livestock"), Matrix.Get(Wolf, Cow).Predation > 0.f && !Matrix.Hunts(Cow)
        && Matrix.Get(Cat, Chicken).Predation > 0.f && Matrix.Get(Chicken, Cat).Threat > .8f);
    TestTrue(TEXT("Exact player relations win over the general rule without reversing the pair"),
        Matrix.Get(Goat, Human).Threat > 0.f && Cow.IsValid() && Matrix.Get(Cow, Human).Threat == 0.f
        && Matrix.Get(Wolf, Human).Competition > 0.f && Matrix.Get(Human, Wolf).Competition == 0.f);
    TestTrue(TEXT("Parent selectors cover both native boar habitats"), Matrix.Get(Wolf, Plains).Predation > 0.f
        && Matrix.Get(Wolf, Plains).Predation == Matrix.Get(Wolf, Wetland).Predation);
    TestTrue(TEXT("Pack bonds are distinct from rivalry with other packs"), Matrix.Get(Wolf, Wolf).Affinity > 0.f
        && Matrix.Get(Wolf, Wolf).Competition > 0.f && Matrix.Get(Wolf, Bear).Affinity == 0.f);

    FMythicNpcCellPressure Pressure;
    const FMythicCellCoord Cell;
    Pressure.Add(Cell, Wolf, Matrix);
    Pressure.Add(Cell, Goat, Matrix);
    Pressure.Add(Cell, Goat, Matrix);
    Pressure.Add(Cell, Bear, Matrix);
    TestEqual(TEXT("One entry per occupied kind"), Pressure.Num(), 3);
    const auto *Herd = Pressure.Find(Cell, Goat);
    const auto *Pack = Pressure.Find(Cell, Wolf);
    if (!TestTrue(TEXT("Rival kinds are indexed"), Herd && Pack)) return false;
    TestEqual(TEXT("Herd sees the greatest threat"), Herd->Threat, FMath::Max(Matrix.Get(Goat, Wolf).Threat, Matrix.Get(Goat, Bear).Threat));
    TestEqual(TEXT("Pack sees competition from the bear"), Pack->Competition, Matrix.Get(Wolf, Bear).Competition);
    Pressure.Reset();
    Pressure.Add(Cell, Wolf, Matrix);
    const auto *Alone = Pressure.Find(Cell, Wolf);
    TestTrue(TEXT("A vacated cell cannot leak pressure into the next pass"),
        !Pressure.Find(Cell, Goat) && Alone && Alone->Competition == 0.f);

    FMythicKindRelations Check;
    TArray<FString> Errors;
    auto Changed = Rules;
    Algo::Reverse(Changed);
    Check.Compile(Matrix.GetTags(), Changed, Errors);
    if (!TestTrue(TEXT("Order does not resolve ties"), Errors.IsEmpty())) return false;
    for (const auto A : Matrix.GetTags()) {
        for (const auto B : Matrix.GetTags()) {
            const auto Left = Matrix.Get(Matrix.Find(A), Matrix.Find(B));
            const auto Right = Check.Get(Check.Find(A), Check.Find(B));
            if (!TestTrue(TEXT("Every weight survives reversal"), Left.Threat == Right.Threat && Left.Affinity == Right.Affinity
                && Left.Predation == Right.Predation && Left.Competition == Right.Competition)) return false;
        }
    }
    Changed.Add(Rules[0]);
    Check.Compile(Matrix.GetTags(), Changed, Errors);
    TestFalse(TEXT("An ambiguous pair blocks activation"), Errors.IsEmpty());
    Changed = Rules;
    Changed.RemoveAll([](const FMythicKindRule &Row) { return Row.Observer == TAG_NPC_KIND && Row.Target == TAG_NPC_KIND; });
    Errors.Reset();
    Check.Compile(Matrix.GetTags(), Changed, Errors);
    TestTrue(TEXT("A hole in the food chain blocks activation"), !Errors.IsEmpty() && Check.ResolvedPairs() < Check.NumPairs());
    Changed = Rules;
    Changed[0].Target = TAG_NPC_ROLE;
    Errors.Reset();
    Check.Compile(Matrix.GetTags(), Changed, Errors);
    TestFalse(TEXT("A role is never a kind selector"), Errors.IsEmpty());
    TestTrue(TEXT("Invalid input cannot expose partial indexes"), !Check.Find(Role).IsValid()
        && Check.NumKinds() == 0 && Check.Get(Human, Human).Affinity == 0.f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicHabitatDrawTest, "Mythic.LivingWorld.Population.HomeSpacing",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicHabitatDrawTest::RunTest(const FString &) {
    const auto Catalog = MythicNpcSpawner::LoadKinds(MythicNpcSpawner::EAudit::References);
    for (const auto &Error : Catalog.Errors) AddError(Error);
    if (!Catalog.Errors.IsEmpty()) return false;

    int32 Tested = 0;
    for (const auto &[Biome, Kinds] : Catalog.Wild) {
        double Total = 0.;
        for (const auto *Kind : Kinds) Total += Kind->SpawnWeight;
        double Start = 0.;
        for (const auto *Kind : Kinds) {
            const double Midpoint = (Start + .5 * Kind->SpawnWeight) / Total;
            TestTrue(Kind->KindTag.ToString() + TEXT(" is reachable through its own encounter weight"),
                MythicEncounters::DrawWildKind(Kinds, Midpoint) == Kind);
            Start += Kind->SpawnWeight;
            ++Tested;
            const FString Label = Kind->KindTag.ToString();
            int32 Members = 0;
            int32 DrawnToFood = 0;
            for (uint32 Seed : {17u, 1337u, 7907u}) {
                TArray<FMythicCellCoord> Homes;
                for (int32 Y = 0; Y < 96; ++Y) {
                    for (int32 X = 0; X < 96; ++X) {
                        const FMythicCellCoord Cell(X, Y);
                        const auto Home = FMythicHomeDraw::ForCell(*Kind, Cell, Seed, 0.f);
                        if (!Home.Size) continue;
                        const auto Fed = FMythicHomeDraw::ForCell(*Kind, Cell, Seed, 12.f);
                        if (Home.Size != Fed.Size || Home.Seed != Fed.Seed || (Home.bAvailable && !Fed.bAvailable)) {
                            AddError(Label + TEXT(" changed an existing group when carrion appeared"));
                            return false;
                        }
                        if (Home.bAvailable != Fed.bAvailable) ++DrawnToFood;
                        if (!Fed.bAvailable) continue;
                        const auto Repeat = FMythicHomeDraw::ForCell(*Kind, Cell, Seed, 12.f);
                        if (Repeat.Seed != Home.Seed || Repeat.Size != Home.Size || !Repeat.bAvailable
                            || (Kind->bIsPackAnimal ? Home.Size < Kind->MinPackSize || Home.Size > Kind->MaxPackSize : Home.Size != 1)) {
                            AddError(Label + TEXT(" lost its authored size or stable roll"));
                            return false;
                        }
                        for (int32 I = Homes.Num() - 1; I >= 0 && Y - Homes[I].Y < Kind->HomeSpacingCells; --I) {
                            if (FMath::Abs(X - Homes[I].X) < Kind->HomeSpacingCells) {
                                AddError(Label + TEXT(" has two homes inside the minimum spacing"));
                                return false;
                            }
                        }
                        Homes.Add(Cell);
                        if (Home.bAvailable) Members += Home.Size;
                    }
                }
            }
            TestTrue(Label + TEXT(" has members on suitable ground"), Members > 0);
            TestEqual(Label + TEXT(" responds to carrion according to its profile"), DrawnToFood > 0, Kind->bIsScavenger);
        }
    }
    return TestTrue(TEXT("Tested the shipped habitats"), Tested > 0);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicEncounterAssessmentTest, "Mythic.LivingWorld.Encounter.Assessment",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicEncounterAssessmentTest::RunTest(const FString &) {
    const FMythicEncounterTuning &Tuning = MythicEncounter::GetTuning();
    const FMythicEncounterAssessment Even = MythicEncounter::Assess(.6f, 0.0f, 1.0f, 1.0f, Tuning);
    const FMythicEncounterAssessment Supported = MythicEncounter::Assess(.6f, 0.0f, 2.0f, 1.0f, Tuning);
    const FMythicEncounterAssessment Outnumbered = MythicEncounter::Assess(.6f, 0.0f, 1.0f, 2.0f, Tuning);
    TestTrue(TEXT("Relative strength reverses the advantage and risk for the same perceived threat"),
        Supported.Advantage > Even.Advantage && Even.Advantage > Outnumbered.Advantage
        && Supported.Risk < Even.Risk && Even.Risk < Outnumbered.Risk);
    TestTrue(TEXT("Pressure raises risk without changing the opposing side's strength"),
        MythicEncounter::Assess(.6f, .5f, 1.0f, 1.0f, Tuning).Risk > Even.Risk);
    TestEqual(TEXT("Equal calm actors have no risk"), MythicEncounter::Assess(0.0f, 0.0f, 1.0f, 1.0f, Tuning).Risk, 0.0f);
    TestEqual(TEXT("A fight with no known strength has no side advantage"),
        MythicEncounter::Assess(.6f, 0.0f, 0.0f, 0.0f, Tuning).Advantage, 0.0f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicKindEncounterChoicesTest, "Mythic.LivingWorld.Encounter.KindChoices",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicKindEncounterChoicesTest::RunTest(const FString &) {
    using Mode = EMythicEncounterMode;
    const FMythicEncounterTuning &Tuning = MythicEncounter::GetTuning();
    FMythicEncounterUtilityInput Rival;
    Rival.bSeen = true;
    Rival.bCanEngage = true;
    Rival.Threat = .60f;
    Rival.Competition = .68f;
    Rival.Aggression = .86f;
    Rival.Proximity = .20f;
    Rival.Risk = MythicEncounter::Assess(Rival.Threat, 0.0f, 1.0f, 1.0f, Tuning).Risk;
    TestTrue(TEXT("Distant rivals with no stake can keep going"),
        ChooseMythicEncounterUtility(Rival, Tuning).Mode == Mode::Idle);

    Rival.Proximity = .90f;
    Rival.bHomeIntrusion = true;
    const auto Supported = MythicEncounter::Assess(Rival.Threat, 0.0f, 2.0f, 0.5f, Tuning);
    Rival.Risk = Supported.Risk;
    Rival.Advantage = Supported.Advantage;
    TestTrue(TEXT("A capable animal can contest a threatened den with enough support"),
        ChooseMythicEncounterUtility(Rival, Tuning).Mode == Mode::Contest);

    const auto Outmatched = MythicEncounter::Assess(Rival.Threat, 0.0f, 0.5f, 2.0f, Tuning);
    Rival.Risk = Outmatched.Risk;
    Rival.Advantage = Outmatched.Advantage;
    Rival.Readiness = .40f;
    TestTrue(TEXT("The same animal can abandon the same den when outmatched"),
        ChooseMythicEncounterUtility(Rival, Tuning).Mode == Mode::Flee);

    FMythicEncounterUtilityInput Prey;
    Prey.bCanEngage = true;
    Prey.bSeen = true;
    Prey.Predation = .85f;
    Prey.Proximity = .58f;
    Prey.Hunger = .83f;
    TestTrue(TEXT("Hunger can drive pursuit of suitable prey"), ChooseMythicEncounterUtility(Prey, Tuning).Mode == Mode::Hunt);
    Prey.Hunger = .10f;
    TestTrue(TEXT("A fed NPC can leave the same prey alone"), ChooseMythicEncounterUtility(Prey, Tuning).Mode == Mode::Idle);
    Prey.Hunger = .83f;
    Prey.bSeen = false;
    Prey.bReported = true;
    TestTrue(TEXT("A report alone cannot start a strike or hunt"), ChooseMythicEncounterUtility(Prey, Tuning).Mode != Mode::Hunt);
    return true;
}

#endif
