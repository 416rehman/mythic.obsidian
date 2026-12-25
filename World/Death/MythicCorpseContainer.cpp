#include "World/Death/MythicCorpseContainer.h"

#include "Engine/World.h"
#include "Replication/MythicNpcReplication.h"
#include "System/MythicAssetManager.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Death/MythicCorpses.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "World/Entity/MythicEntityPresentationTags.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicCorpseContainer)

void UMythicCorpseInventory::BeginPlay() {
    Super::BeginPlay();
    OnSlotUpdated.AddUniqueDynamic(this, &ThisClass::HandleGoodsChanged);
}

void UMythicCorpseInventory::CatchUp() {
    if (auto* Bodies = UMythicCorpses::Find(GetWorld()); Bodies && IsEmpty()) Bodies->Fill(Subject, *this);
}

void UMythicCorpseInventory::HandleGoodsChanged(int32) {
    auto* Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>();
    if (!Clock || !IsEmpty() || !IsOpen()) return;
    // The transfer that emptied the slots has to end first.
    Clock->ScheduleAt(UMythicClockSubsystem::Now(*GetWorld()), FSimpleDelegate::CreateWeakLambda(this, [this] {
        CatchUp();
        if (IsEmpty()) CloseForAll();
    }));
}

UObject* UMythicCorpseSettings::FindProvider(const UMythicLivingWorldSubsystem& Living) const {
    return Living.GetCorpses();
}

FText UMythicCorpseSettings::GetPlaceName(const UMythicLivingWorldSubsystem& Living, const FMythicEntityId& Id) const {
    const auto* Bodies = UMythicCorpses::Find(Living.GetWorld());
    const auto* Record = Bodies ? Bodies->Find(Id) : nullptr;
    const auto Path = Record ? UMythicAssetManager::Get().GetPrimaryAssetPath(Record->Look->Cover()) : FSoftObjectPath();
    const auto* Cover = Cast<UMythicEntityIdentityDefinition>(Path.TryLoad());
    return Cover ? Cover->GetNameOnSight()
        : UMythicEntityIdentityDefinition::NameUnknown(MythicEntityPresentationTags::EntityKindNpc);
}

UMythicContainerInventory* UMythicCorpseSettings::MakeGoods(AActor& Host, const UMythicLivingWorldSubsystem&, const FMythicEntityId&) const {
    return NewObject<UMythicCorpseInventory>(&Host);
}
