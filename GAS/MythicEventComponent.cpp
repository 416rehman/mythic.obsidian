#include "GAS/MythicEventComponent.h"

#include "GAS/MythicCombatComponent.h"

void UMythicEventComponent::OnRegister() {
    Super::OnRegister();
    if (auto *System = GetOwner()->FindComponentByClass<UMythicCombatComponent>()) System->CharacterEvents = this;
}

UMythicEventComponent *UMythicEventComponent::Find(const UMythicCombatComponent *Character) {
    return Character ? Character->CharacterEvents : nullptr;
}

UMythicEventComponent &UMythicEventComponent::Get(const UMythicCombatComponent &Character) {
    checkf(Character.CharacterEvents, TEXT("%s needs an event component beside its combat component"), *GetNameSafe(Character.GetOwner()));
    return *Character.CharacterEvents;
}

void UMythicEventComponent::SendToActor(AActor *Actor, FGameplayTag EventTag, FGameplayEventData Payload) {
    if (auto *Character = UMythicCombatComponent::Find(Actor)) {
        Payload.EventTag = EventTag;
        Send(*Character, Payload);
    }
}

FGameplayEventMulticastDelegate &UMythicEventComponent::On(UMythicCombatComponent &Character, const FGameplayTag &Event) {
    auto &Entry = Get(Character).Listeners.FindOrAdd(Event);
    if (!Entry) Entry = MakeShared<FGameplayEventMulticastDelegate>();
    return *Entry;
}

void UMythicEventComponent::Send(UMythicCombatComponent &Character, const FGameplayEventData &Event) {
    Get(Character).Tell(Event.EventTag, &Event);
}

bool UMythicEventComponent::IsHeard(const UMythicCombatComponent &Character, const FGameplayTag &Event) {
    const auto *Entry = Get(Character).Listeners.Find(Event);
    return Entry && (*Entry)->IsBound();
}

void UMythicEventComponent::Tell(const FGameplayTag &Event, const FGameplayEventData *Data) const {
    const auto *Entry = Listeners.Find(Event);
    if (!Entry) return;
    const auto Kept = *Entry;
    Kept->Broadcast(Data);
}
