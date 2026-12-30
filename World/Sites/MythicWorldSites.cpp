#include "World/Sites/MythicWorldSites.h"

#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "MassCommonFragments.h"
#include "MassEntitySubsystem.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicPopulationSettings.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/Sites/MythicSiteComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicWorldSites)

namespace {
FIntPoint Sector(const FVector& Position) {
    const double Width = UMythicPopulationSettings::Get().MaxDistance;
    return FIntPoint(FMath::FloorToInt(Position.X / Width), FMath::FloorToInt(Position.Y / Width));
}
}

void UMythicWorldSites::Start() {
    FWorldDelegates::LevelAddedToWorld.AddUObject(this, &ThisClass::AddLevel);
    FWorldDelegates::PreLevelRemovedFromWorld.AddUObject(this, &ThisClass::RemoveLevel);
    auto* World = GetWorld();
    for (auto* Level : World->GetLevels()) AddLevel(Level, World);
}

void UMythicWorldSites::Stop() {
    FWorldDelegates::LevelAddedToWorld.RemoveAll(this);
    FWorldDelegates::PreLevelRemovedFromWorld.RemoveAll(this);
    Sites.Reset();
    Sectors.Reset();
    VisibleSectors.Reset();
    GrownSectors.Reset();
}

void UMythicWorldSites::AddLevel(ULevel* Level, UWorld* World) {
    if (World != GetWorld() || !Level) return;
    UMythicSiteCell::VisitSpots<UMythicSiteComponent>(*Level, [this](const auto& Settings, const FMythicSiteSpot& Spot) { Add(Settings, Spot); });
}

void UMythicWorldSites::RemoveLevel(ULevel* Level, UWorld* World) {
    if (World != GetWorld() || !Level) return;
    UMythicSiteCell::VisitSpots<UMythicSiteComponent>(*Level, [this](const auto&, const FMythicSiteSpot& Spot) { Remove(MakeId(Spot.Id)); });
}

FMythicWorldSite FMythicWorldSite::MakeStone(UMythicEntityIdentityDefinition& Identity, const FVector& Place, UObject& Provider) {
    FMythicWorldSite Site;
    Site.Pose = FTransform(Place);
    Site.Identity = Identity.GetPrimaryAssetId();
    Site.Anchor = Place;
    if (const auto* Mesh = Identity.StationaryMesh.Get()) {
        // Aim at the face of the stone, keeping the prompt above it even on a tall mesh.
        const FBox Bounds = Mesh->GetBoundingBox();
        Site.Anchor.Z += Bounds.GetCenter().Z;
        Site.ContactHalfHeight = FMath::Clamp(FMath::RoundToInt(Bounds.GetExtent().Z), 0, int32(MAX_uint16));
    }
    Site.Provider = &Provider;
    return Site;
}

FMythicEntityId UMythicWorldSites::MakeId(const FGuid& Placement) {
    return FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::AuthoredWorld, Placement);
}

bool UMythicWorldSites::Add(const UMythicSiteComponent& Settings, const FMythicSiteSpot& Spot) {
    FMythicWorldSite Site;
    Site.Pose = Spot.Pose;
    Site.Identity = UMythicEntityIdentityDefinition::ResolvePrimaryAssetId(Settings.Identity);
    Site.Anchor = Spot.Anchor;
    Site.Provider = Settings.FindProvider(*GetTypedOuter<UMythicLivingWorldSubsystem>());
    Site.Settings = &Settings;
    return Add(MakeId(Spot.Id), MoveTemp(Site));
}

bool UMythicWorldSites::Add(const FMythicEntityId& Id, FMythicWorldSite Site) {
    if (!Id.IsValid() || !(Site.Body || Site.Identity.IsValid()) || !Site.Provider.IsValid() || Sites.Contains(Id)) return false;
    const auto Cell = Sector(Site.Pose.GetLocation());
    Sites.Add(Id, MoveTemp(Site));
    Sectors.Add(Cell, Id);
    GrownSectors.Add(Cell);
    OnArrived.Broadcast(Id);
    return true;
}

void UMythicWorldSites::Remove(const FMythicEntityId& Id) {
    if (!Sites.Contains(Id)) return;
    OnLeaving.Broadcast(Id);
    const auto Site = Sites.FindAndRemoveChecked(Id);
    Sectors.RemoveSingle(Sector(Site.Pose.GetLocation()), Id);
    if (Site.View.IsSet()) {
        Hide(GetWorld()->GetSubsystemChecked<UMassEntitySubsystem>()->GetMutableEntityManager(), {Site.View});
    }
}

void UMythicWorldSites::Reveal(const FMythicEntityId& Id) {
    auto* Site = Sites.Find(Id);
    if (!Site) return;
    if (Site->View.IsSet()) GetWorld()->GetSubsystemChecked<UMythicNpcReplicationSubsystem>()->Reveal(Site->View);
    Site->OnlyFor.Reset();
}

void UMythicWorldSites::MarkEmpty(const FMythicEntityId& Id) {
    auto* Site = Sites.Find(Id);
    if (!Site) return;
    Site->bEmpty = true;
    if (Site->View.IsSet()) GetWorld()->GetSubsystemChecked<UMythicNpcReplicationSubsystem>()->MarkEmpty(Site->View);
}

void UMythicWorldSites::ShowCrop(const FMythicEntityId& Id, const TOptional<FMythicCropLook>& Crop) {
    auto* Site = Sites.Find(Id);
    if (!Site) return;
    Site->Crop = Crop;
    if (Site->View.IsSet()) GetWorld()->GetSubsystemChecked<UMythicNpcReplicationSubsystem>()->ShowCrop(Site->View, Crop);
}

FMassEntityHandle UMythicWorldSites::FindView(const FMythicEntityId& Id) const {
    const auto* Site = Sites.Find(Id);
    return Site ? Site->View : FMassEntityHandle();
}

const FMythicWorldSite* UMythicWorldSites::Resolve(FMythicEntityPresentationInstance Subject, FMythicEntityId& Id) const {
    const auto* World = GetWorld();
    const auto* Registry = World ? World->GetSubsystem<UMythicEntityPresentationRegistry>() : nullptr;
    const auto* Views = World ? World->GetSubsystem<UMythicNpcReplicationSubsystem>() : nullptr;
    if (!Registry || !Views || !Registry->ResolveAuthorityEntity(Subject, Id)) return nullptr;
    const auto* Site = Sites.Find(Id);
    return Site && Site->View.IsSet() && Site->View == Views->Resolve(Subject) ? Site : nullptr;
}

bool UMythicWorldSites::IsFor(FMythicEntityPresentationInstance Subject, const AController* Viewer) const {
    FMythicEntityId Id;
    const auto* Site = Resolve(Subject, Id);
    return Site && (!Site->OnlyFor.IsValid() || Site->OnlyFor == MythicCurrency::ResolveEntityId(Viewer));
}

void UMythicWorldSites::VisitNear(const FVector& Location, double Reach,
    TFunctionRef<bool(const FMythicEntityId&, const FMythicWorldSite&)> Visit) const {
    const auto Min = Sector(Location - FVector(Reach));
    const auto Max = Sector(Location + FVector(Reach));
    for (int32 X = Min.X; X <= Max.X; ++X) {
        for (int32 Y = Min.Y; Y <= Max.Y; ++Y) {
            for (auto It = Sectors.CreateConstKeyIterator({X, Y}); It; ++It) {
                const auto& Site = Sites.FindChecked(It.Value());
                if (FVector::DistSquaredXY(Site.Pose.GetLocation(), Location) <= FMath::Square(Reach) && !Visit(It.Value(), Site)) return;
            }
        }
    }
}

bool UMythicWorldSites::Show(FMassEntityManager& Manager, const FMythicEntityId& Id) {
    const auto* Site = Sites.Find(Id);
    if (!Site) return false;
    // An update retires only what stands in a visible sector.
    VisibleSectors.Add(Sector(Site->Pose.GetLocation()));
    if (!Site->View.IsSet()) Show(Manager, MakeConstArrayView(&Id, 1));
    return Site->View.IsSet();
}

void UMythicWorldSites::Show(FMassEntityManager& Manager, TConstArrayView<FMythicEntityId> Arrivals) {
    if (Arrivals.IsEmpty()) return;
    auto* Views = GetWorld()->GetSubsystem<UMythicNpcReplicationSubsystem>();
    auto* Registry = GetWorld()->GetSubsystem<UMythicEntityPresentationRegistry>();
    if (!Views || !Registry) return;
    TArray<FMassEntityHandle> Failed;
    MythicNpcSpawner::CreateEntities(Manager, EMythicNpcTemplate::Site, Arrivals.Num(), [&](TConstArrayView<FMassEntityHandle> Batch) {
        for (int32 Index = 0; Index < Batch.Num(); ++Index) {
            const auto& Id = Arrivals[Index];
            auto& Site = Sites.FindChecked(Id);
            Site.View = Batch[Index];
            Manager.GetFragmentDataChecked<FTransformFragment>(Site.View).GetMutableTransform() = Site.Pose;
            FMythicEntityPresentationInstance Instance;
            // A body keeps the instance of the NPC that viewers saw die.
            if (!Registry->FindAuthorityInstance(Id, Instance)) Instance = Registry->AllocateAuthorityInstance(Id);
            if (!Views->PublishSite(Site.View, Instance, Site)) {
                Registry->ReleaseAuthorityInstance(Instance);
                Failed.Add(Site.View);
                Site.View = {};
            }
        }
    });
    if (!Failed.IsEmpty()) Manager.BatchDestroyEntities(Failed);
}

void UMythicWorldSites::Hide(FMassEntityManager& Manager, TConstArrayView<FMassEntityHandle> Retiring) {
    if (Retiring.IsEmpty()) return;
    if (auto* Views = GetWorld()->GetSubsystem<UMythicNpcReplicationSubsystem>()) Views->Forget(Retiring);
    Manager.BatchDestroyEntities(Retiring);
}

void UMythicWorldSites::Update(FMassEntityManager& Manager, TConstArrayView<FVector> Eyes) {
    // Only sector crossings create or retire rows. The send step picks from them for each connection.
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
            auto& Handle = Sites.FindChecked(It.Value()).View;
            if (Handle.IsSet()) Retiring.Add(Handle);
            Handle = {};
        }
    }
    Hide(Manager, Retiring);
    TArray<FMythicEntityId> Arrivals;
    for (const auto Key : Next) {
        if (VisibleSectors.Contains(Key) && !GrownSectors.Contains(Key)) continue;
        for (auto It = Sectors.CreateConstKeyIterator(Key); It; ++It) {
            if (!Sites.FindChecked(It.Value()).View.IsSet()) Arrivals.Add(It.Value());
        }
    }
    GrownSectors.Reset();
    Show(Manager, Arrivals);
    Swap(VisibleSectors, Next);
}
