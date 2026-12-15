#include "Mass/Processors/MythicHusbandryProcessor.h"

#include "Mass/Tags/MythicMassTags.h"
#include "MassCommonFragments.h"
#include "MassEntitySubsystem.h"
#include "MassExecutionContext.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicIdentitySettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Settings/MythicPopulationSettings.h"
#include "World/Farming/MythicApiaryRules.h"
#include "World/Farming/MythicHusbandryRules.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

UMythicHusbandryProcessor::UMythicHusbandryProcessor() {
    ProcessingPhase = EMassProcessingPhase::PrePhysics;
    ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Standalone);
    bRequiresGameThreadExecution = true;
    bAutoRegisterWithProcessingPhases = true;
    Animals.RegisterWithProcessor(*this);
}

void UMythicHusbandryProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& Manager) {
    Animals.AddTagRequirement<FMythicDeadTag>(EMassFragmentPresence::None);
    Animals.AddRequirement<FMythicDomesticFragment>(EMassFragmentAccess::ReadOnly);
    Animals.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    Animals.AddRequirement<FMythicHusbandryFragment>(EMassFragmentAccess::ReadWrite);
}

bool UMythicHusbandryProcessor::Accrue(FMythicHusbandryFragment& Feed, const FMythicHusbandryProfile& Kind, double Now, const FMythicBreedingParams& Breeding) {
    if (Now <= Feed.LastSampleTime || Feed.FedUntilTime <= Feed.LastSampleTime) return false;
    const float Window = FMythicHusbandryRules::FedWindowSeconds(Feed.LastSampleTime, Now, Feed.FedUntilTime);
    Feed.LastSampleTime = Now;
    const bool bExpired = Feed.FedUntilTime <= Now;
    const int32 Stored = static_cast<int32>(Feed.Total());
    if (Kind.ProduceIntervalSeconds <= 0.f || Stored >= Kind.MaxStoredUnitsPerAnimal) return bExpired;
    const float Interval = FMythicLivestockGenomeStatics::EffectiveProduceIntervalSeconds(
        Kind.ProduceIntervalSeconds, Feed.Genome, Breeding);
    const auto Accrual = FMythicApiaryRules::AccrueUnits(Feed.CarryoverSeconds, Window, 1.f, Interval,
        Stored, Kind.MaxStoredUnitsPerAnimal);
    Feed.CarryoverSeconds = Accrual.CarryoverSeconds;
    if (Accrual.StoredUnits == Stored) return bExpired;
    const auto Base = FMythicHusbandryRules::FeedToProduceTier(Feed.FeedTier);
    const int32 Bonus = FMythicLivestockGenomeStatics::ProduceTierBonusFromGenome(Feed.Genome, Breeding);
    const auto Tier = FMythicYieldQuality::TierFromIndex(FMythicYieldQuality::TierIndex(Base) + Bonus);
    Feed.Stored[FMythicYieldQuality::TierIndex(Tier) - 1] += Accrual.StoredUnits - Stored;
    return true;
}

void UMythicHusbandryProcessor::Execute(FMassEntityManager& Manager, FMassExecutionContext& Context) {
    UWorld* World = GetWorld();
    if (!World || !UMythicClockSubsystem::TryStepCadence(World, GetDefault<UMythicClockSettings>()->FarmingCadenceId, LastRunTime)) return;
    auto* Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    if (!Living || !Living->IsSystemActive()) return;
    auto* Domestic = Living->GetDomesticPopulation();
    if (!Domestic) return;
    const double Now = UMythicClockSubsystem::Now(*World);
    const auto& Breeding = GetDefault<UMythicWorldSimulationSettings>()->Breeding;
    Changed.Reset();
    Animals.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
        const auto Homes = Chunk.GetFragmentView<FMythicDomesticFragment>();
        const auto Ids = Chunk.GetFragmentView<FMythicIdentityFragment>();
        auto Feed = Chunk.GetMutableFragmentView<FMythicHusbandryFragment>();
        for (int32 i = 0; i < Chunk.GetNumEntities(); ++i) {
            if (Feed[i].FedUntilTime <= Feed[i].LastSampleTime) continue;
            const auto* Kind = Living->FindKind(Ids[i].GetKindTag());
            if (Kind && Accrue(Feed[i], Kind->Husbandry, Now, Breeding)) Changed.Add(Homes[i].Site);
        }
    });
    for (const auto& Site : Changed) Domestic->RefreshPen(Site);
}

FMassEntityHandle UMythicHusbandryProcessor::Admit(UMythicDomesticPopulation& Domestic, const FMythicPen& Pen,
    const UMythicNpcKindDefinition& Kind, const FMythicLivestockGenome& Genome) {
    auto* World = Domestic.GetWorld();
    auto* Living = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World);
    if (!Living || World->IsNetMode(NM_Client) || Kind.Profile.Habitat != EMythicCreatureHabitat::Domestic
        || Domestic.FindPen(Pen.Id) != &Pen || Living->FindKind(Kind.Profile.SpeciesTag) != &Kind) return {};
    const auto Site = Pen.Id;
    const auto& Policy = UMythicPopulationSettings::Get();
    auto* Mass = World->GetSubsystem<UMassEntitySubsystem>();
    if (!Mass || Mass->GetEntityManager().RequiresDeferredCommands()) return {};
    const auto& Manager = Mass->GetEntityManager();
    const auto Herd = Domestic.Members(Site);
    if (Herd.Num() >= Policy.PenCapacity) return {};

    const FVector Center = Pen.Center();
    FMythicPlacementParams Params;
    MythicPlacement::SetCapsuleDimensions(Living->FindCreatureEmbodimentClass(Kind.Profile.SpeciesId), Params);
    const float Room = Policy.PenRadius - Params.CapsuleRadius;
    if (!FMath::IsFinite(Room) || Room <= 0.f) return {};
    Params.IdentitySeed = HashCombineFast(GetTypeHash(Site), GetTypeHash(Herd.Num()));
    Params.bRequireConcealment = false;
    Params.bRequireReachability = true;
    Params.bRequireOutdoorSpace = false;
    Params.bAllowAlternateAnchor = false;
    Params.bRespectSpawnProtection = false;
    Params.CellCenterXY = Center;
    Params.ScatterRadius = Room;
    Params.ReachableGoal = Center;

    UMythicDomesticPopulation::FEntry Entry;
    Entry.Home.Owner = Pen.Owner;
    Entry.Home.Site = Site;
    Entry.Home.Center = Center;
    Entry.Production.Genome = Genome;
    Entry.Production.LastSampleTime = UMythicClockSubsystem::Now(*World);
    FMythicPedSpawnRequest Request;
    Request.Purpose = EMythicPedPurpose::Pen;
    Request.Species = Kind.Profile.SpeciesTag;
    Request.LivestockRadius = Policy.PenRadius;
    for (int32 Attempt = 0; Attempt < Params.RetryBudget; ++Attempt) {
        if (!Herd.IsEmpty()) {
            Params.CellCenterXY = Center + MythicPlacement::ScatterOffset(HashCombineFast(Params.IdentitySeed, Attempt), Room);
        }
        if (!MythicPlacement::FindValidSpawn(World, Params, Entry.Pose)) return {};
        Entry.Pose.AddToTranslation(-FVector::UpVector * (Params.CapsuleHalfHeight + UMythicIdentitySettings::Get().GroundClearance));
        Request.Location = Entry.Pose.GetLocation();
        if (FVector::DistSquaredXY(Request.Location, Center) > FMath::Square(Room)) continue;
        const bool bOverlap = Herd.ContainsByPredicate([&](FMassEntityHandle Other) {
            const auto* Pose = Manager.GetFragmentDataPtr<FTransformFragment>(Other);
            const auto& OtherId = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Other);
            const auto Location = Pose ? Pose->GetTransform().GetLocation() : OtherId.SpawnOverridePos;
            FMythicPlacementParams Size;
            const auto& NPC = Manager.GetFragmentDataChecked<FMythicCreatureFragment>(Other);
            MythicPlacement::SetCapsuleDimensions(Living->FindCreatureEmbodimentClass(NPC.SpeciesId), Size);
            return FVector::DistSquaredXY(Request.Location, Location) < FMath::Square(Params.CapsuleRadius + Size.CapsuleRadius);
        });
        if (bOverlap) continue;
        Request.Cell = Living->GetTerritoryGrid()->WorldToCell(Request.Location);
        return Domestic.Add(Request, Entry);
    }
    return {};
}

bool UMythicHusbandryProcessor::FindParents(const FMassEntityManager& Manager, TConstArrayView<FMassEntityHandle> Herd,
    double Now, FMassEntityHandle& First, FMassEntityHandle& Second) {
    const auto& Policy = UMythicPopulationSettings::Get();
    if (Herd.Num() < 2 || Herd.Num() >= Policy.PenCapacity || !GetDefault<UMythicWorldSimulationSettings>()->bLivestockBreedingEnabled) return false;
    TArray<TPair<FGameplayTag, FMassEntityHandle>, TInlineAllocator<4>> Fed;
    for (const auto Parent : Herd) {
        const auto& Feed = Manager.GetFragmentDataChecked<FMythicHusbandryFragment>(Parent);
        if (Feed.FedUntilTime <= Now) continue;
        const auto Key = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Parent).GetKindTag();
        for (const auto& Entry : Fed) {
            if (Key == Entry.Key) {
                First = Entry.Value;
                Second = Parent;
                return true;
            }
        }
        Fed.Emplace(Key, Parent);
    }
    return false;
}

bool UMythicHusbandryProcessor::Breed(UMythicDomesticPopulation& Domestic, const FMythicPen& Pen) {
    auto* World = Domestic.GetWorld();
    if (!World || Domestic.FindPen(Pen.Id) != &Pen) return false;
    auto& Manager = World->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
    const double Now = UMythicClockSubsystem::Now(*World);
    FMassEntityHandle A, B;
    if (!FindParents(Manager, Domestic.Members(Pen.Id), Now, A, B)) return false;
    const auto& Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(A);
    const auto& MateId = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(B);
    const auto* Kind = World->GetSubsystem<UMythicLivingWorldSubsystem>()->FindKind(Identity.GetKindTag());
    if (!Kind) return false;
    const auto& Feed = Manager.GetFragmentDataChecked<FMythicHusbandryFragment>(A);
    const auto& Mate = Manager.GetFragmentDataChecked<FMythicHusbandryFragment>(B);
    const uint32 Pair = GetTypeHash(Identity.GetEntityId()) ^ GetTypeHash(MateId.GetEntityId());
    FRandomStream Stream(HashCombineFast(Pair, GetTypeHash(Feed.FedUntilTime + Mate.FedUntilTime)));
    float Rolls[FMythicLivestockGenome::NumTraits];
    for (float& Roll : Rolls) Roll = Stream.FRand();
    const auto& Breeding = GetDefault<UMythicWorldSimulationSettings>()->Breeding;
    const auto Child = FMythicLivestockGenomeStatics::Breed(Feed.Genome, Mate.Genome, MakeArrayView(Rolls), Breeding);
    if (!Admit(Domestic, Pen, *Kind, Child).IsSet()) return false;
    // Adding a sibling can move both parents into another Mass chunk.
    for (const auto Entity : {A, B}) {
        auto& Current = Manager.GetFragmentDataChecked<FMythicHusbandryFragment>(Entity);
        Accrue(Current, Kind->Husbandry, Now, Breeding);
        Current.FedUntilTime = Now;
    }
    return true;
}
