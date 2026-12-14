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
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicPopulationCensusSubsystem.h"
#include "Mass/Processors/CreatureEcologyProcessor.h"
#include "Mass/Processors/SignificanceProcessor.h"
#include "Mass/Tags/MythicMassTags.h"
#include "Misc/ScopeExit.h"
#include "Replication/MythicMassViewers.h"
#include "Settings/MythicPopulationSettings.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/LivingWorld/Creatures/CreatureSpeciesTypes.h"
#include "World/LivingWorld/LivingWorldSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicPedFactory.h"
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

    FGameplayTag SelectedSpecies;
    for (const auto &Pair : Living->GetCreatureSpeciesRows()) {
        if (Pair.Value && Pair.Value->Habitat != EMythicCreatureHabitat::Domestic) {
            SelectedSpecies = Pair.Value->SpeciesTag;
            break;
        }
    }
    if (!TestTrue(TEXT("Found non-domestic species for ecology pass test"), SelectedSpecies.IsValid())) {
        return false;
    }

    const FMythicCellCoord OriginCell = Living->GetTerritoryGrid()->WorldToCell(FVector::ZeroVector);
    const FMythicCellCoord FarDenCell(OriginCell.X + 20, OriginCell.Y + 20);
    FMythicPedSpawnRequest Request;
    Request.Purpose = EMythicPedPurpose::Ecology;
    Request.Species = SelectedSpecies;
    Request.Cell = OriginCell;

    TArray<FMythicCreaturePedData> Peds;
    constexpr int32 EntityCount = 24;
    Peds.Reserve(EntityCount);
    for (int32 Index = 0; Index < EntityCount; ++Index) {
        FMythicCreaturePedData Item;
        if (!TestTrue(TEXT("Prepared fauna ped"), MythicPedFactory::PrepareSpawn(*Living, Request, Item))) {
            return false;
        }
        Item.Creature.BaseAggression = 0.25f;
        Item.Creature.CurrentAggression = 0.25f;
        Item.Creature.DenCell = (Index % 2 == 0) ? OriginCell : FarDenCell;
        Peds.Add(MoveTemp(Item));
    }

    FMassEntityManager &Manager = Mass->GetMutableEntityManager();
    const TArray<FMassEntityHandle> Entities = MythicPedFactory::CreateCreatureEntities(Manager, Peds, EMythicPedProjection::Population);
    if (!TestEqual(TEXT("Created all test fauna entities"), Entities.Num(), EntityCount)) {
        return false;
    }

    auto *EcologyProc = NewObject<UMythicCreatureEcologyProcessor>(World);
    EcologyProc->CallInitialize(World, Manager.AsShared());
    {
        UE::Mass::FProcessingContext ExecContext(Manager.AsShared(), Living->GetSettings()->CreatureEcologyIntervalSeconds);
        UE::Mass::Executor::Run(*EcologyProc, ExecContext);
    }

    const float Boost = Living->GetSettings()->TerritorialAggressionBoost;
    for (int32 Index = 0; Index < EntityCount; ++Index) {
        const FMassEntityHandle Handle = Entities[Index];
        const FMythicIdentityFragment &Id = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Handle);
        const FMythicCreatureFragment &Data = Manager.GetFragmentDataChecked<FMythicCreatureFragment>(Handle);
        const bool bNearDen = UMythicCreatureEcologyProcessor::IsNearDen(Data, Id.Cell);
        TestEqual(TEXT("Near-den matches even/odd test split"), bNearDen, (Index % 2) == 0);
        const float ExpectedAggression = UMythicCreatureEcologyProcessor::ComputeTerritorialAggression(
            Data.BaseAggression, bNearDen, Boost);
        TestEqual(TEXT("Parallel Pass 2 computes exact territorial aggression per entity"), Data.CurrentAggression, ExpectedAggression);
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
    FMythicPedSpawnRequest Request;
    Request.Purpose = EMythicPedPurpose::Ambient;
    Request.Cell = OriginCell;

    MythicPedFactory::FRoleBatch Batch;
    if (!TestTrue(TEXT("Resolved role batch for NPCs"), MythicPedFactory::Resolve(*Living, Request, Batch))) {
        return false;
    }

    TArray<FMythicHumanoidPedData> NearPeds;
    TArray<FMythicHumanoidPedData> FarPeds;
    constexpr int32 GroupCount = 6;
    NearPeds.Reserve(GroupCount);
    FarPeds.Reserve(GroupCount);
    for (int32 Index = 0; Index < GroupCount; ++Index) {
        FMythicHumanoidPedData NearItem;
        FMythicHumanoidPedData FarItem;
        if (!TestTrue(TEXT("Prepared near NPC"), MythicPedFactory::PrepareSpawn(*Living, Request, Batch, NearItem))
            || !TestTrue(TEXT("Prepared far NPC"), MythicPedFactory::PrepareSpawn(*Living, Request, Batch, FarItem))) {
            return false;
        }
        NearItem.Identity.Cell = OriginCell;
        FarItem.Identity.Cell = FarCell;
        NearPeds.Add(MoveTemp(NearItem));
        FarPeds.Add(MoveTemp(FarItem));
    }

    FMassEntityManager &Manager = Mass->GetMutableEntityManager();
    const TArray<FMassEntityHandle> NearEntities = MythicPedFactory::CreateHumanoidEntities(Manager, NearPeds, EMythicPedProjection::Population);
    const TArray<FMassEntityHandle> FarEntities = MythicPedFactory::CreateHumanoidEntities(Manager, FarPeds, EMythicPedProjection::Population);
    if (!TestEqual(TEXT("Near entities created"), NearEntities.Num(), GroupCount)
        || !TestEqual(TEXT("Far entities created"), FarEntities.Num(), GroupCount)) {
        return false;
    }

    // Configure near entities at Tier0 ready for hydration and far entities already hydrated ready for demotion.
    for (FMassEntityHandle E : NearEntities) {
        FMythicSignificanceFragment &Sig = Manager.GetFragmentDataChecked<FMythicSignificanceFragment>(E);
        Sig.Tier = EMythicSignificanceTier::Tier0_Ambient;
        Sig.Score = 1.0f;
        Sig.bDirty = false;
    }

    TArray<FMythicEntityId> SortedFarIds;
    SortedFarIds.Reserve(GroupCount);
    for (FMassEntityHandle E : FarEntities) {
        FMythicSignificanceFragment &Sig = Manager.GetFragmentDataChecked<FMythicSignificanceFragment>(E);
        Sig.Tier = EMythicSignificanceTier::Tier1_Reactive;
        Sig.Score = 0.0f;
        Sig.bDirty = false;
        SortedFarIds.Add(Manager.GetFragmentDataChecked<FMythicIdentityFragment>(E).EntityId);

        Manager.AddFragmentToEntity(E, FMythicPsychodynamicFragment::StaticStruct());
        Manager.AddFragmentToEntity(E, FMythicPersonalityFragment::StaticStruct());
        Manager.AddFragmentToEntity(E, FMythicSocialFragment::StaticStruct());
        Manager.AddTagToEntity(E, FMythicHydratedTag::StaticStruct());
    }
    SortedFarIds.Sort([](const FMythicEntityId &A, const FMythicEntityId &B) {
        return A.GetAuthorityGuid() < B.GetAuthorityGuid();
    });

    auto *SigProc = NewObject<UMythicSignificanceProcessor>(World);
    SigProc->CallInitialize(World, Manager.AsShared());
    {
        UE::Mass::FProcessingContext ExecContext(Manager.AsShared(), 0.25f);
        UE::Mass::Executor::Run(*SigProc, ExecContext);
    }
    Manager.FlushCommands();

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
    const int32 ExpectedBudget = UMythicPopulationSettings::Get().PromotionsPerPlayer;
    TestEqual(TEXT("Promotion pass hydrated exact per-player promotion budget"), PromotedCount, ExpectedBudget);

    int32 DemotedCount = 0;
    for (FMassEntityHandle E : FarEntities) {
        const FMythicSignificanceFragment &Sig = Manager.GetFragmentDataChecked<FMythicSignificanceFragment>(E);
        const FMythicEntityId &EntityId = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(E).EntityId;
        const int32 OrderIndex = SortedFarIds.Find(EntityId);
        const bool bExpectedDemoted = OrderIndex != INDEX_NONE && OrderIndex < ExpectedBudget;
        if (Sig.Tier == EMythicSignificanceTier::Tier0_Ambient) {
            ++DemotedCount;
            TestTrue(TEXT("Demotion selection follows deterministic EntityId authority order"), bExpectedDemoted);
            TestTrue(TEXT("Demoted entity stripped all hydrated fragments and tag in one command"),
                !Manager.DoesEntityHaveElement<FMythicHydratedTag>(E)
                && Manager.GetFragmentDataPtr<FMythicPsychodynamicFragment>(E) == nullptr
                && Manager.GetFragmentDataPtr<FMythicPersonalityFragment>(E) == nullptr
                && Manager.GetFragmentDataPtr<FMythicSocialFragment>(E) == nullptr);
        } else {
            TestFalse(TEXT("Remaining far entity above budget stayed Tier1"), bExpectedDemoted);
        }
    }
    TestEqual(TEXT("Demotion pass demoted exact deterministic budget"), DemotedCount, ExpectedBudget);
    return true;
}

#endif
