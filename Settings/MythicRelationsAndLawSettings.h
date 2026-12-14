#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/Factions/MythicKindRelations.h"
#include "World/LivingWorld/Crime/MythicFactionLawTypes.h"
#include "MythicRelationsAndLawSettings.generated.h"

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicWitnessCategoryMoralOffset {
    GENERATED_BODY()

    /** LivingWorld action category that triggers this moral shift for witnesses. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Witness")
    EMythicActionCategory Category = EMythicActionCategory::Melee;

    /** Moral axis adjusted when a bystander witnesses an action in Category. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Witness")
    EMythicMoralAxis Axis = EMythicMoralAxis::Violence;

    /** Signed shift added to the action's moral signature axis before evaluating faction severity, from -2 to 2. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Witness", meta = (ClampMin = "-2.0", ClampMax = "2.0"))
    float Offset = 0.0f;
};

UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Mythic Relations and Law"))
class MYTHIC_API UMythicRelationsAndLawSettings : public UDeveloperSettings {
    GENERATED_BODY()

public:
    static const UMythicRelationsAndLawSettings &Get() { return *GetDefault<UMythicRelationsAndLawSettings>(); }
    virtual FName GetCategoryName() const override { return FName("Game"); }

    /** Directed kind rules. Add an exact pair for a narrower response or use a parent to cover its descendants. The deepest combined match wins. Ties are invalid. */
    UPROPERTY(Config, EditAnywhere, Category = "Kind Relations", meta = (TitleProperty = "{Observer} to {Target}"))
    TArray<FMythicKindRule> KindRules;

    /** Ordered verdicts for each faction and action. The first matching row wins within each authority. Move specific permissions above general crimes to exempt those acts from charges. */
    UPROPERTY(Config, EditAnywhere, Category = "Faction Law", meta = (TitleProperty = "Action"))
    TArray<FMythicFactionLawRule> FactionLawRules;

    /** Moral signature offsets applied by witnesses per action category before scoring faction disapproval or crime severity. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Witness", meta = (TitleProperty = "Category"))
    TArray<FMythicWitnessCategoryMoralOffset> WitnessActionCategoryOffsets;

    /** Active service orders across all players in one server world, at least one. Raise to enlist more players at once or lower to restrict new orders until earlier ones expire. */
    UPROPERTY(Config, EditAnywhere, Category = "Authorizations", meta = (ClampMin = "1"))
    int32 MaxActiveServiceOrders;

    /** Active mission exemptions across all players in one server world, at least one per permitted action and scope. Raise for more simultaneous quests or lower to bound law storage. A quest must fit in full. */
    UPROPERTY(Config, EditAnywhere, Category = "Authorizations", meta = (ClampMin = "1"))
    int32 MaxMissionExemptions;

    bool CanIssueServiceOrder(int32 Active) const { return Active >= 0 && Active < MaxActiveServiceOrders; }

    bool CanGrantMissionActions(int32 Active, int32 Requested) const {
        return Active >= 0 && Requested >= 0
            && (Requested == 0 || (Active <= MaxMissionExemptions && Requested <= MaxMissionExemptions - Active));
    }

    uint32 GetRuleRevision() const { return RuleRevision; }
    virtual void PostReloadConfig(FProperty *PropertyThatWasLoaded) override;
#if WITH_EDITOR
    virtual void PostEditChangeProperty(FPropertyChangedEvent &Event) override;
#endif

private:
    // Open incidents compare this alongside their other facts. No rule scan is needed on a repeated hit.
    uint32 RuleRevision = 0;
};
