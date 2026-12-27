#include "Misc/AutomationTest.h"

#include <limits>

#include "GAS/MythicCombatComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GAS/Effects/MythicEffect.h"
#include "GameplayTagsManager.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Life/MythicCondition.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/MythicEffectContext.h"
#include "GAS/MythicTagComponent.h"
#include "Tests/Combat/MythicStatusDamagePresentationTestTypes.h"
#include "Tests/Combat/MythicTestBody.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "Misc/ScopeExit.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicCombatSettings.h"
#include "UI/MythicDamageNumberSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicStatusDamageHealthResolutionPolicyTest,
    "Mythic.Combat.StatusDamagePresentation.HealthResolutionPolicy",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatusDamageHealthResolutionPolicyTest::RunTest(const FString &Parameters) {

    TestEqual(TEXT("ordinary damage reports the health actually removed"),
              UMythicCombatComponent::ResolveAppliedHealthDamage(100.0f, 75.0f), 25.0f);
    TestEqual(TEXT("lethal overkill reports remaining health rather than the authored hit"),
              UMythicCombatComponent::ResolveAppliedHealthDamage(3.25f, 0.0f), 3.25f);
    TestEqual(TEXT("unchanged health resolves no damage"),
              UMythicCombatComponent::ResolveAppliedHealthDamage(50.0f, 50.0f), 0.0f);
    TestEqual(TEXT("a new rolled status stack adds to the snapshotted aggregate"),
              UMythicStatusRegistry::ResolveStackedDamageMagnitude(12.0f, 7.5f, 2, 3), 19.5f);
    TestEqual(TEXT("a capped status reapplication cannot rewrite aggregate tick damage"),
              UMythicStatusRegistry::ResolveStackedDamageMagnitude(19.5f, 999.0f, 3, 3), 19.5f);
    TestEqual(TEXT("rolled Slow stacks snapshot their exact multiplicative reduction"),
              UMythicStatusRegistry::ResolveStackedControlMagnitude(
                  0.5f, 0.5f, 1, 3, EMythicStatusControlOperation::Reduction),
              0.75f);
    TestEqual(TEXT("rolled Terrify stacks snapshot their exact multiplicative bonus"),
              UMythicStatusRegistry::ResolveStackedControlMagnitude(
                  0.5f, 0.5f, 1, 3, EMythicStatusControlOperation::Bonus),
              1.25f);
    TestEqual(TEXT("a capped control reapplication cannot rewrite its aggregate"),
              UMythicStatusRegistry::ResolveStackedControlMagnitude(
                  0.875f, 0.9f, 3, 3, EMythicStatusControlOperation::Reduction),
              0.875f);
    TestEqual(TEXT("a health increase never becomes negative damage"),
              UMythicCombatComponent::ResolveAppliedHealthDamage(25.0f, 40.0f), 0.0f);
    TestEqual(TEXT("fractional shield absorption is preserved exactly for transport"),
              UMythicCombatComponent::ResolveAppliedShieldDamage(3.25f), 3.25f);
    TestEqual(TEXT("negative shield absorption fails closed"),
              UMythicCombatComponent::ResolveAppliedShieldDamage(-4.0f), 0.0f);

    const float NaN = std::numeric_limits<float>::quiet_NaN();
    const float Infinity = std::numeric_limits<float>::infinity();
    TestEqual(TEXT("a non-finite old health fails closed"),
              UMythicCombatComponent::ResolveAppliedHealthDamage(NaN, 0.0f), 0.0f);
    TestEqual(TEXT("a non-finite new health fails closed"),
              UMythicCombatComponent::ResolveAppliedHealthDamage(10.0f, NaN), 0.0f);
    TestEqual(TEXT("infinite health input fails closed"),
              UMythicCombatComponent::ResolveAppliedHealthDamage(Infinity, 0.0f), 0.0f);
    TestEqual(TEXT("non-finite shield absorption fails closed"),
              UMythicCombatComponent::ResolveAppliedShieldDamage(NaN), 0.0f);
    TestEqual(TEXT("infinite shield absorption fails closed"),
              UMythicCombatComponent::ResolveAppliedShieldDamage(Infinity), 0.0f);

    TestTrue(TEXT("positive authoritative damage emits combat text"),
             UMythicCombatComponent::ShouldEmitResolvedCombatText(0.01f, true));
    TestFalse(TEXT("a client-side resolution cannot emit a duplicate"),
              UMythicCombatComponent::ShouldEmitResolvedCombatText(10.0f, false));
    TestFalse(TEXT("zero damage emits no number"),
              UMythicCombatComponent::ShouldEmitResolvedCombatText(0.0f, true));
    TestFalse(TEXT("negative damage emits no number"),
              UMythicCombatComponent::ShouldEmitResolvedCombatText(-10.0f, true));
    TestFalse(TEXT("NaN damage emits no number"),
              UMythicCombatComponent::ShouldEmitResolvedCombatText(NaN, true));
    TestFalse(TEXT("infinite damage emits no number"),
              UMythicCombatComponent::ShouldEmitResolvedCombatText(Infinity, true));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicStatusDamageRoutingPolicyTest,
    "Mythic.Combat.StatusDamagePresentation.RoutingPolicy",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatusDamageRoutingPolicyTest::RunTest(const FString &Parameters) {

    TestTrue(TEXT("a distinct source viewer receives an outgoing copy"),
             UMythicCombatComponent::ShouldRouteResolvedCombatTextToSource(true, false));
    TestTrue(TEXT("a target viewer receives an incoming copy"),
             UMythicCombatComponent::ShouldRouteResolvedCombatTextToTarget(true));

    TestFalse(TEXT("an actor-less world source has no outgoing viewer"),
              UMythicCombatComponent::ShouldRouteResolvedCombatTextToSource(false, false));
    TestTrue(TEXT("actor-less world damage still reaches its target as incoming"),
             UMythicCombatComponent::ShouldRouteResolvedCombatTextToTarget(true));

    TestFalse(TEXT("self-authored damage does not masquerade as outgoing damage dealt"),
              UMythicCombatComponent::ShouldRouteResolvedCombatTextToSource(true, true));
    TestTrue(TEXT("self-authored damage is retained as one incoming copy"),
             UMythicCombatComponent::ShouldRouteResolvedCombatTextToTarget(true));

    TestFalse(TEXT("a missing target viewer receives no incoming copy"),
              UMythicCombatComponent::ShouldRouteResolvedCombatTextToTarget(false));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicStatusDamageVisibilityPolicyTest,
    "Mythic.Combat.StatusDamagePresentation.VisibilityPolicy",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatusDamageVisibilityPolicyTest::RunTest(const FString &Parameters) {
    using DamageNumbers = UMythicDamageNumberSubsystem;

    TestFalse(TEXT("mode 0 hides outgoing damage numbers"),
              DamageNumbers::ShouldPresentResolvedEvent(0, true));
    TestFalse(TEXT("mode 0 hides incoming damage numbers"),
              DamageNumbers::ShouldPresentResolvedEvent(0, false));

    TestTrue(TEXT("mode 1 shows outgoing damage numbers"),
             DamageNumbers::ShouldPresentResolvedEvent(1, true));
    TestFalse(TEXT("mode 1 hides incoming damage numbers"),
              DamageNumbers::ShouldPresentResolvedEvent(1, false));

    TestTrue(TEXT("mode 2 shows outgoing damage numbers"),
             DamageNumbers::ShouldPresentResolvedEvent(2, true));
    TestTrue(TEXT("mode 2 shows incoming damage numbers"),
             DamageNumbers::ShouldPresentResolvedEvent(2, false));

    TestFalse(TEXT("an unknown mode fails closed for outgoing damage numbers"),
              DamageNumbers::ShouldPresentResolvedEvent(3, true));
    TestFalse(TEXT("the maximum byte mode fails closed for incoming damage numbers"),
              DamageNumbers::ShouldPresentResolvedEvent(MAX_uint8, false));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicStatusDamageContextClassificationTest,
    "Mythic.Combat.StatusDamagePresentation.ContextClassification",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatusDamageContextClassificationTest::RunTest(const FString &Parameters) {
    UMythicStatusEffectDefinition *Definition = NewObject<UMythicStatusEffectDefinition>();
    TestNotNull(TEXT("a canonical status definition can be constructed"), Definition);

    const auto StatusHandle = FMythicEffectContextHandle::Make();
    auto *StatusContext = StatusHandle.Get();
    StatusContext->SetCriticalHit(true);
    StatusHandle.AddSourceObject(Definition);
    StatusContext->SetStatusDefinition(Definition);
    StatusContext->DamageOrigin = GAS_HIT_PERIODIC;

    TestTrue(TEXT("the context carries the exact status Data Asset as SourceObject"),
             StatusHandle.GetSourceObject() == Definition);
    const UMythicStatusEffectDefinition *ResolvedStatus =
        UMythicCombatComponent::ResolvePeriodicStatusDefinition(StatusHandle);
    TestTrue(TEXT("a pulse resolves the status it belongs to"),
             ResolvedStatus == Definition);

    const FMythicEffectContextHandle DirectHandle = StatusHandle.Duplicate();
    DirectHandle.Get()->DamageOrigin = GAS_HIT_DIRECTWEAPON;
    TestNull(TEXT("a hit that names a status stays a direct hit"),
             UMythicCombatComponent::ResolvePeriodicStatusDefinition(DirectHandle));
    TestNull(TEXT("an empty context cannot classify as a status tick"),
             UMythicCombatComponent::ResolvePeriodicStatusDefinition(FMythicEffectContextHandle()));

    const auto UntypedHandle = FMythicEffectContextHandle::Make();
    UntypedHandle.Get()->DamageOrigin = GAS_HIT_PERIODIC;
    UntypedHandle.AddSourceObject(NewObject<UMythicEffect>());
    TestNull(TEXT("another source object is not mistaken for a status"),
             UMythicCombatComponent::ResolvePeriodicStatusDefinition(UntypedHandle));

    FMythicResolvedCombatTextEvent StatusEvent;
    StatusEvent.StatusDefinition = Definition;
    StatusEvent.Origin = ResolvedStatus
                             ? EMythicCombatTextOrigin::StatusTick
                             : EMythicCombatTextOrigin::DirectDamage;
    StatusEvent.bCritical = !ResolvedStatus && StatusContext->IsCriticalHit();
    TestTrue(TEXT("the resolved definition makes the event buildable as a status tick"),
             StatusEvent.Origin == EMythicCombatTextOrigin::StatusTick);
    TestFalse(TEXT("a status tick cannot inherit an application-hit critical flag"),
              StatusEvent.bCritical);

    const UMythicStatusEffectDefinition *DirectStatus =
        UMythicCombatComponent::ResolvePeriodicStatusDefinition(DirectHandle);
    FMythicResolvedCombatTextEvent DirectEvent;
    DirectEvent.Origin = DirectStatus
                             ? EMythicCombatTextOrigin::StatusTick
                             : EMythicCombatTextOrigin::DirectDamage;
    DirectEvent.bCritical = !DirectStatus && StatusContext->IsCriticalHit();
    TestTrue(TEXT("the direct path remains independently eligible for critical presentation"),
             DirectEvent.Origin == EMythicCombatTextOrigin::DirectDamage && DirectEvent.bCritical);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicStatusDamageApplicationProvenanceTest,
    "Mythic.Combat.StatusDamagePresentation.ApplicationProvenance",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatusDamageApplicationProvenanceTest::RunTest(const FString &Parameters) {
    if (!TestNotNull(TEXT("engine is available"), GEngine)) {
        return false;
    }

    UGameInstance *GameInstance = NewObject<UGameInstance>(GEngine);
    GameInstance->InitializeStandalone();
    ON_SCOPE_EXIT {
        DestroyOwnedAbilityTestWorld(GameInstance);
    };

    UWorld *World = GameInstance->GetWorld();
    UMythicStatusRegistry *Registry = GameInstance->GetSubsystem<UMythicStatusRegistry>();
    if (!TestNotNull(TEXT("standalone world exists"), World)
        || !TestNotNull(TEXT("status registry exists"), Registry)) {
        return false;
    }

    UMythicStatusEffectDefinition *Burn = Registry->FindStatus(
        FGameplayTag::RequestGameplayTag(FName(TEXT("Status.Type.Burn")), false));
    if (!TestNotNull(TEXT("Burn resolves from the canonical status registry"), Burn)) {
        return false;
    }

    AMythicPlayerState *Source = World->SpawnActor<AMythicPlayerState>();
    AActor *Target = World->SpawnActor<AActor>();
    UMythicCombatComponent *SourceASC = Source ? Source->GetCombatComponent() : nullptr;
    if (!TestNotNull(TEXT("source actor spawns"), Source)
        || !TestNotNull(TEXT("source ASC exists"), SourceASC)
        || !TestNotNull(TEXT("target actor spawns"), Target)) {
        return false;
    }

    SourceASC->SetAvatar(Source);
    auto *TargetASC = FMythicTestBody::Give(*Target);
    FMythicTestBody::Join(*TargetASC);

    if (!TestTrue(TEXT("Burn applies through the source-owned outgoing spec"),
                  UMythicStatusRegistry::ApplyStatusEffect(TargetASC, Burn, Source, Source))) {
        return false;
    }

    const auto First = FMythicTestBody::FindStatuses(*TargetASC, *Burn);
    if (!TestEqual(TEXT("the target owns exactly one active Burn"), First.Num(), 1)) return false;
    const FMythicEffectSpec &ActiveBurn = *First[0].Spec;
    TestTrue(TEXT("the Burn ends and pulses until then"), ActiveBurn.Duration > 0.f && !First[0].Phase.Period.IsZero());
    const FMythicEffectContextHandle &Context = ActiveBurn.Context;
    TestTrue(TEXT("the applied spec retains the exact Burn definition as SourceObject"),
             Context.GetSourceObject() == Burn);
    TestTrue(TEXT("the applied spec retains the real source actor"),
             Context.GetInstigator() == Source);
    TestTrue(TEXT("the applied spec retains the source actor's ASC"),
             FMythicEffectContext::FindSource(Context) == SourceASC);
    TestTrue(TEXT("each pulse can name the exact Burn definition"),
             Context.Get() && Context.Get()->GetStatusDefinition() == Burn);

    const FMythicEffectContext *MythicContext =
        Context.Get();
    if (TestNotNull(TEXT("the status spec uses a Mythic gameplay-effect context"), MythicContext)) {
        TestFalse(TEXT("a fresh status context does not inherit critical-hit state"),
                  MythicContext->IsCriticalHit());
        TestTrue(TEXT("a fresh status context inherits no proc intent"), MythicContext->HitIntents.IsEmpty());
    }

    struct FStack {
        int32 Count = 0;
        float Damage = 0.0f;
    };
    const auto ReadStack = [&] {
        const auto Active = FMythicTestBody::FindStatuses(*TargetASC, *Burn);
        if (!TestEqual(TEXT("one source keeps one Burn"), Active.Num(), 1)) return FStack{};
        return FStack{Active[0].Spec->Stacks,
            Active[0].Spec->Read(GAS_SETBYCALLER_STATUS_DAMAGE)};
    };
    const auto Stack = [&] {
        TestTrue(TEXT("another Burn applies"), UMythicStatusRegistry::ApplyStatusEffect(TargetASC, Burn, Source, Source));
        return ReadStack();
    };
    const FStack One = ReadStack();
    TestTrue(TEXT("the first Burn stack snapshots a positive tick"), One.Damage > 0.0f);
    const FStack Two = Stack();
    TestEqual(TEXT("the second application adds one stack"), Two.Count, 2);
    TestTrue(TEXT("the second roll adds to the tick damage"), Two.Damage > One.Damage);
    const FStack Three = Stack();
    TestEqual(TEXT("the third application reaches the authored cap"), Three.Count, 3);
    TestTrue(TEXT("the third roll adds to it too"), Three.Damage > Two.Damage);
    const FStack Capped = Stack();
    TestEqual(TEXT("a capped reapplication cannot exceed the stack cap"), Capped.Count, 3);
    TestEqual(TEXT("and keeps every earlier roll"), Capped.Damage, Three.Damage);

    UMythicStatusEffectDefinition *Slow = Registry->FindStatus(
        FGameplayTag::RequestGameplayTag(FName(TEXT("Status.Type.Slow")), false));
    UMythicStatusEffectDefinition *Terrify = Registry->FindStatus(
        FGameplayTag::RequestGameplayTag(FName(TEXT("Status.Type.Terrify")), false));
    if (!TestNotNull(TEXT("Slow resolves for live control-stack verification"), Slow)
        || !TestNotNull(TEXT("Terrify resolves for live control-stack verification"), Terrify)) {
        return false;
    }
    TestTrue(TEXT("Slow is authored as a multiplicative reduction"),
             Slow->ControlOperation == EMythicStatusControlOperation::Reduction);
    TestTrue(TEXT("Terrify is authored as a multiplicative bonus"),
             Terrify->ControlOperation == EMythicStatusControlOperation::Bonus);

    TestTrue(TEXT("the first Slow stack applies"),
             UMythicStatusRegistry::ApplyStatusEffect(TargetASC, Slow, Source, Source));
    const float FirstSlowFactor = UMythicStatusRegistry::GetControlReductionMultiplier(
        TargetASC, Slow->GrantedStateTag, 0.0f);
    TestTrue(TEXT("the second Slow stack applies"),
             UMythicStatusRegistry::ApplyStatusEffect(TargetASC, Slow, Source, Source));
    const float SecondSlowFactor = UMythicStatusRegistry::GetControlReductionMultiplier(
        TargetASC, Slow->GrantedStateTag, 0.0f);
    TestTrue(TEXT("two independently rolled Slow stacks are stronger than one"),
             SecondSlowFactor < FirstSlowFactor);

    TestTrue(TEXT("the first Terrify stack applies"),
             UMythicStatusRegistry::ApplyStatusEffect(TargetASC, Terrify, Source, Source));
    const float FirstTerrifyFactor = UMythicStatusRegistry::GetControlBonusMultiplier(
        TargetASC, Terrify->GrantedStateTag, 0.0f);
    TestTrue(TEXT("the second Terrify stack applies"),
             UMythicStatusRegistry::ApplyStatusEffect(TargetASC, Terrify, Source, Source));
    const float SecondTerrifyFactor = UMythicStatusRegistry::GetControlBonusMultiplier(
        TargetASC, Terrify->GrantedStateTag, 0.0f);
    TestTrue(TEXT("two independently rolled Terrify stacks are stronger than one"),
             SecondTerrifyFactor > FirstTerrifyFactor);
    TestTrue(TEXT("both rolls leave together when the group's time is up"), FMythicTestBody::Expire(*TargetASC, *Terrify)
        && !UMythicTagComponent::Has(TargetASC, Terrify->GrantedStateTag));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicStatusDamageEnvironmentalProvenanceTest,
    "Mythic.Combat.StatusDamagePresentation.EnvironmentalProvenance",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatusDamageEnvironmentalProvenanceTest::RunTest(const FString &Parameters) {
    if (!TestNotNull(TEXT("engine is available"), GEngine)) {
        return false;
    }

    UGameInstance *GameInstance = NewObject<UGameInstance>(GEngine);
    GameInstance->InitializeStandalone();
    ON_SCOPE_EXIT {
        DestroyOwnedAbilityTestWorld(GameInstance);
    };

    UWorld *World = GameInstance->GetWorld();
    UMythicStatusRegistry *Registry = GameInstance->GetSubsystem<UMythicStatusRegistry>();
    AMythicStatusDamageTestGameState *EnvironmentSource =
        World ? World->SpawnActor<AMythicStatusDamageTestGameState>() : nullptr;
    if (World && EnvironmentSource) {
        World->SetGameState(EnvironmentSource);
    }
    UMythicStatusEffectDefinition *Burn = Registry
                                              ? Registry->FindStatus(FGameplayTag::RequestGameplayTag(
                                                    FName(TEXT("Status.Type.Burn")), false))
                                              : nullptr;
    AActor *Hazard = World ? World->SpawnActor<AActor>() : nullptr;
    AActor *SecondHazard = World ? World->SpawnActor<AActor>() : nullptr;
    AActor *Target = World ? World->SpawnActor<AActor>() : nullptr;
    if (!TestNotNull(TEXT("the standalone world exists"), World)
        || !TestNotNull(TEXT("the status registry exists"), Registry)
        || !TestNotNull(TEXT("the environmental source exists"), EnvironmentSource)
        || !TestNotNull(TEXT("Burn resolves"), Burn)
        || !TestNotNull(TEXT("the ASC-less hazard exists"), Hazard)
        || !TestNotNull(TEXT("the second ASC-less hazard exists"), SecondHazard)
        || !TestNotNull(TEXT("the target exists"), Target)) {
        return false;
    }

    auto *TargetASC = FMythicTestBody::Give(*Target);
    FMythicTestBody::Join(*TargetASC);

    for (int32 ApplicationIndex = 0; ApplicationIndex < 4; ++ApplicationIndex) {
        TestTrue(*FString::Printf(TEXT("environmental Burn application %d succeeds"), ApplicationIndex + 1),
                 UMythicStatusRegistry::ApplyStatusEffect(TargetASC, Burn, Hazard, Hazard));
    }

    const auto Find = [&](const AActor *From) -> TSharedPtr<FMythicEffectSpec> {
        for (const auto &Active : FMythicTestBody::FindStatuses(*TargetASC, *Burn)) {
            if (Active.Spec->Context.GetInstigator() == From) return Active.Spec;
        }
        return {};
    };
    const auto Damage = [](const TSharedPtr<FMythicEffectSpec> &Spec) {
        return Spec->Read(GAS_SETBYCALLER_STATUS_DAMAGE);
    };
    const auto CountBurns = [&] { return FMythicTestBody::FindStatuses(*TargetASC, *Burn).Num(); };
    const auto FirstBurn = Find(Hazard);
    if (!TestTrue(TEXT("applications from one hazard share one bounded source stack"), CountBurns() == 1 && FirstBurn.IsValid())) {
        return false;
    }
    const FMythicEffectContextHandle Context = FirstBurn->Context;
    const float FirstHazardAggregate = Damage(FirstBurn);
    TestEqual(TEXT("environmental Burn respects the authored cap"), FirstBurn->Stacks, 3);
    TestTrue(TEXT("the physical hazard remains the gameplay instigator for exact attribution"),
             Context.GetInstigator() == Hazard);
    TestNull(TEXT("Burn does not borrow a combat component"), FMythicEffectContext::FindSource(Context));
    TestNull(TEXT("Burn never adds a component to the hazard"), Hazard->FindComponentByClass<UMythicCombatComponent>());
    TestTrue(TEXT("the physical hazard remains exact typed attribution"), Context.GetEffectCauser() == Hazard);
    TestTrue(TEXT("the canonical Burn definition remains the SourceObject"), Context.GetSourceObject() == Burn);

    TestTrue(TEXT("a second hazard can apply an independent Burn"),
             UMythicStatusRegistry::ApplyStatusEffect(TargetASC, Burn, SecondHazard, SecondHazard));
    const auto FirstHazardBurn = Find(Hazard), SecondHazardBurn = Find(SecondHazard);
    if (!TestTrue(TEXT("distinct hazards own distinct Burns"), CountBurns() == 2 && FirstHazardBurn.IsValid() && SecondHazardBurn.IsValid())) {
        return false;
    }
    TestEqual(TEXT("a second hazard cannot rewrite the first hazard's stack count"), FirstHazardBurn->Stacks, 3);
    TestEqual(TEXT("a second hazard starts at one independent stack"), SecondHazardBurn->Stacks, 1);
    TestEqual(TEXT("a second hazard cannot rewrite the first hazard's tick damage"), Damage(FirstHazardBurn), FirstHazardAggregate);
    TestNull(TEXT("The second hazard also applies Burn without a component"),
        FMythicEffectContext::FindSource(SecondHazardBurn->Context));
    TestNull(TEXT("The second hazard remains unchanged"), SecondHazard->FindComponentByClass<UMythicCombatComponent>());

    TArray<FMythicStatusSpill> Groups;
    if (!Registry->CaptureGroups(*TargetASC, UMythicClockSubsystem::Now(*World), Groups)
        || !TestEqual(TEXT("Both hazard groups can leave the active simulation"), Groups.Num(), 2)
        || !Registry->ClearCapturedGroups(*TargetASC)) return false;
    for (const auto &Saved : Groups) {
        if (!Registry->ResumeGroup(*TargetASC, Saved, Saved.Remaining, Saved.FirstPulse)) return false;
    }
    if (!Registry->ApplyStatusEffect(TargetASC, Burn, SecondHazard, SecondHazard)) return false;
    const auto Resumed = Find(SecondHazard), Original = Find(Hazard);
    TestTrue(TEXT("A returning hazard refreshes only its own Burn without acquiring a component"),
        Resumed.IsValid() && Resumed->Stacks == 2 && Original.IsValid() && Original->Stacks == 3
        && CountBurns() == 2 && !SecondHazard->FindComponentByClass<UMythicCombatComponent>());

    if (!Registry->ClearCapturedGroups(*TargetASC)
        || !Registry->ApplyStatusEffect(TargetASC, Burn, nullptr, nullptr)) return false;
    if (!Registry->CaptureGroups(*TargetASC, UMythicClockSubsystem::Now(*World), Groups)
        || !TestEqual(TEXT("one actorless group captured"), Groups.Num(), 1)) return false;
    const auto &Group = Groups[0];
    if (!TestTrue(TEXT("the world owns the burn"), Group.bWorldSource && !Group.Source.IsValid())
        || !Registry->ClearCapturedGroups(*TargetASC)
        || !Registry->ResumeGroup(*TargetASC, Group, Group.Remaining, Group.FirstPulse)) return false;
    const auto Restored = FMythicTestBody::FindStatuses(*TargetASC, *Burn);
    if (!TestEqual(TEXT("one actorless group resumed"), Restored.Num(), 1)) return false;
    const auto &RestoredContext = Restored[0].Spec->Context;
    TestTrue(TEXT("the world still owns the burn after it resumes"),
             RestoredContext.GetInstigator() == EnvironmentSource
             && !FMythicEffectContext::FindSource(RestoredContext));
    TestNull(TEXT("the world is never presented as a physical causer"), RestoredContext.GetEffectCauser());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicStatusDamageContentContractTest,
    "Mythic.Combat.StatusDamagePresentation.ContentContract",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatusDamageContentContractTest::RunTest(const FString &Parameters) {
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
    UMythicStatusEffectLibrary *Library = Settings ? Settings->StatusEffectLibrary.LoadSynchronous() : nullptr;
    if (!TestNotNull(TEXT("status library loads"), Library)) {
        return false;
    }

    const TCHAR *DamagingStatusNames[] = {
        TEXT("Status.Type.Burn"),
        TEXT("Status.Type.Bleed"),
        TEXT("Status.Type.Poison"),
    };

    for (const TCHAR *StatusName : DamagingStatusNames) {
        const FGameplayTag StatusTag = FGameplayTag::RequestGameplayTag(FName(StatusName), false);
        const UMythicStatusEffectDefinition *Definition = nullptr;
        for (const UMythicStatusEffectDefinition *Candidate : Library->Statuses) {
            if (Candidate && Candidate->StatusType == StatusTag) {
                Definition = Candidate;
                break;
            }
        }

        if (!TestNotNull(*FString::Printf(TEXT("%s resolves from the status library"), StatusName), Definition)) {
            continue;
        }
        const UMythicEffect *Effect = Definition->EffectToApply
                                            ? GetDefault<UMythicEffect>(Definition->EffectToApply)
                                            : nullptr;
        if (!TestNotNull(*FString::Printf(TEXT("%s resolves its GameplayEffect"), StatusName), Effect)) {
            continue;
        }

        const float Period = Effect->Period;
        TestTrue(*FString::Printf(TEXT("%s has a finite positive tick period"), StatusName),
                 FMath::IsFinite(Period) && Period > 0.0f);
        TestTrue(*FString::Printf(TEXT("%s pays the status damage and changes no stat"), StatusName),
                 Effect->Modifiers.IsEmpty() && Effect->Damage == EMythicEffectDamage::Status);
        TestFalse(*FString::Printf(TEXT("%s does not tick immediately on application"), StatusName),
                  Effect->bPulseOnStart);
        TestTrue(*FString::Printf(TEXT("%s stacks independently for each source"), StatusName),
                 Effect->Stacking == EMassEffectGrouping::Source);
        TestTrue(*FString::Printf(TEXT("%s reapplication cannot reset and starve the tick cadence"), StatusName),
                 !Effect->bRestartPeriod);
        TestEqual(*FString::Printf(TEXT("%s has the authored three-stack cap"), StatusName),
                  Effect->StackLimit, 3);
        TestFalse(*FString::Printf(TEXT("%s stores aggregate rolled damage without multiplying stack count twice"), StatusName),
                  Effect->bScaleWithStacks);
        TestTrue(*FString::Printf(TEXT("%s plays no cue of its own"), StatusName),
                 Effect->Cues.IsEmpty());

        const FLinearColor &DisplayColor = Definition->DisplayColor;
        TestTrue(*FString::Printf(TEXT("%s has a finite canonical presentation color"), StatusName),
                 FMath::IsFinite(DisplayColor.R)
                     && FMath::IsFinite(DisplayColor.G)
                     && FMath::IsFinite(DisplayColor.B)
                     && FMath::IsFinite(DisplayColor.A));

    }
    return true;
}
