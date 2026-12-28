#include "World/LivingWorld/Crime/MythicTestimony.h"

#include "AI/Cognition/CognitiveTypes.h"
#include "AI/Cognition/MythicWorthRules.h"
#include "Engine/World.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "Settings/MythicWorldRecordSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/LivingWorld/Crime/MythicJusticeSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Morality/MoralSignature.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/LivingWorld/Relations/MythicRegard.h"
#include "World/LivingWorld/Social/MythicNpcMinds.h"
#include "World/LivingWorld/Social/MythicPeople.h"
#include "World/LivingWorld/Social/SocialGraph.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

namespace {
struct FWrong {
    const FMythicCrimeDefinition* Crime;
    FGameplayTag Act;
    FMythicEntityId Culprit;
    FMythicEntityId Victim;
    FMythicFactionId Side;
    float Paid;
};

float FindShare(const UMythicFactionDatabase& Factions, FMythicFactionId Serves, FMythicFactionId Side) {
    const auto& Tuning = UMythicRelationsAndLawSettings::Get().Testimony;
    if (Serves == Side) return 1.f;
    switch (Factions.GetRelationship(Serves, Side)) {
    case EMythicFactionRelation::Allied: return Tuning.AlliedShare;
    case EMythicFactionRelation::Friendly: return Tuning.FriendlyShare;
    case EMythicFactionRelation::Neutral: return Tuning.NeutralShare;
    case EMythicFactionRelation::Unfriendly: return Tuning.UnfriendlyShare;
    case EMythicFactionRelation::Hostile: return Tuning.HostileShare;
    }
    return Tuning.NeutralShare;
}

/** What they think of the culprit. Whom the culprit serves counts only as far as they do not serve the wronged side themselves. */
float ReadRegard(const UWorld& World, const FMythicEntityId& Witness, const FMythicEntityId& Culprit, float Loyalty) {
    float Score = 0.f;
    for (const auto& Reason : MythicRegard::InTruth(World, Witness, Culprit).Reasons) {
        const float Share = Reason.Why == EMythicRegardReason::Faction ? 1.f - FMath::Max(0.f, Loyalty)
            : Reason.Why == EMythicRegardReason::Standing ? UMythicRelationsAndLawSettings::Get().Testimony.NameShare
            : Reason.Why == EMythicRegardReason::Wanted ? 0.f : 1.f;
        Score += Reason.Weight * Share;
    }
    return FMath::Clamp(Score, -1.f, 1.f);
}

FMythicTestimony Judge(UMythicLivingWorldSubsystem& Living, const FMythicEntityId& Witness, const FWrong& Deed) {
    const auto& World = *Living.GetWorld();
    const auto& Policy = UMythicRelationsAndLawSettings::Get();
    const auto& Tuning = Policy.Testimony;
    const auto& Factions = *Living.GetFactionDatabase();
    const double Now = UMythicClockSubsystem::Now(World);
    const auto Person = FMythicNPCGenerator::FindPersonality(Living, Witness);
    const auto Vent = [&Person](EMythicVentChannel Channel) { return Person.VentWeights[static_cast<int32>(Channel)]; };
    const auto Serves = MythicRegard::FindAllegiance(World, Witness);

    FMythicTestimony Result;
    FMythicFactionMoralProfile Beliefs;
    const auto* Justice = World.GetSubsystem<UMythicJusticeSubsystem>();
    const bool bOfficer = Deed.Side.IsValid() && Justice && Justice->FindOffice(Witness) == Deed.Side;
    const auto Moral = UMythicWorldRecordSettings::Get().MoralVector(Deed.Act);
    // Officers go by the law, and everybody minds what is done to their own side.
    const auto Hurt = MythicCurrency::ResolveNpcFaction(World, Deed.Victim);
    const bool bOwn = Serves.IsValid() && (Hurt.IsValid() ? Hurt : Deed.Side) == Serves;
    const bool bMoved = bOfficer || bOwn || (Factions.GetFactionMoralProfile(Serves, Beliefs) && FMythicMoralSignature::EvaluateActionSeverity(Moral, Beliefs.Ideology,
        Beliefs.DisapproveThreshold, Beliefs.CondemnThreshold, Beliefs.HostileThreshold) != EMythicMoralSeverity::Ignore);
    Result.Wrong = FMath::Min(1.f, Deed.Crime->StandingLoss / Tuning.WorstLoss) * (bMoved ? 1.f : Tuning.UnmovedShare);

    Result.Duty = Vent(bOfficer ? EMythicVentChannel::Enforce : EMythicVentChannel::Report);
    Result.Loyalty = Deed.Side.IsValid() ? FindShare(Factions, Serves, Deed.Side) : Tuning.NeutralShare;
    const auto& Graph = *Living.GetSocialGraph();
    const auto* Tie = Graph.FindEdge(Witness, Deed.Victim);
    Result.Care = Deed.Victim == Witness ? 1.f : Tie ? Policy.BondRegard(Graph, *Tie, Now) : 0.f;
    Result.Regard = ReadRegard(World, Witness, Deed.Culprit, Result.Loyalty);
    const float Threatened = Living.GetPeople()->FindThreat(Witness, Deed.Culprit, Now);
    const float Danger = FMythicWorthRules::FindRisk(Living, Witness, Deed.Culprit);
    Result.Fear = Vent(EMythicVentChannel::Flee) * FMath::Max(Threatened, Danger * Tuning.StrangerFear);
    Result.Paid = Vent(EMythicVentChannel::Exploit) * FMath::Clamp(Deed.Paid / FMath::Max(1.f, Deed.Crime->Price * Policy.People.HushShare), 0.f, 1.f);
    Result.Will = Tuning.DutyWeight * Result.Wrong * Result.Duty * Result.Loyalty + Tuning.CareWeight * Result.Care
        - (Result.Regard > 0.f ? Tuning.RegardWeight : Tuning.SpiteWeight) * Result.Regard - Tuning.FearWeight * Result.Fear - Tuning.PaidWeight * Result.Paid;
    return Result;
}
}

bool FMythicVerdict::IsAbout(const FMythicBelief& Fact) const {
    if (Fact.Culprit != Culprit || Fact.Subject != Subject) return false;
    // People remember a killing as a death.
    return Fact.EventTag == Act || (Fact.IsDeath() && Act.MatchesTag(TAG_LIVINGWORLD_ACTION_VIOLENCE_KILL));
}

bool FMythicTestimony::IsWilling() const {
    return Will >= UMythicRelationsAndLawSettings::Get().Testimony.LeastWill;
}

FString FMythicTestimony::Describe() const {
    return FString::Printf(TEXT("will to tell %.2f (%s): wrong %.2f, duty %.2f, loyalty %.2f, care %.2f, regard for the culprit %.2f, fear %.2f, paid %.2f"),
        Will, IsWilling() ? TEXT("tells") : TEXT("keeps quiet"), Wrong, Duty, Loyalty, Care, Regard, Fear, Paid);
}

TOptional<FMythicTestimony> FMythicTestimony::Weigh(UMythicLivingWorldSubsystem& Living, const FMythicEntityId& Witness, const FMythicBelief& Fact) {
    const auto Act = Fact.IsDeath() ? TAG_LIVINGWORLD_ACTION_VIOLENCE_KILL.GetTag() : Fact.EventTag;
    const auto* Crime = Fact.Culprit.IsValid() ? UMythicRelationsAndLawSettings::Get().FindCrimeFor(Act) : nullptr;
    if (!Crime) return {};
    const auto& World = *Living.GetWorld();
    TOptional<FMythicTestimony> Case;
    if (const auto* Justice = World.GetSubsystem<UMythicJusticeSubsystem>()) {
        Justice->VisitCases(Witness, [&](const FMythicVerdict& Verdict) {
            if (!Verdict.IsAbout(Fact)) return;
            const auto Wish = Weigh(Living, Witness, Verdict);
            if (!Case || Wish.Will > Case->Will) Case = Wish;
        });
    }
    if (Case) return Case;
    auto Side = Fact.Subject.GetDomain() == EMythicEntityDomain::LivingWorld ? MythicCurrency::ResolveNpcFaction(World, Fact.Subject) : FMythicFactionId();
    if (!Side.IsValid()) Side = Living.GetTerritoryGrid()->GetDominantFaction(Fact.Cell);
    return Judge(Living, Witness, {Crime, Act, Fact.Culprit, Fact.Subject, Side, static_cast<float>(Fact.Paid)});
}

FMythicTestimony FMythicTestimony::Weigh(UMythicLivingWorldSubsystem& Living, const FMythicEntityId& Witness, const FMythicVerdict& Case, int32 Offer) {
    const auto* Crime = UMythicRelationsAndLawSettings::Get().FindCrime(Case.Crime);
    if (!Crime) return {};
    const auto* Known = Living.GetMinds()->FindFact(Witness, Case);
    const float Paid = Offer + (Known ? Known->Paid : 0);
    return Judge(Living, Witness, {Crime, Case.Act, Case.Culprit, Case.Subject, Case.Faction, Paid});
}
