
#include "Misc/AutomationTest.h"
#include "World/LivingWorld/Crime/MythicCrimeConsequenceSubsystem.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "Engine/World.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCrimeNotorietyTest,
    "Mythic.LivingWorld.CrimeNotoriety",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCrimeNotorietyTest::RunTest(const FString &Parameters) {
    const float Base = 15.0f;
    const float DIgnore = UMythicCrimeConsequenceSubsystem::ComputeNotorietyDelta(EMythicMoralSeverity::Ignore, Base);
    const float DDisapprove = UMythicCrimeConsequenceSubsystem::ComputeNotorietyDelta(EMythicMoralSeverity::Disapprove, Base);
    const float DCondemn = UMythicCrimeConsequenceSubsystem::ComputeNotorietyDelta(EMythicMoralSeverity::Condemn, Base);
    const float DHostile = UMythicCrimeConsequenceSubsystem::ComputeNotorietyDelta(EMythicMoralSeverity::Hostile, Base);

    TestEqual(TEXT("Ignore contributes zero notoriety"), DIgnore, 0.0f);
    TestNearlyEqual(TEXT("Disapprove = 0.5x base"), DDisapprove, 7.5f);
    TestNearlyEqual(TEXT("Condemn = 1x base"), DCondemn, 15.0f);
    TestNearlyEqual(TEXT("Hostile = 2x base"), DHostile, 30.0f);

    TestTrue(TEXT("Ignore <= Disapprove"), DIgnore <= DDisapprove);
    TestTrue(TEXT("Disapprove < Condemn"), DDisapprove < DCondemn);
    TestTrue(TEXT("Condemn < Hostile"), DCondemn < DHostile);

    TestNearlyEqual(TEXT("Condemn scales with base"),
                    UMythicCrimeConsequenceSubsystem::ComputeNotorietyDelta(EMythicMoralSeverity::Condemn, 30.0f), 30.0f);
    TestEqual(TEXT("Zero base -> zero delta"),
              UMythicCrimeConsequenceSubsystem::ComputeNotorietyDelta(EMythicMoralSeverity::Hostile, 0.0f), 0.0f);

    const float Threshold = 50.0f;
    TestFalse(TEXT("Below threshold -> no dispatch"),
              UMythicCrimeConsequenceSubsystem::ShouldDispatchGuards(49.0f, Threshold,false));
    TestTrue(TEXT("At threshold -> dispatch"),
             UMythicCrimeConsequenceSubsystem::ShouldDispatchGuards(50.0f, Threshold,false));
    TestTrue(TEXT("Above threshold -> dispatch"),
             UMythicCrimeConsequenceSubsystem::ShouldDispatchGuards(80.0f, Threshold,false));

    TestFalse(TEXT("Already dispatched -> no re-dispatch even above threshold"),
              UMythicCrimeConsequenceSubsystem::ShouldDispatchGuards(80.0f, Threshold,true));
    TestFalse(TEXT("Already dispatched AND below threshold -> no dispatch"),
              UMythicCrimeConsequenceSubsystem::ShouldDispatchGuards(10.0f, Threshold,true));

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCrimeIncidentTest,
    "Mythic.LivingWorld.CrimeIncident",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCrimeIncidentTest::RunTest(const FString &Parameters) {
    UWorld *World = NewObject<UWorld>();
    UMythicActionEventSubsystem *Events = NewObject<UMythicActionEventSubsystem>(World);
    FMythicCrimeRecord Crime;
    Crime.IncidentId = FGuid::NewGuid();
    Crime.Kind = EMythicCrimeKind::Murder;
    Crime.ViolatedFaction.Index = 1;
    Crime.PerpPlayerKey = TEXT("test-player");

    Events->ConfirmCrime(Crime);
    TestEqual(TEXT("An unwitnessed event has no crime report"), Events->GetCrimeReportQueue().Num(), 0);

    Crime.DirectWitnessCount = 3;
    Events->ConfirmCrime(Crime);
    Events->ConfirmCrime(Crime);
    if (!TestEqual(TEXT("A single witnessed incident produces one report"), Events->GetCrimeReportQueue().Num(), 1)
        || !TestEqual(TEXT("One incident is retained for inspection"), Events->GetRecentCrimeIncidents().Num(), 1)) {
        return false;
    }
    TestEqual(TEXT("Witness count is retained for one incident"), Events->GetRecentCrimeIncidents()[0].DirectWitnessCount, uint16(3));

    Events->GetCrimeReportQueue().PendingReports[0].bPropagated = true;
    Events->GetCrimeReportQueue().FlushPropagated();
    Events->ConfirmCrime(Crime);
    TestEqual(TEXT("A replay after the consequence drain cannot reapply the incident"), Events->GetCrimeReportQueue().Num(), 0);

    Crime.IncidentId = FGuid::NewGuid();
    Events->ConfirmCrime(Crime);
    TestEqual(TEXT("Separate incidents remain independent"), Events->GetCrimeReportQueue().Num(), 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicAssaultMurderUpgradeTest,
    "Mythic.LivingWorld.CrimeIncident.AssaultMurderUpgrade",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicAssaultMurderUpgradeTest::RunTest(const FString &Parameters) {
    UWorld *World = NewObject<UWorld>();
    UMythicActionEventSubsystem *Events = NewObject<UMythicActionEventSubsystem>(World);
    FMythicCrimeReportQueue &Queue = Events->GetCrimeReportQueue();

    constexpr float Base = 15.0f;
    const float AssaultPenalty = UMythicCrimeConsequenceSubsystem::ComputeCrimePenalty(
        EMythicCrimeKind::Assault, EMythicMoralSeverity::Hostile, Base);
    const float MurderPenalty = UMythicCrimeConsequenceSubsystem::ComputeCrimePenalty(
        EMythicCrimeKind::Murder, EMythicMoralSeverity::Condemn, Base);
    TestEqual(TEXT("Assault is half of Murder even when witness sentiment differs"), AssaultPenalty, MurderPenalty * 0.5f);

    FMythicCrimeRecord Assault;
    Assault.IncidentId = FGuid::NewGuid();
    Assault.Kind = EMythicCrimeKind::Assault;
    Assault.ViolatedFaction.Index = 1;
    Assault.PerpPlayerKey = TEXT("test-player");
    Assault.DirectWitnessCount = 1;
    Assault.bVictimReported = true;

    FMythicCrimeRecord Murder = Assault;
    Murder.Kind = EMythicCrimeKind::Murder;
    Murder.DirectWitnessCount = 0;
    Murder.bVictimReported = false;

    Events->ConfirmCrime(Assault);
    Events->ConfirmCrime(Assault);
    Events->ConfirmCrime(Murder);
    if (!TestEqual(TEXT("Repeated assault and an unwitnessed killing leave one assault"), Queue.Num(), 1)) {
        return false;
    }
    TestEqual(TEXT("Assault remains the confirmed grade"), Queue.PendingReports[0].Kind, EMythicCrimeKind::Assault);
    TestEqual(TEXT("Assault applies once"), Events->ConsumeAdditionalCrimePenalty(Assault, AssaultPenalty), AssaultPenalty);
    TestEqual(TEXT("Reapplying assault is a no-op"), Events->ConsumeAdditionalCrimePenalty(Assault, AssaultPenalty), 0.0f);
    TestTrue(TEXT("The qualifying assault can dispatch guards"), Events->ClaimGuardDispatch(Assault));
    Queue.PendingReports[0].bPropagated = true;
    Queue.FlushPropagated();

    Murder.DirectWitnessCount = 2;
    Events->ConfirmCrime(Murder);
    Events->ConfirmCrime(Assault);
    Events->ConfirmCrime(Murder);
    if (!TestEqual(TEXT("A later witnessed murder advances one existing incident"), Queue.Num(), 1)) {
        return false;
    }
    TestEqual(TEXT("The latest incident grade is murder"), Events->GetRecentCrimeIncidents()[0].Kind, EMythicCrimeKind::Murder);
    TestEqual(TEXT("The murder applies only the remaining penalty"),
        Events->ConsumeAdditionalCrimePenalty(Murder, MurderPenalty), MurderPenalty - AssaultPenalty);
    TestFalse(TEXT("The same case cannot call guards a second time"), Events->ClaimGuardDispatch(Murder));
    Queue.PendingReports[0].bPropagated = true;
    Queue.FlushPropagated();

    Assault.IncidentId = FGuid::NewGuid();
    Murder.IncidentId = Assault.IncidentId;
    Events->ConfirmCrime(Assault);
    Events->ConfirmCrime(Murder);
    if (!TestEqual(TEXT("Undrained assault and murder merge into one report"), Queue.Num(), 1)) {
        return false;
    }
    TestEqual(TEXT("The pending report carries the final grade"), Queue.PendingReports[0].Kind, EMythicCrimeKind::Murder);
    TestEqual(TEXT("A superseded queue entry cannot consume the case"),
        Events->ConsumeAdditionalCrimePenalty(Assault, AssaultPenalty), 0.0f);
    TestEqual(TEXT("The coalesced case applies the full murder penalty"),
        Events->ConsumeAdditionalCrimePenalty(Murder, MurderPenalty), MurderPenalty);
    Queue.PendingReports[0].bPropagated = true;
    Queue.FlushPropagated();

    Assault.IncidentId = FGuid::NewGuid();
    Murder.IncidentId = Assault.IncidentId;
    Events->ConfirmCrime(Murder);
    Events->ConfirmCrime(Assault);
    if (!TestEqual(TEXT("Murder reported first cannot be downgraded"), Queue.Num(), 1)) {
        return false;
    }
    TestEqual(TEXT("Reverse arrival retains murder"), Queue.PendingReports[0].Kind, EMythicCrimeKind::Murder);
    TestEqual(TEXT("Reverse arrival carries the same penalty"), Events->ConsumeAdditionalCrimePenalty(Murder, MurderPenalty), MurderPenalty);

    FMythicActionEvent Decision;
    Decision.IncidentId = FGuid::NewGuid();
    Decision.OverrideCell = FMythicCellCoord(7, 12);
    Decision.ViolenceDisposition = EMythicViolenceDisposition::SelfDefense;
    Events->RecordViolenceDecision(Decision);
    const TConstArrayView<FMythicViolenceDecision> Recent = Events->GetRecentViolenceDecisions();
    if (TestEqual(TEXT("Self-defense has one inspectable decision"), Recent.Num(), 1)) {
        TestEqual(TEXT("The decision records self-defense"), Recent[0].Disposition, EMythicViolenceDisposition::SelfDefense);
        TestEqual(TEXT("Self-defense cannot enter the witness queue"),
            Recent[0].ReportOutcome, EMythicViolenceReportOutcome::NotReportable);
    }
    TestEqual(TEXT("Self-defense produces no new charge"), Queue.Num(), 1);
    return true;
}
