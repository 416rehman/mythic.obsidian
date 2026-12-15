#if WITH_AUTOMATION_WORKER

#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "Misc/AutomationTest.h"
#include "Narrative/MythicQuestDefinition.h"
#include "World/LivingWorld/Crime/MythicFactionLawSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicFactionLawRulingsTest, "Mythic.LivingWorld.FactionLaw.IndependentAuthorities",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicFactionLawRulingsTest::RunTest(const FString &Parameters) {
    UMythicFactionDatabase *Factions = NewObject<UMythicFactionDatabase>();
    Factions->Initialize(NewObject<UMythicFactionDatabaseSettings>());
    auto RegisterFaction = [Factions](const TCHAR *Tag) {
        FMythicFactionData Data;
        Data.FactionTag = FGameplayTag::RequestGameplayTag(FName(Tag));
        return Factions->RegisterFaction(Data);
    };
    const FMythicFactionId Azrian = RegisterFaction(TEXT("Faction.AzrianRepublic"));
    const FMythicFactionId Blackrose = RegisterFaction(TEXT("Faction.BlackroseCompany"));
    const FMythicFactionId Freehands = RegisterFaction(TEXT("Faction.Freehands"));
    Factions->SetRelationship(Azrian, Blackrose, EMythicFactionRelation::Neutral);
    Factions->CommitWrites();

    FMythicFactionLawContext Context;
    Context.ActionTag = TAG_LIVINGWORLD_ACTION_VIOLENCE_KILL;
    Context.SubjectEntityId = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, FGuid::NewGuid());
    Context.TerritorialFaction = Blackrose;
    Context.TargetFaction = Blackrose;
    Context.TargetRole = MythicTestIdentity::SoldierRole();
    Context.DefaultCrimeKind = EMythicCrimeKind::Murder;

    FMythicFactionLawRule CommandRule;
    CommandRule.JusticeFaction = FGameplayTag::RequestGameplayTag(FName(TEXT("Faction.AzrianRepublic")));
    CommandRule.Action = Context.ActionTag;
    CommandRule.Authority = EMythicFactionLawAuthority::Command;
    CommandRule.Verdict = EMythicFactionLawVerdict::Allow;
    CommandRule.ServiceCombatant = EMythicFactionLawServiceCombatant::Required;
    TArray<FMythicFactionLawRule> Rules{CommandRule};

    UMythicFactionLawSubsystem::FServiceOrder Order;
    Order.Faction = Azrian;
    Order.OpposingFaction = Blackrose;
    Order.Kind = EMythicFactionServiceKind::Attached;

    auto Evaluate = [&](const UMythicFactionLawSubsystem::FServiceOrder *Service = nullptr) {
        return UMythicFactionLawSubsystem::EvaluateRules(Context, Rules, Factions, Service);
    };

    FMythicFactionLawDecision Decision = Evaluate(&Order);
    TestEqual(TEXT("The local authority keeps its own murder grade"), Decision.Territory.CrimeKind, EMythicCrimeKind::Murder);
    TestEqual(TEXT("An explicit command rule can allow combat without a hostile diplomatic relation"),
        Decision.Command.Verdict, EMythicFactionLawVerdict::Allow);
    TestEqual(TEXT("Attachment is recorded as formal service"), Decision.ServiceKind, EMythicFactionServiceKind::Attached);
    TestTrue(TEXT("The opposing military target is in the order's scope"), Decision.bServiceTargetInScope);

    Order.TargetRole = MythicTestIdentity::SoldierRole();
    Context.TargetRole = MythicTestIdentity::GuardRole();
    TestFalse(TEXT("An order limited to soldiers excludes the same faction's guards"), Evaluate(&Order).bServiceTargetInScope);
    Context.TargetRole = MythicTestIdentity::SoldierRole();
    Order.TargetRole = FGameplayTag();

    Factions->SetRelationship(Azrian, Blackrose, EMythicFactionRelation::Hostile);
    Factions->CommitWrites();
    TestEqual(TEXT("A hostile relationship alone gives no command authority"), Evaluate().Command.Verdict,
        EMythicFactionLawVerdict::NotApplicable);

    Context.TargetFaction = Freehands;
    Decision = Evaluate(&Order);
    TestEqual(TEXT("An active command still has jurisdiction over the service member's conduct"), Decision.Command.Faction.Index, Azrian.Index);
    TestFalse(TEXT("Another faction is outside the order's scope"), Decision.bServiceTargetInScope);
    TestEqual(TEXT("An order cannot be used against another faction"), Decision.Command.Verdict,
        EMythicFactionLawVerdict::NotApplicable);

    FMythicFactionLawRule ScopeCrime = CommandRule;
    ScopeCrime.Verdict = EMythicFactionLawVerdict::Crime;
    ScopeCrime.ServiceCombatant = EMythicFactionLawServiceCombatant::Any;
    ScopeCrime.RequiredFacts = FGameplayTagQuery::MakeQuery_MatchTag(
        FGameplayTag::RequestGameplayTag(FName(TEXT("Law.Fact.Service.TargetOutsideScope"))));
    Rules.Add(ScopeCrime);
    TestEqual(TEXT("Command can explicitly charge a service member's out-of-scope conduct"),
        Evaluate(&Order).Command.CrimeKind, EMythicCrimeKind::Murder);
    Rules.Pop();

    Context.TargetFaction = Blackrose;
    Context.TargetRole = MythicTestIdentity::CivilianRole();
    TestEqual(TEXT("Ordinary service grants no permission to kill a civilian"), Evaluate(&Order).Command.Verdict,
        EMythicFactionLawVerdict::NotApplicable);

    Order.DesignatedTargetId = Context.SubjectEntityId;
    FMythicFactionLawRule NamedRule = CommandRule;
    NamedRule.ServiceCombatant = EMythicFactionLawServiceCombatant::Excluded;
    NamedRule.bRequiresDesignatedTarget = true;
    NamedRule.TargetRole = MythicTestIdentity::CivilianRole();
    Rules.Add(NamedRule);
    TestEqual(TEXT("A separate explicit rule can permit the one named target"), Evaluate(&Order).Command.Verdict,
        EMythicFactionLawVerdict::Allow);
    Context.SubjectEntityId = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::LivingWorld, FGuid::NewGuid());
    TestEqual(TEXT("A named target order cannot apply to a different civilian"), Evaluate(&Order).Command.Verdict,
        EMythicFactionLawVerdict::NotApplicable);

    FMythicFactionLawRule MissionRule = CommandRule;
    MissionRule.JusticeFaction = FGameplayTag::RequestGameplayTag(FName(TEXT("Faction.BlackroseCompany")));
    MissionRule.Authority = EMythicFactionLawAuthority::Territory;
    MissionRule.ServiceCombatant = EMythicFactionLawServiceCombatant::Any;
    auto *Quest = NewObject<UMythicQuestDefinition>();
    MissionRule.RequiredMission = Quest;
    const FGameplayTag Night = FGameplayTag::RequestGameplayTag(FName(TEXT("Environment.Time.Night")));
    MissionRule.RequiredFacts = FGameplayTagQuery::MakeQuery_MatchTag(Night);
    Rules.Add(MissionRule);
    FGameplayTagContainer ActorFacts;
    ActorFacts.AddTag(Night);
    TArray<UMythicFactionLawSubsystem::FScopedMissionFact> Missions{{Azrian, Quest, {}}};
    Decision = UMythicFactionLawSubsystem::EvaluateRules(Context, Rules, Factions, nullptr, ActorFacts, Missions);
    TestEqual(TEXT("Another faction's mission grant gives no local exemption"), Decision.Territory.Verdict,
        EMythicFactionLawVerdict::Crime);
    Missions[0].Faction = Blackrose;
    Decision = UMythicFactionLawSubsystem::EvaluateRules(Context, Rules, Factions, nullptr, {}, Missions);
    TestEqual(TEXT("A day or unknown time does not satisfy a night rule"), Decision.Territory.Verdict, EMythicFactionLawVerdict::Crime);
    Decision = UMythicFactionLawSubsystem::EvaluateRules(Context, Rules, Factions, nullptr, ActorFacts, Missions);
    TestEqual(TEXT("The exact local mission grant and night facts satisfy the exemption"), Decision.Territory.Verdict,
        EMythicFactionLawVerdict::Allow);

    FMythicFactionLawRule CommandMission = MissionRule;
    CommandMission.JusticeFaction = CommandRule.JusticeFaction;
    CommandMission.Authority = EMythicFactionLawAuthority::Command;
    CommandMission.RequiredMission.Reset();
    CommandMission.RequiredFacts = FGameplayTagQuery::MakeQuery_MatchTag(
        FGameplayTag::RequestGameplayTag(FName(TEXT("Law.Fact.MissionAuthorized"))));
    Rules.Add(CommandMission);
    Missions[0].Faction = Azrian;
    Decision = UMythicFactionLawSubsystem::EvaluateRules(Context, Rules, Factions, nullptr, ActorFacts, Missions);
    TestEqual(TEXT("A single foreign mission issuer is the command authority without military service"), Decision.Command.Faction.Index, Azrian.Index);
    TestEqual(TEXT("A generic mission fact cannot authorize harm to a civilian"), Decision.Command.Verdict,
        EMythicFactionLawVerdict::NotApplicable);
    Rules.Last().RequiredMission = Quest;
    Decision = UMythicFactionLawSubsystem::EvaluateRules(Context, Rules, Factions, nullptr, ActorFacts, Missions);
    TestEqual(TEXT("Explicit authorization for this exact quest covers the civilian target in its scoped grant"),
        Decision.Command.Verdict, EMythicFactionLawVerdict::Allow);
    TestEqual(TEXT("Foreign mission permission leaves the territorial murder charge intact"), Decision.Territory.CrimeKind,
        EMythicCrimeKind::Murder);
    Decision = UMythicFactionLawSubsystem::EvaluateRules(Context, Rules, Factions, &Order, ActorFacts, Missions);
    TestEqual(TEXT("The same issuer's exact quest can authorize a target outside its military order"),
        Decision.Command.Verdict, EMythicFactionLawVerdict::Allow);
    Missions.Add({Freehands, Quest, {}});
    Decision = UMythicFactionLawSubsystem::EvaluateRules(Context, Rules, Factions, nullptr, ActorFacts, Missions);
    TestFalse(TEXT("Ambiguous foreign issuers produce no command ruling"), Decision.Command.Faction.IsValid());
    TestEqual(TEXT("Ambiguous issuers preserve the territorial charge"), Decision.Territory.CrimeKind, EMythicCrimeKind::Murder);

    Missions.Pop();
    Rules.Last().RequiredMission.Reset();
    Rules.Last().RequiredMissionId = TEXT("azrian.blackrose.patrol");
    Missions[0].NarrativeId = FStringView(TEXT("azrian.unrelated"));
    Decision = UMythicFactionLawSubsystem::EvaluateRules(Context, Rules, Factions, nullptr, ActorFacts, Missions);
    TestEqual(TEXT("Another imported quest with the same issuer cannot satisfy the mission rule"), Decision.Command.Verdict,
        EMythicFactionLawVerdict::NotApplicable);
    Missions[0].NarrativeId = FStringView(TEXT("azrian.blackrose.patrol"));
    Decision = UMythicFactionLawSubsystem::EvaluateRules(Context, Rules, Factions, nullptr, ActorFacts, Missions);
    TestEqual(TEXT("A runtime-imported quest can satisfy a law rule by stable authored ID"), Decision.Command.Verdict,
        EMythicFactionLawVerdict::Allow);
    return true;
}

#endif
