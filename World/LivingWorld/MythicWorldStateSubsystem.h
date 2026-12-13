
#pragma once

#include "CoreMinimal.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "GameplayTagContainer.h"
#include "MythicWorldStateSubsystem.generated.h"

UCLASS()
class MYTHIC_API UMythicWorldStateSubsystem : public UMythicAuthorityWorldSubsystem {
    GENERATED_BODY()

public:
    void ServerSetFlag(FGameplayTag Flag);

    void ServerClearFlag(FGameplayTag Flag);

    bool HasFlag(FGameplayTag Flag) const { return WorldFlags.HasTag(Flag); }

    const FGameplayTagContainer &GetWorldFlags() const { return WorldFlags; }

private:
    FGameplayTagContainer WorldFlags;
};
