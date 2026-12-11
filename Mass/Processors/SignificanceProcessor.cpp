
#include "Mass/Processors/SignificanceProcessor.h"
#include "Mass/Processors/PressureProcessor.h"
#include "Debug/MythicLivingWorldDecisionHistory.h"
#include "Mass/Processors/ActorSpawnProcessor.h"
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
#include "AI/NPCs/MythicAIController.h"
#include "AbilitySystemComponent.h"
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

    ExecutionOrder.ExecuteAfter.Add(UMythicPressureProcessor::StaticClass()->GetFName());

    AllSignificanceQuery.RegisterWithProcessor(*this);
}

void UMythicSignificanceProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager> &EntityManager) {
    AllSignificanceQuery.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    AllSignificanceQuery.AddRequirement<FMythicSignificanceFragment>(EMassFragmentAccess::ReadWrite);
    AllSignificanceQuery.AddRequirement<FMythicPsychodynamicFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    AllSignificanceQuery.AddRequirement<FMythicCreatureFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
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
#if WITH_GAMEPLAY_DEBUGGER
    const bool bHasWatches = FMythicLivingWorldDecisionHistory::HasWatches(*World);
#endif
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
            Observers.Add({Location, MythicPlacement::GetPreparationDistance(*Pawn, *Settings)});
        }
    }

    FMythicSignificanceRescorePass Rescores(NextRescoreIndex, Settings->MaxRescoresPerFrame);
    AllSignificanceQuery.ForEachEntityChunk(Context, [&](FMassExecutionContext &ChunkContext) {
        const int32 NumEntities = ChunkContext.GetNumEntities();
        const int32 Start = Rescores.BeginChunk(NumEntities);
        if (Rescores.Remaining <= 0 || Start == NumEntities) {
            return;
        }
        const auto IdentityView = ChunkContext.GetFragmentView<FMythicIdentityFragment>();
        auto SignificanceView = ChunkContext.GetMutableFragmentView<FMythicSignificanceFragment>();

        const bool bHasPsycho = ChunkContext.GetFragmentView<FMythicPsychodynamicFragment>().Num() > 0;
        const FMythicPsychodynamicFragment *PsychoData = nullptr;
        if (bHasPsycho) {
            PsychoData = ChunkContext.GetFragmentView<FMythicPsychodynamicFragment>().GetData();
        }

        for (int32 i = Start; i < NumEntities && Rescores.Remaining > 0; ++i) {
            FMythicSignificanceFragment &Sig = SignificanceView[i];

            if (!ShouldRescore(Sig.bDirty, Sig.Tier)) {
                continue;
            }

            Rescores.Consume(i);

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
    Rescores.Finish();

    int32 CognitiveActorCount = 0;
    int32 CreatureActiveCount = 0;
    int32 LivestockActiveCount = 0;
    int32 LocalLivestockActiveCount = 0;
    int32 LocalLivestockDemand = 0;
    TSet<FVector> LocalLivestockAnchors;
    TSet<FVector> RequestedLivestockAnchors;
    const UMythicPersistentNPCRegistry *CreatureRegistry = LWS->GetPersistentNPCRegistry();
    AllSignificanceQuery.ForEachEntityChunk(Context, [&](FMassExecutionContext &ChunkContext) {
        if (ChunkContext.DoesArchetypeHaveTag<FMythicDebugPedTag>()) {
            return;
        }
        const bool bCreatureChunk = ChunkContext.DoesArchetypeHaveTag<FMythicCreatureTag>();
        const int32 NumEntities = ChunkContext.GetNumEntities();
        const auto SignificanceView = ChunkContext.GetFragmentView<FMythicSignificanceFragment>();
        const auto Creatures = ChunkContext.GetFragmentView<FMythicCreatureFragment>();
        const auto Identities = ChunkContext.GetFragmentView<FMythicIdentityFragment>();
        for (int32 i = 0; i < NumEntities; ++i) {
            const bool bLivestock = bCreatureChunk && Creatures.IsValidIndex(i) && Creatures[i].IsDomestic();
            const bool bLocalLivestock = bLivestock && Identities[i].bHasSpawnOverride && CreatureRegistry
                && CreatureRegistry->ContainsEntityIdentity(Identities[i].EntityId)
                && !CreatureRegistry->IsPermaDead(Identities[i].EntityId)
                && LWS->FindCreatureEmbodimentClass(Creatures[i].SpeciesId)
                && IsInPreparationRange(Identities[i].SpawnOverridePos, Observers, 0.0f);
            if (SignificanceView[i].Tier >= EMythicSignificanceTier::Tier1_Reactive) {
                if (bCreatureChunk) { ++CreatureActiveCount; } else { ++CognitiveActorCount; }
                if (bLivestock) {
                    ++LivestockActiveCount;
                }
                if (bLocalLivestock) {
                    ++LocalLivestockActiveCount;
                    RequestedLivestockAnchors.Add(Identities[i].SpawnOverridePos);
                }
            }
            if (bLocalLivestock) {
                ++LocalLivestockDemand;
                LocalLivestockAnchors.Add(Identities[i].SpawnOverridePos);
            }
        }
    });

    const int32 MaxCognitiveActors = Settings->MaxCognitiveActors;
    const int32 MaxEmbodiedActors = Settings->MaxEmbodiedActors;
    const bool bHumanoidClassConfigured = !Settings->EmbodiedNPCClass.IsNull();
    const int32 MaxCreatureActors = Settings->MaxCreatureActors;
    const int32 LivestockReserve = FMythicCreatureBodyBudget::ComputeLivestockReserve(
        MaxCreatureActors, LocalLivestockDemand, LocalLivestockAnchors.Num());

    AllSignificanceQuery.ForEachEntityChunk(Context, [&](FMassExecutionContext &ChunkContext) {
        if (PromotionBudget <= 0 && DemotionBudget <= 0) {
            return;
        }

        const int32 NumEntities = ChunkContext.GetNumEntities();
        auto SignificanceView = ChunkContext.GetMutableFragmentView<FMythicSignificanceFragment>();

        const bool bChunkIsCreature = ChunkContext.DoesArchetypeHaveTag<FMythicCreatureTag>();
        const bool bDebugPed = ChunkContext.DoesArchetypeHaveTag<FMythicDebugPedTag>();

        const bool bBodyRequested = ChunkContext.DoesArchetypeHaveTag<FMythicActorSpawnRequestTag>();
        const bool bDespawnRequested = ChunkContext.DoesArchetypeHaveTag<FMythicActorDespawnRequestTag>();
        const auto Identities = ChunkContext.GetFragmentView<FMythicIdentityFragment>();
        const auto Creatures = ChunkContext.GetFragmentView<FMythicCreatureFragment>();

        for (int32 i = 0; i < NumEntities && (PromotionBudget > 0 || DemotionBudget > 0); ++i) {
            FMythicSignificanceFragment &Sig = SignificanceView[i];
            const FMythicIdentityFragment &Identity = Identities[i];
#if WITH_GAMEPLAY_DEBUGGER
            FMythicWatchedDecision Decision(bHasWatches ? FMythicLivingWorldDecisionHistory::Find(*World, Identity.EntityId) : nullptr,
                FMythicWatchedDecision::ESystem::Significance, Sig, TEXT("Evaluated tier and body demand"));
#endif
            const FMassEntityHandle Entity = ChunkContext.GetEntity(i);
            const AMythicNPCCharacter* Body = LWS->FindEmbodiedActor(Entity);
            const bool bLivestock = !bDebugPed && bChunkIsCreature && Creatures.IsValidIndex(i) && Creatures[i].IsDomestic();
            const FVector Home = (bLivestock || bDebugPed) && Identity.bHasSpawnOverride
                ? Identity.SpawnOverridePos : Grid->CellToWorld(Identity.Cell);
            const bool bLocalLivestock = bLivestock && Identity.bHasSpawnOverride && IsInPreparationRange(Home, Observers, 0.0f);
            const FVector Location = Body ? Body->GetActorLocation() : Home;
            const float RetentionMargin = Body ? 2.0f * Grid->GetCellSize() : 0.0f;
            const bool bProximityAdmission = bProxEmbodiment || bDebugPed;
            const bool bSpatialDemand = bProximityAdmission && IsInPreparationRange(Location, Observers, RetentionMargin);
            const bool bHasBodyClass = !bChunkIsCreature || (Creatures.IsValidIndex(i)
                && LWS->FindCreatureEmbodimentClass(Creatures[i].SpeciesId));
            Sig.BodyPromotionBlocker = EMythicBodyAdmissionBlocker::None;
            if (!bHasBodyClass && !Body) {
                Sig.BodyPromotionBlocker = EMythicBodyAdmissionBlocker::NoBodyClass;
                Sig.BodyAdmissionStage = EMythicBodyAdmissionStage::NoSpeciesBody;
                if (Sig.Tier == EMythicSignificanceTier::Tier0_Ambient) {
                    continue;
                }
            }
            const bool bBodyDemand = bHasBodyClass && (!bDebugPed || Identity.bHasSpawnOverride)
                && (bSpatialDemand || QualifiesForPromotion(Sig.Score, Settings->Tier2PromotionThreshold, 0.0f));
            const float Score = bSpatialDemand ? 1.0f : Sig.Score;
            const bool bMayHydrate = Sig.Tier == EMythicSignificanceTier::Tier0_Ambient
                && QualifiesForPromotion(Score, PromotionThreshold, Hysteresis);
            const bool bMayRequestBody = Sig.Tier == EMythicSignificanceTier::Tier1_Reactive
                && bBodyDemand && !bBodyRequested && !bDespawnRequested;

            if (!Body && bHasBodyClass) {
                if (!bChunkIsCreature && !bHumanoidClassConfigured) {
                    Sig.BodyPromotionBlocker = EMythicBodyAdmissionBlocker::NoBodyClass;
                }
                else if ((bMayHydrate || bMayRequestBody) && PromotionBudget <= 0) {
                    Sig.BodyPromotionBlocker = EMythicBodyAdmissionBlocker::PromotionBudget;
                }
                else if (!bBodyDemand) {
                    Sig.BodyPromotionBlocker = bProximityAdmission && !bSpatialDemand
                        ? EMythicBodyAdmissionBlocker::NoViewerInRange : EMythicBodyAdmissionBlocker::WaitingForScore;
                }
                else if (Sig.Tier == EMythicSignificanceTier::Tier0_Ambient && !bMayHydrate) {
                    Sig.BodyPromotionBlocker = EMythicBodyAdmissionBlocker::WaitingForScore;
                }
            }
            if (Sig.Tier >= EMythicSignificanceTier::Tier1_Reactive) {
                UMythicPersistentNPCRegistry *DeadReg = LWS->GetPersistentNPCRegistry();
                if (DeadReg && DeadReg->IsPermaDead(Identity.EntityId)) {
                    if (Sig.Tier == EMythicSignificanceTier::Tier2_Cognitive) {
                        Context.Defer().AddTag<FMythicActorDespawnRequestTag>(Entity);
                    }
                    Context.Defer().RemoveTag<FMythicHydratedTag>(Entity);
#if WITH_GAMEPLAY_DEBUGGER
                    Decision.Reason = TEXT("Persistent registry marks this individual dead");
                    if (Decision.History) Decision.History->VerifyHydration(Context.Defer(), Entity, false);
#endif
                    if (!bChunkIsCreature) {
                        Context.Defer().RemoveFragment<FMythicPsychodynamicFragment>(Entity);
                        Context.Defer().RemoveFragment<FMythicPersonalityFragment>(Entity);
                        Context.Defer().RemoveFragment<FMythicSocialFragment>(Entity);
                    }
                    Sig.Tier = EMythicSignificanceTier::Tier0_Ambient;
                    Sig.Score = 0.0f;
                    Sig.RelevantEventCount = 0;
                    Sig.BodyPromotionBlocker = EMythicBodyAdmissionBlocker::None;
                    if (!bDebugPed) {
                        --(bChunkIsCreature ? CreatureActiveCount : CognitiveActorCount);
                    }
                    if (bLivestock) {
                        --LivestockActiveCount;
                    }
                    continue;
                }
            }

            if (PromotionBudget > 0 && bMayHydrate) {
                const int32 HumanoidLimit = MaxCognitiveActors + (bBodyDemand ? MaxEmbodiedActors : 0);
                const bool bCreatureSlotsUsed = CreatureActiveCount >= MaxCreatureActors;
                const bool bUnrepresentedFarm = bLocalLivestock && !RequestedLivestockAnchors.Contains(Home)
                    && RequestedLivestockAnchors.Num() < MaxCreatureActors;
                const bool bCreaturePromotionCapped = bLivestock
                    ? bCreatureSlotsUsed && !bUnrepresentedFarm && !(bLocalLivestock && LocalLivestockActiveCount < LivestockReserve)
                    : bCreatureSlotsUsed || CreatureActiveCount - LivestockActiveCount >= MaxCreatureActors - LivestockReserve;
                const bool bOrdinaryBudgetFull = bChunkIsCreature ? bCreaturePromotionCapped : CognitiveActorCount >= HumanoidLimit;
                if (bDebugPed ? !bBodyDemand : bOrdinaryBudgetFull) {
                    if (!bDebugPed && Sig.BodyPromotionBlocker != EMythicBodyAdmissionBlocker::NoBodyClass) {
                        Sig.BodyPromotionBlocker = EMythicBodyAdmissionBlocker::HydratedBudget;
                    }
                    continue;
                }

                UMythicPersistentNPCRegistry *Registry = LWS->GetPersistentNPCRegistry();
                if (Registry && Registry->IsPermaDead(Identity.EntityId)) {
                    Sig.Score = 0.0f;
                    continue;
                }

                --PromotionBudget;
                if (!bDebugPed) {
                    ++(bChunkIsCreature ? CreatureActiveCount : CognitiveActorCount);
                }
                if (bLivestock) {
                    ++LivestockActiveCount;
                    if (bLocalLivestock) {
                        ++LocalLivestockActiveCount;
                        RequestedLivestockAnchors.Add(Home);
                    }
                }


                Context.Defer().AddTag<FMythicHydratedTag>(Entity);
#if WITH_GAMEPLAY_DEBUGGER
                Decision.Reason = bSpatialDemand ? TEXT("Observer in preparation range supplied proximity override")
                                                  : TEXT("Weighted significance reached hydration threshold");
                Decision.EffectiveScore = Score;
                Decision.Threshold = PromotionThreshold + Hysteresis;
                if (Decision.History) Decision.History->VerifyHydration(Context.Defer(), Entity, true);
#endif

                if (!bChunkIsCreature) {
                    Context.Defer().AddFragment<FMythicPsychodynamicFragment>(Entity);
                    Context.Defer().AddFragment<FMythicPersonalityFragment>(Entity);
                    Context.Defer().AddFragment<FMythicSocialFragment>(Entity);

                    UMythicFactionDatabase *FactionDB = LWS->GetFactionDatabase();
                    FMythicFactionData FData;
                    const bool bHasFaction = FactionDB && Identity.Faction.IsValid() && FactionDB->GetFaction(Identity.Faction, FData);
                    if (bHasFaction || bDebugPed) {
                        const FMythicPersonalityFragment GenPersonality = FMythicNPCGenerator::GeneratePersonality(
                            Identity.NameSeed, FData.Ideology, Identity.RoleTag);

                        Context.Defer().PushCommand<FMassDeferredChangeCompositionCommand>(
                            [Entity, GenPersonality](FMassEntityManager &Manager) {
                                if (Manager.IsEntityValid(Entity)) {
                                    if (auto *Personality = Manager.GetFragmentDataPtr<FMythicPersonalityFragment>(Entity)) {
                                        *Personality = GenPersonality;
                                    }
                                }
                            });
                    }

                    if (bHasFaction && !bDebugPed) {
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
            else if (PromotionBudget > 0 && bMayRequestBody) {
#if WITH_GAMEPLAY_DEBUGGER
                Decision.Reason = bSpatialDemand ? TEXT("Observer in preparation range requested a body")
                                                  : TEXT("Significance reached body request threshold");
                if (!bSpatialDemand) {
                    Decision.EffectiveScore = Sig.Score;
                    Decision.Threshold = Settings->Tier2PromotionThreshold;
                }
#endif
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
                if (!bDebugPed) {
                    --(bChunkIsCreature ? CreatureActiveCount : CognitiveActorCount);
                }
                if (bLivestock) {
                    --LivestockActiveCount;
                    if (bLocalLivestock) {
                        --LocalLivestockActiveCount;
                    }
                }

                Context.Defer().RemoveTag<FMythicHydratedTag>(Entity);
                if (!bChunkIsCreature) {
                    Context.Defer().RemoveFragment<FMythicPsychodynamicFragment>(Entity);
                    Context.Defer().RemoveFragment<FMythicPersonalityFragment>(Entity);
                    Context.Defer().RemoveFragment<FMythicSocialFragment>(Entity);
                }

                Sig.Tier = EMythicSignificanceTier::Tier0_Ambient;
                Sig.RelevantEventCount = 0;
#if WITH_GAMEPLAY_DEBUGGER
                Decision.Reason = TEXT("Effective significance fell to demotion threshold; releasing hydration");
                Decision.EffectiveScore = Score;
                Decision.Threshold = DemotionThreshold - Hysteresis;
                if (Decision.History) Decision.History->VerifyHydration(Context.Defer(), Entity, false);
#endif

                UE_LOG(LogMythLivingWorld, Log, TEXT("Significance: Demoted entity to Tier0_Ambient (score=%.2f, cognitive=%d/%d)"),
                       Sig.Score, CognitiveActorCount, MaxCognitiveActors);
            }
            else if (DemotionBudget > 0 && Sig.Tier == EMythicSignificanceTier::Tier2_Cognitive
                && QualifiesForDemotion(Score, DemotionThreshold, Hysteresis)
                && !bDespawnRequested && !HasActiveBodyUse(Body) && !(PartySubsystem && PartySubsystem->IsCompanionEntity(Entity))) {
                --DemotionBudget;
                Context.Defer().AddFragment<FMythicBodyReleaseFragment>(Entity);
                Context.Defer().AddTag<FMythicActorDespawnRequestTag>(Entity);
#if WITH_GAMEPLAY_DEBUGGER
                Decision.Reason = TEXT("Requested body release at demotion cutoff");
                Decision.EffectiveScore = Score;
                Decision.Threshold = DemotionThreshold - Hysteresis;
#endif
            }
#if WITH_GAMEPLAY_DEBUGGER
            else if (Decision.History && Sig.Tier == EMythicSignificanceTier::Tier2_Cognitive) {
                Decision.EffectiveScore = Score;
                Decision.Threshold = DemotionThreshold - Hysteresis;
                if (bDespawnRequested) {
                    Decision.Reason = TEXT("Waiting for queued body release");
                } else if (!QualifiesForDemotion(Score, DemotionThreshold, Hysteresis)) {
                    Decision.Reason = bSpatialDemand ? TEXT("Observer in retention range keeps the body active")
                        : TEXT("Significance remains above the release threshold");
                } else if (DemotionBudget == 0) {
                    Decision.Reason = TEXT("Body release deferred by this frame's demotion budget");
                } else {
                    Decision.Reason = TEXT("Party membership retains this companion");
                }
            }
#endif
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

bool UMythicSignificanceProcessor::HasActiveBodyUse(const AMythicNPCCharacter* Body) {
    if (!Body) return false;
    const auto* AI = Cast<AMythicAIController>(Body->GetController());
    const auto* ASC = Body->GetAbilitySystemComponent();
    return Body->IsPlayerControlled() || IsValid(Body->GetEngagedTarget())
        || (AI && IsValid(AI->GetCurrentHostileTarget())) || (ASC && ASC->GetAnimatingAbility());
}

bool UMythicSignificanceProcessor::ShouldRescore(bool bDirty, EMythicSignificanceTier Tier) {
    return bDirty || Tier != EMythicSignificanceTier::Tier0_Ambient;
}
