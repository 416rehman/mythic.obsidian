#pragma once

#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "MassAbilities/Timeline.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "World/Influence/MythicInfluence.h"
#include "MythicInfluenceSubsystem.generated.h"

class AMythicPlayerState;
class ULocalLightComponent;
class UMythicInfluenceSourceComponent;
struct FMythicPropLayout;
struct FMythicPropSpot;

/** Every influence in the loaded part of the world, and what it does to the people inside it. */
UCLASS()
class MYTHIC_API UMythicInfluenceSubsystem final : public UMythicAuthorityWorldSubsystem {
    GENERATED_BODY()

public:
    /** Null on a client. */
    static UMythicInfluenceSubsystem* Find(const UWorld* World);
    /** All influences as they are now, or none on a client. The answer never changes, so any thread can keep it.
     * Other threads may ask once the game thread has asked in the same step and waits for them. */
    static TSharedRef<const FMythicInfluenceField> Read(const UWorld& World);
    /** The place where a lamp lets others see people, which is a little smaller than what it lights. Incomplete for a lamp that is off. */
    static FMythicInfluence MakeLight(const ULocalLightComponent& Light);

    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void Deinitialize() override;

    /** DayTimes has one bit for each time of day when it works. Zero when the influence is incomplete. */
    uint64 Add(const FMythicInfluence& Influence, const FVector& Place, uint8 DayTimes = MAX_uint8);
    /** An influence that ends by itself after this many world seconds. */
    uint64 AddFor(const FMythicInfluence& Influence, const FVector& Place, double Seconds);
    void AddSource(const UMythicInfluenceSourceComponent& Source, const FVector& Place, TArray<uint64>& Ids);
    /** The lights and influences of a prop that stands at Pose. */
    void AddProp(const FMythicPropLayout& Layout, const FTransform& Pose, TArray<uint64>& Ids);
    void Move(uint64 Id, const FVector& Place);
    void Remove(uint64 Id);
    /** Removes them all and empties the list. */
    void Remove(TArray<uint64>& Ids);

    /** Builds up statuses in whoever stands in a harmful influence. The strongest one counts. */
    void Expose();
    /** Gives players the tags and effects of the influences around them, and takes back those they left. */
    void TouchPlayers();

private:
    struct FArea : FMythicInfluenceField::FArea {
        FGameplayTag Tag;
        uint8 DayTimes = MAX_uint8;
    };

    struct FTouch {
        FGameplayTag Tag;
        int32 Stacks = 0;
        UE::MassAbilities::FEffectHandle Effect;
    };

    /** What a player spreads and what they hold. */
    struct FVisitor {
        TArray<uint64> Around;
        TArray<FTouch> Touches;
    };

    void AddLevel(ULevel* Level, UWorld* World);
    void RemoveLevel(ULevel* Level, UWorld* World);
    TSharedRef<const FMythicInfluenceField> Publish();
    const FMythicInfluenceRule* FindRule(FGameplayTag Tag) const;
    void Touch(AMythicPlayerState& Player, const FMythicInfluenceField& Field, const FMythicInfluenceRule& Rule, FVisitor& Visitor);
    void Hold(AMythicPlayerState& Player, const FMythicInfluenceRule& Rule, FTouch& Touch, int32 Stacks);
    /** Starts the passes that have something to do. */
    void Wake();

    TMap<uint64, FArea> Areas;
    TMap<TWeakObjectPtr<ULevel>, TArray<uint64>> Placed;
    TMap<TWeakObjectPtr<AMythicPlayerState>, FVisitor> Visitors;
    TSharedPtr<const FMythicInfluenceField> Field;
    /** Tags whose areas changed since the last reading. */
    TSet<FGameplayTag> Changed;
    /** The time of day that the last reading was made for. */
    int32 FieldPhase = INDEX_NONE;
    uint64 LastId = 0;
    uint64 ExposureCadence = 0;
    uint64 PlayerCadence = 0;
};
