#pragma once

#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "World/Entity/MythicEntityId.h"
#include "World/Ownership/MythicOwnership.h"
#include "MythicContainerInventory.generated.h"

class AMythicPlayerController;
class UMythicContainerInventory;

/** The container a player has open. */
USTRUCT()
struct FMythicContainerVisit {
    GENERATED_BODY()

    UPROPERTY()
    TObjectPtr<UMythicContainerInventory> Container;

    /** Tells a visit from the next one to the same container. */
    UPROPERTY()
    uint8 Number = 0;

    /** True when the player can take goods out and put goods in. Others can only look and trade. */
    UPROPERTY()
    bool bMovesGoods = false;
};

/** The goods in a container that players can open, and what its window shows about it. */
UCLASS()
class MYTHIC_API UMythicContainerInventory : public UMythicInventoryComponent {
    GENERATED_BODY()

public:
    struct FPlace {
        FText Name;
        FMythicOwnership Ownership;
        FVector Location = FVector::ZeroVector;
        /** Centimeters a visitor can move away before the window closes. */
        float Reach = 0.f;
    };

    void Describe(const FPlace &Place);

    /** Sends the goods to the players who have them open and to nobody else. Call before the component registers. */
    void SendToVisitorsOnly(int32 GroupNumber);

    const FText &GetPlaceName() const { return PlaceName; }
    const FMythicOwnership &GetOwnership() const { return Ownership; }
    const FVector &GetLocation() const { return Location; }
    bool IsInReach(const AActor *Visitor) const;
    bool IsEmpty() const;
    /** False for a container that players can only take from, such as a body. */
    bool TakesGoods() const;

    /** True while somebody would lose goods, work or coins if this container went away. */
    virtual bool IsOccupied() const { return !IsEmpty(); }

    /** True when this player can take goods out and put goods in. */
    virtual bool LetsMoveGoods(const AMythicPlayerController &Visitor) const { return true; }

    bool IsOpen() const;
    void CloseForAll();
    virtual void Admit(AMythicPlayerController &Visitor);
    void Dismiss(AMythicPlayerController &Visitor);

    /** Submits the crime when these goods have an owner. */
    void ReportTheft(AActor &Thief) const;

    /** Reads or writes what the container remembers besides its goods. */
    virtual void SerializeMemory(FArchive &Ar) {}

    /** Brings the goods up to date with the time that passed while they were put away. */
    virtual void CatchUp() {}

    /** Set for a container without an actor. */
    FMythicEntityId Subject;

    /** The player these goods belong to, where each player has their own. */
    FMythicEntityId Holder;

    /** Raised when the container is no longer in use. */
    FSimpleDelegate OnUnused;
    void PutAwayIfUnused();

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override;
    virtual ELifetimeCondition GetReplicationCondition() const override;

protected:
    /** True while work goes on here with nobody looking. */
    virtual bool IsBusy() const { return false; }

private:
    UPROPERTY(Replicated)
    FText PlaceName;

    UPROPERTY(Replicated)
    FMythicOwnership Ownership;

    FVector Location = FVector::ZeroVector;
    float Reach = 0.f;
    FName VisitorGroup;
};
