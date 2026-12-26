#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Settings/MythicKnowledgeSettings.h"
#include "Tasks/Task.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "World/LivingWorld/Social/SocialGraph.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSocialGraphCaptureTest, "Mythic.LivingWorld.SocialGraph.CaptureAndRetire",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSocialGraphCaptureTest::RunTest(const FString&) {
    using ERelation = EMythicSocialRelation;
    const auto& Settings = UMythicKnowledgeSettings::Get();
    const int32 Width = Settings.SocialMaxEdgesPerEntity;
    const float Weak = Settings.SocialPruneStrengthThreshold;
    const float Strong = Settings.SacrificeThreshold;
    if (!TestTrue(TEXT("The shipped rules tell weak ties from strong ones"), Width > 0 && Weak > 0.f && Strong > Weak)) return false;
    auto& Graph = *NewObject<UMythicSocialGraph>();
    Graph.Initialize(Width, Weak, Settings.SocialEdgeDecayRate);

    TArray<FMythicEntityId> Group;
    while (Group.Num() < Width + 3) Group.Add(MythicTestIdentity::MakePerson(Group.Num() + 1));
    const auto Leader = Group[0];
    for (int32 Index = 1; Index <= Width; ++Index) {
        Graph.AddOrStrengthenEdge(Leader, Group[Index], ERelation::Friend, Index == 1 ? Weak : Strong, 0.);
        Graph.AddOrStrengthenEdge(Group[Index], Leader, ERelation::Debt, Strong, 0.);
    }
    Graph.AddOrStrengthenEdge(Group[Width + 1], Leader, ERelation::Debt, Strong, 0.);
    Graph.AddOrStrengthenEdge(Group.Last(), Group[Width + 1], ERelation::Family, Strong, 0.);

    const double Now = Settings.SocialPruneIntervalSeconds;
    const auto* Friendship = Graph.FindEdge(Leader, Group[1]);
    if (!TestNotNull(TEXT("The weakest friendship exists"), Friendship)) return false;
    const float Decayed = Graph.StrengthAt(*Friendship, Now);
    Graph.AddOrStrengthenEdge(Leader, Group[1], ERelation::Friend, Weak, Now);
    TestEqual(TEXT("A tie fades before it grows again"), Graph.StrengthAt(*Graph.FindEdge(Leader, Group[1]), Now), FMath::Min(1.f, Decayed + Weak));

    Graph.AddOrStrengthenEdge(Leader, Group.Last(), ERelation::Family, Strong, Now);
    TestNull(TEXT("The weakest tie makes room for a new one"), Graph.FindEdge(Leader, Group[1]));
    const auto Captured = Graph.CaptureStrengths(Leader, Now);
    UE::Tasks::FTaskEvent Released(UE_SOURCE_LOCATION);
    auto Read = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Captured] {
        return Captured.Has(ERelation::Family) && !Captured.Has(ERelation::Debt) ? Captured.Get(ERelation::Family) : 0.f;
    }, UE::Tasks::Prerequisites(Released));

    Graph.RemoveAllEdges(Leader);
    Released.Trigger();
    TestEqual(TEXT("A worker keeps what it captured"), Read.GetResult(), Strong);
    TestTrue(TEXT("Only the tie between two others is left"), Graph.GetTotalEdgeCount() == 1 && Graph.FindEdge(Group.Last(), Group[Width + 1]));

    for (int32 Index = 1; Index <= Width; ++Index) Graph.AddOrStrengthenEdge(Group[Index], Group.Last(), ERelation::Associate, Weak * Weak, Now);
    const int32 Sources = Graph.GetEntityCount();
    int32 Pruned = 0;
    for (int32 Index = 0; Index < Sources; ++Index) {
        const int32 Removed = Graph.PruneStaleEdges(Now, 1);
        TestTrue(TEXT("A sweep looks at one person at a time"), Removed <= 1);
        Pruned += Removed;
    }
    TestEqual(TEXT("Every faded tie is found although rows move"), Pruned, Width);
    Graph.RemoveAllEdges(Group[Width + 1]);
    TestTrue(TEXT("The last tie goes with the person it points at"), !Graph.GetTotalEdgeCount() && !Graph.GetEntityCount());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSocialGraphPartingTest, "Mythic.LivingWorld.SocialGraph.Parting",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSocialGraphPartingTest::RunTest(const FString&) {
    using ERelation = EMythicSocialRelation;
    const auto A = MythicTestIdentity::MakePerson(1), B = MythicTestIdentity::MakePerson(2), C = MythicTestIdentity::MakePerson(3);
    auto& Graph = *NewObject<UMythicSocialGraph>();
    Graph.Initialize(1, 0.05f, 0.01f);
    Graph.AddOrStrengthenEdge(A, B, ERelation::Family, 1.f, 0., true);
    Graph.AddOrStrengthenEdge(B, A, ERelation::Family, 1.f, 0., true);
    Graph.AddOrStrengthenEdge(A, C, ERelation::Friend, 1.f, 0.);
    TestTrue(TEXT("Nobody replaces a relative"), Graph.FindEdge(A, B) && !Graph.FindEdge(A, C));
    TestEqual(TEXT("Kinship does not fade"), Graph.StrengthAt(*Graph.FindEdge(A, B), 1000.), 1.f);

    Graph.PartWith(B, 1000.);
    TestNull(TEXT("The dead know nobody"), Graph.FindEdge(B, A));
    if (!TestNotNull(TEXT("They are missed"), Graph.FindEdge(A, B))) return false;
    TestTrue(TEXT("From the death on the tie fades"), Graph.StrengthAt(*Graph.FindEdge(A, B), 1000.) == 1.f
        && Graph.StrengthAt(*Graph.FindEdge(A, B), 1100.) < 1.f);
    return true;
}
#endif
