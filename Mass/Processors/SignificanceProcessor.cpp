
#include "Mass/Processors/SignificanceProcessor.h"
#include "Algo/AnyOf.h"
#include "MassEntitySubsystem.h"
#include "MassExecutionContext.h"
#include "MassCommandBuffer.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Tags/MythicMassTags.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/LivingWorldSettings.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "AI/Party/PartySubsystem.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "GameFramework/Pawn.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "GameFramework/PlayerController.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"

namespace {
struct FPopulationObserver {
    FVector Location;
    float PreparationDistance;
};

bool IsInPreparationRange(const FVector& Location, TConstArrayView<FPopulationObserver> Observers, float ExtraDistance) {
    return Algo::AnyOf(Observers, [&](const FPopulationObserver& Observer) {
        return FVector::DistSquared2D(Location, Observer.Location)
            <= FMath::Square(Observer.PreparationDistance + ExtraDistance);
    });
}
}

UMythicSignificanceProcessor::UMythicSignificanceProcessor() {
    ProcessingPhase = EMassProcessingPhase::PrePhysics;
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = true;
    bAutoRegisterWithProcessingPhases = true;

    ExecutionOrder.ExecuteAfter.Add(TEXT("UMythicPressureProcessor"));

    AllSignificanceQuery.RegisterWithProcessor(*this);
}

void UMythicSignificanceProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) {
    AllSignificanceQuery.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    AllSignificanceQuery.AddRequirement<FMythicSignificanceFragment>(EMassFragmentAccess::ReadWrite);
    AllSignificanceQuery.AddRequirement<FMythicPsychodynamicFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
}

void UMythicSignificanceProcessor::Execute(FMassEntityManager &EntityManager, FMassExecutionContext &Context) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicSignificance_Execute);

    UWorld *World = GetWorld();
    if (!World) {
        return;
    }

    UGameInstance *GI = World->GetGameInstance();
    if (!GI) {
        return;
    }

    UMythicLivingWorldSubsystem *LWS = GI->GetSubsystem<UMythicLivingWorldSubsystem>();
    if (!LWS || !LWS->IsSystemActive()) {
        return;
    }

    const UMythicLivingWorldSettings *Settings = LWS->GetSettings();
    if (!Settings) {
        return;
    }

    const UMythicPartySubsystem *PartySubsystem = World->GetSubsystem<UMythicPartySubsystem>();

    TimeSinceLastTick += Context.GetDeltaTimeSeconds();
    if (TimeSinceLastTick < Settings->SignificanceIntervalSeconds) {
        return;
    }
    TimeSinceLastTick = 0.0f;

    const float PromotionThreshold = Settings->PromotionThreshold;
    const float DemotionThreshold = Settings->DemotionThreshold;
    const float Hysteresis = Settings->SignificanceHysteresisMargin;
    const float ProxWeight = Settings->ProximityWeight;
    const float EventWeight = Settings->EventCountWeight;
    const float EmotionWeight = Settings->EmotionalIntensityWeight;
    const float SpawnRadius = Settings->PopulationSpawnRadius;
    const float EventCountFullScore = Settings->EventCountFullScore;
    const float EmotionalPressureFullScore = Settings->EmotionalPressureFullScore;
    const bool bProxEmbodiment = Settings->bProximityForcesEmbodiment;
    int32 RescoreBudget = Settings->MaxRescoresPerFrame;
    int32 PromotionBudget = Settings->MaxPromotionsPerFrame;
    int32 DemotionBudget = Settings->MaxPromotionsPerFrame;

    TArray<FMythicCellCoord, TInlineAllocator<4>> PlayerCells;
    TArray<FPopulationObserver, TInlineAllocator<4>> Observers;
    const UMythicTerritoryGrid *Grid = LWS->GetTerritoryGrid();
    if (!Grid) {
        return;
    }

    for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It) {
        const APlayerController *Controller = It->Get();
        const APawn *Pawn = Controller ? Controller->GetPawn() : nullptr;
        if (Pawn) {
            const FVector Location = Pawn->GetActorLocation();
            PlayerCells.Add(Grid->WorldToCell(Location));
            Observers.Add({Location, MythicPlacement::GetPreparationDistance(*Pawn)});
        }
    }

    AllSignificanceQuery.ForEachEntityChunk(Context, [&](FMassExecutionContext &ChunkContext) {
        if (RescoreBudget <= 0) {
            return;
        }

        const int32 NumEntities = ChunkContext.GetNumEntities();
        const auto IdentityView = ChunkContext.GetFragmentView<FMythicIdentityFragment>();
        auto SignificanceView = ChunkContext.GetMutableFragmentView<FMythicSignificanceFragment>();

        const bool bHasPsycho = ChunkContext.GetFragmentView<FMythicPsychodynamicFragment>().Num() > 0;
        const FMythicPsychodynamicFragment *PsychoData = nullptr;
        if (bHasPsycho) {
            PsychoData = ChunkContext.GetFragmentView<FMythicPsychodynamicFragment>().GetData();
        }

        for (int32 i = 0; i < NumEntities && RescoreBudget > 0; ++i) {
            FMythicSignificanceFragment &Sig = SignificanceView[i];

            if (!ShouldRescore(Sig.bDirty, Sig.Tier)) {
                continue;
            }

            --RescoreBudget;

            const float ProximityScore = ComputeProximityScore(IdentityView[i].Cell, PlayerCells, SpawnRadius);

            const float EventScore = FMath::Min(1.0f, static_cast<float>(Sig.RelevantEventCount) / EventCountFullScore);

            float EmotionScore = 0.0f;
            if (bHasPsycho && PsychoData) {
                float TotalPressure = 0.0f;
                for (int32 c = 0; c < PressureChannelCount; ++c) {
                    TotalPressure += PsychoData[i].Pressure[c];
                }
                EmotionScore = FMath::Min(1.0f, TotalPressure / EmotionalPressureFullScore);
            }

            const float WeightedScore = FMath::Clamp(
                ProxWeight * ProximityScore + EventWeight * EventScore + EmotionWeight * EmotionScore,
                0.0f, 1.0f);

            Sig.Score = WeightedScore;
            Sig.bDirty = false;
        }
    });

    int32 CognitiveActorCount = 0;
    int32 CreatureActiveCount = 0;
    AllSignificanceQuery.ForEachEntityChunk(Context, [&CognitiveActorCount, &CreatureActiveCount](FMassExecutionContext &ChunkContext) {
        const bool bCreatureChunk = ChunkContext.DoesArchetypeHaveTag<FMythicCreatureTag>();
        const int32 NumEntities = ChunkContext.GetNumEntities();
        const auto SignificanceView = ChunkContext.GetFragmentView<FMythicSignificanceFragment>();
        for (int32 i = 0; i < NumEntities; ++i) {
            if (SignificanceView[i].Tier >= EMythicSignificanceTier::Tier1_Reactive) {
                if (bCreatureChunk) { ++CreatureActiveCount; } else { ++CognitiveActorCount; }
            }
        }
    });

    const int32 MaxCognitiveActors = Settings->MaxCognitiveActors;
    const int32 MaxEmbodiedActors = Settings->MaxEmbodiedActors;
    const bool bCreatureEmbodimentConfigured = !Settings->EmbodiedCreatureClass.IsNull();
    const int32 MaxCreatureActors = Settings->MaxCreatureActors;

    AllSignificanceQuery.ForEachEntityChunk(Context, [&](FMassExecutionContext &ChunkContext) {
        if (PromotionBudget <= 0 && DemotionBudget <= 0) {
            return;
        }

        const int32 NumEntities = ChunkContext.GetNumEntities();
        auto SignificanceView = ChunkContext.GetMutableFragmentView<FMythicSignificanceFragment>();

        const bool bChunkIsCreature = ChunkContext.DoesArchetypeHaveTag<FMythicCreatureTag>();

        const bool bBodyRequested = ChunkContext.DoesArchetypeHaveTag<FMythicActorSpawnRequestTag>();
        const bool bDespawnRequested = ChunkContext.DoesArchetypeHaveTag<FMythicActorDespawnRequestTag>();
        const auto Identities = ChunkContext.GetFragmentView<FMythicIdentityFragment>();

        for (int32 i = 0; i < NumEntities && (PromotionBudget > 0 || DemotionBudget > 0); ++i) {
            FMythicSignificanceFragment &Sig = SignificanceView[i];
            const FMythicIdentityFragment &Identity = Identities[i];
            const FMassEntityHandle Entity = ChunkContext.GetEntity(i);
            const AMythicNPCCharacter* Body = LWS->FindEmbodiedActor(Entity);
            const FVector Location = Body ? Body->GetActorLocation() : Grid->CellToWorld(Identity.Cell);
            const float RetentionMargin = Body ? 2.0f * Grid->GetCellSize() : 0.0f;
            const bool bSpatialDemand = bProxEmbodiment && IsInPreparationRange(Location, Observers, RetentionMargin);
            const bool bBodyDemand = (!bChunkIsCreature || bCreatureEmbodimentConfigured)
                && (bSpatialDemand || QualifiesForPromotion(Sig.Score, Settings->Tier2PromotionThreshold, 0.0f));
            const float Score = bSpatialDemand ? 1.0f : Sig.Score;

            if (Sig.Tier >= EMythicSignificanceTier::Tier1_Reactive) {
                UMythicPersistentNPCRegistry *DeadReg = LWS->GetPersistentNPCRegistry();
                if (DeadReg && DeadReg->IsPermaDead(Identity.EntityId)) {
                    if (Sig.Tier == EMythicSignificanceTier::Tier2_Cognitive) {
                        Context.Defer().AddTag<FMythicActorDespawnRequestTag>(Entity);
                    }
                    Context.Defer().RemoveTag<FMythicHydratedTag>(Entity);
                    if (!bChunkIsCreature) {
                        Context.Defer().RemoveFragment<FMythicPsychodynamicFragment>(Entity);
                        Context.Defer().RemoveFragment<FMythicPersonalityFragment>(Entity);
                        Context.Defer().RemoveFragment<FMythicSocialFragment>(Entity);
                    }
                    Sig.Tier = EMythicSignificanceTier::Tier0_Ambient;
                    Sig.Score = 0.0f;
                    Sig.RelevantEventCount = 0;
                    if (bChunkIsCreature) { --CreatureActiveCount; } else { --CognitiveActorCount; }
                    continue;
                }
            }

            if (PromotionBudget > 0
                && Sig.Tier == EMythicSignificanceTier::Tier0_Ambient
                && QualifiesForPromotion(Score, PromotionThreshold, Hysteresis)) {
                const int32 HumanoidLimit = MaxCognitiveActors + (bBodyDemand ? MaxEmbodiedActors : 0);
                if (bChunkIsCreature ? (CreatureActiveCount >= MaxCreatureActors)
                                     : (CognitiveActorCount >= HumanoidLimit)) {
                    continue;
                }

                UMythicPersistentNPCRegistry *Registry = LWS->GetPersistentNPCRegistry();
                if (Registry && Registry->IsPermaDead(Identity.EntityId)) {
                    Sig.Score = 0.0f;
                    continue;
                }

                --PromotionBudget;
                if (bChunkIsCreature) { ++CreatureActiveCount; } else { ++CognitiveActorCount; }


                Context.Defer().AddTag<FMythicHydratedTag>(Entity);

                if (!bChunkIsCreature) {
                    Context.Defer().AddFragment<FMythicPsychodynamicFragment>(Entity);
                    Context.Defer().AddFragment<FMythicPersonalityFragment>(Entity);
                    Context.Defer().AddFragment<FMythicSocialFragment>(Entity);

                    UMythicFactionDatabase *FactionDB = LWS->GetFactionDatabase();
                    if (FactionDB && Identity.Faction.IsValid()) {
                        FMythicFactionData FData;
                        if (FactionDB->GetFaction(Identity.Faction, FData)) {
                            FMythicPersonalityFragment GenPersonality = FMythicNPCGenerator::GeneratePersonality(
                                Identity.NameSeed, FData.Ideology, Identity.RoleTag);

                            Context.Defer().PushCommand<FMassDeferredChangeCompositionCommand>(
                                [Entity, GenPersonality](FMassEntityManager &Manager) {
                                    if (Manager.IsEntityValid(Entity)) {
                                        FMythicPersonalityFragment *Personality = Manager.GetFragmentDataPtr<FMythicPersonalityFragment>(Entity);
                                        if (Personality) {
                                            *Personality = GenPersonality;
                                        }
                                    }
                                });
                        }
                    }

                    if (FactionDB && Identity.Faction.IsValid()) {
                        LWS->ReportLeaderCandidate(
                            Identity.Faction,
                            Identity.EntityId,
                            Sig.Score);
                    }
                }

                Sig.Tier = EMythicSignificanceTier::Tier1_Reactive;
                if (bBodyDemand && !bBodyRequested) {
                    Sig.BodyAdmissionStage = EMythicBodyAdmissionStage::Requested;
                    Context.Defer().AddTag<FMythicActorSpawnRequestTag>(Entity);
                }
            }
            else if (PromotionBudget > 0 && Sig.Tier == EMythicSignificanceTier::Tier1_Reactive
                && bBodyDemand && !bBodyRequested && !bDespawnRequested) {
                --PromotionBudget;
                Sig.BodyAdmissionStage = EMythicBodyAdmissionStage::Requested;
                Context.Defer().AddTag<FMythicActorSpawnRequestTag>(Entity);
            }
            else if (DemotionBudget > 0
                && Sig.Tier == EMythicSignificanceTier::Tier1_Reactive
                && QualifiesForDemotion(Score, DemotionThreshold, Hysteresis)
                && !bBodyRequested && !bDespawnRequested
                && !(PartySubsystem && PartySubsystem->IsCompanionEntity(Entity))) {
                --DemotionBudget;
                if (bChunkIsCreature) { --CreatureActiveCount; } else { --CognitiveActorCount; }

                Context.Defer().RemoveTag<FMythicHydratedTag>(Entity);
                if (!bChunkIsCreature) {
                    Context.Defer().RemoveFragment<FMythicPsychodynamicFragment>(Entity);
                    Context.Defer().RemoveFragment<FMythicPersonalityFragment>(Entity);
                    Context.Defer().RemoveFragment<FMythicSocialFragment>(Entity);
                }

                Sig.Tier = EMythicSignificanceTier::Tier0_Ambient;
                Sig.RelevantEventCount = 0;

                UE_LOG(LogMythLivingWorld, Log, TEXT("Significance: Demoted entity to Tier0_Ambient (score=%.2f, cognitive=%d/%d)"),
                       Sig.Score, CognitiveActorCount, MaxCognitiveActors);
            }
            else if (DemotionBudget > 0 && Sig.Tier == EMythicSignificanceTier::Tier2_Cognitive
                && QualifiesForDemotion(Score, DemotionThreshold, Hysteresis)
                && !bDespawnRequested && !(PartySubsystem && PartySubsystem->IsCompanionEntity(Entity))) {
                --DemotionBudget;
                Context.Defer().AddTag<FMythicActorDespawnRequestTag>(Entity);
            }
        }
    });
}

float UMythicSignificanceProcessor::ComputeProximityScore(const FMythicCellCoord &EntityCell, TConstArrayView<FMythicCellCoord> PlayerCells, float SpawnRadius) {
    float ProximityScore = 0.0f;
    const float SafeRadius = FMath::Max(SpawnRadius, 1.0f);
    for (const FMythicCellCoord &PlayerCell : PlayerCells) {
        const float CellDist = static_cast<float>(
            FMath::Abs(EntityCell.X - PlayerCell.X) + FMath::Abs(EntityCell.Y - PlayerCell.Y));
        ProximityScore = FMath::Max(ProximityScore, FMath::Max(0.0f, 1.0f - (CellDist / SafeRadius)));
    }
    return ProximityScore;
}

bool UMythicSignificanceProcessor::QualifiesForPromotion(float Score, float Threshold, float Hysteresis) {
    return Score >= Threshold + Hysteresis;
}

bool UMythicSignificanceProcessor::QualifiesForDemotion(float Score, float Threshold, float Hysteresis) {
    return Score <= Threshold - Hysteresis;
}

bool UMythicSignificanceProcessor::ShouldRescore(bool bDirty, EMythicSignificanceTier Tier) {
    return bDirty || Tier != EMythicSignificanceTier::Tier0_Ambient;
}
