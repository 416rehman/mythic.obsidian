#include "Misc/AutomationTest.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "Tests/LivingWorld/MythicDeathFixture.h"
#include "World/Ownership/MythicOwnership.h"
#include "World/LivingWorld/Morality/MoralSignature.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicTheftCrimeTest,
    "Mythic.Crime.Theft",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicTheftCrimeTest::RunTest(const FString &Parameters) {
    const FMythicMoralAction Theft = FMythicMoralSignature::MakeTheftActionMoralVector();
    const float TheftAxis = Theft.AxisValues[static_cast<int32>(EMythicMoralAxis::Theft)];
    const float Violence = Theft.AxisValues[static_cast<int32>(EMythicMoralAxis::Violence)];

    TestTrue(TEXT("theft vector: Theft axis > 0"), TheftAxis > 0.0f);
    TestEqual(TEXT("theft vector: Violence == 0"), Violence, 0.0f);

    const FMythicMoralAction Trespass = FMythicMoralSignature::MakeTrespassActionMoralVector();
    const float TrespassAuthority = Trespass.AxisValues[static_cast<int32>(EMythicMoralAxis::Authority)];
    const FMythicMoralAction Kill = FMythicMoralSignature::MakeKillActionMoralVector();
    const float KillViolence = Kill.AxisValues[static_cast<int32>(EMythicMoralAxis::Violence)];
    TestTrue(TEXT("theft |Theft| > trespass |Authority| (graver than a territorial step)"),
             FMath::Abs(TheftAxis) > FMath::Abs(TrespassAuthority));
    TestTrue(TEXT("theft |Theft| < kill |Violence| (a single lift is not a killing)"),
             FMath::Abs(TheftAxis) < FMath::Abs(KillViolence));

    FMythicIdeologyProfile LawAbiding;
    LawAbiding.GetAxisMutable(EMythicMoralAxis::Theft) = -1.0f;
    const EMythicMoralSeverity SevLaw = FMythicMoralSignature::EvaluateActionSeverity(
        Theft, LawAbiding, 0.2f, 0.5f, 0.8f);
    TestEqual(TEXT("theft vs anti-theft faction → Condemn (criminal charge)"),
              static_cast<int32>(SevLaw), static_cast<int32>(EMythicMoralSeverity::Condemn));

    FMythicIdeologyProfile Permissive;
    Permissive.GetAxisMutable(EMythicMoralAxis::Theft) = 1.0f;
    const EMythicMoralSeverity SevPermissive = FMythicMoralSignature::EvaluateActionSeverity(
        Theft, Permissive, 0.2f, 0.5f, 0.8f);
    TestEqual(TEXT("theft vs permissive faction → Ignore"),
              static_cast<int32>(SevPermissive), static_cast<int32>(EMythicMoralSeverity::Ignore));

    return true;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPropertyTest, "Mythic.Crime.Property",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPropertyTest::RunTest(const FString &) {
    FMythicDeathFixture Server;
    if (!Server.Open(*this)) return false;
    const auto &Living = *Server.Living;
    const auto Side = Server.Factions->FindTag(Server.Faction);
    const auto Place = FVector::ZeroVector;
    const auto Thief = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::PlayerCharacter, FGuid::NewGuid());
    const auto Neighbor = Server.Spawn(MythicTestIdentity::CivilianRole());
    const FMythicOwner Nobody;
    const auto Theirs = MythicProperty::FindOwner(Living, FMythicOwnership{EMythicPropertyOf::Faction, Side}, Place);
    TestTrue(TEXT("a faction owns what it was given"), Theirs.Faction == Server.Faction && !Theirs.Person.IsValid());
    TestFalse(TEXT("nobody owns the rest"), MythicProperty::FindOwner(Living, FMythicOwnership(), Place).IsOwned());
    TestTrue(TEXT("its people may take it"), MythicProperty::IsShared(Living, Theirs, Neighbor, Server.Faction));
    TestTrue(TEXT("a stranger who takes it steals"), MythicProperty::IsTheft(Living, Theirs, Thief));
    TestFalse(TEXT("nobody steals what is free for all"), MythicProperty::IsTheft(Living, Nobody, Thief));

    FMythicOwner Own;
    Own.Faction = Server.Faction;
    Own.Person = Neighbor;
    TestTrue(TEXT("one person's goods are theirs alone"), MythicProperty::IsTheft(Living, Own, Thief)
        && MythicProperty::IsShared(Living, Own, Neighbor, Server.Faction));

    TestEqual(TEXT("stolen goods remember the owner"), MythicProperty::FindStolenMark(Living, Theirs, Nobody, Thief, {}), Side);
    TestEqual(TEXT("moving them around does not wash them clean"), MythicProperty::FindStolenMark(Living, Nobody, Nobody, Thief, Side), Side);
    TestFalse(TEXT("giving them back does"), MythicProperty::FindStolenMark(Living, Nobody, Theirs, Thief, Side).IsValid());

    Server.Factions->GetFactionMutableByIndex(Server.Faction.Index)->FactionTag = {};
    Server.Factions->CommitWrites();
    TestTrue(TEXT("rebels without a name can be robbed as well"), MythicProperty::IsTheft(Living, Theirs, Thief)
        && MythicProperty::FindStolenMark(Living, Theirs, Nobody, Thief, Side) == Side);

    TGuardValue<bool> NoTheft(GetMutableDefault<UMythicRelationsAndLawSettings>()->bOwnershipCrimeEnabled, false);
    TestFalse(TEXT("the switch turns theft off"), MythicProperty::IsTheft(Living, Theirs, Thief));
    return true;
}
#endif
