#pragma once

#include "AI/Cognition/MythicErrandPlan.h"
#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Mass/EntityHandle.h"
#include "World/Entity/MythicEntityId.h"

class FMythicParticipant;
class FMythicWorthRules;
class UMythicLivingWorldSubsystem;
struct FMassEntityManager;
struct FMassEntityView;
struct FMythicNpcAgentFragment;

/**
 * NPCs that set out to do something in the world, from the choice to the last step. Every action that players can take is a
 * candidate, and what it is worth to the NPC decides. The game thread owns this, and nothing in it is saved.
 */
class FMythicErrands {
public:
    explicit FMythicErrands(UMythicLivingWorldSubsystem& InLiving) : Living(InLiving) {}

    /** Moves everybody on an errand along. Call once a frame, before the first Consider. */
    void Advance(FMassEntityManager& Manager, double Now);
    /** Lets an NPC in front of a closed door open it, or remember that it is locked. */
    void TryDoor(FMassEntityManager& Manager, const FMythicEntityId& Id, const FVector& Door, double Now);
    /** Lets an NPC that has just decided eat, use what it carries, or set out for something better than its intention. */
    void Consider(FMassEntityManager& Manager, FMassEntityHandle Entity, const FMythicEntityId& Id, double Now);
    void Reset(FMassEntityManager& Manager);

    int32 Num() const { return Errands.Num(); }
    /** What the NPC needs for the errands that come after this one. */
    TConstArrayView<FMythicWant> FindWants(const FMythicEntityId& Id) const;
    /** What the NPC is doing and what for, for a debugging view. Empty without an errand. */
    FString Describe(const FMythicEntityId& Id) const;
    /** Everything the NPC could go and do now with what it is worth, the best first, for tuning. */
    TArray<FString> Explain(const FMassEntityManager& Manager, FMassEntityHandle Entity, const FMythicEntityId& Id, double Now) const;

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend struct FMythicErrandTestAccess;
#endif
    struct FErrand {
        FMassEntityHandle Entity;
        FMythicEntityId Subject;
        FGameplayTag Action;
        FMythicActionChoice Choice;
        uint32 Revision = 0;
        float Reach = 0.f;
        float Utility = 0.f;
        float Seconds = 0.f;
        int32 RoundsLeft = 1;
        /** Where the NPC roamed before, so it goes back there. */
        FVector Anchor = FVector::ZeroVector;
        /** Where the routine was going, so it goes on afterwards. */
        TOptional<FVector> Onward;
        double GiveUpAt = 0.;
        /** What comes after this errand, from the next action to the goal. */
        TArray<FString> Purpose;
        TArray<FMythicWant> Wants;
        /** What would open the locked door that stands in the way. */
        TArray<FMythicNeededGoods, TInlineAllocator<1>> Key;
        /** True once the NPC works at the subject, or keeps a place there. */
        bool bInPlace = false;
        /** True once the NPC began something there that is ready after a while. */
        bool bOrdered = false;
        /** True for a dash in the middle of a fight. */
        bool bUrgent = false;
    };
    struct FAvoided {
        FMythicEntityId Subject;
        double Until = 0.;
        /** With one of these the NPC can try again at once. */
        TArray<FMythicNeededGoods, TInlineAllocator<1>> Key;
        float Worth = 0.f;
    };
    enum class EStep : uint8 { Goes, Done, Fails };

    EStep Step(FMassEntityManager& Manager, const FMythicEntityId& Id, FErrand& Errand, double Now);
    /** Does the next round at the subject. */
    EStep Work(FMassEntityManager& Manager, const FMythicEntityId& Id, FErrand& Errand, double Now);
    void End(FMassEntityManager& Manager, const FMythicEntityId& Id, const FErrand& Errand);
    /** People eat where they sleep as long as their faction has food. The World Simulation already counts what they eat. */
    bool EatAtHome(FMassEntityManager& Manager, const FMassEntityView& View, const FMythicEntityId& Id, double Now);
    /** Residents leave what their settlement is short of where they live or work. */
    void HandIn(const FMassEntityView& View, const FMythicEntityId& Id, const FMythicWorthRules& Rules, const TArray<FMythicWant>& Kept);
    bool UseCarried(FMassEntityManager& Manager, FMassEntityHandle Entity, const FMythicEntityId& Id, const FMythicWorthRules& Rules);
    TArray<FMythicOpportunity> LookAround(const FMassEntityManager& Manager, const FMassEntityView& View, const FMythicParticipant& User,
        const FMythicWorthRules& Rules, double Now) const;
    /** The mount that brings the NPC to Place sooner than its own legs, or null. */
    static const FMythicOpportunity* FindMount(TConstArrayView<FMythicOpportunity> Found, const FMassEntityView& View, const FVector& From,
        const FVector& Place);
    /** Sends the NPC to Row. False when somebody else is quicker. */
    bool Begin(const FMassEntityView& View, const FMythicParticipant& User, const FMythicOpportunity& Row, FErrand Errand, double Now);
    /** Kept receives what the NPC should hold on to for later. */
    bool SetOut(const FMassEntityManager& Manager, const FMassEntityView& View, const FMythicParticipant& User, const FMythicWorthRules& Rules,
        float Bar, double Now, TArray<FMythicWant>& Kept);
    bool IsAvoided(const FMythicParticipant& User, const FMythicEntityId& Subject, double Now) const;
    void Avoid(const FMythicEntityId& Id, const FErrand& Errand, double Now);

    UMythicLivingWorldSubsystem& Living;
    TMap<FMythicEntityId, FErrand> Errands;
    /** What refused an NPC or could not be reached. */
    TMap<FMythicEntityId, TArray<FAvoided>> Avoided;
    int32 SearchesLeft = 0;
};
