#pragma once
#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "World/Entity/MythicEntityId.h"

struct FMythicDeathRecord;
enum class EMythicLootCreditSource : uint8 { Other, EnemyKill, Harvest, Quest, Chest };

struct MYTHIC_API FMythicLootCreditContext {
    FGuid Receipt;
    FMythicEntityId VictimId;
    FVector Location = FVector::ZeroVector;
    TWeakObjectPtr<AActor> Victim;
    TWeakObjectPtr<APlayerController> CreditedTo;
    int32 EnemyTier = 0;
    EMythicLootCreditSource Source = EMythicLootCreditSource::Other;
    bool IsGenuineEnemyDeath() const { return bGenuineDeath && Source==EMythicLootCreditSource::EnemyKill && Receipt.IsValid(); }
    bool WasHostile() const { return bHostileAtDeath; }
private:
    friend struct FMythicDeathRecord;
    bool bHostileAtDeath = false;
    bool bGenuineDeath = false;
    static FMythicLootCreditContext FromEnemyDeath(const FMythicEntityId &Id, AActor *Victim, FVector Location,
            APlayerController *Player, int32 Tier, bool bHostile) {
        FMythicLootCreditContext Result;
        Result.Receipt = FGuid::NewGuid();
        Result.VictimId = Id;
        Result.Location = Location;
        Result.Victim = Victim;
        Result.CreditedTo = Player;
        Result.EnemyTier = Tier;
        Result.Source = EMythicLootCreditSource::EnemyKill;
        Result.bGenuineDeath = true;
        Result.bHostileAtDeath = bHostile;
        return Result;
    }
};
