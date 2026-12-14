#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Tests/Combat/MythicAbilityCombatFixture.h"
#include "GAS/Effects/MythicCrowdControl.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "Settings/MythicCombatSettings.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStaggerKeepsStun, "Mythic.Combat.Stagger.KeepsRealStun",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStaggerKeepsStun::RunTest(const FString &) {
    using Defense = UMythicAttributeSet_Defense;
    using Life = UMythicAttributeSet_Life;
    FAbilityCombatFixture Fixture;
    const auto *Registry = Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
    if (!TestNotNull(TEXT("shipped status registry"), Registry)) return false;
    const auto *Stun = Registry->FindStatusByBuildupAttribute(Defense::GetStunBuildupAttribute());
    const auto *Stagger = Registry->FindStatusByBuildupAttribute(Defense::GetStaggerBuildupAttribute());
    const auto *Grace = Registry->FindStatus(GAS_STATUS_POISE_GRACE);
    if (!TestTrue(TEXT("the library binds separate stance and control statuses"), Stun && Stagger && Grace
        && Stagger->StatusType == GAS_STATUS_STAGGER && Stagger->bHardCrowdControl && !Grace->bHardCrowdControl
        && Stagger->GrantedStateTag == GAS_DEBUFF_STAGGER && Grace->GrantedStateTag == GAS_BUFF_POISE_GRACE
        && Stun->GrantedStateTag == GAS_DEBUFF_STUNNED && Stun->EffectToApply != Stagger->EffectToApply)) return false;

    auto *Source = Fixture.Combatant();
    auto *Target = Fixture.Combatant();
    const auto *Combat = GetDefault<UMythicCombatSettings>();
    const auto &Rules = Combat->Poise;
    const float Stance = Target->GetNumericAttribute(Defense::GetPoiseAttribute());
    if (!TestTrue(TEXT("shipped stance has force and a protected recovery"), Stance == Combat->BasePoise && Stance > 0.f
        && Rules.ForcePerPoint > 0.f && Rules.HeavyBand > 1.f && Rules.BriefSeconds > 0.f
        && Rules.HeavySeconds >= Rules.BriefSeconds && Rules.GraceSeconds > 0.f)) return false;
    TestTrue(TEXT("force increases from front to flank to rear"),
        Rules.DirectionScale(1.f) < Rules.DirectionScale(0.f) && Rules.DirectionScale(0.f) < Rules.DirectionScale(-1.f));
    const float Heavy = Stance * Rules.HeavyBand / Rules.ForcePerPoint;
    constexpr int32 Swarm = 30;
    const float Health = Heavy * (Swarm + Swarm);
    Target->SetNumericAttributeBase(Life::GetMaxHealthAttribute(), Health);
    Target->SetNumericAttributeBase(Life::GetHealthAttribute(), Health);
    Source->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetDamagePerHitAttribute(), Heavy);
    auto Strike = [&]() {
        auto Handle = Source->MakeEffectContext();
        auto *Hit = FMythicGameplayEffectContext::ExtractEffectContext(Handle);
        if (!Hit) return false;
        Hit->DamageOrigin = GAS_HIT_NATURALATTACK;
        const auto Spec = Source->MakeOutgoingSpec(MythicWeaponDamage::GetApplicationEffectClass(), 1.f, Handle);
        if (!Spec.IsValid()) return false;
        const float Before = Target->GetNumericAttribute(Life::GetHealthAttribute());
        Source->ApplyGameplayEffectSpecToTarget(*Spec.Data, Target);
        return Target->GetNumericAttribute(Life::GetHealthAttribute()) < Before;
    };
    auto Expire = [&](const UMythicStatusEffectDefinition *Definition) {
        FGameplayEffectQuery Query;
        Query.EffectDefinition = Definition->EffectToApply;
        const auto Handles = Target->GetActiveEffects(Query);
        if (Handles.Num() != 1) return false;
        const auto *Active = Target->GetActiveGameplayEffect(Handles[0]);
        if (!Active || Active->GetDuration() <= 0.f) return false;
        // GAS rechecks expiry while changing start time. Defer deletion through its duration notification.
        FScopedActiveGameplayEffectLock Lock(const_cast<FActiveGameplayEffectsContainer &>(Target->GetActiveGameplayEffects()));
        Target->ModifyActiveEffectStartTime(Handles[0], -Active->GetDuration() - Combat->MinStatusDurationSeconds);
        return true;
    };
    auto *Actor = Source->GetAvatarActor();
    if (!TestTrue(TEXT("a real Stun lands before the blow"), Registry->ApplyStatusEffect(Target, Stun, Actor, Actor,
        Combat->MaxStatusDurationSeconds) && Target->HasMatchingGameplayTag(GAS_DEBUFF_STUNNED))) return false;
    if (!TestTrue(TEXT("a paid heavy hit breaks stance independently"), Strike()
        && Target->HasMatchingGameplayTag(GAS_DEBUFF_STAGGER) && Target->HasMatchingGameplayTag(GAS_BUFF_POISE_GRACE))) return false;
    if (!TestTrue(TEXT("stagger expires"), Expire(Stagger))) return false;
    TestFalse(TEXT("only stagger has ended"), Target->HasMatchingGameplayTag(GAS_DEBUFF_STAGGER));
    TestTrue(TEXT("real stun is still active"), Target->HasMatchingGameplayTag(GAS_DEBUFF_STUNNED));
    for (int32 Index = 0; Index < Swarm; ++Index) {
        if (!TestTrue(TEXT("every hit pays damage without chaining another break"), Strike()
            && !Target->HasMatchingGameplayTag(GAS_DEBUFF_STAGGER))) return false;
    }
    TestEqual(TEXT("grace banks no hidden force"), Target->GetNumericAttribute(Defense::GetStaggerBuildupAttribute()), 0.f);
    if (!TestTrue(TEXT("the independent effects expire"), Expire(Stun) && Expire(Grace))) return false;
    TestFalse(TEXT("control releases at the real stun's end"), Target->HasMatchingGameplayTag(GAS_DEBUFF_STUNNED));
    auto Immune = Target->MakeOutgoingSpec(UMythicGE_CCImmune::StaticClass(), 1.f, Target->MakeEffectContext());
    if (!Immune.IsValid()) return false;
    Immune.Data->SetSetByCallerMagnitude(GAS_SETBYCALLER_CCIMMUNE_DURATION, Combat->MaxStatusDurationSeconds);
    Target->ApplyGameplayEffectSpecToSelf(*Immune.Data);
    if (!TestTrue(TEXT("hard control immunity is active"), Target->HasMatchingGameplayTag(GAS_IMMUNE_HARDCC))) return false;
    Source->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetDamagePerHitAttribute(), Combat->MinChipDamage);
    TestTrue(TEXT("an immune target still loses poise"), Strike()
        && Target->GetNumericAttribute(Defense::GetStaggerBuildupAttribute()) > 0.f);
    Source->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetDamagePerHitAttribute(), Heavy);
    TestTrue(TEXT("immune break pays force and never staggers"), Strike()
        && Target->GetNumericAttribute(Defense::GetStaggerBuildupAttribute()) == 0.f
        && !Target->HasMatchingGameplayTag(GAS_DEBUFF_STUNNED));
    return true;
}

#endif
