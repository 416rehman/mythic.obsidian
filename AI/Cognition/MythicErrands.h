#pragma once

#include "AI/Cognition/MythicErrandPlan.h"
#include "Containers/RingBuffer.h"
#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Mass/EntityHandle.h"
#include "World/Entity/MythicEntityId.h"
#include "World/LivingWorld/Senses/MythicSightLines.h"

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
    /** Lets an NPC that has just decided eat, use what it carries, or wait for its turn to look for something better than its intention. */
    void Consider(FMassEntityManager& Manager, FMassEntityHandle Entity, const FMythicEntityId& Id, double Now);
    /** Lets those whose turn it is look around and set out, in the time that the fights of this frame leave. */
    void LookAround(FMassEntityManager& Manager, double Now, double FightSeconds = 0.);
    /** From world time At on, lets an NPC decide what to do about something that happened to it or in front of it, even on a post. */
    void LookInto(FMassEntityHandle Entity, const FMythicEntityId& Id, double At);
    /** Sends somebody without a mind to a body that it can eat from. False when it has something else to do. */
    bool FollowScent(FMassEntityManager& Manager, FMassEntityHandle Entity, const FMythicEntityId& Id, const FMythicEntityId& Body,
        const FVector& Place, double Now);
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
        float Waits = 0.f;
        int32 RoundsLeft = 1;
        /** Where the NPC remembers the subject. Unset once it is there and has seen that nothing changed. */
        TOptional<FVector> Spot;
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
    /** Acts means that the NPC is where it wanted to be and starts on the next round. */
    enum class EStep : uint8 { Goes, Acts, Done, Fails };
    /** Something that an NPC looks at during a search. */
    struct FSubject {
        FMythicEntityId Id;
        FVector Anchor = FVector::ZeroVector;
        /** Set for somebody who can walk away before the search gets to them. */
        FMassEntityHandle Person;
        /** True for something that has a fixed place, so that people know about it. */
        bool bStands = false;
        /** True for something that the NPC remembers. */
        bool bRemembered = false;
        /** Its sight line in the search. Unset for something too far away to see. */
        int32 Line = INDEX_NONE;
    };
    /** An NPC that waits for its turn to search, or is in the middle of it. */
    struct FSearch {
        FMassEntityHandle Entity;
        FMythicEntityId Id;
        /** True for a look at nothing but signs, bodies and the people whom something is about. */
        bool bGlance = false;
        TArray<FSubject> Subjects;
        FMythicSightLines Lines;
        int32 Next = 0;
        TArray<FMythicOpportunity> Found;
    };
    /** An NPC that noticed something and watches before it decides. */
    struct FGlance {
        FMassEntityHandle Entity;
        double At = 0.;
    };
    /** What an NPC knows about itself while it looks around. */
    struct FSeeker;

    /** Sees how far the NPC has come. */
    EStep Step(FMassEntityManager& Manager, const FMythicEntityId& Id, const FErrand& Errand, double Now);
    /** Looks whether something remembered is still as it was. The NPC forgets about it when it is not. */
    bool FindAgain(const FMythicEntityId& Id, FErrand& Errand);
    /** Does the next round at the subject. */
    EStep Work(FMassEntityManager& Manager, const FMythicEntityId& Id, FErrand& Errand, double Now);
    void End(FMassEntityManager& Manager, const FMythicEntityId& Id, const FErrand& Errand);
    /** Gives up what the NPC is doing for something better. */
    void Drop(FMassEntityManager& Manager, const FMythicEntityId& Id);
    /** What something else has to be worth before the NPC leaves Errand for it. */
    static float FindResolve(const FErrand& Errand);
    /** People eat where they sleep as long as their faction has food. The World Simulation already counts what they eat. */
    bool EatAtHome(FMassEntityManager& Manager, const FMassEntityView& View, const FMythicEntityId& Id, double Now);
    /** Residents leave what their settlement is short of where they live or work. */
    void HandIn(const FMassEntityView& View, const FMythicEntityId& Id, const FMythicWorthRules& Rules, const TArray<FMythicWant>& Kept);
    bool UseCarried(FMassEntityManager& Manager, FMassEntityHandle Entity, const FMythicEntityId& Id, const FMythicWorthRules& Rules);
    TArray<FSubject> FindSubjects(const FMassEntityManager& Manager, const FSeeker& Self, bool bGlance) const;
    /** The people whom something is about: an opponent, somebody at its mercy, and everybody in a crime that it knows of. */
    TArray<FSubject> FindConcerned(const FSeeker& Self) const;
    /** Where a subject is now. Unset for somebody who left. */
    static TOptional<FVector> FindAnchor(const FMassEntityManager& Manager, const FSubject& Subject);
    /** The point that must be in view to see a subject. Unset for one that is too far away. */
    TOptional<FVector> FindAim(const FMassEntityManager& Manager, const FSeeker& Self, const FSubject& Subject) const;
    /** Lists what there is to look at and asks what is in view. With bAtOnce the answers do not take until the next frame. */
    void BeginSearch(const FMassEntityManager& Manager, const FSeeker& Self, FSearch& Search, bool bAtOnce = false) const;
    /** Adds what the NPC could do with a subject of its search to what it found. */
    void LookAt(const FMassEntityManager& Manager, const FSubject& Subject, FSeeker& Self, FSearch& Search) const;
    /** Adds what the NPC remembers of Subject, which is out of its sight. */
    void Recall(const FSubject& Subject, FSeeker& Self, TArray<FMythicOpportunity>& Found) const;
    void AddPrey(const FMassEntityView& Person, const FSubject& Subject, FSeeker& Self, TArray<FMythicOpportunity>& Found) const;
    /** What lies behind a locked door is out of reach until somebody finds the key. */
    void AddLocked(const FSeeker& Self, TArray<FMythicOpportunity>& Found) const;
    /** Looks at what is left and sets out for the best of it. False when StopAt, in the seconds of FPlatformTime, comes first. */
    bool FinishSearch(FMassEntityManager& Manager, FSearch& Search, FSeeker& Self, double StopAt);
    /** The mount that brings the NPC to Place sooner than its own legs, or null. */
    static const FMythicOpportunity* FindMount(TConstArrayView<FMythicOpportunity> Found, const FMassEntityView& View, const FVector& From,
        const FVector& Place);
    /** Sends the NPC to Row. False when somebody else is quicker. */
    bool Begin(const FMassEntityView& View, const FMythicParticipant& User, const FMythicOpportunity& Row, FErrand Errand, double Now);
    /** Sends the NPC to the best of what it found. Kept receives what it should hold on to for later. */
    bool SetOut(FMassEntityManager& Manager, const FSeeker& Self, TConstArrayView<FMythicOpportunity> Found, float Bar, TArray<FMythicWant>& Kept);
    bool IsAvoided(const FMythicParticipant& User, const FMythicEntityId& Subject, double Now) const;
    void Avoid(const FMythicEntityId& Id, const FErrand& Errand, double Now);

    UMythicLivingWorldSubsystem& Living;
    TMap<FMythicEntityId, FErrand> Errands;
    /** What refused an NPC or could not be reached. */
    TMap<FMythicEntityId, TArray<FAvoided>> Avoided;
    TRingBuffer<FSearch> Searches;
    /** Those that wait for their sight lines or for time to look at the rest. */
    TRingBuffer<FSearch> Begun;
    TMap<FMythicEntityId, FGlance> Glances;
    /** True when fights took all the time of the last update. */
    bool bWaited = false;
};
