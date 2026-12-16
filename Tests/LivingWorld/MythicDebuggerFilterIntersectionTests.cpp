#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_GAMEPLAY_DEBUGGER
#include "Debug/MythicLivingWorldInspection.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicDebuggerFilterIntersectionTest, "Mythic.LivingWorld.Debugger.EntityFilterIntersections",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicDebuggerFilterIntersectionTest::RunTest(const FString&) {
    using ETier = EMythicSignificanceTier;
    const FName Guard(TEXT("NPC.Role.Guard")), Civilian(TEXT("NPC.Role.Civilian")), Merchant(TEXT("NPC.Role.Merchant"));
    FMythicFactionId Republic, Crown;
    Republic.Index = 0;
    Crown.Index = 4;
    constexpr int32 Goat = 0, Wolf = 9;
    struct FSubject {
        FName Role;
        int32 Species;
        FMythicFactionId Faction;
        ETier Tier;
        bool bBody;
        double Meters;
    };
    const FSubject Subjects[] = {
        {Guard, INDEX_NONE, Republic, ETier::Tier0_Ambient, false, 0.0},
        {Guard, INDEX_NONE, Crown, ETier::Tier1_Reactive, true, 50.0},
        {Civilian, INDEX_NONE, Republic, ETier::Tier0_Ambient, true, 199.0},
        {Merchant, INDEX_NONE, {}, ETier::Tier1_Reactive, false, 2000.0},
        {Guard, Goat, Republic, ETier::Tier0_Ambient, false, 25.0},
        {NAME_None, Goat, Crown, ETier::Tier1_Reactive, true, 201.0},
        {NAME_None, Wolf, Republic, ETier::Tier0_Ambient, true, 5001.0},
        {NAME_None, Wolf, {}, ETier::Tier1_Reactive, false, 15000.0}
    };
    const auto Accepted = [&](const FMythicWorldMarkerFilter& Filter) {
        uint8 Result = 0;
        for (int32 Index = 0; Index < UE_ARRAY_COUNT(Subjects); ++Index) {
            const FSubject& S = Subjects[Index];
            if (Filter.MatchesProfile(S.Role, S.Species, S.Faction)
                && Filter.Matches(S.Species != INDEX_NONE, S.Tier, FMath::Square(S.Meters * 100.), S.bBody)) {
                Result |= 1 << Index;
            }
        }
        return Result;
    };
    // Bit N is Subjects[N]. The masks below are each filter's expected members, in keyboard cycle order.
    struct FCase {
        FMythicWorldMarkerFilter Filter;
        uint8 Members;
    };
    TArray<FCase> Cases;
    FMythicWorldMarkerFilter Filter;
    for (uint8 Kinds : {0xff, 0x0f, 0xf0}) {
        for (uint8 Tiers : {0xff, 0x55, 0xaa}) {
            for (uint8 Bodies : {0xff, 0x66, 0x99}) {
                Cases.Add({Filter, static_cast<uint8>(Kinds & Tiers & Bodies)});
                Filter.CycleBody();
            }
            Filter.CycleTier();
        }
        Filter.CycleKind();
    }
    struct FProfile {
        FName Role;
        int32 Species;
        uint8 Members;
    };
    const FProfile Profiles[] = {{NAME_None, INDEX_NONE, 0xff}, {Guard, INDEX_NONE, 0x03},
        {Merchant, INDEX_NONE, 0x08}, {NAME_None, Goat, 0x30}, {NAME_None, Wolf, 0xc0}};
    const FMythicFactionId Factions[] = {{}, Republic, Crown};
    constexpr uint8 FactionMembers[] = {0xff, 0x55, 0x22};
    constexpr double RadiiMeters[] = {25., 50., 100., 200., 500., 1000., 2000., 5000., 10000., DBL_MAX};
    int32 Configurations = 0;
    for (FCase& Case : Cases) {
        double PreviousRadius = 0.;
        for (double Radius : RadiiMeters) {
            for (bool bBand : {false, true}) {
                uint8 InRange = 0;
                for (int32 Index = 0; Index < UE_ARRAY_COUNT(Subjects); ++Index) {
                    const double Distance = Subjects[Index].Meters;
                    if (Distance <= Radius && (!bBand || PreviousRadius == 0. || Distance > PreviousRadius)) InRange |= 1 << Index;
                }
                for (const FProfile& Profile : Profiles) {
                    Case.Filter.Role = Profile.Role;
                    Case.Filter.Species = Profile.Species;
                    for (int32 I = 0; I < UE_ARRAY_COUNT(Factions); ++I) {
                        Case.Filter.Faction = Factions[I];
                        const uint8 Expected = Case.Members & InRange & Profile.Members & FactionMembers[I];
                        const uint8 Actual = Accepted(Case.Filter);
                        if (Actual != Expected) {
                            AddError(FString::Printf(TEXT("%s: expected rows %02x, got %02x"),
                                *Case.Filter.DescribeEntityFilters({}, {}), Expected, Actual));
                            return false;
                        }
                        ++Configurations;
                    }
                }
                Case.Filter.ToggleDistanceBand();
            }
            PreviousRadius = Radius;
            Case.Filter.CycleRange();
        }
    }
    TestEqual(TEXT("every composed filter was checked"), Configurations,
        Cases.Num() * int32(UE_ARRAY_COUNT(RadiiMeters) * 2 * UE_ARRAY_COUNT(Profiles) * UE_ARRAY_COUNT(Factions)));
    for (int32 Budget : {12, 24, 48, 12}) {
        TestEqual(TEXT("density changes only the presentation cap"), Filter.GetBudget(), Budget);
        TestEqual(TEXT("kind tier and body cycles wrapped to all"), Accepted(Filter), static_cast<uint8>(0x11));
        Filter.CycleDensity();
    }
    Filter.CycleRange();
    Filter.CycleKind();
    Filter.CycleTier();
    Filter.CycleBody();
    Filter.ToggleDistanceBand();
    Filter.Role = Merchant;
    Filter.Faction = Crown;
    Filter.ClearPredicates();
    TestEqual(TEXT("clearing restores every subject within the selected 50-meter range"), Accepted(Filter), static_cast<uint8>(0x13));
    TestEqual(TEXT("clearing retains the marker budget"), Filter.GetBudget(), 24);
    return true;
}
#endif
