#pragma once

#include "Abilities/GameplayAbilityTypes.h"
#include "Components/ActorComponent.h"
#include "MythicEventComponent.generated.h"

class UAbilitySystemComponent;
class UMythicAbilitySystemComponent;

/**
 * What happens to a player, such as a hit, a kill or a purchase, told to the runes, talents, quests and menus that wait
 * for it. Each side hears only its own events: nothing here is sent over the network.
 */
UCLASS()
class MYTHIC_API UMythicEventComponent : public UActorComponent {
    GENERATED_BODY()

public:
    static UMythicEventComponent *Find(const UAbilitySystemComponent *Character);

    /** Add or remove a listener. It hears this exact event, not the events below it. */
    static FGameplayEventMulticastDelegate &On(UAbilitySystemComponent &Character, const FGameplayTag &Event);

    /** Tell everyone who listens. Returns how many abilities the engine started because of it. */
    static int32 Send(UAbilitySystemComponent &Character, const FGameplayEventData &Event);

    /** False when an event would reach nobody, so its data need not be gathered. */
    static bool IsHeard(const UAbilitySystemComponent &Character, const FGameplayTag &Event);

    virtual void OnRegister() override;

private:
    friend class UMythicAbilitySystemComponent;

    void Tell(const FGameplayTag &Event, const FGameplayEventData *Data) const;

    /** Shared, because a listener can add another one and move the map while an event is told. */
    TMap<FGameplayTag, TSharedPtr<FGameplayEventMulticastDelegate>> Listeners;
};
