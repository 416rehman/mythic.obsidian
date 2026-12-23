#include "GAS/MythicEventComponent.h"

#include "GAS/MythicAbilitySystemComponent.h"

void UMythicEventComponent::OnRegister() {
    Super::OnRegister();
    if (auto *System = GetOwner()->FindComponentByClass<UMythicAbilitySystemComponent>()) System->CharacterEvents = this;
}

UMythicEventComponent *UMythicEventComponent::Find(const UAbilitySystemComponent *Character) {
    const auto *Abilities = Cast<UMythicAbilitySystemComponent>(Character);
    return Abilities ? Abilities->CharacterEvents : nullptr;
}

FGameplayEventMulticastDelegate &UMythicEventComponent::On(UAbilitySystemComponent &Character, const FGameplayTag &Event) {
    auto *Component = Find(&Character);
    if (!Component) return Character.GenericGameplayEventCallbacks.FindOrAdd(Event);
    auto &Entry = Component->Listeners.FindOrAdd(Event);
    if (!Entry) Entry = MakeShared<FGameplayEventMulticastDelegate>();
    return *Entry;
}

int32 UMythicEventComponent::Send(UAbilitySystemComponent &Character, const FGameplayEventData &Event) {
    // The ability component starts the abilities that wait for this event, then hands it back to Tell.
    return Character.HandleGameplayEvent(Event.EventTag, &Event);
}

bool UMythicEventComponent::IsHeard(const UAbilitySystemComponent &Character, const FGameplayTag &Event) {
    if (const auto *Component = Find(&Character)) {
        const auto *Entry = Component->Listeners.Find(Event);
        if (Entry && (*Entry)->IsBound()) return true;
    }
    return UMythicAbilitySystemComponent::ObservesEvent(Character, Event);
}

void UMythicEventComponent::Tell(const FGameplayTag &Event, const FGameplayEventData *Data) const {
    const auto *Entry = Listeners.Find(Event);
    if (!Entry) return;
    const auto Kept = *Entry;
    Kept->Broadcast(Data);
}
