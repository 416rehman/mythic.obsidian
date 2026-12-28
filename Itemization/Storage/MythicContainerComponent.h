#pragma once

#include "Interaction/WorldActions/MythicWorldActionProvider.h"
#include "Itemization/Storage/MythicContainerStock.h"
#include "World/Entity/MythicEntityId.h"
#include "World/Sites/MythicSiteComponent.h"
#include "MythicContainerComponent.generated.h"

class UInventoryProfile;
class UMythicContainerInventory;
class UMythicContextActionDefinition;
class UMythicLootTable;
struct FSerializedSlotData;

/** The goods that everybody can see in a container. */
struct FMythicShelf {
    TArray<FMythicOfferedGoods> Goods;
    /** What they cost, as a multiple of their Value, where the owner sets it. */
    float AskingPrice = 1.f;
};

/** A prop with goods in it that players and NPCs open, such as a chest or a market stall. */
UCLASS(Abstract)
class MYTHIC_API UMythicContainerComponent : public UMythicSiteComponent {
    GENERATED_BODY()

public:
    /** The prompt that opens the container. The action sets its text, input and range, and what players read when it is closed. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Container")
    TObjectPtr<UMythicContextActionDefinition> OpenAction;

    /** Slots in the container. More slots hold more goods and make a longer window. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Container")
    TObjectPtr<UInventoryProfile> Slots;

    /** Centimeters a player can move away before the window closes. Keep it above the range of the action, so opening at arm's length does not close it again. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Container", meta = (ClampMin = "0.0", Units = "cm"))
    float Reach = 500.f;

    /** What is inside when it is first opened, and when more arrives. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Stock")
    FMythicStockRules Stock;

    /** Title of the window. */
    virtual FText GetPlaceName(const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id) const;

    /** What opening it does for the one who opens it. Inside is what they can expect to find. */
    virtual FMythicActionEffect DescribeUse(TConstArrayView<FMythicOfferedGoods> Inside) const
        PURE_VIRTUAL(UMythicContainerComponent::DescribeUse, return FMythicActionEffect::ChangesNothing(););

    /** What a visitor can do in it besides moving goods, such as the recipes of a workbench. Call it only while it is open. */
    virtual void GatherChoices(const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id, const FMythicParticipant &User,
        const FMythicShelf &Shelf, TArray<FMythicWorldActionOffer> &Offers) const {}

    /** True when the goods are on display, so that everybody who has been here knows them. */
    virtual bool ShowsGoods() const { return false; }

    /** False while nobody can open it. The prompt stays and says so. */
    virtual bool IsOpen(const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id) const { return true; }

    /** True when each player has goods of their own here, left by their own work. Such a container has no deliveries. */
    virtual bool IsPrivate() const { return false; }

    /** Goods that whoever works there now brings along besides the Stock. Null for nothing. */
    virtual UMythicLootTable *FindExtraStock(const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id) const { return nullptr; }

    /** What a delivery brings now. */
    FMythicStockRules GetStock(const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id) const;

    /** The inventory that holds the goods while somebody looks into it. */
    virtual UMythicContainerInventory *MakeGoods(AActor &Host, const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Id) const;

    /** The saved goods have passed the site's identity and size checks. Extend only the temporary inventory. */
    virtual void FitSavedGoods(UMythicContainerInventory &Container, TConstArrayView<FSerializedSlotData> Saved) const {}

    virtual UObject *FindProvider(const UMythicLivingWorldSubsystem &Living) const override;

#if WITH_EDITOR
protected:
    virtual void FindProblems(TArray<FText> &Problems) const override;
#endif
};
