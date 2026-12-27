#include "World/Props/MythicPlacedProps.h"

#include "Engine/World.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Interaction/WorldActions/MythicParticipant.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Storage/MythicWorldStorage.h"
#include "MassEntitySubsystem.h"
#include "Mythic.h"
#include "Settings/MythicPopulationSettings.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "World/Farming/MythicFarms.h"
#include "World/Influence/MythicInfluenceSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/Props/MythicPropLayout.h"
#include "World/Props/MythicPropSubsystem.h"
#include "World/Sites/MythicSiteComponent.h"
#include "World/Sites/MythicWorldSites.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicPlacedProps)

void UMythicPlacedProps::Initialize(UMythicLivingWorldSubsystem& InLiving) {
    Living = &InLiving;
}

UMythicPropSubsystem& UMythicPlacedProps::GetProps() const {
    return *GetWorld()->GetSubsystemChecked<UMythicPropSubsystem>();
}

FMythicEntityId UMythicPlacedProps::Place(const FMythicEntityId& Owner, UMythicItemInstance& Item, const FTransform& Pose) {
    auto& Manager = GetWorld()->GetSubsystemChecked<UMassEntitySubsystem>()->GetMutableEntityManager();
    FRecord Record{Owner, Pose, Item.GetItemDefinition()->GetPrimaryAssetId().PrimaryAssetName};
    if (!Owner.IsValid() || Manager.RequiresDeferredCommands() || !Record.Item.CapturePart(Item, 1)) return {};
    const auto Id = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::Runtime, FGuid::NewGuid());
    Records.Add(Id, MoveTemp(Record));
    if (AddSite(Id) && Living->GetSites()->Show(Manager, Id)) return Id;
    RemoveSite(Id);
    Records.Remove(Id);
    return {};
}

bool UMythicPlacedProps::AddSite(const FMythicEntityId& Id) {
    const auto& Record = Records.FindChecked(Id);
    const auto* Layout = GetProps().FindLayout(Record.Kind);
    if (!Layout || !Layout->Site) return false;
    FMythicWorldSite Site;
    Site.Pose = Record.Pose;
    Site.Identity = UMythicEntityIdentityDefinition::ResolvePrimaryAssetId(Layout->Site->Identity);
    Site.Anchor = Layout->Site->FindAnchor(Record.Pose, Layout->Body.TransformBy(Record.Pose));
    Site.Provider = this;
    Site.Settings = Layout->Site;
    Site.Item = Record.Kind;
    if (!Living->GetSites()->Add(Id, MoveTemp(Site))) return false;
    LongestReach = FMath::Max(LongestReach, Layout->Body.Min.GetAbs().ComponentMax(Layout->Body.Max.GetAbs()).Size2D());
    if (auto* World = UMythicInfluenceSubsystem::Find(GetWorld())) World->AddProp(*Layout, Record.Pose, Influences.Add(Id));
    return true;
}

void UMythicPlacedProps::RemoveSite(const FMythicEntityId& Id) {
    Living->GetSites()->Remove(Id);
    TArray<uint64> Areas;
    if (Influences.RemoveAndCopyValue(Id, Areas)) UMythicInfluenceSubsystem::Find(GetWorld())->Remove(Areas);
}

int32 UMythicPlacedProps::CountOwned(const FMythicEntityId& Owner) const {
    int32 Count = 0;
    for (const auto& [Id, Record] : Records) Count += Record.Owner == Owner;
    return Count;
}

bool UMythicPlacedProps::Covers(const FVector& Center, float Radius, float HalfHeight) const {
    if (Records.IsEmpty()) return false;
    bool bCovered = false;
    Living->GetSites()->VisitNear(Center, LongestReach + Radius, [&](const FMythicEntityId&, const FMythicWorldSite& Site) {
        if (Site.Item.IsNone() || Site.bLoose) return true;
        auto Body = GetProps().FindLayout(Site.Item)->Body;
        // The ground under a roof counts as well.
        Body.Min.Z = FMath::Min(Body.Min.Z, 0.);
        bCovered = Body.ExpandBy(FVector(Radius, Radius, HalfHeight)).IsInside(Site.Pose.InverseTransformPosition(Center));
        return !bCovered;
    });
    return bCovered;
}

bool UMythicPlacedProps::IsUnused(const FMythicEntityId& Id) const {
    return Living->GetStorage()->IsEmpty(Id) && !Living->GetFarms()->FindPlot(Id);
}

void UMythicPlacedProps::GatherActions(const FMythicParticipant& User, const FMythicEntityId& Subject,
    TArray<FMythicWorldActionOffer>& Offers) const {
    const auto* Record = Records.Find(Subject);
    auto* Action = UMythicPopulationSettings::Get().PackUpAction.Get();
    if (!Record || !Action || Record->Owner != User.GetId()) return;
    const auto* Item = UItemDefinition::FindLoaded(Record->Kind);
    auto& Offer = Offers.Emplace_GetRef(*Action, Item ? FMythicActionEffect::Gives(Item) : FMythicActionEffect::ChangesNothing());
    // The owner put it here on purpose, so it does not lie there for the taking.
    Offer.Effect.bStored = true;
    if (!IsUnused(Subject)) Offer.Refuse(CONTEXT_ACTION_REASON_UNAVAILABLE);
}

bool UMythicPlacedProps::Perform(FMythicParticipant& User, const FMythicEntityId& Subject, const FMythicWorldActionOffer&, FGameplayTag& Failure) {
    TStrongObjectPtr<UMythicItemInstance> Item;
    if (!Records.FindChecked(Subject).Item.Stage(&User.GetItemOwner(), INDEX_NONE, Item)) {
        UE_LOG(MythSaveLoad, Error, TEXT("The item of placed prop %s cannot be read"), *Subject.ToDebugString());
        Failure = CONTEXT_ACTION_REASON_UNAVAILABLE;
        return false;
    }
    Item->SetOwner(&User.GetItemOwner());
    if (!User.Keep(*Item)) {
        Item->Destroy();
        Failure = CONTEXT_ACTION_REASON_INVENTORY_FULL;
        return false;
    }
    RemoveSite(Subject);
    Living->GetStorage()->Forget(Subject);
    Living->GetFarms()->Forget(Subject);
    Records.Remove(Subject);
    return true;
}

bool UMythicPlacedProps::CaptureCheckpoint(FCheckpoint& Pending) const {
    Pending.Records = Records;
    return true;
}

void UMythicPlacedProps::SerializeCheckpoint(FArchive& Ar, FCheckpoint& Pending) {
    int32 Version = SaveVersion;
    int32 Count = Pending.Records.Num();
    Ar << Version << Count;
    // Two identities, a pose and the lengths of a name, a class and an item.
    constexpr int64 MinimumBytes = 2 * (sizeof(uint8) + sizeof(FGuid)) + 10 * sizeof(double) + 3 * sizeof(int32);
    if (Version != SaveVersion || Count < 0 || (Ar.IsLoading() && Count > (Ar.TotalSize() - Ar.Tell()) / MinimumBytes)) {
        Ar.SetError();
        return;
    }
    const auto Visit = [&Ar](FMythicEntityId& Id, FRecord& Record) {
        Id.SerializeAuthority(Ar);
        Record.Owner.SerializeAuthority(Ar);
        auto Kind = Record.Kind.ToString();
        Ar << Record.Pose << Kind;
        if (Ar.IsError() || !Id.IsValid() || !Record.Owner.IsValid() || !Record.Pose.IsValid() || Kind.Len() >= NAME_SIZE) {
            Ar.SetError();
            return false;
        }
        Record.Kind = FName(*Kind);
        Record.Item.Visit(Ar);
        return !Ar.IsError();
    };
    if (Ar.IsLoading()) {
        Pending.Records.Reserve(Count);
        for (int32 Index = 0; Index < Count; ++Index) {
            FMythicEntityId Id;
            FRecord Record;
            if (!Visit(Id, Record)) return;
            Pending.Records.Add(Id, MoveTemp(Record));
        }
    } else {
        for (auto& [Id, Record] : Pending.Records) {
            if (!Visit(const_cast<FMythicEntityId&>(Id), Record)) return;
        }
    }
}

void UMythicPlacedProps::InstallCheckpoint(FCheckpoint&& Pending) {
    for (const auto& [Id, Record] : Records) RemoveSite(Id);
    Records = MoveTemp(Pending.Records);
    TSet<FName> Kinds;
    for (const auto& [Id, Record] : Records) Kinds.Add(Record.Kind);
    for (const auto Kind : Kinds) {
        GetProps().Load(Kind, FSimpleDelegate::CreateWeakLambda(this, [this, Kind] {
            for (const auto& [Id, Record] : Records) {
                if (Record.Kind == Kind && !Living->GetSites()->Find(Id) && !AddSite(Id)) {
                    UE_LOG(MythSaveLoad, Error, TEXT("Placed prop %s cannot stand: %s has no site"), *Id.ToDebugString(), *Kind.ToString());
                }
            }
        }));
    }
}
