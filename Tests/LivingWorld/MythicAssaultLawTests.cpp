#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "Misc/AutomationTest.h"
#include "Engine/World.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "GAS/Abilities/MythicAbilityActionTypes.h"
#include "GAS/Abilities/MythicDamageContainer.h"
#include "GAS/Combat/MythicCombatPresentationProjection.h"
#include "GAS/Combat/MythicEntityCombatPresentationComponent.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/Combat/MythicStrikeTarget.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTagComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "Player/MythicReputationComponent.h"
#include "Settings/MythicCombatSettings.h"
#include "Mass/MythicNpcAgent.h"
#include "AI/Party/PartySubsystem.h"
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
#include "World/LivingWorld/Crime/MythicJusticeSubsystem.h"
#include "World/LivingWorld/Events/ActionEventTypes.h"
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
    if (!TestTrue(TEXT("the guard is active"), Row.IsSet())) return false;

    using FRules = FMythicCombatPresentationProjectionRules;
    FMythicCombatPresentationProjectionPolicy Policy;
    const auto Read = [&](APawn *Viewer) {
        return FRules::BuildAuthorityRequest(FMythicEntityPresentationView(Server.World, Subject),
            Viewer, PC->GetCombatComponent(), Policy);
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
    enum class EPath { Accept, WalkAway, Talk, Danger, Debt };
    for (const auto Path : {EPath::Accept, EPath::WalkAway, EPath::Talk, EPath::Danger, EPath::Debt}) {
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
        if (!TestTrue(TEXT("the guard can speak"), Row.IsSet())) return false;
        const auto *Kind = Server.Living->FindKind(Row.GetFragmentData<FMythicIdentityFragment>().GetKindTag());
        const auto *Talk = Kind ? Kind->TalkAction.Get() : nullptr;
        if (!TestNotNull(TEXT("the guard's kind offers Talk"), Talk)) return false;
        const auto *Justice = Server.World->GetSubsystem<UMythicJusticeSubsystem>();
        const auto &Debtor = Player->GetPersistentEntityId();
        if (Path == EPath::Debt) {
            FMythicActionEvent Theft;
            Theft.ActionTag = TAG_LIVINGWORLD_ACTION_THEFT_STEAL;
            Theft.PerpetratorId = Debtor;
            Theft.VictimFactionOverride = MythicCurrency::ResolveNpcFaction(*Server.World, Server.Issuer);
            Theft.IncidentId = FGuid::NewGuid();
            Theft.IncidentLocation = Pawn->GetActorLocation();
            const FMythicEyewitness Seen{Server.Issuer, Theft.VictimFactionOverride, Pawn->GetActorLocation(), true};
            MythicTestIdentity::Witnessed(*Server.World, Theft, MakeArrayView(&Seen, 1));
        }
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
        const auto Demand = Justice->FindDemand(Debtor, Server.Issuer);
        TestTrue(TEXT("an officer brings up a debt before the patrol"), Path == EPath::Debt
            ? !Demand.IsEmpty() && Node.Line.EqualTo(Demand) : Demand.IsEmpty() && !Node.Line.IsEmpty());
        if (Path == EPath::Debt) continue;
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
            const auto *Standing = Player->GetReputation();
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
            MythicTestIdentity::SetStanding(*Server.Living, Player->GetPersistentEntityId(), Server.Command, Policy.FindRecruitWord()->From);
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicAssaultLawContextTest, "Mythic.Combat.Incident.LawFollowsContext",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicAssaultLawContextTest::RunTest(const FString &) {
    FAssaultLawFixture Server;
    if (!Server.Open(*this)) return false;
    const auto &Duty = Server.Patrol->FactionAuthorization;
    for (const auto &Rule : UMythicRelationsAndLawSettings::Get().FactionLawRules) {
        TestTrue(TEXT("the authored action and ruling faction exist"),
            Rule.Action.IsValid() && Server.Factions->FindFactionId(Rule.JusticeFaction).IsValid());
    }
    if (!TestFalse(TEXT("the patrol grants mission actions"), Duty.MissionActions.IsEmpty())) return false;
    const auto NamedId = Server.Resident(Server.Opponent, Duty.TargetRole);
    const auto OtherId = Server.Resident(Server.Opponent, Duty.TargetRole);
    if (!TestTrue(TEXT("two Mass opponents hold the target role"),
        NamedId.IsValid() && OtherId.IsValid() && NamedId != OtherId && Duty.TargetRole.IsValid())) return false;
    const auto AssaultTag = FGameplayTag::RequestGameplayTag(TEXT("Crime.Assault"));
    const auto MurderTag = FGameplayTag::RequestGameplayTag(TEXT("Crime.Murder"));
    FMythicFactionLawContext Input;
    Input.ActionTag = TAG_LIVINGWORLD_ACTION_VIOLENCE_ATTACK;
    Input.Culprit = Server.Player->GetPersistentEntityId();
    Input.SubjectEntityId = OtherId;
    Input.TargetFaction = Server.Opponent;
    Input.TargetRole = Duty.TargetRole;
    Input.TerritorialFaction = Server.Command;
    Input.Disposition = EMythicViolenceDisposition::Unlawful;
    const auto Judge = [&] { return Server.Law->Evaluate(Input); };
    const auto IsAllowed = [](const FMythicFactionLawRuling &Ruling) {
        return Ruling.bMatchedAuthoredRule && Ruling.Verdict == EMythicFactionLawVerdict::Allow;
    };
    TestEqual(TEXT("the local charge is assault"), Judge().Territory.Crime, AssaultTag);
    Input.Disposition = EMythicViolenceDisposition::DefenseOfOthers;
    Input.ActionFacts.AddTag(TAG_LAW_TARGET_PUBLIC_THREAT);
    TestTrue(TEXT("a public threat activates the shipped defense rule"), IsAllowed(Judge().Territory));
    Input.ActionTag = TAG_LIVINGWORLD_ACTION_VIOLENCE_KILL;
    TestTrue(TEXT("and it covers a kill"), IsAllowed(Judge().Territory));
    Input.ActionTag = TAG_LIVINGWORLD_ACTION_VIOLENCE_ATTACK;
    Input.ActionFacts.Reset();
    Input.Disposition = EMythicViolenceDisposition::SelfDefense;
    TestTrue(TEXT("self-defense is no crime"), !Judge().IsCrime());
    Input.Disposition = EMythicViolenceDisposition::Unlawful;
    TestEqual(TEXT("without the threat the local charge is back"), Judge().Territory.Crime, AssaultTag);

    auto *ASC = Server.Player->GetCombatComponent();
    const auto Role = FGameplayTag::RequestGameplayTag(TEXT("Law.Actor.Role"));
    UMythicTagComponent::Add(*ASC, FGameplayTagContainer(Role));
    TestTrue(TEXT("a role held by the player reaches law"), Judge().Territory.Facts.HasTagExact(Role));
    UMythicTagComponent::Remove(*ASC, FGameplayTagContainer(Role));
    TestFalse(TEXT("a removed role stops applying"), Judge().Territory.Facts.HasTagExact(Role));
    auto *Story = Server.Player->GetNarrativeState();
    const auto Found = FGameplayTag::RequestGameplayTag(TEXT("Story.Deserter.Found"));
    Story->ServerSetStoryTag(Found);
    TestTrue(TEXT("what happened in the story reaches law"), Judge().Territory.Facts.HasTagExact(Found));
    Story->ServerClearStoryTag(Found);
    TestFalse(TEXT("and leaves it again"), Judge().Territory.Facts.HasTagExact(Found));

    if (!TestTrue(TEXT("a live guard issues a named service order"),
                  Server.Law->IssuePlayerServiceOrder(Server.Issuer, Server.Player, Duty.TargetFaction,
                                                      Duty.ServiceKind, Duty.DurationSeconds, NamedId))) return false;
    TestFalse(TEXT("the other soldier is outside that order"), Judge().bServiceTargetInScope);
    Input.SubjectEntityId = NamedId;
    TestTrue(TEXT("the named one is what the order is about"), Judge().bAuthorizedDesignatedTarget);
    TestTrue(TEXT("revoking the order ends its authority"), Server.Law->RevokePlayerServiceOrder(Server.Issuer, Server.Player)
             && !Judge().Command.Faction.IsValid());

    if (!TestTrue(TEXT("the real patrol grants the player's mission and service"),
                  Server.Player->GetQuestJournal()->StartQuestFromDialogue(Server.Patrol, Server.Issuer)
                  && Server.Law->HasQuestAuthorization(Server.Player, *Server.Patrol))) return false;
    Input.TerritorialFaction = Server.Opponent;
    for (const auto &Subject : {NamedId, OtherId}) {
        Input.SubjectEntityId = Subject;
        const auto Decision = Judge();
        TestTrue(TEXT("command can permit the fight while the local charge remains"),
            IsAllowed(Decision.Command) && Decision.Territory.Crime == AssaultTag);
    }
    Input.ActionTag = TAG_LIVINGWORLD_ACTION_VIOLENCE_KILL;
    const auto Kill = Judge();
    TestTrue(TEXT("a kill is murder to the land and allowed by command"), Kill.Territory.Crime == MurderTag && IsAllowed(Kill.Command));
    Server.Clock->Restore(Server.Clock->GetWorldTime() + Duty.DurationSeconds, true);
    const auto Late = Judge();
    TestTrue(TEXT("the deadline ends service and mission"),
        !Late.Command.Faction.IsValid() && Late.ServiceKind == EMythicFactionServiceKind::None);
    return true;
}

namespace {
void KillPatrolTargets(FAutomationTestBase &Test, FAssaultLawFixture &Server) {
    auto *Journal = Server.Player->GetQuestJournal();
    auto *Source = Server.Player->GetCombatComponent();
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
        if (!Damage.Capture(MythicWeaponDamage::GetApplicationEffectClass().GetDefaultObject(), *Source, {})) return false;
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
