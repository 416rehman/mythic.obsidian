#include "World/LivingWorld/EmergentQuests/MythicEmergentQuestSubsystem.h"

#include "AI/Party/PartySubsystem.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/MythicLootSettings.h"
#include "Mythic.h"
#include "Objectives/ObjectiveDefinition.h"
#include "Objectives/ObjectiveTracker.h"
#include "Interaction/WorldActions/MythicParticipant.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Player/MythicReputationComponent.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicDirectorSettings.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "Utility/MythicArchive.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/LivingWorld/Changes/MythicStores.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Settlements/SettlementRegistry.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicEmergentQuestSubsystem)

namespace {
    const FMythicEmergentQuestTuning &GetQuestTuning() { return UMythicDirectorSettings::Get().EmergentQuests; }

    FText NameQuestSide(const UMythicLivingWorldSubsystem &Living, FMythicFactionId Side) {
        const UMythicFactionDatabase::FReadScope Factions(*Living.GetFactionDatabase());
        const auto *Row = Factions.Find(Side);
        return Row ? Row->DisplayName : FText::GetEmpty();
    }

    FText NameQuestTarget(const UMythicLivingWorldSubsystem &Living, const FMythicQuestOffer &Offer) {
        const auto &Registry = *Living.GetPersistentNPCRegistry();
        const auto *Person = Registry.FindIdentityRecord(Offer.Target);
        return Person ? FText::FromString(FMythicNPCGenerator::ResolveName(&Registry, Offer.Target, Person->NameSeed, Person->Origin.Faction))
            : NameQuestSide(Living, Offer.TargetSide);
    }
}

void UMythicEmergentQuestSubsystem::Initialize(FSubsystemCollectionBase &Collection) {
    Super::Initialize(Collection);
    Living = Collection.InitializeDependency<UMythicLivingWorldSubsystem>();
    if (!Living) return;
    Living->OnWorldSimCommitted.AddUObject(this, &ThisClass::Step);
    Living->OnGoodsMoved.AddUObject(this, &ThisClass::CountGoods);
    const auto &Clock = *GetDefault<UMythicClockSettings>();
    CadenceHandle = UMythicClockSubsystem::RegisterWorldCadence(GetWorld(), Clock.EmergentQuestCleanupCadenceId, TOptional<uint32>(),
        FSimpleDelegate::CreateUObject(this, &ThisClass::Step));
}

void UMythicEmergentQuestSubsystem::Deinitialize() {
    if (Living) {
        Living->OnWorldSimCommitted.RemoveAll(this);
        Living->OnGoodsMoved.RemoveAll(this);
    }
    UMythicClockSubsystem::CancelHandle(GetWorld(), CadenceHandle);
    Super::Deinitialize();
}

void UMythicEmergentQuestSubsystem::Step() {
    if (!Living || !Living->IsSystemActive()) return;
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    Living->GetCausalFabric()->ReadSince(EMythicRecordReader::EmergentQuests, Fresh, Missed);
    for (const auto &Event : Fresh) {
        if (Event.EventTag.MatchesTag(TAG_WORLD_EVENT_DEATH_PERMANENT)) CountDeath(Event);
        // Nobody asks for help with something that only a few people know.
        if (Event.VisibilityGroup) continue;
        for (const auto *Rule : MythicEmergentQuests::FindRules(GetQuestTuning(), Event.EventTag, Event.Significance)) {
            if (Event.WorldTime + Rule->Seconds > Now) Ask(*Rule, Event);
        }
    }
    for (int32 Index = Offers.Num() - 1; Index >= 0; --Index) {
        auto &Offer = Offers[Index];
        const auto *Rule = GetQuestTuning().Find(Offer.Kind);
        const bool bPaid = Rule && Offer.IsDone() && PayHelpers(Offer, *Rule);
        const bool bLeft = Offer.Target.IsValid() && !Living->GetPersistentNPCRegistry()->ContainsEntityIdentity(Offer.Target);
        if (!Rule || bPaid || bLeft || Now >= Offer.Until) Close(Index);
    }
    TellPlayers();
}

void UMythicEmergentQuestSubsystem::Ask(const FMythicEmergentQuestRule &Rule, const FMythicWorldEvent &Event) {
    const auto &Grid = *Living->GetTerritoryGrid();
    FMythicQuestOffer Offer;
    Offer.Giver = Event.PrimaryFaction;
    Offer.Place = Grid.CellToWorld(Event.Cell);
    if (Rule.Task == EMythicQuestTask::Hunt) {
        // What a player did is between them and the law.
        if (Event.PerpEntityId.GetDomain() != EMythicEntityDomain::LivingWorld
            || Living->GetPersistentNPCRegistry()->IsPermaDead(Event.PerpEntityId)) return;
        Offer.Target = Event.PerpEntityId;
    } else if (Rule.Task == EMythicQuestTask::Defeat) {
        if (Event.SecondaryFaction.IsValid()) {
            AskForWar(Rule, Event.PrimaryFaction, Event.SecondaryFaction, Event.WorldTime);
            AskForWar(Rule, Event.SecondaryFaction, Event.PrimaryFaction, Event.WorldTime);
            return;
        }
        // Attackers name themselves. Whoever holds the land asks for help against them.
        Offer.TargetSide = Event.PrimaryFaction;
        Offer.Giver = Grid.GetDominantFaction(Event.Cell);
        if (!Offer.TargetSide.IsValid() || Offer.TargetSide == Offer.Giver) return;
    }
    Post(Rule, MoveTemp(Offer), Event.WorldTime);
}

void UMythicEmergentQuestSubsystem::AskForWar(const FMythicEmergentQuestRule &Rule, FMythicFactionId Side, FMythicFactionId Enemy, double Since) {
    if (Living->GetFactionDatabase()->GetRelationship(Side, Enemy) != EMythicFactionRelation::Hostile) return;
    // A war has no place of its own, so each side asks from its first town.
    TArray<int32> Towns;
    Living->GetSettlementRegistry()->GetSettlementsForFaction(Side, Towns);
    const auto *Town = Towns.IsEmpty() ? nullptr : Living->GetSettlementRegistry()->GetSettlementData(Towns[0]);
    if (!Town) return;
    FMythicQuestOffer Offer;
    Offer.Giver = Side;
    Offer.TargetSide = Enemy;
    Offer.Place = Living->GetTerritoryGrid()->CellToWorld(Town->CenterCell);
    Post(Rule, MoveTemp(Offer), Since);
}

void UMythicEmergentQuestSubsystem::Post(const FMythicEmergentQuestRule &Rule, FMythicQuestOffer &&Offer, double Since) {
    if (!Offer.Giver.IsValid() || !Living->GetFactionDatabase()->HasEconomy(Offer.Giver)) return;
    const auto bAsksAlready = [&](const FMythicQuestOffer &Known) {
        return Known.Giver == Offer.Giver && (Known.Kind == Rule.Kind || (Offer.Target.IsValid() && Known.Target == Offer.Target));
    };
    if (Offers.ContainsByPredicate(bAsksAlready)) return;

    Offer.Id = FGuid::NewGuid();
    Offer.Kind = Rule.Kind;
    Offer.Until = Since + Rule.Seconds;
    if (Rule.Task != EMythicQuestTask::Hunt) {
        const auto &Grid = *Living->GetTerritoryGrid();
        const float Danger = static_cast<float>(Grid.GetCellDangerTier(Grid.WorldToCell(Offer.Place)));
        Offer.Count = FMath::Max(1, FMath::RoundToInt32(Rule.Count * (1.f + Danger * GetQuestTuning().CountPerDanger)));
    }
    Offer.Coins = MythicEmergentQuests::FindReward(Rule.Coins, MythicStores::CountCoins(*Living, Offer.Giver), GetQuestTuning().RewardShare);
    MythicStores::MoveCoins(*Living, Offer.Giver, -Offer.Coins, MakeCause(Offer, FMythicEntityId()));
    UE_LOG(Myth, Log, TEXT("%s asks for %s: %d for %d coins"), *NameQuestSide(*Living, Offer.Giver).ToString(), *Offer.Kind.ToString(),
        Offer.Count, Offer.Coins);
    Offers.Add(MoveTemp(Offer));
}

void UMythicEmergentQuestSubsystem::CountDeath(const FMythicWorldEvent &Death) {
    // Companions work for whoever they follow.
    const auto *Party = GetWorld()->GetSubsystem<UMythicPartySubsystem>();
    const auto Leader = Party ? Party->FindLeader(Death.PerpEntityId) : FMythicEntityId();
    const auto &Slayer = Leader.IsValid() ? Leader : Death.PerpEntityId;
    for (int32 Index = Offers.Num() - 1; Index >= 0; --Index) {
        auto &Offer = Offers[Index];
        const bool bHunted = Offer.Target.IsValid() && Offer.Target == Death.VictimEntityId;
        if (!bHunted && !(Offer.TargetSide.IsValid() && Offer.TargetSide == Death.PrimaryFaction)) continue;
        if (MayHelp(Offer, Slayer)) {
            if (Offer.Credit(Slayer, 1)) ShowProgress(Offer);
        } else if (bHunted) {
            Close(Index);
        }
    }
}

void UMythicEmergentQuestSubsystem::CountGoods(FMythicFactionId Side, const UItemDefinition &Goods, int32 Units, const FMythicEntityId &Who) {
    const auto Fills = UMythicWorldSimulationSettings::Get().FindReserve(Goods);
    for (auto &Offer : Offers) {
        const auto *Rule = GetQuestTuning().Find(Offer.Kind);
        if (Offer.Giver != Side || !Rule || Rule->Task != EMythicQuestTask::Bring || Fills != Rule->Goods || !MayHelp(Offer, Who)) continue;
        if (Offer.Credit(Who, Units)) ShowProgress(Offer);
    }
}

bool UMythicEmergentQuestSubsystem::MayHelp(const FMythicQuestOffer &Offer, const FMythicEntityId &Who) const {
    if (!Who.IsValid() || Who == Offer.Target) return false;
    // A faction does not pay its own people for their own cause.
    return Who.GetDomain() == EMythicEntityDomain::PlayerCharacter || MythicCurrency::ResolveNpcFaction(*GetWorld(), Who) != Offer.Giver;
}

FMythicWorldCause UMythicEmergentQuestSubsystem::MakeCause(const FMythicQuestOffer &Offer, const FMythicEntityId &Who) const {
    return {Who, TAG_LIVINGWORLD_ACTION_SERVICE_QUEST, Offer.Giver, Offer.Place};
}

void UMythicEmergentQuestSubsystem::TellPlayers() {
    const auto *Party = GetWorld()->GetSubsystem<UMythicPartySubsystem>();
    for (auto &Offer : Offers) {
        const auto *Rule = GetQuestTuning().Find(Offer.Kind);
        if (!Rule || Offer.IsDone()) continue;
        for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It) {
            const auto *Player = Cast<AMythicPlayerController>(It->Get());
            const auto *State = Player ? Player->GetPlayerState<AMythicPlayerState>() : nullptr;
            auto *Tracker = State ? Player->GetObjectiveTracker() : nullptr;
            const auto Id = State ? State->GetPersistentEntityId() : FMythicEntityId();
            if (!Tracker || !Id.IsValid()) continue;
            if (!Offer.Told.Contains(Id)) {
                const bool bNear = Player->GetPawn() && FVector::DistSquared2D(Player->GetPawn()->GetActorLocation(), Offer.Place) <= FMath::Square(Rule->Reach);
                const bool bAsked = State->GetReputation()->GetWord(Offer.Giver).Stance >= Rule->Asks;
                // Nobody is asked to hunt somebody they travel with.
                if (!bNear || !bAsked || (Party && Offer.Target.IsValid() && Party->AreTogether(Id, Offer.Target))) continue;
                Offer.Told.Add(Id);
            }
            Tracker->ShowSharedObjective(MakeObjective(Offer, *Rule), Offer.CountDone());
        }
    }
}

UObjectiveDefinition &UMythicEmergentQuestSubsystem::MakeObjective(const FMythicQuestOffer &Offer, const FMythicEmergentQuestRule &Rule) {
    auto &Objective = Objectives.FindOrAdd(Offer.Id);
    if (Objective) return *Objective;
    Objective = NewObject<UObjectiveDefinition>(this, NAME_None, RF_Transient);
    FFormatNamedArguments Words;
    Words.Add(TEXT("Side"), NameQuestSide(*Living, Offer.Giver));
    Words.Add(TEXT("Target"), NameQuestTarget(*Living, Offer));
    Words.Add(TEXT("Count"), Offer.Count);
    Words.Add(TEXT("Goods"), StaticEnum<EMythicResourceType>()->GetDisplayNameTextByValue(static_cast<int64>(Rule.Goods)));
    Words.Add(TEXT("Coins"), Offer.Coins);
    if (Rule.Task == EMythicQuestTask::Bring) Objective->TriggerEventTag = GAS_EVENT_ITEM_ACQUIRED;
    Objective->RequiredCount = Offer.Count;
    Objective->DisplayText = FText::Format(Rule.Line, Words);
    Objective->CompletedText = FText::Format(Rule.DoneLine, Words);
    Objective->QuestName = NameQuestSide(*Living, Offer.Giver);
    Objective->bShowOnMap = true;
    Objective->WorldMarkerLocation = Offer.Place;
    return *Objective;
}

void UMythicEmergentQuestSubsystem::ShowProgress(const FMythicQuestOffer &Offer) const {
    const auto *Objective = Objectives.Find(Offer.Id);
    if (!Objective) return;
    const auto &Players = *GetWorld()->GetSubsystem<UMythicPlayerRegistrySubsystem>();
    for (const auto &Id : Offer.Told) {
        const auto *Player = Players.GetPlayerControllerForEntity(Id);
        if (auto *Tracker = Player ? Player->GetObjectiveTracker() : nullptr) Tracker->ShowSharedObjective(**Objective, Offer.CountDone());
    }
}

bool UMythicEmergentQuestSubsystem::PayHelpers(FMythicQuestOffer &Offer, const FMythicEmergentQuestRule &Rule) {
    auto *Coin = GetDefault<UMythicLootSettings>()->GetCurrencyItemDefinition();
    bool bAllPaid = true;
    for (int32 Index = 0; Index < Offer.Helpers.Num(); ++Index) {
        auto &Helper = Offer.Helpers[Index];
        if (Helper.bPaid || Helper.Done <= 0) continue;
        const auto Person = FMythicParticipant::Find(*GetWorld(), Helper.Who);
        if (!Person) {
            bAllPaid = false;
            continue;
        }
        Helper.bPaid = true;
        if (const int32 Share = Offer.FindShare(Index); Share > 0 && Coin) Person->Earn(*Coin, Share);
        Living->ChangeAll(Rule.OnDone, MakeCause(Offer, Helper.Who));
    }
    return bAllPaid;
}

void UMythicEmergentQuestSubsystem::Close(int32 Index) {
    const FMythicQuestOffer Offer = MoveTemp(Offers[Index]);
    Offers.RemoveAt(Index);
    int32 Left = Offer.Coins;
    for (int32 Helper = 0; Helper < Offer.Helpers.Num(); ++Helper) {
        if (Offer.Helpers[Helper].bPaid) Left -= Offer.FindShare(Helper);
    }
    MythicStores::MoveCoins(*Living, Offer.Giver, Left, MakeCause(Offer, FMythicEntityId()));
    TObjectPtr<UObjectiveDefinition> Objective;
    if (!Objectives.RemoveAndCopyValue(Offer.Id, Objective) || Offer.IsDone()) return;
    const auto &Players = *GetWorld()->GetSubsystem<UMythicPlayerRegistrySubsystem>();
    for (const auto &Id : Offer.Told) {
        const auto *Player = Players.GetPlayerControllerForEntity(Id);
        if (auto *Tracker = Player ? Player->GetObjectiveTracker() : nullptr) Tracker->DropSharedObjective(*Objective);
    }
}

TArray<FString> UMythicEmergentQuestSubsystem::Describe() const {
    TArray<FString> Lines;
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    for (const auto &Offer : Offers) {
        Lines.Add(FString::Printf(TEXT("%s for %s: %d of %d, %d coins set aside, %.0f s left, %s, %d helped, %d heard"), *Offer.Kind.ToString(),
            *NameQuestSide(*Living, Offer.Giver).ToString(), Offer.CountDone(), Offer.Count, Offer.Coins, Offer.Until - Now,
            *NameQuestTarget(*Living, Offer).ToString(), Offer.Helpers.Num(), Offer.Told.Num()));
    }
    return Lines;
}

void UMythicEmergentQuestSubsystem::SerializeCheckpoint(FArchive &Ar, FCheckpoint &Pending) {
    int32 Version = SaveVersion;
    Ar << Version;
    if (Version != SaveVersion) {
        Ar.SetError();
        return;
    }
    MythicArchive::VisitRows(Ar, Pending, 2 * sizeof(FGuid), [&](FMythicQuestOffer &Offer) {
        Ar << Offer.Id;
        MythicArchive::VisitTag(Ar, Offer.Kind);
        Ar << Offer.Giver.Index << Offer.TargetSide.Index;
        Offer.Target.SerializeAuthority(Ar);
        Ar << Offer.Place << Offer.Count << Offer.Coins << Offer.Until;
        MythicArchive::VisitRows(Ar, Offer.Told, sizeof(FGuid), [&](FMythicEntityId &Id) { Id.SerializeAuthority(Ar); });
        MythicArchive::VisitRows(Ar, Offer.Helpers, sizeof(FGuid) + sizeof(int32), [&](FMythicQuestOffer::FHelper &Helper) {
            uint8 bPaid = Helper.bPaid;
            Helper.Who.SerializeAuthority(Ar);
            Ar << Helper.Done << bPaid;
            Helper.bPaid = bPaid != 0;
            if (!Helper.Who.IsValid()) Ar.SetError();
        });
        if (!Offer.Id.IsValid() || !Offer.Giver.IsValid() || Offer.Place.ContainsNaN() || Offer.Count < 1 || Offer.Coins < 0 || !FMath::IsFinite(Offer.Until)) {
            Ar.SetError();
        }
    });
}

void UMythicEmergentQuestSubsystem::InstallCheckpoint(FCheckpoint &&Pending) {
    for (int32 Index = Offers.Num() - 1; Index >= 0; --Index) {
        // The stores come from the same save, so these coins are not given back.
        Offers[Index].Coins = 0;
        Close(Index);
    }
    Offers = MoveTemp(Pending);
}
