
#include "Misc/AutomationTest.h"

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameplayEffect.h"

#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/Effects/MythicCrowdControl.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicEventComponent.h"
#include "GAS/MythicTagComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "Tests/Combat/MythicTestBody.h"

namespace {
void PushBuildup(UMythicCombatComponent *ASC, EMythicStatusMeter Meter, float Amount) {
    auto *Defense = const_cast<UMythicAttributeSet_Defense *>(ASC->GetSet<UMythicAttributeSet_Defense>());
    Defense->ReceiveBuildup(Meter, Amount, ASC->MakeEffectContext());
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicStatusPipelineTest,
    "Mythic.Combat.StatusPipeline",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatusPipelineTest::RunTest(const FString &Parameters) {
    if (!TestNotNull(TEXT("engine is available"), GEngine)) {
        return false;
    }

    // The buildup handler resolves the registry through the game instance, so a bare world would make every
    // status silently no-op and the test would pass for the wrong reason.
    UGameInstance *GameInstance = NewObject<UGameInstance>(GEngine);
    GameInstance->InitializeStandalone();
    UWorld *World = GameInstance->GetWorld();
    if (!TestNotNull(TEXT("standalone world exists"), World)) {
        return false;
    }

    ON_SCOPE_EXIT {
        GameInstance->Shutdown();
    };

    UMythicStatusRegistry *Registry = GameInstance->GetSubsystem<UMythicStatusRegistry>();
    if (!TestNotNull(TEXT("status registry subsystem exists"), Registry)) {
        return false;
    }

    UMythicStatusEffectDefinition *Burn = Registry->FindStatus(FGameplayTag::RequestGameplayTag(FName("Status.Type.Burn"), false));
    if (!TestNotNull(TEXT("Burn resolves from the registry — an empty registry must fail, not pass quietly"), Burn)) {
        return false;
    }
    if (!TestTrue(TEXT("Burn has a meter"), Burn->Meter == EMythicStatusMeter::Burn)) {
        return false;
    }

    AActor *Target = World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("target actor spawns"), Target)) {
        return false;
    }

    UMythicCombatComponent *ASC = FMythicTestBody::Give<UMythicAttributeSet_Life, UMythicAttributeSet_Defense>(*Target);
    FMythicTestBody::Join(*ASC);

    TestFalse(TEXT("target starts clean"), UMythicTagComponent::Has(ASC, GAS_DEBUFF_BURNING));

    // Below the threshold nothing should land, or the bar means nothing.
    PushBuildup(ASC, Burn->Meter, UMythicAttributeSet_Defense::ComputeBuildupThreshold(0.0f) * 0.5f);
    TestFalse(TEXT("half a threshold does not apply the status"), UMythicTagComponent::Has(ASC, GAS_DEBUFF_BURNING));

    // Crossing it must actually apply the effect, which is the whole chain: threshold, reaction check,
    // Event.ApplyStatus, the effect itself and the granted tag.
    PushBuildup(ASC, Burn->Meter, UMythicAttributeSet_Defense::ComputeBuildupThreshold(0.0f));
    TestTrue(TEXT("crossing the threshold applies the status"), UMythicTagComponent::Has(ASC, GAS_DEBUFF_BURNING));

    // Crossing consumes the threshold rather than leaving the meter full, or the status would re-apply forever.
    TestTrue(TEXT("crossing consumes the buildup it spent"),
             ASC->GetSet<UMythicAttributeSet_Defense>()->ReadBuildup(Burn->Meter) < UMythicAttributeSet_Defense::ComputeBuildupThreshold(0.0f));

    // The rolled magnitudes have to reach the effect. Without this the tag still lands and the status does
    // nothing at all, which every other assertion here would happily pass.
    const auto Active = FMythicTestBody::FindStatuses(*ASC, *Burn);
    if (TestEqual(TEXT("one burn is active"), Active.Num(), 1)) {
        const auto &Spec = *Active[0].Spec.Data;
        const float Damage = Spec.GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_DAMAGE, false, -1.0f);
        const float Duration = Spec.GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_DURATION, false, -1.0f);

        TestTrue(*FString::Printf(TEXT("burn carries rolled damage inside its authored band, got %.2f"), Damage),
                 Damage >= Burn->DamagePerTick.Min && Damage <= Burn->DamagePerTick.Max);
        TestTrue(*FString::Printf(TEXT("burn carries a rolled duration inside its authored band, got %.2f"), Duration),
                 Duration >= Burn->DurationSeconds.Min && Duration <= Burn->DurationSeconds.Max);
        TestTrue(TEXT("the authored damage band is not degenerate, so two applications can differ"),
                 Burn->DamagePerTick.Max > Burn->DamagePerTick.Min);
    }

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicStatusSuppressionTest,
    "Mythic.Combat.StatusSuppression",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatusSuppressionTest::RunTest(const FString &Parameters) {
    if (!TestNotNull(TEXT("engine is available"), GEngine)) {
        return false;
    }

    UGameInstance *GameInstance = NewObject<UGameInstance>(GEngine);
    GameInstance->InitializeStandalone();
    UWorld *World = GameInstance->GetWorld();
    if (!TestNotNull(TEXT("standalone world exists"), World)) {
        return false;
    }

    ON_SCOPE_EXIT {
        GameInstance->Shutdown();
    };

    UMythicStatusRegistry *Registry = GameInstance->GetSubsystem<UMythicStatusRegistry>();
    if (!TestNotNull(TEXT("status registry subsystem exists"), Registry)) {
        return false;
    }

    UMythicStatusEffectDefinition *Stun = Registry->FindStatus(FGameplayTag::RequestGameplayTag(FName("Status.Type.Stun"), false));
    UMythicStatusEffectDefinition *Burn = Registry->FindStatus(FGameplayTag::RequestGameplayTag(FName("Status.Type.Burn"), false));
    if (!TestNotNull(TEXT("Stun resolves"), Stun) || !TestNotNull(TEXT("Burn resolves"), Burn)) {
        return false;
    }

    auto MakeTarget = [World]() -> UMythicCombatComponent * {
        AActor *Actor = World->SpawnActor<AActor>();
        UMythicCombatComponent *NewASC = FMythicTestBody::Give<UMythicAttributeSet_Life, UMythicAttributeSet_Defense>(*Actor);
        FMythicTestBody::Join(*NewASC);
        return NewASC;
    };

    // Hard crowd control is eaten by immunity, and the buildup is still spent so an immune target cannot bank it.
    {
        UMythicCombatComponent *Immune = MakeTarget();
        UMythicTagComponent::Add(*Immune, FGameplayTagContainer(GAS_IMMUNE_HARDCC));
        const float Threshold = UMythicAttributeSet_Defense::ComputeBuildupThreshold(0.0f);
        PushBuildup(Immune, Stun->Meter, Threshold * 2.0f);

        TestFalse(TEXT("hard CC immunity blocks the stun"), UMythicTagComponent::Has(Immune, GAS_DEBUFF_STUNNED));
        TestTrue(TEXT("the blocked stun still consumes its buildup"),
                 Immune->GetSet<UMythicAttributeSet_Defense>()->ReadBuildup(Stun->Meter) < Threshold * 2.0f);
    }

    auto *Poisoned = MakeTarget();
    const auto *Poison = Registry->FindStatusByMeter(EMythicStatusMeter::Poison);
    if (!TestNotNull(TEXT("Poison resolves"), Poison)) return false;
    const float Threshold = UMythicAttributeSet_Defense::ComputeBuildupThreshold(0.f);
    PushBuildup(Poisoned, Poison->Meter, Threshold);
    const auto *Reaction = Burn->SelectReaction(UMythicTagComponent::Read(Poisoned));
    if (!TestTrue(TEXT("The shipped poison grants the tag that burn reacts with"),
            Reaction && Reaction->ReactionEventTag.IsValid() && Reaction->bConsumeExistingStatus
            && Reaction->bSuppressStatusApplication)) return false;

    TArray<FGameplayTag> Notices;
    const auto Capture = [&](const FGameplayEventData *Event) {
        if (Event && Event->InstigatorTags.HasTagExact(Burn->StatusType)) Notices.Add(Event->EventTag);
    };
    const auto React = UMythicEventComponent::On(*Poisoned, Reaction->ReactionEventTag).AddLambda(Capture);
    const auto Apply = UMythicEventComponent::On(*Poisoned, TAG_Event_ApplyStatus).AddLambda(Capture);
    PushBuildup(Poisoned, Burn->Meter, Threshold);
    TestTrue(TEXT("Only the reaction fires, spending poison without granting burn"),
        Notices == TArray<FGameplayTag>{Reaction->ReactionEventTag}
        && !UMythicTagComponent::Has(Poisoned, Poison->GrantedStateTag) && !UMythicTagComponent::Has(Poisoned, Burn->GrantedStateTag));

    PushBuildup(Poisoned, Burn->Meter, Threshold);
    UMythicEventComponent::On(*Poisoned, Reaction->ReactionEventTag).Remove(React);
    UMythicEventComponent::On(*Poisoned, TAG_Event_ApplyStatus).Remove(Apply);
    TestTrue(TEXT("The next burn lands and emits its application once"),
        Notices == TArray<FGameplayTag>{Reaction->ReactionEventTag, TAG_Event_ApplyStatus}
        && UMythicTagComponent::Has(Poisoned, Burn->GrantedStateTag));

    return true;
}
