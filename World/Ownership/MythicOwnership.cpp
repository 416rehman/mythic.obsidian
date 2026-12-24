
#include "World/Ownership/MythicOwnership.h"

#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Events/ActionEventTypes.h"
#include "World/LivingWorld/Morality/MoralSignature.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "Player/MythicPlayerState.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/Controller.h"
#include "Engine/World.h"
#include "Net/UnrealNetwork.h"


namespace MythicTheftCrime {
bool ShouldSubmitTheft(const FMythicOwnership &Ownership, const FGameplayTag &ThiefFactionTag, bool bEnabled) {
    if (!bEnabled) {
        return false;
    }
    if (!Ownership.IsOwned()) {
        return false;
    }
    if (ThiefFactionTag.IsValid() && Ownership.OwnerFactionTag.IsValid() && ThiefFactionTag == Ownership.OwnerFactionTag) {
        return false;
    }
    return true;
}

bool IsTheft(const FMythicOwnership &Ownership) {
    return ShouldSubmitTheft(Ownership, FGameplayTag(), GetDefault<UMythicRelationsAndLawSettings>()->bOwnershipCrimeEnabled);
}

bool TrySubmitTheft(AActor *Instigator, const FMythicOwnership &Ownership, const FVector &Place, const FMythicEntityId &OwnedId,
                    AActor *OwnedActor) {
    UWorld *World = Instigator ? Instigator->GetWorld() : nullptr;
    if (!World || World->GetNetMode() == NM_Client) {
        return false;
    }

    if (!IsTheft(Ownership)) {
        return false;
    }

    UMythicActionEventSubsystem *ActionSub = World->GetSubsystem<UMythicActionEventSubsystem>();
    if (!ActionSub) {
        return false;
    }

    APawn *ThiefPawn = Cast<APawn>(Instigator);
    AController *Controller = Cast<AController>(Instigator);
    if (!Controller && ThiefPawn) {
        Controller = ThiefPawn->GetController();
    }
    if (!ThiefPawn && Controller) {
        ThiefPawn = Controller->GetPawn();
    }

    FString PerpPlayerKey;
    if (Controller) {
        if (const AMythicPlayerState *PS = Controller->GetPlayerState<AMythicPlayerState>()) {
            PerpPlayerKey = PS->GetCanonicalPlayerKey();
        }
    }

    FMythicFactionId OwnerFactionId;
    if (Ownership.OwnerFactionTag.IsValid()) {
        if (const UMythicLivingWorldSubsystem *LWS = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(World)) {
            if (const UMythicFactionDatabase *FactionDB = LWS->GetFactionDatabase()) {
                OwnerFactionId = FactionDB->FindFactionId(Ownership.OwnerFactionTag);
            }
        }
    }

    FMythicActionEvent Theft;
    Theft.Perpetrator = ThiefPawn ? ThiefPawn : Instigator;
    Theft.Victim = OwnedActor;
    Theft.SubjectEntityId = OwnedId;
    Theft.IncidentLocation = Place;
    Theft.VictimFactionOverride = OwnerFactionId;
    Theft.ActionTag = TAG_LIVINGWORLD_ACTION_THEFT_STEAL;
    Theft.CategoryFlags = EMythicEventCategory::Crime;
    Theft.PerpPlayerKey = PerpPlayerKey;
    ActionSub->SubmitAction(Theft);
    return true;
}
}


UMythicOwnershipComponent::UMythicOwnershipComponent() {
    PrimaryComponentTick.bCanEverTick = false;
    SetIsReplicatedByDefault(true);
}

bool UMythicOwnershipComponent::TrySubmitTheft(AActor *Instigator) {
    // An object's origin rests on the ground, where the terrain hides it from every witness.
    const FBox Body = GetOwner()->GetComponentsBoundingBox();
    const FVector Place = Body.IsValid ? Body.GetCenter() : GetOwner()->GetActorLocation();
    return MythicTheftCrime::TrySubmitTheft(Instigator, Ownership, Place, {}, GetOwner());
}

void UMythicOwnershipComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UMythicOwnershipComponent, Ownership);
}
