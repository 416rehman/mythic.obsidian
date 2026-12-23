#pragma once

#include "Abilities/GameplayAbilityTypes.h"
#include "Components/ActorComponent.h"
#include "MythicEventComponent.generated.h"

class UMythicCombatComponent;

/**
 * What happens to a player, such as a hit, a kill or a purchase, told to the runes, talents, quests and menus that wait
 * for it. Each side hears only its own events: nothing here is sent over the network.
 */
UCLASS()
class MYTHIC_API UMythicEventComponent : public UActorComponent {
    GENERATED_BODY()

public:
    static UMythicEventComponent *Find(const UMythicCombatComponent *Character);
    static UMythicEventComponent &Get(const UMythicCombatComponent &Character);

    /**
     * Tell a player's runes, talents, quests and menus that something happened to them. They hear it on this machine only.
     * Event Tag decides who listens, and it replaces the tag inside Payload. Does nothing when Actor is not a player.
     */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Events", meta = (DisplayName = "Send Player Event"))
    static void SendToActor(AActor *Actor, FGameplayTag EventTag, FGameplayEventData Payload);

    /** Add or remove a listener. It hears this exact event, not the events below it. */
    static FGameplayEventMulticastDelegate &On(UMythicCombatComponent &Character, const FGameplayTag &Event);

    /** Tell everyone who listens. */
    static void Send(UMythicCombatComponent &Character, const FGameplayEventData &Event);

    /** False when an event would reach nobody, so its data need not be gathered. */
    static bool IsHeard(const UMythicCombatComponent &Character, const FGameplayTag &Event);

    virtual void OnRegister() override;

private:
    void Tell(const FGameplayTag &Event, const FGameplayEventData *Data) const;

    /** Shared, because a listener can add another one and move the map while an event is told. */
    TMap<FGameplayTag, TSharedPtr<FGameplayEventMulticastDelegate>> Listeners;
};
