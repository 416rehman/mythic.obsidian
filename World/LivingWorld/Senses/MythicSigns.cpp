#include "World/LivingWorld/Senses/MythicSigns.h"

#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "GameFramework/Actor.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/WorldActions/MythicParticipant.h"
#include "Interaction/WorldActions/MythicWorldActions.h"
#include "Mass/MythicNpcAgent.h"
#include "MassCommonFragments.h"
#include "MassEntityView.h"
#include "MassNavigationFragments.h"
#include "Settings/MythicDecisionSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Senses/MythicSenses.h"
#include "World/LivingWorld/Social/MythicNpcMinds.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicSigns)

void UMythicSigns::Initialize(UMythicLivingWorldSubsystem& InLiving) {
    Living = &InLiving;
    LookAction = FMythicSensesConfig::Get().LookAction.LoadSynchronous();
}

void UMythicSigns::Reset() {
    Noises.Reset();
    QuietUntil.Reset();
    Signs.Reset();
    BySource.Reset();
    Ignored.Reset();
}

void UMythicSigns::MakeNoiseAt(const AActor& Maker, FGameplayTag What) {
    const auto* Living = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(Maker.GetWorld());
    if (Living && Living->GetSigns()) Living->GetSigns()->MakeNoise(MythicCurrency::ResolveEntityId(&Maker), What, Maker.GetActorLocation());
}

void UMythicSigns::MakeNoise(const FMythicEntityId& Maker, FGameplayTag What, const FVector& Place) {
    check(IsInGameThread());
    const auto& Rules = FMythicSensesConfig::Get();
    const auto* Rule = Rules.FindSign(What);
    if (!Rule || Rule->Reach <= 0.f || !Maker.IsValid()) return;
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    double& Until = QuietUntil.FindOrAdd({Maker, What});
    if (Now < Until) return;
    Until = Now + Rules.RepeatSeconds;
    Noises.Add({Maker, What, Place, Rule->Reach, Rule->Urgency, Rule->bFromFriends});
}

TArray<FMythicNoise> UMythicSigns::TakeNoises() {
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    // A restored world can lie in the past.
    if (Now < LastTime) Reset();
    LastTime = Now;
    Fade(Now);
    return MoveTemp(Noises);
}

void UMythicSigns::Fade(double Now) {
    for (auto It = QuietUntil.CreateIterator(); It; ++It) {
        if (It.Value() <= Now) It.RemoveCurrent();
    }
    for (auto It = Ignored.CreateIterator(); It; ++It) {
        if (It.Value() <= Now) It.RemoveCurrent();
    }
    for (auto It = Signs.CreateIterator(); It; ++It) {
        const auto& Row = It.Value();
        if (Row.EndsAt > Now && !Row.Listeners.IsEmpty()) continue;
        BySource.Remove({Row.Maker, Row.What});
        Living->GetWorldActions()->ForgetSubject(It.Key());
        It.RemoveCurrent();
    }
}

FMythicSign& UMythicSigns::Renew(const FMythicEntityId& Maker, FGameplayTag What, const FMythicSignRule& Rule, const FVector& Spot, double Now) {
    auto& Id = BySource.FindOrAdd({Maker, What});
    if (!Id.IsValid()) Id = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::Runtime, FGuid::NewGuid());
    auto& Row = Signs.FindOrAdd(Id);
    Row.Maker = Maker;
    Row.What = What;
    Row.Spot = Spot;
    Row.Urgency = Rule.Urgency;
    Row.bFromFriends = Rule.bFromFriends;
    Row.bForMany = Rule.bForMany;
    Row.EndsAt = Now + FMythicSensesConfig::Get().SignSeconds;
    return Row;
}

void UMythicSigns::Notice(const FMassEntityManager& Manager, FMassEntityHandle Entity, const FMythicEntityId& Id, const FMythicEntityId& Maker,
    FGameplayTag What, const FVector& Spot) {
    const auto& Rules = FMythicSensesConfig::Get();
    const auto* Rule = Rules.FindSign(What);
    const auto View = FMassEntityView::TryMakeView(Manager, Entity);
    auto* Agent = View.IsSet() ? View.GetFragmentDataPtr<FMythicNpcAgentFragment>() : nullptr;
    // Whoever follows a leader leaves it to them to stop.
    if (!Rule || !Agent || !Agent->CanPauseForTalk() || Agent->bUrgent || Agent->bInParty || Agent->bConversing) return;
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    const auto* Until = Ignored.Find({Id, Maker});
    if (Until && Now < *Until) return;
    auto& Row = Renew(Maker, What, *Rule, Spot, Now);
    if (Row.Listeners.Contains(Id)) return;
    Row.Listeners.Add(Id);

    auto& Move = View.GetFragmentData<FMassMoveTargetFragment>();
    const FVector Feet = View.GetFragmentData<FTransformFragment>().GetTransform().GetLocation();
    Move.Forward = (Spot - Feet).GetSafeNormal2D(UE_SMALL_NUMBER, Move.Forward);
    Agent->WatchUntil = Now + Rules.WatchSeconds;
    Agent->bReplan = true;
    if (auto* Brain = GetWorld()->GetSubsystem<UMythicCognitiveBrainSubsystem>()) Brain->LookInto(Entity, Id, Agent->WatchUntil);
}

void UMythicSigns::Settle(const FMythicEntityId& Id, const FMythicEntityId& Sign, double Seconds) {
    auto* Row = Signs.Find(Sign);
    if (!Row || !Row->Listeners.RemoveSingleSwap(Id)) return;
    Ignored.Add({Id, Row->Maker}, UMythicClockSubsystem::Now(*GetWorld()) + Seconds);
}

void UMythicSigns::VisitFor(const FMythicEntityId& Id, TFunctionRef<void(const FMythicEntityId& Sign, const FMythicSign& Row)> Visit) const {
    for (const auto& [Sign, Row] : Signs) {
        if (Row.Listeners.Contains(Id)) Visit(Sign, Row);
    }
}

void UMythicSigns::GatherActions(const FMythicParticipant& User, const FMythicEntityId& Subject, TArray<FMythicWorldActionOffer>& Offers) const {
    const auto* Row = LookAction ? Signs.Find(Subject) : nullptr;
    if (Row && Row->Listeners.Contains(User.GetId())) {
        auto Effect = FMythicActionEffect::Answers(Row->Urgency, FMythicSensesConfig::Get().WatchSeconds);
        Effect.bForMany = Row->bForMany;
        Offers.Emplace(*LookAction, MoveTemp(Effect));
    }
}

bool UMythicSigns::Perform(FMythicParticipant& User, const FMythicEntityId& Subject, const FMythicWorldActionOffer&, FGameplayTag&) {
    const auto& Id = User.GetId();
    const auto* Sign = Signs.Find(Subject);
    const auto Maker = Sign ? FMythicParticipant::Find(*GetWorld(), Sign->Maker) : nullptr;
    // Whoever called says why, when they are still there.
    if (Maker && FVector::DistSquared(Maker->GetLocation(), Sign->Spot) <= FMath::Square(LookAction->MaximumRangeCentimeters)) {
        GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>()->GetMinds()->Tell(Maker->GetId(), Id, UMythicClockSubsystem::Now(*GetWorld()));
    }
    Settle(Id, Subject, UMythicDecisionSettings::Get().Errands.AvoidSeconds);
    const auto Row = MythicCurrency::ResolveNpc(*GetWorld(), Id);
    auto* Agent = Row.IsSet() ? Row.GetFragmentDataPtr<FMythicNpcAgentFragment>() : nullptr;
    auto* Brain = GetWorld()->GetSubsystem<UMythicCognitiveBrainSubsystem>();
    if (!Agent || !Brain) return true;
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    Agent->WatchUntil = Now + FMythicSensesConfig::Get().WatchSeconds;
    Brain->LookInto(Row.GetEntity(), Id, Now);
    return true;
}
