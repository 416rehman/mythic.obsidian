#include "Misc/AutomationTest.h"

#include <limits>

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Player/MythicCharacter_Player.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/ContextActions/MythicContextActionProjectionPolicy.h"
#include "Interaction/ContextActions/MythicEntityActionGrantComponent.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Interaction/WorldActions/MythicWorldActionProvider.h"
#include "NativeGameplayTags.h"
#include "Net/UnrealNetwork.h"
#include "UObject/UnrealType.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
#include "World/Entity/MythicEntityPresentationTags.h"

UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_ContextActionProjectionTestLow,
                              "Context.Action.Automation.Low");
UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_ContextActionProjectionTestMid,
                              "Context.Action.Automation.Mid");
UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_ContextActionProjectionTestHigh,
                              "Context.Action.Automation.High");

namespace MythicContextActionProjectionTests {
class FScopedAuthorityWorld final {
public:
    FScopedAuthorityWorld() {
        Values = UWorld::InitializationValues()
                     .CreatePhysicsScene(false)
                     .ShouldSimulatePhysics(false)
                     .EnableTraceCollision(false)
                     .CreateNavigation(false)
                     .CreateAISystem(false);
        World = UWorld::CreateWorld(
            EWorldType::PIE, false,
            MakeUniqueObjectName(nullptr, UWorld::StaticClass(),
                                 TEXT("ContextActionProjectionTest")),
            nullptr, true, ERHIFeatureLevel::Num, &Values, true);
        if (World) {
            World->SetPlayInEditorInitialNetMode(NM_ListenServer);
            World->InitWorld(Values);
        }
    }

    ~FScopedAuthorityWorld() {
        if (World) {
            World->DestroyWorld(false);
        }
    }

    UWorld *Get() const { return World; }

private:
    UWorld::InitializationValues Values;
    UWorld *World = nullptr;
};

FMythicEntityId MakeEntityId(const uint32 Salt) {
    return FMythicEntityId::FromAuthorityGuid(
        EMythicEntityDomain::Runtime,
        FGuid(0xCA000000u + Salt, 0xCB000000u + Salt,
              0xCC000000u + Salt, 0xCD000000u + Salt));
}

UMythicEntityActionGrantComponent *CreateGrantComponent(AActor &Owner,
                                                         const FName Name) {
    UMythicEntityActionGrantComponent *Component =
        NewObject<UMythicEntityActionGrantComponent>(&Owner, Name);
    Owner.AddInstanceComponent(Component);
    Component->RegisterComponent();
    return Component;
}

FMythicWorldActionOffer MakeOffer(UObject &Outer, const FGameplayTag Tag, const int32 Priority) {
    auto *Definition = NewObject<UMythicContextActionDefinition>(&Outer);
    Definition->ActionTag = Tag;
    Definition->PresentationPriority = Priority;
    return FMythicWorldActionOffer(*Definition, FMythicActionEffect::ChangesNothing(), Priority + 100);
}

AMythicCharacter_Player *SpawnActivatedProvider(
    UWorld &World, const uint32 Salt,
    FMythicEntityPresentationInstance &OutSubject) {
    OutSubject.Reset();
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Provider = World.SpawnActor<AMythicCharacter_Player>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    UMythicEntityPresentationComponent *Presentation = Provider
        ? Provider->GetEntityPresentationComponent_Implementation() : nullptr;
    if (!Provider || !Presentation) {
        return nullptr;
    }

    FMythicPublicIdentitySnapshot SafeIdentity;
    SafeIdentity.PublicKindTag =
        MythicEntityPresentationTags::EntityKindPlayer;
    if (!Presentation->AuthorityPrepareEmbodiment(MakeEntityId(Salt),
                                                   SafeIdentity)
        || !Presentation->AuthorityActivateEmbodiment()) {
        return nullptr;
    }
    OutSubject = Presentation->GetPresentationInstance();
    return OutSubject.IsValid() ? Provider : nullptr;
}

} // namespace MythicContextActionProjectionTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicContextActionProjectionRateLimitTest,
    "Mythic.World.Entity.ContextActions.RequestRateLimit",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicContextActionProjectionRateLimitTest::RunTest(
    const FString & /*Parameters*/) {
    using Rules = FMythicContextActionProjectionRules;
    TestEqual(TEXT("a first request has no throttle delay"),
              Rules::GetRequestThrottleDelaySeconds(10.0, -DBL_MAX, 0.10f),
              0.0);
    TestTrue(TEXT("an early repeat is deferred for its remaining interval"),
             FMath::IsNearlyEqual(
                 Rules::GetRequestThrottleDelaySeconds(10.04, 10.0, 0.10f),
                 0.06, 0.0001));
    TestEqual(TEXT("the boundary request is accepted"),
              Rules::GetRequestThrottleDelaySeconds(10.10, 10.0, 0.10f),
              0.0);
    TestFalse(TEXT("an unsafe authored interval fails closed"),
              FMath::IsFinite(Rules::GetRequestThrottleDelaySeconds(
                  10.0, 9.0, 0.0f)));
    TestFalse(TEXT("an interval over the hard maximum fails closed"),
              FMath::IsFinite(Rules::GetRequestThrottleDelaySeconds(
                  10.0, 9.0,
                  Rules::HardMaximumRequestIntervalSeconds + 0.01f)));
    TestFalse(TEXT("a nonfinite authority clock fails closed"),
              FMath::IsFinite(Rules::GetRequestThrottleDelaySeconds(
                  std::numeric_limits<double>::quiet_NaN(), 9.0, 0.1f)));
    TestFalse(TEXT("a nonfinite last-accepted clock fails closed"),
              FMath::IsFinite(Rules::GetRequestThrottleDelaySeconds(
                  10.0, std::numeric_limits<double>::quiet_NaN(), 0.1f)));
    TestFalse(TEXT("a nonfinite interval fails closed"),
              FMath::IsFinite(Rules::GetRequestThrottleDelaySeconds(
                  10.0, 9.0,
                  std::numeric_limits<float>::quiet_NaN())));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicContextActionRefusalTextTest,
    "Mythic.World.Entity.ContextActions.RefusalText",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicContextActionRefusalTextTest::RunTest(const FString &Parameters) {
    auto *Action = NewObject<UMythicContextActionDefinition>();
    Action->UnavailableReasonFallback = INVTEXT("Stall closed");
    Action->UnavailableReasonTextOverrides.Add(CONTEXT_ACTION_REASON_LOCKED, INVTEXT("Locked"));
    const auto Describe = [Action](const FGameplayTag Reason) {
        return UMythicContextActionDefinition::DescribeRefusal(Action, Reason).ToString();
    };
    TestEqual(TEXT("The action explains its own refusal"), Describe(CONTEXT_ACTION_REASON_UNAVAILABLE), TEXT("Stall closed"));
    TestEqual(TEXT("A reason with its own row uses it"), Describe(CONTEXT_ACTION_REASON_LOCKED), TEXT("Locked"));
    for (const FGameplayTag Shared : {CONTEXT_ACTION_REASON_OBSTRUCTED.GetTag(),
             CONTEXT_ACTION_REASON_NOT_FOCUSED.GetTag(), CONTEXT_ACTION_REASON_INVENTORY_FULL.GetTag(), CONTEXT_ACTION_REASON_IN_USE.GetTag(),
             CONTEXT_ACTION_REASON_STALE.GetTag()}) {
        TestFalse(FString::Printf(TEXT("%s does not blame the stall"), *Shared.ToString()), Describe(Shared) == TEXT("Stall closed"));
        TestFalse(FString::Printf(TEXT("%s has words without an asset"), *Shared.ToString()),
            UMythicContextActionDefinition::DescribeRefusal(nullptr, Shared).IsEmpty());
    }
    Action->UnavailableReasonTextOverrides.Add(CONTEXT_ACTION_REASON_OUT_OF_RANGE, INVTEXT("Step up to the counter"));
    TestTrue(TEXT("A distant subject stays silent even with a custom refusal"), Describe(CONTEXT_ACTION_REASON_OUT_OF_RANGE).IsEmpty());
    TestTrue(TEXT("A delayed refusal stays silent without a loaded definition"),
        UMythicContextActionDefinition::DescribeRefusal(nullptr, CONTEXT_ACTION_REASON_OUT_OF_RANGE).IsEmpty());
    Action->MaximumRangeCentimeters = 225.f;
    TestTrue(TEXT("Exactly at reach is actionable"), Action->IsInRange(FMath::Square(225.)));
    TestFalse(TEXT("One millimetre beyond reach is silent"), Action->IsInRange(FMath::Square(225.1)));
    TestFalse(TEXT("A bad position grants nothing"), Action->IsInRange(std::numeric_limits<double>::quiet_NaN()));
    Action->RangePolicy = EMythicContextActionRangePolicy::ProviderDefined;
    TestTrue(TEXT("The provider may set a different reach"), Action->IsInRange(FMath::Square(226.)));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicContextActionHoldTimingTest,
    "Mythic.World.Entity.ContextActions.AuthorityHoldTiming",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicContextActionHoldTimingTest::RunTest(
    const FString & /*Parameters*/) {
    using Rules = FMythicContextActionProjectionRules;
    TestTrue(TEXT("zero remains the canonical tap duration"),
             Rules::IsHoldDurationValid(0.0f));
    TestTrue(TEXT("an ordinary authored hold is valid"),
             Rules::IsHoldDurationValid(0.5f));
    TestTrue(TEXT("the minimum deliberate hold is valid"),
             Rules::IsHoldDurationValid(
                 Rules::HardMinimumHoldDurationSeconds));
    TestFalse(TEXT("a positive tap-like duration fails closed"),
              Rules::IsHoldDurationValid(
                  Rules::HardMinimumHoldDurationSeconds - 0.01f));
    TestFalse(TEXT("an excessive authored hold fails closed"),
              Rules::IsHoldDurationValid(
                  Rules::HardMaximumHoldDurationSeconds + 0.01f));
    TestFalse(TEXT("a nonfinite authored hold fails closed"),
              Rules::IsHoldDurationValid(
                  std::numeric_limits<float>::quiet_NaN()));

    TestFalse(TEXT("a tap cannot enter the delivery window"), Rules::CanWaitForHold(100., 100., .1f));
    TestFalse(TEXT("waiting is never longer than the press"), Rules::CanWaitForHold(100., 100.01, .1f));
    TestTrue(TEXT("a varying delay can be waited out"), Rules::CanWaitForHold(100., 102.28, 2.4f));
    TestFalse(TEXT("the exact deadline cannot reschedule itself"), Rules::CanWaitForHold(100., 100. + 2.4f, 2.4f));
    TestFalse(TEXT("a long abandoned press is never queued"), Rules::CanWaitForHold(100., 106., 2.4f));

    TestFalse(TEXT("a tap cannot satisfy the hold handshake"),
              Rules::IsHoldCompletionTimingValid(100.0, 100.0, 0.5f));
    TestFalse(TEXT("an early completion cannot bypass dwell"),
              Rules::IsHoldCompletionTimingValid(100.0, 100.46, 0.5f));
    TestTrue(TEXT("the authored dwell boundary completes"),
             Rules::IsHoldCompletionTimingValid(100.0, 100.5, 0.5f));
    TestFalse(TEXT("an abandoned hold cannot be replayed later"),
              Rules::IsHoldCompletionTimingValid(
                  100.0,
                  100.5 + Rules::HoldCompletionGraceSeconds + 0.01,
                  0.5f));
    TestFalse(TEXT("a reversed authority clock fails closed"),
              Rules::IsHoldCompletionTimingValid(101.0, 100.0, 0.5f));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicContextActionProjectionCapTest,
    "Mythic.World.Entity.ContextActions.DeterministicOfferCap",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicContextActionProjectionCapTest::RunTest(
    const FString & /*Parameters*/) {
    using namespace MythicContextActionProjectionTests;
    UObject *Outer = GetTransientPackage();
    FScopedAuthorityWorld Fixture;
    UWorld *World = Fixture.Get();
    AActor *Owner = World ? World->SpawnActor<AActor>() : nullptr;
    auto *Grants = Owner ? CreateGrantComponent(*Owner, TEXT("CappedGrants")) : nullptr;
    FMythicEntityPresentationInstance Subject;
    if (!TestTrue(TEXT("a viewer and a subject"), Grants && SpawnActivatedProvider(*World, 41, Subject))) return false;
    const TArray<FMythicWorldActionOffer> Offers{MakeOffer(*Outer, TAG_ContextActionProjectionTestLow, 1),
        MakeOffer(*Outer, TAG_ContextActionProjectionTestHigh, 10), MakeOffer(*Outer, TAG_ContextActionProjectionTestMid, 5)};
    TestTrue(TEXT("offers are projected"), Grants->AuthorityReplaceActionOffers(Subject, Offers, 2));
    FMythicReplicatedContextActionGrant Grant;
    TestEqual(TEXT("no more than the limit"), Grants->GetActionGrantsForSubject(Subject).Num(), 2);
    TestTrue(TEXT("the two with the highest priority"), Grants->FindActionGrant(Subject, TAG_ContextActionProjectionTestHigh, Grant)
        && Grants->FindActionGrant(Subject, TAG_ContextActionProjectionTestMid, Grant));

    UMythicContextActionProjectionPolicy *InvalidPolicy =
        NewObject<UMythicContextActionProjectionPolicy>(Outer);
    InvalidPolicy->MaximumProjectedOffers =
        FMythicContextActionProjectionRules::HardMaximumProjectedOffers + 1;
    TestFalse(TEXT("an authored cap above the native transport ceiling fails closed"),
              FMythicContextActionProjectionRules::BuildRuntimePolicy(
                  InvalidPolicy).bValid);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicContextActionStaleInstanceTest,
    "Mythic.World.Entity.ContextActions.StaleGenerationRejected",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicContextActionStaleInstanceTest::RunTest(
    const FString & /*Parameters*/) {
    using namespace MythicContextActionProjectionTests;
    FScopedAuthorityWorld Fixture;
    UWorld *World = Fixture.Get();
    UMythicEntityPresentationRegistry *Registry =
        World ? World->GetSubsystem<UMythicEntityPresentationRegistry>()
              : nullptr;
    if (!World || !Registry) {
        AddError(TEXT("the stale-instance authority fixture could not initialize"));
        return false;
    }

    const FMythicEntityPresentationInstance Current =
        Registry->AllocateAuthorityInstance(MakeEntityId(1));
    const FMythicEntityPresentationInstance Stale(
        Current.Handle, Current.EmbodimentGeneration + 1);
    TestTrue(TEXT("the fixture allocated a current public embodiment"),
             Current.IsValid());
    TestFalse(TEXT("a stale generation never equals the resolved embodiment"),
              FMythicContextActionProjectionRules::IsExactResolvedSubject(
                  Stale, Current));
    TestTrue(TEXT("the exact handle-generation pair remains eligible"),
             FMythicContextActionProjectionRules::IsExactResolvedSubject(
                 Current, Current));
    TestNull(TEXT("the stale generation cannot resolve through the registry"),
             Registry->ResolvePresentationComponent(Stale));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicContextActionOwnerIsolationRevocationTest,
    "Mythic.World.Entity.ContextActions.OwnerOnlyIsolationAndRevocation",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicContextActionOwnerIsolationRevocationTest::RunTest(
    const FString & /*Parameters*/) {
    using namespace MythicContextActionProjectionTests;

    UClass *GrantClass = UMythicEntityActionGrantComponent::StaticClass();
    GrantClass->SetUpRuntimeReplicationData();
    const FProperty *ReplicatedGrantsProperty = FindFProperty<FProperty>(
        GrantClass, TEXT("ReplicatedGrants"));
    TestNotNull(TEXT("the grant fast array is reflected for replication"),
                ReplicatedGrantsProperty);
    TArray<FLifetimeProperty> LifetimeProperties;
    const UObject *GrantCDO =
        GetDefault<UMythicEntityActionGrantComponent>();
    GrantCDO->GetLifetimeReplicatedProps(LifetimeProperties);
    const FLifetimeProperty *GrantLifetime =
        ReplicatedGrantsProperty
            ? LifetimeProperties.FindByPredicate(
                  [ReplicatedGrantsProperty](const FLifetimeProperty &Entry) {
                      return Entry.RepIndex
                             == ReplicatedGrantsProperty->RepIndex;
                  })
            : nullptr;
    TestNotNull(TEXT("the grant fast array has a lifetime replication rule"),
                GrantLifetime);
    TestEqual(TEXT("grants replicate only to their owning connection"),
              GrantLifetime ? GrantLifetime->Condition : COND_None,
              COND_OwnerOnly);

    FScopedAuthorityWorld Fixture;
    UWorld *World = Fixture.Get();
    UMythicEntityPresentationRegistry *Registry =
        World ? World->GetSubsystem<UMythicEntityPresentationRegistry>()
              : nullptr;
    AActor *OwnerA = World ? World->SpawnActor<AActor>() : nullptr;
    AActor *OwnerB = World ? World->SpawnActor<AActor>() : nullptr;
    if (!World || !Registry || !OwnerA || !OwnerB) {
        AddError(TEXT("the owner-isolation authority fixture could not initialize"));
        return false;
    }

    UMythicEntityActionGrantComponent *GrantsA =
        CreateGrantComponent(*OwnerA, TEXT("OwnerAGrants"));
    UMythicEntityActionGrantComponent *GrantsB =
        CreateGrantComponent(*OwnerB, TEXT("OwnerBGrants"));
    FMythicEntityPresentationInstance Subject;
    AMythicCharacter_Player *Provider =
        SpawnActivatedProvider(*World, 2, Subject);
    if (!GrantsA || !GrantsB || !Provider || !Subject.IsValid()) {
        AddError(TEXT("the owner-isolation provider fixture could not initialize"));
        return false;
    }
    const TArray<FMythicWorldActionOffer> Offers{MakeOffer(*Provider, TAG_ContextActionProjectionTestHigh, 10)};
    TestTrue(TEXT("authority writes the grant only to owner A"), GrantsA->AuthorityReplaceActionOffers(Subject, Offers, 4));

    FMythicReplicatedContextActionGrant Found;
    TestTrue(TEXT("owner A can query its exact current grant"),
             GrantsA->FindActionGrant(
                 Subject, TAG_ContextActionProjectionTestHigh, Found));
    TestFalse(TEXT("owner B has no cross-owner view of A's grant"),
              GrantsB->FindActionGrant(
                  Subject, TAG_ContextActionProjectionTestHigh, Found));
    TestEqual(TEXT("focus loss revokes every row for the exact subject"),
              GrantsA->AuthorityRevokeSubjectGrants(Subject), 1);
    TestFalse(TEXT("a revoked lease is no longer queryable"),
              GrantsA->FindActionGrant(
                  Subject, TAG_ContextActionProjectionTestHigh, Found));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicContextActionIssuerNonceConsumptionTest,
    "Mythic.World.Entity.ContextActions.IssuerNonceAtomicConsumption",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicContextActionIssuerNonceConsumptionTest::RunTest(
    const FString & /*Parameters*/) {
    using namespace MythicContextActionProjectionTests;

    FScopedAuthorityWorld Fixture;
    UWorld *World = Fixture.Get();
    AActor *Owner = World ? World->SpawnActor<AActor>() : nullptr;
    UMythicEntityActionGrantComponent *Grants = Owner
        ? CreateGrantComponent(*Owner, TEXT("NonceBoundGrants")) : nullptr;
    FMythicEntityPresentationInstance Subject;
    AMythicCharacter_Player *Provider = World
        ? SpawnActivatedProvider(*World, 11, Subject) : nullptr;
    if (!World || !Owner || !Grants || !Provider || !Subject.IsValid()) {
        AddError(TEXT("the nonce-bound issuer fixture could not initialize"));
        return false;
    }

    const TArray<FMythicWorldActionOffer> Offers{MakeOffer(*Provider, TAG_ContextActionProjectionTestHigh, 10)};
    UMythicContextActionDefinition *Definition = Offers[0].Definition;
    TestTrue(TEXT("an offer gets a lease"), Grants->AuthorityReplaceActionOffers(Subject, Offers, 4));

    FMythicReplicatedContextActionGrant Grant;
    TestTrue(TEXT("the minted lease is queryable"),
             Grants->FindActionGrant(
                 Subject, TAG_ContextActionProjectionTestHigh, Grant));
    const uint32 FirstNonce = Grant.OfferRevision;
    TestTrue(TEXT("the wire carries a nonzero opaque nonce"),
             FirstNonce != 0);
    TestTrue(TEXT("the nonce says nothing about the subject's revision"), FirstNonce != Offers[0].Revision);

    const double InitialWorldSeconds = World->GetTimeSeconds();
    TestTrue(TEXT("an unexpired lease refresh updates transport state"),
             Grants->AuthorityReplaceActionOffers(Subject, Offers, 4, InitialWorldSeconds + 100.0));
    TestTrue(TEXT("the refreshed lease remains queryable"),
             Grants->FindActionGrant(
                 Subject, TAG_ContextActionProjectionTestHigh, Grant));
    TestEqual(TEXT("an unchanged unexpired issuer keeps its hold nonce"),
              Grant.OfferRevision, FirstNonce);

    // Advance the authority clock without ticking the expiry timer, reproducing a hitch where refresh wins the next
    // callback. Renewal must mint a new nonce rather than resurrecting the client's already-expired lease.
    World->TimeSeconds = InitialWorldSeconds + 101.0;
    TestTrue(TEXT("an expired but unpruned row is replaced"),
             Grants->AuthorityReplaceActionOffers(Subject, Offers, 4, InitialWorldSeconds + 200.0));
    TestTrue(TEXT("the replacement lease is queryable"),
             Grants->FindActionGrant(
                 Subject, TAG_ContextActionProjectionTestHigh, Grant));
    const uint32 RenewedNonce = Grant.OfferRevision;
    TestTrue(TEXT("expired authority nonces are never resurrected"),
             RenewedNonce != 0 && RenewedNonce != FirstNonce);

    UMythicContextActionDefinition *Resolved = nullptr;
    uint32 Revision = 0;
    TestTrue(TEXT("the nonce finds the offer behind it"), Grants->AuthorityResolveActionGrantBinding(
        Subject, TAG_ContextActionProjectionTestHigh, RenewedNonce, Resolved, Revision));
    TestTrue(TEXT("that is the same action at the same revision"), Resolved == Definition && Revision == Offers[0].Revision);
    Resolved = nullptr;
    TestTrue(TEXT("the lease can be used up"), Grants->AuthorityConsumeActionGrantBinding(
        Subject, TAG_ContextActionProjectionTestHigh, RenewedNonce, Resolved, Revision));
    TestTrue(TEXT("using it names the action"), Resolved == Definition);
    TestFalse(TEXT("the consumed public lease is gone"),
              Grants->FindActionGrant(
                  Subject, TAG_ContextActionProjectionTestHigh, Grant));
    TestFalse(TEXT("the exact nonce cannot be consumed twice"),
              Grants->AuthorityConsumeActionGrantBinding(
                  Subject, TAG_ContextActionProjectionTestHigh, RenewedNonce, Resolved, Revision));

    TestTrue(TEXT("a fresh projection after consume mints a new lease"), Grants->AuthorityReplaceActionOffers(Subject, Offers, 4));
    TestTrue(TEXT("the fresh lease is queryable"),
             Grants->FindActionGrant(
                 Subject, TAG_ContextActionProjectionTestHigh, Grant));
    const uint32 SecondNonce = Grant.OfferRevision;
    TestTrue(TEXT("consumed nonces are never reused"),
             SecondNonce != 0 && SecondNonce != RenewedNonce);

    Definition->MaximumRangeCentimeters += 1.0f;
    TestFalse(TEXT("definition drift invalidates the retained signature"),
              Grants->AuthorityResolveActionGrantBinding(
                  Subject, TAG_ContextActionProjectionTestHigh, SecondNonce, Resolved, Revision));
    TestFalse(TEXT("signature drift revokes the stale public lease"),
              Grants->FindActionGrant(
                  Subject, TAG_ContextActionProjectionTestHigh, Grant));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicContextActionDuplicateOfferTest,
    "Mythic.World.Entity.ContextActions.DuplicateOffer",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicContextActionDuplicateOfferTest::RunTest(
    const FString & /*Parameters*/) {
    using namespace MythicContextActionProjectionTests;

    AddExpectedMessagePlain(TEXT("Two offers for one subject share the action"), ELogVerbosity::Warning,
        EAutomationExpectedMessageFlags::Contains, 3);
    FScopedAuthorityWorld Fixture;
    UWorld *World = Fixture.Get();
    AActor *Owner = World ? World->SpawnActor<AActor>() : nullptr;
    UMythicEntityActionGrantComponent *Grants = Owner
        ? CreateGrantComponent(*Owner, TEXT("DuplicateIssuerGrants")) : nullptr;
    FMythicEntityPresentationInstance Subject;
    AMythicCharacter_Player *Provider = World
        ? SpawnActivatedProvider(*World, 21, Subject) : nullptr;
    if (!World || !Owner || !Grants || !Provider || !Subject.IsValid()) {
        AddError(TEXT("the duplicate-issuer fixture could not initialize"));
        return false;
    }

    const auto First = MakeOffer(*Provider, TAG_ContextActionProjectionTestMid, 5);
    const auto Second = MakeOffer(*Provider, TAG_ContextActionProjectionTestMid, 6);
    const auto Other = MakeOffer(*Provider, TAG_ContextActionProjectionTestHigh, 10);
    FMythicReplicatedContextActionGrant Grant;
    for (const auto &Offers : {TArray{First, Second, Other}, TArray{Second, Other, First}}) {
        Grants->AuthorityReplaceActionOffers(Subject, Offers, 4);
        TestFalse(TEXT("two offers with one tag are both left out"),
            Grants->FindActionGrant(Subject, TAG_ContextActionProjectionTestMid, Grant));
        TestTrue(TEXT("the rest is still offered"), Grants->FindActionGrant(Subject, TAG_ContextActionProjectionTestHigh, Grant));
    }
    auto Refused = First;
    Refused.Refuse(CONTEXT_ACTION_REASON_UNAVAILABLE);
    Grants->AuthorityReplaceActionOffers(Subject, TArray{Refused, Second}, 4);
    TestFalse(TEXT("a refused offer still makes its tag unclear"),
        Grants->FindActionGrant(Subject, TAG_ContextActionProjectionTestMid, Grant));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicContextActionRegistryBarrierRevocationTest,
    "Mythic.World.Entity.ContextActions.RegistryAndRestoreBarrierRevocation",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicContextActionRegistryBarrierRevocationTest::RunTest(
    const FString & /*Parameters*/) {
    using namespace MythicContextActionProjectionTests;

    FScopedAuthorityWorld Fixture;
    UWorld *World = Fixture.Get();
    UMythicEntityPresentationRegistry *Registry = World
        ? World->GetSubsystem<UMythicEntityPresentationRegistry>() : nullptr;
    AActor *Owner = World ? World->SpawnActor<AActor>() : nullptr;
    UMythicEntityActionGrantComponent *Grants = Owner
        ? CreateGrantComponent(*Owner, TEXT("RegistryBarrierGrants")) : nullptr;
    FMythicEntityPresentationInstance SubjectA;
    FMythicEntityPresentationInstance SubjectB;
    AMythicCharacter_Player *ProviderA = World
        ? SpawnActivatedProvider(*World, 31, SubjectA) : nullptr;
    AMythicCharacter_Player *ProviderB = World
        ? SpawnActivatedProvider(*World, 32, SubjectB) : nullptr;
    if (!World || !Registry || !Owner || !Grants || !ProviderA || !ProviderB
        || !SubjectA.IsValid() || !SubjectB.IsValid()) {
        AddError(TEXT("the registry-barrier fixture could not initialize"));
        return false;
    }

    const TArray<FMythicWorldActionOffer> OffersA{MakeOffer(*ProviderA, TAG_ContextActionProjectionTestHigh, 10)};
    const TArray<FMythicWorldActionOffer> OffersB{MakeOffer(*ProviderB, TAG_ContextActionProjectionTestMid, 5)};
    TestTrue(TEXT("subject A receives its exact grant"), Grants->AuthorityReplaceActionOffers(SubjectA, OffersA, 4));
    TestTrue(TEXT("subject B receives an independent exact grant"), Grants->AuthorityReplaceActionOffers(SubjectB, OffersB, 4));

    ProviderA->GetEntityPresentationComponent_Implementation()
        ->AuthorityDeactivateEmbodiment();
    FMythicReplicatedContextActionGrant Grant;
    TestFalse(TEXT("unregister revokes subject A immediately"),
              Grants->FindActionGrant(
                  SubjectA, TAG_ContextActionProjectionTestHigh, Grant));
    TestTrue(TEXT("exact-instance unregister preserves subject B"),
             Grants->FindActionGrant(
                 SubjectB, TAG_ContextActionProjectionTestMid, Grant));

    Registry->ResetAuthorityPresentationEpoch();
    TestFalse(TEXT("the restore epoch barrier revokes every remaining exact grant"),
              Grants->FindActionGrant(
                  SubjectB, TAG_ContextActionProjectionTestMid, Grant));
    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
