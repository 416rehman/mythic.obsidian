#include "Player/MythicPlayerParticipant.h"

#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "AI/Mounts/MythicRiddenPawn.h"
#include "Engine/World.h"
#include "GAS/Life/MythicLifeComponent.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicTagComponent.h"
#include "GAS/MythicEffectContext.h"
#include "Itemization/Conversion/MythicCraftingOrder.h"
#include "Itemization/Cooking/MythicCookingRecipe.h"
#include "Itemization/Inventory/Fragments/Passive/DurabilityFragment.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Storage/MythicContainerInventory.h"
#include "Mass/MythicNpcParticipant.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Player/MythicReputationComponent.h"
#include "Player/Proficiency/ProficiencyComponent.h"
#include "Progression/MythicStatLedgerComponent.h"
#include "Rewards/RewardBase.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/LivingWorld/Acquaintance/MythicAcquaintanceComponent.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Spawn/MythicDomesticPopulation.h"
#include "World/Secrets/MythicSecretReveal.h"

TUniquePtr<FMythicParticipant> FMythicParticipant::Find(UWorld& World, const FMythicEntityId& Id) {
    return Id.GetDomain() == EMythicEntityDomain::PlayerCharacter ? FMythicPlayerParticipant::Find(World, Id) : FMythicNpcParticipant::Find(World, Id);
}

FMythicPlayerParticipant::FMythicPlayerParticipant(UWorld& World, const FMythicEntityId& Id, AMythicPlayerController& InPlayer,
    AMythicPlayerState& InState, APawn& InBody) : FMythicParticipant(World, Id), Player(InPlayer), State(InState), Body(InBody) {}

TUniquePtr<FMythicParticipant> FMythicPlayerParticipant::Find(UWorld& World, const FMythicEntityId& Id) {
    const auto* Registry = World.GetSubsystem<UMythicPlayerRegistrySubsystem>();
    auto* Player = Registry ? Registry->GetPlayerControllerForEntity(Id) : nullptr;
    auto* State = Player ? Player->GetPlayerState<AMythicPlayerState>() : nullptr;
    // A rider controls the mount's pawn, so the controller does not lead to the character.
    auto* Body = State ? Cast<APawn>(State->GetCombatComponent()->GetAvatarActor()) : nullptr;
    const auto* Life = UMythicLifeComponent::FindHealthComponent(Body);
    if (!Player || !Life || Life->IsDead() || Life->IsDowned() || UMythicInventoryComponent::IsOwnerMutationFrozen(Player)) return nullptr;
    return TUniquePtr<FMythicParticipant>(new FMythicPlayerParticipant(World, Id, *Player, *State, *Body));
}

FVector FMythicPlayerParticipant::GetLocation() const {
    return Body.GetActorLocation();
}

float FMythicPlayerParticipant::GetHealth() const {
    return UMythicLifeComponent::FindHealthComponent(&Body)->GetHealth();
}

FMythicFactionId FMythicPlayerParticipant::GetFaction() const {
    const auto* Living = GetWorld().GetSubsystem<UMythicLivingWorldSubsystem>();
    return Living ? MythicCurrency::ResolveActorFaction(&Body, Living->GetFactionDatabase()) : FMythicFactionId();
}

int32 FMythicPlayerParticipant::GetLevel(const UProficiencyDefinition* Skill) const {
    return Skill ? UProficiencyComponent::FindLevel(Player, Skill) : 0;
}

int32 FMythicPlayerParticipant::GetCombatLevel() const {
    return Player.GetPlayerLevel();
}

FGameplayTagContainer FMythicPlayerParticipant::GetTraits() const {
    return UMythicTagComponent::Read(Player.GetSchematicsASC());
}

float FMythicPlayerParticipant::GetStanding(FMythicFactionId Side) const {
    return State.GetReputation()->GetStanding(Side);
}

void FMythicPlayerParticipant::VisitCarried(TFunctionRef<bool(const FMythicCarriedStack&)> Visit) const {
    int32 Index = 0;
    for (const auto* Inventory : Player.GetInventoryView()) {
        if (!Inventory) continue;
        for (const auto& Slot : Inventory->GetAllSlots()) {
            const int32 Place = Index++;
            const auto* Item = Slot.SlottedItemInstance.Get();
            if (!Item || UMythicInventoryComponent::IsItemMutationFrozen(Item)) continue;
            auto Stack = FMythicCarriedStack::Of(*Item);
            Stack.Index = Place;
            Stack.bWorn = Slot.AppliesEquipmentEffects();
            if (!Visit(Stack)) return;
        }
    }
}

UMythicItemInstance* FMythicPlayerParticipant::FindItem(int32 Index) const {
    for (const auto* Inventory : Player.GetInventoryView()) {
        if (!Inventory) continue;
        const auto& Slots = Inventory->GetAllSlots();
        if (Slots.IsValidIndex(Index)) return Slots[Index].SlottedItemInstance.Get();
        Index -= Slots.Num();
    }
    return nullptr;
}

UMythicItemInstance* FMythicPlayerParticipant::FindItem(const FMythicCarriedStack& Stack, int32 Count) const {
    auto* Item = FindItem(Stack.Index);
    const bool bHolds = Item && Item->GetItemDefinition() == Stack.Definition && Item->GetStacks() >= Count
        && !UMythicInventoryComponent::IsItemMutationFrozen(Item);
    return bHolds ? Item : nullptr;
}

bool FMythicPlayerParticipant::Consume(const FMythicCarriedStack& Stack, int32 Count) {
    auto* Item = FindItem(Stack, Count);
    if (Item) Item->ConsumeItem(Count);
    return Item != nullptr;
}

UMythicItemInstance* FMythicPlayerParticipant::GiveUp(const FMythicCarriedStack& Stack, int32 Count) {
    auto* Item = FindItem(Stack, Count);
    if (!Item) return nullptr;
    auto* Pack = Item->GetInventoryComponent();
    if (Item->GetStacks() == Count) return Pack->ReleaseFromSlot(Item->GetSlot());
    auto* Part = Item->CloneForStackSplit(&Player, Count);
    if (Part) Pack->ServerRemoveItem(Item, Count);
    return Part;
}

bool FMythicPlayerParticipant::Spend(TFunctionRef<bool(TConstArrayView<UMythicItemInstance*>, TArray<FMythicSpentItem>&)> Choose) {
    TArray<FMythicSpentItem> Spent;
    if (!Choose(FMythicCraftingOrder::FindStacks(Player), Spent)) return false;
    for (const auto& Row : Spent) Row.Item->GetInventoryComponent()->ServerRemoveItem(Row.Item, Row.Count);
    return true;
}

void FMythicPlayerParticipant::WearOut(const FMythicCarriedStack& Tool, int32 Points) {
    const auto* Item = FindItem(Tool, 1);
    auto* Condition = Item ? const_cast<UDurabilityFragment*>(Item->GetFragment<UDurabilityFragment>()) : nullptr;
    if (Condition) Condition->ServerApplyWear(Points);
}

void FMythicPlayerParticipant::Mend(const FMythicCarriedStack& Gear, int32 Points) {
    const auto* Item = FindItem(Gear, 1);
    auto* Condition = Item ? const_cast<UDurabilityFragment*>(Item->GetFragment<UDurabilityFragment>()) : nullptr;
    if (Condition) Condition->ServerRepair(Points);
}

bool FMythicPlayerParticipant::HasRoom(const UItemDefinition& Goods) const {
    return Player.GetInventoryForItemDefinition(&Goods) != nullptr;
}

void FMythicPlayerParticipant::Accept(UMythicItemInstance& Item) {
    if (auto* Pack = Player.GetInventoryForItemDefinition(Item.GetItemDefinition())) Pack->AddItem(&Item, &Player);
}

bool FMythicPlayerParticipant::Pay(const UItemDefinition&, int32 Count) {
    return Player.TryChargeCurrency(Count);
}

void FMythicPlayerParticipant::Earn(UItemDefinition& Coin, int32 Count) {
    Player.GrantCurrencyOfDefinition(&Coin, Count);
}

void FMythicPlayerParticipant::RememberTrade(const FMythicEntityId& Keeper, FMythicFactionId Side) {
    auto* Relations = State.GetAcquaintanceComponent();
    const auto* Living = GetWorld().GetSubsystem<UMythicLivingWorldSubsystem>();
    FMythicFactionData Allegiance;
    if (Relations && Living && Living->GetFactionDatabase()->GetFaction(Side, Allegiance)) {
        Relations->ServerRecordInteraction(Keeper, Allegiance.FactionTag, EMythicNpcInteraction::Traded);
    }
}

void FMythicPlayerParticipant::LearnRecipe(const UMythicCookingRecipe& Recipe) {
    Recipe.GrantDiscovery(&Player);
}

AActor& FMythicPlayerParticipant::GetItemOwner() const {
    return Player;
}

int32 FMythicPlayerParticipant::Keep(UMythicItemInstance& Item, bool bWhole) {
    auto* Definition = Item.GetItemDefinition();
    auto* Pack = Player.GetInventoryForItemDefinition(Definition);
    if (!Pack) return 0;
    const int32 Quantity = Item.GetStacks();
    const int32 Kept = !bWhole ? Pack->AddToAnySlot(&Item) : Pack->TryInsertItemsIntoEmptyCarriedSlots({&Item}) ? Quantity : 0;
    if (Kept > 0) Pack->NotifyOwnerItemAcquired(Definition, Kept);
    return Kept;
}

void FMythicPlayerParticipant::Receive(const FRewardsToGive& Rewards) {
    Rewards.GiveToPack(Player);
}

void FMythicPlayerParticipant::Learn(const UProficiencyDefinition* Skill, float Experience, const FGameplayTagContainer& Work) {
    auto* Skills = Player.GetProficiencyComponent();
    if (!Skills) return;
    if (Skill) Skills->GrantProficiencyXPWithContext(const_cast<UProficiencyDefinition*>(Skill), Experience, Work);
    else Skills->GrantCombatXP(Experience);
}

void FMythicPlayerParticipant::Record(FGameplayTag Stat, int32 Count) {
    if (auto* Ledger = State.GetStatLedgerComponent()) Ledger->RecordStat(Stat, Count);
}

bool FMythicPlayerParticipant::Visit(UMythicContainerInventory& Container) {
    return Player.OpenContainer(Container);
}

bool FMythicPlayerParticipant::CanDiscover(const FMythicSecretDef& Secret) const {
    return FMythicSecretReveal::CanRevealSecret(&Player, Secret);
}

void FMythicPlayerParticipant::Discover(const FMythicSecretDef& Secret, const FVector& Place) {
    FMythicSecretReveal::TryRevealSecret(&Player, Secret, Place);
}

bool FMythicPlayerParticipant::CanRide() const {
    const auto* Rider = Cast<AMythicCharacter_Player>(&Body);
    return Rider && AMythicRiddenPawn::CanRide(*Rider);
}

bool FMythicPlayerParticipant::Ride(FMassEntityHandle Mount, const UMythicNpcKindDefinition& Kind) {
    auto* Living = GetWorld().GetSubsystem<UMythicLivingWorldSubsystem>();
    return Living && Living->GetDomesticPopulation()->Ride(Player, Mount, Kind);
}

bool FMythicPlayerParticipant::TalkTo(const FMythicEntityId& Speaker) {
    auto* Minds = GetWorld().GetSubsystem<UMythicCognitiveBrainSubsystem>();
    return Minds && Minds->TalkToPlayer(Player, Speaker);
}

void FMythicPlayerParticipant::Tell(const FText& News, EMythicNews Manner, const FText& Detail, const FVector* UntilVisit) {
    FMythicHudNotice Notice;
    Notice.Text = News;
    Notice.Detail = Detail;
    if (UntilVisit) {
        Notice.bUntilVisit = true;
        Notice.VisitPoint = *UntilVisit;
    }
    switch (Manner) {
    case EMythicNews::Progress: Notice.Kind = EMythicNoticeKind::Progression; break;
    case EMythicNews::Report: Notice.Kind = EMythicNoticeKind::Status; break;
    case EMythicNews::Trouble: Notice.Kind = EMythicNoticeKind::Warning; break;
    case EMythicNews::Speech: Notice.Kind = EMythicNoticeKind::Dialogue; break;
    }
    Player.ClientRaiseHudNotice(Notice);
}

void FMythicPlayerParticipant::Read(const FText& Words, const FMythicBelief&) {
    FMythicHudNotice Notice;
    Notice.Text = Words;
    Notice.Kind = EMythicNoticeKind::Dialogue;
    Player.ClientRaiseHudNotice(Notice);
}

void FMythicPlayerParticipant::Hear(USoundBase& Sound, float Volume, float Pitch) {
    Player.ClientPlaySound(&Sound, Volume, Pitch);
}

void FMythicPlayerParticipant::Show(FGameplayTag Cue, const FMythicCueParameters& Parameters) {
    if (auto* Combat = UMythicCombatComponent::Find(&Body)) Combat->ExecuteCue(Cue, Parameters);
}
