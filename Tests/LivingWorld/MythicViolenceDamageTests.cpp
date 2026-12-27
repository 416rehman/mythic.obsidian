#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "GAS/Abilities/MythicAbilityActionTypes.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicCombatSettings.h"
#include "Tests/Combat/MythicMassHit.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "World/LivingWorld/Crime/MythicJusticeSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"

namespace {
bool ExerciseViolence(FAutomationTestBase &Test, FMythicNpcTestWorld &Fixture) {
    auto &Living = *Fixture.Living;
    const auto *Justice = Fixture.World->GetSubsystem<UMythicJusticeSubsystem>();
    const auto Faction = MythicTestIdentity::CivicFaction(Living);
    if (!Justice || !Fixture.SpawnPlayer()) return false;
    auto &Player = *Fixture.Player->GetCombatComponent();
    FMassEntityHandle People[3];
    for (auto &Person : People) {
        Person = MythicTestIdentity::SpawnNpc(Living, MythicTestIdentity::CivilianRole(), Faction);
        if (!Test.TestTrue(TEXT("A civilian enters the world"), Person.IsSet())) return false;
        Fixture.Entities.Add(Person);
    }
    const auto [Civilian, Ambusher, Bystander] = People;
    TGuardValue<float> NoDodge(GetMutableDefault<UMythicCombatSettings>()->MaxDodgeChance, 0.f);
    const auto Decisions = [&] { return Justice->GetReviews(); };
    const auto Charged = [](const FMythicLawReview &Review, const TCHAR *Crime) {
        const auto Tag = FGameplayTag::RequestGameplayTag(Crime);
        return Review.Reports.ContainsByPredicate([&Tag](const auto &Report) { return Report.Verdict.Crime == Tag; });
    };
    const int32 Baseline = Decisions().Num();
    constexpr float Tap = 10.f;

    const auto First = MythicMassHit::PlayerHitsNpc(Living, Player, Civilian, Tap);
    if (!Test.TestTrue(TEXT("the civilian loses health"), First.bAccepted && First.HealthLost > 0.f)) return false;
    MythicMassHit::NpcHitsPlayer(Living, Civilian, *Fixture.Pawn, Tap);
    MythicMassHit::PlayerHitsNpc(Living, Player, Civilian, Tap);
    if (!Test.TestEqual(TEXT("one assault is recorded despite the victim fighting back and a repeat strike"),
        Decisions().Num(), Baseline + 1)) return false;
    const auto Assault = Decisions().Last();
    Test.TestTrue(TEXT("first hit is unlawful assault"), Assault.Disposition == EMythicViolenceDisposition::Unlawful
        && Charged(Assault, TEXT("Crime.Assault")));
    Test.TestEqual(TEXT("first hit is an attack action"), Assault.Decision.ActionTag, FGameplayTag(TAG_LIVINGWORLD_ACTION_VIOLENCE_ATTACK));
    Test.TestTrue(TEXT("assault has a stable incident ID"), Assault.Incident.IsValid());

    const auto Wounded = Fixture.Read(Civilian);
    const float Lethal = Wounded.MaxHealth * 10.f;
    const auto Kill = MythicMassHit::PlayerHitsNpc(Living, Player, Civilian, Lethal, true);
    const auto *Corpse = Fixture.FindCorpse(Wounded.Subject);
    if (!Test.TestTrue(TEXT("the last strike kills the civilian"), Kill.bKilled && Corpse)) return false;
    const auto &Killed = Corpse->KillContext;
    Test.TestEqual(TEXT("all three strikes count toward the corpse's quality"), Killed.HitsTaken, 3);
    Test.TestTrue(TEXT("the corpse remembers a critical killing blow"), Killed.bCriticalKill);
    Test.TestTrue(TEXT("overkill is the damage past the health that was left"), Killed.OverkillFraction > 0.f
        && Killed.OverkillFraction <= (Kill.Attempted - Kill.HealthLost) / Wounded.MaxHealth + UE_KINDA_SMALL_NUMBER);
    const auto Murder = Decisions().Last();
    Test.TestEqual(TEXT("a lethal follow-up records only the death"), Decisions().Num(), Baseline + 2);
    Test.TestTrue(TEXT("civilian death escalates to murder"), Murder.Disposition == EMythicViolenceDisposition::Unlawful
        && Charged(Murder, TEXT("Crime.Murder")));
    Test.TestEqual(TEXT("death reuses the assault incident"), Murder.Incident, Assault.Incident);
    Test.TestEqual(TEXT("death retains the assault's legal jurisdiction"), Murder.Decision.Territory.Faction.Index, Assault.Decision.Territory.Faction.Index);

    if (!Test.TestTrue(TEXT("the ambusher strikes the player first"),
        MythicMassHit::NpcHitsPlayer(Living, Ambusher, *Fixture.Pawn, Tap).Lost > 0.f)) return false;
    MythicMassHit::PlayerHitsNpc(Living, Player, Ambusher, Lethal);
    Test.TestEqual(TEXT("killing the ambusher in one blow records only the kill"), Decisions().Num(), Baseline + 3);
    Test.TestTrue(TEXT("an NPC who strikes first can be killed in self-defense"),
        Decisions().Last().Disposition == EMythicViolenceDisposition::SelfDefense);

    MythicMassHit::PlayerHitsNpc(Living, Player, Bystander, Lethal);
    const auto Unprovoked = Decisions().Last();
    Test.TestEqual(TEXT("an unprovoked kill in one blow records only the kill"), Decisions().Num(), Baseline + 4);
    Test.TestTrue(TEXT("it is still murder"), Charged(Unprovoked, TEXT("Crime.Murder")));
    Test.TestEqual(TEXT("it is recorded as a kill"), Unprovoked.Decision.ActionTag, FGameplayTag(TAG_LIVINGWORLD_ACTION_VIOLENCE_KILL));
    Test.TestNotEqual(TEXT("a different victim receives a different incident ID"), Unprovoked.Incident, Assault.Incident);
    return true;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicViolenceDamageTest, "Mythic.LivingWorld.Crime.AcceptedViolenceDamage",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicViolenceDamageTest::RunTest(const FString &) {
    return RunNpcTest(*this, ExerciseViolence);
}

#endif
