
#include "World/POI/MythicLandmarkPOI.h"

#include "World/POI/MythicPOIDiscoverySubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Progression/MythicStatLedgerComponent.h"
#include "Progression/MythicTags_MetaProgression.h"
#include "World/POI/MythicPOIDiscoveryRules.h"
#include "World/POI/MythicTags_POI.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/Feedback/MythicTags_FeedbackCues.h"
#include "GAS/MythicTags_GAS.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemInterface.h"
#include "Components/SphereComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerController.h"
#include "Engine/World.h"
#include "GAS/MythicEventComponent.h"

AMythicLandmarkPOI::AMythicLandmarkPOI() {
    PrimaryActorTick.bCanEverTick = false;
    bReplicates = false;

    DiscoverySphere = CreateDefaultSubobject<USphereComponent>(TEXT("DiscoverySphere"));
    SetRootComponent(DiscoverySphere);
    DiscoverySphere->InitSphereRadius(DiscoveryRadius);
    DiscoverySphere->SetCollisionProfileName(TEXT("Trigger"));
    DiscoverySphere->SetGenerateOverlapEvents(true);

    POITag = TAG_POI_Landmark;
}

#if WITH_EDITOR
void AMythicLandmarkPOI::OnConstruction(const FTransform &Transform) {
    Super::OnConstruction(Transform);
    if (DiscoverySphere) {
        DiscoverySphere->SetSphereRadius(DiscoveryRadius);
    }
}
#endif

void AMythicLandmarkPOI::BeginPlay() {
    Super::BeginPlay();

    if (DiscoverySphere) {
        DiscoverySphere->SetSphereRadius(DiscoveryRadius);
    }

    if (GetNetMode() != NM_Client && DiscoverySphere) {
        DiscoverySphere->OnComponentBeginOverlap.AddUniqueDynamic(this, &AMythicLandmarkPOI::OnDiscoverySphereBeginOverlap);
    }
}

void AMythicLandmarkPOI::OnDiscoverySphereBeginOverlap(UPrimitiveComponent *, AActor *OtherActor,
                                                       UPrimitiveComponent *, int32,
                                                       bool, const FHitResult &) {
    if (POIId < 0) {
        return;
    }

    const APawn *Pawn = Cast<APawn>(OtherActor);
    const bool bIsPlayer = Pawn && Pawn->GetController() && Pawn->GetController()->IsPlayerController();

    auto *Sub = GetWorld()->GetSubsystem<UMythicPOIDiscoverySubsystem>();
    if (!Sub) {
        return;
    }

    const bool bHasAuthority = GetNetMode() != NM_Client;
    const bool bAlreadyUnlocked = Sub->IsPOIUnlocked(POIId);
    if (!MythicPOIDiscovery::ShouldRegisterDiscovery(bHasAuthority, bIsPlayer, bAlreadyUnlocked)) {
        return;
    }

    if (!Sub->ServerUnlockPOI(POIId, GetActorLocation(), POITag, DisplayName, DiscoveryRadius)) {
        return;
    }

    // Credit the discoverer only once the world owns the unlock and its public projection.
    if (AController *Discoverer = Pawn ? Pawn->GetController() : nullptr) {
        if (const AMythicPlayerState *PS = Discoverer->GetPlayerState<AMythicPlayerState>()) {
            if (UMythicStatLedgerComponent *Ledger = PS->GetStatLedgerComponent()) {
                Ledger->RecordStat(STAT_DISCOVERY);
            }
        }

        // The same event, on the same ASC, with the same payload shape MythicLocationObjectiveVolume raises, so a
        // rune or talent keyed on ReachedLocation cannot tell a landmark from an objective.
        UAbilitySystemComponent *ASC = nullptr;
        if (const IAbilitySystemInterface *ASI = Cast<IAbilitySystemInterface>(Discoverer)) {
            ASC = ASI->GetAbilitySystemComponent();
        }
        if (ASC) {
            FGameplayEventData Payload;
            Payload.EventTag = GAS_EVENT_REACHED_LOCATION;
            Payload.Instigator = Pawn;
            Payload.Target = ASC->GetAvatarActor();
            Payload.TargetTags.AddTag(POITag);
            Payload.EventMagnitude = 1.0f;
            UMythicEventComponent::Send(*ASC, Payload);
        }
    }

    if (UMythicAbilitySystemComponent *DiscovererASC =
            Cast<UMythicAbilitySystemComponent>(UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(OtherActor))) {
        FGameplayCueParameters CueParams;
        CueParams.Location = GetActorLocation();
        CueParams.Instigator = OtherActor;
        DiscovererASC->ExecuteGameplayCueMulticast(TAG_GameplayCue_World_POIDiscovered, CueParams);
    }
}
