#include "World/POI/MythicLandmarkComponent.h"

#include "Engine/World.h"
#include "GAS/Feedback/MythicTags_FeedbackCues.h"
#include "GAS/MythicCombatComponent.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Progression/MythicStatLedgerComponent.h"
#include "Progression/MythicTags_MetaProgression.h"
#include "World/POI/MythicPOIDiscoverySubsystem.h"
#include "World/POI/MythicTags_POI.h"
#include "Stats/MythicTags_Stats.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicLandmarkComponent)

UMythicLandmarkComponent::UMythicLandmarkComponent() {
    Kind = TAG_POI_Landmark;
}

bool UMythicLandmarkComponent::Visit(AMythicPlayerController& Visitor, const FMythicEntityId& Id, const FSphere& Place, UMythicAreas&) const {
    auto* Discoveries = Visitor.GetWorld()->GetSubsystem<UMythicPOIDiscoverySubsystem>();
    if (!Discoveries || !Discoveries->Discover(Id, Place, Kind, DisplayName)) return true;
    const auto* Player = Visitor.GetPlayerState<AMythicPlayerState>();
    if (auto* Ledger = Player ? Player->GetStatLedgerComponent() : nullptr) Ledger->RecordStat(STAT_DISCOVERY);
    Report(Visitor, Kind);
    if (auto* Combat = UMythicCombatComponent::Find(&Visitor)) {
        FMythicCueParameters Cue;
        Cue.Location = Place.Center;
        Cue.Instigator = Visitor.GetPawn();
        Combat->ExecuteCue(TAG_GameplayCue_World_POIDiscovered, Cue);
    }
    return true;
}

#if WITH_EDITOR
void UMythicLandmarkComponent::FindProblems(TArray<FText>& Problems) const {
    Super::FindProblems(Problems);
    if (!IsTemplate() && DisplayName.IsEmpty()) {
        Problems.Add(NSLOCTEXT("MythicLandmark", "NoName", "Give the landmark a Display Name. Players read it on the map."));
    }
}
#endif
