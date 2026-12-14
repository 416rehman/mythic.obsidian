#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Subsystem/SaveSystem/MythicWorldSaveSubsystem.h"
#include "Subsystem/SaveSystem/World/MythicSaveableActor.h"
#include "Subsystem/SaveSystem/World/SavedWorldActor.h"
#include "World/Interactables/MythicToggleable.h"

namespace {

class FScopedSavedWorldActorWorld final {
public:
    FScopedSavedWorldActorWorld() {
        InitializationValues = UWorld::InitializationValues()
                                   .CreatePhysicsScene(false)
                                   .ShouldSimulatePhysics(false)
                                   .EnableTraceCollision(false)
                                   .CreateNavigation(false)
                                   .CreateAISystem(false);
        World = UWorld::CreateWorld(
            EWorldType::PIE, false,
            MakeUniqueObjectName(nullptr, UWorld::StaticClass(),
                                 TEXT("SavedWorldActorStreamingTest")),
            nullptr, true, ERHIFeatureLevel::Num, &InitializationValues,
            true);
        if (World) {
            World->SetPlayInEditorInitialNetMode(NM_ListenServer);
            World->InitWorld(InitializationValues);
        }
    }

    ~FScopedSavedWorldActorWorld() {
        if (World) {
            World->DestroyWorld(false);
        }
    }

    UWorld *Get() const { return World; }

private:
    UWorld::InitializationValues InitializationValues;
    UWorld *World = nullptr;
};

FSerializedWorldActorData MakePlacedRecord() {
    FSerializedWorldActorData Record;
    Record.ActorId = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::AuthoredWorld, FGuid::NewGuid());
    Record.ActorClass = FSoftClassPath(AMythicToggleable::StaticClass());
    Record.Transform = FTransform::Identity;
    return Record;
}

} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FSavedWorldActorNonResidentPlacedRecordTest,
    "Mythic.SaveSystem.WorldActors.NonResidentPlacedRecordDefers",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FSavedWorldActorNonResidentPlacedRecordTest::RunTest(
    const FString & /*Parameters*/) {
    FScopedSavedWorldActorWorld Fixture;
    UWorld *World = Fixture.Get();
    if (!World) {
        AddError(TEXT("the streaming fixture could not create a world"));
        return false;
    }

    TArray<FSerializedWorldActorData> Records;
    Records.Add(MakePlacedRecord());
    FSerializedWorldActorHelper Restore;

    FName DiagnosticCode = TEXT("Unset");
    TestTrue(TEXT("a placed record whose World Partition cell is not resident passes preflight"),
             Restore.PreflightDeserialize(World, Records, DiagnosticCode));
    TestTrue(TEXT("an accepted preflight reports no diagnostic"), DiagnosticCode.IsNone());

    TArray<FSerializedWorldActorData> Deferred;
    TestTrue(TEXT("restore accepts the domain"),
             Restore.DeserializeAll(Deferred));
    TestEqual(TEXT("the non-resident placed record is deferred, not dropped"), Deferred.Num(), 1);
    if (Deferred.Num() == 1) {
        TestTrue(TEXT("the deferred record keeps its exact identity"), Deferred[0].ActorId == Records[0].ActorId);
    }

    TArray<FSerializedWorldActorData> DuplicateRecords = {Records[0], Records[0]};

    DiagnosticCode = NAME_None;
    TestFalse(TEXT("two records claiming one identity still reject"),
              Restore.PreflightDeserialize(World, DuplicateRecords, DiagnosticCode));
    TestEqual(TEXT("the duplicate rejection names its cause"),
              DiagnosticCode, FName(TEXT("DuplicateSavedWorldActorId")));

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FSavedWorldActorDeferredStreamInTest,
    "Mythic.SaveSystem.WorldActors.DeferredRecordAppliesOnStreamIn",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FSavedWorldActorDeferredStreamInTest::RunTest(
    const FString & /*Parameters*/) {
    FScopedSavedWorldActorWorld Fixture;
    UWorld *World = Fixture.Get();
    if (!World) {
        AddError(TEXT("the streaming fixture could not create a world"));
        return false;
    }

    FActorSpawnParameters Params;
    Params.OverrideActorGuid = FGuid::NewGuid();
    AMythicToggleable *Toggleable = World->SpawnActor<AMythicToggleable>(Params);
    if (!Toggleable) {
        AddError(TEXT("the fixture could not spawn a saveable actor"));
        return false;
    }
    IMythicSaveableActor *Saveable = Cast<IMythicSaveableActor>(Toggleable);
    if (!Saveable) {
        AddError(TEXT("the spawned fixture actor does not implement the saveable interface"));
        return false;
    }
    Toggleable->SetFlags(RF_WasLoaded);
    const auto ResidentId = Saveable->GetSaveableActorId();
    TestTrue(TEXT("placed save identity uses the engine instance GUID"), ResidentId.IsValid()
             && ResidentId.GetDomain() == EMythicEntityDomain::AuthoredWorld);

    TArray<FSerializedWorldActorData> Captured;
    TestTrue(TEXT("capture succeeds"),
             FSerializedWorldActorHelper::SerializeAll(World, {}, Captured));
    TestEqual(TEXT("exactly the one saveable actor is captured"), Captured.Num(), 1);
    if (Captured.Num() != 1) {
        return false;
    }

    TArray<FSerializedWorldActorData> Deferred;
    FSerializedWorldActorData AsIfStreamedOut = Captured[0];
    Deferred.Add(AsIfStreamedOut);

    const auto Unrelated = MakePlacedRecord();
    Deferred.Add(Unrelated);

    TestTrue(TEXT("the streamed-in level applies its matching deferred record"),
             FSerializedWorldActorHelper::RestoreDeferredPlacedActors(World->PersistentLevel, Deferred));
    TestEqual(TEXT("only the matched record is consumed"), Deferred.Num(), 1);
    if (Deferred.Num() == 1) {
        TestTrue(TEXT("the unmatched record stays pending"), Deferred[0].ActorId == Unrelated.ActorId);
    }

    TestFalse(TEXT("a second stream-in of the same level applies nothing"),
              FSerializedWorldActorHelper::RestoreDeferredPlacedActors(World->PersistentLevel, Deferred));

    // A pending record must survive the next save, or an unvisited cell loses its state.
    TArray<FSerializedWorldActorData> Resaved;
    TestTrue(TEXT("capture succeeds with carry-forward"),
             FSerializedWorldActorHelper::SerializeAll(World, Deferred, Resaved));
    TestEqual(TEXT("the resident actor and the still-pending record are both written"),
              Resaved.Num(), 2);
    TestTrue(TEXT("the still-pending record is re-emitted unchanged"),
             Resaved.ContainsByPredicate([&Unrelated](const FSerializedWorldActorData &Record) {
                 return Record.ActorId == Unrelated.ActorId;
             }));
    TestTrue(TEXT("the resident actor is still written from the live world"),
             Resaved.ContainsByPredicate([&ResidentId](const FSerializedWorldActorData &Record) {
                 return Record.ActorId == ResidentId;
             }));

    // A resident actor already captured live must not be duplicated by its own stale carry-forward row.
    TArray<FSerializedWorldActorData> StaleCarryForward;
    StaleCarryForward.Add(AsIfStreamedOut);

    TArray<FSerializedWorldActorData> Deduplicated;
    TestTrue(TEXT("capture succeeds with a stale carry-forward row"),
             FSerializedWorldActorHelper::SerializeAll(World, StaleCarryForward, Deduplicated));
    TestEqual(TEXT("the live capture wins over its stale carried row"), Deduplicated.Num(), 1);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FSaveReconcileDecisionTest,
    "Mythic.SaveSystem.Reconcile.ShouldDestroy",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FSaveReconcileDecisionTest::RunTest(const FString &) {
    FScopedSavedWorldActorWorld Fixture;
    UWorld *World = Fixture.Get();
    if (!TestNotNull(TEXT("authority world"), World)) return false;

    auto *Retained = World->SpawnActor<AMythicToggleable>();
    TArray<FSerializedWorldActorData> Rows;
    if (!Retained || !TestTrue(TEXT("runtime save captures"), FSerializedWorldActorHelper::SerializeAll(World, {}, Rows))) return false;
    auto *Orphan = World->SpawnActor<AMythicToggleable>();
    FName Diagnostic;
    FSerializedWorldActorHelper Restore;
    if (!Orphan || !TestTrue(TEXT("prepare succeeds"), Restore.PreflightDeserialize(World, Rows, Diagnostic))) return false;
    auto *Late = World->SpawnActor<AMythicToggleable>();
    TArray<FSerializedWorldActorData> Deferred;
    TestTrue(TEXT("commit succeeds"), Restore.DeserializeAll(Deferred));
    TestTrue(TEXT("an exact live id survives"), IsValid(Retained));
    TestTrue(TEXT("only the original runtime orphan retires"), !IsValid(Orphan) || Orphan->IsActorBeingDestroyed());
    TestTrue(TEXT("new spawns are outside the captured batch"), IsValid(Late));
    TestFalse(TEXT("a consumed batch cannot be replayed"), Restore.DeserializeAll(Deferred));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FSaveableRegistryLifecycleTest,
    "Mythic.SaveSystem.WorldActors.SaveableRegistryTracksLifecycle",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FSaveableRegistryLifecycleTest::RunTest(const FString &) {
    FScopedSavedWorldActorWorld Fixture;
    UWorld *World = Fixture.Get();
    UMythicWorldSaveSubsystem *Registry = World ? World->GetSubsystem<UMythicWorldSaveSubsystem>() : nullptr;
    if (!TestNotNull(TEXT("world and saveable registry exist"), Registry)) return false;

    TArray<AActor *> LiveSaveables;
    Registry->CollectLiveSaveableActors(LiveSaveables);
    const int32 BaselineCount = LiveSaveables.Num();

    AActor *NonSaveable = World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("plain actor spawned"), NonSaveable)) return false;
    TestEqual(TEXT("non-saveable actors do not join the registry"),
              Registry->GetRegisteredSaveableActorCount(), BaselineCount);

    AMythicToggleable *First = World->SpawnActor<AMythicToggleable>();
    AMythicToggleable *Second = World->SpawnActor<AMythicToggleable>();
    if (!TestNotNull(TEXT("saveable actors spawned"), First) || !TestNotNull(TEXT("second saveable spawned"), Second)) {
        return false;
    }
    TestEqual(TEXT("spawned saveables register immediately"),
              Registry->GetRegisteredSaveableActorCount(), BaselineCount + 2);

    TArray<FSerializedWorldActorData> Captured;
    if (!TestTrue(TEXT("capture uses live registered saveables"),
                  FSerializedWorldActorHelper::SerializeAll(World, {}, Captured))) {
        return false;
    }
    TestEqual(TEXT("serialized count matches registered saveable count"), Captured.Num(), BaselineCount + 2);

    First->Destroy();
    TestEqual(TEXT("destroyed saveable leaves the registry immediately"),
              Registry->GetRegisteredSaveableActorCount(), BaselineCount + 1);

    TArray<FSerializedWorldActorData> AfterDestroy;
    if (!TestTrue(TEXT("capture after destroy succeeds"),
                  FSerializedWorldActorHelper::SerializeAll(World, {}, AfterDestroy))) {
        return false;
    }
    TestEqual(TEXT("serialized count drops after destroy"), AfterDestroy.Num(), BaselineCount + 1);
    return true;
}
#endif
