#pragma once

#include "GameplayTagContainer.h"
#include "StructUtils/InstancedStruct.h"
#include "World/Ownership/MythicOwnership.h"
#include "World/Secrets/MythicSecretTypes.h"
#include "World/Sites/MythicSiteComponent.h"
#include "MythicSwitchComponent.generated.h"

class UMythicContextActionDefinition;
class UProficiencyDefinition;

/**
 * Lets players and NPCs use a prop that stands one of two ways, such as a door, a lever, a lock or a stone that hides something.
 * Every Mythic Moving Part of the prop moves with it. The world remembers each one that is not as you placed it.
 */
UCLASS(ClassGroup = (Mythic), meta = (BlueprintSpawnableComponent, DisplayName = "Mythic Switch"))
class MYTHIC_API UMythicSwitchComponent final : public UMythicSiteComponent {
    GENERATED_BODY()

public:
    /**
     * Name shared by switches that work together, such as a lever and the gate it lifts. Using one uses them all, however
     * far apart they stand, and opening one lock opens them all. Leave it empty for a switch that works alone.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Switch")
    FName Mechanism;

    /** Offered while the prop is as you placed it, such as Open for a closed door. Leave it empty for a gate that only its lever moves. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Switch")
    TObjectPtr<UMythicContextActionDefinition> UseAction;

    /** Offered after somebody used it, such as Close for the same door. Leave it empty for something that can be used only once. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Switch")
    TObjectPtr<UMythicContextActionDefinition> ReturnAction;

    /** On keeps everybody from using it until somebody opens the lock with the Key or by picking it. The lock then stays open. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Lock")
    bool bLocked = false;

    /** Item tag that opens the lock. Any carried item with this type or tag works. Leave it empty for a lock without a key. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Lock", meta = (EditCondition = "bLocked"))
    FGameplayTag Key;

    /** On takes one key from whoever opens the lock with it. Off leaves the key with them for other doors. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Lock", meta = (EditCondition = "bLocked"))
    bool bUsesUpKey = false;

    /** Offered to anybody without the key while the lock is closed. Leave it empty for a lock that cannot be picked. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Lock", meta = (EditCondition = "bLocked"))
    TObjectPtr<UMythicContextActionDefinition> PickAction;

    /** Proficiency level at which a try has the Base Chance from Mythic Relations and Law. Raise it for a harder lock. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Lock", meta = (EditCondition = "bLocked", ClampMin = "0"))
    int32 PickLevel = 0;

    /** The proficiency whose level helps with picking. Leave it empty to treat everybody as level zero. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Lock", meta = (EditCondition = "bLocked"))
    TObjectPtr<UProficiencyDefinition> PickProficiency;

    /** Who it belongs to. Picking the lock is a crime against the owner when somebody sees it. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Lock", meta = (EditCondition = "bLocked"))
    FMythicOwnership Ownership;

    virtual FMythicOwnership GetOwnership() const override { return Ownership; }

    /**
     * Something players find by using it, with rewards and conditions. With a Found Tag each character finds it once and the
     * prop stays as it is. Without one the first person to use it finds it for good. Leave it empty for an ordinary switch.
     */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Switch")
    TInstancedStruct<FMythicSecretDef> Secret;

    /** What the world remembers this switch by. Switches of one mechanism share it. */
    FGuid FindKey(const FGuid& Placement) const;
    FGuid FindKey(const AActor& Prop) const;

    virtual UObject* FindProvider(const UMythicLivingWorldSubsystem& Living) const override;

#if WITH_EDITOR
protected:
    virtual void FindProblems(TArray<FText>& Problems) const override;
#endif
};
