#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "Itemization/Inventory/MythicInventoryActionTypes.h"
#include "MythicSocketComponent.generated.h"

class UMythicItemInstance;
class AMythicPlayerController;
class USocketsFragment;

UENUM()
enum class EMythicSocketResult : uint8 {
    Success, Changed, Fighting, NeedGold, NeedSpace
};

/** The result and amount come from the same transaction, even when wallet replication arrives later. */
USTRUCT()
struct FMythicSocketReceipt {
    GENERATED_BODY()

    FMythicSocketReceipt() = default;
    FMythicSocketReceipt(EMythicSocketResult Status, int32 Coins = 0, FText Name = FText())
        : Result(Status), Amount(Coins), RecoveredItem(MoveTemp(Name)) {}

    UPROPERTY() EMythicSocketResult Result = EMythicSocketResult::Changed;
    /** Paid on success, missing on NeedGold, zero otherwise. */
    UPROPERTY() int32 Amount = 0;
    UPROPERTY() FText RecoveredItem;
};

UCLASS(ClassGroup = (Custom), meta = (BlueprintSpawnableComponent))
class MYTHIC_API UMythicSocketComponent : public UActorComponent {
    GENERATED_BODY()

public:
    UMythicSocketComponent();

    static bool IsBusy(const AMythicPlayerController &Player);
    /** Only a vendor offering stone recovery can quote a positive price. */
    static int32 RecoveryFee(const AMythicPlayerController &Player);
    DECLARE_MULTICAST_DELEGATE_TwoParams(FOnGemSet, FGuid, const FMythicSocketReceipt &);
    FOnGemSet OnGemSet;

    /** Both positions capture the exact item and quantity the player saw before committing. */
    UFUNCTION(Server, Reliable)
    void ServerSocketGem(FGuid Operation, const FMythicInventorySourceLocator &Host, int32 Index,
                        const FMythicInventorySourceLocator &Stone);

    UFUNCTION(Client, Reliable)
    void ClientGemResult(FGuid Operation, const FMythicSocketReceipt &Receipt);

    UFUNCTION(Server, Reliable)
    void ServerRecoverGem(FGuid Operation, uint8 Visit, const FMythicInventorySourceLocator &Host,
                          int32 Index, FGuid Stone, int32 Fee);

protected:
    bool PlaceGem(const FMythicInventorySourceLocator &Host, int32 SocketIndex, const FMythicInventorySourceLocator &Stone);
    FMythicSocketReceipt Recover(AMythicPlayerController &Player, const FMythicInventorySourceLocator &Host,
                 int32 Index, FGuid Stone, int32 Fee);
    static USocketsFragment *GetSocketsFragment(UMythicItemInstance *Item);
    class AController *GetOwningController() const;
};
