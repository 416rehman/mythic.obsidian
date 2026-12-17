#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_GAMEPLAY_DEBUGGER
#include "Debug/MythicLivingWorldInspection.h"
#include "Mass/MythicNpcAgent.h"
#include "Settings/MythicPopulationSettings.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicDebuggerFilterIntersectionTest, "Mythic.LivingWorld.Debugger.EntityFilterIntersections",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicDebuggerFilterIntersectionTest::RunTest(const FString&) {
    using ETier = EMythicSignificanceTier;
    const auto Guard = FGameplayTag::RequestGameplayTag(TEXT("NPC.Role.Guard"));
    const auto Civilian = FGameplayTag::RequestGameplayTag(TEXT("NPC.Role.Civilian"));
    const auto Merchant = FGameplayTag::RequestGameplayTag(TEXT("NPC.Role.Merchant"));
    const auto Human = FGameplayTag::RequestGameplayTag(TEXT("Npc.Kind.Human"));
    const auto Goat = FGameplayTag::RequestGameplayTag(TEXT("Npc.Kind.Goat.Mountain"));
    const auto Wolf = FGameplayTag::RequestGameplayTag(TEXT("Npc.Kind.Wolf"));
    const auto Nocturnal = FGameplayTag::RequestGameplayTag(TEXT("Npc.Trait.Nocturnal"));
    FMythicFactionId Republic, Crown;
    Republic.Index = 0;
    Crown.Index = 4;
    struct FSubject {
        FMythicDebugProfile Profile;
        ETier Tier;
        bool bBody;
        double Meters;
    };
    const FSubject Subjects[] = {
        {{Human, Guard, Republic, TAG_NPC_INTENT_REST}, ETier::Tier0_Ambient, false, 0.0},
        {{Human, Guard, Crown, TAG_NPC_INTENT_DEFEND}, ETier::Tier1_Reactive, true, 50.0},
        {{Human, Civilian, Republic, TAG_NPC_INTENT_TRAVEL}, ETier::Tier0_Ambient, true, 199.0},
        {{Human, Merchant, {}, TAG_NPC_INTENT_REST}, ETier::Tier1_Reactive, false, 2000.0},
        {{Goat, Guard, Republic, TAG_NPC_INTENT_REST}, ETier::Tier0_Ambient, false, 25.0},
        {{Goat, {}, Crown, TAG_NPC_INTENT_FLEE}, ETier::Tier1_Reactive, true, 201.0},
        {{Wolf, {}, Republic, TAG_NPC_INTENT_HUNT}, ETier::Tier0_Ambient, true, 5001.0},
        {{Wolf, {}, {}, TAG_NPC_INTENT_IDLE}, ETier::Tier1_Reactive, false, 15000.0}
    };
    const auto Accepted = [&](const FMythicWorldMarkerFilter& Filter) {
        uint8 Result = 0;
        for (int32 Index = 0; Index < UE_ARRAY_COUNT(Subjects); ++Index) {
            const FSubject& S = Subjects[Index];
            if (Filter.Matches(S.Profile, S.Tier, S.bBody) && Filter.MatchesDistance(FMath::Square(S.Meters * 100.))) {
                Result |= 1 << Index;
            }
        }
        return Result;
    };
    // Bit N names Subjects[N] so the expected result stays independent of the filter.
    struct FCase {
        FMythicWorldMarkerFilter Filter;
        uint8 Members;
    };
    TArray<FCase> Cases;
    FMythicWorldMarkerFilter Filter;
    const auto& Kinds = MythicNpcSpawner::GetKinds();
    for (const auto Kind : Kinds.KindRelations.GetTags()) {
        Filter.CycleKind();
        TestEqual(TEXT("The debugger cycles through every shipped kind"), Filter.Kind, Kind);
        const FMythicDebugProfile Profile{Kind, {}, {}, TAG_NPC_INTENT_IDLE};
        TestTrue(Kind.ToString() + TEXT(" selects its own record"), Filter.Matches(Profile, ETier::Tier0_Ambient, false));
        TestTrue(Kind.ToString() + TEXT(" selects its own Mass agent"), Filter.Matches(Profile, ETier::Tier1_Reactive, true));
    }
    Filter.CycleKind();
    TestFalse(TEXT("The kind filter wraps to all"), Filter.Kind.IsValid());
    struct FSelection {
        FGameplayTag Tag;
        uint8 Members;
    };
    const FSelection KindFilters[] = {{{}, 0xff}, {Human, 0x0f}, {Goat, 0x30}, {Wolf, 0xc0}};
    for (const auto& Selection : KindFilters) {
        Filter.Kind = Selection.Tag;
        for (uint8 Tiers : {0xff, 0x55, 0xaa}) {
            for (uint8 Bodies : {0xff, 0x66, 0x99}) {
                Cases.Add({Filter, static_cast<uint8>(Selection.Members & Tiers & Bodies)});
                Filter.CycleBody();
            }
            Filter.CycleTier();
        }
    }
    Filter.Kind = {};
    const FSelection Roles[] = {{{}, 0xff}, {Guard, 0x13}, {Merchant, 0x08}, {Civilian, 0x04}};
    const FSelection Intents[] = {{{}, 0xff}, {TAG_NPC_INTENT_REST, 0x19}, {TAG_NPC_INTENT_HUNT, 0x40}};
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
                for (const auto& Role : Roles) {
                    Case.Filter.Role = Role.Tag;
                    for (const auto& Intent : Intents) {
                        Case.Filter.Intent = Intent.Tag;
                        for (int32 I = 0; I < UE_ARRAY_COUNT(Factions); ++I) {
                            Case.Filter.Faction = Factions[I];
                            const uint8 Expected = Case.Members & InRange & Role.Members & Intent.Members & FactionMembers[I];
                            const uint8 Actual = Accepted(Case.Filter);
                            if (Actual != Expected) {
                                AddError(FString::Printf(TEXT("%s: expected rows %02x, got %02x"),
                                    *Case.Filter.DescribeEntityFilters({}), Expected, Actual));
                                return false;
                            }
                            ++Configurations;
                        }
                    }
                }
                Case.Filter.ToggleDistanceBand();
            }
            PreviousRadius = Radius;
            Case.Filter.CycleRange();
        }
    }
    TestEqual(TEXT("every composed filter was checked"), Configurations,
        Cases.Num() * int32(UE_ARRAY_COUNT(RadiiMeters) * 2 * UE_ARRAY_COUNT(Roles) * UE_ARRAY_COUNT(Intents) * UE_ARRAY_COUNT(Factions)));
    const auto& Inspection = UMythicPopulationSettings::Get().Inspection;
    if (!TestTrue(TEXT("NPC debugger settings are usable"), Inspection.IsValid())) return false;
    auto PageSettings = Inspection;
    PageSettings.MarkerCounts = {FMythicNpcInspectionSettings::MarkersPerPacket};
    TestTrue(TEXT("The largest replicated page is selectable"), PageSettings.IsValid());
    ++PageSettings.MarkerCounts[0];
    TestFalse(TEXT("Page sizes must fit the replicated count"), PageSettings.IsValid());
    for (int32 Budget : Inspection.MarkerCounts) {
        TestEqual(TEXT("density changes only the presentation cap"), Filter.GetBudget(), Budget);
        TestEqual(TEXT("kind tier and body cycles wrapped to all"), Accepted(Filter), static_cast<uint8>(0x11));
        Filter.CycleDensity();
    }
    TestEqual(TEXT("The marker cycle wraps to the first page size"), Filter.GetBudget(), Inspection.MarkerCounts[0]);
    Filter.CycleDensity();
    const int32 SelectedCount = Filter.GetBudget();
    Filter.CycleRange();
    Filter.CycleKind();
    Filter.CycleTier();
    Filter.CycleBody();
    Filter.ToggleDistanceBand();
    Filter.Role = Merchant;
    Filter.Faction = Crown;
    Filter.Trait = Nocturnal;
    Filter.Intent = TAG_NPC_INTENT_TRAVEL;
    Filter.Query = FGameplayTagQuery::MakeQuery_MatchTag(Wolf);
    Filter.ClearPredicates();
    TestEqual(TEXT("clearing restores every subject within the selected 50-meter range"), Accepted(Filter), static_cast<uint8>(0x13));
    TestEqual(TEXT("clearing retains the marker budget"), Filter.GetBudget(), SelectedCount);

    const auto* Definition = Kinds.Find(Wolf);
    if (!TestNotNull(TEXT("The shipped wolf is available"), Definition)) return false;
    Filter.Trait = Nocturnal;
    TestTrue(TEXT("Trait filter reads the kind definition"), Filter.Matches(Subjects[6].Profile, Subjects[6].Tier, true));
    TestFalse(TEXT("An unrelated kind is excluded"), Filter.Matches(Subjects[1].Profile, Subjects[1].Tier, true));
    FGameplayTagContainer Required;
    Required.AddTag(Wolf);
    Required.AddTag(Nocturnal);
    Required.AddTag(TAG_NPC_INTENT_HUNT);
    Required.AddTag(TAG_NPC_TIER_AMBIENT);
    Required.AddTag(TAG_NPC_BODY_AGENT);
    Filter.ClearPredicates();
    Filter.Query = FGameplayTagQuery::MakeQuery_MatchAllTags(Required);
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(Subjects); ++Index) {
        const auto& S = Subjects[Index];
        TestEqual(TEXT("Authored queries combine the live state with kind traits"), Filter.Matches(S.Profile, S.Tier, S.bBody), Index == 6);
    }
    TestFalse(TEXT("A record cannot match an agent query"), Filter.Matches(Subjects[6].Profile, Subjects[6].Tier, false));
    TestFalse(TEXT("Tier matters to an authored query"), Filter.Matches(Subjects[6].Profile, Subjects[1].Tier, true));

    FMythicIdentityFragment Identity;
    FMythicScheduleFragment Schedule;
    FMythicNpcFightFragment Fight;
    Schedule.Phase = EMythicSchedulePhase::Work;
    const auto Intent = [&] { return FMythicDebugProfile::Read(Identity, &Fight, &Schedule, nullptr).Intent; };
    TestTrue(TEXT("The schedule supplies the ordinary intention"), Intent() == TAG_NPC_INTENT_WORK);
    Fight.Reaction = EMythicEncounterMode::Flee;
    TestTrue(TEXT("Flight takes precedence over the schedule"), Intent() == TAG_NPC_INTENT_FLEE);
    return true;
}
#endif
