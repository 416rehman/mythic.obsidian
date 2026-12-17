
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
#include "AI/NPCs/MythicNpcHusk.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Processors/WitnessPerceptionProcessor.h"
#include "MassCommonFragments.h"
#include "MassEntitySubsystem.h"
#include "MassExecutor.h"
#include "MassProcessingContext.h"
#include "Player/MythicPlayerController.h"
#include "Settings/MythicPopulationSettings.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicGuardDispatchSpatialTest, "Mythic.LivingWorld.Crime.GuardDispatchSpatial",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicGuardDispatchSpatialTest::RunTest(const FString&) {
    constexpr int32 Nearby = 12;
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };
    UWorld* World = Game->GetWorld();
    if (!World || !World->SetGameMode(FURL())) return false;
    World->InitializeActorsForPlay(FURL());
    auto* Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto* Mass = World->GetSubsystem<UMassEntitySubsystem>();
    auto* Events = World->GetSubsystem<UMythicActionEventSubsystem>();
    if (!Living || !Mass || !Events || !Living->IsSystemActive()) return false;
    auto* Player = World->SpawnActor<AMythicPlayerState>();
    if (!Player) return false;
    InitializeAbilityTestPlayer(Player, false);
    auto* Avatar = InitializeAbilityTestAvatar<AMythicPlayerController>(Player);
    if (!Avatar) return false;

    const auto& Roles = Living->GetRoleCatalog();
    const auto* Grid = Living->GetTerritoryGrid();
    FMythicNpcSpawnRequest Request;
    Request.Purpose = EMythicNpcPurpose::Patrol;
    Request.Role = UMythicPopulationSettings::Get().Patrol.SoldierRoleTag;
    Request.Cell = FMythicCellCoord(Grid->GetWidth() / 2, Grid->GetHeight() / 2);
    Request.Location = Grid->CellToWorld(Request.Cell);
    Living->GetFactionDatabase()->ForEachAliveFaction([&](FMythicFactionId Id, const FMythicFactionData& Faction) {
        if (!Request.SourceFaction.IsValid() && Faction.bHasCivilianPopulation
            && Faction.Status == EMythicFactionStatus::Active && Faction.FactionTag != Roles.EnemyFaction) Request.SourceFaction = Id;
    });
    MythicNpcSpawner::FSpawnPlan Plan;
    if (!TestTrue(TEXT("Patrol has an authored guard role"), MythicNpcSpawner::Resolve(*Living, Request, Plan))) return false;
    TArray<FMythicNpcSpawn> Members;
    for (int32 Index = 0; Index <= Nearby; ++Index) {
        if (!MythicNpcSpawner::PrepareSpawn(*Living, Request, Plan, Members.AddDefaulted_GetRef())) return false;
    }
    auto& Manager = Mass->GetMutableEntityManager();
    Manager.FlushCommands();
    const auto Guards = MythicNpcSpawner::CreateNpcs(Manager, Members);
    if (!TestEqual(TEXT("Patrol was created"), Guards.Num(), Members.Num())) return false;

    const auto& Body = Living->FindKind(Roles.Kind)->Body;
    const auto Center = Request.Location + FVector::UpVector * Body.HalfHeight;
    Avatar->SetActorLocation(Center, false, nullptr, ETeleportType::TeleportPhysics);
    const float Radius = Body.Radius * Nearby / UE_PI;
    TArray<MythicNpcSpawner::FAgentSite> Sites;
    for (int32 Index = 0; Index < Nearby; ++Index) {
        const auto Heading = FVector::ForwardVector.RotateAngleAxisRad(UE_TWO_PI * Index / Nearby, FVector::UpVector);
        Sites.Add({Guards[Index], Request.Location + Heading * Radius});
    }
    Sites.Add({Guards.Last(), Request.Location + FVector::ForwardVector * (Roles.GuardSearchRadius + Radius)});
    MythicNpcSpawner::ActivateAgents(Manager, *Living, Sites);
    const auto Target = Player->GetPersistentEntityId();
    const auto Roused = UMythicCrimeConsequenceSubsystem::DispatchGuardResponse(*World, Center, Target, Request.SourceFaction);
    TestEqual(TEXT("Every guard in range answers the same alarm"), Roused, Nearby);
    for (int32 Index = 0; Index < Guards.Num(); ++Index) {
        const auto* Fight = Manager.GetFragmentDataPtr<FMythicNpcFightFragment>(Guards[Index]);
        if (!TestNotNull(TEXT("Guard has Mass combat state"), Fight)) return false;
        TestEqual(TEXT("Only the nearby guards receive the order"), Fight->bOrdered && Fight->Focus == Target, Index < Nearby);
        TestNull(TEXT("An order needs no GAS host"), Living->FindHusk(Guards[Index]));
    }

    FMythicActionEvent Attack;
    Attack.IncidentId = FGuid::NewGuid();
    Attack.Perpetrator = Avatar;
    Attack.PerpPlayerKey = Player->GetCanonicalPlayerKey();
    Attack.SubjectEntityId = Members[0].Identity.GetEntityId();
    Attack.IncidentLocation = Sites[0].Position + FVector::UpVector * Body.HalfHeight;
    Attack.OverrideCell = Request.Cell;
    Attack.VictimFactionOverride = Attack.CrimeJurisdictionOverride = Request.SourceFaction;
    Attack.ActionTag = TAG_LIVINGWORLD_ACTION_VIOLENCE_ATTACK;
    Attack.CrimeKind = EMythicCrimeKind::Assault;
    Attack.ViolenceDisposition = EMythicViolenceDisposition::Unlawful;
    Events->ObserveViolence(Attack);
    auto* Witness = NewObject<UMythicWitnessPerceptionProcessor>(World);
    Witness->CallInitialize(World, Manager.AsShared());
    UE::Mass::FProcessingContext Context(Manager, 0.f);
    UE::Mass::Executor::Run(*Witness, Context);
    const auto* Report = Events->GetRecentCrimeIncidents().FindByPredicate([&](const auto& Crime) {
        return Crime.IncidentId == Attack.IncidentId;
    });
    if (!TestNotNull(TEXT("Mass patrol reports a witnessed assault"), Report)) return false;
    TestTrue(TEXT("The injured guard identifies the attacker"), Report->bVictimReported);
    TestEqual(TEXT("Each nearby witness is counted once"), Report->DirectWitnessCount, Nearby);
    TestEqual(TEXT("Every bystander keeps its own identity"), Report->BystanderWitnessIds.Num(), Nearby - 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicCrimeStandingTest, "Mythic.LivingWorld.Crime.Standing",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCrimeStandingTest::RunTest(const FString&) {
    using Crime = UMythicCrimeConsequenceSubsystem;
    const auto& Rules = UMythicRelationsAndLawSettings::Get();
    const auto Penalty = [](EMythicMoralSeverity Severity) {
        return Crime::ComputeCrimePenalty(EMythicCrimeKind::Theft, Severity);
    };
    TestEqual(TEXT("An ignored act has no penalty"), Penalty(EMythicMoralSeverity::Ignore), 0.f);
    TestEqual(TEXT("Disapproval loss"), Penalty(EMythicMoralSeverity::Disapprove), Rules.DisapprovalLoss);
    TestEqual(TEXT("Condemnation loss"), Penalty(EMythicMoralSeverity::Condemn), Rules.CondemnationLoss);
    TestEqual(TEXT("Hostile act loss"), Penalty(EMythicMoralSeverity::Hostile), Rules.HostileActLoss);
    TestTrue(TEXT("More severe crimes cost more standing"), Rules.DisapprovalLoss > 0.f
        && Rules.DisapprovalLoss < Rules.CondemnationLoss && Rules.CondemnationLoss < Rules.HostileActLoss);

    const float Threshold = -50.f;
    TestFalse(TEXT("Friendly enough to avoid dispatch"), Crime::ShouldDispatchGuards(-49.f, Threshold, false));
    TestTrue(TEXT("The hostility threshold includes its boundary"), Crime::ShouldDispatchGuards(Threshold, Threshold, false));
    TestTrue(TEXT("Hostility calls the guard"), Crime::ShouldDispatchGuards(-80.f, Threshold, false));
    TestFalse(TEXT("A second report waits for the cooldown"), Crime::ShouldDispatchGuards(-80.f, Threshold, true));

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
    TestEqual(TEXT("Witness count is retained for one incident"), Events->GetRecentCrimeIncidents()[0].DirectWitnessCount, 3);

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

    const auto& Rules = UMythicRelationsAndLawSettings::Get();
    const float AssaultPenalty = UMythicCrimeConsequenceSubsystem::ComputeCrimePenalty(
        EMythicCrimeKind::Assault, EMythicMoralSeverity::Hostile);
    const float MurderPenalty = UMythicCrimeConsequenceSubsystem::ComputeCrimePenalty(
        EMythicCrimeKind::Murder, EMythicMoralSeverity::Condemn);
    TestEqual(TEXT("Assault uses its own grade regardless of sentiment"), AssaultPenalty, Rules.CondemnationLoss);
    TestEqual(TEXT("Murder uses its own grade regardless of sentiment"), MurderPenalty, Rules.HostileActLoss);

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
