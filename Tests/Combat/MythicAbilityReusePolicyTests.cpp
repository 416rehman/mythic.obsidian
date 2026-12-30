#include "Misc/AutomationTest.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/Combat/MythicAbilityWindowTestFixture.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAbilityNoTimedCooldownTest,"Mythic.Combat.Abilities.NoTimedCooldown",EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FAbilityNoTimedCooldownTest::RunTest(const FString&) {
    auto* Game=NewObject<UGameInstance>(GEngine); Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    auto* Player=Game->GetWorld()->SpawnActor<AMythicPlayerState>(); InitializeAbilityTestPlayer(Player);
    if (!TestNotNull(TEXT("real local avatar initializes"),InitializeAbilityTestAvatar(Player))) return false;
    auto* Skills=Player->GetSkillComponent(); auto* ASC=Player->GetCombatComponent();
    auto *Vitals = FillAbilityTestStamina(*ASC, 100.f);
    if (!Vitals) return false;
    auto* Definition=MakeAbilityWindowTestDefinition(Game,FGameplayTag::RequestGameplayTag(TEXT("Cooldown.Ability.CinderLash")));
    Definition->ReusePolicy=EMythicAbilityReusePolicy::NoTimedCooldown;
    TArray<FText> Errors;
    TestFalse(TEXT("no-timed policy rejects contradictory authored cooldown data"),Definition->ValidateDefinition(Errors));
    Definition->CooldownSeconds=0; Definition->CooldownTag={};
    Errors.Reset(); TestTrue(TEXT("resource-gated definition requires no dummy cooldown effect or tag"),Definition->ValidateDefinition(Errors));
    RegisterAbilityTestDefinition(Skills,Definition,true,false); Skills->ServerEquipSkill(0,Definition);
    auto *Window = Skills->GetWindow(0);
    if (!TestNotNull(TEXT("production window exists"),Window)) return false;
    for (int32 I=0; I<2; ++I) {
        TestTrue(TEXT("next input can commit immediately after the prior activation ends"),Skills->PressSkill(0) && Window->IsWindowAuthority());
        TestEqual(TEXT("each activation still pays its ordinary stamina cost"),Vitals->GetCurrentStamina(),100.0f-10.0f*(I+1));
        TestEqual(TEXT("accepted uses remain independent of cooldown policy"),Skills->GetSkillUses(Definition),I+1);
        TestFalse(TEXT("no timed debt does not permit retriggering an active instance"),Skills->PressSkill(0));
        TestEqual(TEXT("active-instance rejection spends no additional stamina"),Vitals->GetCurrentStamina(),100.0f-10.0f*(I+1));
        TestEqual(TEXT("active-instance rejection awards no practice"),Skills->GetSkillUses(Definition),I+1);
        TestEqual(TEXT("no hidden minimum cooldown is synthesized"),Skills->GetCooldownRemaining(Definition),0.0f);
        TestTrue(TEXT("no timed debt is exported"),Skills->CaptureAbilityCooldowns().IsEmpty());
        Window->EndAbilityWindow(EMythicAbilityWindowEnd::Cancelled);
    }
    if (!Vitals->AdjustStamina(-Vitals->GetCurrentStamina())) return false;
    TestFalse(TEXT("ordinary resource cost still rejects activation"),Skills->PressSkill(0));
    TestEqual(TEXT("insufficient resources award no practice"),Skills->GetSkillUses(Definition),2);
    TestFalse(TEXT("insufficient resources open no window"),Window->IsWindowAuthority());
    TestFalse(TEXT("restoration cannot manufacture timed debt for this policy"),Skills->StartCooldown(Definition,12));
    // A stale save row can arrive before definitions validate. It must stop gating/exporting after policy resolution.
    FMythicAbilityCatalogTestAccess::BeginPending(Skills->GetCatalog(),{Definition});
    FMythicAbilityCooldownSave Debt; Debt.Source=FSoftObjectPath(Definition); Debt.RemainingSeconds=12;
    Skills->RestoreAbilityCooldowns({Debt});
    TestEqual(TEXT("unresolved saved debt is preserved while catalogue loading"),Skills->CaptureAbilityCooldowns().Num(),1);
    FMythicAbilityCatalogTestAccess::Complete(Skills->GetCatalog(),{});
    TestEqual(TEXT("a ready catalogue that rejects the definition does not erase its unresolved debt"),Skills->CaptureAbilityCooldowns().Num(),1);
    FMythicAbilityCatalogTestAccess::Complete(Skills->GetCatalog(),{Definition});
    TestEqual(TEXT("retired timed debt does not gate a no-timed definition"),Skills->GetCooldownRemaining(Definition),0.0f);
    TestTrue(TEXT("resolved no-timed policy retires stale debt on save"),Skills->CaptureAbilityCooldowns().IsEmpty());
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSkillPressTest, "Mythic.Combat.Abilities.PressIdentity",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMythicSkillPressTest::RunTest(const FString &) {
    auto *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    auto *Player = Game->GetWorld()->SpawnActor<AMythicPlayerState>();
    InitializeAbilityTestPlayer(Player);
    if (!InitializeAbilityTestAvatar(Player)) return false;
    auto *Skills = Player->GetSkillComponent();
    auto *Vitals = FillAbilityTestStamina(*Player->GetCombatComponent(), 100.f);
    if (!Vitals) return false;
    auto *Definition = MakeAbilityWindowTestDefinition(Game, {});
    Definition->ReusePolicy = EMythicAbilityReusePolicy::NoTimedCooldown;
    Definition->CooldownSeconds = 0;
    RegisterAbilityTestDefinition(Skills, Definition, true, false);
    Skills->ServerEquipSkill(0, Definition);
    if (!Skills->GetWindow(0)) return false;

    const uint32 First = Skills->GetEquippedSkills()[0].Binding;
    Skills->QueueSkill(0);
    Skills->ServerUnequipSkill(0);
    Skills->ServerEquipSkill(0, Definition);
    auto *Window = Skills->GetWindow(0);
    if (!TestNotNull(TEXT("Re-equipped skill has a window"), Window)) return false;
    const uint32 Second = Skills->GetEquippedSkills()[0].Binding;
    TestNotEqual(TEXT("Re-equipping the same skill renews the binding"), First, Second);
    Skills->ProcessSkillInput(false);
    Skills->QueueSkill(0);
    Skills->ReleaseSkill(0, true);
    Skills->ProcessSkillInput(false);
    FMythicAbilityIntentTargetData Intent;
    Skills->ServerPressSkill_Implementation(0, First, 1, 0, Intent);
    TestEqual(TEXT("Cancelled input and old bindings cannot start the new skill"), Skills->GetSkillUses(Definition), 0);

    Skills->ServerPressSkill_Implementation(0, Second, 1, 0, Intent);
    TestTrue(TEXT("The new binding accepts the same input number"), Window->IsWindowAuthority());
    Skills->ServerCancelSkill_Implementation(0, Second, 1);
    Skills->ServerPressSkill_Implementation(0, Second, 1, 0, Intent);
    TestFalse(TEXT("A repeated press cannot restart a cancelled cast"), Window->IsActive());
    Intent.MovementDirection = FVector::UpVector;
    Skills->ServerPressSkill_Implementation(0, Second, 2, 0, Intent);
    TestEqual(TEXT("The server rejects invalid movement without charging"), Vitals->GetCurrentStamina(), 90.f);
    Skills->ServerPressSkill_Implementation(0, Second, 3, 0, {});
    Skills->ServerCancelSkill_Implementation(0, Second, 1);
    int32 Replies = 0;
    const auto Listener = Skills->OnLocalSkillPress.AddLambda([&](int32, const UMythicSkillDefinition *, EMythicSkillRefusal) {
        ++Replies;
    });
    ON_SCOPE_EXIT { Skills->OnLocalSkillPress.Remove(Listener); };
    Skills->ClientFinishSkill_Implementation(0, First, 3, true, EMythicSkillRefusal::NoTarget);
    Skills->ClientFinishSkill_Implementation(0, Second, 1, true, EMythicSkillRefusal::NoTarget);
    TestEqual(TEXT("A refusal for a different binding or press never lights the new slot"), Replies, 0);
    TestTrue(TEXT("Delayed cancellation and completion cannot stop a later cast"), Window->IsWindowAuthority());
    TestEqual(TEXT("Only accepted presses count toward mastery"), Skills->GetSkillUses(Definition), 2);
    TestEqual(TEXT("Each accepted press pays once"), Vitals->GetCurrentStamina(), 80.f);
    Skills->HandlePawnSet(Player, nullptr, Player->GetPawn());
    TestFalse(TEXT("Losing the pawn stops the current cast"), Window->IsActive());
    Skills->ClientFinishSkill_Implementation(0, Second, 3, true, EMythicSkillRefusal::NoTarget);
    TestEqual(TEXT("Losing the pawn drops late replies"), Replies, 0);
    Skills->HandlePawnSet(Player, Player->GetPawn(), nullptr);
    Skills->ServerPressSkill_Implementation(0, Second, 4, 0, {});
    TestEqual(TEXT("A press from the previous body cannot spend on the new one"), Vitals->GetCurrentStamina(), 80.f);
    return true;
}
#endif
