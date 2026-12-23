#include "Misc/AutomationTest.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "GAS/Effects/MythicStatusGroupReservation.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/MythicTagComponent.h"
#include "Tests/Combat/MythicTestBody.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "GameplayEffect.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicStatusGroupReservationTest,"Mythic.Combat.StatusGroupReservation",
    EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FMythicStatusGroupReservationTest::RunTest(const FString&) {
    auto* Game=NewObject<UGameInstance>(GEngine); Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    auto* World=Game->GetWorld();
    auto* Player=World->SpawnActor<AMythicPlayerState>(); InitializeAbilityTestPlayer(Player);
    auto* Avatar=InitializeAbilityTestAvatar(Player);
    auto* ASC=Player->GetCombatComponent();
    auto* Registry=Game->GetSubsystem<UMythicStatusRegistry>();
    if (!TestNotNull(TEXT("production recipient initializes"),Avatar) || !TestNotNull(TEXT("canonical registry initializes"),Registry)) return false;
    auto CopyStatus=[&](const TCHAR* Name) {
        const auto* Original=Registry->FindStatus(FGameplayTag::RequestGameplayTag(Name));
        auto* Copy=Original ? DuplicateObject<UMythicStatusEffectDefinition>(Original,Game) : nullptr;
        if (Copy) Copy->bAllowSourceGroupRemoval=true;
        return Copy;
    };
    auto* Burn=CopyStatus(TEXT("Status.Type.Burn"));
    auto* Poison=CopyStatus(TEXT("Status.Type.Poison"));
    auto* Weaken=CopyStatus(TEXT("Status.Type.Weaken"));
    if (!TestNotNull(TEXT("Burn definition exists"),Burn) || !TestNotNull(TEXT("Poison definition exists"),Poison)
        || !TestNotNull(TEXT("Weaken definition exists"),Weaken)) return false;
    auto* SourceA=World->SpawnActor<AActor>();
    auto* SourceB=World->SpawnActor<AActor>();
    auto Apply=[&](UMythicStatusEffectDefinition* Definition,AActor* Source,float Seconds) {
        return UMythicStatusRegistry::ApplyStatusEffect(ASC,Definition,Source,Source,Seconds);
    };
    const auto Find = [&](const UMythicStatusEffectDefinition &Definition, const AActor *Source) -> TOptional<FMythicTimedStatus> {
        for (const auto &Active : FMythicTestBody::FindStatuses(*ASC, Definition)) {
            if (Active.Spec.Data->GetContext().GetInstigator() == Source) return Active;
        }
        return {};
    };
    const auto SecondsLeft = [World](const FMythicTimedStatus &Status) {
        return Status.Remaining(FTimespan::FromSeconds(UMythicClockSubsystem::Now(*World)));
    };
    const auto Damage = [](const FGameplayEffectSpec &Spec) {
        return Spec.GetSetByCallerMagnitude(GAS_SETBYCALLER_STATUS_DAMAGE, false, 0.f);
    };
    TArray<const UMythicStatusEffectDefinition*> Priority = {Burn, Poison, Weaken};
    for (const auto *Status : Registry->GetAllStatuses()) {
        if (!Priority.ContainsByPredicate([Status](const auto *Entry) { return Entry->StatusType == Status->StatusType; })) {
            Priority.Add(Status);
        }
    }
    TestFalse(TEXT("no affliction creates no reservation"),FMythicStatusGroupReservation::Reserve(ASC,Priority).IsValid());

    for (const float Roll:{7.0f,19.0f,31.0f}) {
        Burn->DamagePerTick.Min=Burn->DamagePerTick.Max=Roll;
        TestTrue(TEXT("uneven source A Burn applies"),Apply(Burn,SourceA,12));
    }
    TestTrue(TEXT("independent source B Burn applies"),Apply(Burn,SourceB,4));
    const auto A = Find(*Burn, SourceA), B = Find(*Burn, SourceB);
    if (!TestTrue(TEXT("each source has its own group"), A && B)) return false;
    const float DamageA = Damage(*A->Spec.Data);
    const FGameplayEffectSpec SpecB = *B->Spec.Data;
    const double RemainingB = SecondsLeft(*B);
    auto First=FMythicStatusGroupReservation::Reserve(ASC,Priority);
    auto Rival=FMythicStatusGroupReservation::Reserve(ASC,Priority);
    if (!TestTrue(TEXT("two observers may reserve the same current group"),First.IsValid() && Rival.IsValid())) return false;
    bool bRemovedA = false;
    FMythicStatusGroupRemoval Reentrant,ReentrantRival;
    const auto Reentry = UMythicTagComponent::OnSources(*ASC, Burn->GrantedStateTag).AddLambda([&](FGameplayTag, int32) {
        bRemovedA = !Find(*Burn, SourceA);
        Reentrant = First->Consume();
        ReentrantRival = Rival->Consume();
    });
    const auto Receipt=First->Consume();
    UMythicTagComponent::OnSources(*ASC, Burn->GrantedStateTag).Remove(Reentry);
    TestTrue(TEXT("one exact removal receipt is returned"),Receipt.bRemoved && Receipt.ReceiptId.IsValid());
    TestEqual(TEXT("all three source A members are reported"),Receipt.StackCount,3);
    TestEqual(TEXT("exact aggregate survives into descriptive receipt"),Receipt.DamagePerTick,DamageA);
    TestTrue(TEXT("A listener sees the exact group leave"), bRemovedA);
    TestFalse(TEXT("reentry cannot consume twice"),Reentrant.bRemoved);
    TestFalse(TEXT("another reservation cannot consume while listeners run"),ReentrantRival.bRemoved);
    TestFalse(TEXT("repeat cannot replay a receipt"),First->Consume().bRemoved);
    TestFalse(TEXT("rival reservation cannot remove another source"),Rival->Consume().bRemoved);
    TestFalse(TEXT("source A's group was removed"), Find(*Burn, SourceA).IsSet());
    const auto Kept = Find(*Burn, SourceB);
    if (!TestTrue(TEXT("source B's own group remains"), Kept && Kept->Handle == B->Handle)) return false;
    TestTrue(TEXT("source B context remains identical"), Kept->Spec.Data->GetContext().Get() == SpecB.GetContext().Get());
    TestEqual(TEXT("source B keeps its time"), SecondsLeft(*Kept), RemainingB, static_cast<double>(UE_KINDA_SMALL_NUMBER));
    TestEqual(TEXT("source B stack count unchanged"), Kept->Spec.Data->GetStackCount(), SpecB.GetStackCount());
    TestEqual(TEXT("source B magnitude unchanged"), Damage(*Kept->Spec.Data), Damage(SpecB));

    for (int32 Index=0;Index<3;++Index) TestTrue(TEXT("restore capped A group"),Apply(Burn,SourceA,12));
    auto Capped=FMythicStatusGroupReservation::Reserve(ASC,Priority);
    if (!TestTrue(TEXT("capped group is reservable"),Capped.IsValid())) return false;
    TestTrue(TEXT("at-cap refresh applies at the same world time"),Apply(Burn,SourceA,12));
    TestFalse(TEXT("at-cap refresh invalidates even when stack count and time are unchanged"),Capped->IsCurrent());
    TestFalse(TEXT("stale reservation cannot consume refreshed state"),Capped->Consume().bRemoved);

    auto SourceDies=FMythicStatusGroupReservation::Reserve(ASC,Priority);
    if (!TestTrue(TEXT("valid group reserves before source death"),SourceDies.IsValid())) return false;
    SourceA->Destroy();
    TestTrue(TEXT("old recipient-owned affliction remains removable after source destruction"),SourceDies->Consume().bRemoved);
    TestTrue(TEXT("other source remains after source destruction removal"), Find(*Burn, SourceB).IsSet());

    TestTrue(TEXT("longer Poison applies alongside shorter Burn"),Apply(Poison,SourceB,20));
    auto Ordered=FMythicStatusGroupReservation::Reserve(ASC,Priority);
    if (!TestTrue(TEXT("ordered group reserves"),Ordered.IsValid())) return false;
    TestTrue(TEXT("family priority wins before cross-family duration"),Ordered->Consume().Definition==Burn);
    FMythicTestBody::ClearStatuses(*ASC);

    TestTrue(TEXT("source B Poison applies"),Apply(Poison,SourceB,5));
    Poison->bAllowSourceGroupRemoval=false;
    TestFalse(TEXT("definition must explicitly permit group removal"),FMythicStatusGroupReservation::Reserve(ASC,Priority).IsValid());
    Poison->bAllowSourceGroupRemoval=true;
    auto External=FMythicStatusGroupReservation::Reserve(ASC,Priority);
    if (!TestTrue(TEXT("explicitly permitted source-isolated Poison reserves"),External.IsValid())) return false;
    FMythicTestBody::ClearStatuses(*ASC);
    TestFalse(TEXT("external cleanse invalidates the reservation"),External->Consume().bRemoved);

    auto* SourceC=World->SpawnActor<AActor>();
    TestTrue(TEXT("Weaken applies from the first source"),Apply(Weaken,SourceB,5));
    const auto Shared = Find(*Weaken, SourceB);
    if (!TestTrue(TEXT("Weaken groups by target"), Shared
        && Shared->Spec.Data->Def->GetStackingType() == EGameplayEffectStackingType::AggregateByTarget)) return false;
    TestTrue(TEXT("the second source refreshes Weaken"),Apply(Weaken,SourceC,12));
    const auto Refreshed = Find(*Weaken, SourceC);
    TestTrue(TEXT("both appliers share one group"), Refreshed && Refreshed->Handle == Shared->Handle);
    TestFalse(TEXT("opt-in cannot isolate a shared effect"),FMythicStatusGroupReservation::Reserve(ASC,Priority).IsValid());
    const auto Rejected = Find(*Weaken, SourceC);
    TestTrue(TEXT("the shared group survives rejection"), Rejected && Rejected->Handle == Shared->Handle);
    FMythicTestBody::ClearStatuses(*ASC);
    TestTrue(TEXT("a timed group applies"),Apply(Poison,SourceB,5));
    auto Expiring=FMythicStatusGroupReservation::Reserve(ASC,Priority);
    if (!TestTrue(TEXT("unexpired finite group reserves"),Expiring.IsValid())) return false;
    TestTrue(TEXT("the group runs out"), FMythicTestBody::Expire(*ASC, *Poison));
    TestFalse(TEXT("natural expiry cannot produce a later removal receipt"),Expiring->Consume().bRemoved);
    FMythicTestBody::ClearStatuses(*ASC);

    TestTrue(TEXT("final Poison applies"),Apply(Poison,SourceB,5));
    auto Incarnation=FMythicStatusGroupReservation::Reserve(ASC,Priority);
    auto* Presentation=Avatar->FindComponentByClass<UMythicEntityPresentationComponent>();
    if (!TestTrue(TEXT("recipient lease and real presentation exist"),Incarnation.IsValid() && Presentation)) return false;
    Presentation->AuthorityDeactivateEmbodiment();
    TestFalse(TEXT("recipient incarnation loss invalidates removal"),Incarnation->Consume().bRemoved);
    TestFalse(TEXT("a body that leaves play takes its statuses with it"),Find(*Poison, SourceB).IsSet());
    return true;
}
#endif
