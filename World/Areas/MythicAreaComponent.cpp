#include "World/Areas/MythicAreaComponent.h"

#include "Engine/CollisionProfile.h"
#include "Engine/World.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicEventComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "Player/MythicPlayerController.h"
#include "World/Areas/MythicAreas.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/Sites/MythicWorldSites.h"
#include "WorldPartition/ActorInstanceGuids.h"
#if WITH_EDITOR
#include "Misc/DataValidation.h"
#include "World/Props/MythicPropCellTransformer.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicAreaComponent)

UMythicAreaComponent::UMythicAreaComponent() {
    SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
    SetGenerateOverlapEvents(false);
    SetCanEverAffectNavigation(false);
    SetMobility(EComponentMobility::Static);
#if WITH_EDITORONLY_DATA
    // Shows an icon in the level that designers can click.
    bVisualizeComponent = true;
#endif
}

void UMythicAreaComponent::BeginPlay() {
    Super::BeginPlay();
    const auto Id = UMythicWorldSites::MakeId(FActorInstanceGuid::GetActorInstanceGuid(*GetOwner()));
    if (auto* Areas = UMythicAreas::Find(GetWorld())) Areas->Add(Id, *this, GetComponentTransform());
}

void UMythicAreaComponent::EndPlay(const EEndPlayReason::Type Reason) {
    const auto Id = UMythicWorldSites::MakeId(FActorInstanceGuid::GetActorInstanceGuid(*GetOwner()));
    if (auto* Areas = UMythicAreas::Find(GetWorld())) Areas->Remove(Id);
    Super::EndPlay(Reason);
}

void UMythicAreaComponent::Report(AMythicPlayerController& Visitor, FGameplayTag Place) {
    auto* Combat = UMythicCombatComponent::Find(&Visitor);
    if (!Combat) return;
    FGameplayEventData Event;
    Event.EventTag = GAS_EVENT_REACHED_LOCATION;
    Event.Instigator = Visitor.GetPawn();
    Event.Target = Combat->GetAvatarActor();
    Event.TargetTags.AddTag(Place);
    Event.EventMagnitude = 1.f;
    UMythicEventComponent::Send(*Combat, Event);
}

#if WITH_EDITOR
EDataValidationResult UMythicAreaComponent::IsDataValid(FDataValidationContext& Context) const {
    TArray<FText> Problems;
    FindProblems(Problems);
    for (const auto& Problem : Problems) Context.AddError(Problem);
    return CombineDataValidationResults(Super::IsDataValid(Context),
        Problems.IsEmpty() ? EDataValidationResult::Valid : EDataValidationResult::Invalid);
}

void UMythicAreaComponent::FindProblems(TArray<FText>& Problems) const {
    if (GetUnscaledSphereRadius() <= 0.f) {
        Problems.Add(NSLOCTEXT("MythicArea", "Radius", "Set a Sphere Radius above zero, or nobody can walk into this area."));
    }
    const TInlineComponentArray<const UMythicAreaComponent*> Areas(GetOwner());
    if (Areas.Num() > 1) {
        Problems.Add(NSLOCTEXT("MythicArea", "Several", "Keep one area on each actor. Only the first one on this actor works."));
    }
    UMythicPropCellTransformer::FindProblems(*this, Problems);
}
#endif
