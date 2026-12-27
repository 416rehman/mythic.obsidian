
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "MythicSocialVerbs.generated.h"

struct FMythicPersonalityFragment;
struct FMythicEntityId;
enum class EMythicStance : uint8;
class AMythicPlayerState;

UENUM(BlueprintType)
enum class EMythicSocialVerb : uint8 {
    Greet = 0 UMETA(DisplayName = "Greet"),
    Compliment UMETA(DisplayName = "Compliment"),
    Provoke UMETA(DisplayName = "Provoke"),
    Bully UMETA(DisplayName = "Bully"),
    Threaten UMETA(DisplayName = "Threaten"),

    COUNT UMETA(Hidden)
};

UENUM(BlueprintType)
enum class EMythicSocialReaction : uint8 {
    Warm = 0 UMETA(DisplayName = "Warm"),
    Neutral UMETA(DisplayName = "Neutral"),
    Cold UMETA(DisplayName = "Cold"),
    Intimidated UMETA(DisplayName = "Intimidated"),
    Angered UMETA(DisplayName = "Angered"),
    CallGuards UMETA(DisplayName = "CallGuards"),

    COUNT UMETA(Hidden)
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicSocialApproach {
    GENERATED_BODY()

    /** How the speaker addresses the other person. Each approach can appear once in Talk. */
    UPROPERTY(EditAnywhere, Category = "Conversation")
    EMythicSocialVerb Verb = EMythicSocialVerb::Greet;

    /** The line a player can choose when talking to a person. */
    UPROPERTY(EditAnywhere, Category = "Conversation")
    FText Label;

    /** The act that the listener's faction remembers when its standing changes. */
    UPROPERTY(EditAnywhere, Category = "Conversation", meta = (Categories = "LivingWorld.Action"))
    FGameplayTag Act;

    /** Standing points gained or lost with the listener's faction. More negative values increase the cost of provoking someone. */
    UPROPERTY(EditAnywhere, Category = "Conversation")
    float StandingChange = 0.f;

    /** Willingness to fight from zero to one before this provocation causes an attack. Raise to make retaliation less likely. */
    UPROPERTY(EditAnywhere, Category = "Conversation", meta = (ClampMin = "0", ClampMax = "1"))
    float RetaliationThreshold = 0.f;
};

USTRUCT(BlueprintType)
struct FMythicSocialReactionResult {
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Social")
    EMythicSocialReaction Reaction = EMythicSocialReaction::Neutral;

    UPROPERTY(BlueprintReadOnly, Category = "Social")
    float StandingDelta = 0.0f;

    UPROPERTY(BlueprintReadOnly, Category = "Social")
    bool bSetHostile = false;

    UPROPERTY(BlueprintReadOnly, Category = "Social")
    bool bAlertGuards = false;
};

UCLASS()
class MYTHIC_API UMythicSocialVerbLibrary : public UBlueprintFunctionLibrary {
    GENERATED_BODY()

public:
    static bool Respond(AMythicPlayerState &Player, const FMythicEntityId &Speaker, EMythicSocialVerb Verb,
                        FMythicSocialReactionResult &Result);

    static FMythicSocialReactionResult ResolveReaction(
        EMythicSocialVerb V,
        const FMythicPersonalityFragment &P,
        EMythicStance Stance);

    UFUNCTION(BlueprintPure, Category = "Mythic|Social")
    static FText DefaultBarkFor(EMythicSocialVerb V, EMythicSocialReaction Reaction);
};
