#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "MassArchetypeTypes.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "MassExecutionContext.h"
#include "MassExecutor.h"
#include "MassProcessingContext.h"
#include "Mass/MythicPopulationAdmission.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicPopulationCensusSubsystem.h"
#include "Mass/Processors/MythicNpcEcologyProcessor.h"
#include "Mass/Processors/SignificanceProcessor.h"
#include "Mass/Tags/MythicMassTags.h"
#include "Misc/ScopeExit.h"
#include "Replication/MythicMassViewers.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicDecisionSettings.h"
#include "Settings/MythicPopulationSettings.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindTypes.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicMassParallelEcologyPassTest,
    "Mythic.LivingWorld.MassParallel.EcologyPass2",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMassParallelEcologyPassTest::RunTest(const FString&) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };

    UWorld *World = Game->GetWorld();
    if (!World || !World->SetGameMode(FURL())) {
        return false;
    }
    World->InitializeActorsForPlay(FURL());

    auto *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto *Mass = World->GetSubsystem<UMassEntitySubsystem>();
    if (!TestTrue(TEXT("Authority LivingWorld and Mass active"), Living && Living->IsSystemActive() && Mass)) {
        return false;
    }

    const auto &Relations = Living->GetKindRelations();
    FGameplayTag SelectedKind;
    float Affinity = 0.f;
    for (const auto &Kind : Living->GetKindDefinitions()) {
        const auto &Profile = Kind->Profile;
        if (Profile.Habitat != EMythicNpcHabitat::Wild || !Profile.bIsPackAnimal) continue;
        const auto Id = Relations.Find(Profile.KindTag);
        const auto &Bond = Relations.Get(Id, Id);
        if (Bond.Affinity <= 0.f || Bond.Threat > 0.f) continue;
        SelectedKind = Profile.KindTag;
        Affinity = Bond.Affinity;
        break;
    }
    if (!TestTrue(TEXT("A wild pack has a friendly bond"), SelectedKind.IsValid())) {
        return false;
    }

    const FMythicCellCoord OriginCell = Living->GetTerritoryGrid()->WorldToCell(FVector::ZeroVector);
    const FMythicCellCoord FarDenCell(OriginCell.X + 20, OriginCell.Y + 20);
    FMythicNpcSpawnRequest Request;
    Request.Purpose = EMythicNpcPurpose::Ecology;
    Request.Kind = SelectedKind;
    Request.Cell = OriginCell;
    Request.PackId = Living->AllocatePackId();

    TArray<FMythicNpcSpawn> NpcRows;
    constexpr int32 EntityCount = 24;
    NpcRows.Reserve(EntityCount);
    for (int32 Index = 0; Index < EntityCount; ++Index) {
        if (Index == EntityCount - 1) Request.PackId += (uint64{1} << 32);
        FMythicNpcSpawn Item;
        if (!TestTrue(TEXT("Prepared a habitat NPC"), MythicNpcSpawner::PrepareSpawn(*Living, Request, Item))) {
            return false;
        }
        Item.Habitat.BaseAggression = 0.25f;
        Item.Habitat.CurrentAggression = 0.25f;
        Item.Habitat.DenCell = (Index % 2 == 0) ? OriginCell : FarDenCell;
        if (Index == 0) Item.Habitat.HerdThreat = 1.f;
        NpcRows.Add(MoveTemp(Item));
    }

    FMassEntityManager &Manager = Mass->GetMutableEntityManager();
    const TArray<FMassEntityHandle> Entities = MythicNpcSpawner::CreateNpcs(Manager, NpcRows);
    if (!TestEqual(TEXT("Created all members of both packs"), Entities.Num(), EntityCount)) {
        return false;
    }
    for (const auto Entity : Entities) Manager.AddTagToEntity(Entity, FMythicHydratedTag::StaticStruct());

    const auto &Ecology = UMythicPopulationSettings::Get().Ecology;
    auto *EcologyProc = NewObject<UMythicNpcEcologyProcessor>(World);
    EcologyProc->CallInitialize(World, Manager.AsShared());
    {
        UE::Mass::FProcessingContext ExecContext(Manager.AsShared(), GetDefault<UMythicClockSettings>()->NpcEcologyInterval());
        UE::Mass::Executor::Run(*EcologyProc, ExecContext);
    }

    const float Alarm = Manager.GetFragmentDataChecked<FMythicHabitatFragment>(Entities[0]).HerdThreat;
    const float Shared = Alarm * UMythicDecisionSettings::Get().GroupAlarmShare * Affinity;
    TestTrue(TEXT("The first pack has a live alarm to share"), Shared > 0.f);
    const float Boost = Ecology.TerritorialAggressionBoost;
    for (int32 Index = 0; Index < EntityCount; ++Index) {
        const FMassEntityHandle Handle = Entities[Index];
        const FMythicIdentityFragment &Id = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Handle);
        const FMythicHabitatFragment &Data = Manager.GetFragmentDataChecked<FMythicHabitatFragment>(Handle);
        const bool bNearDen = UMythicNpcEcologyProcessor::IsNearDen(Data, Id.Cell);
        TestEqual(TEXT("Near-den matches even/odd test split"), bNearDen, (Index % 2) == 0);
        const float ExpectedAggression = UMythicNpcEcologyProcessor::ComputeTerritorialAggression(
            Data.BaseAggression, bNearDen, Boost);
        TestEqual(TEXT("Territorial aggression per NPC"), Data.CurrentAggression, ExpectedAggression);
        if (Index == EntityCount - 1) {
            TestEqual(TEXT("The other pack is calm in the same cell"), Data.HerdThreat, 0.f);
        } else if (Index != 0) {
            TestEqual(TEXT("Every pack member shares the alarm in the same pass"), Data.HerdThreat, Shared);
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicMassParallelSignificanceTest,
    "Mythic.LivingWorld.MassParallel.SignificanceAndHydration",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMassParallelSignificanceTest::RunTest(const FString&) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };

    UWorld *World = Game->GetWorld();
    if (!World || !World->SetGameMode(FURL())) {
        return false;
    }
    World->InitializeActorsForPlay(FURL());

    auto *PC = World->SpawnActor<APlayerController>();
    auto *Pawn = World->SpawnActor<ACharacter>(ACharacter::StaticClass(), FVector(0.0, 0.0, 200.0), FRotator::ZeroRotator);
    if (!TestNotNull(TEXT("PlayerController"), PC) || !TestNotNull(TEXT("ViewerPawn"), Pawn)) {
        return false;
    }
    PC->Possess(Pawn);
    PC->SetViewTarget(Pawn);
    World->BeginPlay();
    World->Tick(LEVELTICK_All, 0.05f);
    ++GFrameCounter;

    auto *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto *Mass = World->GetSubsystem<UMassEntitySubsystem>();
    if (!TestTrue(TEXT("Authority LivingWorld and Mass active"), Living && Living->IsSystemActive() && Mass)) {
        return false;
    }

    const FMythicMassViewers &Viewers = FMythicMassViewers::Read(*World);
    if (!TestTrue(TEXT("Player viewer registered for Significance limits"), Viewers.NumPlayers() >= 1)) {
        return false;
    }

    const FMythicCellCoord OriginCell = Living->GetTerritoryGrid()->WorldToCell(FVector::ZeroVector);
    const FMythicCellCoord FarCell(OriginCell.X + 45, OriginCell.Y + 45);
    FMythicNpcSpawnRequest Request;
    Request.Purpose = EMythicNpcPurpose::Ambient;
    Request.Cell = OriginCell;

    MythicNpcSpawner::FSpawnPlan Batch;
    if (!TestTrue(TEXT("Resolved role batch for NPCs"), MythicNpcSpawner::Resolve(*Living, Request, Batch))) {
        return false;
    }

    TArray<FMythicNpcSpawn> NearNpcs;
    TArray<FMythicNpcSpawn> FarNpcs;
    const auto Limits = FMythicAdmissionLimits::Resolve(World->GetNetMode(), Viewers);
    const int32 GroupCount = FMath::Max(Limits.Promotions, Limits.Demotions) + 1;
    NearNpcs.Reserve(GroupCount);
    FarNpcs.Reserve(GroupCount);
    for (int32 Index = 0; Index < GroupCount; ++Index) {
        FMythicNpcSpawn NearItem;
        FMythicNpcSpawn FarItem;
        if (!TestTrue(TEXT("Prepared near NPC"), MythicNpcSpawner::PrepareSpawn(*Living, Request, Batch, NearItem))
            || !TestTrue(TEXT("Prepared far NPC"), MythicNpcSpawner::PrepareSpawn(*Living, Request, Batch, FarItem))) {
            return false;
        }
        NearItem.Identity.Cell = OriginCell;
        FarItem.Identity.Cell = FarCell;
        NearNpcs.Add(MoveTemp(NearItem));
        FarNpcs.Add(MoveTemp(FarItem));
    }

    FMassEntityManager &Manager = Mass->GetMutableEntityManager();
    const TArray<FMassEntityHandle> NearEntities = MythicNpcSpawner::CreateNpcs(Manager, NearNpcs);
    TArray<FMassEntityHandle> FarEntities = MythicNpcSpawner::CreateNpcs(Manager, FarNpcs);
    if (!TestEqual(TEXT("Near entities created"), NearEntities.Num(), GroupCount)
        || !TestEqual(TEXT("Far entities created"), FarEntities.Num(), GroupCount)) {
        return false;
    }

    for (FMassEntityHandle E : NearEntities) {
        FMythicSignificanceFragment &Sig = Manager.GetFragmentDataChecked<FMythicSignificanceFragment>(E);
        Sig.Tier = EMythicSignificanceTier::Tier0_Ambient;
        Sig.Score = 1.0f;
        Sig.bDirty = false;
    }

    for (FMassEntityHandle E : FarEntities) {
        FMythicSignificanceFragment &Sig = Manager.GetFragmentDataChecked<FMythicSignificanceFragment>(E);
        Sig.Tier = EMythicSignificanceTier::Tier1_Reactive;
        Sig.Score = 0.0f;
        Sig.bDirty = false;

        Manager.AddFragmentToEntity(E, FMythicPsychodynamicFragment::StaticStruct());
        Manager.AddFragmentToEntity(E, FMythicPersonalityFragment::StaticStruct());
        Manager.AddFragmentToEntity(E, FMythicSocialFragment::StaticStruct());
        Manager.AddTagToEntity(E, FMythicHydratedTag::StaticStruct());
    }
    FarEntities.Sort([&Manager](FMassEntityHandle A, FMassEntityHandle B) {
        return Manager.GetFragmentDataChecked<FMythicIdentityFragment>(A).GetEntityId().GetAuthorityGuid()
            < Manager.GetFragmentDataChecked<FMythicIdentityFragment>(B).GetEntityId().GetAuthorityGuid();
    });

    auto *SigProc = NewObject<UMythicSignificanceProcessor>(World);
    SigProc->CallInitialize(World, Manager.AsShared());
    const double StartedAt = FPlatformTime::Seconds();
    {
        UE::Mass::FProcessingContext ExecContext(Manager.AsShared(), 0.25f);
        UE::Mass::Executor::Run(*SigProc, ExecContext);
    }
    const double Elapsed = FPlatformTime::Seconds() - StartedAt;
    Manager.FlushCommands();

    const auto CheckBudget = [&](const TCHAR* Work, int32 Count, int32 Budget) {
        TestTrue(Work, Count > 0 && Count <= Budget);
        if (Elapsed < FTimespan::FromMicroseconds(Limits.Microseconds).GetTotalSeconds()) {
            TestEqual(Work, Count, Budget);
        }
    };

    int32 PromotedCount = 0;
    for (FMassEntityHandle E : NearEntities) {
        const FMythicSignificanceFragment &Sig = Manager.GetFragmentDataChecked<FMythicSignificanceFragment>(E);
        const bool bHydrated = Manager.DoesEntityHaveElement<FMythicHydratedTag>(E);
        if (Sig.Tier == EMythicSignificanceTier::Tier1_Reactive) {
            ++PromotedCount;
            TestTrue(TEXT("Promoted entity received full batched hydration composition"),
                bHydrated
                && Manager.GetFragmentDataPtr<FMythicPsychodynamicFragment>(E) != nullptr
                && Manager.GetFragmentDataPtr<FMythicPersonalityFragment>(E) != nullptr
                && Manager.GetFragmentDataPtr<FMythicSocialFragment>(E) != nullptr);
        } else {
            TestFalse(TEXT("Unpromoted near entity stays dehydrated"), bHydrated);
        }
    }
    CheckBudget(TEXT("Promotions use the admission budget unless the frame runs out of time"), PromotedCount, Limits.Promotions);

    int32 DemotedCount = 0;
    for (int32 Index = 0; Index < FarEntities.Num(); ++Index) {
        const auto E = FarEntities[Index];
        const FMythicSignificanceFragment &Sig = Manager.GetFragmentDataChecked<FMythicSignificanceFragment>(E);
        if (Sig.Tier == EMythicSignificanceTier::Tier0_Ambient) {
            TestEqual(TEXT("Releases follow entity authority order"), Index, DemotedCount);
            ++DemotedCount;
            TestTrue(TEXT("Demoted entity stripped all hydrated fragments and tag in one command"),
                !Manager.DoesEntityHaveElement<FMythicHydratedTag>(E)
                && Manager.GetFragmentDataPtr<FMythicPsychodynamicFragment>(E) == nullptr
                && Manager.GetFragmentDataPtr<FMythicPersonalityFragment>(E) == nullptr
                && Manager.GetFragmentDataPtr<FMythicSocialFragment>(E) == nullptr);
        } else {
            TestTrue(TEXT("NPCs still waiting for release keep their mind"), Manager.DoesEntityHaveElement<FMythicHydratedTag>(E));
        }
    }
    CheckBudget(TEXT("Releases use their own budget unless the frame runs out of time"), DemotedCount, Limits.Demotions);
    return true;
}

#endif
