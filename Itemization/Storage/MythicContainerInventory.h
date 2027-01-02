#pragma once

#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "World/Entity/MythicEntityId.h"
#include "World/Entity/MythicEntityPresentationTypes.h"
#include "World/Ownership/MythicOwnership.h"
#include "MythicContainerInventory.generated.h"

class AMythicPlayerController;
class FMythicParticipant;
class UMythicContainerInventory;
struct FMythicActionChoice;

/** The container a player has open. */
USTRUCT()
struct FMythicContainerVisit {
    GENERATED_BODY()

    UPROPERTY()
    TObjectPtr<UMythicContainerInventory> Container;

    /** Tells a visit from the next one to the same container. */
    UPROPERTY()
    uint8 Number = 0;

    /** Amount the stall can spend on this visitor, in coins. The same faction can trade from its own stores. */
    UPROPERTY()
    int32 MerchantCoins = 0;

    /** True when the player can take goods out and put goods in. Others can only look and trade. */
    UPROPERTY()
    bool bMovesGoods = false;

    /** The site ended this visit for everyone. Leaving or walking out of reach stays quiet. */
    UPROPERTY()
    bool bSiteClosed = false;

    /** Visitor-only camera pivot. The authority still checks reach against the container. */
    UPROPERTY()
    FVector_NetQuantize10 Anchor = FVector::ZeroVector;

    /** The current public embodiment at a staffed stall. Never a persistent entity ID. */
    UPROPERTY()
    FMythicEntityPresentationInstance Attendant;

    /** True when the goods belong to somebody else, so that taking any is a crime. */
    UPROPERTY()
    bool bIsTheft = false;

    /** The side that the goods belong to, if there is one. */
    UPROPERTY()
    FGameplayTag Owner;

    /** SERVER: whatever is taken during one visit is one theft. */
    FGuid Incident;
};

/** The goods in a container that players can open, and what its window shows about it. */
UCLASS()
class MYTHIC_API UMythicContainerInventory : public UMythicInventoryComponent {
    GENERATED_BODY()

public:
    struct FPlace {
        FText Name;
        FVector Location = FVector::ZeroVector;
        /** Centimeters a visitor can move away before the window closes. */
        float Reach = 0.f;
        /** True where goods are kept, unlike a body or a workbench. */
        bool bIsStore = false;
    };

    void Describe(const FPlace &Place);

    /** Sends the goods to the players who have them open and to nobody else. Call before the component registers. */
    void SendToVisitorsOnly(int32 GroupNumber);

    const FText &GetPlaceName() const { return PlaceName; }
    const FVector &GetLocation() const { return Location; }
    bool IsInReach(const AActor *Visitor) const;
    bool IsInReach(const FVector &Place) const { return FVector::DistSquared(Place, Location) <= FMath::Square(Reach); }
    bool IsEmpty() const;
    /** False for a container that players can only take from, such as a body. */
    bool TakesGoods() const;

    /** True while somebody would lose goods, work or coins if this container went away. */
    virtual bool IsOccupied() const { return !IsEmpty(); }

    /** True for a place to work at, such as a workbench, instead of a store of goods. */
    bool IsStore() const { return bIsStore; }
    virtual bool IsWorkplace() const { return false; }

    /** Starts what a visitor chose to do here, such as a recipe. False when it cannot be done. */
    virtual bool Begin(FMythicParticipant &User, const FMythicActionChoice &Choice) { return false; }

    /** What the goods cost here, as a multiple of their Value, where the owner sets it. */
    virtual float GetAskingPrice() const { return 1.f; }

    /** True when this visitor can take goods out and put goods in. */
    virtual bool LetsMoveGoods(const FMythicEntityId &Visitor) const { return true; }

    bool IsOpen() const;
    void CloseForAll();
    virtual void Admit(AMythicPlayerController &Visitor);
    void Dismiss(AMythicPlayerController &Visitor);

    /** SERVER: who owns the goods now. */
    FMythicOwner FindOwner() const;
    /** SERVER: the faction whose stores new goods come from. Unset for goods that come from nowhere else. */
    virtual FMythicFactionId FindSupplier() const { return FindOwner().Faction; }
    /** Submits the crime when these goods belong to somebody else. */
    void ReportTheft(const FMythicEntityId &Thief, const FGuid &Incident = FGuid()) const;

    /** Reads or writes what the container remembers besides its goods. */
    virtual void SerializeMemory(FArchive &Ar) {}

    /** Brings the goods up to date with the time that passed while they were put away. */
    virtual void CatchUp() {}

    /** Set for a container without an actor. */
    FMythicEntityId Subject;

    /** Whose goods these are, where every visitor has their own. */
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

    FVector Location = FVector::ZeroVector;
    float Reach = 0.f;
    bool bIsStore = false;
    FName VisitorGroup;
};
