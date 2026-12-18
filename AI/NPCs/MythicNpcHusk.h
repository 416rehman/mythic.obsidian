#pragma once

#include "CoreMinimal.h"
#include "AbilitySystemInterface.h"
#include "AI/NPCs/MythicNpcCombat.h"
#include "AI/NPCs/MythicNPCData.h"
#include "GameFramework/Actor.h"
#include "Itemization/Inventory/MythicNpcEquipment.h"
#include "Itemization/InventoryProviderInterface.h"
#include "Mass/EntityHandle.h"
#include "GAS/Combat/MythicStrikeTarget.h"
#include "MythicNpcHusk.generated.h"

class UMythicNpcKindDefinition;
class UMythicAbilitySystemComponent;
class UMythicAttributeSet_Defense;
class UMythicLivingWorldSubsystem;
struct FMythicCondition;
struct FMythicIdentityFragment;

UCLASS(Transient, NotPlaceable, NotBlueprintable)
class MYTHIC_API AMythicNpcHusk final : public AActor, public IAbilitySystemInterface, public IInventoryProviderInterface {
    GENERATED_BODY()

public:
    AMythicNpcHusk();
    UAbilitySystemComponent *GetAbilitySystemComponent() const override;
    TConstArrayView<UMythicInventoryComponent *> GetInventoryView() const override { return Equipment.View(); }
    UMythicInventoryComponent *GetEquipmentInventory() const override { return Equipment.Component.Get(); }
    UAbilitySystemComponent *GetSchematicsASC() const override { return GetAbilitySystemComponent(); }
    const UAttackFragment *GetResidentWeapon() const { return Equipment.Weapon(); }
    UMythicAbilitySystemComponent &Abilities() const { return *ASC; }
    UMythicLifeComponent &Health() const { return *Life; }
    FMassEntityHandle GetMassSource() const { return Source; }
    FMythicEntityId GetEntityId() const { return Data.EntityId; }
    const FMythicNpcEquipment &GetEquipment() const { return Equipment; }
    float GetBodyScale() const { return BodyScale; }
    float GetCenterHeight() const { return CenterHeight; }
    int32 GetCombatLevel() const { return Data.CombatLevel; }
    FGameplayTag GetRoleTag() const { return Data.Role; }
    FGameplayTag GetKind() const { return Kind; }
    uint64 GetActivation() const { return Combat.bReady ? Activation : 0; }
    const UMythicNpcKindDefinition *GetProfile() const { return Profile; }
    const FMythicStrikeTarget &GetStrikeTarget() const { return Target; }
    UClass *GetAttackClass() const;
    bool CanRelease() const;
    bool HasStrikeSlot(const FMythicEntityId& Victim) const;
    bool HasStrikeSlot(const AActor *Victim) const;
    bool AllowsAbility(FGameplayAbilitySpecHandle Handle) const;
    bool TryStrike(const FMythicStrikeTarget &Victim);
    void RefreshCombatScaling();
    void SetEmotions(uint8 Desired);
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
    void KeepForStudy(bool bKeep) { StudyActivation = bKeep ? GetActivation() : 0; }
    bool IsParkingForStudy(uint64 Lease) const {
        return Lease && Lease == Activation && !Source.IsSet() && !Combat.bReady && Data.EntityId.IsValid();
    }
#endif

private:
    friend class UMythicLivingWorldSubsystem;
    void Prepare(const UMythicNpcKindDefinition &Defaults, bool bUnarmed);
    bool Bind(FMassEntityHandle Entity, const FMythicIdentityFragment &Identity, int32 Level,
              const FTransform &Transform, const FMythicCondition &Condition, bool bEquip);
    void ReleaseStrike();
    void Park();

    UPROPERTY()
    TObjectPtr<UMythicAbilitySystemComponent> ASC;

    UPROPERTY()
    TObjectPtr<UMythicLifeComponent> Life;

    UPROPERTY()
    TObjectPtr<UMythicAttributeSet_Life> Vitals;

    UPROPERTY()
    TObjectPtr<UMythicAttributeSet_Defense> Defense;

    UPROPERTY()
    TObjectPtr<const UMythicNpcKindDefinition> Profile;

    UPROPERTY()
    FMythicNPCData Data;

    UPROPERTY(Transient)
    FMythicNpcEquipment Equipment;

    FMythicNpcCombat Combat;
    FMythicStrikeTarget Target;
    FMassEntityHandle Source;
    FGameplayTag Kind;
    float CenterHeight = 0.f;
    float BodyScale = 1.f;
    uint8 ActiveEmotions = 0;
    uint64 Activation = 0;
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
    uint64 StudyActivation = 0;
#endif
    bool bCivilian = false;
};
