
#include "Misc/AutomationTest.h"
#include "World/LivingWorld/Crime/MythicCrimeConsequenceSubsystem.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "Engine/World.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "Components/CapsuleComponent.h"
#include "Components/SphereComponent.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicGuardDispatchSpatialTest, "Mythic.LivingWorld.Crime.GuardDispatchSpatial",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicGuardDispatchSpatialTest::RunTest(const FString&) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };
    UWorld* World = Game->GetWorld();
    if (!World || !World->GetPhysicsScene()) return false;
    const FVector Origin(34567., 23456., 3456.);
    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    TArray<AMythicNPCCharacter*> NPCs;
    for (int32 i = 0; i < 12; ++i) {
        const double Distance = i == 0 ? 9000. : i == 1 ? 1501. : i <= 3 ? 210. : i * 80.;
        const FVector Position = Origin + FVector(i == 3 ? -Distance : Distance, 0., 0.);
        auto* NPC = World->SpawnActor<AMythicNPCCharacter>(AMythicNPCCharacter::StaticClass(), Position, FRotator::ZeroRotator, Params);
        if (!NPC) return false;
        NPC->SetActorEnableCollision(true);
        auto* Capsule = NPC->GetCapsuleComponent();
        Capsule->SetCollisionObjectType(ECC_Pawn);
        Capsule->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        NPC->BindDesignerIdentity(FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, FGuid(0, 0, 0, 100 - i)));
        NPCs.Add(NPC);
    }
    auto* SecondShape = NewObject<USphereComponent>(NPCs[3]);
    NPCs[3]->AddInstanceComponent(SecondShape);
    SecondShape->SetupAttachment(NPCs[3]->GetRootComponent());
    SecondShape->InitSphereRadius(60.f);
    SecondShape->SetCollisionObjectType(ECC_Pawn);
    SecondShape->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    SecondShape->RegisterComponent();
    int32 Evaluated = 0;
    auto Near = UMythicCrimeConsequenceSubsystem::FindGuardResponders(*World, Origin, 1500.f, 8, [&](const AMythicNPCCharacter& NPC) {
        ++Evaluated;
        return &NPC != NPCs[4];
    });
    TestEqual(TEXT("Range uses actor centers and each nearby actor has one eligibility evaluation"), Evaluated, 10);
    TestEqual(TEXT("A crowded incident admits eight eligible responders"), Near.Num(), 8);
    if (Near.Num() != 8) return false;
    TestTrue(TEXT("At equal distance the lower canonical identity wins regardless of spawn order"), Near[0] == NPCs[3] && Near[1] == NPCs[2]);
    TestTrue(TEXT("The eligibility filter and nearest-first cap exclude the disallowed and farthest actors"),
        !Near.Contains(NPCs[4]) && !Near.Contains(NPCs.Last()) && Near.Last() == NPCs[10]);
    NPCs[11]->SetActorLocation(Origin + FVector(20., 0., 0.));
    auto Moved = UMythicCrimeConsequenceSubsystem::FindGuardResponders(*World, Origin, 1500.f, 1, [](const AMythicNPCCharacter&) { return true; });
    TestTrue(TEXT("The next dispatch observes an actor's new authoritative position"), Moved.Num() == 1 && Moved[0] == NPCs[11]);
    return true;
}
#endif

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

#if WITH_DEV_AUTOMATION_TESTS
namespace {
class FCheckFactionLawSceneEvent : public IAutomationLatentCommand {
public:
    FCheckFactionLawSceneEvent(FAutomationTestBase &InTest, UGameInstance *InGame,
                               FGameplayTag InAction, FMythicEntityId InSubject)
        : Test(InTest), Game(InGame), Action(InAction), Subject(InSubject),
          Deadline(FPlatformTime::Seconds() + 5.0) {}

    virtual bool Update() override {
        const auto *LivingWorld = Game->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
        const auto *Fabric = LivingWorld ? LivingWorld->GetCausalFabric() : nullptr;
        const int32 Matches = Fabric ? Fabric->GetRecentEvents(64).FilterByPredicate([this](const FMythicWorldEvent &Event) {
            return Event.EventTag == Action && Event.VictimEntityId == Subject;
        }).Num() : 0;
        if (Matches == 0 && FPlatformTime::Seconds() < Deadline) {
            return false;
        }
        Test.TestEqual(TEXT("The reported action is published to the causal fabric once"), Matches, 1);
        DestroyOwnedAbilityTestWorld(Game.Get());
        Game.Reset();
        return true;
    }

private:
    FAutomationTestBase &Test;
    TStrongObjectPtr<UGameInstance> Game;
    FGameplayTag Action;
    FMythicEntityId Subject;
    double Deadline;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicIndependentFactionWitnessReviewTest,
    "Mythic.LivingWorld.FactionLaw.IndependentWitnessReview",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMythicIndependentFactionWitnessReviewTest::RunTest(const FString &Parameters) {
    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    bool bOwnsWorld = true;
    ON_SCOPE_EXIT { if (bOwnsWorld) DestroyOwnedAbilityTestWorld(Game); };
    UWorld *World = Game->GetWorld();
    if (!TestTrue(TEXT("The witness review runs in an authoritative gameplay world"), World && World->SetGameMode(FURL()))) {
        return false;
    }
    World->InitializeActorsForPlay(FURL());
    auto *Events = World->GetSubsystem<UMythicActionEventSubsystem>();
    const auto *LivingWorld = Game->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    const auto *Fabric = LivingWorld ? LivingWorld->GetCausalFabric() : nullptr;
    if (!TestTrue(TEXT("An authoritative action queue and LivingWorld simulation are available"),
                  Events && LivingWorld && LivingWorld->IsSystemActive() && Fabric)) {
        return false;
    }

    auto *Identities = LivingWorld->GetPersistentNPCRegistry();
    FMythicActionEvent Attack;
    Attack.IncidentId = FGuid::NewGuid();
    Attack.SubjectEntityId = Identities->AllocateEntityIdentity(Identities->AllocateNameSeedSerial(),
        EMythicEntityIdentityProvenance::Encounter);
    Attack.OverrideCell = FMythicCellCoord(7, 12);
    Attack.ActionTag = TAG_LIVINGWORLD_ACTION_VIOLENCE_ATTACK;
    Attack.CrimeKind = EMythicCrimeKind::Assault;
    Attack.ViolenceDisposition = EMythicViolenceDisposition::Unlawful;
    Attack.PerpPlayerKey = TEXT("faction-law-fixture");
    Attack.bFactionLawEvaluated = true;
    auto &Law = Attack.FactionLawDecision;
    Law.Cell = Attack.OverrideCell;
    Law.ActionTag = Attack.ActionTag;
    Law.SubjectEntityId = Attack.SubjectEntityId;
    Law.Territory.Faction.Index = 1;
    Law.Command.Faction.Index = 2;
    Law.Territory.Verdict = EMythicFactionLawVerdict::Crime;
    Law.Command.Verdict = EMythicFactionLawVerdict::Crime;
    Law.Territory.CrimeKind = EMythicCrimeKind::Assault;
    Law.Command.CrimeKind = EMythicCrimeKind::Assault;

    const FMythicEntityId FirstSubject = Attack.SubjectEntityId;
    Events->SubmitAction(Attack);
    TArray<FMythicPendingActionEvent> &Pending = Events->GetPendingEvents();
    if (!TestEqual(TEXT("Distinct criminal jurisdictions have distinct report packets"), Pending.Num(), 2)) {
        return false;
    }
    TestEqual(TEXT("Packets retain the same physical incident"), Pending[0].IncidentId, Pending[1].IncidentId);
    TestTrue(TEXT("Only the first packet projects abstract reactions"),
             Pending[0].bProjectWitnessReactions && !Pending[1].bProjectWitnessReactions);

    FMythicCrimeRecord TerritoryReport;
    TerritoryReport.IncidentId = Pending[0].IncidentId;
    TerritoryReport.SubjectEntityId = Pending[0].SubjectEntityId;
    TerritoryReport.PerpPlayerKey = Pending[0].PerpPlayerKey;
    TerritoryReport.Kind = Pending[0].CrimeKind;
    TerritoryReport.ViolatedFaction = Pending[0].Jurisdiction;
    TerritoryReport.WorldTime = Pending[0].WorldEvent.WorldTime;
    TerritoryReport.DirectWitnessCount = 1;
    Events->ConfirmCrime(TerritoryReport);
    Pending[0].bFullyProcessed = true;
    Pending[1].bFullyProcessed = true;
    Events->FlushProcessedEvents();

    const auto Reviews = Events->GetRecentFactionLawDecisions();
    if (!TestEqual(TEXT("Both rulings appear together in one incident review"), Reviews.Num(), 1)) {
        return false;
    }
    TestEqual(TEXT("The witnessed ruling is confirmed"), Reviews[0].TerritoryReport.Outcome, EMythicViolenceReportOutcome::Confirmed);
    TestEqual(TEXT("The other jurisdiction remains unwitnessed"), Reviews[0].CommandReport.Outcome, EMythicViolenceReportOutcome::NoWitness);

    Attack.IncidentId = FGuid::NewGuid();
    Attack.SubjectEntityId = Identities->AllocateEntityIdentity(Identities->AllocateNameSeedSerial(),
        EMythicEntityIdentityProvenance::Encounter);
    Law.SubjectEntityId = Attack.SubjectEntityId;
    Law.Command.Verdict = EMythicFactionLawVerdict::Allow;
    Law.Command.CrimeKind = EMythicCrimeKind::None;
    Events->SubmitAction(Attack);
    if (TestEqual(TEXT("Command permission cannot suppress a territorial report"), Pending.Num(), 1)) {
        TestEqual(TEXT("The reported faction is territorial"), Pending[0].Jurisdiction.Index, Law.Territory.Faction.Index);
    }
    const auto &MixedReview = Events->GetRecentFactionLawDecisions().Last();
    TestEqual(TEXT("Lawful command has no criminal packet"), MixedReview.CommandReport.Outcome, EMythicViolenceReportOutcome::NotReportable);

    Attack.IncidentId = FGuid::NewGuid();
    Law.Territory.Verdict = EMythicFactionLawVerdict::Allow;
    Law.Territory.CrimeKind = EMythicCrimeKind::None;
    Events->RecordViolenceDecision(Attack);
    const auto &LawfulReview = Events->GetRecentFactionLawDecisions().Last();
    TestEqual(TEXT("A lawful-only decision is still available"), LawfulReview.IncidentId, Attack.IncidentId);
    TestEqual(TEXT("Lawful-only review queues no extra packet"), Pending.Num(), 1);
    // This standalone world has no viewport to finish its frame. A paused Clock must still publish the report.
    World->GetSubsystem<UMythicClockSubsystem>()->SetPaused(true);
    World->Tick(LEVELTICK_All, 0.f);
    ADD_LATENT_AUTOMATION_COMMAND(FCheckFactionLawSceneEvent(*this, Game, Attack.ActionTag, FirstSubject));
    bOwnsWorld = false;
    return true;
}
#endif
