
#include "MythicSocialVerbs.h"
#include "AI/Party/PartySubsystem.h"
#include "MassCommonFragments.h"
#include "MassEntityView.h"
#include "Mass/MythicNpcAgent.h"
#include "Player/MythicFactionStandingComponent.h"
#include "Player/MythicPlayerState.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/LivingWorld/Acquaintance/MythicAcquaintanceComponent.h"
#include "World/LivingWorld/Crime/MythicCrimeConsequenceSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Settings/MythicRelationsAndLawSettings.h"

#define LOCTEXT_NAMESPACE "MythicSocial"

namespace {
    FORCEINLINE float Vent(const FMythicPersonalityFragment &P, EMythicVentChannel Ch) {
        const int32 Idx = static_cast<int32>(Ch);
        return (Idx >= 0 && Idx < static_cast<int32>(EMythicVentChannel::COUNT)) ? P.VentWeights[Idx] : 0.0f;
    }
}

FMythicSocialReactionResult UMythicSocialVerbLibrary::ResolveReaction(
    EMythicSocialVerb V,
    const FMythicPersonalityFragment &P,
    float Standing,
    float HostileThreshold,
    float FriendlyThreshold) {
    FMythicSocialReactionResult Out;
    const auto &Law = UMythicRelationsAndLawSettings::Get();
    const auto *Approach = Law.SocialApproaches.FindByPredicate([V](const auto &Row) { return Row.Verb == V; });
    if (!Approach) return Out;

    const float Fight = Vent(P, EMythicVentChannel::Fight);
    const float Flee = Vent(P, EMythicVentChannel::Flee);
    const float Submit = Vent(P, EMythicVentChannel::Submit);
    const float Enforce = Vent(P, EMythicVentChannel::Enforce);

    const bool bCowardly = FMath::Max(Flee, Submit) >= Law.CowerThreshold && Fight < Law.CowerThreshold;
    const bool bEnforcer = Enforce >= Law.GuardCallThreshold && Enforce >= Fight;

    switch (V) {
    case EMythicSocialVerb::Greet:
    case EMythicSocialVerb::Compliment: {
        if (Standing <= HostileThreshold) {
            Out.Reaction = EMythicSocialReaction::Cold;
        } else {
            Out.Reaction = Standing >= FriendlyThreshold || V == EMythicSocialVerb::Compliment
                ? EMythicSocialReaction::Warm : EMythicSocialReaction::Neutral;
            Out.StandingDelta = Approach->StandingChange;
        }
        break;
    }

    case EMythicSocialVerb::Provoke:
    case EMythicSocialVerb::Bully:
    case EMythicSocialVerb::Threaten: {
        Out.StandingDelta = Approach->StandingChange;
        if (Fight >= Approach->RetaliationThreshold) {
            Out.Reaction = EMythicSocialReaction::Angered;
            Out.bSetHostile = true;
        }
        else if (bEnforcer) {
            Out.Reaction = EMythicSocialReaction::CallGuards;
            Out.bAlertGuards = true;
        }
        else if (bCowardly) {
            Out.Reaction = EMythicSocialReaction::Intimidated;
        }
        else {
            Out.Reaction = EMythicSocialReaction::Cold;
        }
        break;
    }

    default:
        Out.Reaction = EMythicSocialReaction::Neutral;
        break;
    }

    return Out;
}

bool UMythicSocialVerbLibrary::Respond(AMythicPlayerState &Player, const FMythicEntityId &Speaker,
                                        EMythicSocialVerb Verb, FMythicSocialReactionResult &Result) {
    UWorld *World = Player.GetWorld();
    if (!World || !Player.HasAuthority() || Verb >= EMythicSocialVerb::COUNT) return false;
    auto *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto *Standing = Player.GetFactionStanding();
    auto *Known = Player.GetAcquaintanceComponent();
    const auto Row = MythicCurrency::ResolveNpc(*World, Speaker);
    const double Now = UMythicClockSubsystem::Now(*World);
    if (!Living || !Standing || !Known || !Living->CanRespond(Row, Speaker, Now)) return false;

    const auto &Identity = Row.GetFragmentData<FMythicIdentityFragment>();
    const auto Faction = Identity.GetFaction();
    FMythicFactionData Data;
    auto *Database = Living->GetFactionDatabase();
    if (!Database || !Database->GetFaction(Faction, Data)) return false;
    const auto *Traits = Row.GetFragmentDataPtr<FMythicPersonalityFragment>();
    const auto Personality = Traits ? *Traits : FMythicNPCGenerator::GeneratePersonality(Identity.GetNameSeed(),
        Data.Ideology, Living->GetRoleCatalog().Find(Identity.GetRoleTag()));
    Result = ResolveReaction(Verb, Personality, Standing->GetStanding(Faction),
                             Standing->GetHostileThreshold(), Standing->GetFriendlyThreshold());

    const auto Source = Player.GetPersistentEntityId();
    if (Result.bSetHostile) {
        auto *Fight = Row.GetFragmentDataPtr<FMythicNpcFightFragment>();
        if (!Fight || !Source.IsValid()) return false;
        if (auto *Parties = World->GetSubsystem<UMythicPartySubsystem>()) {
            Parties->RemoveCompanion(Player.GetCanonicalPlayerKey(), Speaker);
        }
        Fight->Remember(Source, Now, true);
    }
    if (Result.bAlertGuards) {
        const auto Origin = Row.GetFragmentData<FTransformFragment>().GetTransform().GetLocation();
        UMythicCrimeConsequenceSubsystem::DispatchGuardResponse(*World, Origin, Source, Faction);
    }

    if (Verb == EMythicSocialVerb::Compliment && Result.StandingDelta > 0.f) {
        const auto *Contact = Known->FindContact(Speaker);
        if (Contact && Contact->HasFlag(EMythicNpcRelationFlags::Complimented)) Result.StandingDelta = 0.f;
        else Known->ServerRecordInteraction(Speaker, Data.FactionTag, EMythicNpcInteraction::Complimented);
    }
    if (Result.StandingDelta != 0.f) Standing->ServerAdjustStanding(Faction, Result.StandingDelta);
    return true;
}

FText UMythicSocialVerbLibrary::DefaultBarkFor(EMythicSocialVerb V, EMythicSocialReaction Reaction) {
    switch (Reaction) {
    case EMythicSocialReaction::Warm:
        return LOCTEXT("Bark_Warm", "Well met, friend.");
    case EMythicSocialReaction::Cold:
        return LOCTEXT("Bark_Cold", "I've nothing to say to you.");
    case EMythicSocialReaction::Intimidated:
        return LOCTEXT("Bark_Intimidated", "P-please, I don't want any trouble!");
    case EMythicSocialReaction::Angered:
        return LOCTEXT("Bark_Angered", "You'll regret that!");
    case EMythicSocialReaction::CallGuards:
        return LOCTEXT("Bark_CallGuards", "Guards! Guards, over here!");
    case EMythicSocialReaction::Neutral:
    default:
        switch (V) {
        case EMythicSocialVerb::Greet:
            return LOCTEXT("Bark_Greet", "Hello there.");
        case EMythicSocialVerb::Compliment:
            return LOCTEXT("Bark_Compliment", "That's kind of you to say.");
        default:
            return LOCTEXT("Bark_NeutralHostile", "Watch yourself.");
        }
    }
}

#undef LOCTEXT_NAMESPACE
