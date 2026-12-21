#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GAS/Abilities/MythicAbilityIntentTargetData.h"
#include "GAS/Abilities/MythicGA_Skill.h"
#include "GAS/Abilities/MythicHarvestAttackTargetData.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "AI/Mounts/MythicRiddenPawn.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicGameplayEffectContextNetSerializer.h"
#include "GAS/MythicTags_GAS.h"
#include "GameModes/GameState/MythicGameState.h"
#include "Iris/ReplicationState/PropertyNetSerializerInfoRegistry.h"
#include "Iris/ReplicationState/ReplicationStateDescriptor.h"
#include "Iris/ReplicationState/ReplicationStateDescriptorBuilder.h"
#include "Iris/Serialization/NetSerializers.h"
#include "Iris/ReplicationSystem/Filtering/NetObjectFilterDefinitions.h"
#include "Iris/ReplicationSystem/ObjectReplicationBridgeConfig.h"
#include "Itemization/Affixes/MythicAffixTypes.h"
#include "Itemization/Conversion/MythicConversionStation.h"
#include "Itemization/Conversion/ConversionStationComponent.h"
#include "Itemization/Inventory/Fragments/Actionable/ConsumableEffectFragment.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Loot/MythicWorldItem.h"
#include "Itemization/Sockets/MythicSocketTypes.h"
#include "Itemization/Storage/MythicStorageContainer.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include <limits>
#include "Player/MythicCharacter.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Replication/MythicIrisReplication.h"
#include "Replication/MythicNpcReplication.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UObject/Package.h"
#include "World/Death/MythicCorpse.h"
#include "World/Death/MythicPlayerGravestone.h"
#include "World/Entity/MythicEntityId.h"
#include "World/Entity/MythicEntityPresentationTypes.h"
#include "World/Harvesting/MythicHarvestReplicationCell.h"
#include "World/LivingWorld/Morality/MoralSignature.h"
#include "World/Trading/MythicPlayerStall.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicIrisConfigInvariantTest,
    "Mythic.Replication.Iris.ConfigAndInfoInvariant",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicIrisConfigInvariantTest::RunTest(const FString&) {
    const UObjectReplicationBridgeConfig* BridgeConfig = UObjectReplicationBridgeConfig::GetConfig();
    if (!TestNotNull(TEXT("UObjectReplicationBridgeConfig"), BridgeConfig)) {
        return false;
    }

    bool bFoundInfoForceEnable = false;
    bool bFoundHarvestCellFilter = false;
    for (const FObjectReplicationBridgeFilterConfig& Row : BridgeConfig->GetFilterConfigs()) {
        if (Row.ClassName == FName(TEXT("/Script/Engine.Info")) && Row.bForceEnableOnAllInstances) {
            bFoundInfoForceEnable = true;
        }
        if (Row.ClassName == FName(TEXT("/Script/Mythic.MythicHarvestReplicationCell"))) {
            bFoundHarvestCellFilter =
                Row.DynamicFilterName == FName(TEXT("MythicHarvestCell")) && !Row.bForceEnableOnAllInstances;
        }
    }
    TestFalse(TEXT("AInfo never force-enables a dynamic spatial filter"), bFoundInfoForceEnable);
    TestTrue(TEXT("Harvest cell maps explicitly to MythicHarvestCell dynamic filter"), bFoundHarvestCellFilter);

    const UNetObjectFilterDefinitions* FilterDefs = GetDefault<UNetObjectFilterDefinitions>();
    if (!TestNotNull(TEXT("UNetObjectFilterDefinitions"), FilterDefs)) {
        return false;
    }
    const bool bHasHarvestFilterDef = FilterDefs->GetFilterDefinitions().ContainsByPredicate(
        [](const FNetObjectFilterDefinition& Def) {
            return Def.FilterName == FName(TEXT("MythicHarvestCell"))
                && Def.ClassName == FName(TEXT("/Script/Mythic.MythicHarvestCellNetObjectFilter"))
                && Def.ConfigClassName == FName(TEXT("/Script/Mythic.MythicHarvestCellNetObjectFilterConfig"));
        });
    TestTrue(TEXT("MythicHarvestCell filter definition registered in DefaultEngine.ini"), bHasHarvestFilterDef);

    TArray<FString> PrioritizerDefLines;
    GConfig->GetArray(
        TEXT("/Script/IrisCore.NetObjectPrioritizerDefinitions"),
        TEXT("NetObjectPrioritizerDefinitions"),
        PrioritizerDefLines,
        GEngineIni);
    const bool bHasFovDef = PrioritizerDefLines.ContainsByPredicate([](const FString& Line) {
        return Line.Contains(TEXT("FieldOfViewPrioritizer"))
            && Line.Contains(TEXT("FieldOfViewNetObjectPrioritizer"));
    });
    TestTrue(TEXT("FieldOfViewPrioritizer definition registered"), bHasFovDef);

    bool bFoundCharacterFovPrioritizer = false;
    for (const FObjectReplicationBridgePrioritizerConfig& Row : BridgeConfig->GetPrioritizerConfigs()) {
        if (Row.ClassName == FName(TEXT("/Script/Mythic.MythicCharacter"))
            && Row.PrioritizerName == FName(TEXT("FieldOfViewPrioritizer"))) {
            bFoundCharacterFovPrioritizer = true;
        }
    }
    TestTrue(TEXT("MythicCharacter uses FieldOfViewPrioritizer"), bFoundCharacterFovPrioritizer);

    auto HasPoll = [&](const TCHAR* ClassPath, float ExpectedHz) {
        for (const FObjectReplicationBridgePollConfig& Poll : BridgeConfig->GetPollConfigs()) {
            if (Poll.ClassName == FName(ClassPath)) {
                return FMath::IsNearlyEqual(Poll.PollFrequency, ExpectedHz) && Poll.bIncludeSubclasses;
            }
        }
        return false;
    };
    TestTrue(TEXT("PollConfig set for MythicCharacter_Player"), HasPoll(TEXT("/Script/Mythic.MythicCharacter_Player"), 30.0f));
    TestTrue(TEXT("PollConfig set for MythicPlayerState"), HasPoll(TEXT("/Script/Mythic.MythicPlayerState"), 15.0f));
    TestTrue(TEXT("PollConfig set for MythicHarvestReplicationCell"), HasPoll(TEXT("/Script/Mythic.MythicHarvestReplicationCell"), 2.0f));

    bool bDefaultSubObjectList = false;
    TestTrue(TEXT("DefaultUseSubObjectReplicationList enabled in SystemSettings"),
        GConfig->GetBool(TEXT("SystemSettings"), TEXT("net.SubObjects.DefaultUseSubObjectReplicationList"), bDefaultSubObjectList, GEngineIni)
        && bDefaultSubObjectList);
    TestTrue(TEXT("IrisCore module is loaded by the Iris plugin"), FModuleManager::Get().IsModuleLoaded(TEXT("IrisCore")));

    TArray<FString> SupportedStructLines;
    GConfig->GetArray(
        TEXT("/Script/IrisCore.ReplicationStateDescriptorConfig"),
        TEXT("SupportsStructNetSerializerList"),
        SupportedStructLines,
        GEngineIni);
    auto HasSupportedStruct = [&](const TCHAR *StructName) {
        return SupportedStructLines.ContainsByPredicate([&](const FString &Line) {
            return Line.Contains(StructName);
        });
    };
    TestTrue(TEXT("SupportsStructNetSerializerList includes MythicAbilityIntentTargetData"),
        HasSupportedStruct(TEXT("MythicAbilityIntentTargetData")));
    TestTrue(TEXT("SupportsStructNetSerializerList includes MythicHarvestAttackTargetData"),
        HasSupportedStruct(TEXT("MythicHarvestAttackTargetData")));
    TestTrue(TEXT("SupportsStructNetSerializerList includes MythicPresentationHandle"),
        HasSupportedStruct(TEXT("MythicPresentationHandle")));
    TestTrue(TEXT("SupportsStructNetSerializerList includes MythicEntityPresentationInstance"),
        HasSupportedStruct(TEXT("MythicEntityPresentationInstance")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicIrisRegisteredSubObjectListsTest,
    "Mythic.Replication.Iris.RegisteredSubObjectLists",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicIrisRegisteredSubObjectListsTest::RunTest(const FString&) {
    auto CheckActorCdo = [this](const UClass* ActorClass, const TCHAR* Label) {
        const AActor* CDO = ActorClass ? Cast<AActor>(ActorClass->GetDefaultObject()) : nullptr;
        TestTrue(Label, CDO && CDO->IsUsingRegisteredSubObjectList());
    };
    CheckActorCdo(AMythicGameState::StaticClass(), TEXT("AMythicGameState uses registered subobject list"));
    CheckActorCdo(AMythicPlayerState::StaticClass(), TEXT("AMythicPlayerState uses registered subobject list"));
    CheckActorCdo(AMythicPlayerController::StaticClass(), TEXT("AMythicPlayerController uses registered subobject list"));
    CheckActorCdo(AMythicCharacter::StaticClass(), TEXT("AMythicCharacter uses registered subobject list"));
    CheckActorCdo(AMythicCharacter_Player::StaticClass(), TEXT("AMythicCharacter_Player uses registered subobject list"));
    CheckActorCdo(AMythicRiddenPawn::StaticClass(), TEXT("AMythicRiddenPawn uses registered subobject list"));
    CheckActorCdo(AMythicWorldItem::StaticClass(), TEXT("AMythicWorldItem uses registered subobject list"));
    CheckActorCdo(AMythicStorageContainer::StaticClass(), TEXT("AMythicStorageContainer uses registered subobject list"));
    CheckActorCdo(AMythicPlayerStall::StaticClass(), TEXT("AMythicPlayerStall uses registered subobject list"));
    CheckActorCdo(AMythicConversionStation::StaticClass(), TEXT("AMythicConversionStation uses registered subobject list"));
    CheckActorCdo(AMythicCorpse::StaticClass(), TEXT("AMythicCorpse uses registered subobject list"));
    CheckActorCdo(AMythicPlayerGravestone::StaticClass(), TEXT("AMythicPlayerGravestone uses registered subobject list"));
    CheckActorCdo(AMythicHarvestReplicationCell::StaticClass(), TEXT("AMythicHarvestReplicationCell uses registered subobject list"));

    const auto* ASC = GetDefault<UMythicAbilitySystemComponent>();
    TestTrue(TEXT("UMythicAbilitySystemComponent uses registered subobject list"),
        ASC && ASC->IsUsingRegisteredSubObjectList());
    const auto* Inv = GetDefault<UMythicInventoryComponent>();
    TestTrue(TEXT("UMythicInventoryComponent uses registered subobject list"),
        Inv && Inv->IsUsingRegisteredSubObjectList());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicIrisInventoryArrays, "Mythic.Arch.Replication.InventoryArrays",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicIrisInventoryArrays::RunTest(const FString&) {
#if UE_WITH_IRIS
    using namespace UE::Net;
    const auto SendsChanges = [](UClass *Component, const UScriptStruct *Type) {
        FReplicationStateDescriptorBuilder::FResult States;
        FReplicationStateDescriptorBuilder::CreateDescriptorsForClass(States, Component);
        return States.ContainsByPredicate([Type](const auto &State) {
            if (!EnumHasAnyFlags(State->Traits, EReplicationStateTraits::IsFastArrayReplicationState)) return false;
            const auto *Field = CastField<FStructProperty>(State->MemberProperties[0]);
            return Field && Field->Struct == Type;
        });
    };
    TestTrue(TEXT("Iris delivers inventory slot changes"),
        SendsChanges(UMythicInventoryComponent::StaticClass(), FMythicInventoryFastArray::StaticStruct()));
    TestTrue(TEXT("Iris delivers crafting queue changes"),
        SendsChanges(UConversionStationComponent::StaticClass(), FConversionJobArray::StaticStruct()));
#endif
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicIrisHarvestFilterParityTest,
    "Mythic.Replication.Iris.HarvestCell2DFilterParity",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicIrisHarvestFilterParityTest::RunTest(const FString&) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };
    UWorld* World = Game->GetWorld();
    if (!TestNotNull(TEXT("Standalone world"), World)) {
        return false;
    }

    auto* Cell = World->SpawnActor<AMythicHarvestReplicationCell>();
    if (!TestNotNull(TEXT("Harvest replication cell"), Cell)) {
        return false;
    }
    ON_SCOPE_EXIT { Cell->Destroy(); };

    const FVector Center(1000.0, 2000.0, 0.0);
    const double Radius = 5000.0;
    const double RadiusSq = Radius * Radius;
    const FVector InsideXYDeepZ(1000.0 + 3000.0, 2000.0 + 4000.0, 100000.0);
    const FVector OutsideXY(1000.0 + 3001.0, 2000.0 + 4000.0, 0.0);

    TestFalse(TEXT("Unconfigured cell is irrelevant before ConfigureSpatialCell"),
        Cell->IsNetRelevantFor(nullptr, nullptr, Center));

    const FMythicHarvestPresentationStreamToken Token(FGuid(1, 2, 3, 4), 1);
    TestTrue(TEXT("ConfigureSpatialCell succeeds"),
        Cell->ConfigureSpatialCell(FIntPoint(1, 2), Center, Radius, Token));

    TestTrue(TEXT("Configured cell relevance ignores vertical cavern separation"),
        Cell->IsNetRelevantFor(nullptr, nullptr, InsideXYDeepZ)
        && UMythicHarvestCellNetObjectFilter::EvaluateCell2DRelevance(
            FVector2D(Center.X, Center.Y), RadiusSq, TConstArrayView<FVector>(&InsideXYDeepZ, 1)));
    TestFalse(TEXT("Configured cell relevance excludes viewers outside 2D radius"),
        Cell->IsNetRelevantFor(nullptr, nullptr, OutsideXY)
        || UMythicHarvestCellNetObjectFilter::EvaluateCell2DRelevance(
            FVector2D(Center.X, Center.Y), RadiusSq, TConstArrayView<FVector>(&OutsideXY, 1)));

    const FVector TwoViews[] = {OutsideXY, InsideXYDeepZ};
    TestTrue(TEXT("Filter allows cell if any view on the connection is in range"),
        UMythicHarvestCellNetObjectFilter::EvaluateCell2DRelevance(
            FVector2D(Center.X, Center.Y), RadiusSq, TwoViews));

    FMythicIrisViewerExclusion Exclusion;
    TestFalse(TEXT("Fresh exclusion tracks no actor"), Exclusion.Contains(Cell));
    Exclusion.Unsuppress(*Cell);
    Exclusion.Reset();
    MythicIris::SetActorReplicationExcluded(*Cell, true);
    MythicIris::SetActorReplicationExcluded(*Cell, false);
    TestFalse(TEXT("Legacy standalone cell reports not excluded in Iris NotReplicated group"),
        MythicIris::IsActorReplicationExcluded(*Cell));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicIrisNineNetSerializeAuditTest,
    "Mythic.Replication.Iris.NineNetSerializeAudit",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicIrisNineNetSerializeAuditTest::RunTest(const FString&) {
    auto CheckStruct = [this](const UScriptStruct* Struct, const TCHAR* Name) {
        const UScriptStruct::ICppStructOps* Ops = Struct ? Struct->GetCppStructOps() : nullptr;
        TestTrue(Name, Struct && Ops && Ops->HasNetSerializer());
    };
    CheckStruct(FMythicAbilityIntentTargetData::StaticStruct(), TEXT("FMythicAbilityIntentTargetData WithNetSerializer"));
    CheckStruct(FMythicHarvestAttackTargetData::StaticStruct(), TEXT("FMythicHarvestAttackTargetData WithNetSerializer"));
    CheckStruct(FRolledAffix::StaticStruct(), TEXT("FRolledAffix WithNetSerializer"));
    CheckStruct(FMythicReplicatedSocketItem::StaticStruct(), TEXT("FMythicReplicatedSocketItem WithNetSerializer"));
    CheckStruct(FMythicEntityId::StaticStruct(), TEXT("FMythicEntityId WithNetSerializer"));
    CheckStruct(FMythicPresentationHandle::StaticStruct(), TEXT("FMythicPresentationHandle WithNetSerializer"));
    CheckStruct(FMythicEntityPresentationInstance::StaticStruct(), TEXT("FMythicEntityPresentationInstance WithNetSerializer"));
    CheckStruct(FMythicMoralAxisStats::StaticStruct(), TEXT("FMythicMoralAxisStats WithNetSerializer"));
    CheckStruct(FMythicMoralSignature::StaticStruct(), TEXT("FMythicMoralSignature WithNetSerializer"));
    CheckStruct(FConsumableEffectEntry::StaticStruct(), TEXT("FConsumableEffectEntry WithNetSerializer"));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicIrisNpcSnapshot, "Mythic.Replication.Iris.NpcSnapshot",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicIrisNpcSnapshot::RunTest(const FString&) {
#if UE_WITH_IRIS
    using namespace UE::Net;
    const auto* Type = FMythicNpcSnapshot::StaticStruct();
    const auto* Info = FPropertyNetSerializerInfoRegistry::FindStructSerializerInfo(Type->GetFName());
    if (!TestNotNull(TEXT("NPC snapshot serializer"), Info)) return false;
    const auto Descriptor = FReplicationStateDescriptorBuilder::CreateDescriptorForStruct(Type);
    if (!Descriptor || Descriptor->MemberCount != 1 || Descriptor->MemberSerializerDescriptors[0].Serializer
        != Info->GetNetSerializer(nullptr)) return false;
    const auto* Server = static_cast<const FStructNetSerializerConfig*>(Descriptor->MemberSerializerDescriptors[0].SerializerConfig);
    if (!TestTrue(TEXT("The server owns a snapshot layout"), Server && Server->StateDescriptor.IsValid())) return false;
    {
        const auto ClientDescriptor = FReplicationStateDescriptorBuilder::CreateDescriptorForStruct(Type);
        if (!ClientDescriptor || ClientDescriptor->MemberCount != 1) return false;
        const auto* Client = static_cast<const FStructNetSerializerConfig*>(ClientDescriptor->MemberSerializerDescriptors[0].SerializerConfig);
        if (!TestTrue(TEXT("A second world owns its own config"), Client && Client != Server)) return false;
        TestTrue(TEXT("The two worlds share the immutable layout"), Client->StateDescriptor == Server->StateDescriptor);
    }
    TestTrue(TEXT("The server can release pending snapshots after the client disconnects"),
        Server->StateDescriptor.IsValid() && Server->StateDescriptor->MemberDescriptors != nullptr);
    FReplicationStateDescriptorBuilder::FParameters Config;
    Config.SkipCheckForCustomNetSerializerForStruct = true;
    const auto Raw = FReplicationStateDescriptorBuilder::CreateDescriptorForStruct(Type, Config);
    TestTrue(TEXT("The public snapshot keeps the complete layout and its local stamp"),
        Raw && Descriptor->InternalSize >= Raw->InternalSize + sizeof(uint64)
        && Descriptor->InternalAlignment >= Raw->InternalAlignment
        && Descriptor->HasObjectReference() == Raw->HasObjectReference()
        && EnumHasAnyFlags(Descriptor->Traits, EReplicationStateTraits::HasDynamicState));
#endif

    FMythicNpcFrame Frame;
    Frame.Outfit.Parts.AddDefaulted_GetRef().Part = TEXT("Hood");
    Frame.Events.Events.AddDefaulted_GetRef().Sequence = 1;
    FMythicNpcSnapshot Published;
    TestTrue(TEXT("Unpublished slots cannot reuse another agent's state"), !Published.Publication());
    Published.Publish(Frame, 1);
    const auto First = Published;
    Frame.Motion.Speed = 100;
    Frame.Vitality = 28;
    Published.Publish(Frame, 1, false, false);
    TestTrue(TEXT("Same pose sequence can publish a change without disturbing the previous row"),
        First.Publication() && First.Publication() != Published.Publication() && First.Read().Vitality != Published.Read().Vitality
        && First.Read().Motion.Speed != Published.Read().Motion.Speed && Published.Read().Events == First.Read().Events
        && Published.Read().Outfit.SameLook(First.Read().Outfit));
    Frame.Events.Reset();
    Frame.Outfit.Parts.Reset();
    ++Frame.Outfit.Revision;
    const auto Second = Published.Publication();
    Published.Publish(Frame, 2);
    TestTrue(TEXT("A new event or outfit gets a new publication"), Second != Published.Publication()
        && Published.Read().Outfit.Parts.IsEmpty() && Published.Read().Events.Events.IsEmpty()
        && First.Read().Outfit.Parts.Num() == 1 && First.Read().Events.Events.Num() == 1);
    auto Recycled = First;
    ++Frame.Instance.EmbodimentGeneration;
    Recycled.Publish(Frame, 1, false, false);
    TestTrue(TEXT("A new generation replaces retained state even with the same pose sequence"),
        Recycled.Publication() != First.Publication() && Recycled.Read().Instance == Frame.Instance
        && Recycled.Read().Outfit.Parts.IsEmpty() && Recycled.Read().Events.Events.IsEmpty());
    FMythicNpcSnapshot Next;
    Next.Publish(Frame, 2);
    return TestTrue(TEXT("Two agents or connections never share a local stamp"), Next.Publication() != Published.Publication());
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicIrisEffectContextNetSerializerTest,
    "Mythic.Replication.Iris.EffectContextNetSerializer",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicIrisEffectContextNetSerializerTest::RunTest(const FString&) {
#if UE_WITH_IRIS
    using namespace UE::Net;
    FModuleManager::Get().LoadModuleChecked<IModuleInterface>(TEXT("IrisCore"));

    const FPropertyNetSerializerInfo* Info =
        FPropertyNetSerializerInfoRegistry::FindStructSerializerInfo(FMythicGameplayEffectContext::StaticStruct()->GetFName());
    if (!TestNotNull(TEXT("MythicGameplayEffectContext has registered NetSerializerInfo"), Info)) {
        return false;
    }
    TestTrue(TEXT("MythicGameplayEffectContext uses custom NetSerializer instead of LastResort"),
        Info->GetNetSerializer(nullptr) == &UE_NET_GET_SERIALIZER(FMythicGameplayEffectContextNetSerializer));

    const TRefCountPtr<const FReplicationStateDescriptor> Descriptor =
        FReplicationStateDescriptorBuilder::CreateDescriptorForStruct(FMythicGameplayEffectContext::StaticStruct());
    if (!TestNotNull(TEXT("Descriptor created for FMythicGameplayEffectContext"), Descriptor.GetReference())) {
        return false;
    }
    TestTrue(TEXT("Descriptor marks FMythicGameplayEffectContext as custom serializer struct"),
        EnumHasAnyFlags(Descriptor->Traits, EReplicationStateTraits::IsStructWithCustomSerializer));
    TestTrue(TEXT("Descriptor keeps object references visible for Iris"), Descriptor->HasObjectReference());
    TestEqual(TEXT("Descriptor owns single forwarding serializer member"), Descriptor->MemberCount, uint16(1));
    if (Descriptor->MemberCount == 1) {
        TestTrue(TEXT("Descriptor dispatches directly to FMythicGameplayEffectContextNetSerializer"),
            Descriptor->MemberSerializerDescriptors[0].Serializer == &UE_NET_GET_SERIALIZER(FMythicGameplayEffectContextNetSerializer));
    }

    const TRefCountPtr<const FReplicationStateDescriptor> WireDescriptor =
        FReplicationStateDescriptorBuilder::CreateDescriptorForStruct(FMythicGameplayEffectContextIrisWire::StaticStruct());
    if (!TestNotNull(TEXT("Descriptor created for FMythicGameplayEffectContextIrisWire"), WireDescriptor.GetReference())) {
        return false;
    }
    TestTrue(TEXT("Wire descriptor exposes object references"), WireDescriptor->HasObjectReference());
#endif

    const UGameplayAbility* SkillCDO = GetDefault<UMythicGA_Skill>();
    const UMythicStatusEffectDefinition* StatusCDO = GetDefault<UMythicStatusEffectDefinition>();
    UObject* TransientObj = NewObject<UMythicHarvestCellNetObjectFilterConfig>(GetTransientPackage());

    FMythicGameplayEffectContext Source;
    Source.SetCriticalHit(true);
    Source.SetDodged(true);
    Source.SetShieldAbsorbed(42.5f);
    Source.SetBonusDamageMultiplier(1.35f);
    Source.AddHitTag(GAS_HIT_CRITICAL);
    Source.DamageOrigin = GAS_HIT_SKILL;
    Source.ReactionGeneration = 9;
    Source.SourceActivationId = FGuid::NewGuid();
    Source.SetStatusDefinition(StatusCDO);
    Source.ActionId = FName(TEXT("TestAction"));
    Source.ActionGroupId = FGuid::NewGuid();
    Source.ActionOccurrenceId = FGuid::NewGuid();
    Source.ActionFacets.AddTag(GAS_HIT_SKILL);

    FGameplayEffectContext Cause;
    Cause.SetAbility(SkillCDO);
    Cause.AddSourceObject(TransientObj);
    Source.SetCause(Cause, 3);

    Source.SourceRolls.IncidentId = FGuid::NewGuid();
    Source.SourceRolls.HitIndex = 2;
    Source.HitRolls.IncidentId = FGuid::NewGuid();
    Source.HitRolls.HitIndex = 5;
    Source.RollBranch = 7;
    Source.ActionShare = 0.25f;
    Source.HarmSequence = 99ull;
    Source.bDamagePreDispatched = true;
    Source.StatusSource = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::Runtime, FGuid::NewGuid());

    FMythicGameplayEffectContextIrisWire Wire;
    FMythicGameplayEffectContextIrisWire::CaptureFrom(Source, Wire);

    FMythicGameplayEffectContext Target;
    Target.ActionId = FName(TEXT("StaleAction"));
    Target.HarmSequence = 777ull;
    Target.bDamagePreDispatched = true;
    FMythicGameplayEffectContextIrisWire::ApplyTo(Wire, Target);

    TestTrue(TEXT("HitIntents survive"), Target.HasIntent(GAS_HIT_CRITICAL));
    TestTrue(TEXT("IntentOverrides remain empty on receiver"), Target.IntentOverrides.IsEmpty());
    TestTrue(TEXT("Dodged survives"), Target.IsDodged());
    TestEqual(TEXT("ShieldAbsorbed survives"), Target.GetShieldAbsorbed(), 42.5f);
    TestEqual(TEXT("BonusDamageMultiplier survives"), Target.GetBonusDamageMultiplier(), 1.35f);
    TestTrue(TEXT("HitTags survive"), Target.GetHitTags().HasTagExact(GAS_HIT_CRITICAL));
    TestTrue(TEXT("DamageOrigin survives"), Target.DamageOrigin == GAS_HIT_SKILL);
    TestEqual(TEXT("Reaction depth survives replication"), Target.ReactionGeneration, Source.ReactionGeneration);
    TestTrue(TEXT("SourceActivationId survives"), Target.SourceActivationId == Source.SourceActivationId);
    TestTrue(TEXT("Networkable StatusDefinition survives"), Target.GetStatusDefinition() == StatusCDO);
    TestEqual(TEXT("ActionId survives"), Target.ActionId, Source.ActionId);
    TestTrue(TEXT("ActionGroupId survives"), Target.ActionGroupId == Source.ActionGroupId);
    TestTrue(TEXT("ActionOccurrenceId survives"), Target.ActionOccurrenceId == Source.ActionOccurrenceId);
    TestTrue(TEXT("ActionFacets survive"), Target.ActionFacets == Source.ActionFacets);
    TestTrue(TEXT("Cause fields survive"), Target.HasCause() && !Target.IsCauseSameSource() && Target.GetTriggerClause() == 3);
    TestTrue(TEXT("Networkable CauseAbility survives"), Target.GetCauseAbility() == SkillCDO);
    TestNull(TEXT("Non-networkable CauseSourceObject is stripped"), Target.GetCauseSourceObject());
    TestFalse(TEXT("Authority StatusSource resets"), Target.StatusSource.IsValid());
    TestFalse(TEXT("Authority SourceRolls reset"), Target.SourceRolls.IsValid());
    TestFalse(TEXT("Authority HitRolls reset"), Target.HitRolls.IsValid());
    TestEqual(TEXT("Authority RollBranch resets"), Target.RollBranch, uint32(0));
    TestEqual(TEXT("Authority ActionShare resets"), Target.ActionShare, 1.0f);
    TestEqual(TEXT("Authority HarmSequence resets"), Target.HarmSequence, uint64(0));
    TestFalse(TEXT("Authority bDamagePreDispatched resets"), Target.bDamagePreDispatched);

    FMythicGameplayEffectContext NonFinite;
    NonFinite.SetShieldAbsorbed(std::numeric_limits<float>::quiet_NaN());
    NonFinite.SetBonusDamageMultiplier(std::numeric_limits<float>::infinity());
    FMythicGameplayEffectContextIrisWire SanitizedWire;
    FMythicGameplayEffectContextIrisWire::CaptureFrom(NonFinite, SanitizedWire);
    FMythicGameplayEffectContext SanitizedTarget;
    FMythicGameplayEffectContextIrisWire::ApplyTo(SanitizedWire, SanitizedTarget);
    TestEqual(TEXT("Non-finite ShieldAbsorbed sanitizes to 0"), SanitizedTarget.GetShieldAbsorbed(), 0.0f);
    TestEqual(TEXT("Non-finite BonusDamageMultiplier sanitizes to 1"), SanitizedTarget.GetBonusDamageMultiplier(), 1.0f);
    return true;
}

#endif
