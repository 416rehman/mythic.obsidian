#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "Misc/AutomationTest.h"
#include "Engine/World.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "GAS/Abilities/MythicAbilityActionTypes.h"
#include "GAS/Abilities/MythicDamageContainer.h"
#include "GAS/Combat/MythicCombatPresentationProjection.h"
#include "GAS/Combat/MythicEntityCombatPresentationComponent.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/Combat/MythicStrikeTarget.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "Settings/MythicCombatSettings.h"
#include "Mass/MythicNpcAgent.h"
#include "AI/Party/PartySubsystem.h"
#include "Player/MythicFactionStandingComponent.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/ContextActions/MythicEntityActionGrantComponent.h"
#include "MassEntityView.h"
#include "Narrative/Dialogue/MythicDialogueComponent.h"
#include "World/Entity/MythicEntityViewerKnowledgeComponent.h"
#include "Replication/MythicNpcReplication.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
#include "World/Entity/MythicEntityPresentationView.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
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
#include "Tests/Itemization/MythicTestItemCatalog.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Crime/MythicFactionLawSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"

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
    FMythicEntityId Issuer;
    FMythicFactionId Command;
    FMythicFactionId Opponent;

    ~FAssaultLawFixture() {
        DestroyOwnedAbilityTestWorld(Game.Get());
    }

    FMythicEntityId Resident(FMythicFactionId Faction, FGameplayTag Role) const {
        const auto Entity = MythicTestIdentity::SpawnNpc(*Living, Role, Faction, Player->GetPawn()->GetActorLocation());
        if (!Entity.IsSet()) return {};
        auto &Manager = World->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
        World->GetSubsystem<UMythicNpcReplicationSubsystem>()->Publish(Manager, *Living, Entity);
        return Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId();
    }

    bool Open(FAutomationTestBase &Test, bool bBeginPlay = false) {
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
        auto *Controller = World->SpawnActor<AMythicPlayerController>(World->GetAuthGameMode()->PlayerControllerClass);
        Player = Controller ? Controller->GetPlayerState<AMythicPlayerState>() : nullptr;
        auto *Import = Game->GetSubsystem<UMythicNarrativeImportSubsystem>();
        Patrol = Import ? Import->GetQuestById(TEXT("azrian.blackrose.patrol")) : nullptr;
        if (!Test.TestTrue(TEXT("live world, authority, player and shipped patrol are available"),
                           Living && Living->IsSystemActive() && Law && Clock && Registry && Player && Patrol)) {
            return false;
        }
        auto *Avatar = World->SpawnActor<AMythicCharacter_Player>();
        if (!Test.TestTrue(TEXT("player controller, journal and avatar are ready"),
                           Controller->GetObjectiveTracker() && Player->GetQuestJournal() && Avatar)) {
            return false;
        }
        InitializeAbilityTestPlayer(Player, false);
        Controller->Possess(Avatar);
        if (bBeginPlay) World->BeginPlay();
        if (!Test.TestTrue(TEXT("possession registers the player"),
                           Player->GetPawn() == Avatar && Registry->GetPlayerStateForKey(Player->GetCanonicalPlayerKey()) == Player)) {
            return false;
        }
        Factions = Living->GetFactionDatabase();
        Command = Factions->FindFactionId(Patrol->FactionAuthorization.IssuerFaction);
        Opponent = Factions->FindFactionId(Patrol->FactionAuthorization.TargetFaction);
        Issuer = Resident(Command, MythicTestIdentity::GuardRole());
        return Test.TestTrue(TEXT("patrol links its authority and opponent to the faction database"),
                             Issuer.IsValid() && Command.IsValid() && Opponent.IsValid());
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassFocusTest, "Mythic.Combat.EntityPresentation.MassFocus",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMassFocusTest::RunTest(const FString &) {
    FAssaultLawFixture Server;
    if (!Server.Open(*this)) return false;
    auto *PC = CastChecked<AMythicPlayerController>(Server.Player->GetPlayerController());
    auto *Pawn = Server.Player->GetPawn();
    auto *Combat = Server.Player->GetEntityCombatPresentationComponent();
    auto *Views = Server.World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    const auto *Registry = Server.World->GetSubsystem<UMythicEntityPresentationRegistry>();
    FMythicEntityPresentationInstance Subject;
    if (!TestTrue(TEXT("a published guard can be inspected"), Combat && Views && Registry
        && Registry->FindAuthorityInstance(Server.Issuer, Subject))) return false;
    const auto Row = MythicCurrency::ResolveNpc(*Server.World, Server.Issuer);
    if (!TestTrue(TEXT("the guard is active without a host"), Row.IsSet() && !Server.Living->FindHusk(Row.GetEntity()))) return false;

    using FRules = FMythicCombatPresentationProjectionRules;
    FMythicCombatPresentationProjectionPolicy Policy;
    const auto Read = [&](APawn *Viewer) {
        return FRules::BuildAuthorityRequest(FMythicEntityPresentationView(Server.World, Subject),
            Viewer, PC->GetAbilitySystemComponent(), Policy);
    };
    TestFalse(TEXT("mere focus cannot reveal the guard's strength"), Read(Pawn).AssessmentInputs.bAssessmentPermitted);
    auto &Manager = Server.World->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
    Row.GetFragmentData<FMythicNpcAgentFragment>().bEngaged = true;
    Views->Update(Manager);
    const auto Committed = Read(Pawn);
    TestFalse(TEXT("no viewer means no assessment"), Read(nullptr).AssessmentInputs.bAssessmentPermitted);
    if (!TestTrue(TEXT("public engagement reveals the authored tier, level and starting pressure"),
        Committed.AssessmentInputs.bCombatCapable && Committed.bRankPresentationPermitted
        && Committed.bExactCombatLevelPermitted && Committed.AssessmentInputs.SubjectEffectivePressure > 0.)) return false;
    Policy.bPermitExactCombatLevelForFocus = false;
    TestFalse(TEXT("a separate level permission is required"), Read(Pawn).bExactCombatLevelPermitted);

    const auto Anchor = FMythicEntityPresentationView(Server.World, Subject).GetInteractionWorldLocation();
    Pawn->SetActorLocation(Anchor - FVector::ForwardVector * Policy.MaximumFocusRangeCentimeters * 0.5);
    PC->SetControlRotation(FRotator::ZeroRotator);
    PC->SetViewTarget(Pawn);
    PC->ServerRequestContextActionOfferRefresh(Subject);
    const auto *Visible = Combat->FindCurrentCombatPresentation(Subject);
    TestTrue(TEXT("focusing the guard delivers the same rank and level to the viewer"),
        Visible && Visible->bCombatCapable && Visible->PresentedCombatRank == Committed.PresentedCombatRank
        && Visible->bHasExactCombatLevel && Visible->ExactCombatLevel == Committed.SubjectCombatLevel);
    TestNull(TEXT("inspection never reserves a host"), Server.Living->FindHusk(Row.GetEntity()));

    const auto &Fight = Row.GetFragmentData<FMythicNpcFightFragment>();
    TestEqual(TEXT("focus reads the guard's starting pressure directly from Mass"),
        Committed.AssessmentInputs.SubjectEffectivePressure, static_cast<double>(Fight.StartingPressure));
    Row.GetFragmentData<FMythicNpcAgentFragment>().bEngaged = false;
    Views->Update(Manager);
    TestFalse(TEXT("leaving combat immediately hides the assessment"), Read(Pawn).AssessmentInputs.bAssessmentPermitted);
    PC->ServerRequestContextActionOfferRefresh({});
    TestNull(TEXT("leaving focus revokes the read"), Combat->FindCurrentCombatPresentation(Subject));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassConversationTest, "Mythic.LivingWorld.FactionLaw.MassTalk",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMassConversationTest::RunTest(const FString &) {
    enum class EPath { Accept, WalkAway, Talk, Danger };
    for (const auto Path : {EPath::Accept, EPath::WalkAway, EPath::Talk, EPath::Danger}) {
        FAssaultLawFixture Server;
        if (!Server.Open(*this)) return false;
        auto *Player = Server.Player;
        auto *Pawn = Player->GetPawn();
        auto *PC = CastChecked<AMythicPlayerController>(Player->GetPlayerController());
        auto *Dialogue = Player->GetDialogueComponent();
        const auto *Grants = Player->GetEntityActionGrantComponent();
        const auto *Registry = Server.World->GetSubsystem<UMythicEntityPresentationRegistry>();
        FMythicEntityPresentationInstance Subject;
        if (!TestTrue(TEXT("a guard has a public identity and a dialogue owner"),
            Dialogue && Grants && Registry && Registry->FindAuthorityInstance(Server.Issuer, Subject))) return false;
        const auto Row = MythicCurrency::ResolveNpc(*Server.World, Server.Issuer);
        if (!TestTrue(TEXT("no combat host is needed to speak"), Row.IsSet() && !Server.Living->FindHusk(Row.GetEntity()))) return false;
        const auto *Kind = Server.Living->FindKind(Row.GetFragmentData<FMythicIdentityFragment>().GetKindTag());
        const auto *Talk = Kind ? Kind->TalkAction.Get() : nullptr;
        if (!TestNotNull(TEXT("the guard's kind offers Talk"), Talk)) return false;
        const FMythicEntityPresentationView Presentation(Server.World, Subject);
        const auto Center = Presentation.GetInteractionWorldLocation();
        const auto Offset = FVector::ForwardVector * Talk->MaximumRangeCentimeters;
        Pawn->SetActorLocation(Center - Offset * 0.5);
        PC->SetControlRotation(FRotator::ZeroRotator);
        PC->SetViewTarget(Pawn);
        PC->ServerRequestContextActionOfferRefresh(Subject);
        FMythicReplicatedContextActionGrant Grant;
        if (!TestTrue(TEXT("looking at the guard grants the authored action"), Grants->FindActionGrant(Subject, Talk->ActionTag, Grant))) return false;
        auto *Knowledge = Player->GetEntityViewerKnowledgeComponent();
        if (!TestNotNull(TEXT("player owns learned knowledge"), Knowledge)) return false;
        TestFalse(TEXT("sighting an unfamiliar guard does not reveal a name"), Knowledge->IsSubjectRecognized(Subject));
        PC->ServerExecuteContextAction(Subject, Grant.ActionTag, Grant.OfferRevision);
        const auto Node = Dialogue->GetCurrentNode();
        if (!TestTrue(TEXT("Talk opens the patrol briefing with replies"), Node.bActive && !Node.ChoiceTexts.IsEmpty())) return false;
        FMythicEntityKnowledgeView Known;
        TestTrue(TEXT("the nameplate can display the name given in Talk"),
            !Node.SpeakerName.IsEmpty() && Knowledge->GetKnowledgeForSubject(Subject, Known)
            && Known.bNameKnown && Known.RecognizedName.EqualTo(Node.SpeakerName));
        auto *Minds = Server.World->GetSubsystem<UMythicCognitiveBrainSubsystem>();
        auto &Agent = Row.GetFragmentData<FMythicNpcAgentFragment>();
        const auto &Animation = Row.GetFragmentData<FMythicNpcAnimationFragment>();
        Agent.TravelTo(Center + Offset);
        Minds->UpdateConversations(*Server.World);
        TestFalse(TEXT("the guard pauses instead of walking out of Talk range"), Agent.WantsRoute(Animation));
        if (Path == EPath::Danger) {
            Agent.Pursue(Center - Offset, Talk->MaximumRangeCentimeters, false);
            TestTrue(TEXT("pursuit overrides the pause immediately"), Agent.WantsRoute(Animation));
            Minds->UpdateConversations(*Server.World);
            TestFalse(TEXT("danger interrupts the conversation"), Dialogue->IsDialogueActive());
            TestFalse(TEXT("no audience remains"), Agent.bConversing);
            continue;
        }
        Dialogue->ServerPickChoice(0, Node.Revision + 1);
        TestFalse(TEXT("a stale reply grants no authority"), Server.Law->HasQuestAuthorization(Player, *Server.Patrol));
        if (Path == EPath::Talk) {
            Dialogue->ServerPickChoice(Node.ChoiceTexts.Num() - 1, Node.Revision);
            const auto &Policy = UMythicRelationsAndLawSettings::Get();
            auto *Parties = Server.World->GetSubsystem<UMythicPartySubsystem>();
            auto *Standing = Player->GetFactionStanding();
            if (!Parties || !Standing) return false;
            const auto &Panel = Dialogue->GetCurrentNode();
            if (!TestTrue(TEXT("the patrol has social and party replies"),
                Panel.bActive && Panel.ChoiceTexts.Num() > Policy.SocialApproaches.Num())) return false;
            Dialogue->ServerPickChoice(0, Panel.Revision);
            TestFalse(TEXT("an unknown traveller cannot recruit the guard"), Parties->ReferencesEntityIdentity(Server.Issuer));
            const auto *Praise = Policy.SocialApproaches.FindByPredicate([](const auto &Act) {
                return Act.Verb == EMythicSocialVerb::Compliment;
            });
            if (!TestNotNull(TEXT("a compliment is available"), Praise)) return false;
            const int32 Option = Panel.ChoiceTexts.IndexOfByPredicate([&](const auto &Text) { return Text.EqualTo(Praise->Label); });
            if (!TestTrue(TEXT("the reply uses the authored line"), Option != INDEX_NONE)) return false;
            const float Before = Standing->GetStanding(Server.Command);
            Dialogue->ServerPickChoice(Option, Panel.Revision);
            const float After = Standing->GetStanding(Server.Command);
            TestEqual(TEXT("praise reached the standing ledger"), After, Before + Praise->StandingChange);
            Dialogue->ServerPickChoice(Option, Panel.Revision);
            TestEqual(TEXT("the same person remembers the compliment"), Standing->GetStanding(Server.Command), After);
            Standing->ServerAdjustStanding(Server.Command, Policy.RecruitStandingThreshold - After);
            Dialogue->ServerPickChoice(0, Panel.Revision);
            TestTrue(TEXT("the guard joins through Talk"), Parties->ReferencesEntityIdentity(Server.Issuer));
            Dialogue->ServerPickChoice(0, Panel.Revision);
            TestFalse(TEXT("the guard can leave through Talk"), Parties->ReferencesEntityIdentity(Server.Issuer));
            Dialogue->ServerPickChoice(Panel.ChoiceTexts.Num() - 1, Panel.Revision);
            TestEqual(TEXT("the patrol discussion is still available"), Panel.NodeId, Node.NodeId);
            TestFalse(TEXT("social replies cannot grant an order"), Server.Law->HasQuestAuthorization(Player, *Server.Patrol));
        } else if (Path == EPath::Accept) {
            Dialogue->ServerPickChoice(0, Node.Revision);
            TestTrue(TEXT("the accepted patrol gives the player its lawful actions"),
                Server.Law->HasQuestAuthorization(Player, *Server.Patrol));
        } else {
            Pawn->SetActorLocation(Center - Offset * 2.);
            Dialogue->ServerPickChoice(0, Node.Revision);
            TestFalse(TEXT("a distant speaker closes the session"), Dialogue->IsDialogueActive());
            TestFalse(TEXT("walking away invalidates the order"), Server.Law->HasQuestAuthorization(Player, *Server.Patrol));
        }
        if (Dialogue->IsDialogueActive()) Dialogue->ServerEndDialogue(Dialogue->GetCurrentNode().Revision);
        Minds->UpdateConversations(*Server.World);
        TestFalse(TEXT("leaving releases the guard"), Agent.bConversing);
        if (Path != EPath::Talk) {
            TestTrue(TEXT("the patrol keeps its destination"), Agent.bTravel && Agent.Destination == Center + Offset);
            TestTrue(TEXT("navigation resumes without a new order"), Agent.WantsRoute(Animation));
        }
    }
    return true;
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
    if (!TestFalse(TEXT("the patrol grants mission actions"), Duty.MissionActions.IsEmpty())) return false;
    const auto NamedId = Server.Resident(Server.Opponent, Duty.TargetRole);
    const auto OtherId = Server.Resident(Server.Opponent, Duty.TargetRole);
    if (!TestTrue(TEXT("two Mass opponents hold the target role"),
        NamedId.IsValid() && OtherId.IsValid() && NamedId != OtherId && Duty.TargetRole.IsValid())) return false;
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
                                                      Duty.ServiceKind, Duty.DurationSeconds, NamedId))) {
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
                 TAG_LIVINGWORLD_ACTION_VIOLENCE_ATTACK, Duty.DurationSeconds, Duty.TargetFaction, NamedId));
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

namespace {
void KillPatrolTargets(FAutomationTestBase &Test, FAssaultLawFixture &Server) {
    auto *Journal = Server.Player->GetQuestJournal();
    auto *Source = Server.Player->GetAbilitySystemComponent();
    if (!Test.TestTrue(TEXT("the player's abilities belong to the possessed avatar"),
        Source && Source->GetAvatarActor() == Server.Player->GetPawn())
        || !Test.TestTrue(TEXT("the issuer can offer the patrol"), Journal->StartQuestFromDialogue(Server.Patrol, Server.Issuer))) return;

    // One hit must kill at any level and armor.
    constexpr float LethalDamage = 1e6f;
    Source->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetDamagePerHitAttribute(), LethalDamage);
    TGuardValue<float> NoDodge(GetMutableDefault<UMythicCombatSettings>()->MaxDodgeChance, 0.f);
    auto &Manager = Server.World->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
    const auto Attacker = UMythicCombatRelationshipLibrary::ResolveEntityId(Server.Player->GetPawn());

    const auto Defeat = [&](FGameplayTag Role) {
        const auto Id = Server.Resident(Server.Opponent, Role);
        const auto Row = MythicCurrency::ResolveNpc(*Server.World, Id);
        if (!Test.TestTrue(TEXT("target holds the requested assignment"),
            Row.IsSet() && Row.GetFragmentData<FMythicIdentityFragment>().GetRoleTag() == Role)) return false;
        auto Context = Source->MakeEffectContext();
        FMythicGameplayEffectContext::ExtractEffectContext(Context)->DamageOrigin = GAS_HIT_DIRECTWEAPON;
        FMythicMassDamageSource Damage;
        if (!Damage.Capture(MythicWeaponDamage::GetApplicationEffectClass().GetDefaultObject(), Context, {})) return false;
        FMythicAbilityDamageResult Outcome;
        MythicCombat::ApplyMassContact(Server.Living->MassCombat(), Manager, {{Row.GetEntity(), Id}}, Attacker, {},
            *Source, Context, Damage, &Outcome);
        return Test.TestTrue(TEXT("one strike kills the Mass target"), Outcome.bAccepted && Outcome.bKilled);
    };

    if (!Defeat(MythicTestIdentity::GuardRole())) return;
    Test.TestEqual(TEXT("an opponent with a different role gives no credit"),
        Journal->GetQuestState(Server.Patrol), EMythicQuestState::Active);
    if (!Defeat(Server.Patrol->FactionAuthorization.TargetRole)) return;
    Test.TestEqual(TEXT("the assigned opponent completes the patrol"),
        Journal->GetQuestState(Server.Patrol), EMythicQuestState::Completed);
    Test.TestFalse(TEXT("completion revokes temporary authority"), Server.Law->HasQuestAuthorization(Server.Player, *Server.Patrol));
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassPatrolKillTest, "Mythic.LivingWorld.FactionLaw.PatrolKill",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMassPatrolKillTest::RunTest(const FString &) {
    const auto Server = MakeShared<FAssaultLawFixture>();
    if (!Server->Open(*this, true)) return false;
    // NPCs cannot be hit until the item data they fight with has loaded.
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Server, Catalog = FMythicTestItemCatalog()] {
        return Catalog.RunWhenReady(*this, *Server->Game, [&] { KillPatrolTargets(*this, *Server); });
    }));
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
