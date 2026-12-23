#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Tests/Combat/MythicAbilityCombatFixture.h"
#include "Tests/Combat/MythicMassHit.h"
#include "Tests/Combat/MythicTestBody.h"
#include "GAS/Effects/MythicCrowdControl.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTagComponent.h"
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
    const auto *Stun = Registry->FindStatusByMeter(EMythicStatusMeter::Stun);
    const auto *Stagger = Registry->FindStatusByMeter(EMythicStatusMeter::Stagger);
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
    UMythicAttributeSet_Life::SeedHealth(*Target, Health);
    Source->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetDamagePerHitAttribute(), Heavy);
    auto Strike = [&]() {
        auto Handle = Source->MakeEffectContext();
        auto *Hit = FMythicGameplayEffectContext::ExtractEffectContext(Handle);
        if (!Hit) return false;
        Hit->DamageOrigin = GAS_HIT_NATURALATTACK;
        const float Before = Target->GetSet<UMythicAttributeSet_Life>()->GetHealth();
        MythicMassHit::ActorHitsActor(*Source, *Target->GetAvatarActor(), Handle);
        return Target->GetSet<UMythicAttributeSet_Life>()->GetHealth() < Before;
    };
    FMythicTestBody::Join(*Target);
    auto *Actor = Source->GetAvatarActor();
    if (!TestTrue(TEXT("a real Stun lands before the blow"), Registry->ApplyStatusEffect(Target, Stun, Actor, Actor,
        Combat->MaxStatusDurationSeconds) && UMythicTagComponent::Has(Target, GAS_DEBUFF_STUNNED))) return false;
    if (!TestTrue(TEXT("a paid heavy hit breaks stance independently"), Strike()
        && UMythicTagComponent::Has(Target, GAS_DEBUFF_STAGGER) && UMythicTagComponent::Has(Target, GAS_BUFF_POISE_GRACE))) return false;
    if (!TestTrue(TEXT("stagger expires"), FMythicTestBody::Expire(*Target, *Stagger))) return false;
    TestFalse(TEXT("only stagger has ended"), UMythicTagComponent::Has(Target, GAS_DEBUFF_STAGGER));
    TestTrue(TEXT("real stun is still active"), UMythicTagComponent::Has(Target, GAS_DEBUFF_STUNNED));
    for (int32 Index = 0; Index < Swarm; ++Index) {
        if (!TestTrue(TEXT("every hit pays damage without chaining another break"), Strike()
            && !UMythicTagComponent::Has(Target, GAS_DEBUFF_STAGGER))) return false;
    }
    TestEqual(TEXT("grace banks no hidden force"), Target->GetSet<Defense>()->ReadBuildup(EMythicStatusMeter::Stagger), 0.f);
    if (!TestTrue(TEXT("the independent effects expire"),
        FMythicTestBody::Expire(*Target, *Grace) && FMythicTestBody::Expire(*Target, *Stun))) return false;
    TestFalse(TEXT("control releases at the real stun's end"), UMythicTagComponent::Has(Target, GAS_DEBUFF_STUNNED));
    UMythicTagComponent::Add(*Target, FGameplayTagContainer(GAS_IMMUNE_HARDCC));
    Source->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetDamagePerHitAttribute(), Combat->MinChipDamage);
    TestTrue(TEXT("an immune target still loses poise"), Strike()
        && Target->GetSet<Defense>()->ReadBuildup(EMythicStatusMeter::Stagger) > 0.f);
    Source->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetDamagePerHitAttribute(), Heavy);
    TestTrue(TEXT("immune break pays force and never staggers"), Strike()
        && Target->GetSet<Defense>()->ReadBuildup(EMythicStatusMeter::Stagger) == 0.f
        && !UMythicTagComponent::Has(Target, GAS_DEBUFF_STUNNED));
    return true;
}

#endif
