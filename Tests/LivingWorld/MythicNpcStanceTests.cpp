#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/World.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "MassEntityManager.h"
#include "Settings/MythicDecisionSettings.h"
#include "Settings/MythicDirectorSettings.h"
#include "Settings/MythicIdentitySettings.h"
#include "Settings/MythicKnowledgeSettings.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/EnvironmentController/EnvironmentTags.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNpcStanceTest, "Mythic.LivingWorld.Relations.ObservedStance",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNpcStanceTest::RunTest(const FString&) {
    using namespace MythicNpcSpawner;
    using EMode = EMythicEncounterMode;
    using ELayer = EMythicStanceLayer;
    const auto Catalog = LoadKinds(EAudit::References);
    for (const auto& Error : Catalog.Errors) AddError(Error);
    if (!Catalog.Errors.IsEmpty()) return false;
    const auto& Relations = Catalog.KindRelations;
    const auto& Tuning = MythicEncounter::GetTuning();
    const auto& Decisions = UMythicDecisionSettings::Get();
    const auto Human = UMythicIdentitySettings::Get().RoleKind;
    const auto Wolf = FGameplayTag::RequestGameplayTag(TEXT("Npc.Kind.Wolf"));
    const auto Bear = FGameplayTag::RequestGameplayTag(TEXT("Npc.Kind.Bear"));
    const auto Goat = FGameplayTag::RequestGameplayTag(TEXT("Npc.Kind.Goat.Plains"));
    const auto Bandit = FGameplayTag::RequestGameplayTag(TEXT("NPC.Role.Bandit"));
    const auto Deer = FGameplayTag::RequestGameplayTag(TEXT("Npc.Kind.Deer"));
    const auto Rabbit = FGameplayTag::RequestGameplayTag(TEXT("Npc.Kind.Rabbit"));
    const auto Ghoul = FGameplayTag::RequestGameplayTag(TEXT("Npc.Kind.Ghoul"));
    const auto Undead = FGameplayTag::RequestGameplayTag(TEXT("Npc.Trait.Undead"));
    for (const auto Kind : {Human, Wolf, Bear, Goat, Deer, Rabbit, Ghoul}) {
        if (!TestTrue(*Kind.ToString(), Catalog.Find(Kind) != nullptr)) return false;
    }
    const auto Stance = [&](FGameplayTag Observer, FGameplayTag Target, FMythicRegard Regard = {}) {
        return Relations.Resolve(Relations.Find(Observer), Relations.Find(Target), Regard);
    };
    const auto Bias = [&](FGameplayTag Kind, const FGameplayTagContainer& Conditions, FGameplayTag Role = {}) {
        return Decisions.EncounterBias(Kind, Role, Catalog.Find(Kind)->Traits, Conditions);
    };
    FGameplayTagContainer Day, Night;
    Day.AddTag(Environment_Time_Afternoon);
    Night.AddTag(Environment_Time_Night);
    auto Winter = Night;
    Winter.AddTag(Environment_Season_Winter);
    const auto Daylight = Bias(Wolf, Day);
    const auto Darkness = Bias(Wolf, Night);
    const auto Cold = Bias(Wolf, Winter);
    TestTrue(TEXT("Season stacks with the activity trait"), Daylight.Appetite < Darkness.Appetite
        && Darkness.Appetite < Cold.Appetite && Daylight.Caution > Darkness.Caution);
    TestTrue(TEXT("Roles can modify a shared kind"), Bias(Human, Day, Bandit).Caution < Bias(Human, Day).Caution);
    TestTrue(TEXT("An unaffiliated traveller has standing"), Bias(Human, Day).Standing > 0.f);
    TestTrue(TEXT("A family bond removes pack rivalry"), Stance(Wolf, Wolf, {0.f, 0.f, true}).Weights.Competition == 0.f
        && Stance(Wolf, Wolf).Weights.Competition > 0.f);
    const auto& Knowledge = UMythicKnowledgeSettings::Get();
    const auto& Law = UMythicRelationsAndLawSettings::Get();
    auto* Graph = NewObject<UMythicSocialGraph>();
    Graph->Initialize(Knowledge.SocialMaxEdgesPerEntity, Knowledge.SocialPruneStrengthThreshold, Knowledge.SocialEdgeDecayRate);
    auto Manager = MakeShared<FMassEntityManager>(NewObject<UWorld>());
    FMassEntityManagerStorageInitParams Params(TInPlaceType<FMassEntityManager_InitParams_Concurrent>{},
        FMassEntityManager_InitParams_Concurrent{1024, 64});
    Manager->Initialize(Params);
    const UScriptStruct* Composition[] = {FMythicIdentityFragment::StaticStruct()};
    const auto Archetype = Manager->CreateArchetype(MakeArrayView(Composition));
    const auto A = Manager->CreateEntity(Archetype);
    const auto B = Manager->CreateEntity(Archetype);
    Graph->AddOrStrengthenEdge(A, B, EMythicSocialRelation::Friend, 1.f, 0., {});
    Graph->AddOrStrengthenEdge(B, A, EMythicSocialRelation::Rival, 1.f, 0., {});
    const auto Memory = [&](FMassEntityHandle Observer, double Time) {
        const auto Edges = Graph->Outgoing(Observer);
        return Edges.Num() == 1 ? Law.BondRegard(*Graph, Edges[0], Time) : 0.f;
    };
    const auto Bond = Stance(Wolf, Human, {0.f, Memory(A, 0.)});
    TestTrue(TEXT("A personal bond can suppress predation"), Bond.Layer == ELayer::Memory && Bond.Weights.Predation == 0.f);
    const auto Rival = Stance(Human, Human, {0.f, Memory(B, 0.)});
    TestTrue(TEXT("An individual grudge can outlast a truce"), Rival.Layer == ELayer::Memory && Rival.Grievance > 0.f);
    TestTrue(TEXT("A grievance fades with the underlying memory"), Memory(B, 0.) < Memory(B, Knowledge.SocialPruneIntervalSeconds));
    Manager->DestroyEntity(A);
    Manager->DestroyEntity(B);
    Manager->Deinitialize();

    const auto* Settings = UMythicWorldSimulationSettings::Get().FactionSettings.LoadSynchronous();
    if (!TestNotNull(TEXT("Faction data"), Settings)) return false;
    const auto Roles = LoadRoles(Settings, Catalog.RoleKind, EAudit::References);
    for (const auto& Error : Roles.Errors) AddError(Error);
    const auto* Role = Roles.Find(Bandit);
    if (!TestTrue(TEXT("The bandit role has a faction"), Role && Role->Archetype.RequiredFactionTags.HasTagExact(Roles.EnemyFaction))) return false;
    auto* Database = NewObject<UMythicFactionDatabase>();
    Database->Initialize(Settings);
    const auto Enemy = Database->FindFactionId(Roles.EnemyFaction);
    const float Regard = UMythicFactionDatabase::FReadScope(*Database).RegardFor(Enemy, nullptr);
    const auto Grudge = Stance(Human, Human, {Regard});
    TestTrue(TEXT("Bandit danger comes from the authored faction"), Grudge.Layer == ELayer::Faction && Grudge.Grievance > 0.f);
    TestTrue(TEXT("Neutral travellers have no inherited grudge"), Stance(Human, Human).Grievance == 0.f);

    const auto& Director = UMythicDirectorSettings::Get();
    const auto* Raider = Roles.FindAssignment(Director.FarmRaids.RaidAssignment);
    const auto* Ambusher = Roles.FindAssignment(Director.CampEvents.AmbushAssignment);
    const auto* Merchant = Roles.FindAssignment(Director.CampEvents.MerchantAssignment);
    if (!TestTrue(TEXT("Two jobs share a role and faction"), Raider && Ambusher && Merchant && Raider->Role == Ambusher->Role
        && Raider->Faction == Ambusher->Faction && Raider->Assignment != Ambusher->Assignment)) return false;
    const auto Employer = Database->FindFactionId(Merchant->Faction);
    const auto Raid = Database->RegardBetween(Enemy, Employer, Raider);
    const auto Ambush = Database->RegardBetween(Enemy, Employer, Ambusher);
    const auto Ally = Database->RegardBetween(Enemy, Enemy, Raider);
    TestTrue(TEXT("Willingness depends on both job and opponent"), Raid.FightBias > Ambush.FightBias
        && Raid.Faction < 0.f && Ambush.Faction < 0.f && Ally.FightBias == 0.f);
    TestTrue(TEXT("Jobs preserve a shared faction bond"), Ally.Faction > 0.f);
    const auto Colleague = Database->RegardBetween(Employer, Employer, Merchant);
    TestTrue(TEXT("A merchant can prefer retreat even against a fellow citizen"), Colleague.Faction > 0.f && Colleague.FightBias < 0.f);
    const auto RaidView = Stance(Human, Human, Raid);
    const auto AmbushView = Stance(Human, Human, Ambush);

    float Hunger = .9f;
    const auto Evaluate = [&](FMythicEncounterUtilityInput Input, const FMythicStance& View, const FMythicEncounterBias& Activity,
                              float Strength, float Opposition) {
        Input.HuntDrive = Activity.HuntDrive(Hunger);
        Input.ReadStance(View, Activity, Tuning.Utility);
        const auto Odds = MythicEncounter::Assess(Input.Threat, 0.f, Strength, Opposition, Tuning);
        Input.Risk = Odds.Risk;
        Input.Advantage = Odds.Advantage;
        return ChooseMythicEncounterUtility(Input, Tuning);
    };
    FMythicEncounterUtilityInput Encounter;
    Encounter.bCanEngage = Encounter.bSeen = true;
    Encounter.Proximity = .92f;
    const float Pack = 1.f + 5.f * Tuning.Utility.NearbySupportWeight;
    const auto Traveller = Stance(Wolf, Human);
    TestTrue(TEXT("Hunger makes prey worth pursuing"), Evaluate(Encounter, Stance(Wolf, Goat), Cold, 1.f, 1.f).Mode == EMode::Hunt);
    TestTrue(TEXT("A wolf hunts a rabbit"), Evaluate(Encounter, Stance(Wolf, Rabbit), Daylight, 1.f, 1.f).Mode == EMode::Hunt);
    TestTrue(TEXT("A deer runs from a lone wolf"), Evaluate(Encounter, Stance(Deer, Wolf), Bias(Deer, Day), 1.f, 1.f).Mode == EMode::Flee);
    TestTrue(TEXT("An outmatched prey flees"), Evaluate(Encounter, Stance(Goat, Wolf), Bias(Goat, Day), 1.f, Pack).Mode == EMode::Flee);
    TestTrue(TEXT("A hungry pack pursues one traveller on a winter night"), Evaluate(Encounter, Traveller, Cold, Pack, 1.f).Mode == EMode::Hunt);
    TestFalse(TEXT("The same pack passes a group by day"), Evaluate(Encounter, Traveller, Daylight, Pack, Pack).Mode == EMode::Hunt);
    Encounter.bTargetShowsFire = true;
    TestFalse(TEXT("A visible fire deters pursuit"), Evaluate(Encounter, Traveller, Cold, Pack, 1.f).Mode == EMode::Hunt);
    Encounter.bTargetShowsFire = false;
    Hunger = 0.f;
    TestFalse(TEXT("A fed pack leaves both travellers and raiders alone"), Evaluate(Encounter, Traveller, Cold, Pack, 1.f).Mode == EMode::Hunt);
    const auto Restless = Bias(Ghoul, Night);
    const auto ByDay = Bias(Ghoul, Day);
    TestTrue(TEXT("Daylight weakens the hunt"), ByDay.Appetite < Restless.Appetite);
    for (const auto& Kind : Catalog.Definitions) {
        const auto Target = Kind->Profile.KindTag;
        const auto Reaction = Evaluate(Encounter, Stance(Ghoul, Target), Restless, 1.f, 1.f);
        TestEqual(FString::Printf(TEXT("A fed ghoul hunts living prey only, facing %s"), *Target.ToString()),
            Reaction.Mode == EMode::Hunt, !Kind->Traits.HasTag(Undead));
    }
    Encounter.bTargetShowsFire = true;
    TestTrue(TEXT("An exposed flame can drive a ghoul back"),
        Evaluate(Encounter, Stance(Ghoul, Human), Restless, 1.f, 1.f).Mode == EMode::Flee);
    Encounter.bTargetShowsFire = false;
    TestTrue(TEXT("The faction can motivate an attack"), Evaluate(Encounter, Grudge, Bias(Human, Day, Bandit), 1.f, 1.f).Mode == EMode::Defend);
    const auto Activity = Bias(Human, Day, Bandit);
    const auto Bold = Evaluate(Encounter, RaidView, Activity, Pack, 1.f);
    const auto Cautious = Evaluate(Encounter, AmbushView, Activity, Pack, 1.f);
    TestTrue(TEXT("A more willing raider presses the same advantage harder"), Bold.Mode == EMode::Defend
        && (Cautious.Mode != EMode::Defend || Bold.Utility > Cautious.Utility));
    TestTrue(TEXT("Personal memory also motivates defence"), Evaluate(Encounter, Rival, Bias(Human, Day), 1.f, 1.f).Mode == EMode::Defend);
    const auto Intruder = Stance(Bear, Human);
    const auto Adult = Bias(Bear, Day);
    Encounter.Aggression = Catalog.Find(Bear)->Profile.BaseAggression;
    Encounter.bYoungNearby = true;
    TestTrue(TEXT("An adult protects nearby young away from home"), Evaluate(Encounter, Intruder, Adult, 1.f, 1.f).Mode == EMode::Defend);
    Encounter.bYoungNearby = false;
    Encounter.bHomeIntrusion = true;
    TestTrue(TEXT("A bear contests its den"), Evaluate(Encounter, Intruder, Adult, 1.f, 1.f).Mode == EMode::Contest);
    Encounter.bHomeIntrusion = false;
    TestFalse(TEXT("The same bear has no den stake away from home"), Evaluate(Encounter, Intruder, Adult, 1.f, 1.f).Mode == EMode::Contest);
    return true;
}
#endif
