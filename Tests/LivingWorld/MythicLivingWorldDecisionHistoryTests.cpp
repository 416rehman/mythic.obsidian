#include "Misc/AutomationTest.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_GAMEPLAY_DEBUGGER
#include "Debug/MythicLivingWorldDecisionHistory.h"
#include "Engine/World.h"
#include "MassCommandBuffer.h"
#include "MassEntityManager.h"
#include "Mass/Tags/MythicMassTags.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicLivingWorldDecisionHistoryTest, "Mythic.LivingWorld.Debugger.AuthorityDecisionHistory",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicLivingWorldDecisionHistoryTest::RunTest(const FString&) {
    using FHistory = FMythicLivingWorldDecisionHistory;
    using ETier = EMythicSignificanceTier;
    UWorld* World = NewObject<UWorld>();
    UWorld* OtherWorld = NewObject<UWorld>();
    const auto Id = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, FGuid::NewGuid());
    auto First = FHistory::Watch(*World, Id);
    auto Second = FHistory::Watch(*World, Id);
    auto Other = FHistory::Watch(*OtherWorld, Id);
    if (!TestTrue(TEXT("two inspecting clients share the same authoritative watch"), First && First == Second && Other && Other != First)) return false;
    TestFalse(TEXT("an unknown identity has no history"), FHistory::Find(*World, {}).IsValid());
    FMythicSignificanceFragment Status;
    {
        FMythicWatchedDecision Promote(First, FHistory::ESystem::Significance, Status, TEXT("Proximity promotion"));
        Status.Tier = ETier::Tier1_Reactive;
    }
    {
        FMythicWatchedDecision Embody(First, FHistory::ESystem::Admission, Status, TEXT("Prepared body ready"));
        Status.Tier = ETier::Tier2_Cognitive;
        Status.BodyAdmissionStage = EMythicBodyAdmissionStage::Active;
    }
    {
        FMythicWatchedDecision Repeat(First, FHistory::ESystem::Admission, Status, TEXT("Prepared body ready"));
    }
    const auto Events = Second->GetEvents();
    if (!TestEqual(TEXT("both changes survive at the same server time; a repeat is silent"), Events.Num(), 2)) return false;
    TestTrue(TEXT("actual T1 is retained between samples"), Events[0].Description.Contains(TEXT("T0 -> T1"))
        && Events[1].Description.Contains(TEXT("T1 -> T2")));
    TestTrue(TEXT("same-tick ordering is explicit"), Events[0].Time == Events[1].Time && Events[0].Sequence < Events[1].Sequence);
    TestTrue(TEXT("the same identity in another world receives no events"), Other->GetEvents().IsEmpty());
    First.Reset();
    TestTrue(TEXT("closing one debugger leaves the other subscribed"), FHistory::HasWatches(*World));

    auto Manager = MakeShared<FMassEntityManager>(World);
    FMassEntityManagerStorageInitParams Params(TInPlaceType<FMassEntityManager_InitParams_Concurrent>{},
        FMassEntityManager_InitParams_Concurrent{1024, 64});
    Manager->Initialize(Params);
    const UScriptStruct* Composition[] = {FMythicIdentityFragment::StaticStruct()};
    const auto Entity = Manager->CreateEntity(Manager->CreateArchetype(MakeArrayView(Composition)));
    MythicTestIdentity::Edit(Manager->GetFragmentDataChecked<FMythicIdentityFragment>(Entity)).EntityId = Id;
    auto Commands = MakeShared<FMassCommandBuffer>();
    Commands->AddTag<FMythicHydratedTag>(Entity);
    Second->VerifyHydration(*Commands, Entity, true);
    TestEqual(TEXT("queuing hydration is not reported as applied"), Second->GetEvents().Num(), 2);
    Manager->FlushCommands(Commands);
    TestTrue(TEXT("actual composition is inspected after the addition"), Second->GetEvents().Last().Description == TEXT("Hydrated tag attached"));
    Commands->RemoveTag<FMythicHydratedTag>(Entity);
    Second->VerifyHydration(*Commands, Entity, false);
    Manager->FlushCommands(Commands);
    TestTrue(TEXT("actual composition is inspected after removal"), Second->GetEvents().Last().Description == TEXT("Hydrated tag removed"));
    const int32 BeforeRetention = Second->GetEvents().Num();
    Second->RecordDecision(FHistory::ESystem::Significance, Status, Status.Tier, TEXT("Observer retains the body"), 1.f, .2f);
    Second->RecordDecision(FHistory::ESystem::Significance, Status, Status.Tier, TEXT("Observer retains the body"), 1.f, .2f);
    Second->RecordDecision(FHistory::ESystem::Significance, Status, Status.Tier, TEXT("Significance retains the body"), .5f, .2f);
    TestEqual(TEXT("changing the reason at the same tier is recorded once"), Second->GetEvents().Num(), BeforeRetention + 2);
    Commands->AddTag<FMythicHydratedTag>(Entity);
    Second->VerifyHydration(*Commands, Entity, true);
    for (int32 Index = 0; Index < FHistory::Capacity; ++Index) Second->Record(TEXT("Test"), FString::FromInt(Index));
    TestEqual(TEXT("per-subject history is bounded"), Second->GetEvents().Num(), FHistory::Capacity);
    TestEqual(TEXT("only the oldest history is evicted"), Second->GetEvents()[0].Description, FString(TEXT("0")));
    Second.Reset();
    TestFalse(TEXT("the last observer releases the world directory, even with a pending composition callback"), FHistory::HasWatches(*World));
    auto Reopened = FHistory::Watch(*World, Id);
    Manager->FlushCommands(Commands);
    TestTrue(TEXT("a callback from an old watch cannot enter a new subscription"), Reopened->GetEvents().IsEmpty());
    Manager->DestroyEntity(Entity);
    Manager->Deinitialize();
    return true;
}
#endif
