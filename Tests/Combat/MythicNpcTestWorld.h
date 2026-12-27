#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "GAS/Life/MythicCondition.h"
#include "Mass/EntityHandle.h"
#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Death/MythicCorpses.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"

class AMythicCharacter_Player;
class AMythicPlayerController;
class AMythicPlayerState;
class UGameInstance;
class UMythicLivingWorldSubsystem;
class UMythicStatusEffectDefinition;
class UWorld;
enum class EMythicStatusMeter : uint8;
struct FMassEntityManager;

/** A game world with a live NPC population and, on request, one player. */
struct FMythicNpcTestWorld {
    TStrongObjectPtr<UGameInstance> Game;
    UWorld *World = nullptr;
    UMythicLivingWorldSubsystem *Living = nullptr;
    FMassEntityManager *Manager = nullptr;
    TArray<FMassEntityHandle> Entities;

    AMythicPlayerState *Player = nullptr;
    AMythicPlayerController *Controller = nullptr;
    AMythicCharacter_Player *Pawn = nullptr;

    FMythicNpcTestWorld();
    ~FMythicNpcTestWorld();

    bool Open(FAutomationTestBase &Test);

    /** An NPC stored without a body, as if nobody were near. */
    FMassEntityHandle Create(FGameplayTag Role, EMythicEntityIdentityProvenance Provenance = EMythicEntityIdentityProvenance::Runtime,
        FMythicEntityId Existing = {});
    void Activate(FMassEntityHandle Entity, const FVector &Location = FVector::ZeroVector);
    FMassEntityHandle Place(FGameplayTag Role, EMythicEntityIdentityProvenance Provenance = EMythicEntityIdentityProvenance::Runtime,
        const FVector &Location = FVector::ZeroVector);
    /** A wild NPC of this kind. */
    FMassEntityHandle PlaceWild(const TCHAR *Kind, const FVector &Location = FVector::ZeroVector);

    /** A player who can carry and wear items. */
    bool SpawnWearer(FAutomationTestBase &Test);
    bool SpawnPlayer();

    /** Lets skills and swings find NPCs where they stand now. */
    void IndexTargets();
    /** Moves the clock and settles combat only. */
    void AdvanceTo(double Time);
    /** Moves the clock, then ticks the whole world until every scheduled job inside that time has run. */
    void Step(double Seconds);
    /** Walls that were asked for between two frames are looked at in the next one and answer in the one after. */
    static void FinishSightLines(UWorld &World);
    FMythicCondition Read(FMassEntityHandle Entity) const;
    const UMythicCorpses::FRecord *FindCorpse(const FMythicEntityId &Subject) const;
    /** The body of a bandit who died at this place just now, without a killer. */
    FMythicEntityId LayBody(const FVector &Location = FVector::ZeroVector);
    /** Lays this NPC down where it stands. Only the body is left afterwards. */
    FMythicEntityId LayBody(FMassEntityHandle Dying);
    /** Puts the condition of this NPC back the way loading a save does. */
    void ReloadBody(FMassEntityHandle Entity);
    const UMythicStatusEffectDefinition *FindStatus(EMythicStatusMeter Meter) const;
};

/** Opens a world, waits for the item data NPCs need before they can be hit, then runs the exercise. */
bool RunNpcTest(FAutomationTestBase &Test, TFunction<bool(FAutomationTestBase &, FMythicNpcTestWorld &)> Exercise);
#endif
