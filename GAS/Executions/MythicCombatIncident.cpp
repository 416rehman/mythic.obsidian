#include "GAS/Executions/MythicCombatIncident.h"

#include "GAS/MythicTags_GAS.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/Life/MythicLifeState.h"
#include "GAS/Life/MythicLifeComponent.h"
#include "GAS/MythicTagComponent.h"
#include "GAS/MythicCombatComponent.h"
#include "Engine/World.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "MassCommonFragments.h"
#include "MassEntitySubsystem.h"
#include "MassEntityView.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/LivingWorld/Senses/MythicEyes.h"
#include "World/LivingWorld/Crime/MythicJusticeSubsystem.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/Social/MythicPeople.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/Threats/MythicPublicThreatSubsystem.h"

namespace MythicCombat {
namespace {
const AMythicPlayerState *CombatPlayer(const AActor *Actor) {
    if (const APawn *Pawn = Cast<APawn>(Actor)) return Pawn->GetPlayerState<AMythicPlayerState>();
    return Cast<AMythicPlayerState>(Actor);
}
}

bool IsOutlawTarget(const FMythicFactionId &FactionId, FGameplayTag Role, const UMythicLivingWorldSubsystem *LivingWorld) {
    if (const auto* Definition = MythicNpcSpawner::GetRoles().Find(Role); Definition && Definition->IsHostile()) {
        return true;
    }
    const UMythicFactionDatabase *FactionDb = LivingWorld ? LivingWorld->GetFactionDatabase() : nullptr;
    if (!FactionDb) return false;
    const UMythicFactionDatabase::FReadScope Rows(*FactionDb);
    const auto *Faction = Rows.Find(FactionId);
    return Faction && !Faction->bCanNegotiate;
}

EMythicViolenceDisposition ClassifyNpcViolence(bool bExempt, bool bNpcInitiated) {
    if (bExempt) {
        return EMythicViolenceDisposition::ExemptTarget;
    }
    return bNpcInitiated ? EMythicViolenceDisposition::SelfDefense : EMythicViolenceDisposition::Unlawful;
}

FHitRollKey ReserveHit(AActor *Source, AActor *Target) {
    AActor *Participant = Target ? Target : Source;
    if (Participant && !Participant->HasAuthority()) return {};
    if (Target && Target->GetWorld()) {
        if (auto *Actions = Target->GetWorld()->GetSubsystem<UMythicActionEventSubsystem>()) {
            return Actions->GetCombatIncidents().Reserve(Source, *Target);
        }
    }
    // A source-only cast has no victim group yet. Its native context holds the activation key.
    return {FGuid::NewGuid(), 0};
}

FIncidents::FParticipant FIncidents::Participant(AActor *Actor) {
    FParticipant Result;
    if (!Actor) return Result;
    if (const auto *Player = CombatPlayer(Actor)) {
        Result.Id = Player->GetPersistentEntityId();
        if (!Result.Id.IsValid()) Result.Local = FObjectKey(Player);
        return Result;
    }
    Result.Id = MythicCurrency::ResolveEntityId(Actor);
    if (!Result.Id.IsValid()) Result.Local = FObjectKey(Actor);
    return Result;
}

FIncidents::FKey FIncidents::KeyFor(AActor *Source, AActor &Target, const FMythicEntityId &SourceId) const {
    FParticipant From = Participant(Source);
    if (SourceId.IsValid()) From = FParticipant{SourceId};
    return KeyFor(From, Participant(&Target), Target.GetActorLocation(),
        FMythicLifeRules::ResolveMassEntity(Target.GetWorld(), &Target));
}

FIncidents::FKey FIncidents::KeyFor(const FParticipant &Source, const FParticipant &Victim,
        const FVector &Location, FMassEntityHandle Entity) const {
    FKey Key;
    Key.Source = Source;
    const auto *Living = LivingWorld.Get();
    if (Living) {
        if (const auto *Grid = Living->GetTerritoryGrid()) Key.Cell = Grid->WorldToCell(Location);
        if (Entity.IsSet()) {
            const auto *Mass = Living->GetWorld()->GetSubsystem<UMassEntitySubsystem>();
            if (Mass && Mass->GetEntityManager().IsEntityValid(Entity)) {
                if (const auto *Group = Mass->GetEntityManager().GetFragmentDataPtr<FMythicGroupFragment>(Entity)) {
                    Key.Victim.Group = Group->GroupId;
                }
            }
        }
    }
    if (!Key.Victim.Group) Key.Victim = Victim;
    return Key;
}

FHitRollKey FIncidents::Reserve(UWorld &World, const FMythicEntityId &Source, const FMassVictim &Victim) {
    Bind(World);
    if (!Clock.IsValid() || Window <= 0.) return {FGuid::NewGuid(), 0};
    const auto Id = Touch(KeyFor({Source}, {Victim.Id}, Victim.Location, Victim.Entity), Clock->GetWorldTime());
    return {Id, Active.FindChecked(Id).Attempts++};
}

void FIncidents::Bind(UWorld &World) {
    if (Clock.IsValid()) return;
    Clock = World.GetSubsystem<UMythicClockSubsystem>();
    LivingWorld = World.GetSubsystem<UMythicLivingWorldSubsystem>();
    Window = GetDefault<UMythicCombatSettings>()->DisengageSeconds;
}

FGuid FIncidents::Touch(const FKey &Key, double Now) {
    if (const auto *Existing = ByPair.Find(Key)) {
        auto &Row = Active.FindChecked(*Existing);
        if (Now >= Row.LastContact && Now - Row.LastContact < Window) {
            Refresh(*Existing, Row, Now);
            return *Existing;
        }
        Settle(*Existing);
    }
    const auto Id = FGuid::NewGuid();
    ByPair.Add(Key, Id);
    auto &Row = Active.Add(Id);
    Row.Key = Key;
    ByParticipant.Add(Key.Source, Id);
    if (Key.Source != Key.Victim) ByParticipant.Add(Key.Victim, Id);
    Refresh(Id, Row, Now);
    if (!Deadline) Schedule(Now + Window);
    return Id;
}

FHitRollKey FIncidents::Reserve(AActor *Source, AActor &Target, const FMythicEntityId &SourceId) {
    Bind(*Target.GetWorld());
    if (!Clock.IsValid() || Window <= 0.) return {FGuid::NewGuid(), 0};
    const auto Id = Touch(KeyFor(Source, Target, SourceId), Clock->GetWorldTime());
    return {Id, Active.FindChecked(Id).Attempts++};
}

AActor *FIncidents::ResolveSource(const UWorld &World, const FMythicEntityId &Id) {
    auto *Actor = MythicCurrency::ResolveActorForEntity(&World, Id);
    return IsValid(Actor) && Actor->GetWorld() == &World && !Actor->IsActorBeingDestroyed() ? Actor : nullptr;
}

FMythicEntityId FIncidents::FallSource(AActor &Victim, const FStrikeReceipt &Strike) const {
    const auto *Time = Clock.Get();
    if (!Time || !Victim.HasAuthority() || Victim.GetWorld() != Time->GetWorld()) return {};
    const double Age = Time->GetWorldTime() - Strike.AcceptedAt;
    if (!FMath::IsWithin(Age, 0., FMath::Min(Window, GetDefault<UMythicCombatSettings>()->FallCreditSeconds))) return {};
    const auto *Row = Active.Find(Strike.Incident);
    if (!Row || !Row->Hits || !Row->Key.Source.Id.IsValid()) return {};
    const auto *World = Victim.GetWorld();
    const auto &Source = Row->Key.Source.Id;
    const auto Subject = Identify(Victim);
    if (UMythicCombatRelationshipLibrary::IsAbilityPartyMember(World, Source, Subject)
        || !UMythicCombatRelationshipLibrary::CanHarm(World, Source, Subject)) return {};
    return Source;
}

void FIncidents::Accept(AActor *Source, AActor &Victim, const FHitRollKey &Roll, float HealthLost,
                       FStrikeReceipt *Strike, EMythicActionCategory ActionCategory, const FMythicEntityId &SourceId) {
    if (Source == &Victim || !Victim.HasAuthority() || !(HealthLost > 0.f)) return;
    UWorld &World = *Victim.GetWorld();
    FGuid Id = Roll.IncidentId;
    auto *Row = Id.IsValid() ? Active.Find(Id) : nullptr;
    if (!Row) {
        Id = Reserve(Source, Victim, SourceId).IncidentId;
        Row = Active.Find(Id);
        if (!Row) return;
    }

    const auto *Living = LivingWorld.Get();
    const auto Faction = MythicCurrency::ResolveActorFaction(&Victim, Living ? Living->GetFactionDatabase() : nullptr);
    RecordImpact(Id, Participant(&Victim).Id, Faction, Source, HealthLost, ActionCategory, Strike);
    if (Living && Roll.IncidentId.IsValid()) Living->GetPeople()->NoteBlow(Active.FindChecked(Id).Key.Source.Id, Participant(&Victim).Id);
    if (!CombatPlayer(&Victim)) return;
    const auto Contact = Active.FindChecked(Id);
    const auto Attacker = MythicCurrency::ResolveNpc(World, Contact.Key.Source.Id);
    if (!Attacker.IsSet()) return;
    // Retaliation cannot turn the player who opened a fight into a defender.
    const auto Reverse = Touch(KeyFor(Contact.Key.Victim, Contact.Key.Source,
        Attacker.GetFragmentData<FTransformFragment>().GetTransform().GetLocation(), Attacker.GetEntity()), Contact.LastContact);
    if (!Active.FindChecked(Reverse).Hits) Reviews.FindOrAdd(Reverse).bNpcInitiated = true;
}

void FIncidents::RecordImpact(FGuid Id, const FMythicEntityId &Victim, FMythicFactionId Faction, AActor *Source,
        float HealthLost, EMythicActionCategory ActionCategory, FStrikeReceipt *Strike) {
    auto *Row = &Active.FindChecked(Id);
    UWorld &World = *Clock->GetWorld();
    const auto *Living = LivingWorld.Get();
    const auto *FactionDB = Living ? Living->GetFactionDatabase() : nullptr;
    Row->Subject = Row->Key.Victim.Group ? Victim : Row->Key.Victim.Id;
    const auto &SourceId = Row->Key.Source.Id;
    Row->SourceFaction = SourceId.GetDomain() == EMythicEntityDomain::LivingWorld ? MythicCurrency::ResolveNpcFaction(World, SourceId)
                                                                               : MythicCurrency::ResolveActorFaction(Source, FactionDB);
    Row->TargetFaction = Faction;
    ++Row->Hits;
    Row->Damage += HealthLost;
    Row->ActionCategory = ActionCategory;
    const double Now = Clock->GetWorldTime();
    if (Strike) *Strike = {Id, Now};
    Refresh(Id, *Row, Now);
}

void FIncidents::Accept(const FHitRollKey &Roll, const FMassVictim &Victim, float HealthLost, bool bLethal,
        EMythicActionCategory Category, AActor *Source) {
    if (HealthLost <= 0.f || !Clock.IsValid()) return;
    auto *Row = Active.Find(Roll.IncidentId);
    if (!Row || Row->Key.Source.Id == Victim.Id || (!Row->Key.Victim.Group && Row->Key.Victim.Id != Victim.Id)) return;
    RecordImpact(Roll.IncidentId, Victim.Id, Victim.Faction, Source, HealthLost, Category, nullptr);
    if (Victim.bPractice) return;
    if (!Source) {
        if (auto *Threats = Clock->GetWorld()->GetSubsystem<UMythicPublicThreatSubsystem>()) Threats->RecordHarm(Row->Key.Source.Id, Victim.Id);
    }
    ReviewAssault(Roll.IncidentId, Source, Victim, bLethal);
}

bool FIncidents::HasStruck(const FMythicEntityId &Who, const FMythicEntityId &Target) const {
    const FParticipant Participant{Who};
    for (auto It = ByParticipant.CreateConstKeyIterator(Participant); It; ++It) {
        const auto &Row = Active.FindChecked(It.Value());
        if (Row.Hits && Row.Key.Source.Id == Who && Row.Subject == Target) return true;
    }
    return false;
}

bool FIncidents::HasAttacked(const FMythicEntityId &Who, const FMythicEntityId &Target) const {
    const FParticipant Participant{Who};
    for (auto It = ByParticipant.CreateConstKeyIterator(Participant); It; ++It) {
        const auto &Row = Active.FindChecked(It.Value());
        if (!Row.Hits || Row.Key.Source.Id != Who || Row.Subject != Target) continue;
        const auto *Review = Reviews.Find(It.Value());
        if (!Review || Review->Disposition != EMythicViolenceDisposition::SelfDefense) return true;
    }
    return false;
}

void FIncidents::ReviewAssault(FGuid Id, AActor *Source, const FMassVictim &Victim, bool bLethal) {
    UWorld &World = *Clock->GetWorld();
    const auto &Row = Active.FindChecked(Id);
    const auto &Attacker = Row.Key.Source.Id;
    if (!Attacker.IsValid()) return;
    auto &Review = Reviews.FindOrAdd(Id);
    const bool bFirst = Review.Disposition == EMythicViolenceDisposition::None;
    if (bFirst || Review.bPublicThreatPrecededAttack) {
        // A threat that gave up is protected again, even in the middle of the fight.
        const auto *Threats = World.GetSubsystem<UMythicPublicThreatSubsystem>();
        Review.bPublicThreatPrecededAttack = Threats && Threats->CanDefendAgainstThreat(Row.Subject, Attacker);
        if (bFirst && !Review.bNpcInitiated) Review.bNpcInitiated = HasStruck(Victim.Id, Attacker);
        auto Disposition = ClassifyNpcViolence(Victim.bHuntable, Review.bNpcInitiated);
        if (Disposition == EMythicViolenceDisposition::Unlawful && Review.bPublicThreatPrecededAttack) {
            Disposition = EMythicViolenceDisposition::DefenseOfOthers;
        }
        if (Disposition != Review.Disposition) Review.Judgement.Reset();
        Review.Disposition = Disposition;
    }
    if (bLethal) return;

    const double Now = Clock->GetWorldTime();
    const bool bJudged = Review.Judgement.IsSet();
    if (bJudged) {
        if (!Review.Judgement->IsCrime() || Now < Review.LookAgainAt) return;
        const auto *Justice = World.GetSubsystem<UMythicJusticeSubsystem>();
        if (!Justice || Justice->HasCase(Id, Attacker)) return;
    }

    FMythicActionEvent Attack;
    Attack.Perpetrator = Source;
    Attack.PerpetratorId = Attacker;
    Attack.PerpFactionOverride = Row.SourceFaction;
    Attack.VictimFactionOverride = Row.TargetFaction;
    Attack.SubjectEntityId = Row.Subject;
    Attack.SubjectRole = Victim.Role;
    Attack.IncidentId = Id;
    Attack.OverrideCell = Row.Key.Cell;
    Attack.IncidentLocation = FMythicEyes::FindFace(World, Victim.Id).Get(Victim.Location);
    Attack.ViolenceDisposition = Review.Disposition;
    Attack.ActionTag = TAG_LIVINGWORLD_ACTION_VIOLENCE_ATTACK;
    Attack.CategoryFlags = EMythicEventCategory::Combat;
    Attack.ActionCategory = Row.ActionCategory;
    Attack.Judgement = Review.Judgement;
    Attack.bRepeat = bJudged;
    auto *Actions = World.GetSubsystem<UMythicActionEventSubsystem>();
    Actions->Judge(Attack);
    Review.Judgement = Attack.Judgement;
    if (!Review.Judgement->IsCrime()) return;
    Review.LookAgainAt = Now + UMythicRelationsAndLawSettings::Get().Law.LookAgainSeconds;
    if (!Review.Claim.IsBound()) {
        const auto *Living = LivingWorld.Get();
        if (auto *Record = Living ? Living->GetCausalFabric() : nullptr) Review.Claim = Record->OpenWitnessClaim();
    }
    Attack.Claim = Review.Claim;
    Actions->ObserveViolence(Attack);
}

void FIncidents::Settle(FGuid Id) {
    FEngagement Row;
    if (!Active.RemoveAndCopyValue(Id, Row)) return;
    Unlink(Row);
    ByPair.Remove(Row.Key);
    ByParticipant.RemoveSingle(Row.Key.Source, Id);
    ByParticipant.RemoveSingle(Row.Key.Victim, Id);
    FMythicWitnessClaim Claim;
    if (const auto *Review = Reviews.Find(Id)) {
        Claim = Review->Claim;
        Reviews.Remove(Id);
    }
    auto *Living = LivingWorld.Get();
    if (!Row.Hits || !Living || !Living->IsSystemActive()) return;

    FMythicWorldEvent Event;
    Event.IncidentId = Id;
    Event.PerpEntityId = Row.Key.Source.Id;
    Event.VictimEntityId = Row.Subject;
    Event.Cell = Row.Key.Cell;
    Event.PrimaryFaction = Row.SourceFaction;
    Event.SecondaryFaction = Row.TargetFaction;
    Event.CategoryFlags = EMythicEventCategory::Combat;
    Event.EventTag = TAG_LIVINGWORLD_ACTION_VIOLENCE_ATTACK;
    Event.ActionCategory = Row.ActionCategory;
    Event.Strikes = Row.Hits;
    Event.HealthLost = Row.Damage;
    Living->SubmitWorldEvent(Event, nullptr, &Claim);
}

void FIncidents::Unlink(const FEngagement &Row) {
    if (Row.Older.IsValid()) Active.FindChecked(Row.Older).Newer = Row.Newer;
    else Oldest = Row.Newer;
    if (Row.Newer.IsValid()) Active.FindChecked(Row.Newer).Older = Row.Older;
    else Newest = Row.Older;
}

void FIncidents::Refresh(FGuid Id, FEngagement &Row, double Now) {
    Row.LastContact = Now;
    if (Id == Newest) return;
    if (Row.Newer.IsValid()) Unlink(Row);
    Row.Older = Newest;
    Row.Newer.Invalidate();
    if (Newest.IsValid()) Active.FindChecked(Newest).Newer = Id;
    else Oldest = Id;
    Newest = Id;
}

void FIncidents::Schedule(double Time) {
    auto *Owner = Clock->GetWorld()->GetSubsystem<UMythicActionEventSubsystem>();
    Deadline = Clock->ScheduleAt(Time, FSimpleDelegate::CreateWeakLambda(Owner, [this] { Expire(); }));
}

void FIncidents::Expire() {
    Deadline = 0;
    if (!Clock.IsValid()) return;
    const double Now = Clock->GetWorldTime();
    while (Oldest.IsValid()) {
        const double End = Active.FindChecked(Oldest).LastContact + Window;
        if (End > Now) {
            Schedule(End);
            break;
        }
        Settle(Oldest);
    }
}

void FIncidents::CloseFor(const FParticipant &Subject) {
    while (const auto *Id = ByParticipant.Find(Subject)) Settle(*Id);
}

void FIncidents::Flush() {
    if (Clock.IsValid() && Deadline) Clock->Cancel(Deadline);
    Deadline = 0;
    while (Oldest.IsValid()) Settle(Oldest);
}

FIncidentOutcome FIncidents::CloseDeath(AActor *Killer, AActor &Victim, const FMythicEntityId &SourceId) {
    Bind(*Victim.GetWorld());
    return CloseDeath(KeyFor(Killer, Victim, SourceId), Participant(&Victim));
}

FIncidentOutcome FIncidents::CloseDeath(const FMythicEntityId &Source, const FMassVictim &Victim) {
    return CloseDeath(KeyFor({Source}, {Victim.Id}, Victim.Location, Victim.Entity), {Victim.Id});
}

FIncidentOutcome FIncidents::CloseDeath(const FKey &Key, const FParticipant &Dead) {
    FIncidentOutcome Outcome;
    Outcome.KillerId = Key.Source.Id;
    if (const FGuid *Id = ByPair.Find(Key)) {
        Outcome.IncidentId = *Id;
        if (const auto *Review = Reviews.Find(*Id)) {
            Outcome.Claim = Review->Claim;
            Outcome.Disposition = Review->Disposition;
            Outcome.bNpcInitiated = Review->bNpcInitiated;
            Outcome.bPublicThreatPrecededAttack = Review->bPublicThreatPrecededAttack;
        }
    }
    if (!Outcome.IncidentId.IsValid()) Outcome.IncidentId = FGuid::NewGuid();
    CloseFor(Dead);
    if (Key.Victim.Group) CloseFor(Key.Victim);
    return Outcome;
}
}
