#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/NPCs/MythicNpcHusk.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "GameplayEffect.h"
#include "Misc/ScopeExit.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicViolenceDamageTest, "Mythic.LivingWorld.Crime.AcceptedViolenceDamage",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicViolenceDamageTest::RunTest(const FString &Parameters) {
    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    UWorld *World = Game->GetWorld();
    if (!World || !World->SetGameMode(FURL())) return false;
    World->InitializeActorsForPlay(FURL());
    auto* Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    if (!TestTrue(TEXT("the authority has a population"), Living && Living->IsSystemActive())) return false;
    UMythicActionEventSubsystem *Actions = World->GetSubsystem<UMythicActionEventSubsystem>();
    AMythicPlayerState *Player = World->SpawnActor<AMythicPlayerState>();
    if (!TestNotNull(TEXT("action event subsystem"), Actions) || !TestNotNull(TEXT("player state"), Player)) {
        return false;
    }
    InitializeAbilityTestPlayer(Player);
    if (!TestNotNull(TEXT("player avatar"), InitializeAbilityTestAvatar(Player))) {
        return false;
    }
    UAbilitySystemComponent *PlayerASC = Player->GetMythicAbilitySystemComponent();
    PlayerASC->SetNumericAttributeBase(UMythicAttributeSet_Life::GetMaxHealthAttribute(), 100.0f);
    PlayerASC->SetNumericAttributeBase(UMythicAttributeSet_Life::GetHealthAttribute(), 100.0f);

    const auto Faction = MythicTestIdentity::CivicFaction(*Living);
    const auto SpawnNpc = [Living, Faction]() -> UAbilitySystemComponent* {
        auto* Npc = MythicTestIdentity::SpawnCombatant(*Living, MythicTestIdentity::CivilianRole(), Faction);
        if (!Npc) return nullptr;
        auto* ASC = Npc->GetAbilitySystemComponent();
        ASC->SetNumericAttributeBase(UMythicAttributeSet_Life::GetMaxHealthAttribute(), 100.0f);
        ASC->SetNumericAttributeBase(UMythicAttributeSet_Life::GetHealthAttribute(), 100.0f);
        return ASC;
    };
    const auto Apply = [](UAbilitySystemComponent *Source, UAbilitySystemComponent *Target,
                          FGameplayAttribute Attribute, float Amount, bool bCritical = false) {
        UGameplayEffect *Effect = NewObject<UGameplayEffect>(GetTransientPackage());
        Effect->DurationPolicy = EGameplayEffectDurationType::Instant;
        FGameplayModifierInfo &Modifier = Effect->Modifiers.AddDefaulted_GetRef();
        Modifier.Attribute = Attribute;
        Modifier.ModifierOp = EGameplayModOp::Additive;
        Modifier.ModifierMagnitude = FGameplayEffectModifierMagnitude(FScalableFloat(Amount));
        FGameplayEffectContextHandle Context = Source->MakeEffectContext();
        if (Attribute == UMythicAttributeSet_Life::GetDamageAttribute()) {
            FMythicGameplayEffectContext::ExtractEffectContext(Context)->DamageOrigin = GAS_HIT_DIRECTWEAPON;
        }
        if (bCritical) {
            UMythicGameplayEffectContextLibrary::SetCriticalHit(Context, true);
        }
        Source->ApplyGameplayEffectToTarget(Effect, Target, 1.0f, Context);
    };

    UAbilitySystemComponent *Civilian = SpawnNpc();
    UAbilitySystemComponent *Ambusher = SpawnNpc();
    UAbilitySystemComponent *OneShotVictim = SpawnNpc();
    if (!TestNotNull(TEXT("civilian"), Civilian) || !TestNotNull(TEXT("ambusher"), Ambusher)
        || !TestNotNull(TEXT("one-shot victim"), OneShotVictim)) {
        return false;
    }

    const FGameplayAttribute Damage = UMythicAttributeSet_Life::GetDamageAttribute();
    const FGameplayAttribute Health = UMythicAttributeSet_Life::GetHealthAttribute();
    const int32 Baseline = Actions->GetRecentViolenceDecisions().Num();
    Apply(PlayerASC, Civilian, Damage, 10.0f);
    TestEqual(TEXT("civilian accepted health loss"), Civilian->GetNumericAttribute(Health), 90.0f);
    Apply(Civilian, PlayerASC, Damage, 5.0f);
    Apply(PlayerASC, Civilian, Damage, 10.0f);
    if (!TestEqual(TEXT("first nonlethal strike records one assault despite retaliation and repeat strikes"),
                   Actions->GetRecentViolenceDecisions().Num(), Baseline + 1)) {
        return false;
    }
    const FMythicViolenceDecision Assault = Actions->GetRecentViolenceDecisions().Last();
    TestTrue(TEXT("first hit is unlawful assault"), Assault.Disposition == EMythicViolenceDisposition::Unlawful
             && Assault.CrimeKind == EMythicCrimeKind::Assault);
    TestEqual(TEXT("first hit is an attack action"), Assault.ActionTag, FGameplayTag(TAG_LIVINGWORLD_ACTION_VIOLENCE_ATTACK));
    TestTrue(TEXT("assault has a stable incident ID"), Assault.IncidentId.IsValid());

    const float HealthBefore = Civilian->GetNumericAttribute(Health);
    const float Maximum = Civilian->GetNumericAttribute(UMythicAttributeSet_Life::GetMaxHealthAttribute());
    const float Strike = HealthBefore + Maximum;
    if (!TestTrue(TEXT("the strike is lethal at this NPC's current stats"), Maximum > 0.f && Strike > HealthBefore)) return false;
    Apply(PlayerASC, Civilian, Damage, Strike, true);
    const UMythicLifeComponent *CivilianLife = UMythicLifeComponent::FindHealthComponent(Civilian->GetAvatarActor());
    if (TestNotNull(TEXT("civilian life records accepted damage"), CivilianLife)) {
        TestEqual(TEXT("all three health-damaging strikes contribute to corpse quality"), CivilianLife->GetStrikeCount(), 3);
        TestTrue(TEXT("the actual lethal effect records critical strike quality"), CivilianLife->bLethalCritical);
        TestEqual(TEXT("overkill uses pre-hit health and the equipped maximum"),
            CivilianLife->LethalOverkillFraction, (Strike - HealthBefore) / Maximum, KINDA_SMALL_NUMBER);
    }
    const FMythicViolenceDecision Murder = Actions->GetRecentViolenceDecisions().Last();
    TestEqual(TEXT("a lethal follow-up records only the death"), Actions->GetRecentViolenceDecisions().Num(), Baseline + 2);
    TestTrue(TEXT("civilian death escalates to murder"), Murder.Disposition == EMythicViolenceDisposition::Unlawful
             && Murder.CrimeKind == EMythicCrimeKind::Murder);
    TestEqual(TEXT("death reuses the assault incident"), Murder.IncidentId, Assault.IncidentId);
    TestEqual(TEXT("death retains the assault's legal jurisdiction"), Murder.Jurisdiction.Index, Assault.Jurisdiction.Index);

    Apply(Ambusher, PlayerASC, Health, -5.0f);
    Apply(PlayerASC, Ambusher, Damage, Ambusher->GetNumericAttribute(Health) + Maximum);
    TestEqual(TEXT("a defending one-shot creates only a kill decision"), Actions->GetRecentViolenceDecisions().Num(), Baseline + 3);
    TestTrue(TEXT("an NPC's initial direct health damage permits self-defense"),
             Actions->GetRecentViolenceDecisions().Last().Disposition == EMythicViolenceDisposition::SelfDefense);

    Apply(PlayerASC, OneShotVictim, Damage, OneShotVictim->GetNumericAttribute(Health) + Maximum);
    const FMythicViolenceDecision &LethalFirstHit = Actions->GetRecentViolenceDecisions().Last();
    TestEqual(TEXT("unlawful one-shot creates only a kill decision"), Actions->GetRecentViolenceDecisions().Num(), Baseline + 4);
    TestTrue(TEXT("unlawful one-shot remains murder"), LethalFirstHit.CrimeKind == EMythicCrimeKind::Murder);
    TestEqual(TEXT("one-shot records the kill action"), LethalFirstHit.ActionTag, FGameplayTag(TAG_LIVINGWORLD_ACTION_VIOLENCE_KILL));
    TestNotEqual(TEXT("a different victim receives a different incident ID"), LethalFirstHit.IncidentId, Assault.IncidentId);
    return true;
}

#endif
