#include "Misc/AutomationTest.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/Combat/MythicAbilityWindowTestFixture.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "GAS/MythicCombatComponent.h"
#include "Settings/MythicCombatSettings.h"
#include "GameModes/MythicTags_Session.h"
#include "Tests/Combat/MythicSessionRulesTestGameState.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicAbilityQueryLimitTest, "Mythic.Arch.Combat.AbilityQueryBounds",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMythicAbilityQueryLimitTest::RunTest(const FString &) {
    const auto &Bounds = GetDefault<UMythicCombatSettings>()->AbilityQueries;
    TestTrue(TEXT("the shipped ability radius has finite positive limits"),
             FMath::IsFinite(Bounds.Radius.Min) && FMath::IsFinite(Bounds.Radius.Max)
             && Bounds.Radius.Min > 0.f && Bounds.Radius.Min <= Bounds.Radius.Max);
    TestTrue(TEXT("the committed origin can reach the query"),
             FMath::IsFinite(Bounds.Reach) && Bounds.Reach >= Bounds.Radius.Max);
    TestEqual(TEXT("A new query reaches every eligible target"), FMythicAbilityQuery().MaxTargets, 0);
    TestTrue(TEXT("party aim uses degrees"), FMath::IsWithinInclusive(Bounds.PartyAngle, 0.f, 360.f));
    TestEqual(TEXT("small positive radii have a lower bound"), Bounds.ClampRadius(0.f), Bounds.Radius.Min);
    TestEqual(TEXT("a build cannot exceed the area budget"), Bounds.ClampRadius(Bounds.Reach), Bounds.Radius.Max);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicAbilityTargetIntentTest,"Mythic.Combat.Abilities.TargetIntent",
    EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FMythicAbilityTargetIntentTest::RunTest(const FString&) {
    auto* Game=NewObject<UGameInstance>(GEngine); Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    auto* World=Game->GetWorld();
    // Two party-less players are hostile only under the live PvP rule, so the world carries a real rule table.
    if (!TestNotNull(TEXT("the session-rules GameState installs"),MythicSessionFixture::Install(World))) return false;
    TestTrue(TEXT("PvP turns on"),MythicSessionFixture::SetRule(World,SESSION_RULE_PVP,1));
    auto MakePlayer=[&]() {
        auto* Player=World->SpawnActor<AMythicPlayerState>(); InitializeAbilityTestPlayer(Player);
        return InitializeAbilityTestAvatar(Player);
    };
    auto* Source=MakePlayer(); auto* Near=MakePlayer(); auto* Far=MakePlayer();
    if (!TestTrue(TEXT("three production avatars initialize"),Source && Near && Far)) return false;
    Source->SetActorLocation(FVector(0,0,200));
    FVector Eye; FRotator EyeRotation; Source->GetActorEyesViewPoint(Eye,EyeRotation);
    Near->SetActorLocation(Eye+FVector(500,45,0)); Far->SetActorLocation(Eye+FVector(800,0,0));
    for (auto* Pawn:{Near,Far}) {
        Pawn->GetCapsuleComponent()->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
        Pawn->GetCapsuleComponent()->SetCollisionObjectType(ECC_Pawn);
        Pawn->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Visibility,ECR_Block);
        Pawn->GetCapsuleComponent()->SetCapsuleRadius(34);
    }
    Source->GetController()->SetControlRotation(FRotator::ZeroRotator);
    auto* Player=Source->GetPlayerState<AMythicPlayerState>();
    auto* ASC=Player->GetCombatComponent(); auto* Skills=Player->GetSkillComponent();
    auto *Vitals = FillAbilityTestStamina(*ASC, 100.f);
    if (!Vitals) return false;
    auto* Definition=MakeAbilityWindowTestDefinition(Game,FGameplayTag::RequestGameplayTag(TEXT("Cooldown.Ability.Winterbite")));
    Definition->ReusePolicy=EMythicAbilityReusePolicy::NoTimedCooldown;
    RegisterAbilityTestDefinition(Skills,Definition,true,false); Skills->ServerEquipSkill(0,Definition);
    auto *Window = Skills->GetWindow(0);
    if (!TestNotNull(TEXT("production window exists"),Window)) return false;
    Window->InitialIntent=EMythicAbilityIntent::Hostile; Window->IntentRange=1200;
    Skills->PressSkill(0);
    TestTrue(TEXT("far on-ray target commits"),Window->IsWindowAuthority());
    TestTrue(TEXT("far pointed-at enemy wins over nearer enemy in the old broad cone"),Window->GetWindowTarget()==Far);
    FMythicAbilityQuery Query;
    Query.Radius = Window->IntentRange;
    Query.bRequireLOS = false;
    const auto Select = [&] { return Window->QueryAbilityTargets(Query, Source->GetActorLocation(), Source->GetActorForwardVector()); };
    const TArray<AActor *> Ordered{Near, Far};
    Query.MaxTargets = -1;
    TestTrue(TEXT("An invalid limit refuses the search"), Select().IsEmpty());
    Query.MaxTargets = 0;
    TestTrue(TEXT("No limit keeps both recipients"), Select() == Ordered);
    Query.MaxTargets = Ordered.Num();
    TestTrue(TEXT("visible candidates sort by distance and appear once"), Select() == Ordered);

    const FVector FarPosition = Far->GetActorLocation();
    const FVector NearPosition = Near->GetActorLocation();
    Far->SetActorLocation(FVector(NearPosition.X, -NearPosition.Y, NearPosition.Z));
    const auto Tied = Select();
    TestTrue(TEXT("lexical actor names break exact distance ties"),
             Tied.Num() == Ordered.Num() && Tied[0]->GetFName().LexicalLess(Tied[1]->GetFName()));
    Far->SetActorLocation(FarPosition);

    auto *FarASC = Far->GetPlayerState<AMythicPlayerState>()->GetCombatComponent();
    const float Before = FarASC->GetHealth();
    UMythicCombatComponent::SeedHealth(*FarASC, Before * 0.5f);
    Query.bLowestHealthFirst = true;
    Query.MaxTargets = 1;
    const auto Wounded = Select();
    TestTrue(TEXT("the wounded target outranks a nearer target"), Wounded.Num() == 1 && Wounded[0] == Far);

    Near->SetActorLocation(Eye+FVector(350,160,0));

    auto* Wall=World->SpawnActor<AActor>(); auto* Block=NewObject<UBoxComponent>(Wall);
    Wall->SetRootComponent(Block); Wall->AddInstanceComponent(Block);
    Block->SetBoxExtent(FVector(20,1000,500)); Block->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    Block->SetCollisionObjectType(ECC_WorldStatic); Block->SetCollisionResponseToAllChannels(ECR_Ignore);
    Block->SetCollisionResponseToChannel(ECC_Visibility,ECR_Block); Block->RegisterComponent();
    Wall->SetActorLocation(FVector(400,0,200));
    Query.bRequireLOS = true;
    const auto Visible = Select();
    TestTrue(TEXT("an occluded target cannot displace the visible recipient"), Visible.Num() == 1 && Visible[0] == Near);
    UMythicCombatComponent::SeedHealth(*FarASC, Before);
    Window->EndAbilityWindow(EMythicAbilityWindowEnd::Cancelled);
    const float Stamina=Vitals->GetCurrentStamina();
    const int32 Uses=Skills->GetSkillUses(Definition);
    TArray<EMythicSkillRefusal> Responses;
    const auto Listener = Skills->OnLocalSkillPress.AddLambda([&](int32, const UMythicSkillDefinition *, EMythicSkillRefusal Reason) {
        Responses.Add(Reason);
    });
    ON_SCOPE_EXIT { Skills->OnLocalSkillPress.Remove(Listener); };
    Skills->PressSkill(0);
    TestFalse(TEXT("wall blocks both exact ray and assisted target"),Window->IsWindowAuthority());
    TestTrue(TEXT("A wall returns one target refusal without leaking the actor"),
        Responses.Num() == 1 && Responses[0] == EMythicSkillRefusal::NoTarget);
    TestEqual(TEXT("wall rejection pays no stamina"),Vitals->GetCurrentStamina(),Stamina);
    TestEqual(TEXT("wall rejection grants no practice"),Skills->GetSkillUses(Definition),Uses);
    Wall->Destroy();

    // Just outside the collision capsule but within the small authored assist cone.
    Far->SetActorLocation(Eye+FVector(800,70,0));
    Skills->PressSkill(0);
    TestFalse(TEXT("assistance never pulls toward a player"),Window->IsWindowAuthority());
    Far->SetActorLocation(Eye+FVector(800,300,0));
    Skills->PressSkill(0);
    TestFalse(TEXT("broad off-reticle cone no longer silently acquires a target"),Window->IsWindowAuthority());
    return true;
}
#endif
