#include "Misc/AutomationTest.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/Combat/MythicAbilityWindowTestFixture.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAbilityCooldownDisplayTest,"Mythic.Combat.Abilities.CooldownDisplay",
    EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FAbilityCooldownDisplayTest::RunTest(const FString&) {
    auto* Game=NewObject<UGameInstance>(GEngine); Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    auto *Player = Game->GetWorld()->SpawnActor<AMythicPlayerState>();
    InitializeAbilityTestPlayer(Player);
    auto *Skills = Player->GetSkillComponent();
    auto* Definition=MakeAbilityWindowTestDefinition(Game,FGameplayTag::RequestGameplayTag(TEXT("Cooldown.Ability.CinderLash")));
    RegisterAbilityTestDefinition(Skills,Definition,true,false);
    if (!TestTrue(TEXT("A skill starts its own cooldown"), Skills->StartCooldown(Definition, 100.f))) return false;
    TestFalse(TEXT("The cooldown never adds a GAS effect"),
        Player->GetAbilitySystemComponent()->HasMatchingGameplayTag(Definition->CooldownTag));

    auto Saved = Skills->CaptureAbilityCooldowns();
    if (!TestEqual(TEXT("One deadline saved"), Saved.Num(), 1)) return false;
    Saved[0].SavedAtUtc -= FTimespan::FromSeconds(95);
    auto *Other = Game->GetWorld()->SpawnActor<AMythicPlayerState>();
    auto *Loaded = Other->GetSkillComponent();
    Loaded->RestoreAbilityCooldowns(Saved);
    const float Left = Loaded->GetCooldownRemaining(Definition);
    TestTrue(TEXT("Time offline counts against the cooldown"), Left > 4.f && Left <= 5.f);
    TestEqual(TEXT("The HUD sweep keeps the paid duration"), Loaded->GetCooldown(Definition).GetDuration(), FTimespan::FromSeconds(100));
    TestTrue(TEXT("A new longer deadline replaces the old one"), Loaded->StartCooldown(Definition, 20.f));
    Loaded->RestoreAbilityCooldowns(Saved);
    TestEqual(TEXT("A stale restore cannot shorten or restart the sweep"),
        Loaded->GetCooldown(Definition).GetDuration(), FTimespan::FromSeconds(20));

    Saved[0].SavedAtUtc -= FTimespan::FromSeconds(5);
    auto *Expired = Game->GetWorld()->SpawnActor<AMythicPlayerState>()->GetSkillComponent();
    Expired->RestoreAbilityCooldowns(Saved);
    TestTrue(TEXT("Expired cooldowns stay out of the next save"), Expired->CaptureAbilityCooldowns().IsEmpty());
    Definition->ReusePolicy = EMythicAbilityReusePolicy::NoTimedCooldown;
    return TestEqual(TEXT("No timer means no sweep"), Loaded->GetCooldown(Definition).GetDuration(), FTimespan::Zero());
}
#endif
