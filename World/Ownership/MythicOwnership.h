#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "World/Entity/MythicEntityId.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "MythicOwnership.generated.h"

class UMythicLivingWorldSubsystem;

UENUM(BlueprintType)
enum class EMythicPropertyOf : uint8 {
    Nobody UMETA(ToolTip = "Anybody may take it."),
    Faction UMETA(ToolTip = "The faction chosen below, wherever it stands and whoever rules there."),
    Town UMETA(ToolTip = "Whoever governs the settlement it stands in. A conquest hands it to the new rulers. Outside a settlement it belongs to nobody."),
    Shop UMETA(ToolTip = "The keeper of the closest stall. Whoever takes over that stall gets it too.")
};

/** Whom a designer gives something to. Who that is can change while the game runs. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicOwnership {
    GENERATED_BODY()

    /** Who is robbed when somebody takes from it. Witnesses report the thief, and merchants of that side refuse the stolen goods. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ownership")
    EMythicPropertyOf BelongsTo = EMythicPropertyOf::Nobody;

    /** The faction that keeps it even when somebody else governs the place, such as a smugglers' cache inside a town. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ownership", meta = (Categories = "Faction", EditCondition = "BelongsTo == EMythicPropertyOf::Faction", EditConditionHides))
    FGameplayTag Faction;
};

/** Who owns something at this moment. */
struct MYTHIC_API FMythicOwner {
    /** The side that takes the owner's part, if there is one. */
    FMythicFactionId Faction;
    /** Set when it belongs to one person instead of the whole side. */
    FMythicEntityId Person;

    bool IsOwned() const { return Faction.IsValid() || Person.IsValid(); }
};

/** The one place that says whose something is and whether taking it is theft. SERVER only. */
namespace MythicProperty {
    MYTHIC_API FMythicOwner FindOwner(const UMythicLivingWorldSubsystem &Living, const FMythicOwnership &Ownership, const FVector &Place);
    /** What a player put down belongs to that player. */
    MYTHIC_API FMythicOwner FindOwner(const UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Site);

    /** True when it belongs to the user, their companions or their side. */
    MYTHIC_API bool IsShared(const UMythicLivingWorldSubsystem &Living, const FMythicOwner &Owner, const FMythicEntityId &User, FMythicFactionId Side);
    MYTHIC_API bool IsTheft(const UMythicLivingWorldSubsystem &Living, const FMythicOwner &Owner, const FMythicEntityId &User);

    /** The mark that goods carry after User moves them from one place to another. */
    MYTHIC_API FGameplayTag FindStolenMark(const UMythicLivingWorldSubsystem &Living, const FMythicOwner &From, const FMythicOwner &To,
                                           const FMythicEntityId &User, const FGameplayTag &Before);

    /** Submits the act of taking when it is theft. Witnesses must see Place, so keep it clear of the ground. Acts with the
     * same Incident are charged once. */
    MYTHIC_API bool ReportTheft(UWorld &World, const FMythicEntityId &Thief, const FMythicOwner &Owner, const FVector &Place,
                                const FMythicEntityId &Subject, AActor *Actor = nullptr, const FGuid &Incident = FGuid());
    MYTHIC_API bool ReportTheft(UWorld &World, const FMythicEntityId &Thief, const FMythicEntityId &Site);
}

UCLASS(ClassGroup = (Mythic), meta = (BlueprintSpawnableComponent))
class MYTHIC_API UMythicOwnershipComponent : public UActorComponent {
    GENERATED_BODY()

public:
    UMythicOwnershipComponent();

    /** Whose property this actor is. An actor without an owner can be used by everybody. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ownership")
    FMythicOwnership Ownership;

    /** SERVER: who owns it now. */
    FMythicOwner FindOwner() const;

    /** SERVER: reports the theft of this actor by Instigator. False when it was theirs to take. */
    UFUNCTION(BlueprintCallable, Category = "Ownership")
    bool TrySubmitTheft(AActor *Instigator);

private:
    /** An object's origin rests on the ground, where the terrain hides it from every witness. */
    FVector FindPlace() const;
};
