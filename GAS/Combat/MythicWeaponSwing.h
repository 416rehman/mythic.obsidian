#pragma once

#include "GAS/Combat/MythicSwingContacts.h"
#include "World/Harvesting/MythicHarvestTypes.h"
#include "MythicWeaponSwing.generated.h"

class AMythicCharacter_Player;
class FMythicSkillActions;
class UAbilitySystemComponent;
class UMythicAbilitySystemComponent;
class UAnimMontage;
class UMythicInventoryComponent;
struct FGameplayEventData;

/** A viewer joining mid-swing can start at the current frame without the attacker's inventory. */
USTRUCT()
struct FMythicSwingPlayback {
    GENERATED_BODY()

    UPROPERTY()
    TObjectPtr<UAnimMontage> Montage;

    UPROPERTY()
    double Started = 0.0;

    UPROPERTY()
    float Rate = 0.f;

    UPROPERTY()
    int32 Section = INDEX_NONE;

    UPROPERTY()
    uint32 Press = 0;
};

struct FMythicWeaponDefense {
    UE::MassAbilities::FParticipant Owner;
    FGuid Item;
    TWeakPtr<FMythicSkillActions> Schedule;
    TWeakObjectPtr<UMythicInventoryComponent> Equipment;
    TWeakObjectPtr<UMythicAbilitySystemComponent> Recipient;
    FDelegateHandle EquipmentChanged;
    FGameplayTagContainer Granted;
};

struct FMythicWeaponSwing {
    using FHandle = UE::MassAbilities::FActionHandle;
    struct FQueuedPress {
        FGuid Item;
        FGuid Node;
        bool bHeavy = false;
    };

    FQueuedPress Queued;
    FHandle Handle;
    int32 Action = INDEX_NONE;
    int32 NextSample = 0;
    TWeakObjectPtr<const UAttackFragment> Attack;
    TWeakObjectPtr<UMythicInventoryComponent> Inventory;
    FDelegateHandle EquipmentChanged;
    TWeakPtr<FMythicSkillActions> Schedule;
    FMythicHarvestNodeId Node;
    uint32 Generation = 0;
    FMythicHarvestAttackCycle Harvest;
    FMythicSwingContacts Contacts;
    bool bWearPaid = false;
    double ReadyAt = 0.0;
    uint32 LastPress = 0;
    int32 MontageInstance = INDEX_NONE;
    TWeakObjectPtr<UAnimMontage> Playing;

    bool IsActive() const { return Handle.Grant.IsValid(); }
    bool Start(AMythicCharacter_Player &Player, FGuid Item, bool bHeavy, FGuid Target);
    bool HasSource(const AMythicCharacter_Player &Player) const;
    bool Contact(AMythicCharacter_Player &Player, const UMythicAnimNotify_SphereOverlap &Sample,
                 const UMythicAnimNotify_SphereOverlap *Previous);
    void Finish(AMythicCharacter_Player &Player, bool bInterrupted);
    void Play(AMythicCharacter_Player &Player, const FMythicSwingPlayback &Playback);
    void StopMontage(AMythicCharacter_Player &Player);
};

namespace MythicWeaponAction {
    bool MakeHarvestStruckEvent(const FMythicHarvestResult &Result, AActor *Striker, AActor *Resource, FGameplayEventData &Event);
    bool RaiseHarvestStruck(UAbilitySystemComponent *System, AActor *Striker, AActor *Resource, const FMythicHarvestResult &Result);
}
