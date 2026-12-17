#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "Misc/AutomationTest.h"
#include "Engine/World.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GameFramework/GameModeBase.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "MassEntitySubsystem.h"
#include "Narrative/MythicNarrativeImportSubsystem.h"
#include "Narrative/MythicNarrativeStateComponent.h"
#include "Narrative/MythicQuestDefinition.h"
#include "Narrative/MythicQuestJournalComponent.h"
#include "Objectives/ObjectiveDefinition.h"
#include "Objectives/ObjectiveTracker.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Crime/MythicFactionLawSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"

namespace {
struct FAssaultLawFixture {
    TStrongObjectPtr<UGameInstance> Game{NewObject<UGameInstance>(GEngine)};
    UWorld *World = nullptr;
    UMythicLivingWorldSubsystem *Living = nullptr;
    UMythicClockSubsystem *Clock = nullptr;
    UMythicFactionLawSubsystem *Law = nullptr;
    UMythicFactionDatabase *Factions = nullptr;
    UMythicPlayerRegistrySubsystem *Registry = nullptr;
    AMythicPlayerState *Player = nullptr;
    UMythicQuestDefinition *Patrol = nullptr;
    AMythicNPCCharacter *Issuer = nullptr;
    FMythicFactionId Command;
    FMythicFactionId Opponent;

    ~FAssaultLawFixture() {
        DestroyOwnedAbilityTestWorld(Game.Get());
    }

    FMassEntityHandle Resident(FMythicFactionId Faction, FGameplayTag Role) const {
        auto *Mass = World->GetSubsystem<UMassEntitySubsystem>();
        auto *People = Living->GetPersistentNPCRegistry();
        FMythicFactionData Data;
        if (!Mass || !People || !Factions->GetFaction(Faction, Data)) {
            return {};
        }
        auto &Manager = Mass->GetMutableEntityManager();
        const UScriptStruct *Fragments[] = {FMythicIdentityFragment::StaticStruct(), FMythicConditionFragment::StaticStruct(),
            FMythicPersonalityFragment::StaticStruct()};
        const auto Entity = Manager.CreateEntity(Manager.CreateArchetype(MakeArrayView(Fragments)));
        auto &Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
        MythicTestIdentity::SetRole(Identity, Role, Faction);
        if (!MythicNpcSpawner::CreateGeneratedIdentity(*People, EMythicEntityIdentityProvenance::SettlementPopulation,
                                                         Identity, false)) {
            Manager.DestroyEntity(Entity);
            return {};
        }
        Manager.GetFragmentDataChecked<FMythicPersonalityFragment>(Entity) =
            FMythicNPCGenerator::GeneratePersonality(Identity.GetNameSeed(), Data.Ideology, Living->GetRoleCatalog().Find(Role));
        return Entity;
    }

    AMythicNPCCharacter *Embodiment(FMassEntityHandle Entity) const {
        if (!Entity.IsSet()) {
            return nullptr;
        }
        FActorSpawnParameters Spawn;
        Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        auto *NPC = World->SpawnActor<AMythicNPCCharacter>(Player->GetPawn()->GetActorLocation(), FRotator::ZeroRotator, Spawn);
        if (!NPC || !NPC->CognitiveBrain) {
            return nullptr;
        }
        const auto &Manager = World->GetSubsystem<UMassEntitySubsystem>()->GetEntityManager();
        const auto &Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
        const auto &Personality = Manager.GetFragmentDataChecked<FMythicPersonalityFragment>(Entity);
        NPC->BindDesignerIdentity(Identity.GetEntityId());
        NPC->InitializeASC();
        auto *ASC = NPC->GetAbilitySystemComponent();
        ASC->SetNumericAttributeBase(UMythicAttributeSet_Life::GetHealthAttribute(),
                                     ASC->GetNumericAttribute(UMythicAttributeSet_Life::GetMaxHealthAttribute()));
        NPC->CognitiveBrain->InitializeBrain(Identity.GetFaction(), Identity.Cell, Personality, Entity, Identity.GetTrueFaction(), Identity.GetRoleTag());
        return NPC;
    }

    bool Open(FAutomationTestBase &Test) {
        Game->InitializeStandalone();
        World = Game->GetWorld();
        if (!Test.TestTrue(TEXT("standalone authority starts"), World && World->SetGameMode(FURL()))) {
            return false;
        }
        World->InitializeActorsForPlay(FURL());
        Living = Game->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
        Clock = World->GetSubsystem<UMythicClockSubsystem>();
        Law = World->GetSubsystem<UMythicFactionLawSubsystem>();
        Registry = World->GetSubsystem<UMythicPlayerRegistrySubsystem>();
        Player = World->SpawnActor<AMythicPlayerState>();
        auto *Import = Game->GetSubsystem<UMythicNarrativeImportSubsystem>();
        Patrol = Import ? Import->GetQuestById(TEXT("azrian.blackrose.patrol")) : nullptr;
        if (!Test.TestTrue(TEXT("live world, authority, player and shipped patrol are available"),
                           Living && Living->IsSystemActive() && Law && Clock && Registry && Player && Patrol)) {
            return false;
        }
        auto *Controller = World->SpawnActor<AMythicPlayerController>(World->GetAuthGameMode()->PlayerControllerClass);
        auto *Avatar = World->SpawnActor<AMythicCharacter_Player>();
        if (!Test.TestTrue(TEXT("player controller, journal and avatar are ready"),
                           Controller && Controller->GetObjectiveTracker() && Player->GetQuestJournal() && Avatar)) {
            return false;
        }
        Controller->PlayerState = Player;
        Player->SetOwner(Controller);
        InitializeAbilityTestPlayer(Player, false);
        Controller->Possess(Avatar);
        if (!Test.TestTrue(TEXT("possession registers the player"),
                           Player->GetPawn() == Avatar && Registry->GetPlayerStateForKey(Player->GetCanonicalPlayerKey()) == Player)) {
            return false;
        }
        Factions = Living->GetFactionDatabase();
        Command = Factions->FindFactionId(Patrol->FactionAuthorization.IssuerFaction);
        Opponent = Factions->FindFactionId(Patrol->FactionAuthorization.TargetFaction);
        Issuer = Embodiment(Resident(Command, MythicTestIdentity::GuardRole()));
        return Test.TestTrue(TEXT("patrol links its authority and opponent to the faction database"),
                             Issuer && Command.IsValid() && Opponent.IsValid());
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicAssaultLawContextTest, "Mythic.Combat.Incident.LawOncePerContext",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicAssaultLawContextTest::RunTest(const FString &) {
    FAssaultLawFixture Server;
    if (!Server.Open(*this)) {
        return false;
    }
    const auto &Duty = Server.Patrol->FactionAuthorization;
    const auto &Policy = UMythicRelationsAndLawSettings::Get();
    for (const auto &Rule : Policy.FactionLawRules) {
        TestTrue(TEXT("the authored action and ruling faction exist"),
            Rule.Action.IsValid() && Server.Factions->FindFactionId(Rule.JusticeFaction).IsValid());
    }
    const int32 Actions = Duty.MissionActions.Num();
    const int32 Used = Policy.MaxMissionExemptions - Actions;
    if (!TestTrue(TEXT("the patrol can fill the remaining mission slots"),
        Actions > 0 && Policy.CanGrantMissionActions(Used, Actions) && !Policy.CanGrantMissionActions(Used + 1, Actions))) {
        return false;
    }
    auto *Named = Server.Embodiment(Server.Resident(Server.Opponent, Duty.TargetRole));
    const auto Other = Server.Resident(Server.Opponent, Duty.TargetRole);
    if (!TestTrue(TEXT("both Mass members have a legal target role"), Named && Other.IsSet() && Duty.TargetRole.IsValid())) {
        return false;
    }
    const auto &Manager = Server.World->GetSubsystem<UMassEntitySubsystem>()->GetEntityManager();
    const auto OtherId = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Other).GetEntityId();
    const auto NamedId = Named->GetNPCDataRef().EntityId;
    FMythicAssaultLawInput Input{NamedId, Server.Opponent, Duty.TargetRole, Server.Command, {},
                                EMythicViolenceDisposition::Unlawful, EMythicCrimeKind::Assault};
    FMythicAssaultLawState State;
    FMythicFactionLawDecision Decision;
    const auto Judge = [&] { return Server.Law->EvaluateAssaultIfChanged(*Server.Player, Input, State, Decision); };
    int32 Evaluations = 0;
    for (int32 Hit = 0; Hit < 20; ++Hit) {
        Input.SubjectEntityId = Hit % 2 ? OtherId : NamedId;
        Evaluations += Judge();
    }
    TestEqual(TEXT("an unchanged group assault runs law once"), Evaluations, 1);
    TestTrue(TEXT("the original ruling is untouched on a skip"), Decision.SubjectEntityId == NamedId);
    TestEqual(TEXT("the local charge is assault"), Decision.Territory.CrimeKind, EMythicCrimeKind::Assault);
    ++Input.Cell.X;
    TestTrue(TEXT("crossing a cell reopens the legal scope once"), Judge() && Decision.Cell == Input.Cell && !Judge());
    Input.TargetRole = MythicTestIdentity::GuardRole();
    TestTrue(TEXT("a role change is judged"), Judge());
    Input.TargetRole = Duty.TargetRole;
    TestTrue(TEXT("the soldier role returns"), Judge());
    Input.Disposition = EMythicViolenceDisposition::DefenseOfOthers;
    TestTrue(TEXT("a public threat activates the shipped defense rule"), Judge() && Decision.Territory.bMatchedAuthoredRule
             && Decision.Territory.Verdict == EMythicFactionLawVerdict::Allow && !Judge());
    Input.Disposition = EMythicViolenceDisposition::Unlawful;
    TestTrue(TEXT("loss of public threat restores the local charge"),
             Judge() && Decision.Territory.CrimeKind == EMythicCrimeKind::Assault);

    auto *ASC = Server.Player->GetAbilitySystemComponent();
    ASC->AddLooseGameplayTag(MythicTestIdentity::GuardRole());
    TestFalse(TEXT("an unrelated GAS tag is not a law input"), Judge());
    ASC->RemoveLooseGameplayTag(MythicTestIdentity::GuardRole());
    const auto Role = FGameplayTag::RequestGameplayTag(TEXT("Law.Actor.Role"));
    ASC->AddLooseGameplayTag(Role);
    TestTrue(TEXT("a role granted by GAS reaches law"), Judge() && Decision.Territory.Facts.HasTagExact(Role) && !Judge());
    ASC->RemoveLooseGameplayTag(Role);
    TestTrue(TEXT("a removed role stops applying"), Judge() && !Decision.Territory.Facts.HasTagExact(Role));
    auto *Story = Server.Player->GetNarrativeState();
    const auto Found = FGameplayTag::RequestGameplayTag(TEXT("Story.Deserter.Found"));
    Story->ServerSetStoryTag(Found);
    TestTrue(TEXT("the narrative ledger changes jurisdiction facts"), Judge() && Decision.Territory.Facts.HasTagExact(Found));
    Story->ServerSetStoryTag(Found);
    TestFalse(TEXT("an idempotent narrative write cannot repeat a ruling"), Judge());
    Story->ServerClearStoryTag(Found);
    TestTrue(TEXT("story removal is also observed"), Judge() && !Decision.Territory.Facts.HasTagExact(Found));

    const auto *Calendar = GetDefault<UMythicClockSettings>();
    const auto Midnight = FTimespan::FromDays(Server.Clock->GetTimespan().GetDays() + 1);
    Server.Clock->SetTimespan(Midnight + FTimespan::FromHours(Calendar->DawnHour));
    Judge();
    Server.Clock->SetTimespan(Midnight + FTimespan::FromHours((Calendar->DawnHour + Calendar->DayHour) * 0.5));
    TestFalse(TEXT("time within a day band does not change law"), Judge());
    Server.Clock->SetTimespan(Midnight + FTimespan::FromHours(Calendar->NightHour));
    TestTrue(TEXT("a new day band changes law"), Judge() && !Judge());

    // No world frame has dispatched a simulation step in this isolated authority.
    const auto ChangeRelation = [&](FMythicFactionId A, FMythicFactionId B) {
        const auto Current = Server.Factions->GetRelationship(A, B);
        Server.Factions->SetRelationship(A, B, Current == EMythicFactionRelation::Neutral
                                            ? EMythicFactionRelation::Hostile : EMythicFactionRelation::Neutral);
        Server.Factions->CommitWrites();
    };
    const auto Third = Server.Factions->FindFactionId(FGameplayTag::RequestGameplayTag(TEXT("Faction.Freehands")));
    if (!TestTrue(TEXT("another faction exists outside the conflict"), Third.IsValid())) {
        return false;
    }
    ChangeRelation(Third, Server.Opponent);
    TestFalse(TEXT("unrelated diplomacy is ignored"), Judge());
    ChangeRelation(Server.Command, Server.Opponent);
    TestTrue(TEXT("the local authority's stance changed"), Judge() && !Judge());
    Input.TerritorialFaction = Server.Opponent;
    TestTrue(TEXT("a new jurisdiction is judged in the same cell"), Judge());

    if (!TestTrue(TEXT("a live guard issues a named service order"),
                  Server.Law->IssuePlayerServiceOrder(Server.Issuer, Server.Player, Duty.TargetFaction,
                                                      Duty.ServiceKind, Duty.DurationSeconds, Named))) {
        return false;
    }
    TestTrue(TEXT("the current group member is outside that order"), Judge() && !Decision.bServiceTargetInScope);
    Input.SubjectEntityId = NamedId;
    TestTrue(TEXT("the named member changes scope"), Judge() && Decision.bAuthorizedDesignatedTarget && !Judge());
    Input.SubjectEntityId = OtherId;
    TestTrue(TEXT("the exemption cannot follow a group member"), Judge() && !Decision.bAuthorizedDesignatedTarget);
    TestTrue(TEXT("revoking command clears its jurisdiction"), Server.Law->RevokePlayerServiceOrder(Server.Issuer, Server.Player)
             && Judge() && !Decision.Command.Faction.IsValid());

    auto *Journal = Server.Player->GetQuestJournal();
    if (!TestTrue(TEXT("the real patrol grants the player's mission and service"),
                  Journal->StartQuestFromDialogue(Server.Patrol, Server.Issuer)
                  && Server.Law->HasQuestAuthorization(Server.Player, *Server.Patrol))) {
        return false;
    }
    TestTrue(TEXT("command can permit the fight while the local charge remains"),
             Judge() && Decision.Command.bMatchedAuthoredRule && Decision.Command.Verdict == EMythicFactionLawVerdict::Allow
             && Decision.Territory.CrimeKind == EMythicCrimeKind::Assault);
    Input.SubjectEntityId = NamedId;
    TestFalse(TEXT("the mission applies to either soldier"), Judge());
    ChangeRelation(Server.Command, Server.Opponent);
    TestTrue(TEXT("the command's stance changes independently of territorial law"), Judge() && !Judge());
    TestTrue(TEXT("a second mission scope is granted only for the named soldier"),
             Server.Law->GrantMissionExemption(Server.Issuer, Server.Player, Server.Patrol,
                 TAG_LIVINGWORLD_ACTION_VIOLENCE_ATTACK, Duty.DurationSeconds, Duty.TargetFaction, Named));
    TestTrue(TEXT("a mission change within the same order is visible"), Judge() && !Judge());
    Input.SubjectEntityId = OtherId;
    TestTrue(TEXT("leaving a named mission scope is visible"), Judge() && !Judge());

    FMythicFactionLawContext Kill;
    Kill.ActionTag = TAG_LIVINGWORLD_ACTION_VIOLENCE_KILL;
    Kill.SubjectEntityId = Input.SubjectEntityId;
    Kill.TerritorialFaction = Input.TerritorialFaction;
    Kill.TargetFaction = Input.TargetFaction;
    Kill.TargetRole = Input.TargetRole;
    Kill.DefaultCrimeKind = EMythicCrimeKind::Murder;
    Kill.PerpPlayerKey = Server.Player->GetCanonicalPlayerKey();
    const auto Murder = Server.Law->Evaluate(Kill);
    TestTrue(TEXT("a kill receives a fresh local murder decision and independent command permission"),
             Murder.Territory.CrimeKind == EMythicCrimeKind::Murder && Murder.Command.bMatchedAuthoredRule
             && Murder.Command.Verdict == EMythicFactionLawVerdict::Allow);
    auto Defense = Kill;
    Defense.TerritorialFaction = Server.Command;
    Defense.ActionFacts.AddTag(TAG_LAW_TARGET_PUBLIC_THREAT);
    const auto DefenseRuling = Server.Law->Evaluate(Defense);
    TestTrue(TEXT("the public defense rule also reaches the territorial kill path"),
             DefenseRuling.Territory.bMatchedAuthoredRule && DefenseRuling.Territory.Verdict == EMythicFactionLawVerdict::Allow);
    Server.Clock->Restore(Server.Clock->GetWorldTime() + Duty.DurationSeconds, true);
    TestTrue(TEXT("the exact grant deadline removes service and mission scope"),
             Judge() && !Decision.Command.Faction.IsValid() && Decision.ServiceKind == EMythicFactionServiceKind::None && !Judge());
    TestFalse(TEXT("an expired grant cannot authorize murder"), Server.Law->Evaluate(Kill).Command.Faction.IsValid());
    Server.Registry->UnregisterPlayer(Kill.PerpPlayerKey);
    TestTrue(TEXT("loss of registration invalidates the previous authority once"), Judge() && !Judge());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPatrolAuthorizationClockTest, "Mythic.LivingWorld.FactionLaw.PatrolDeadline",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPatrolAuthorizationClockTest::RunTest(const FString &) {
    FAssaultLawFixture Server;
    if (!Server.Open(*this)) {
        return false;
    }
    auto *Journal = Server.Player->GetQuestJournal();
    auto *Clock = Server.Clock;
    auto *Law = Server.Law;
    const auto *Step = GetDefault<UMythicClockSettings>()->SimulationCadence();
    const auto *Import = Server.Game->GetSubsystem<UMythicNarrativeImportSubsystem>();
    auto *OtherQuest = Import->GetQuestById(TEXT("deserter.confront"));
    if (!TestTrue(TEXT("the authority has a simulation cadence, patrol objective and another story"),
                  Step && !Server.Patrol->Tasks.IsEmpty() && OtherQuest)) {
        return false;
    }

    const auto Start = [&] {
        return Journal->StartQuestFromDialogue(Server.Patrol, Server.Issuer)
            && Law->HasQuestAuthorization(Server.Player, *Server.Patrol);
    };
    const auto Frame = [&] {
        Server.World->Tick(LEVELTICK_All, 0.f);
        Server.Living->SimThread->FinishDispatchedWork();
    };
    const auto CatchUp = [&](double Time) {
        const double Elapsed = Time - Clock->GetWorldTime();
        const int32 Frames = FMath::CeilToInt(Elapsed / (Step->IntervalSeconds * Step->BudgetFor(Server.World->GetNetMode())));
        Clock->Restore(Time);
        // Earlier simulation steps retain priority over the journal's deadline, even on a large skip.
        for (int32 Index = 0; Index <= Frames; ++Index) {
            Frame();
        }
    };
    const auto Authorized = [&] {
        return Journal->GetQuestState(Server.Patrol) == EMythicQuestState::Active
            && Law->HasQuestAuthorization(Server.Player, *Server.Patrol);
    };
    TArray<FSerializedQuestJournalEntry> Entries;
    TArray<FSoftObjectPath> Active;
    TArray<FSoftObjectPath> Completed;
    Journal->ServerStartQuest(OtherQuest);
    Journal->GetSerializableJournal(Entries, Active, Completed);
    if (!TestTrue(TEXT("an earlier non-patrol save and a live order are ready"), !Entries.IsEmpty() && Start())) {
        return false;
    }
    const double First = Law->GetQuestAuthorizationDeadline(Server.Player, *Server.Patrol).GetValue();
    auto *Tracker = Server.Player->GetPlayerController()->FindComponentByClass<UObjectiveTracker>();
    Tracker->ServerAbandonObjective(Server.Patrol->Tasks[0].Get());
    if (!TestTrue(TEXT("abandoning the task revokes the order"), !Law->HasQuestAuthorization(Server.Player, *Server.Patrol)
                  && Journal->GetQuestState(Server.Patrol) == EMythicQuestState::Failed)) {
        return false;
    }
    Journal->RestoreQuests(Entries, Active, Completed);
    Clock->Restore(Clock->GetWorldTime() + Step->IntervalSeconds);
    if (!TestTrue(TEXT("the guard can issue a new order after the earlier save"), Start())) {
        return false;
    }
    const double Second = Law->GetQuestAuthorizationDeadline(Server.Player, *Server.Patrol).GetValue();
    Clock->SetPaused(true);
    const double PausedAt = Clock->GetWorldTime();
    Frame();
    TestTrue(TEXT("pausing keeps the order and its original Clock deadline"), Clock->GetWorldTime() == PausedAt
             && Authorized() && Law->GetQuestAuthorizationDeadline(Server.Player, *Server.Patrol).GetValue() == Second);
    Clock->SetPaused(false);
    CatchUp(First);
    if (!TestTrue(TEXT("the cancelled deadline cannot expire the replacement order"), Second > First && Authorized())) {
        return false;
    }
    Journal->GetSerializableJournal(Entries, Active, Completed);
    Journal->RestoreQuests(Entries, Active, Completed);
    TestTrue(TEXT("an active restored grant retains the original deadline"),
             Authorized() && Law->GetQuestAuthorizationDeadline(Server.Player, *Server.Patrol).GetValue() == Second);
    CatchUp(Second);
    TestTrue(TEXT("the journal fails the patrol at the same instant law loses authority"),
             !Law->HasQuestAuthorization(Server.Player, *Server.Patrol)
                 && Journal->GetQuestState(Server.Patrol) == EMythicQuestState::Failed);
    Journal->RestoreQuests(Entries, Active, Completed);
    TestEqual(TEXT("a save cannot revive a lapsed grant"), Journal->GetQuestState(Server.Patrol), EMythicQuestState::Failed);
    return true;
}

#endif
