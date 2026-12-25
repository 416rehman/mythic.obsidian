#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "AI/Mounts/MythicRiddenPawn.h"
#include "Components/DecalComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/LocalLightComponent.h"
#include "Engine/DecalActor.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "FXSystemComponent.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/DataValidation.h"
#include "Misc/ScopeExit.h"
#include "Settings/MythicClockSettings.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/Props/MythicPropCell.h"
#include "World/Props/MythicPropCellTransformer.h"
#include "World/Props/MythicPropScheduleComponent.h"
#include "World/Props/MythicPropSubsystem.h"
#include "WorldPartition/WorldPartitionRuntimeCellTransformerISM.h"

namespace {
UClass* LoadLamp() {
    return LoadClass<AActor>(nullptr, TEXT("/Game/Mythic/Meshes/LampPost/Myth_LampPostBP.Myth_LampPostBP_C"));
}

/** First world second at which the calendar shows this hour. */
double WorldTimeAt(const UMythicClockSettings& Clock, double Hour) {
    const double Days = FMath::Frac(Hour / 24. - Clock.CalendarStart.GetTotalDays() + FMath::CeilToDouble(Clock.CalendarStart.GetTotalDays()));
    return (Days + 1.) * Clock.DayLengthSeconds;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPropScheduleTest, "Mythic.World.Props.Schedule",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicPropScheduleTest::RunTest(const FString&) {
    const auto& Clock = *GetDefault<UMythicClockSettings>();
    auto* Schedule = NewObject<UMythicPropScheduleComponent>();
    const FVector Here = FVector::ZeroVector, There(3500., 0., 0.);
    TestTrue(TEXT("a prop with no hours burns at noon"), Schedule->MakeSpot(Here).Burns(Clock, WorldTimeAt(Clock, 12.)));
    Schedule->DayTimes = {Evening, Night};
    Schedule->DelaySeconds = {2., 30.};
    const auto Spot = Schedule->MakeSpot(Here);
    TestEqual(TEXT("a copy keeps its wait"), Schedule->MakeSpot(Here).Delay, Spot.Delay);
    TestNotEqual(TEXT("copies light up one at a time"), Schedule->MakeSpot(There).Delay, Spot.Delay);
    TestTrue(TEXT("the wait stays in its range"), Spot.Delay >= 2.f && Spot.Delay <= 30.f);

    const double Dusk = WorldTimeAt(Clock, Clock.DuskHour);
    const double Dawn = WorldTimeAt(Clock, Clock.DawnHour);
    TestFalse(TEXT("the lamp is dark at dusk"), Spot.Burns(Clock, Dusk));
    TestTrue(TEXT("the lamp follows after its wait"), Spot.Burns(Clock, Dusk + Spot.Delay + 0.1));
    TestTrue(TEXT("midnight changes nothing"), Spot.Burns(Clock, WorldTimeAt(Clock, 0.)));
    TestTrue(TEXT("the lamp still burns at dawn"), Spot.Burns(Clock, Dawn));
    TestFalse(TEXT("the lamp goes out after its wait"), Spot.Burns(Clock, Dawn + Spot.Delay + 0.1));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPropCellTest, "Mythic.World.Props.SharedCopies",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicPropCellTest::RunTest(const FString&) {
    UClass* LampClass = LoadLamp();
    if (!TestNotNull(TEXT("the authored lamp"), LampClass)) return false;
    auto* Instance = NewObject<UGameInstance>(GEngine);
    Instance->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Instance); };
    auto* World = Instance->GetWorld();
    auto* Level = World->PersistentLevel.Get();

    constexpr int32 Copies = 100;
    constexpr double Spacing = 3500.;
    constexpr float EditedIntensity = 3.f;
    TArray<FTransform> Lights, Meshes;
    float Reach = 0.f;
    int32 EffectsPerLamp = 0;
    AActor* Pair = nullptr;
    for (int32 Index = 0; Index < Copies; ++Index) {
        auto* Lamp = World->SpawnActor<AActor>(LampClass, FTransform(FRotator(0., Index, 0.), FVector(Index * Spacing, 0., 0.)));
        if (!TestNotNull(TEXT("a placed lamp"), Lamp)) return false;
        auto* Light = Lamp->FindComponentByClass<ULocalLightComponent>();
        if (!TestNotNull(TEXT("the lamp has a light"), Light)) return false;
        if (Index == 1) Light->SetIntensity(EditedIntensity);
        if (Index == 2) Pair = Lamp;
        if (Index == 3) Lamp->AttachToActor(Pair, FAttachmentTransformRules::KeepWorldTransform);
        Reach = Light->MaxDrawDistance;
        Lights.Add(Light->GetComponentTransform());
        Lamp->ForEachComponent<UStaticMeshComponent>(false, [&Meshes](const auto* Mesh) { Meshes.Add(Mesh->GetComponentTransform()); });
        EffectsPerLamp = TInlineComponentArray<UFXSystemComponent*>(Lamp).Num();
        // A streaming cell converts its actors before they join the world.
        Lamp->UnregisterAllComponents();
    }
    TestTrue(TEXT("the lamp limits its light"), Reach > 0.f);

    auto* Replicated = World->SpawnActor<AActor>(LampClass);
    auto* Attached = World->SpawnActor<AActor>(LampClass);
    Replicated->SetReplicates(true);
    Attached->AttachToActor(Replicated, FAttachmentTransformRules::KeepWorldTransform);

    GetMutableDefault<UMythicPropCellTransformer>()->Transform(Level);
    int32 Lamps = 0, Hosts = 0;
    TArray<FTransform> Instances;
    for (const auto& Actor : Level->Actors) {
        if (!Actor) continue;
        Lamps += Actor->IsA(LampClass);
        if (!Actor->IsA<AWorldPartitionAutoInstancedActor>()) continue;
        ++Hosts;
        TInlineComponentArray<UInstancedStaticMeshComponent*> Batches(Actor);
        TestEqual(TEXT("copies add no mesh components"), Batches.Num(), Meshes.Num() / Copies);
        for (const auto* Batch : Batches) {
            for (int32 Index = 0; Index < Batch->GetInstanceCount(); ++Index) Batch->GetInstanceTransform(Index, Instances.AddDefaulted_GetRef(), true);
        }
    }
    TestEqual(TEXT("only the replicated lamp and the one attached to it stay actors"), Lamps, 2);
    TestEqual(TEXT("one host carries every copy"), Hosts, 1);
    TestEqual(TEXT("every mesh has an instance"), Instances.Num(), Meshes.Num());
    for (const auto& Mesh : Meshes) {
        if (!Instances.ContainsByPredicate([&Mesh](const FTransform& Row) { return Row.Equals(Mesh, 0.01); })) {
            AddError(FString::Printf(TEXT("No instance stands at %s"), *Mesh.ToHumanReadableString()));
            break;
        }
    }

    const auto* Cell = Cast<UMythicPropCell>(Level->GetAssetUserDataOfClass(UMythicPropCell::StaticClass()));
    if (!TestNotNull(TEXT("lights and effects became rows"), Cell)) return false;
    TestFalse(TEXT("a dedicated server skips the rows"), Cell->NeedsLoadForServer());
    TestEqual(TEXT("equal copies share settings and an edited one keeps its own"), Cell->Sources.Num(), 2 + EffectsPerLamp);
    int32 Poses = 0;
    for (const auto& Source : Cell->Sources) {
        TestNull(TEXT("no actor owns the shared settings"), Source.Settings->GetOwner());
        if (!Source.Settings->IsA<ULocalLightComponent>()) continue;
        for (const auto& Spot : Source.Spots) Poses += Lights.ContainsByPredicate([&Spot](const FTransform& Row) { return Row.Equals(Spot.Pose, 0.01); });
    }
    TestEqual(TEXT("every light keeps its place"), Poses, Copies);

    auto* Props = World->GetSubsystem<UMythicPropSubsystem>();
    if (!TestNotNull(TEXT("the presenter"), Props)) return false;
    Props->OnWorldBeginPlay(*World);
    const auto Burning = [World] {
        TArray<ULocalLightComponent*> Found;
        World->GetWorldSettings()->GetComponents(Found);
        return Found;
    };
    const auto& Clock = *GetDefault<UMythicClockSettings>();
    const double Midnight = WorldTimeAt(Clock, 0.);
    const double Noon = WorldTimeAt(Clock, 12.);
    const FVector First = Lights[0].GetLocation();
    const FVector Second = Lights[1].GetLocation();
    const auto Near = [&](const FVector& Eye) {
        return Lights.FilterByPredicate([&](const FTransform& Row) { return FVector::Dist(Eye, Row.GetLocation()) <= Reach; }).Num();
    };
    Props->Refresh({First}, Noon);
    TestEqual(TEXT("lamps are dark at noon"), Burning().Num(), 0);
    Props->Refresh({First}, Midnight);
    TestEqual(TEXT("only nearby lamps have a light at night"), Burning().Num(), Near(First));
    TestTrue(TEXT("the light burns where the lamp stood"), Burning().ContainsByPredicate([&](const ULocalLightComponent* Light) {
        return Light->IsRegistered() && Light->GetComponentTransform().Equals(Lights[0], 0.01);
    }));
    TestTrue(TEXT("an edited copy keeps its brightness"), Burning().ContainsByPredicate([&](const ULocalLightComponent* Light) {
        return Light->GetComponentLocation().Equals(Second, 0.01) && Light->Intensity == EditedIntensity;
    }));
    Props->Refresh({First}, Midnight);
    TestEqual(TEXT("a second pass adds nothing"), Burning().Num(), Near(First));
    const FVector Last = Lights.Last().GetLocation();
    Props->Refresh({First, Last}, Midnight);
    TestEqual(TEXT("each camera lights its own lamps"), Burning().Num(), Near(First) + Near(Last));
    Props->Refresh({}, Midnight);
    TestEqual(TEXT("no camera leaves no light"), Burning().Num(), 0);
    Props->Refresh({First}, Midnight);
    FWorldDelegates::PreLevelRemovedFromWorld.Broadcast(Level, World);
    TestEqual(TEXT("an unloaded cell takes its lights along"), Burning().Num(), 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPropDecalTest, "Mythic.World.Props.Decals",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicPropDecalTest::RunTest(const FString&) {
    auto* Instance = NewObject<UGameInstance>(GEngine);
    Instance->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Instance); };
    auto* World = Instance->GetWorld();
    auto* Level = World->PersistentLevel.Get();
    constexpr int32 Copies = 10;
    for (int32 Index = 0; Index < Copies; ++Index) {
        World->SpawnActor<ADecalActor>(FVector(Index, 0., 0.), FRotator::ZeroRotator)->UnregisterAllComponents();
    }
    auto* Fading = World->SpawnActor<ADecalActor>();
    Fading->GetDecal()->FadeDuration = 1.f;

    GetMutableDefault<UMythicPropCellTransformer>()->Transform(Level);
    int32 Actors = 0;
    for (const auto& Actor : Level->Actors) Actors += Actor && Actor->IsA<ADecalActor>();
    TestEqual(TEXT("only a decal that fades away stays an actor"), Actors, 1);
    const auto* Cell = Cast<UMythicPropCell>(Level->GetAssetUserDataOfClass(UMythicPropCell::StaticClass()));
    if (!TestTrue(TEXT("equal decals share settings"), Cell && Cell->Sources.Num() == 1 && Cell->Sources[0].Spots.Num() == Copies)) return false;

    auto* Props = World->GetSubsystem<UMythicPropSubsystem>();
    Props->OnWorldBeginPlay(*World);
    const auto Shown = [World] {
        TArray<UDecalComponent*> Found;
        World->GetWorldSettings()->GetComponents(Found);
        return Found.Num();
    };
    Props->Refresh({}, 0.);
    TestEqual(TEXT("no camera shows no decal"), Shown(), 0);
    Props->Refresh({FVector::ZeroVector}, 0.);
    TestEqual(TEXT("a camera shows every decal at any hour"), Shown(), Copies);
    FWorldDelegates::PreLevelRemovedFromWorld.Broadcast(Level, World);
    TestEqual(TEXT("an unloaded cell takes its decals along"), Shown(), 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPropActorTest, "Mythic.World.Props.Unshared",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicPropActorTest::RunTest(const FString&) {
    UClass* LampClass = LoadLamp();
    if (!TestNotNull(TEXT("the authored lamp"), LampClass)) return false;
    auto* Instance = NewObject<UGameInstance>(GEngine);
    Instance->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Instance); };
    auto* World = Instance->GetWorld();
    auto* Lamp = World->SpawnActor<AActor>(LampClass);
    const auto* Schedule = Lamp ? Lamp->FindComponentByClass<UMythicPropScheduleComponent>() : nullptr;
    auto* Props = World->GetSubsystem<UMythicPropSubsystem>();
    if (!TestNotNull(TEXT("a lamp with a schedule"), Schedule) || !TestNotNull(TEXT("the presenter"), Props)) return false;
    Props->AddActor(*Schedule);
    const auto* Light = Lamp->FindComponentByClass<ULocalLightComponent>();
    const auto& Clock = *GetDefault<UMythicClockSettings>();
    Props->Refresh({}, WorldTimeAt(Clock, 12.));
    TestFalse(TEXT("a level without streaming cells darkens its lamp at noon"), Light->IsVisible());
    Props->Refresh({}, WorldTimeAt(Clock, 0.));
    TestTrue(TEXT("the lamp burns at midnight"), Light->IsVisible());
    Lamp->Destroy();
    Props->Refresh({}, WorldTimeAt(Clock, 12.));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPropValidationTest, "Mythic.World.Props.Validation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicPropValidationTest::RunTest(const FString&) {
    UClass* LampClass = LoadLamp();
    if (!TestNotNull(TEXT("the authored lamp"), LampClass)) return false;
    TArray<FText> Problems;
    UMythicPropCellTransformer::FindProblems(*LampClass->GetDefaultObject<AActor>(), Problems);
    for (const auto& Problem : Problems) AddError(Problem.ToString());

    Problems.Reset();
    UMythicPropCellTransformer::FindProblems(*GetDefault<AMythicRiddenPawn>(), Problems);
    TestFalse(TEXT("an object with its own code is not a prop"), Problems.IsEmpty());

    auto* Schedule = NewObject<UMythicPropScheduleComponent>();
    Schedule->DelaySeconds = {5., 1.};
    FDataValidationContext Context;
    TestTrue(TEXT("a wait that ends before it starts is refused"), Schedule->IsDataValid(Context) == EDataValidationResult::Invalid);
    return true;
}

#endif
