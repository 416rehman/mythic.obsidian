
#include "World/LivingWorld/EmergentQuests/MythicApexHuntSubsystem.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicDirectorSettings.h"

#include "Mass/MythicMassSignals.h"
#include "MassCommonFragments.h"
#include "MassEntitySubsystem.h"
#include "MassSignalSubsystem.h"
#include "Objectives/ObjectiveDefinition.h"
#include "Objectives/ObjectiveTracker.h"
#include "Rewards/LootReward.h"
#include "Rewards/ItemReward.h"
#include "GAS/MythicTags_GAS.h"
#include "Replication/MythicMassViewers.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Knowledge/MythicCodexComponent.h"
#include "World/LivingWorld/Pressure/MythicRegionalPressureSubsystem.h"
#include "World/LivingWorld/Pressure/MythicTags_Pressure.h"
#include "World/LivingWorld/Encounters/EncounterDirector.h"
#include "World/Hunting/MythicSpoorTrail.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/EnvironmentController/EnvironmentTags.h"
#include "World/EnvironmentController/MythicEnvironmentSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "GameFramework/Pawn.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "Mythic.h"


void UMythicApexHuntSubsystem::OnWorldBeginPlay(UWorld &InWorld) {
    const auto &Config = UMythicDirectorSettings::Get().ApexHunts;
    Super::OnWorldBeginPlay(InWorld);
    if (InWorld.GetNetMode() == NM_Client) {
        return;
    }
    SpoorConfig = UMythicDirectorSettings::Get().Spoor;
    bEnabled = UMythicDirectorSettings::Get().bEnableApexHunts;
    if (bEnabled && Config.Targets.Num() > 0) {
        if (auto* Signals = InWorld.GetSubsystem<UMassSignalSubsystem>()) {
            Signals->GetSignalDelegateByName(MythicMass::Died()).AddUObject(this, &ThisClass::HandleApexDeath);
        }
        const UMythicClockSettings *ClockSettings = GetDefault<UMythicClockSettings>();
        const double Interval = ClockSettings ? ClockSettings->CadenceInterval(ClockSettings->ApexHuntCadenceId) : 0.0;
        if (ClockSettings) {
            CheckCadenceHandle = UMythicClockSubsystem::RegisterWorldCadence(
                &InWorld, ClockSettings->ApexHuntCadenceId, TOptional<uint32>{},
                FSimpleDelegate::CreateUObject(this, &UMythicApexHuntSubsystem::HandleCheck));
        }
        UE_LOG(Myth, Log, TEXT("ApexHunt: live (%d hunt targets, check every %.0fs)"), Config.Targets.Num(), Interval);
    }
}

void UMythicApexHuntSubsystem::Deinitialize() {
    UMythicClockSubsystem::CancelHandle(GetWorld(), CheckCadenceHandle);
    if (auto* Signals = GetWorld()->GetSubsystem<UMassSignalSubsystem>()) {
        Signals->GetSignalDelegateByName(MythicMass::Died()).RemoveAll(this);
    }
    ActiveOffers.Reset();
    ActiveObjectiveRoots.Reset();
    Super::Deinitialize();
}

bool UMythicApexHuntSubsystem::IsAuthority() const {
    const UWorld *World = GetWorld();
    return World && World->IsGameWorld() && World->GetNetMode() != NM_Client;
}

double UMythicApexHuntSubsystem::Now() const {
    const UWorld *World = GetWorld();
    return World ? UMythicClockSubsystem::Now(*World) : 0.0;
}

bool UMythicApexHuntSubsystem::IsRainingNow() const {
    const UWorld *World = GetWorld();
    const UMythicEnvironmentSubsystem *Env = UWorld::GetSubsystem<UMythicEnvironmentSubsystem>(World);
    return Env && Env->MatchesWeather(Environment_Weather_Rain);
}


void UMythicApexHuntSubsystem::HandleCheck() {
    const auto &Config = UMythicDirectorSettings::Get().ApexHunts;
    if (!IsAuthority() || !bEnabled) {
        return;
    }
    const auto* Director = GetWorld()->GetSubsystem<UMythicEncounterDirector>();
    if (!Director) return;
    for (int32 i = ActiveOffers.Num() - 1; i >= 0; --i) {
        const auto& Offer = ActiveOffers[i];
        if (!Director->GetActiveEncounters().ContainsByPredicate([&](const FMythicActiveEncounter& Active) {
                return Active.EncounterId == Offer.EncounterId && Active.State == EMythicEncounterState::Active
                    && Active.SpawnedEntities.Contains(Offer.Apex);
            })) RetireOffer(i);
    }

    for (int32 TargetIdx = 0; TargetIdx < Config.Targets.Num(); ++TargetIdx) {
        bool bActive = false;
        for (const FMythicActiveApexOffer &Offer : ActiveOffers) {
            if (Offer.TargetIndex == TargetIdx) {
                bActive = true;
                break;
            }
        }
        if (!bActive) {
            TryOfferTarget(TargetIdx);
        }
    }
}

bool UMythicApexHuntSubsystem::TryOfferTarget(int32 TargetIndex) {
    const auto &Config = UMythicDirectorSettings::Get().ApexHunts;
    UWorld *World = GetWorld();
    if (!World || !Config.Targets.IsValidIndex(TargetIndex)) {
        return false;
    }
    const FMythicApexHuntTarget &HuntTarget = Config.Targets[TargetIndex];
    const auto *Kind = MythicNpcSpawner::GetKinds().Find(HuntTarget.Kind);
    if (!Kind || Kind->Profile.Habitat != EMythicNpcHabitat::Wild || !Kind->Body.Bestiary.IsValid()) {
        if (!bWarnedMissingContent) {
            bWarnedMissingContent = true;
            UE_LOG(Myth, Warning, TEXT("ApexHunt needs a bestiary entry and a wild kind."));
        }
        return false;
    }

    const double CurrentTime = Now();
    const double *LastEnd = LastOfferEndTimeByTarget.Find(TargetIndex);
    const double SecondsSinceLast = LastEnd ? (CurrentTime - *LastEnd) : -1.0;
    const FGameplayTag PressureChannel = FMythicApexHuntRules::PressureChannel(&HuntTarget);
    UMythicRegionalPressureSubsystem *Pressure = World->GetSubsystem<UMythicRegionalPressureSubsystem>();

    TArray<AMythicPlayerController *> Recipients;
    APawn *AnchorPawn = nullptr;
    for (const auto& Viewer : FMythicMassViewers::Read(*World).All()) {
        auto* PC = Cast<AMythicPlayerController>(Viewer.Controller.Get());
        if (!PC || !PC->HasAuthority()) {
            continue;
        }
        APawn *Pawn = PC->GetPawn();
        const AMythicPlayerState *PS = PC->GetPlayerState<AMythicPlayerState>();
        const UMythicCodexComponent *Codex = PS ? PS->GetCodexComponent() : nullptr;
        if (!Pawn || !Codex) {
            continue;
        }
        const bool bKnowledgeFull = Config.KillThresholdFullOverride > 0
            ? Codex->HasFullBestiaryTier(Kind->Body.Bestiary, Config.KillThresholdFullOverride)
            : Codex->HasFullBestiaryTier(Kind->Body.Bestiary);
        const float HuntPressure = Pressure ? Pressure->QueryPressure(Pawn->GetActorLocation(), PressureChannel) : 0.0f;
        const bool bOffer = FMythicApexHuntRules::ShouldOfferApexHunt(bEnabled, bKnowledgeFull, HuntPressure,
                                                                      Config.PopulationPressureThreshold,
 false,
                                                                      SecondsSinceLast, Config.OfferCooldownSeconds);
        if (bOffer) {
            Recipients.Add(PC);
            if (!AnchorPawn) {
                AnchorPawn = Pawn;
            }
        }
    }
    if (Recipients.Num() == 0 || !AnchorPawn) {
        return false;
    }

    auto* Director = World->GetSubsystem<UMythicEncounterDirector>();
    if (!Director) return false;
    const auto Hunt = Director->RequestEncounter({HuntTarget.Kind, AnchorPawn->GetActorLocation(), Config.SpawnMinDistance, Config.SpawnMaxDistance});
    if (!Hunt.Lead.IsSet()) return false;
    const auto& HuntSite = Hunt.Location;
    UObjectiveDefinition *Obj = BuildApexObjective(HuntTarget, *Kind, HuntSite);
    if (!Obj) {
        Director->ForceCompleteEncounter(Hunt.EncounterId);
        return false;
    }
    for (AMythicPlayerController *PC : Recipients) {
        if (UObjectiveTracker *Tracker = PC->GetObjectiveTracker()) {
            Tracker->ServerAddObjective(Obj);
        }
    }

    if (Config.TrailNodeCount > 0) {
        SpawnTrailStart(AnchorPawn->GetActorLocation(), HuntSite);
    }

    FMythicActiveApexOffer Offer;
    Offer.TargetIndex = TargetIndex;
    Offer.Objective = Obj;
    Offer.Apex = Hunt.Lead;
    Offer.EncounterId = Hunt.EncounterId;
    ActiveObjectiveRoots.Add(Obj);
    ActiveOffers.Add(MoveTemp(Offer));

    SubmitApexChronicle(HuntSite, false);
    UE_LOG(Myth, Log, TEXT("ApexHunt: offered '%s' to %d player(s), apex %s at %s"),
           *Obj->DisplayText.ToString(), Recipients.Num(), *HuntTarget.Kind.ToString(), *HuntSite.ToCompactString());
    return true;
}

UObjectiveDefinition *UMythicApexHuntSubsystem::BuildApexObjective(const FMythicApexHuntTarget &HuntTarget,
    const UMythicNpcKindDefinition &Kind, const FVector &HuntSite) {
    UObjectiveDefinition *Obj = NewObject<UObjectiveDefinition>(this, NAME_None, RF_Transient);
    if (!Obj) {
        return nullptr;
    }
    Obj->TriggerEventTag = GAS_EVENT_KILL;
    Obj->RequiredCount = 1;
    Obj->RequiredPayloadTag = Kind.Body.Bestiary;

    const FText &KindName = Kind.Profile.DisplayName;
    Obj->DisplayText = FText::Format(NSLOCTEXT("Mythic", "ApexHuntHeadline", "Apex hunt: track and slay the great {0}"), KindName);
    Obj->CompletedText = FText::Format(NSLOCTEXT("Mythic", "ApexHuntDone", "The great {0} has fallen"), KindName);
    Obj->QuestName = NSLOCTEXT("Mythic", "ApexHuntGroup", "Apex Hunt");

    Obj->bShowOnMap = true;
    Obj->WorldMarkerLocation = HuntSite;

    Obj->Rewards.LootReward = NewObject<ULootReward>(Obj);
    if (!HuntTarget.TrophyItem.IsNull()) {
        if (UItemDefinition *TrophyDef = HuntTarget.TrophyItem.LoadSynchronous()) {
            UItemReward *Trophy = NewObject<UItemReward>(Obj);
            Trophy->Item = TrophyDef;
            Trophy->Quantity = 1;
            Trophy->bCelebrate = true;
            Obj->Rewards.ItemReward = Trophy;
        }
    }
    Obj->bRepeatable = false;
    return Obj;
}

void UMythicApexHuntSubsystem::SpawnTrailStart(const FVector &HunterLocation, const FVector &HuntSite) {
    const auto &Config = UMythicDirectorSettings::Get().ApexHunts;
    UWorld *World = GetWorld();
    if (!World) {
        return;
    }
    if (AMythicSpoorTrail::CountNodesNear(World, HunterLocation, SpoorConfig.RegionCheckRadiusCm) >= FMath::Max(1, SpoorConfig.MaxNodesPerRegion)) {
        return;
    }
    const FVector FirstLoc = FMythicSpoorRules::NextStepLocation(HunterLocation, HuntSite, FMath::Max(600.0f, SpoorConfig.StepDistanceCm * 0.5f),
                                                                 SpoorConfig.StepJitterDegrees, FMath::FRand());
    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    if (AMythicSpoorTrail *Node = World->SpawnActor<AMythicSpoorTrail>(AMythicSpoorTrail::StaticClass(), FTransform(FirstLoc), Params)) {
        Node->ServerInitTrailNode(HuntSite, FMath::Max(0, Config.TrailNodeCount - 1), SpoorConfig, IsRainingNow());
    }
}

void UMythicApexHuntSubsystem::HandleApexDeath(FName, TConstArrayView<FMassEntityHandle> Entities) {
    const auto* Mass = GetWorld()->GetSubsystem<UMassEntitySubsystem>();
    for (int32 i = ActiveOffers.Num() - 1; i >= 0; --i) {
        const auto& Offer = ActiveOffers[i];
        if (!Entities.Contains(Offer.Apex)) continue;
        const auto* Pose = Mass && Mass->GetEntityManager().IsEntityActive(Offer.Apex)
            ? Mass->GetEntityManager().GetFragmentDataPtr<FTransformFragment>(Offer.Apex) : nullptr;
        SubmitApexChronicle(Pose ? Pose->GetTransform().GetLocation() : Offer.Objective->WorldMarkerLocation, true);
        RetireOffer(i);
    }
}

void UMythicApexHuntSubsystem::RetireOffer(int32 OfferIndex) {
    if (!ActiveOffers.IsValidIndex(OfferIndex)) {
        return;
    }
    LastOfferEndTimeByTarget.Add(ActiveOffers[OfferIndex].TargetIndex, Now());
    ActiveObjectiveRoots.Remove(ActiveOffers[OfferIndex].Objective);
    ActiveOffers.RemoveAt(OfferIndex);
}

void UMythicApexHuntSubsystem::SubmitApexChronicle(const FVector &NearLocation, bool bCompleted) const {
    const UWorld *World = GetWorld();
    UMythicLivingWorldSubsystem *LWS = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World);
    if (!LWS || !LWS->IsSystemActive()) {
        return;
    }
    FMythicCellCoord Cell;
    if (UMythicTerritoryGrid *Grid = LWS->GetTerritoryGrid()) {
        Cell = Grid->WorldToCell(NearLocation);
    }
    FMythicWorldEvent Event;
    Event.EventTag = bCompleted ? TAG_LIVINGWORLD_EVENT_SCHEME_COMPLETED : TAG_LIVINGWORLD_EVENT_SCHEME_DISCOVERED;
    Event.Cell = Cell;
    Event.Significance = bCompleted ? 0.65f : 0.55f;
    Event.CategoryFlags = EMythicEventCategory::Scheme;
    LWS->SubmitWorldEvent(Event);
}
