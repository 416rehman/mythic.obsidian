#include "World/LivingWorld/Changes/MythicWorldChange.h"

#include "Engine/World.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/Crime/MythicJusticeSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/MythicWorldStateSubsystem.h"
#include "World/LivingWorld/Settlements/SettlementRegistry.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicWorldChange)

namespace {
    FString NameSide(const UMythicLivingWorldSubsystem &Living, FMythicFactionId Side) {
        const UMythicFactionDatabase::FReadScope Factions(*Living.GetFactionDatabase());
        const auto *Row = Factions.Find(Side);
        return Row ? Row->DisplayName.ToString() : TEXT("nobody");
    }

    FString FindSideMistake(const FMythicSide &Side, const TCHAR *Field) {
        return Side.Who == EMythicSidePick::Named && !Side.Faction.IsValid()
            ? FString::Printf(TEXT("%s is Named, but no Faction is picked"), Field) : FString();
    }
}

FMythicFactionId FMythicSide::Find(const UMythicLivingWorldSubsystem &Living, const FMythicWorldCause &Cause) const {
    if (Who == EMythicSidePick::Giver) return Cause.Giver;
    if (Who == EMythicSidePick::Named) return Living.GetFactionDatabase()->FindFactionId(Faction);
    const auto *Grid = Living.GetTerritoryGrid();
    return Grid->GetDominantFaction(Grid->WorldToCell(Cause.Place));
}

bool FMythicStoresChange::Apply(UMythicLivingWorldSubsystem &Living, const FMythicWorldCause &Cause) const {
    return Living.MoveStores(Side.Find(Living, Cause), Resource, Amount);
}

FString FMythicStoresChange::Describe(const UMythicLivingWorldSubsystem &Living, const FMythicWorldCause &Cause) const {
    return FString::Printf(TEXT("%s %+.2f for %s"), *StaticEnum<EMythicResourceType>()->GetDisplayNameTextByValue(static_cast<int64>(Resource)).ToString(),
        Amount, *NameSide(Living, Side.Find(Living, Cause)));
}

FString FMythicStoresChange::FindMistake() const {
    return Amount == 0.f ? TEXT("Amount is zero, so it changes nothing") : FindSideMistake(Side, TEXT("Side"));
}

bool FMythicRelationsChange::Apply(UMythicLivingWorldSubsystem &Living, const FMythicWorldCause &Cause) const {
    const auto First = Side.Find(Living, Cause);
    const auto Second = Other.Find(Living, Cause);
    if (!First.IsValid() || !Second.IsValid() || First == Second || Favor == 0.f) return false;
    FMythicWorldEvent Event;
    Event.EventTag = Favor > 0.f ? TAG_LIVINGWORLD_EVENT_DIPLOMACY_FAVOR : TAG_LIVINGWORLD_EVENT_DIPLOMACY_INSULT;
    Event.PrimaryFaction = First;
    Event.SecondaryFaction = Second;
    Event.PerpEntityId = Cause.Who;
    Event.Cell = Living.GetTerritoryGrid()->WorldToCell(Cause.Place);
    Event.Significance = FMath::Min(FMath::Abs(Favor), 1.f);
    Event.CategoryFlags = EMythicEventCategory::Diplomacy;
    Living.SubmitWorldEvent(Event);
    Living.PushFavor(First, Second, Favor);
    return true;
}

FString FMythicRelationsChange::Describe(const UMythicLivingWorldSubsystem &Living, const FMythicWorldCause &Cause) const {
    return FString::Printf(TEXT("%s of %.2f between %s and %s"), Favor > 0.f ? TEXT("a favour") : TEXT("an insult"), FMath::Abs(Favor),
        *NameSide(Living, Side.Find(Living, Cause)), *NameSide(Living, Other.Find(Living, Cause)));
}

FString FMythicRelationsChange::FindMistake() const {
    if (Favor == 0.f) return TEXT("Favor is zero, so it changes nothing");
    const bool bSame = Side.Who == Other.Who && Side.Faction == Other.Faction;
    if (bSame) return TEXT("Side and Other are the same faction");
    const FString First = FindSideMistake(Side, TEXT("Side"));
    return First.IsEmpty() ? FindSideMistake(Other, TEXT("Other")) : First;
}

bool FMythicStandingChange::Apply(UMythicLivingWorldSubsystem &Living, const FMythicWorldCause &Cause) const {
    const auto Judge = Side.Find(Living, Cause);
    auto *Justice = Living.GetWorld()->GetSubsystem<UMythicJusticeSubsystem>();
    if (!Justice || !Judge.IsValid() || !Cause.Who.IsValid() || Standing == 0.f) return false;
    Justice->Credit(Cause.Who, Judge, Cause.Act, Standing);
    return true;
}

FString FMythicStandingChange::Describe(const UMythicLivingWorldSubsystem &Living, const FMythicWorldCause &Cause) const {
    return FString::Printf(TEXT("%+.0f standing with %s"), Standing, *NameSide(Living, Side.Find(Living, Cause)));
}

FString FMythicStandingChange::FindMistake() const {
    return Standing == 0.f ? TEXT("Standing is zero, so it changes nothing") : FindSideMistake(Side, TEXT("Side"));
}

bool FMythicInfluenceChange::Apply(UMythicLivingWorldSubsystem &Living, const FMythicWorldCause &Cause) const {
    return Living.PushInfluence(Side.Find(Living, Cause), Living.GetTerritoryGrid()->WorldToCell(Cause.Place), Influence, Reach);
}

FString FMythicInfluenceChange::Describe(const UMythicLivingWorldSubsystem &Living, const FMythicWorldCause &Cause) const {
    return FString::Printf(TEXT("%+.2f influence for %s within %d cells"), Influence, *NameSide(Living, Side.Find(Living, Cause)), Reach);
}

FString FMythicInfluenceChange::FindMistake() const {
    return Influence == 0.f ? TEXT("Influence is zero, so it changes nothing") : FindSideMistake(Side, TEXT("Side"));
}

bool FMythicTownChange::Apply(UMythicLivingWorldSubsystem &Living, const FMythicWorldCause &Cause) const {
    const auto Ruler = NewRuler.Find(Living, Cause);
    const auto &Towns = *Living.GetSettlementRegistry();
    const auto *Place = Town.IsValid() ? nullptr : Towns.GetSettlementAtCell(Living.GetTerritoryGrid()->WorldToCell(Cause.Place));
    if (Town.IsValid()) {
        const auto bIsTown = [&](int32 Id) { return Towns.GetSettlementData(Id)->SettlementTag == Town; };
        const auto *Id = Towns.GetActiveIds().FindByPredicate(bIsTown);
        Place = Id ? Towns.GetSettlementData(*Id) : nullptr;
    }
    if (!Place || !Ruler.IsValid() || Place->GoverningFaction == Ruler) return false;
    Living.TransferSettlement(Place->SettlementId, Ruler);
    return true;
}

FString FMythicTownChange::Describe(const UMythicLivingWorldSubsystem &Living, const FMythicWorldCause &Cause) const {
    return FString::Printf(TEXT("%s goes to %s"), Town.IsValid() ? *Town.ToString() : TEXT("the town"), *NameSide(Living, NewRuler.Find(Living, Cause)));
}

FString FMythicTownChange::FindMistake() const {
    return FindSideMistake(NewRuler, TEXT("New Ruler"));
}

bool FMythicFlagChange::Apply(UMythicLivingWorldSubsystem &Living, const FMythicWorldCause &Cause) const {
    auto *Flags = Living.GetWorld()->GetSubsystem<UMythicWorldStateSubsystem>();
    if (!Flags || !Flag.IsValid() || Flags->GetWorldFlags().HasTagExact(Flag) != bClear) return false;
    if (bClear) Flags->ServerClearFlag(Flag);
    else Flags->ServerSetFlag(Flag);
    return true;
}

FString FMythicFlagChange::Describe(const UMythicLivingWorldSubsystem &Living, const FMythicWorldCause &Cause) const {
    return FString::Printf(TEXT("%s %s"), *Flag.ToString(), bClear ? TEXT("no longer holds") : TEXT("holds"));
}

FString FMythicFlagChange::FindMistake() const {
    return Flag.IsValid() ? FString() : TEXT("no Flag is picked");
}

bool FMythicNewsChange::Apply(UMythicLivingWorldSubsystem &Living, const FMythicWorldCause &Cause) const {
    FMythicWorldEvent News;
    News.EventTag = Event;
    News.PrimaryFaction = Side.Find(Living, Cause);
    News.PerpEntityId = Cause.Who;
    News.Cell = Living.GetTerritoryGrid()->WorldToCell(Cause.Place);
    News.Significance = Significance;
    return Event.IsValid() && Living.SubmitWorldEvent(News);
}

FString FMythicNewsChange::Describe(const UMythicLivingWorldSubsystem &Living, const FMythicWorldCause &Cause) const {
    return FString::Printf(TEXT("news of %s about %s"), *Event.ToString(), *NameSide(Living, Side.Find(Living, Cause)));
}

FString FMythicNewsChange::FindMistake() const {
    return Event.IsValid() ? FindSideMistake(Side, TEXT("Side")) : TEXT("no Event is picked");
}

FString FMythicWorldChangeNote::Describe(const UMythicLivingWorldSubsystem &Living) const {
    return FString::Printf(TEXT("%.0f s: %s, by %s through %s"), Time, *Row.Get().Describe(Living, Cause), *Cause.Who.ToDebugString(), *Cause.Act.ToString());
}
