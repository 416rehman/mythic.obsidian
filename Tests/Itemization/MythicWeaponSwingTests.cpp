#include "Misc/AutomationTest.h"

#include <limits>

#if WITH_DEV_AUTOMATION_TESTS

#include "GAS/Abilities/MythicAnimNotify_SphereOverlap.h"
#include "Animation/AnimMontage.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GAS/Abilities/MythicDamageContainer.h"
#include "GAS/Combat/MythicAttackActions.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/Combat/MythicSwingContacts.h"
#include "Itemization/Affixes/MythicItemizationDataRegistrySubsystem.h"
#include "Itemization/Inventory/Fragments/Actionable/MythicWeaponActionContract.h"
#include "Itemization/Inventory/Fragments/Actionable/WeaponSecondaryAttackFragment.h"
#include "Itemization/ItemizationSubsystem.h"
#include "MassCommonFragments.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "Misc/ScopeExit.h"
#include "Tests/Itemization/MythicNpcEquipmentFixture.h"
#include "GameFramework/Actor.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/MythicTags_Inventory.h"
#include "Itemization/Storage/MythicStorageContainer.h"
#include "Resources/MythicResourceISM.h"
#include "Components/StaticMeshComponent.h"
#include "Settings/MythicCombatSettings.h"
#include "Tests/Itemization/MythicWeaponAttackTestTypes.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicWeaponAttackTypedConfigTest,
    "Mythic.Itemization.WeaponSwing.TypedLiveConfiguration",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicWeaponAttackTypedConfigTest::RunTest(const FString &Parameters) {
    const FProperty *AttackConfigProperty = FindFProperty<FProperty>(
        UAttackFragment::StaticClass(),
        GET_MEMBER_NAME_CHECKED(UAttackFragment, AttackConfig));
    TestNotNull(TEXT("AttackConfig remains reflected"), AttackConfigProperty);
    if (AttackConfigProperty) {
        TestTrue(TEXT("AttackConfig remains owner-replicated"),
                 AttackConfigProperty->HasAnyPropertyFlags(CPF_Net));
        TestFalse(TEXT("immutable AttackConfig is not revived from a save"),
                  AttackConfigProperty->HasAnyPropertyFlags(CPF_SaveGame));
        TestTrue(TEXT("Blueprint can inspect AttackConfig"),
                 AttackConfigProperty->HasAnyPropertyFlags(CPF_BlueprintVisible));
        TestTrue(TEXT("Blueprint cannot mutate AttackConfig"),
                 AttackConfigProperty->HasAnyPropertyFlags(CPF_BlueprintReadOnly));
    }

    const UScriptStruct *ConfigStruct = FAttackConfig::StaticStruct();
    for (TFieldIterator<FClassProperty> ClassField(ConfigStruct); ClassField; ++ClassField) {
        AddError(FString::Printf(TEXT("Attack data should not select a class through %s"), *ClassField->GetName()));
    }

    const FProperty *MontageProperty = FindFProperty<FProperty>(
        ConfigStruct, GET_MEMBER_NAME_CHECKED(FAttackConfig, AttackMontage));
    TestNotNull(TEXT("AttackMontage remains reflected"), MontageProperty);
    if (MontageProperty) {
        TestFalse(TEXT("AttackMontage is live definition configuration"),
                  MontageProperty->HasAnyPropertyFlags(CPF_SaveGame));
        TestTrue(TEXT("Blueprint cannot replace AttackMontage at runtime"),
                 MontageProperty->HasAnyPropertyFlags(CPF_BlueprintReadOnly));
    }

    return true;
}

namespace {
void CheckWeaponTimeline(FAutomationTestBase &Test, UGameInstance &Game) {
    using namespace UE::MassAbilities;
    auto *Items = Game.GetSubsystem<UItemizationSubsystem>();
    auto *Stats = Game.GetSubsystem<UMythicItemizationDataRegistrySubsystem>();
    auto *Mass = Game.GetWorld()->GetSubsystem<UMassEntitySubsystem>();
    if (!Test.TestTrue(TEXT("The catalog and Mass are available"), Items && Stats && Mass)) return;
    auto &Manager = Mass->GetMutableEntityManager();
    const UScriptStruct *Types[]{FTransformFragment::StaticStruct()};
    const auto Entity = Manager.CreateEntity(Manager.CreateArchetype(MakeArrayView(Types)));
    ON_SCOPE_EXIT { Manager.DestroyEntity(Entity); };
    const auto Owner = MythicMassCombat::Participant(Entity);

    MythicMassCombat::FAttackActions Schedule;
    FText Error;
    if (!Test.TestTrue(TEXT("Attack Speed controls the timeline"), Schedule.Prepare(*Stats, Error))) return;
    FTimespan Now = FTimespan::Zero();
    uint64 Sequence = 0;
    bool bPrimary = false, bHeavy = false;
    for (const auto *Item : Items->GetItemDefinitions()) {
        if (!Item) continue;
        for (const auto &Fragment : Item->Fragments) {
            const auto *Attack = Cast<UAttackFragment>(Fragment);
            if (!Attack) continue;
            const auto *Montage = Attack->AttackConfig.AttackMontage.Get();
            const auto *Heavy = Cast<UWeaponSecondaryAttackFragment>(Attack);
            if (!Test.TestNotNull(*Item->GetName(), Montage)) return;
            const float Rate = Heavy ? Heavy->AttackRateMultiplier : 1.f;
            for (int32 Section = 0; Section < Montage->GetNumSections(); ++Section) {
                const int32 Action = Schedule.BindWeapon(*Attack, *Montage, Section);
                if (!Test.TestTrue(TEXT("Binding a section again reuses its timing"),
                    Action != INDEX_NONE && Schedule.BindWeapon(*Attack, *Montage, Section) == Action)) return;
                const auto *Expected = Attack->GetRuntimeSection(Montage->GetSectionName(Section));
                FActionHandle Handle;
                if (!Test.TestTrue(TEXT("The Mass entity starts a swing without a pawn"),
                    Expected && Schedule.Start(Owner, {}, Action, ++Sequence, Rate, Handle))) return;
                FTimespan Duration;
                FMassAbilityAmount::ReadTime(Expected->DurationSeconds / double(Rate), Duration);
                int32 Sample = 0;
                bool bComplete = false;
                FActionEvent Event;
                while (Schedule.Runtime.Poll(Now + Duration, Event)) {
                    if (!Test.TestTrue(TEXT("Only the current swing delivers events"),
                        Event.Handle == Handle && Event.Source == Owner && !bComplete)) return;
                    if (Event.Stage == EActionStage::Signal) {
                        if (!Test.TestTrue(TEXT("An extra signal cannot create a hit"), Expected->AuthorizedHitSamples.IsValidIndex(Sample))) return;
                        const auto &Point = Expected->AuthorizedHitSamples[Sample];
                        FTimespan Offset;
                        FMassAbilityAmount::ReadTime(Point.OffsetSeconds / double(Rate), Offset);
                        Test.TestTrue(TEXT("Each authored contact fires at its scaled time"),
                            Event.Time == Now + Offset && Schedule.Sample(Action, Sample) == Point.Notify.Get());
                        ++Sample;
                    }
                    if (Event.Stage == EActionStage::Completed) bComplete = Event.Time == Now + Duration;
                }
                Test.TestTrue(TEXT("Recovery ends after the last sample"),
                    bComplete && Sample == Expected->AuthorizedHitSamples.Num() && Sample > 0);
                Test.TestTrue(TEXT("Release the grant once"), Schedule.Runtime.Revoke(Handle.Grant)
                    && !Schedule.Runtime.Revoke(Handle.Grant));
                Now += Duration;
                bPrimary |= !Heavy;
                bHeavy |= Heavy != nullptr;
            }
        }
    }
    Test.TestTrue(TEXT("The catalog exercised primary and heavy swings"), bPrimary && bHeavy);
    Test.AddInfo(FString::Printf(TEXT("Mass ran %llu weapon and tool sections"), Sequence));
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicWeaponAttackSequenceTest,
    "Mythic.Itemization.WeaponSwing.AuthoredTiming",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWeaponAttackSequenceTest::RunTest(const FString &) {
    ADD_LATENT_AUTOMATION_COMMAND(MythicNpcPossessionTests::FWaitForCatalog(*this, CheckWeaponTimeline));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicWeaponAttackSourceDomainTest,
    "Mythic.Itemization.WeaponSwing.ExactSourceAndTargetDomains",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicWeaponAttackSourceDomainTest::RunTest(
    const FString &Parameters) {
    using EDomain = EMythicAttackSourceDomain;

    AMythicStorageContainer *ItemOwner =
        NewObject<AMythicStorageContainer>(GetTransientPackage());
    UMythicItemInstance *Item = NewObject<UMythicItemInstance>(ItemOwner);
    Item->SetOwner(ItemOwner);
    UItemDefinition *Definition = NewObject<UItemDefinition>(ItemOwner);
    Definition->StackSizeMax = 1;
    Definition->ItemType = ITEMIZATION_TYPE_EQUIPMENT_WEAPON_SWORD;
    Item->InitializeFixtureForTests(Definition, 1, 1);
    UAttackFragment *AttackFragment = NewObject<UAttackFragment>(Item);
    AttackFragment->SetOwnerItemInstance(Item);

    TestEqual(TEXT("a weapon child tag resolves from the equipped item"),
              MythicWeaponAction::ResolveAttackSourceDomain(
                  AttackFragment),
              EDomain::Weapon);

    Definition->ItemType = ITEMIZATION_TYPE_EQUIPMENT_TOOL_PICKAXE;
    TestEqual(TEXT("a tool resolves as its own harvest source, so a weaponless player can still work a node"),
              MythicWeaponAction::ResolveAttackSourceDomain(
                  AttackFragment),
              EDomain::HarvestTool);

    Item->AddTag(ITEMIZATION_TYPE_EQUIPMENT_WEAPON_SWORD);
    TestEqual(TEXT("an item claiming both source domains is rejected"),
              MythicWeaponAction::ResolveAttackSourceDomain(
                  AttackFragment),
              EDomain::Invalid);
    Item->RemoveTag(ITEMIZATION_TYPE_EQUIPMENT_WEAPON_SWORD);

    Definition->ItemType = ITEMIZATION_TYPE_EQUIPMENT_GEAR_HEAD;
    TestEqual(TEXT("a non-attack item domain is rejected"),
              MythicWeaponAction::ResolveAttackSourceDomain(AttackFragment),
              EDomain::Invalid);

    const FGameplayTag Root = ITEMIZATION_TYPE_EQUIPMENT_WEAPON;
    const FGameplayTagContainer Filter(Root);
    auto CheckSealedType = [&](const FGameplayTagContainer &Sealed) {
        FGameplayTagContainer Probe;
        Item->GetTypeProbe(Probe);
        const auto WeaponTags = Probe.Filter(Filter);
        FGameplayTagContainer Appended;
        Item->AppendTypeTags(Appended, Root);
        TestTrue(TEXT("the selected branch agrees with the full probe"), Appended == WeaponTags);
        TestEqual(TEXT("domain matches the probe including inherited parents"), Item->HasTypeTag(Root), Probe.HasTag(Root));
        TestEqual(TEXT("sealed tags agree in both directions"), Item->MatchesTypeTags(Root, Sealed), Sealed.Filter(Filter) == WeaponTags);
    };
    FGameplayTagContainer Sealed(ITEMIZATION_TYPE_EQUIPMENT_GEAR_HEAD);
    CheckSealedType(Sealed);
    Definition->ItemType = ITEMIZATION_TYPE_EQUIPMENT_WEAPON_SWORD;
    CheckSealedType(Sealed);
    Sealed.AddTag(Definition->ItemType);
    CheckSealedType(Sealed);
    Sealed.AddTag(Root);
    CheckSealedType(Sealed);
    Sealed.RemoveTag(Root);
    Item->AddTag(ITEMIZATION_TYPE_EQUIPMENT_WEAPON_AXE);
    CheckSealedType(Sealed);
    Sealed.AddTag(ITEMIZATION_TYPE_EQUIPMENT_WEAPON_AXE);
    CheckSealedType(Sealed);
    Definition->ItemType = ITEMIZATION_TYPE_EQUIPMENT_WEAPON_AXE;
    CheckSealedType(Sealed);
    Sealed.RemoveTag(ITEMIZATION_TYPE_EQUIPMENT_WEAPON_SWORD);
    CheckSealedType(Sealed);
    Item->RemoveTag(ITEMIZATION_TYPE_EQUIPMENT_WEAPON_AXE);
    TestEqual(TEXT("a fragment without live item provenance is rejected"),
              MythicWeaponAction::ResolveAttackSourceDomain(
                  NewObject<UAttackFragment>(GetTransientPackage())),
              EDomain::Invalid);

    TestTrue(TEXT("weapons accept a living target"),
             MythicWeaponAction::IsTargetAllowedForSourceDomain(
                 EDomain::Weapon, true, false, false));
    TestTrue(TEXT("the weapon is the only attacker, so it reaches a destructible-only target"),
             MythicWeaponAction::IsTargetAllowedForSourceDomain(
                 EDomain::Weapon, false, true, false));
    TestTrue(TEXT("weapons preserve a harvestable contact for Requires Tool feedback"),
             MythicWeaponAction::IsTargetAllowedForSourceDomain(
                 EDomain::Weapon, false, true, true));
    TestTrue(TEXT("a target that is both living and destructible still accepts the weapon"),
             MythicWeaponAction::IsTargetAllowedForSourceDomain(
                 EDomain::Weapon, true, true, false));
    TestFalse(TEXT("an ambiguous source can never accept a target"),
              MythicWeaponAction::IsTargetAllowedForSourceDomain(
                  EDomain::Invalid, true, true, false));

    TestTrue(TEXT("a tool reaches a harvestable node"),
             MythicWeaponAction::IsTargetAllowedForSourceDomain(
                 EDomain::HarvestTool, false, false, true));
    TestFalse(TEXT("a tool can never reach a living target"),
              MythicWeaponAction::IsTargetAllowedForSourceDomain(
                  EDomain::HarvestTool, true, false, false));
    TestFalse(TEXT("a tool can never reach a plain destructible"),
              MythicWeaponAction::IsTargetAllowedForSourceDomain(
                  EDomain::HarvestTool, false, true, false));
    TestFalse(TEXT("a tool contacting a living target beside a node is still refused the kill"),
              MythicWeaponAction::IsTargetAllowedForSourceDomain(
                  EDomain::HarvestTool, true, true, false));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicWeaponAttackRuntimeQueryGuardTest,
    "Mythic.Itemization.WeaponSwing.RuntimeQueryFailsClosed",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicWeaponAttackRuntimeQueryGuardTest::RunTest(
    const FString &Parameters) {
    const FCollisionObjectQueryParams ObjectTypes =
        UMythicAnimNotify_SphereOverlap::BuildRuntimeObjectQueryParams();
    TestTrue(TEXT("canonical overlap mask includes Destructible resources"),
             (ObjectTypes.GetQueryBitfield64()
              & static_cast<int64>(ECC_TO_BITFIELD(ECC_Destructible))) != 0);
    TestTrue(TEXT("finite positive query data is accepted"),
             UMythicAnimNotify_SphereOverlap::IsRuntimeQueryConfigurationValid(
                 100.0f, FVector::ZeroVector, 0));
    TestFalse(TEXT("a zero radius is rejected"),
              UMythicAnimNotify_SphereOverlap::IsRuntimeQueryConfigurationValid(
                  0.0f, FVector::ZeroVector, 0));
    TestFalse(TEXT("a non-finite radius is rejected"),
              UMythicAnimNotify_SphereOverlap::IsRuntimeQueryConfigurationValid(
                  std::numeric_limits<float>::infinity(),
                  FVector::ZeroVector, 0));
    TestFalse(TEXT("a non-finite offset is rejected"),
              UMythicAnimNotify_SphereOverlap::IsRuntimeQueryConfigurationValid(
                  100.0f,
                  FVector(std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0),
                  0));
    TestFalse(TEXT("a corrupt negative target cap is rejected"),
              UMythicAnimNotify_SphereOverlap::IsRuntimeQueryConfigurationValid(
                  100.0f, FVector::ZeroVector, -1));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicWeaponAttackTargetNormalizationTest,
    "Mythic.Itemization.WeaponSwing.TargetsAreCanonical",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicWeaponAttackTargetNormalizationTest::RunTest(
    const FString &Parameters) {
    AActor *Avatar = NewObject<AActor>(GetTransientPackage());
    AActor *Target = NewObject<AActor>(GetTransientPackage());
    AActor *SecondTarget = NewObject<AActor>(GetTransientPackage());

    TArray<FHitResult> Hits;
    Hits.Emplace(Target, nullptr, FVector(1.0, 0.0, 0.0), FVector::ForwardVector);
    Hits.Emplace(Target, nullptr, FVector(2.0, 0.0, 0.0), FVector::ForwardVector);
    TestFalse(TEXT("The source cannot strike itself"), MythicWeaponAction::IsHitAllowed(
        FHitResult(Avatar, nullptr, FVector::ZeroVector, FVector::ForwardVector), EMythicAttackSourceDomain::Weapon, Avatar));
    Hits.AddDefaulted();
    Hits.Emplace(SecondTarget, nullptr, FVector(3.0, 0.0, 0.0),
                 FVector::ForwardVector);

    FMythicSwingContacts Contacts;
    Contacts.TakeNew(Hits, 0);
    TestEqual(TEXT("Only the first valid contact with each target survives"), Hits.Num(), 2);
    if (Hits.Num() == 2) {
        TestEqual(TEXT("the first target occurrence wins"), Hits[0].GetActor(),
                  Target);
        TestEqual(TEXT("stable source ordering is preserved"),
                  Hits[1].GetActor(), SecondTarget);
    }

    if (Hits.Num() != 2) return false;
    auto First = TArray<FHitResult>{Hits[0]};
    auto Next = Hits;
    FMythicSwingContacts Sweep;
    Sweep.TakeNew(First, 0);
    Sweep.TakeNew(Next, 0);
    TestTrue(TEXT("contact on the right leaves the center available once"),
        First.Num() == 1 && Next.Num() == 1 && Next[0].GetActor() == SecondTarget);
    Next = Hits;
    Sweep.TakeNew(Next, 0);
    TestTrue(TEXT("the last sample cannot hit either target again"), Next.IsEmpty());
    FMythicSwingContacts Limited;
    Limited.TakeNew(First, 1);
    Next = Hits;
    Limited.TakeNew(Next, 1);
    TestTrue(TEXT("a limit applies across the whole section"), Next.IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicWeaponAttackInstanceIdentityTest,
    "Mythic.Itemization.WeaponSwing.DestructibleInstanceIdentity",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicWeaponAttackInstanceIdentityTest::RunTest(
    const FString &Parameters) {
    AActor *Avatar = NewObject<AActor>(GetTransientPackage());
    AActor *ResourceOwner = NewObject<AActor>(GetTransientPackage());
    UMythicResourceISM *FirstISM =
        NewObject<UMythicResourceISM>(ResourceOwner);
    UMythicResourceISM *SecondISM =
        NewObject<UMythicResourceISM>(ResourceOwner);

    const auto MakeResourceHit =
        [ResourceOwner](UMythicResourceISM *Component,
                        const int32 InstanceIndex,
                        const double X) {
            FHitResult Hit(ResourceOwner, Component, FVector(X, 0.0, 0.0),
                           FVector::ForwardVector);
            Hit.Item = InstanceIndex;
            return Hit;
        };

    TArray<FHitResult> ResourceHits{
        MakeResourceHit(FirstISM, 4, 1.0),
        MakeResourceHit(FirstISM, 4, 2.0),
        MakeResourceHit(FirstISM, 5, 3.0),
        MakeResourceHit(SecondISM, 4, 4.0)};
    FMythicSwingContacts Nodes;
    Nodes.TakeNew(ResourceHits, 0);
    auto Mixed = ResourceHits;
    Mixed.Emplace(NewObject<AActor>(GetTransientPackage()), nullptr, FVector::ZeroVector, FVector::ForwardVector);
    FMythicSwingContacts ResourceSweep;
    ResourceSweep.TakeNew(Mixed, 1);
    TestEqual(TEXT("a node and a combat target have independent section limits"), Mixed.Num(), 2);
    ResourceSweep.TakeNew(Mixed, 0);
    TestTrue(TEXT("neither repeats on the return stroke"), Mixed.IsEmpty());
    TestEqual(TEXT("only the same component and instance index deduplicate"),
              ResourceHits.Num(), 3);
    if (ResourceHits.Num() == 3) {
        TestEqual(TEXT("the first occurrence of an instance wins"),
                  ResourceHits[0].ImpactPoint.X, 1.0);
        TestEqual(TEXT("another instance on the same ISM is preserved"),
                  ResourceHits[1].Item, 5);
        TestEqual(TEXT("the same index on another ISM is preserved"),
                  ResourceHits[2].GetComponent(),
                  static_cast<UPrimitiveComponent *>(SecondISM));
    }

    AActor *OrdinaryActor = NewObject<AActor>(GetTransientPackage());
    const auto ResourceHit = MakeResourceHit(FirstISM, 7, 1.0);
    TestTrue(TEXT("A weapon can reach a resource for harvest feedback"),
        MythicWeaponAction::IsHitAllowed(ResourceHit, EMythicAttackSourceDomain::Weapon, Avatar));
    TestFalse(TEXT("An ordinary actor cannot become a damage target"),
        MythicWeaponAction::IsHitAllowed(FHitResult(OrdinaryActor, nullptr, FVector::ZeroVector, FVector::ForwardVector),
            EMythicAttackSourceDomain::Weapon, Avatar));
    TestTrue(TEXT("The exact node on the second component was recorded"),
        Nodes.Contains(FMythicSwingTarget::FromHit(MakeResourceHit(SecondISM, 4, 9.0))));
    TestFalse(TEXT("A hit on another component cannot claim a new node"),
        Nodes.Contains(FMythicSwingTarget::FromHit(MakeResourceHit(SecondISM, 5, 9.0))));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicWeaponAttackUnrelatedProxyTest,
    "Mythic.Itemization.WeaponSwing.UnrelatedDestructibleProxyRejected",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicWeaponAttackUnrelatedProxyTest::RunTest(
    const FString &Parameters) {
    AActor *Avatar = NewObject<AActor>(GetTransientPackage());
    AActor *ResourceOwner = NewObject<AActor>(GetTransientPackage());
    UMythicResourceISM *DestructibleComponent =
        NewObject<UMythicResourceISM>(ResourceOwner);
    UStaticMeshComponent *UnrelatedProxy =
        NewObject<UStaticMeshComponent>(ResourceOwner);
    ResourceOwner->AddOwnedComponent(DestructibleComponent);
    ResourceOwner->AddOwnedComponent(UnrelatedProxy);

    FHitResult ExactDestructibleHit(
        ResourceOwner, DestructibleComponent, FVector(1.0, 0.0, 0.0),
        FVector::ForwardVector);
    ExactDestructibleHit.Item = 12;
    FHitResult UnrelatedProxyHit(
        ResourceOwner, UnrelatedProxy, FVector(2.0, 0.0, 0.0),
        FVector::ForwardVector);
    UnrelatedProxyHit.Item = 12;
    TestFalse(TEXT("the typed resolver rejects an unrelated proxy"),
              FMythicDestructibleTargetIdentity::Resolve(UnrelatedProxyHit)
                  .IsValid());

    TestFalse(TEXT("A sibling destructible cannot authorize a proxy hit"),
        MythicWeaponAction::IsHitAllowed(UnrelatedProxyHit, EMythicAttackSourceDomain::Weapon, Avatar));

    const auto Node = FMythicSwingTarget::FromHit(ExactDestructibleHit);
    const auto Proxy = FMythicSwingTarget::FromHit(UnrelatedProxyHit);
    TestTrue(TEXT("The proxy keeps its own identity and cannot claim a resource hit"),
        Node.IsValid() && Proxy.IsValid() && Node != Proxy);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicWeaponAttackActorDestructibleIdentityTest,
    "Mythic.Itemization.WeaponSwing.ActorDestructibleIgnoresHitItem",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicWeaponAttackActorDestructibleIdentityTest::RunTest(
    const FString &Parameters) {
    AActor *Avatar = NewObject<AActor>(GetTransientPackage());
    AMythicWeaponAttackActorDestructibleTestFixture *DestructibleActor =
        NewObject<AMythicWeaponAttackActorDestructibleTestFixture>(
            GetTransientPackage());

    const auto MakeActorHit =
        [DestructibleActor](const int32 Item, const double X) {
            FHitResult Hit(DestructibleActor, nullptr, FVector(X, 0.0, 0.0),
                           FVector::ForwardVector);
            Hit.Item = Item;
            return Hit;
        };

    const FMythicDestructibleTargetIdentity ActorIdentity =
        FMythicDestructibleTargetIdentity::Resolve(MakeActorHit(3, 1.0));
    TestEqual(TEXT("the typed resolver selects the destructible actor"),
              ActorIdentity.TargetObject,
              static_cast<const UObject *>(DestructibleActor));
    TestEqual(TEXT("actor-backed destructibles have no instance index"),
              ActorIdentity.InstanceIndex, INDEX_NONE);
    TestFalse(TEXT("actor-backed destructibles are not per-instance"),
              ActorIdentity.bPerInstance);

    TArray<FHitResult> ActorHits{
        MakeActorHit(3, 1.0), MakeActorHit(47, 2.0)};
    TestTrue(TEXT("A weapon can strike an actor-backed destructible"),
        MythicWeaponAction::IsHitAllowed(ActorHits[0], EMythicAttackSourceDomain::Weapon, Avatar));
    FMythicSwingContacts Contacts;
    Contacts.TakeNew(ActorHits, 0);
    TestEqual(TEXT("Hit.Item cannot split one actor-backed destructible"),
              ActorHits.Num(), 1);
    if (ActorHits.Num() == 1) {
        TestEqual(TEXT("the first actor hit geometry wins"),
                  ActorHits[0].ImpactPoint.X, 1.0);
    }

    TestTrue(TEXT("A different Item on the same actor cannot earn another hit"),
        Contacts.Contains(FMythicSwingTarget::FromHit(MakeActorHit(99, 9.0))));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicDamageContainerExactDestructibleRoutingTest,
    "Mythic.Itemization.WeaponSwing.DamageContainerExactDestructibleRouting",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicDamageContainerExactDestructibleRoutingTest::RunTest(
    const FString &Parameters) {
    AActor *ResourceOwner = NewObject<AActor>(GetTransientPackage());
    UMythicResourceISM *ExactDestructible =
        NewObject<UMythicResourceISM>(ResourceOwner);
    UMythicResourceISM *SiblingDestructible =
        NewObject<UMythicResourceISM>(ResourceOwner);
    UStaticMeshComponent *UnrelatedProxy =
        NewObject<UStaticMeshComponent>(ResourceOwner);
    ResourceOwner->AddOwnedComponent(ExactDestructible);
    ResourceOwner->AddOwnedComponent(SiblingDestructible);
    ResourceOwner->AddOwnedComponent(UnrelatedProxy);

    FHitResult ExactHit(
        ResourceOwner, ExactDestructible, FVector(11.0, 12.0, 13.0),
        FVector::ForwardVector);
    ExactHit.Item = 23;
    const FMythicDestructibleTargetIdentity ExactIdentity =
        FMythicDestructibleTargetIdentity::Resolve(ExactHit);
    TestEqual(TEXT("the typed resolver selects the exact hit component"),
              ExactIdentity.TargetObject,
              static_cast<const UObject *>(ExactDestructible));
    TestEqual(TEXT("the typed resolver retains the component instance"),
              ExactIdentity.InstanceIndex, 23);
    TestTrue(TEXT("component-backed destructibles are per-instance"),
             ExactIdentity.bPerInstance);
    FMythicDamageContainerSpec ExactSpec;
    ExactSpec.AddTargets(TArray<FHitResult>{ExactHit}, TArray<AActor *>());
    TestEqual(TEXT("an exact component hit enters destructible dispatch"),
              ExactSpec.DestructibleTargetsHandle.Num(), 1);
    TestEqual(TEXT("an exact component hit never enters living dispatch"),
              ExactSpec.TargetsHandle.Num(), 0);
    const FGameplayAbilityTargetData *ExactTargetData =
        ExactSpec.DestructibleTargetsHandle.Num() > 0
            ? ExactSpec.DestructibleTargetsHandle.Get(0)
            : nullptr;
    const FHitResult *RoutedExactHit =
        ExactTargetData ? ExactTargetData->GetHitResult() : nullptr;
    if (TestNotNull(TEXT("destructible dispatch retains single-hit target data"),
                    RoutedExactHit)) {
        TestEqual(TEXT("destructible dispatch retains the exact component"),
                  RoutedExactHit->GetComponent(),
                  static_cast<UPrimitiveComponent *>(ExactDestructible));
        TestEqual(TEXT("destructible dispatch retains the exact instance"),
                  RoutedExactHit->Item, 23);
        TestEqual(TEXT("destructible dispatch retains canonical geometry"),
                  RoutedExactHit->ImpactPoint, FVector(11.0, 12.0, 13.0));
    }

    FHitResult ProxyHit(
        ResourceOwner, UnrelatedProxy, FVector(21.0, 22.0, 23.0),
        FVector::ForwardVector);
    ProxyHit.Item = 23;
    FMythicDamageContainerSpec ProxySpec;
    ProxySpec.AddTargets(TArray<FHitResult>{ProxyHit}, TArray<AActor *>());
    TestEqual(TEXT("a sibling destructible cannot hijack proxy dispatch"),
              ProxySpec.DestructibleTargetsHandle.Num(), 0);
    TestEqual(TEXT("an unrelated proxy remains ordinary hit target data"),
              ProxySpec.TargetsHandle.Num(), 1);
    const FGameplayAbilityTargetData *ProxyTargetData =
        ProxySpec.TargetsHandle.Num() > 0
            ? ProxySpec.TargetsHandle.Get(0)
            : nullptr;
    const FHitResult *RoutedProxyHit =
        ProxyTargetData ? ProxyTargetData->GetHitResult() : nullptr;
    if (TestNotNull(TEXT("ordinary dispatch also retains exact hit data"),
                    RoutedProxyHit)) {
        TestEqual(TEXT("ordinary dispatch retains the proxy component"),
                  RoutedProxyHit->GetComponent(),
                  static_cast<UPrimitiveComponent *>(UnrelatedProxy));
        TestEqual(TEXT("ordinary dispatch retains the proxy Item payload"),
                  RoutedProxyHit->Item, 23);
    }

    AMythicWeaponAttackActorDestructibleTestFixture *ActorDestructible =
        NewObject<AMythicWeaponAttackActorDestructibleTestFixture>(
            GetTransientPackage());
    FHitResult ActorHit(
        ActorDestructible, nullptr, FVector(31.0, 32.0, 33.0),
        FVector::ForwardVector);
    ActorHit.Item = 41;
    FMythicDamageContainerSpec ActorSpec;
    ActorSpec.AddTargets(TArray<FHitResult>{ActorHit}, TArray<AActor *>());
    TestEqual(TEXT("an actor implementation enters destructible dispatch"),
              ActorSpec.DestructibleTargetsHandle.Num(), 1);
    const FGameplayAbilityTargetData *ActorTargetData =
        ActorSpec.DestructibleTargetsHandle.Num() > 0
            ? ActorSpec.DestructibleTargetsHandle.Get(0)
            : nullptr;
    const FHitResult *RoutedActorHit =
        ActorTargetData ? ActorTargetData->GetHitResult() : nullptr;
    if (TestNotNull(TEXT("actor destructible retains its canonical hit"),
                    RoutedActorHit)) {
        TestEqual(TEXT("actor destructible hit payload is not rewritten"),
                  RoutedActorHit->Item, 41);
        TestEqual(TEXT("actor destructible geometry is not rewritten"),
                  RoutedActorHit->ImpactPoint, FVector(31.0, 32.0, 33.0));
    }

    FMythicDamageContainerSpec ActorOnlySpec;
    ActorOnlySpec.AddTargets(TArray<FHitResult>(),
                             TArray<AActor *>{ResourceOwner});
    TestEqual(TEXT("actor-only data cannot infer a component destructible"),
              ActorOnlySpec.DestructibleTargetsHandle.Num(), 0);
    TestEqual(TEXT("actor-only data retains its exact actor semantics"),
              ActorOnlySpec.TargetsHandle.Num(), 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicWeaponMeleeChannelsTest,
    "Mythic.Itemization.WeaponSwing.MeleeChannels",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicWeaponMeleeChannelsTest::RunTest(
    const FString & /*Parameters*/) {
    const FCollisionObjectQueryParams ObjectTypes =
        UMythicAnimNotify_SphereOverlap::BuildRuntimeObjectQueryParams();
    const int64 Mask = ObjectTypes.GetQueryBitfield64();
    TestEqual(TEXT("melee overlap excludes ECC_WorldStatic"),
              (Mask & static_cast<int64>(ECC_TO_BITFIELD(ECC_WorldStatic))), int64(0));
    for (const ECollisionChannel Configured :
         GetDefault<UMythicCombatSettings>()->CombatQuery.MeleeObjectTypes) {
        TestTrue(TEXT("melee overlap enables configured object channel"),
                 (Mask & static_cast<int64>(ECC_TO_BITFIELD(Configured))) != 0);
    }
    return true;
}

#endif
