#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/Cognition/CognitiveTypes.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/BoxComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/WorldActions/MythicWorldActions.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Processors/MythicNpcFightProcessor.h"
#include "Mass/Processors/WitnessPerceptionProcessor.h"
#include "MassCommonFragments.h"
#include "MassEntitySubsystem.h"
#include "MassEntityView.h"
#include "MassExecutor.h"
#include "MassNavigationFragments.h"
#include "MassProcessingContext.h"
#include "MassNavigationProcessors.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerState.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "Tests/LivingWorld/MythicViewerWorld.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Influence/MythicInfluence.h"
#include "World/LivingWorld/Dialogue/DialogueSelector.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/LivingWorld/Senses/MythicEyes.h"
#include "World/LivingWorld/Senses/MythicSenses.h"
#include "World/LivingWorld/Senses/MythicSightLines.h"
#include "World/LivingWorld/Senses/MythicSigns.h"
#include "World/LivingWorld/Senses/MythicTags_Senses.h"
#include "World/LivingWorld/Social/MythicNpcMinds.h"

namespace {
constexpr float SmokeRadius = 300.f;

/** How far somebody with these senses can see a standing person in this air. */
float FindReach(const FMythicSenses& Senses, const FMythicAir& Air, const FMythicPresence& Other = {}) {
    FMythicViewpoint View;
    View.Sight = 2000.f;
    View.Senses = &Senses;
    View.Clarity = Senses.ReadClarity(Air.Light, Air.Haze);
    auto Lit = Other;
    Lit.ReadLight(Air, FVector(1000., 0., 0.), false);
    return FMythicSightCheck::Make(View, FVector(1000., 0., 0.), Lit, Air).GetReach();
}

TSharedRef<const FMythicInfluenceField> MakeSmoke() {
    FMythicInfluenceRule Rule;
    Rule.Hides = .1f;
    auto Field = MakeShared<FMythicInfluenceField>();
    TArray<FMythicInfluenceField::FArea> Clouds;
    Clouds.Add({1, FVector(500., 0., 0.), SmokeRadius, 1.f});
    Field->Layers.Add(TAG_Sign, MakeShared<const FMythicInfluenceField::FLayer>(Rule, MoveTemp(Clouds)));
    return Field;
}

/** One guard, one player and the steps that a server takes for them. */
struct FSneakStudy {
    explicit FSneakStudy(FViewerWorld& Fixture)
        : World(*Fixture.Game->GetWorld()), Living(*World.GetSubsystemChecked<UMythicLivingWorldSubsystem>()),
          Manager(World.GetSubsystemChecked<UMassEntitySubsystem>()->GetMutableEntityManager()),
          Clock(*World.GetSubsystemChecked<UMythicClockSubsystem>()),
          Pawn(*CastChecked<ACharacter>(Fixture.Viewers[0]->GetPawn())),
          PlayerId(Fixture.Viewers[0]->GetPlayerState<AMythicPlayerState>()->GetPersistentEntityId()),
          Fights(NewObject<UMythicNpcFightProcessor>(&World)), Witnesses(NewObject<UMythicWitnessPerceptionProcessor>(&World)),
          Grid(NewObject<UMassNavigationObstacleGridProcessor>(&World)) {
        for (UMassProcessor* Step : {static_cast<UMassProcessor*>(Fights.Get()), static_cast<UMassProcessor*>(Witnesses.Get()), static_cast<UMassProcessor*>(Grid.Get())}) {
            Step->CallInitialize(&World, Manager.AsShared());
        }
    }

    void SetHour(float Hour) const {
        Clock.SetTimespan(FTimespan::FromDays(Clock.GetTimespan().GetDays() + 1) + FTimespan::FromHours(Hour));
    }

    /** A guard this far in front of the player, who looks at them or away from them. */
    bool PlaceGuard(double Distance, bool bLooksAtPlayer) {
        if (Guard.IsSet()) Manager.DestroyEntity(Guard);
        Guard = MythicTestIdentity::SpawnNpc(Living, MythicTestIdentity::GuardRole(), MythicTestIdentity::CivicFaction(Living),
            Pawn.GetActorLocation() + FVector(Distance, 0., 0.));
        if (!Guard.IsSet()) return false;
        GuardId = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Guard).GetEntityId();
        const FVector Facing(bLooksAtPlayer ? -1. : 1., 0., 0.);
        Manager.GetFragmentDataChecked<FTransformFragment>(Guard).GetMutableTransform().SetRotation(Facing.ToOrientationQuat());
        Run(*Grid);
        return true;
    }

    void Run(UMassProcessor& Step) const {
        UE::Mass::FProcessingContext Context(Manager.AsShared(), .25f);
        UE::Mass::Executor::Run(Step, Context);
        Manager.FlushCommands();
    }

    /** The guard looks around, chooses what matters and acts on it. */
    void Decide() const {
        Clock.Restore(Clock.GetWorldTime() + 3.);
        for (int32 Update = 0; Update < 3; ++Update) Run(*Fights);
    }

    void Walk(float Speed, bool bCrouched) const {
        Pawn.SetIsCrouched(bCrouched);
        Pawn.GetCharacterMovement()->Velocity = FVector(Speed, 0., 0.);
    }

    TArray<FGameplayTag> FindSigns() const {
        TArray<FGameplayTag> Found;
        Living.GetSigns()->VisitFor(GuardId, [&Found](const FMythicEntityId&, const FMythicSign& Row) { Found.Add(Row.What); });
        return Found;
    }

    bool IsFighting() const { return Manager.GetFragmentDataChecked<FMythicNpcFightFragment>(Guard).Opponent == PlayerId; }

    EMythicSight Judge() const {
        const auto Air = FMythicAir::Read(World);
        const auto Row = FMassEntityView::TryMakeView(Manager, Guard);
        const auto View = FMythicEyes::Of(Living, Row, GuardId, Clock.GetWorldTime(), Air);
        const auto Face = FMythicEyes::FindFace(World, PlayerId);
        return View && Face ? FMythicSightCheck::Make(*View, *Face, FMythicEyes::FindPresence(World, PlayerId, Air), Air).Judge() : EMythicSight::Missed;
    }

    /** Whether the guard can tell others that the player stole something just now. */
    bool ReportsTheft() const {
        FMythicActionEvent Act;
        Act.ActionTag = TAG_LIVINGWORLD_ACTION_THEFT_STEAL;
        Act.Perpetrator = &Pawn;
        Act.PerpetratorId = PlayerId;
        Act.VictimFactionOverride = MythicTestIdentity::CivicFaction(Living);
        Act.IncidentLocation = Pawn.GetPawnViewLocation();
        Act.IncidentId = FGuid::NewGuid();
        World.GetSubsystemChecked<UMythicActionEventSubsystem>()->SubmitAction(Act);
        Run(*Witnesses);
        FMythicNpcTestWorld::FinishSightLines(World);
        Run(*Witnesses);
        const auto* Mind = Living.GetMinds()->Find(GuardId);
        return Mind && Mind->Beliefs.ContainsByPredicate([this](const auto& Belief) { return Belief.Culprit == PlayerId; });
    }

    UWorld& World;
    UMythicLivingWorldSubsystem& Living;
    FMassEntityManager& Manager;
    UMythicClockSubsystem& Clock;
    ACharacter& Pawn;
    const FMythicEntityId PlayerId;
    TStrongObjectPtr<UMythicNpcFightProcessor> Fights;
    TStrongObjectPtr<UMythicWitnessPerceptionProcessor> Witnesses;
    TStrongObjectPtr<UMassNavigationObstacleGridProcessor> Grid;
    FMassEntityHandle Guard;
    FMythicEntityId GuardId;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSensesRuleTest, "Mythic.LivingWorld.Senses.OneRule",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSensesRuleTest::RunTest(const FString&) {
#if WITH_EDITOR
    TArray<FString> Problems;
    FMythicSensesConfig::Get().FindProblems(Problems);
    for (const auto& Problem : Problems) AddError(Problem);
#endif

    FMythicAir Day, Night, Storm, Smoke;
    Night.Light = 0.f;
    Storm.Haze = 1.f;
    Smoke.Influences = MakeSmoke();
    const auto Check = [&](const FMythicSenses& Senses, const FString& Who) {
        const float Usual = FindReach(Senses, Day);
        TestEqual(*FString::Printf(TEXT("%s sees all the way by day"), *Who), Usual, 2000.f, 1.f);
        TestTrue(*FString::Printf(TEXT("%s sees less far at night"), *Who), FindReach(Senses, Night) < Usual);
        TestTrue(*FString::Printf(TEXT("%s sees less far in bad weather"), *Who), FindReach(Senses, Storm) < Usual);
        TestTrue(*FString::Printf(TEXT("%s sees less far through smoke"), *Who), FindReach(Senses, Smoke) < Usual);
    };
    for (const auto& Job : MythicNpcSpawner::GetRoles().Assignments) Check(Job.Senses, Job.Assignment.ToString());
    for (const auto& Kind : MythicNpcSpawner::GetKinds().Definitions) Check(Kind->Body.Senses, Kind->Profile.KindTag.ToString());

    const auto& Rules = FMythicSensesConfig::Get();
    FMythicPresence Sneak, Cloaked;
    Sneak.Move(300.f, true, 0.f, 0.f);
    Cloaked.Move(300.f, true, .25f, 0.f);
    TestTrue(TEXT("crouching hides somebody"), FindReach(Rules.Ordinary, Day, Sneak) < 2000.f);
    TestTrue(TEXT("Concealment hides them better"), FindReach(Rules.Ordinary, Day, Cloaked) < FindReach(Rules.Ordinary, Day, Sneak));
    FMythicPresence Walk, Sprint, Loud;
    Walk.Move(200.f, false, 0.f, 0.f);
    Sprint.Move(900.f, false, 0.f, 0.f);
    Loud.Move(900.f, false, 0.f, .5f);
    TestTrue(TEXT("a sprint is louder than a walk, and crouching is silent"), Sprint.Steps > Walk.Steps && Walk.Steps > 0.f && Sneak.Steps == 0.f);
    TestTrue(TEXT("Noise carries steps farther"), Loud.Steps > Sprint.Steps);

    FMythicViewpoint Ahead;
    Ahead.Sight = 1000.f;
    Ahead.Senses = &Rules.Ordinary;
    Ahead.Cosine = 0.;
    const auto Judge = [&](const FVector& Place, const FMythicPresence& Other) { return FMythicSightCheck::Make(Ahead, Place, Other, Day).Judge(); };
    TestEqual(TEXT("nobody sees what is behind them"), Judge(FVector(-100., 0., 0.), {}), EMythicSight::Missed);
    TestEqual(TEXT("somebody in front is seen"), Judge(FVector(900., 0., 0.), {}), EMythicSight::Seen);
    const double Edge = 1000. * Rules.CrouchedShare;
    TestEqual(TEXT("a sneak is seen up close"), Judge(FVector(Edge * .9, 0., 0.), Sneak), EMythicSight::Seen);
    TestEqual(TEXT("half seen a little farther away"), Judge(FVector(Edge * 1.1, 0., 0.), Sneak), EMythicSight::Glimpsed);
    TestEqual(TEXT("and missed beyond that"), Judge(FVector(Edge * Rules.GlimpseFactor * 1.1, 0., 0.), Sneak), EMythicSight::Missed);

    FMythicPresence Torch;
    Torch.ReadLight(Night, FVector::ZeroVector, true);
    TestEqual(TEXT("whoever burns stands in daylight"), Torch.Light, 1.f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicActionNoiseTest, "Mythic.LivingWorld.Senses.NoisesOfActions",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicActionNoiseTest::RunTest(const FString&) {
    TArray<FAssetData> Assets;
    FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get().GetAssetsByClass(
        UMythicContextActionDefinition::StaticClass()->GetClassPathName(), Assets, true);
    int32 Loud = 0;
    for (const auto& Asset : Assets) {
        const auto* Action = Cast<UMythicContextActionDefinition>(Asset.GetAsset());
        if (!Action || !Action->Noise.IsValid()) continue;
        ++Loud;
        const auto* Rule = FMythicSensesConfig::Get().FindSign(Action->Noise);
        TestTrue(*FString::Printf(TEXT("somebody can hear %s"), *Asset.AssetName.ToString()), Rule && Rule->Reach > 0.f);
    }
    TestTrue(TEXT("some actions make a noise"), Loud > 0);
    return true;
}

DEFINE_LATENT_AUTOMATION_COMMAND_TWO_PARAMETER(FCheckSneaking, TSharedPtr<FViewerWorld>, Fixture, FAutomationTestBase*, Test);

bool FCheckSneaking::Update() {
    if (Fixture->Created == GFrameCounter) return false;
    FSneakStudy Study(*Fixture);
    const auto& Rules = FMythicSensesConfig::Get();
    Study.SetHour(12.f);
    const double Close = Rules.ReadStepNoise(900.f) * .6;
    if (!Test->TestTrue(TEXT("a guard with their back to the player"), Study.PlaceGuard(Close, false))) return true;
    Study.Walk(200.f, true);
    Study.Decide();
    Test->TestTrue(TEXT("a crouched walk behind a guard goes unheard"), Study.FindSigns().IsEmpty());
    Study.Walk(900.f, false);
    Study.Decide();
    Test->TestTrue(TEXT("a sprint is heard"), Study.FindSigns().Contains(TAG_Sign_Noise_Step));
    Test->TestTrue(TEXT("the guard stops for it"),
        Study.Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Study.Guard).IsWatching(Study.Clock.GetWorldTime()));
    const FVector Looks = Study.Manager.GetFragmentDataChecked<FMassMoveTargetFragment>(Study.Guard).Forward;
    Test->TestTrue(TEXT("and turns to it"), Looks.X < -.9);

    TArray<FMythicWorldActionOffer> Offers;
    Study.Living.GetSigns()->VisitFor(Study.GuardId, [&](const FMythicEntityId& Sign, const FMythicSign&) {
        Study.Living.GetWorldActions()->Gather(Study.GuardId, Sign, Offers);
    });
    Test->TestTrue(TEXT("and can go and see like anybody can do anything else"), Offers.Num() == 1 && Offers[0].Effect.Urgency > 0.f);

    if (!Study.PlaceGuard(Close, false)) return true;
    Study.Walk(0.f, true);
    const FVector Aside = Study.Pawn.GetActorLocation() + FVector(Close, 1000., 0.);
    Study.Living.GetSigns()->MakeNoise(MythicTestIdentity::MakePerson(7), TAG_Sign_Noise_Fight, Aside);
    Study.Decide();
    const auto& Turned = Study.Manager.GetFragmentDataChecked<FMassMoveTargetFragment>(Study.Guard).Forward;
    Test->TestTrue(TEXT("a noise somewhere else draws them away from a sneaking player"),
        Study.FindSigns() == TArray<FGameplayTag>{TAG_Sign_Noise_Fight} && Turned.Y > .9);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSneakingTest, "Mythic.LivingWorld.Senses.Sneaking",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSneakingTest::RunTest(const FString&) {
    auto Fixture = MakeShared<FViewerWorld>();
    if (!Fixture->Start(*this, 1, 0.)) return false;
    ADD_LATENT_AUTOMATION_COMMAND(FCheckSneaking(Fixture, this));
    return true;
}

DEFINE_LATENT_AUTOMATION_COMMAND_TWO_PARAMETER(FCheckAgreement, TSharedPtr<FViewerWorld>, Fixture, FAutomationTestBase*, Test);

bool FCheckAgreement::Update() {
    if (Fixture->Created == GFrameCounter) return false;
    FSneakStudy Study(*Fixture);
    MythicTestIdentity::MakeEnemy(Study.Living, Study.PlayerId, MythicTestIdentity::CivicFaction(Study.Living));
    int32 Known = 0, Missed = 0;
    for (const float Hour : {12.f, 0.f}) {
        for (const bool bCrouched : {false, true}) {
            for (const double Distance : {300., 700., 1200., 2300., 2700.}) {
                Study.SetHour(Hour);
                Study.Walk(0.f, bCrouched);
                if (!Test->TestTrue(TEXT("a guard who looks at an enemy"), Study.PlaceGuard(Distance, true))) return true;
                const bool bSeen = Study.Judge() == EMythicSight::Seen;
                (bSeen ? Known : Missed)++;
                const bool bWitness = Study.ReportsTheft();
                Study.Decide();
                const auto Case = FString::Printf(TEXT("%.0f h, %s, %.0f m"), Hour, bCrouched ? TEXT("crouched") : TEXT("standing"), Distance / 100.);
                Test->TestEqual(*FString::Printf(TEXT("the witness goes by the rule at %s"), *Case), bWitness, bSeen);
                Test->TestEqual(*FString::Printf(TEXT("the fighter goes by the rule at %s"), *Case), Study.IsFighting(), bSeen);
            }
        }
    }
    Test->TestTrue(TEXT("the cases cover both answers"), Known > 3 && Missed > 3);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSensesAgreeTest, "Mythic.LivingWorld.Senses.WitnessAndFighterAgree",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSensesAgreeTest::RunTest(const FString&) {
    auto Fixture = MakeShared<FViewerWorld>();
    if (!Fixture->Start(*this, 1, 0.)) return false;
    ADD_LATENT_AUTOMATION_COMMAND(FCheckAgreement(Fixture, this));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSightLinesTest, "Mythic.LivingWorld.Senses.WallsAnswerLater",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSightLinesTest::RunTest(const FString&) {
    FMythicNpcTestWorld Fixture;
    if (!Fixture.Open(*this) || !Fixture.SpawnPlayer()) return false;
    const FVector Eye(0., 0., 5000.), Beyond(1000., 0., 5000.), Aside(0., 1000., 5000.);
    auto* Wall = NewObject<UBoxComponent>(Fixture.Player);
    Wall->SetBoxExtent(FVector(10., 200., 200.));
    Wall->SetCollisionProfileName(TEXT("BlockAll"));
    Wall->SetWorldLocation((Eye + Beyond) / 2.);
    Wall->RegisterComponentWithWorld(Fixture.World);
    FMythicSightLines Lines;
    const FCollisionQueryParams Query;
    const int32 Blocked = Lines.Add(*Fixture.World, Eye, Beyond, Query);
    const int32 Open = Lines.Add(*Fixture.World, Eye, Aside, Query);
    TestFalse(TEXT("nobody waits for the walls"), Lines.AreReady());
    Fixture.FinishSightLines(*Fixture.World);
    if (!TestTrue(TEXT("the answers are there a frame later"), Lines.AreReady())) return false;
    TestFalse(TEXT("a wall is in the way"), Lines.IsClear(Blocked));
    TestTrue(TEXT("nothing is in the way beside it"), Lines.IsClear(Open));
    Wall->DestroyComponent();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicDialogueMemoryTest, "Mythic.LivingWorld.Dialogue.Memory",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicDialogueMemoryTest::RunTest(const FString&) {
    const auto Player = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::PlayerCharacter, FGuid::NewGuid());
    const auto Civic = FGameplayTag::RequestGameplayTag(TEXT("Faction.AzrianRepublic"));
    TArray<FMythicDialogueTemplate> Lines;
    const auto AddLine = [&Lines](const TCHAR* Text, FGameplayTag Remembers, bool bAboutListener) {
        auto& Line = Lines.AddDefaulted_GetRef();
        Line.DialogueText = FText::FromString(Text);
        if (Remembers.IsValid()) Line.Remembers.AddTag(Remembers);
        Line.bAboutListener = bAboutListener;
    };
    AddLine(TEXT("usual"), {}, false);
    Lines.Last().RequiredRole = MythicTestIdentity::GuardRole();
    Lines.Last().RequiredFaction = Civic;
    AddLine(TEXT("body"), TAG_LIVINGWORLD_EVENT_BODY_FOUND, false);
    AddLine(TEXT("you"), TAG_LIVINGWORLD_ACTION_THEFT_STEAL, true);
    const auto Say = [&](TConstArrayView<FMythicBelief> Memories) {
        FMythicDialogueContext Context;
        Context.RoleTag = MythicTestIdentity::GuardRole();
        Context.FactionTag = Civic;
        Context.Memories = Memories;
        Context.Listener = Player;
        Context.Now = 10.;
        const auto Result = FMythicDialogueSelector::SelectTemplate(Lines, Context);
        return Result.IsValid() ? Result.Template->DialogueText.ToString() : FString();
    };
    TestEqual(TEXT("somebody who knows nothing says the usual"), Say({}), FString(TEXT("usual")));
    FMythicBelief Body, Theft;
    Body.EventTag = TAG_LIVINGWORLD_EVENT_BODY_FOUND;
    Theft.EventTag = TAG_LIVINGWORLD_ACTION_THEFT_STEAL;
    TestEqual(TEXT("a thief they did not see is not the listener"), Say(MakeArrayView(&Theft, 1)), FString(TEXT("usual")));
    TestEqual(TEXT("they talk about the body they found"), Say(MakeArrayView(&Body, 1)), FString(TEXT("body")));
    Theft.Culprit = Player;
    const FMythicBelief Both[] = {Body, Theft};
    TestEqual(TEXT("and first about what the listener did"), Say(Both), FString(TEXT("you")));
    return true;
}
#endif
