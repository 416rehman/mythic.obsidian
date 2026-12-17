#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Player/MythicPlayerState.h"
#include "UObject/UnrealType.h"
#include "World/Entity/MythicEntityKnowledgeTags.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
#include "World/Entity/MythicEntityViewerKnowledgeComponent.h"
#include "World/Entity/MythicEntityViewerKnowledgeTypes.h"

namespace MythicViewerKnowledgeTests {

FMythicEntityId MakeEntityId(const uint32 Salt,
                             const EMythicEntityDomain Domain =
                                 EMythicEntityDomain::LivingWorld) {
    return FMythicEntityId::FromAuthorityGuid(
        Domain, FGuid(0x51000000u + Salt, 0x62000000u + Salt,
                      0x73000000u + Salt, 0x84000000u + Salt));
}

class FScopedKnowledgeWorld final {
public:
    FScopedKnowledgeWorld() {
        Values = UWorld::InitializationValues()
                     .CreatePhysicsScene(false)
                     .ShouldSimulatePhysics(false)
                     .EnableTraceCollision(false)
                     .CreateNavigation(false)
                     .CreateAISystem(false);
        World = UWorld::CreateWorld(
            EWorldType::PIE, false,
            MakeUniqueObjectName(nullptr, UWorld::StaticClass(),
                                 TEXT("ViewerKnowledgeTest")),
            nullptr, true, ERHIFeatureLevel::Num, &Values, true);
        if (World) {
            World->SetPlayInEditorInitialNetMode(NM_ListenServer);
            World->InitWorld(Values);
        }
    }

    ~FScopedKnowledgeWorld() {
        if (World) {
            World->DestroyWorld(false);
        }
    }

    UWorld *Get() const { return World; }

private:
    UWorld::InitializationValues Values;
    UWorld *World = nullptr;
};

} // namespace MythicViewerKnowledgeTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicEntityKnowledgePrivacyTest,
    "Mythic.World.Entity.ViewerKnowledge.BlueprintPrivacy",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicEntityKnowledgePrivacyTest::RunTest(
    const FString & /*Parameters*/) {
    const UScriptStruct *ViewStruct = FMythicEntityKnowledgeView::StaticStruct();
    TestNotNull(TEXT("the safe knowledge DTO is reflected"), ViewStruct);
    TestNull(TEXT("the safe DTO has no canonical entity identity"),
             FindFProperty<FProperty>(ViewStruct, TEXT("EntityId")));
    TestNull(TEXT("the safe DTO has no true faction"),
             FindFProperty<FProperty>(ViewStruct, TEXT("TrueFaction")));
    TestNull(TEXT("the safe DTO has no hidden intent"),
             FindFProperty<FProperty>(ViewStruct, TEXT("Intent")));
    TestNull(TEXT("the safe DTO has no exact relationship score"),
             FindFProperty<FProperty>(ViewStruct,
                                      TEXT("RelationshipScore")));

    const FProperty *DossierId = FindFProperty<FProperty>(
        FMythicEntityLearnedDossier::StaticStruct(), TEXT("EntityId"));
    const FProperty *BindingId = FindFProperty<FProperty>(
        FMythicReplicatedEntityRecognition::StaticStruct(),
        TEXT("EntityId"));
    TestNotNull(TEXT("the durable dossier is typed-ID keyed"), DossierId);
    TestNotNull(TEXT("the recognition binding carries an owner-only typed ID"),
                BindingId);
    TestFalse(TEXT("durable canonical identity is not Blueprint-visible"),
              DossierId
                  && DossierId->HasAnyPropertyFlags(CPF_BlueprintVisible));
    TestFalse(TEXT("bound canonical identity is not Blueprint-visible"),
              BindingId
                  && BindingId->HasAnyPropertyFlags(CPF_BlueprintVisible));

    TestNull(TEXT("authority mutation is not callable from Blueprint"),
             UMythicEntityViewerKnowledgeComponent::StaticClass()->FindFunctionByName(
                 TEXT("AuthorityMergeLearnedKnowledge")));
    TestNotNull(TEXT("safe exact-subject query is callable from Blueprint"),
                UMythicEntityViewerKnowledgeComponent::StaticClass()->FindFunctionByName(
                    TEXT("GetKnowledgeForSubject")));

    const AMythicPlayerState *PlayerStateCDO = GetDefault<AMythicPlayerState>();
    TestNotNull(TEXT("PlayerState owns viewer knowledge as a default subobject"),
                PlayerStateCDO
                    ? PlayerStateCDO->GetEntityViewerKnowledgeComponent()
                    : nullptr);
    TestNotNull(TEXT("viewer knowledge coexists with contextual action grants"),
                PlayerStateCDO
                    ? PlayerStateCDO->GetEntityActionGrantComponent()
                    : nullptr);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicEntityKnowledgeSanitizationTest,
    "Mythic.World.Entity.ViewerKnowledge.SanitizedLearnedDTO",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicEntityKnowledgeSanitizationTest::RunTest(
    const FString & /*Parameters*/) {
    FMythicEntityKnowledgeView Unsafe;
    Unsafe.bRecognitionGranted = true;
    Unsafe.bNameKnown = true;
    Unsafe.RecognizedName = FText::FromString(
        FString::ChrN(FMythicEntityKnowledgeRules::MaxRecognizedNameCharacters
                          + 1,
                      TEXT('X')));
    Unsafe.bFactionKnown = true;
    Unsafe.bRoleKnown = true;
    Unsafe.RelationshipBand = static_cast<EMythicKnownRelationshipBand>(255);
    Unsafe.StandingBand = static_cast<EMythicKnownStandingBand>(255);
    Unsafe.DiscoveredTraits.AddTag(ENTITY_KNOWLEDGE_TRAIT_ROOT);

    const FMythicEntityKnowledgeView Safe =
        FMythicEntityKnowledgeRules::Sanitize(Unsafe);
    TestFalse(TEXT("recognition is never durable knowledge"),
              Safe.bRecognitionGranted);
    TestFalse(TEXT("an unbounded name is rejected"), Safe.bNameKnown);
    TestTrue(TEXT("a rejected name is cleared"), Safe.RecognizedName.IsEmpty());
    TestFalse(TEXT("a missing faction tag cannot be marked known"),
              Safe.bFactionKnown);
    TestFalse(TEXT("a missing role tag cannot be marked known"),
              Safe.bRoleKnown);
    TestEqual(TEXT("an invalid relationship band becomes unknown"),
              Safe.RelationshipBand,
              EMythicKnownRelationshipBand::Unknown);
    TestEqual(TEXT("an invalid standing band becomes unknown"),
              Safe.StandingBand, EMythicKnownStandingBand::Unknown);
    TestTrue(TEXT("knowledge category roots are not displayable facts"),
             Safe.DiscoveredTraits.IsEmpty());

    FMythicEntityKnowledgeView Existing;
    Existing.bNameKnown = true;
    Existing.RecognizedName = FText::FromString(TEXT("Mira"));
    FMythicEntityKnowledgeView Delta;
    Delta.RelationshipBand = EMythicKnownRelationshipBand::Friendly;
    TestTrue(TEXT("new learned information changes the dossier"),
             FMythicEntityKnowledgeRules::MergeLearnedDelta(Existing,
                                                              Delta));
    TestTrue(TEXT("unknown delta fields do not erase the known name"),
             Existing.bNameKnown
                 && Existing.RecognizedName.ToString() == TEXT("Mira"));
    TestEqual(TEXT("the learned coarse relationship is merged"),
              Existing.RelationshipBand,
              EMythicKnownRelationshipBand::Friendly);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicEntityRecognitionLifecycleTest,
    "Mythic.World.Entity.ViewerKnowledge.RecognitionLifecycle",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicEntityRecognitionLifecycleTest::RunTest(
    const FString & /*Parameters*/) {
    using namespace MythicViewerKnowledgeTests;

    FScopedKnowledgeWorld Fixture;
    UWorld *World = Fixture.Get();
    UMythicEntityPresentationRegistry *Registry =
        World ? World->GetSubsystem<UMythicEntityPresentationRegistry>()
              : nullptr;
    AActor *Owner = World ? World->SpawnActor<AActor>() : nullptr;
    if (!World || !Registry || !Owner) {
        AddError(TEXT("the viewer-knowledge authority fixture could not initialize"));
        return false;
    }

    UMythicEntityViewerKnowledgeComponent *Knowledge =
        NewObject<UMythicEntityViewerKnowledgeComponent>(Owner);
    Owner->AddInstanceComponent(Knowledge);
    Knowledge->RegisterComponent();

    constexpr uint32 Crowd = 150;
    TArray<FMythicEntityPresentationInstance> Instances;
    Instances.Reserve(Crowd);
    for (uint32 Index = 1; Index <= Crowd; ++Index) {
        const FMythicEntityId EntityId = MakeEntityId(Index);
        const FMythicEntityPresentationInstance Instance =
            Registry->AllocateAuthorityInstance(EntityId);
        FMythicEntityKnowledgeView Learned;
        Learned.bNameKnown = true;
        Learned.RecognizedName =
            FText::FromString(FString::Printf(TEXT("Person %u"), Index));
        if (!Knowledge->AuthorityLearnAndGrantRecognition(
                Instance, EntityId, Learned, 30.0f)) {
            AddError(FString::Printf(
                TEXT("recognition grant %u was unexpectedly rejected"),
                Index));
            return false;
        }
        Instances.Add(Instance);
    }

    TestEqual(TEXT("each introduction remains recognizable"), Knowledge->GetActiveRecognitionCount(), Instances.Num());
    FMythicEntityKnowledgeView View;
    TestTrue(TEXT("a later encounter cannot displace the first introduction"),
             Knowledge->GetKnowledgeForSubject(Instances[0], View)
             && View.bNameKnown && View.RecognizedName.ToString() == TEXT("Person 1"));
    TestTrue(TEXT("the newest exact presentation carries its own name"),
             Knowledge->GetKnowledgeForSubject(Instances.Last(), View)
             && View.bNameKnown && View.RecognizedName.ToString() == FString::Printf(TEXT("Person %u"), Crowd));

    FMythicEntityId Resolved;
    TestTrue(TEXT("native owner resolution returns the entitled typed entity"),
             Knowledge->ResolveRecognizedEntity(Instances.Last(), Resolved));
    TestTrue(TEXT("native resolution matches the registry's canonical mapping"),
             Resolved == MakeEntityId(Crowd));

    const int32 Pruned = Knowledge->AuthorityPruneExpiredRecognition(
        static_cast<double>(World->GetTimeSeconds()) + 1000.0);
    TestEqual(TEXT("lease expiry clears every ephemeral binding"), Pruned, Instances.Num());
    TestEqual(TEXT("no expired recognition remains queryable"),
              Knowledge->GetActiveRecognitionCount(), 0);
    TestEqual(TEXT("lease expiry never destroys durable knowledge"), Knowledge->GetLearnedDossierCount(), Instances.Num());

    constexpr uint32 AdditionalPeople = 10000;
    TArray<FMythicEntityLearnedDossier> Saved = Knowledge->GetLearnedDossiersForSave();
    for (uint32 Index = 1; Index <= AdditionalPeople; ++Index) {
        Saved.AddDefaulted_GetRef().EntityId = MakeEntityId(Index, EMythicEntityDomain::PlayerCharacter);
    }
    Saved.AddDefaulted();
    const auto Duplicate = Saved[0];
    Saved.Add(Duplicate);
    TestTrue(TEXT("authority accepts an entire character's learned contacts"), Knowledge->AuthorityRestoreLearnedDossiers(Saved));
    TestEqual(TEXT("duplicates merge, invalid ids drop and equal guid values in separate domains stay distinct"),
              Knowledge->GetLearnedDossierCount(), static_cast<int32>(Crowd + AdditionalPeople));
    TestTrue(TEXT("new learning still succeeds after restore"), Knowledge->AuthorityReplaceLearnedDossier(
        MakeEntityId(AdditionalPeople + 1, EMythicEntityDomain::PlayerCharacter), View));
    TestFalse(TEXT("restore cannot make a face visible"), Knowledge->IsSubjectRecognized(Instances[0]));
    TestTrue(TEXT("seeing the first person again restores their name"),
             Knowledge->AuthorityGrantRecognition(Instances[0], MakeEntityId(1))
             && Knowledge->GetKnowledgeForSubject(Instances[0], View)
             && View.RecognizedName.ToString() == TEXT("Person 1"));
    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
