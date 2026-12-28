#include "World/LivingWorld/Relations/MythicRegard.h"

#include "AI/Party/PartySubsystem.h"
#include "Engine/World.h"
#include "GameModes/GameState/MythicGameState.h"
#include "GameModes/MythicTags_Session.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicNpcAgent.h"
#include "MassEntityView.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/LivingWorld/Acquaintance/MythicAcquaintanceComponent.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Relations/MythicReputation.h"
#include "World/LivingWorld/Social/SocialGraph.h"
#include "World/LivingWorld/Spawn/MythicDomesticPopulation.h"

namespace {
bool IsPlayerCharacter(const FMythicEntityId& Id) {
    return Id.GetDomain() == EMythicEntityDomain::PlayerCharacter;
}

/** Whether an NPC fights Side or its party, remembers a wound from them, or hunts while its kind preys on theirs. */
TOptional<EMythicRegardReason> FindQuarrel(const UWorld& World, const FMythicEntityId& Npc, const FMythicEntityId& Side) {
    if (Npc.GetDomain() != EMythicEntityDomain::LivingWorld) return {};
    const auto Row = MythicCurrency::ResolveNpc(World, Npc);
    const auto* Fight = Row.IsValid() ? Row.GetFragmentDataPtr<FMythicNpcFightFragment>() : nullptr;
    if (!Fight) return {};
    const auto IsOnSide = [&](const FMythicEntityId& Foe) {
        if (!Foe.IsValid() || Foe == Side) return Foe.IsValid();
        const auto Owner = MythicRegard::FindOwner(World, Side);
        const auto* Parties = Owner.IsValid() ? World.GetSubsystem<UMythicPartySubsystem>() : nullptr;
        return Parties && Parties->AreTogether(Owner, MythicRegard::FindOwner(World, Foe));
    };
    const bool bRemembers = Fight->RememberUntil > UMythicClockSubsystem::Now(World);
    if (IsOnSide(Fight->Opponent) || (bRemembers && IsOnSide(Fight->Focus))) return EMythicRegardReason::Fight;
    const auto* Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    if (!Living || !Fight->Opponent.IsValid()) return {};
    // A wolf on a hunt is a danger to every person near it. A guard who fights a thief is not.
    const auto& Kinds = Living->GetKindRelations();
    const auto Instinct = Kinds.Get(Kinds.Find(MythicCurrency::ResolveKind(World, Npc)), Kinds.Find(MythicCurrency::ResolveKind(World, Side)));
    return Instinct.Predation > 0.f || Instinct.Competition > 0.f ? EMythicRegardReason::Hunt : TOptional<EMythicRegardReason>();
}

const TCHAR* NameReason(EMythicRegardReason Why) {
    switch (Why) {
    case EMythicRegardReason::Self: return TEXT("the same person");
    case EMythicRegardReason::Party: return TEXT("party");
    case EMythicRegardReason::Rival: return TEXT("rival players");
    case EMythicRegardReason::Fight: return TEXT("fight");
    case EMythicRegardReason::Hunt: return TEXT("hunt");
    case EMythicRegardReason::Faction: return TEXT("faction");
    case EMythicRegardReason::Standing: return TEXT("standing");
    case EMythicRegardReason::Memory: return TEXT("memory");
    case EMythicRegardReason::Bond: return TEXT("bond");
    case EMythicRegardReason::Wanted: return TEXT("wanted");
    }
    return TEXT("");
}
}

FString FMythicOpinion::Describe() const {
    const TCHAR* Word = Stance == EMythicStance::Hostile ? TEXT("hostile") : Stance == EMythicStance::Friendly ? TEXT("friendly") : TEXT("neutral");
    FString Line = FString::Printf(TEXT("%s (%+.2f)"), Word, Score);
    for (const auto& Reason : Reasons) Line += FString::Printf(TEXT(", %s %+.2f"), NameReason(Reason.Why), Reason.Weight);
    return Line;
}

FMythicEntityId MythicRegard::FindOwner(const UWorld& World, const FMythicEntityId& Id) {
    if (Id.GetDomain() != EMythicEntityDomain::LivingWorld) return IsPlayerCharacter(Id) ? Id : FMythicEntityId();
    const auto* Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    const auto* Domestic = Living ? Living->GetDomesticPopulation() : nullptr;
    if (Domestic) {
        if (const auto Keeper = Domestic->KeeperOf(Id); IsPlayerCharacter(Keeper)) return Keeper;
    }
    const auto* Parties = World.GetSubsystem<UMythicPartySubsystem>();
    return Parties ? Parties->FindLeader(Id) : FMythicEntityId();
}

float MythicRegard::FindMemory(const UWorld& World, const FMythicEntityId& Npc, const FMythicEntityId& Player) {
    const auto* Players = World.GetSubsystem<UMythicPlayerRegistrySubsystem>();
    const auto* State = Players ? Players->GetPlayerStateForEntity(Player) : nullptr;
    const auto* Known = State ? State->GetAcquaintanceComponent() : nullptr;
    return Known ? Known->GetCurrentWarmth(Npc) / FMythicAcquaintanceRules::WarmthMax : 0.f;
}

FMythicFactionId MythicRegard::FindAllegiance(const UWorld& World, const FMythicEntityId& Id) {
    const auto Row = MythicCurrency::ResolveNpc(World, Id);
    const auto* Identity = Row.IsSet() ? Row.GetFragmentDataPtr<FMythicIdentityFragment>() : nullptr;
    return Identity ? Identity->GetAllegiance() : MythicCurrency::ResolveNpcFaction(World, Id);
}

namespace {
/** Side is whom the NPC of the two speaks for. */
FMythicOpinion FormOpinion(const UWorld& World, const FMythicEntityId& Observer, const FMythicEntityId& Other,
    TFunctionRef<FMythicFactionId(const UWorld&, const FMythicEntityId&)> FindSide) {
    using namespace MythicRegard;
    FMythicOpinion Result;
    if (!Observer.IsValid() || !Other.IsValid()) return Result;
    const auto Weigh = [&Result](EMythicRegardReason Why, float Weight) {
        if (Weight == 0.f) return;
        Result.Reasons.Add({Why, Weight});
        Result.Score += Weight;
    };
    const auto Conclude = [&Result] {
        Result.Score = FMath::Clamp(Result.Score, -1.f, 1.f);
        Result.Stance = Result.Score <= -1.f ? EMythicStance::Hostile : Result.Score >= 1.f ? EMythicStance::Friendly : EMythicStance::Neutral;
        return Result;
    };
    if (Observer == Other) {
        Weigh(EMythicRegardReason::Self, 1.f);
        return Conclude();
    }
    const auto Mine = FindOwner(World, Observer);
    const auto Theirs = Mine.IsValid() ? FindOwner(World, Other) : FMythicEntityId();
    if (Theirs.IsValid()) {
        const auto* Parties = World.GetSubsystem<UMythicPartySubsystem>();
        if (Parties && Parties->AreTogether(Mine, Theirs)) Weigh(EMythicRegardReason::Party, 1.f);
        else if (AMythicGameState::ResolveSessionRuleBool(&World, SESSION_RULE_PVP)) Weigh(EMythicRegardReason::Rival, -1.f);
        return Conclude();
    }
    auto Quarrel = FindQuarrel(World, Observer, Other);
    if (!Quarrel) Quarrel = FindQuarrel(World, Other, Observer);
    if (Quarrel) {
        Weigh(*Quarrel, -1.f);
        return Conclude();
    }

    const bool bAskOther = IsPlayerCharacter(Observer);
    const auto& Npc = bAskOther ? Other : Observer;
    const auto& Subject = bAskOther ? Observer : Other;
    const auto* Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    const auto* Factions = Living ? Living->GetFactionDatabase() : nullptr;
    if (!Factions || !Living->GetReputation() || !Living->GetSocialGraph()) return Result;
    const auto& Policy = UMythicRelationsAndLawSettings::Get();
    const auto Side = FindSide(World, Npc);
    const auto* Row = Living->GetReputation()->Find(Subject, Side);
    bool bOfficer = false;
    float BySide = 0.f;
    if (Side.IsValid()) {
        const auto* Record = Living->GetPersistentNPCRegistry()->FindIdentityRecord(Npc);
        const auto* Job = Record ? Living->GetRoleCatalog().FindAssignment(Record->Origin.Assignment) : nullptr;
        const auto* Role = Record ? Living->GetRoleCatalog().Find(Record->Origin.Role) : nullptr;
        bOfficer = Role && Role->IsMilitary();
        const auto Origin = IsPlayerCharacter(Subject) ? FMythicFactionId() : MythicCurrency::ResolveNpcFaction(World, Subject);
        const float ByFaction = Factions->RegardBetween(Side, Origin, Job).Faction;
        BySide = Row ? Factions->RegardBetween(Side, Origin, Job, Row->Standing).Faction : ByFaction;
        Weigh(EMythicRegardReason::Faction, ByFaction);
        Weigh(EMythicRegardReason::Standing, BySide - ByFaction);
    }
    if (IsPlayerCharacter(Subject)) Weigh(EMythicRegardReason::Memory, Feeling(FindMemory(World, Npc, Subject), BySide, bOfficer));
    if (const auto* Tie = Living->GetSocialGraph()->FindEdge(Npc, Subject)) {
        Weigh(EMythicRegardReason::Bond, Feeling(Policy.BondRegard(*Living->GetSocialGraph(), *Tie, UMythicClockSubsystem::Now(World)), BySide, bOfficer));
    }
    if (Row && Row->bWanted) {
        // An officer has to fight them. Everybody else only stops being their friend.
        const float Least = bOfficer ? -1.f : 0.f;
        if (Result.Score > Least) Weigh(EMythicRegardReason::Wanted, Least - Result.Score);
    }
    return Conclude();
}
}

FMythicOpinion MythicRegard::Between(const UWorld& World, const FMythicEntityId& Observer, const FMythicEntityId& Other) {
    return FormOpinion(World, Observer, Other, MythicCurrency::ResolveNpcFaction);
}

FMythicOpinion MythicRegard::InTruth(const UWorld& World, const FMythicEntityId& Observer, const FMythicEntityId& Other) {
    return FormOpinion(World, Observer, Other, FindAllegiance);
}
