#pragma once

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "CoreMinimal.h"
#include "GameplayAbilitySpecHandle.h"
#include "GameplayTagContainer.h"
#include "Mass/EntityHandle.h"
#include "World/Entity/MythicEntityId.h"
#include "World/Entity/MythicEntityPresentationTypes.h"

class AMythicCharacter;
class AMythicCorpse;
struct FGameplayEventData;
class UMythicLivingWorldSubsystem;

struct FMythicHordeProbe {
    int32 PerPlayer = 0;
    int32 Seed = 0;
    FGameplayTag Kind;
    bool bCounter = false;
    bool bSustainAttackers = false;
    bool bSeparate = false;

    bool IsEngaged() const { return PeakEngaged > 0; }
    void WarmUp(const AMythicCharacter& Player);
    bool Spawn(UWorld& World, TConstArrayView<APlayerController*> Players);
    void NoteDamage(FMassEntityHandle Entity) { if (bSustainAttackers) Injured.Add(Entity); }
    void RefillInjured();
    bool Sample(bool bMeasuring);
    void Observe(UWorld& World);
    void Report() const;
    void OnCounter(const FGameplayEventData* Event);
    bool Finish(double Now);

private:
    struct FGroup {
        TWeakObjectPtr<AMythicCharacter> Player;
        FMythicEntityId Target;
        TSet<FMassEntityHandle> Attackers;
        TMap<FMassEntityHandle, double> PendingUntil;
        int32 PlayerId = 0;
        int32 Heals = 0;
        int32 AttackerHeals = 0;
        bool KeepAlive();
    };
    struct FDrawSpan {
        int32 First;
        int32 Last;
    };
    TWeakObjectPtr<UWorld> Game;
    TSet<FMassEntityHandle> Injured;
    TArray<FGroup> Groups;
    int32 WarmupHeals = 0;
    double OrderAt = 0.;
    double FinishBy = 0.;
    double NextContact = 0.;
    float AttackCycle = 0.f;
    FGameplayAbilitySpecHandle Attack;
    TMap<FMythicEntityId, int32> Contacts;

    TMap<FMythicEntityPresentationInstance, TArray<FDrawSpan, TInlineAllocator<1>>> Draws;
    int32 SampleIndex = 0;
    TSet<FMythicEntityPresentationInstance> Swings;
    TSet<FMythicEntityPresentationInstance> Reactions;
    TSet<FMythicEntityPresentationInstance> Deaths;
    TSet<FMythicEntityPresentationInstance> PlayedSwings;
    TSet<FMythicEntityPresentationInstance> PlayedHits;
    TWeakObjectPtr<AMythicCorpse> OpenedCorpse;
    bool bAdvancing = false;
    int32 LootButtons = 0;
    int32 PeakEngaged = 0;
    int32 PeakMoving = 0;
    int32 PeakSlots = 0;
    uint64 Poses = 0;
    int32 PeakInstances = 0;
    float EventRetentionSeconds = 0.f;
    double LootVisibleUntil = 0.;

    bool Place(UWorld& World, UMythicLivingWorldSubsystem& Living, TConstArrayView<APlayerController*> Players,
               TArray<FVector>& Sites);
    void RenewOrders(double Now);
    bool ResolveCounter();
};
#endif
