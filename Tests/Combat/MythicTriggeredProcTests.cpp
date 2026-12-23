
#include "Misc/AutomationTest.h"

#include "GAS/Executions/MythicCombatRoll.h"

#include "GAS/Combat/MythicTriggerSpec.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/Combat/MythicTriggerState.h"
#include "Tests/Combat/MythicAbilityCombatFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicTriggeredProcTest,
    "Mythic.Combat.TriggeredProc.Rules",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicTriggeredProcTest::RunTest(const FString &Parameters) {
    using FCondition = FMythicTriggerCondition;

    {
        using namespace UE::MassAbilities;
        TGrantStore<int32> Grants;
        FEventBatch Events;
        const auto Grant = Grants.Give(1);
        uint64 Event = 0;
        const auto Send = [&](uint32 Every, float Chance, double Time, float Roll) {
            const FTrigger Rule{Every, FTimespan::FromSeconds(5.), MythicCombat::ClampProbability(Chance)};
            return Grants.Dispatch(Grant, 1, Events, ++Event, Rule, FTimespan::FromSeconds(Time), true,
                [Roll](uint64) { return Roll; }, [](uint64) { return true; });
        };
        TestTrue(TEXT("Zero chance misses"), Send(0, 0.f, 0., 0.f) == EDelivery::Missed);
        TestTrue(TEXT("An out-of-range roll misses"), Send(1, .25f, 0., .30f) == EDelivery::Missed);
        TestTrue(TEXT("The third event passes at time zero"), Send(3, .25f, 0., .20f) == EDelivery::Applied);
        TestTrue(TEXT("The fourth event counts"), Send(3, 1.f, 1., 0.f) == EDelivery::Counting);
        TestTrue(TEXT("Excess chance cannot bypass cooldown"), Send(5, 8.f, 4., 0.f) == EDelivery::CoolingDown);
        TestTrue(TEXT("The next third event lands at expiry"), Send(3, 1.f, 5., .999999f) == EDelivery::Applied);
    }
    {
        FMythicTriggerParty Owner, Other;
        Owner.Contact.MassEntity.Index = 1;
        Owner.Contact.MassEntity.SerialNumber = 1;
        FMythicTriggerSpec Rule;
        TestNull(TEXT("An absent other has no contact"), FMythicTriggerParty::ResolveTarget(Rule, Owner, Other));
        Rule.Target = EMythicTriggerTarget::Self;
        TestTrue(TEXT("Self resolves a wearer without an actor"), FMythicTriggerParty::ResolveTarget(Rule, Owner, Other) == &Owner);
    }

    // Conditions. Every field defaults to "no gate", so a clause that authors none behaves as one without.
    {
        const FGameplayTagContainer Empty;
        FGameplayTagContainer World;
        World.AddTag(FGameplayTag::RequestGameplayTag(FName("Environment.Weather.Snow"), false));
        World.AddTag(FGameplayTag::RequestGameplayTag(FName("Environment.Time.Night"), false));

        FMythicTriggerCondition None;
        TestTrue(TEXT("a default condition is no gate"), None.Matches(World, Empty, Empty, Empty, 1.0f, 1.0f));
        TestTrue(TEXT("a default condition ignores health entirely"), None.Matches(Empty, Empty, Empty, Empty, 0.01f, 0.01f));

        FMythicTriggerCondition Snow;
        Snow.RequiredWorldTag = FGameplayTag::RequestGameplayTag(FName("Environment.Weather.Snow"), false);
        TestTrue(TEXT("the snow tag is registered, or this whole block proves nothing"), Snow.RequiredWorldTag.IsValid());
        TestTrue(TEXT("a weather gate opens in that weather"), Snow.Matches(World, Empty, Empty, Empty, 1.0f, 1.0f));
        TestFalse(TEXT("a weather gate stays shut with no world state"), Snow.Matches(Empty, Empty, Empty, Empty, 1.0f, 1.0f));

        FMythicTriggerCondition Rain;
        Rain.RequiredWorldTag = FGameplayTag::RequestGameplayTag(FName("Environment.Weather.Rain"), false);
        TestFalse(TEXT("a rain gate stays shut while it snows"), Rain.Matches(World, Empty, Empty, Empty, 1.0f, 1.0f));

        // Authoring the parent gates on any weather, matching FMythicWeatherDamageMod.
        FMythicTriggerCondition AnyWeather;
        AnyWeather.RequiredWorldTag = FGameplayTag::RequestGameplayTag(FName("Environment.Weather"), false);
        TestTrue(TEXT("the parent tag gates on any weather"), AnyWeather.Matches(World, Empty, Empty, Empty, 1.0f, 1.0f));

        // Proficiency tracks ride on the event payload, which is how a talent keys off fishing not mining.
        FGameplayTagContainer FishingEvent;
        FishingEvent.AddTag(FGameplayTag::RequestGameplayTag(FName("Proficiency.Fishing"), false));

        FMythicTriggerCondition Fishing;
        Fishing.RequiredEventTag = FGameplayTag::RequestGameplayTag(FName("Proficiency.Fishing"), false);
        TestTrue(TEXT("the fishing track is registered, or this block proves nothing"), Fishing.RequiredEventTag.IsValid());
        TestTrue(TEXT("a fishing gate opens on a fishing event"),
                 Fishing.Matches(Empty, FishingEvent, Empty, Empty, 1.0f, 1.0f));
        TestFalse(TEXT("a fishing gate stays shut on an event carrying nothing"),
                  Fishing.Matches(Empty, Empty, Empty, Empty, 1.0f, 1.0f));

        FMythicTriggerCondition Mining;
        Mining.RequiredEventTag = FGameplayTag::RequestGameplayTag(FName("Proficiency.Mining"), false);
        TestFalse(TEXT("a mining gate stays shut on a fishing event"),
                  Mining.Matches(Empty, FishingEvent, Empty, Empty, 1.0f, 1.0f));

        // The parent tag keys off any kind of work at all, which is what Scholar's Edge describes.
        FMythicTriggerCondition AnyWork;
        AnyWork.RequiredEventTag = FGameplayTag::RequestGameplayTag(FName("Proficiency"), false);
        TestTrue(TEXT("the parent track gates on any work"),
                 AnyWork.Matches(Empty, FishingEvent, Empty, Empty, 1.0f, 1.0f));

        // Cornered Beast: "Below half your life, every blow tears deeper."
        FMythicTriggerCondition Cornered;
        Cornered.SourceHealthMax = 0.5f;
        TestTrue(TEXT("a wounded owner passes a below-half gate"), Cornered.Matches(Empty, Empty, Empty, Empty, 0.4f, 1.0f));
        TestFalse(TEXT("a healthy owner fails a below-half gate"), Cornered.Matches(Empty, Empty, Empty, Empty, 0.9f, 1.0f));
        TestTrue(TEXT("exactly half passes a below-half gate"), Cornered.Matches(Empty, Empty, Empty, Empty, 0.5f, 1.0f));

        // Executioner: "Anything already dying takes a killing blow."
        FMythicTriggerCondition Dying;
        Dying.TargetHealthMax = 0.2f;
        TestTrue(TEXT("a dying target passes an execute gate"), Dying.Matches(Empty, Empty, Empty, Empty, 1.0f, 0.15f));
        TestFalse(TEXT("a healthy target fails an execute gate"), Dying.Matches(Empty, Empty, Empty, Empty, 1.0f, 0.5f));

        // Envious Edge: "The first blow against an unbloodied foe bites far deeper."
        FMythicTriggerCondition Unbloodied;
        Unbloodied.TargetHealthMin = 1.0f;
        TestTrue(TEXT("an untouched target passes an unbloodied gate"), Unbloodied.Matches(Empty, Empty, Empty, Empty, 1.0f, 1.0f));
        TestFalse(TEXT("a scratched target fails an unbloodied gate"), Unbloodied.Matches(Empty, Empty, Empty, Empty, 1.0f, 0.99f));

        // An actor with no health reads as full, so a below-half gate cannot fire on something that cannot bleed.
        TestFalse(TEXT("something with no health fails a below-half gate"),
                  Cornered.Matches(Empty, Empty, Empty, Empty, FMythicTriggerParty{}.Health, 1.0f));
    }

    // Facing, measured from the other party's forward vector toward the owner, so Behind means their back is to us.
    {
        const FVector North(1, 0, 0);
        const float Bound = 0.707f;

        TestEqual(TEXT("standing where they are looking is front"),
                  FCondition::ResolveFacing(North, FVector(1, 0, 0), Bound), EMythicTriggerFacing::Front);
        TestEqual(TEXT("standing at their back is behind"),
                  FCondition::ResolveFacing(North, FVector(-1, 0, 0), Bound), EMythicTriggerFacing::Behind);
        TestEqual(TEXT("standing off their shoulder is a flank"),
                  FCondition::ResolveFacing(North, FVector(0, 1, 0), Bound), EMythicTriggerFacing::Flank);
        TestEqual(TEXT("the other shoulder is also a flank"),
                  FCondition::ResolveFacing(North, FVector(0, -1, 0), Bound), EMythicTriggerFacing::Flank);

        TestEqual(TEXT("just inside the front arc is front"),
                  FCondition::ResolveFacing(North, FVector(0.8f, 0.2f, 0), Bound), EMythicTriggerFacing::Front);
        TestEqual(TEXT("just outside it is a flank"),
                  FCondition::ResolveFacing(North, FVector(0.6f, 0.8f, 0), Bound), EMythicTriggerFacing::Flank);

        // A wider arc swallows what was a flank; a narrower one gives it back.
        TestEqual(TEXT("a wide arc counts a shoulder as front"),
                  FCondition::ResolveFacing(North, FVector(0.6f, 0.8f, 0), 0.5f), EMythicTriggerFacing::Front);
        TestEqual(TEXT("a narrow arc does not"),
                  FCondition::ResolveFacing(North, FVector(0.9f, 0.4f, 0), 0.99f), EMythicTriggerFacing::Flank);

        // Degenerate input has no arc, and must not satisfy a clause that asked for one.
        TestEqual(TEXT("actors on the same spot have no arc"),
                  FCondition::ResolveFacing(North, FVector::ZeroVector, Bound), EMythicTriggerFacing::Any);
        TestEqual(TEXT("an actor with no orientation has no arc"),
                  FCondition::ResolveFacing(FVector::ZeroVector, North, Bound), EMythicTriggerFacing::Any);

        TestTrue(TEXT("a clause asking for nothing accepts any arc"),
                 FCondition::PassesFacing(EMythicTriggerFacing::Any, EMythicTriggerFacing::Flank));
        TestTrue(TEXT("a behind clause accepts behind"),
                 FCondition::PassesFacing(EMythicTriggerFacing::Behind, EMythicTriggerFacing::Behind));
        TestFalse(TEXT("a behind clause rejects front"),
                  FCondition::PassesFacing(EMythicTriggerFacing::Behind, EMythicTriggerFacing::Front));
        TestFalse(TEXT("a behind clause rejects an unknown arc rather than passing by accident"),
                  FCondition::PassesFacing(EMythicTriggerFacing::Behind, EMythicTriggerFacing::Any));
    }

    // Resistance. A talent must not ignore a resistance that a weapon proc respects.
    {
        TestEqual(TEXT("no resistance lets everything through"), MythicCombat::SurviveChanceFromResistance(0.0f), 1.0f);
        TestEqual(TEXT("half resistance halves the chance"), MythicCombat::SurviveChanceFromResistance(0.5f), 0.5f);
        TestEqual(TEXT("full resistance is immunity"), MythicCombat::SurviveChanceFromResistance(1.0f), 0.0f);

        // Resistances are rolled fractions and stack, so one above 1 is reachable exactly as dodge was.
        TestEqual(TEXT("resistance beyond full is still immunity, not negative"),
                  MythicCombat::SurviveChanceFromResistance(3.0f), 0.0f);
        TestFalse(TEXT("a fully resistant target is never affected"),
                  MythicCombat::RollSucceeds(MythicCombat::SurviveChanceFromResistance(1.0f), 0.0f));
        TestTrue(TEXT("an unresistant target is always affected"),
                 MythicCombat::RollSucceeds(MythicCombat::SurviveChanceFromResistance(0.0f), 0.999999f));
    }

    FMythicTriggerSpec Rule;
    Rule.TriggerEvent = GAS_EVENT_KILL;
    TestFalse(TEXT("An event alone cannot grant a status"), Rule.CanApplyToMass());
    Rule.StatusToApply = FGameplayTag::RequestGameplayTag(TEXT("Status.Type.Burn"));
    TestTrue(TEXT("A rule with an event and status applies to a player or NPC"), Rule.CanApplyToMass());
    Rule.TriggerEvent = {};
    TestFalse(TEXT("A status needs an event to listen for"), Rule.CanApplyToMass());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicTriggerLoopTest, "Mythic.Combat.TriggeredProc.StopsAtItsStart",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

/** Three wearers whose talents each set off the next. The chain ends when it returns to the first. */
bool FMythicTriggerLoopTest::RunTest(const FString &) {
    FAbilityCombatFixture Fixture;
    FMythicTriggerSpec Rule;
    Rule.TriggerEvent = GAS_EVENT_KILL;
    Rule.Target = EMythicTriggerTarget::Self;
    struct FWearer {
        FMythicTriggerParty Party;
        FMythicTriggerState Talent;
    };
    TArray<TUniquePtr<FWearer>> Wearers;
    for (int32 I = 0; I < 3; ++I) {
        auto &Wearer = *Wearers.Add_GetRef(MakeUnique<FWearer>());
        Wearer.Party.ReadActor(*Fixture.Combatant()->GetOwner());
        if (!TestTrue(TEXT("the talent binds"), Wearer.Talent.Bind(MakeArrayView(&Rule, 1), TEXT("Loop"),
                [](FGameplayTag, float Amount) { return Amount; }, FGuid::NewGuid()))) return false;
    }

    const FMythicTriggerParty Nobody;
    const auto &NoFacets = FGameplayTagContainer::EmptyContainer;
    FMythicReactionPath Path;
    for (int32 Step = 0; Step <= Wearers.Num(); ++Step) {
        auto &Wearer = *Wearers[Step % Wearers.Num()];
        const FMythicTriggerEvent Kill{*Fixture.World, GAS_EVENT_KILL, NoFacets, Wearer.Party, Nobody,
            MythicCombat::ReserveHit(nullptr, Wearer.Party.Contact.Actor.Get()), 0, false, Path};
        int32 Applied = 0;
        FMythicReactionPath Next;
        Wearer.Talent.Fire(0, Rule, Kill, [&](FMythicCombatQueryHit &Hit, float, uint32, float, const FMythicReactionPath &Child) {
            TestTrue(TEXT("the talent lands on its wearer"), Hit.Actor == Wearer.Party.Contact.Actor);
            Next = Child;
            ++Applied;
            return true;
        });
        const bool bReturned = Step == Wearers.Num();
        TestEqual(TEXT("each talent fires once in a chain"), Applied, bReturned ? 0 : 1);
        if (bReturned) break;
        TestEqual(TEXT("the chain remembers every talent it passed"), Next.Num(), Step + 1);
        Path = Next;
    }
    return true;
}
