#include "World/LivingWorld/Spawn/MythicDomesticPopulation.h"

#include "AI/Mounts/MythicRiddenPawn.h"
#include "Mass/MythicMassSignals.h"
#include "MassCommonFragments.h"
#include "MassEntitySubsystem.h"
#include "MassSignalSubsystem.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicPopulationSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

namespace {
FIntPoint Sector(const FVector& Position) {
    const double Width = UMythicPopulationSettings::Get().MaxDistance;
    return FIntPoint(FMath::FloorToInt(Position.X / Width), FMath::FloorToInt(Position.Y / Width));
}

bool ValidPen(const FMythicPen& Pen, const UMythicTerritoryGrid& Grid) {
    return Pen.Owner.GetDomain() == EMythicEntityDomain::PlayerCharacter
        && Pen.Id.GetDomain() == EMythicEntityDomain::Runtime && Pen.Gate.IsValid()
        && Pen.Gate.GetScale3D().Equals(FVector::OneVector)
        && Pen.Gate.GetRotation().GetUpVector().Equals(FVector::UpVector)
        && Grid.IsValidCoord(Grid.WorldToCell(Pen.Center()));
}

bool ValidHome(const FMythicDomesticFragment& Home) {
    return Home.Owner.GetDomain() == EMythicEntityDomain::PlayerCharacter
        && Home.Site.GetDomain() == EMythicEntityDomain::Runtime
        && !Home.Center.ContainsNaN();
}

bool CanKeepMount(const FMythicEntityId& Keeper) {
    return Keeper.GetDomain() == EMythicEntityDomain::PlayerCharacter || Keeper.GetDomain() == EMythicEntityDomain::LivingWorld;
}

bool ValidProduction(const FMythicHusbandryFragment& Feed, const FMythicHusbandryProfile& Profile, double Now) {
    const auto& Breeding = GetDefault<UMythicWorldSimulationSettings>()->Breeding;
    return FMath::IsFinite(Feed.FedUntilTime) && Feed.FedUntilTime >= 0.
        && Feed.FedUntilTime - Now <= Profile.MaxFeedBankSeconds
        && Feed.LastSampleTime >= 0. && Feed.LastSampleTime <= Now
        && Feed.Stored[0] >= 0 && Feed.Stored[1] >= 0 && Feed.Stored[2] >= 0
        && Feed.Total() <= Profile.MaxStoredUnitsPerAnimal
        && Feed.CarryoverSeconds >= 0.f && Feed.CarryoverSeconds <= Profile.ProduceIntervalSeconds
        && Feed.FeedTier <= EMythicYieldQuality::Pristine
        && FMath::IsWithinInclusive(Feed.Genome.Yield, Breeding.TraitMin, Breeding.TraitMax)
        && FMath::IsWithinInclusive(Feed.Genome.Quality, Breeding.TraitMin, Breeding.TraitMax);
}
}

void UMythicDomesticPopulation::Initialize(UMythicLivingWorldSubsystem& Living) {
    WorldOwner = &Living;
    auto* Signals = Living.GetWorld()->GetSubsystem<UMassSignalSubsystem>();
    Signals->GetSignalDelegateByName(MythicMass::Died()).AddUObject(this, &ThisClass::OnDeath);
}

UWorld* UMythicDomesticPopulation::GetWorld() const {
    return WorldOwner ? WorldOwner->GetWorld() : nullptr;
}

FVector FMythicPen::Center() const {
    return Gate.GetLocation() + Gate.GetRotation().GetForwardVector() * UMythicPopulationSettings::Get().PenRadius;
}

void UMythicDomesticPopulation::IndexSite(const FMythicPen& Pen) {
    Pens.Add(Pen.Id).Pen = Pen;
    ++OwnerCounts.FindOrAdd(Pen.Owner);
    Sectors.Add(Sector(Pen.Gate.GetLocation()), Pen.Id);
}

FMythicEntityId UMythicDomesticPopulation::Deploy(const FMythicEntityId& Keeper, const FTransform& Gate) {
    auto* World = GetWorld();
    if (!World || World->IsNetMode(NM_Client) || !WorldOwner->GetTerritoryGrid() || bTending) return {};
    const auto& Policy = UMythicPopulationSettings::Get();
    if (Policy.PenCapacity <= 0 || !(Policy.PenRadius > 0.f && Policy.PenRadius < Policy.MaxDistance)) return {};
    const FMythicPen Pen{FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::Runtime, FGuid::NewGuid()), Keeper, Gate};
    if (!ValidPen(Pen, *WorldOwner->GetTerritoryGrid()) || Overlaps(Pen.Center(), Policy.PenRadius)) return {};
    auto& Manager = World->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
    if (Manager.RequiresDeferredCommands() || !UMythicEntityIdentityDefinition::ResolvePrimaryAssetId(Policy.PenIdentity).IsValid()) return {};
    IndexSite(Pen);
    const auto Cell = Sector(Gate.GetLocation());
    TArray<FMythicEntityId> Arrivals;
    if (VisibleSectors.Contains(Cell)) Arrivals.Add(Pen.Id);
    else Sectors.MultiFind(Cell, Arrivals);
    ShowSites(Manager, Arrivals);
    if (!Presentation(Pen.Id).IsSet()) {
        Sectors.RemoveSingle(Cell, Pen.Id);
        Pens.Remove(Pen.Id);
        if (--OwnerCounts.FindChecked(Keeper) == 0) OwnerCounts.Remove(Keeper);
        return {};
    }
    VisibleSectors.Add(Cell);
    return Pen.Id;
}

bool UMythicDomesticPopulation::Overlaps(const FVector& Location, float Radius) const {
    if (Pens.IsEmpty()) return false;
    const double Padding = UMythicPopulationSettings::Get().PenRadius;
    const double Reach = Radius + Padding;
    const auto Min = Sector(Location - FVector(Reach + Padding));
    const auto Max = Sector(Location + FVector(Reach + Padding));
    for (int32 X = Min.X; X <= Max.X; ++X) {
        for (int32 Y = Min.Y; Y <= Max.Y; ++Y) {
            for (auto It = Sectors.CreateConstKeyIterator({X, Y}); It; ++It) {
                if (FVector::DistSquaredXY(Pens.FindChecked(It.Value()).Pen.Center(), Location) < FMath::Square(Reach)) return true;
            }
        }
    }
    return false;
}

const FMythicPen* UMythicDomesticPopulation::FindPen(const FMythicEntityId& Site) const {
    const auto* Record = Pens.Find(Site);
    return Record ? &Record->Pen : nullptr;
}

FMassEntityHandle UMythicDomesticPopulation::Presentation(const FMythicEntityId& Site) const {
    const auto* Record = Pens.Find(Site);
    return Record ? Record->View : FMassEntityHandle{};
}

TConstArrayView<FMassEntityHandle> UMythicDomesticPopulation::Members(const FMythicEntityId& Site) const {
    const auto* Record = Pens.Find(Site);
    return Record ? MakeConstArrayView(Record->Herd) : TConstArrayView<FMassEntityHandle>{};
}

void UMythicDomesticPopulation::RefreshPen(const FMythicEntityId& Site) {
    if (auto* Record = Pens.Find(Site)) ++Record->Revision;
}

void UMythicDomesticPopulation::ShowSites(FMassEntityManager& Manager, TConstArrayView<FMythicEntityId> NewSites) {
    if (NewSites.IsEmpty()) return;
    auto* Views = GetWorld()->GetSubsystem<UMythicNpcReplicationSubsystem>();
    const auto& Policy = UMythicPopulationSettings::Get();
    const auto Cover = UMythicEntityIdentityDefinition::ResolvePrimaryAssetId(Policy.PenIdentity);
    auto* Registry = GetWorld()->GetSubsystem<UMythicEntityPresentationRegistry>();
    if (!Views || !Registry || !Cover.IsValid()) return;
    TArray<FMassEntityHandle> Failed;
    MythicPedFactory::CreateEntities(Manager, EMythicNpcTemplate::Site, NewSites.Num(), [&](TConstArrayView<FMassEntityHandle> Batch) {
        for (int32 i = 0; i < Batch.Num(); ++i) {
            auto& Record = Pens.FindChecked(NewSites[i]);
            Record.View = Batch[i];
            Manager.GetFragmentDataChecked<FTransformFragment>(Record.View).GetMutableTransform() = Record.Pen.Gate;
            const auto Instance = Registry->AllocateAuthorityInstance(Record.Pen.Id);
            if (!Views->PublishSite(Record.View, Instance, Record.Pen.Gate, Cover, Policy.GateHeight)) {
                Registry->ReleaseAuthorityInstance(Instance);
                Failed.Add(Record.View);
                Record.View = {};
            }
        }
    });
    if (!Failed.IsEmpty()) Manager.BatchDestroyEntities(Failed);
}

void UMythicDomesticPopulation::HideSites(FMassEntityManager& Manager, TConstArrayView<FMassEntityHandle> Retiring) {
    if (Retiring.IsEmpty()) return;
    if (auto* Views = GetWorld()->GetSubsystem<UMythicNpcReplicationSubsystem>()) Views->Forget(Retiring);
    Manager.BatchDestroyEntities(Retiring);
}

void UMythicDomesticPopulation::ReleaseSites(FMassEntityManager& Manager) {
    TArray<FMassEntityHandle> Retiring;
    for (auto& Pair : Pens) {
        if (Pair.Value.View.IsSet()) Retiring.Add(Pair.Value.View);
    }
    HideSites(Manager, Retiring);
    VisibleSectors.Reset();
    Sectors.Reset();
    OwnerCounts.Reset();
    Pens.Reset();
}

void UMythicDomesticPopulation::UpdateSites(FMassEntityManager& Manager, TConstArrayView<FVector> Eyes) {
    // Only sector crossings create or retire rows. The stock replication grid handles per-connection relevance.
    auto& Next = NextSectors;
    Next.Reset();
    for (const FVector& Eye : Eyes) {
        const auto Home = Sector(Eye);
        for (int32 X = -1; X <= 1; ++X) {
            for (int32 Y = -1; Y <= 1; ++Y) {
                const auto Key = Home + FIntPoint(X, Y);
                if (Sectors.Contains(Key)) Next.Add(Key);
            }
        }
    }
    TArray<FMassEntityHandle> Retiring;
    for (const auto Key : VisibleSectors) {
        if (Next.Contains(Key)) continue;
        for (auto It = Sectors.CreateConstKeyIterator(Key); It; ++It) {
            auto& Handle = Pens.FindChecked(It.Value()).View;
            if (Handle.IsSet()) Retiring.Add(Handle);
            Handle = {};
        }
    }
    HideSites(Manager, Retiring);
    TArray<FMythicEntityId> Arrivals;
    for (const auto Key : Next) {
        if (!VisibleSectors.Contains(Key)) Sectors.MultiFind(Key, Arrivals);
    }
    ShowSites(Manager, Arrivals);
    Swap(VisibleSectors, Next);
}

void UMythicDomesticPopulation::Bind(FMassEntityManager& Manager, FMassEntityHandle Entity, const FEntry& Entry) {
    const UScriptStruct* Fragments[] = {FMythicPlacementFragment::StaticStruct(), FMythicDomesticFragment::StaticStruct(),
        Entry.Saddle ? FMythicSaddleFragment::StaticStruct() : FMythicHusbandryFragment::StaticStruct()};
    Manager.AddFragmentListToEntity(Entity, MakeArrayView(Fragments));
    Manager.GetFragmentDataChecked<FMythicPlacementFragment>(Entity).Facing = Entry.Pose.Rotator().Yaw;
    Manager.GetFragmentDataChecked<FMythicDomesticFragment>(Entity) = Entry.Home;
    Entities.Add(Entry.Id, Entity);
    if (Entry.Saddle) {
        Manager.GetFragmentDataChecked<FMythicSaddleFragment>(Entity) = *Entry.Saddle;
        if (Entry.Home.Owner.IsValid()) Mounts.Add(Entry.Home.Owner, Entry.Id);
        return;
    }
    Manager.GetFragmentDataChecked<FMythicHusbandryFragment>(Entity) = Entry.Production;
    auto& Site = Pens.FindChecked(Entry.Home.Site);
    Site.Herd.Add(Entity);
    ++Site.Revision;
}

FMythicEntityId UMythicDomesticPopulation::PlaceMount(FGuid Placement, FGameplayTag Kind, const FTransform& Feet,
    const FMythicEntityId& Keeper) {
    if (!WorldOwner || !WorldOwner->IsSystemActive() || !Feet.IsValid() || !Feet.GetScale3D().Equals(FVector::OneVector)
        || GetWorld()->IsNetMode(NM_Client)
        || (!CanKeepMount(Keeper) && (Keeper.IsValid() || !Placement.IsValid()))) return {};
    const auto* Definition = WorldOwner->FindKind(Kind);
    if (!Definition || !Definition->Riding.IsRideable()) return {};
    if (Placement.IsValid()) {
        const auto Id = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, Placement);
        const auto* Record = WorldOwner->GetPersistentNPCRegistry()->FindIdentityRecord(Id);
        if (Record) return !Record->IsPermaDead() && Record->Origin.Kind == Kind && Owns(Id) ? Id : FMythicEntityId{};
    }

    FMythicPedSpawnRequest Request;
    Request.Purpose = EMythicPedPurpose::Mount;
    Request.AuthoredGuid = Placement;
    Request.Species = Kind;
    Request.Location = Feet.GetLocation();
    Request.Cell = WorldOwner->GetTerritoryGrid()->WorldToCell(Request.Location);
    Request.LivestockRadius = Definition->Riding.RoamRadius;
    FEntry Entry;
    Entry.Pose = Feet;
    Entry.Home.Center = Request.Location;
    Entry.Home.Owner = Keeper;
    Entry.Saddle.Emplace().bSelected = Keeper.IsValid() && !Mounts.Contains(Keeper);
    const auto Entity = Add(Request, Entry);
    if (!Entity.IsSet()) return {};
    const auto& Manager = GetWorld()->GetSubsystem<UMassEntitySubsystem>()->GetEntityManager();
    return Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId();
}

FMythicEntityId UMythicDomesticPopulation::SelectedMount(const FMythicEntityId& Keeper) const {
    const auto& Manager = GetWorld()->GetSubsystem<UMassEntitySubsystem>()->GetEntityManager();
    for (auto It = Mounts.CreateConstKeyIterator(Keeper); It; ++It) {
        const auto Entity = Find(It.Value());
        if (Manager.IsEntityActive(Entity) && Manager.GetFragmentDataChecked<FMythicSaddleFragment>(Entity).bSelected) return It.Value();
    }
    return {};
}

bool UMythicDomesticPopulation::SelectMount(const FMythicEntityId& Keeper, const FMythicEntityId& Id) {
    if (!Mounts.Contains(Keeper)) return false;
    auto& Manager = GetWorld()->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
    const auto Entity = Find(Id);
    if (!Manager.IsEntityActive(Entity) || !Manager.DoesEntityHaveElement<FMythicSaddleFragment>(Entity)
        || Manager.GetFragmentDataChecked<FMythicDomesticFragment>(Entity).Owner != Keeper) return false;
    for (auto It = Mounts.CreateConstKeyIterator(Keeper); It; ++It) {
        Manager.GetFragmentDataChecked<FMythicSaddleFragment>(Find(It.Value())).bSelected = It.Value() == Id;
    }
    return true;
}

FMassEntityHandle UMythicDomesticPopulation::Add(const FMythicPedSpawnRequest& Request, FEntry Entry) {
    if (!WorldOwner || !Entry.Pose.IsValid() || !Entry.Pose.GetLocation().Equals(Request.Location)) return {};
    auto* Mass = WorldOwner->GetWorld()->GetSubsystem<UMassEntitySubsystem>();
    if (!Mass || Mass->GetEntityManager().RequiresDeferredCommands()) return {};
    auto& Manager = Mass->GetMutableEntityManager();
    if (Entry.Saddle) {
        if (Request.Purpose != EMythicPedPurpose::Mount || Entry.Home.Site.IsValid() || !Entry.Home.Center.Equals(Request.Location)
            || (!CanKeepMount(Entry.Home.Owner) && !Request.AuthoredGuid.IsValid())) return {};
    } else {
        const auto* Pen = FindPen(Entry.Home.Site);
        const auto& Policy = UMythicPopulationSettings::Get();
        if (Request.Purpose != EMythicPedPurpose::Pen || !ValidHome(Entry.Home) || !Pen
            || Pen->Owner != Entry.Home.Owner || !Pen->Center().Equals(Entry.Home.Center)
            || Members(Pen->Id).Num() >= Policy.PenCapacity || Request.LivestockRadius != Policy.PenRadius
            || FVector::DistSquaredXY(Request.Location, Entry.Home.Center) > FMath::Square(Policy.PenRadius)) return {};
    }

    FMythicCreaturePedData Ped;
    if (!MythicPedFactory::PrepareSpawn(*WorldOwner, Request, Ped)) return {};
    const auto Batch = MythicPedFactory::CreateCreatureEntities(Manager, MakeArrayView(&Ped, 1));
    if (Batch.IsEmpty()) {
        WorldOwner->TryRetireEntityIdentity(Ped.Identity.GetEntityId());
        return {};
    }
    Entry.Id = Ped.Identity.GetEntityId();
    Bind(Manager, Batch[0], Entry);
    return Batch[0];
}

void UMythicDomesticPopulation::OnDeath(FName, TConstArrayView<FMassEntityHandle> Dead) {
    if (Entities.IsEmpty()) return;
    const auto& Manager = WorldOwner->GetWorld()->GetSubsystem<UMassEntitySubsystem>()->GetEntityManager();
    for (const auto Entity : Dead) {
        if (!Manager.IsEntityActive(Entity)) continue;
        const auto* Home = Manager.GetFragmentDataPtr<FMythicDomesticFragment>(Entity);
        if (!Home) continue;
        const auto Site = Home->Site;
        const auto Id = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId();
        if (!Entities.Remove(Id)) continue;
        if (const auto* Saddle = Manager.GetFragmentDataPtr<FMythicSaddleFragment>(Entity)) {
            const auto Keeper = Home->Owner;
            Mounts.RemoveSingle(Keeper, Id);
            if (Saddle->bSelected) {
                if (const auto* Next = Mounts.Find(Keeper)) SelectMount(Keeper, *Next);
            }
            if (auto* Seat = Saddle->Seat.Get()) Seat->ReleaseRider();
            continue;
        }
        Pens.FindChecked(Site).Herd.RemoveSingleSwap(Entity, EAllowShrinking::No);
        RefreshPen(Site);
    }
}

bool UMythicDomesticPopulation::CaptureCheckpoint(FCheckpoint& Pending) const {
    if (bTending) return false;
    Pending.Sites.Reserve(Pens.Num());
    for (const auto& Pair : Pens) Pending.Sites.Add(Pair.Value.Pen);
    if (Entities.IsEmpty()) return true;
    const auto& Manager = WorldOwner->GetWorld()->GetSubsystem<UMassEntitySubsystem>()->GetEntityManager();
    Pending.Rows.Reserve(Entities.Num());
    for (const auto& [Id, Entity] : Entities) {
        if (!Manager.IsEntityActive(Entity)) return false;
        const auto& Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
        if (Identity.GetEntityId() != Id || !Identity.bHasSpawnOverride) return false;
        auto& Row = Pending.Rows.AddDefaulted_GetRef();
        Row.Id = Id;
        Row.Home = Manager.GetFragmentDataChecked<FMythicDomesticFragment>(Entity);
        if (const auto* Pose = Manager.GetFragmentDataPtr<FTransformFragment>(Entity)) {
            Row.Pose = Pose->GetTransform();
        } else {
            const auto& Post = Manager.GetFragmentDataChecked<FMythicPlacementFragment>(Entity);
            Row.Pose = FTransform(FRotator(0., Post.Facing, 0.), Identity.SpawnOverridePos);
        }
        if (const auto* Saddle = Manager.GetFragmentDataPtr<FMythicSaddleFragment>(Entity)) {
            auto& Saved = Row.Saddle.Emplace();
            Saved.CustomName = Saddle->CustomName;
            Saved.BondXP = Saddle->BondXP;
            Saved.bSelected = Saddle->bSelected;
        } else {
            Row.Production = Manager.GetFragmentDataChecked<FMythicHusbandryFragment>(Entity);
        }
    }
    return true;
}

void UMythicDomesticPopulation::SerializeCheckpoint(FArchive& Ar, FCheckpoint& Pending) {
    int32 Version = SaveVersion;
    Ar << Version;
    if (Version != SaveVersion) {
        Ar.SetError();
        return;
    }
    auto ReadCount = [&Ar](auto& Array, int64 MinimumBytes) {
        int32 Count = Array.Num();
        Ar << Count;
        if (Ar.IsError() || Count < 0 || (Ar.IsLoading() && Count > (Ar.TotalSize() - Ar.Tell()) / MinimumBytes)) {
            Ar.SetError();
            return false;
        }
        if (Ar.IsLoading()) Array.SetNum(Count);
        return true;
    };
    if (!ReadCount(Pending.Sites, sizeof(FGuid) * 2 + sizeof(FVector))) return;
    for (auto& Pen : Pending.Sites) {
        Pen.Id.SerializeAuthority(Ar);
        Pen.Owner.SerializeAuthority(Ar);
        Ar << Pen.Gate;
        if (Ar.IsError()) return;
    }
    if (!ReadCount(Pending.Rows, sizeof(FGuid) * 2 + sizeof(FVector))) return;
    for (auto& Row : Pending.Rows) {
        Row.Id.SerializeAuthority(Ar);
        Ar << Row.Pose;
        uint8 Riding = Row.Saddle.IsSet();
        Ar << Riding;
        if (Riding > 1) {
            Ar.SetError();
            return;
        }
        if (Riding) {
            if (Ar.IsLoading()) Row.Saddle.Emplace();
            Row.Home.Owner.SerializeAuthority(Ar);
            FString Name = Row.Saddle->CustomName.ToString();
            Ar << Name << Row.Saddle->BondXP << Row.Saddle->bSelected;
            if (Name.Len() >= NAME_SIZE) Ar.SetError();
            if (Ar.IsLoading() && !Ar.IsError()) Row.Saddle->CustomName = FName(*Name);
            if (Ar.IsError()) return;
            continue;
        }
        Row.Home.Site.SerializeAuthority(Ar);
        auto& Feed = Row.Production;
        Ar << Feed.LastSampleTime << Feed.FedUntilTime << Feed.FeedTier << Feed.CarryoverSeconds;
        for (int32& Stored : Feed.Stored) Ar << Stored;
        Ar << Feed.Genome.Yield << Feed.Genome.Quality;
        if (Ar.IsError()) return;
    }
}

bool UMythicDomesticPopulation::Prepare(FCheckpoint& Pending, const UMythicPersistentNPCRegistry& Identity, double WorldTime) const {
    if (Pending.Rows.IsEmpty() && Pending.Sites.IsEmpty()) return true;
    const auto* Grid = WorldOwner->GetTerritoryGrid();
    if (!Grid) return false;
    const auto& Policy = UMythicPopulationSettings::Get();
    if (!(Policy.PenRadius > 0.f && Policy.PenRadius < Policy.MaxDistance) || Policy.PenCapacity <= 0
        || !UMythicEntityIdentityDefinition::ResolvePrimaryAssetId(Policy.PenIdentity).IsValid()) return false;
    TMap<FMythicEntityId, const FMythicPen*> Sites;
    TMap<FMythicEntityId, int32> Counts;
    for (const auto& Site : Pending.Sites) {
        if (!ValidPen(Site, *Grid) || Sites.Contains(Site.Id)) return false;
        Sites.Add(Site.Id, &Site);
    }
    TSet<FMythicEntityId> Selected;
    Pending.Peds.Reserve(Pending.Rows.Num());
    for (auto& Row : Pending.Rows) {
        const auto* Record = Identity.FindIdentityRecord(Row.Id);
        if (!Record || Record->IsPermaDead() || !Record->Origin.IsSet() || Pending.Subjects.Contains(Row.Id)
            || !Row.Pose.IsValid() || !Row.Pose.GetScale3D().Equals(FVector::OneVector)) return false;
        const auto* Kind = WorldOwner->FindKind(Record->Origin.Kind);
        if (!Kind) return false;
        FMythicPedSpawnRequest Request;
        Request.Species = Record->Origin.Kind;
        Request.Location = Row.Pose.GetLocation();
        Request.Cell = Grid->WorldToCell(Request.Location);
        const bool bDomestic = Record->Provenance == EMythicEntityIdentityProvenance::Domestic;
        if (Row.Saddle) {
            if ((!bDomestic && Record->Provenance != EMythicEntityIdentityProvenance::AuthoredNPC)
                || (!CanKeepMount(Row.Home.Owner) && (bDomestic || Row.Home.Owner.IsValid() || Row.Saddle->bSelected))
                || Row.Home.Owner == Row.Id || Row.Saddle->BondXP < 0) return false;
            if (Row.Saddle->bSelected) {
                if (Selected.Contains(Row.Home.Owner)) return false;
                Selected.Add(Row.Home.Owner);
            }
            Row.Home.Center = Request.Location;
            Request.Purpose = EMythicPedPurpose::Mount;
            Request.LivestockRadius = Kind->Riding.RoamRadius;
        } else {
            const auto* Site = Sites.FindRef(Row.Home.Site);
            if (!bDomestic || !Site || ++Counts.FindOrAdd(Site->Id) > Policy.PenCapacity
                || !ValidProduction(Row.Production, Kind->Husbandry, WorldTime)) return false;
            Row.Home.Owner = Site->Owner;
            Row.Home.Center = Site->Center();
            Request.Purpose = EMythicPedPurpose::Pen;
            Request.LivestockRadius = Policy.PenRadius;
        }
        auto& Ped = Pending.Peds.AddDefaulted_GetRef();
        if (!MythicPedFactory::Resolve(*WorldOwner, Request, Ped)) return false;
        Ped.Identity = MythicPedFactory::ProjectNpc(*Record, Request.Cell, Request.Species, {}, {});
        Ped.Identity.bHasSpawnOverride = true;
        Ped.Identity.SpawnOverridePos = Request.Location;
        Ped.Creature.DenCell = Grid->WorldToCell(Row.Home.Center);
        Pending.Subjects.Add(Row.Id);
    }
    return true;
}

void UMythicDomesticPopulation::InstallCheckpoint(FCheckpoint&& Pending) {
    Entities.Reset();
    Mounts.Reset();
    for (const auto& Site : Pending.Sites) IndexSite(Site);
    Restoring = MoveTemp(Pending);
}

bool UMythicDomesticPopulation::Restore() {
    if (!Restoring.Rows.IsEmpty()) {
        auto& Manager = WorldOwner->GetWorld()->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
        const auto Batch = MythicPedFactory::CreateCreatureEntities(Manager, Restoring.Peds);
        if (Batch.Num() != Restoring.Rows.Num()) return false;
        for (int32 i = 0; i < Batch.Num(); ++i) Bind(Manager, Batch[i], Restoring.Rows[i]);
    }
    Restoring = {};
    return true;
}
