#include "Misc/AutomationTest.h"
#include "GAS/MythicEventComponent.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/Combat/MythicAbilityWindowTestFixture.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "Itemization/Affixes/MythicAffixApplicationComponent.h"
#include "GAS/Abilities/MythicAbilityCost_Health.h"
#include "GAS/MythicTags_GAS.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAbilityActionAdmissionTest,"Mythic.Combat.Abilities.ActionAdmissionBeforePayment",EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FAbilityActionAdmissionTest::RunTest(const FString&) {
    auto* Game=NewObject<UGameInstance>(GEngine); Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    auto* Player=Game->GetWorld()->SpawnActor<AMythicPlayerState>(); InitializeAbilityTestPlayer(Player);
    if (!TestNotNull(TEXT("production player avatar initializes"),InitializeAbilityTestAvatar(Player))) return false;
    auto* Skills=Player->GetSkillComponent(); auto* ASC=Player->GetCombatComponent();
    auto* Affixes=Player->FindComponentByClass<UMythicAffixApplicationComponent>();
    if (!TestNotNull(TEXT("production player owns the equipment transaction component"),Affixes)) return false;
    auto *Vitals = FillAbilityTestStamina(*ASC, 100.f);
    if (!Vitals) return false;
    auto* Definition=MakeAbilityWindowTestDefinition(Game,FGameplayTag::RequestGameplayTag(TEXT("Cooldown.Ability.CinderLash")));
    RegisterAbilityTestDefinition(Skills,Definition,true,false); Skills->ServerEquipSkill(0,Definition);
    auto *Window = Skills->GetWindow(0);
    if (!TestNotNull(TEXT("native probe retains the production window implementation"),Window)) return false;
    int32 Begins=0;
    const auto Begin=UMythicEventComponent::On(*ASC, GAS_EVENT_SKILL_BEGIN).AddLambda([&](const FMythicEventData*) { ++Begins; });
    ON_SCOPE_EXIT { UMythicEventComponent::On(*ASC, GAS_EVENT_SKILL_BEGIN).Remove(Begin); };
    for (const bool bQuarantined:{false,true}) {
        TGuardValue<bool> Reconcile(Affixes->Equipped->bReconciling,!bQuarantined);
        TGuardValue<bool> Quarantine(Affixes->Equipped->bQuarantined,bQuarantined);
        Skills->PressSkill(0);
        TestFalse(TEXT("unsafe source capture ends the attempted cast"),Window->IsActive());
        TestEqual(TEXT("failed capture spends no stamina"),Vitals->GetCurrentStamina(),100.0f);
        TestEqual(TEXT("failed capture starts no cooldown"),Skills->GetCooldownRemaining(Definition),0.0f);
        TestEqual(TEXT("failed capture awards no practice"),Skills->GetSkillUses(Definition),0);
        TestEqual(TEXT("failed capture publishes no begin event"),Begins,0);
    }
    {
        TGuardValue<bool> CancelInValidation(CastChecked<UMythicAbilityWindowTestProbe>(Window)->bCancelDuringValidation,true);
        Skills->PressSkill(0);
        TestFalse(TEXT("validation callback can cancel before payment"),Window->IsActive());
        TestEqual(TEXT("cancelled validation pays no stamina"),Vitals->GetCurrentStamina(),100.0f);
        TestEqual(TEXT("cancelled validation starts no cooldown"),Skills->GetCooldownRemaining(Definition),0.0f);
        TestEqual(TEXT("cancelled validation awards no use"),Skills->GetSkillUses(Definition),0);
        TestEqual(TEXT("cancelled validation emits no begin"),Begins,0);
    }
    TArray<EMythicSkillRefusal> Feedback;
    const auto Listener = Skills->OnLocalSkillPress.AddLambda([&](int32 Slot, const UMythicSkillDefinition *Skill, EMythicSkillRefusal Reason) {
        TestTrue(TEXT("The reply identifies the actual slot and skill"), Slot == 0 && Skill == Definition);
        Feedback.Add(Reason);
    });
    ON_SCOPE_EXIT { Skills->OnLocalSkillPress.Remove(Listener); };
    Window->AdditionalCosts.Add(NewObject<UMythicAbilityCost_Stamina>(Window));
    if (!Vitals->AdjustStamina(-85.f)) return false;
    FGameplayTagContainer Failure;
    double Delay = 0.;
    TestFalse(TEXT("two ten-point requirements cannot each use the same fifteen stamina"),
              Window->CanStart(&Delay, &Failure));
    TestTrue(TEXT("the HUD receives the cost failure"), Failure.HasTagExact(NOTIFY_ABILITY_ACTIVATION_FAILED_COST));
    Skills->PressSkill(0);
    TestTrue(TEXT("An unfunded press reports stamina once"), Feedback.Num() == 1 && Feedback[0] == EMythicSkillRefusal::Stamina);
    TestFalse(TEXT("an unaffordable cast stays inactive"), Window->IsActive());
    TestEqual(TEXT("no part of the price was charged"), Vitals->GetCurrentStamina(), 15.f);
    TestEqual(TEXT("the rejected cast has no cooldown"), Skills->GetCooldownRemaining(Definition), 0.f);
    TestEqual(TEXT("the HUD waits for the entire price"), Delay,
              Vitals->SecondsUntilStaminaCostChanges(20.f));
    if (!Vitals->AdjustStamina(85.f)) return false;
    {
        TGuardValue<float> Windup(Window->WindupSeconds, 0.1f);
        TestTrue(TEXT("a funded skill can start its windup"), Skills->PressSkill(0));
        TestTrue(TEXT("the cast is waiting for release"), Window->IsAwaitingCommit());
        TestFalse(TEXT("A second tap during windup cannot replace the first cast"), Skills->PressSkill(0));
        for (const TCHAR *Node : {TEXT("K2_CommitAbility"), TEXT("K2_CommitAbilityCost"), TEXT("K2_CommitAbilityCooldown")}) {
            TestNull(TEXT("no Blueprint payment node can bypass the release"), Window->FindFunction(FName(Node)));
        }
        TestEqual(TEXT("windup reserves no stamina"), Vitals->GetCurrentStamina(), 100.f);
        if (!Vitals->TrySpendStamina(100.f)) return false;
        Game->GetWorld()->Tick(LEVELTICK_All, Window->WindupSeconds * 2.f);
        TestTrue(TEXT("Losing stamina in the windup corrects the initial response"),
            Feedback.Num() == 4 && Feedback[1] == EMythicSkillRefusal::None
            && Feedback[2] == EMythicSkillRefusal::AlreadyActive && Feedback[3] == EMythicSkillRefusal::Stamina);
        TestFalse(TEXT("the unfunded cast ends at release"), Window->IsActive());
        TestEqual(TEXT("the other action leaves this skill ready"), Skills->GetCooldownRemaining(Definition), 0.f);
        TestEqual(TEXT("a failed payment earns no practice"), Skills->GetSkillUses(Definition), 0);
        TestEqual(TEXT("a failed payment never opens a hit window"), Begins, 0);
        if (!Vitals->AdjustStamina(100.f)) return false;
    }
    auto *HealthCost = NewObject<UMythicAbilityCost_Health>(Window);
    Window->AdditionalCosts.Add(HealthCost);
    Vitals->ServerSetHealthFraction(1.f);
    const float Expected = Vitals->GetHealth() - Vitals->GetMaxHealth() * HealthCost->MaxHealthFraction;
    if (!TestTrue(TEXT("the test price must leave the caster alive"), Expected > 0.f && Expected < Vitals->GetHealth())) return false;
    int32 Payments = 0;
    const auto OnDamage = UMythicEventComponent::On(*ASC, GAS_EVENT_DMG_RECEIVED).AddLambda([&](const FMythicEventData *Event) {
        if (!Event->InstigatorTags.HasTagExact(GAS_HIT_SELF)) return;
        ++Payments;
        TestTrue(TEXT("health cost names the equipped definition"), Event->ContextHandle.GetSourceObject() == Definition);
        TestTrue(TEXT("a rune sees the new cooldown"), Skills->GetCooldownRemaining(Definition) > 0.f);
        TestEqual(TEXT("a rune sees the paid stamina"), Vitals->GetCurrentStamina(), 80.f);
    });
    int32 CooldownChanges = 0;
    int32 StaminaChanges = 0;
    const auto OnCooldown = Skills->OnCooldownChanged().AddLambda([&] {
        ++CooldownChanges;
        TestEqual(TEXT("cooldown listeners see the paid balance"), Vitals->GetCurrentStamina(), 80.f);
        TestEqual(TEXT("cooldown listeners see the health price"), Vitals->GetHealth(), Expected);
    });
    const auto OnStamina = ASC->OnVitalRateChanged.AddLambda([&] {
        ++StaminaChanges;
        TestTrue(TEXT("stamina listeners see the cooldown"), Skills->GetCooldownRemaining(Definition) > 0.f);
    });
    ON_SCOPE_EXIT {
        Skills->OnCooldownChanged().Remove(OnCooldown);
        UMythicEventComponent::On(*ASC, GAS_EVENT_DMG_RECEIVED).Remove(OnDamage);
        ASC->OnVitalRateChanged.Remove(OnStamina);
    };
    TestTrue(TEXT("the skill starts with both prices funded"), Skills->PressSkill(0));
    TestEqual(TEXT("one health payment reaches runes"), Payments, 1);
    TestEqual(TEXT("the cooldown changes once"), CooldownChanges, 1);
    TestEqual(TEXT("stamina listeners hear one change"), StaminaChanges, 1);
    TestTrue(TEXT("healthy control commits through production window"),Window->IsWindowAuthority());
    TestEqual(TEXT("the cast pays the combined price once"), Vitals->GetCurrentStamina(), 80.f);
    TestTrue(TEXT("healthy control starts cooldown"),Skills->GetCooldownRemaining(Definition)>0);
    TestEqual(TEXT("healthy control records one practice use"),Skills->GetSkillUses(Definition),1);
    TestEqual(TEXT("healthy control publishes one begin"),Begins,1);
    TestTrue(TEXT("captured action can now be created"),Window->BeginAbilityAction(TEXT("Probe")).IsValid());
    Window->EndAbilityWindow(EMythicAbilityWindowEnd::Cancelled);
    Feedback.Reset();
    TestFalse(TEXT("The next press is still cooling down"), Skills->PressSkill(0));
    TestTrue(TEXT("Cooldown has its own reason"), Feedback.Num() == 1 && Feedback[0] == EMythicSkillRefusal::Cooldown);
    return true;
}
#endif
