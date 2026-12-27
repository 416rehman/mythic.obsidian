#include "Mass/MythicNpcParticipant.h"

#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "AI/Cognition/MythicWorthRules.h"
#include "Engine/World.h"
#include "GAS/Feedback/MythicFXChannelSubsystem.h"
#include "GameFramework/GameStateBase.h"
#include "GameplayEffectTypes.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/MythicResidentPack.h"
#include "Itemization/Loot/MythicLootManagerSubsystem.h"
#include "Itemization/Loot/MythicWorldItems.h"
#include "Itemization/Storage/MythicContainerInventory.h"
#include "Itemization/Storage/MythicContainerStock.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicMassRowEvents.h"
#include "MassCommonFragments.h"
#include "Player/Proficiency/ProficiencyDefinition.h"
#include "Rewards/ItemReward.h"
#include "Rewards/LootReward.h"
#include "Settings/MythicDecisionSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/LivingWorld/Changes/MythicStores.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/Relations/MythicReputation.h"
#include "World/LivingWorld/Social/MythicNpcMinds.h"
#include "World/LivingWorld/Spawn/MythicDomesticPopulation.h"

FMythicNpcParticipant::FMythicNpcParticipant(UMythicLivingWorldSubsystem& InLiving, UWorld& World, const FMythicEntityId& Id)
    : FMythicParticipant(World, Id), Living(InLiving) {}

TUniquePtr<FMythicParticipant> FMythicNpcParticipant::Find(UWorld& World, const FMythicEntityId& Id) {
    auto* Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    const auto Row = Living && World.GetGameState() ? MythicCurrency::ResolveNpc(World, Id) : FMassEntityView();
    if (!Row.IsSet() || !Row.GetFragmentDataPtr<FMythicCombatCapsuleFragment>()
        || !Living->CanRespond(Row, Id, UMythicClockSubsystem::Now(World))) return nullptr;
    return TUniquePtr<FMythicParticipant>(new FMythicNpcParticipant(*Living, World, Id));
}

FMassEntityView FMythicNpcParticipant::GetRow() const {
    return MythicCurrency::ResolveNpc(GetWorld(), GetId());
}

FVector FMythicNpcParticipant::GetLocation() const {
    const auto Row = GetRow();
    return Row.GetFragmentData<FMythicCombatCapsuleFragment>().CenterAt(Row.GetFragmentData<FTransformFragment>().GetTransform().GetLocation());
}

float FMythicNpcParticipant::GetHealth() const {
    return GetRow().GetFragmentData<FMythicConditionFragment>().Values.Health.Value;
}

FMythicFactionId FMythicNpcParticipant::GetFaction() const {
    return GetRow().GetFragmentData<FMythicIdentityFragment>().GetFaction();
}

bool FMythicNpcParticipant::HasHands() const {
    const auto* Kind = Living.FindKind(GetRow().GetFragmentData<FMythicIdentityFragment>().GetKindTag());
    return Kind && Kind->HasHands();
}

int32 FMythicNpcParticipant::GetLevel(const UProficiencyDefinition* Skill) const {
    const auto* Post = Living.GetRoleCatalog().FindAssignment(GetRow().GetFragmentData<FMythicIdentityFragment>().GetAssignment());
    if (!Skill || !Post) return 0;
    const auto Progress = Skill->GetProgressAttribute();
    const auto* Learned = Post->Proficiencies.FindByPredicate([&Progress](const auto& Row) { return Row.Attribute == Progress; });
    return Learned ? UProficiencyDefinition::CalcLevelAtXP(Learned->Value, Skill) : 0;
}

int32 FMythicNpcParticipant::GetCombatLevel() const {
    const auto* Origin = MythicNpcSpawner::ResolveOrigin(Living, GetRow().GetFragmentData<FMythicIdentityFragment>());
    return Origin ? Origin->CombatLevel : 1;
}

FGameplayTagContainer FMythicNpcParticipant::GetTraits() const {
    const auto Row = GetRow();
    const auto& Identity = Row.GetFragmentData<FMythicIdentityFragment>();
    FGameplayTagContainer Traits;
    if (const auto* Kind = Living.FindKind(Identity.GetKindTag())) Traits.AppendTags(Kind->Traits);
    if (const auto* Post = Living.GetRoleCatalog().FindAssignment(Identity.GetAssignment())) Traits.AppendTags(Post->Traits);
    if (Identity.GetRoleTag().IsValid()) Traits.AddTag(Identity.GetRoleTag());
    return Traits;
}

bool FMythicNpcParticipant::CanRide() const {
    return HasHands() && !Living.GetDomesticPopulation()->IsRiding(GetRow().GetEntity());
}

bool FMythicNpcParticipant::Ride(FMassEntityHandle Mount, const UMythicNpcKindDefinition& Kind) {
    return Living.GetDomesticPopulation()->Ride(GetRow().GetEntity(), Mount, Kind);
}

float FMythicNpcParticipant::GetStanding(FMythicFactionId Side) const {
    const auto Mine = GetFaction();
    const auto& Factions = *Living.GetFactionDatabase();
    const auto Relation = Mine == Side ? EMythicFactionRelation::Allied : Factions.GetRelationship(Mine, Side);
    return Factions.GetRelationStandingBaseline(Relation) + Living.GetReputation()->GetStanding(GetId(), Side);
}

void FMythicNpcParticipant::VisitCarried(TFunctionRef<bool(const FMythicCarriedStack&)> Visit) const {
    // A visitor can change what is carried.
    const auto Stacks = FMythicResidentPack::Hold(Living, GetId());
    if (!Stacks) return;
    for (const auto& Stack : *Stacks) {
        if (!Visit(Stack)) return;
    }
}

bool FMythicNpcParticipant::Consume(const FMythicCarriedStack& Stack, int32 Count) {
    return FMythicResidentPack::Remove(Living, GetId(), Stack, Count);
}

bool FMythicNpcParticipant::Spend(TFunctionRef<bool(TConstArrayView<UMythicItemInstance*>, TArray<FMythicSpentItem>&)> Choose) {
    return FMythicResidentPack::Spend(Living, GetId(), Choose);
}

void FMythicNpcParticipant::WearOut(const FMythicCarriedStack& Tool, int32 Points) {
    FMythicResidentPack::WearOut(Living, GetId(), Tool, Points);
}

AActor& FMythicNpcParticipant::GetItemOwner() const {
    return *GetWorld().GetGameState();
}

int32 FMythicNpcParticipant::Keep(UMythicItemInstance& Item, bool bWhole) {
    const int32 Kept = FMythicResidentPack::Add(Living, GetId(), Item, Item.GetStacks(), bWhole);
    if (Kept > 0) Item.ConsumeItem(Kept);
    return Kept;
}

void FMythicNpcParticipant::Accept(UMythicItemInstance& Item) {
    Item.SetOwner(&GetItemOwner());
    const int32 Quantity = Item.GetStacks();
    if (Keep(Item, false) >= Quantity) return;
    if (auto* Items = UMythicWorldItems::Find(&GetWorld())) Items->Drop(Item, GetLocation(), nullptr);
    Item.Destroy();
}

UMythicItemInstance* FMythicNpcParticipant::GiveUp(const FMythicCarriedStack& Stack, int32 Count) {
    return FMythicResidentPack::Take(Living, GetId(), Stack, Count);
}

void FMythicNpcParticipant::Mend(const FMythicCarriedStack& Gear, int32 Points) {
    FMythicResidentPack::Mend(Living, GetId(), Gear, Points);
}

bool FMythicNpcParticipant::HasRoom(const UItemDefinition& Goods) const {
    return FMythicResidentPack::HasRoom(Living, GetId(), Goods);
}

int32 FMythicNpcParticipant::CountWanted(const UItemDefinition& Goods, int32 Available) const {
    const auto Rules = FMythicWorthRules::Read(Living, GetId());
    const int32 ForUse = Rules ? Rules->CountWanted(Goods, Available, {.bStored = true, .bForSale = true}) : 0;
    // Somebody who chose to buy it may need it for something else, like a tool for the next job.
    return FMath::Max(1, ForUse);
}

bool FMythicNpcParticipant::Pay(const UItemDefinition& Coin, int32 Count) {
    return Spend([&Coin, Count](TConstArrayView<UMythicItemInstance*> Pack, TArray<FMythicSpentItem>& Spent) {
        int32 Left = Count;
        for (auto* Item : Pack) {
            const int32 Part = Item->GetItemDefinition() == &Coin ? FMath::Min(Left, Item->GetStacks()) : 0;
            if (Part > 0) Spent.Add({Item, Part});
            Left -= Part;
        }
        return Left <= 0;
    });
}

void FMythicNpcParticipant::Earn(UItemDefinition& Coin, int32 Count) {
    while (Count > 0) {
        const int32 Part = FMath::Min(Count, FMath::Max(1, Coin.StackSizeMax));
        Take(Coin, Part);
        Count -= Part;
    }
}

void FMythicNpcParticipant::Take(const UItemDefinition& Goods, int32 Quantity) {
    auto* Item = GetWorld().GetSubsystemChecked<UMythicLootManagerSubsystem>()->Create(
        const_cast<UItemDefinition*>(&Goods), Quantity, nullptr, GetCombatLevel());
    if (Item) Accept(*Item);
}

void FMythicNpcParticipant::Receive(const FRewardsToGive& Rewards) {
    if (Rewards.ItemReward && Rewards.ItemReward->Item) Take(*Rewards.ItemReward->Item, Rewards.ItemReward->Quantity);
    if (!Rewards.LootReward) return;
    FRandomStream Stream(HashCombineFast(GetTypeHash(GetId()), GetTypeHash(UMythicClockSubsystem::Now(GetWorld()))));
    TArray<MythicContainerStock::FStockRoll> Rolls;
    for (const UMythicLootTable* Table : Rewards.LootReward->OverridenLootSource.LootTables) {
        if (!Table) continue;
        MythicContainerStock::RollTable(*Table, 0.f, Stream, Rolls);
        for (const auto& Roll : Rolls) {
            if (const auto* Goods = Table->Entries[Roll.EntryIndex].Item) Take(*Goods, Roll.Quantity);
        }
    }
}

bool FMythicNpcParticipant::Visit(UMythicContainerInventory& Container) {
    if (Container.IsWorkplace()) {
        // What was finished while nobody was there.
        for (const auto& Slot : Container.GetAllSlots()) {
            if (auto* Item = Slot.SlottedItemInstance.Get()) Keep(*Item);
        }
        return true;
    }
    const auto Rules = Container.LetsMoveGoods(GetId()) ? FMythicWorthRules::Read(Living, GetId()) : TOptional<FMythicWorthRules>();
    if (!Rules) return false;
    const auto Owner = Container.FindOwner();
    const FMythicWorthRules::FSource Source{Rules->Shares(Owner), Container.IsStore()};
    const float MinUtility = UMythicDecisionSettings::Get().Errands.MinUtility;
    struct FGoods {
        TWeakObjectPtr<UMythicItemInstance> Item;
        float Worth;
    };
    TArray<FGoods> Choices;
    for (const auto& Slot : Container.GetAllSlots()) {
        auto* Item = Slot.SlottedItemInstance.Get();
        const float Worth = Item && !UMythicInventoryComponent::IsItemMutationFrozen(Item)
            ? Rules->Weigh(*Item->GetItemDefinition(), Item->GetStacks(), Source) : 0.f;
        if (Worth >= MinUtility) Choices.Add({Item, Worth});
    }
    Choices.Sort([](const FGoods& A, const FGoods& B) { return A.Worth > B.Worth; });

    bool bTook = false, bHasMeal = false;
    for (const auto& Choice : Choices) {
        auto* Item = Choice.Item.Get();
        if (!Item) continue;
        // What is already in the pack can make the next thing worth less.
        const auto& Goods = *Item->GetItemDefinition();
        const bool bToUse = Rules->IsForUse(Goods, Source);
        if ((bToUse && bHasMeal) || Rules->Weigh(Goods, Item->GetStacks(), Source) < MinUtility) continue;
        const auto Before = Item->GetStolenFrom();
        Item->SetStolenFrom(MythicProperty::FindStolenMark(Living, Owner, {}, GetId(), Before));
        const int32 Taken = FMythicResidentPack::Add(Living, GetId(), *Item, Rules->CountWanted(Goods, Item->GetStacks(), Source), false);
        Item->SetStolenFrom(Before);
        if (Taken <= 0) continue;
        Item->ConsumeItem(Taken);
        MythicStores::MoveProperty(Living, Owner, GetId(), Container.GetLocation(), Goods, -Taken);
        bTook = true;
        bHasMeal |= bToUse;
    }
    if (bTook) Container.ReportTheft(GetId());
    return bTook;
}

bool FMythicNpcParticipant::TalkTo(const FMythicEntityId& Speaker) {
    auto* Minds = GetWorld().GetSubsystem<UMythicCognitiveBrainSubsystem>();
    return Minds && Minds->ShareNews(GetId(), Speaker);
}

void FMythicNpcParticipant::Read(const FText&, const FMythicBelief& Lesson) {
    const double Now = UMythicClockSubsystem::Now(GetWorld());
    auto& Minds = *Living.GetMinds();
    Minds.Learn(GetId(), Lesson, Now);
    if (Minds.FindLoss(GetId(), Lesson.Subject, Now) > 0.f) {
        Minds.Relieve(GetId(), EMythicPressureChannel::Grief, UMythicDecisionSettings::Get().Pressure.GraveGriefShare, Now);
    }
}

void FMythicNpcParticipant::Swing(float Seconds) {
    MythicMassRowEvents::RecordForEntity(GetWorld(), GetRow().GetEntity(), EMythicMassRowEventKind::Swing, 0, Seconds);
}

void FMythicNpcParticipant::Show(FGameplayTag Cue, const FGameplayCueParameters& Parameters) {
    UMythicFXChannelSubsystem::SendBurst(GetWorld(), Cue, Parameters.Location, GetId(), GetId());
}
