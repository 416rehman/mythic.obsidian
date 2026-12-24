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
    bool IsInReach(const AActor *Visitor) const;
    bool IsEmpty() const;

    bool IsOpen() const;
    void CloseForAll();
    void Admit(AMythicPlayerController &Visitor);
    void Dismiss(AMythicPlayerController &Visitor);

    /** Submits the crime when these goods have an owner. */
    void ReportTheft(AActor &Thief) const;

    /** Reads or writes what the container remembers besides its goods. */
    virtual void SerializeMemory(FArchive &Ar) {}

    /** Set for a container without an actor. */
    FMythicEntityId Subject;

    /** Raised when the last visitor leaves. */
    FSimpleDelegate OnUnused;

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override;
    virtual ELifetimeCondition GetReplicationCondition() const override;

private:
    UPROPERTY(Replicated)
    FText PlaceName;

    UPROPERTY(Replicated)
    FMythicOwnership Ownership;

    FVector Location = FVector::ZeroVector;
    float Reach = 0.f;
    FName VisitorGroup;
};
