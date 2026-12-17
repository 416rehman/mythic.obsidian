#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "GAS/Executions/MythicDeathRecord.h"
#include "Engine/World.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Tests/Itemization/MythicTestItemCatalog.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "GAS/Abilities/MythicGameplayAbility.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Player/MythicPlayerController.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "Itemization/Inventory/Fragments/Passive/DurabilityFragment.h"
#include "Itemization/MythicTags_Inventory.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/NPCs/MythicAIController.h"
#include "Mass/Processors/ScheduleTransitionProcessor.h"
#include "Mass/Processors/WitnessPerceptionProcessor.h"
#include "MassExecutor.h"
#include "MassProcessingContext.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "Async/Async.h"
#include "GameFramework/WorldSettings.h"
#include "MassEntitySubsystem.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicDecisionSettings.h"
#include "Settings/MythicKnowledgeSettings.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "Settings/MythicWorldRecordSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "Components/SplineComponent.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Tests/Combat/MythicSessionRulesTestGameState.h"
#include "World/Farming/MythicCropDefinition.h"
#include "World/Farming/MythicFarmPlot.h"
#include "World/EnvironmentController/EnvironmentTags.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Settlements/SettlementRegistry.h"
#include "World/LivingWorld/Simulation/SchemeEngine.h"
#include "World/LivingWorld/Simulation/WorldSimThread.h"
#include "World/Trading/MythicTags_Trading.h"
#include "World/Trading/MythicTradeLedgerSubsystem.h"

struct FMythicWorldClockFixture {
    TStrongObjectPtr<UGameInstance> Game{NewObject<UGameInstance>(GEngine)};
    UWorld *World = nullptr;
    UMythicLivingWorldSubsystem *Living = nullptr;
    UMythicCausalFabric *Fabric = nullptr;
    UMythicClockSubsystem *Clock = nullptr;
    UMythicFactionDatabase *Factions = nullptr;
    const UMythicClockSettings *Time = GetDefault<UMythicClockSettings>();
    FMythicFactionId Origin;
    FMythicFactionId Target;

    ~FMythicWorldClockFixture() {
        DestroyOwnedAbilityTestWorld(Game.Get());
    }

    bool Open(FAutomationTestBase &Test) {
        Game->InitializeStandalone();
        World = Game->GetWorld();
        if (!Test.TestTrue(TEXT("standalone authority starts"), World && World->SetGameMode(FURL()))) {
            return false;
        }
        World->InitializeActorsForPlay(FURL());
        Living = Game->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
        Clock = World->GetSubsystem<UMythicClockSubsystem>();
        if (!Test.TestTrue(TEXT("the shipped world has a running simulation and Clock"),
                           Clock && Living && Living->IsSystemActive())) {
            return false;
        }
        Fabric = Living->GetCausalFabric();
        Factions = Living->GetFactionDatabase();
        TArray<FMythicFactionId> Negotiators;
        Factions->ForEachAliveFaction([&](FMythicFactionId Id, const FMythicFactionData &Data) {
            if (Data.bCanNegotiate) {
                Negotiators.Add(Id);
            }
        });
        if (!Test.TestTrue(TEXT("two shipped factions can negotiate"), Negotiators.Num() >= 2)) {
            return false;
        }
        Origin = Negotiators[0];
        Target = Negotiators[1];
        for (int32 First = 0; First < Negotiators.Num(); ++First) {
            for (int32 Second = First + 1; Second < Negotiators.Num(); ++Second) {
                if (Factions->GetRelationship(Negotiators[First], Negotiators[Second]) != EMythicFactionRelation::Hostile) {
                    Origin = Negotiators[First];
                    Target = Negotiators[Second];
                    return true;
                }
            }
        }
        return true;
    }

    FMythicWorldSimThread &Worker() const { return *Living->SimThread; }

    void AdvanceFrame() const {
        World->Tick(LEVELTICK_All, 0.f);
        // Observe the committed step in the fixture. Ordinary game frames never block for the worker.
        Worker().FinishDispatchedWork();
        Living->AdoptWeather();
    }

    AMythicSettlement *SpawnTown(FMythicFactionId &Governor) const {
        FGameplayTag FactionTag;
        Factions->ForEachAliveFaction([&](FMythicFactionId Id, const FMythicFactionData &Faction) {
            if (!Governor.IsValid() && Faction.bHasEconomy && Faction.FactionTag.IsValid()) {
                Governor = Id;
                FactionTag = Faction.FactionTag;
            }
        });
        auto *Grid = Living->GetTerritoryGrid();
        auto *Town = World->SpawnActor<AMythicSettlement>();
        if (!Governor.IsValid() || !Grid || !Town) return nullptr;
        const FVector Center = Grid->CellToWorld({Grid->GetWidth() / 2, Grid->GetHeight() / 2});
        const double Half = Grid->GetCellSize() / 2.;
        Town->GetBoundarySpline()->SetSplinePoints({Center + FVector(-Half, -Half, 0.), Center + FVector(Half, -Half, 0.),
            Center + FVector(Half, Half, 0.), Center + FVector(-Half, Half, 0.)}, ESplineCoordinateSpace::World);
        Town->SettlementTag = FGameplayTag::RequestGameplayTag(TEXT("Settlement.IronHill"));
        Town->InitialFactionTag = FactionTag;
        Town->DispatchBeginPlay();
        const auto &Data = Town->GetSettlementData();
        return Data.GoverningFaction == Governor && Data.RasterizedCells.Contains(Data.CenterCell) ? Town : nullptr;
    }

    void StopAutomaticTicks() const {
        Living->SimThread->StopThread();
    }

    void PublishFrame() const {
        Fabric->PublishFrame(World, LEVELTICK_All, 0.f);
    }

    void Step() const {
        PublishFrame();
        Async(EAsyncExecution::ThreadPool, [Sim = Living->SimThread.Get()] { Sim->SimTick(); }).Get();
    }

    void WeatherStep(double When) const {
        Clock->Restore(When);
        PublishFrame();
        Async(EAsyncExecution::ThreadPool, [Sim = Living->SimThread.Get(), When] { Sim->SimTick(When); }).Get();
        Living->AdoptWeather();
    }

    FMassEntityHandle SpawnResident(FGameplayTag Role, FMythicFactionId Faction) const {
        FMythicFactionData Data;
        auto *Mass = World->GetSubsystem<UMassEntitySubsystem>();
        auto *Registry = Living->GetPersistentNPCRegistry();
        if (!Mass || !Registry || !Factions->GetFaction(Faction, Data)) {
            return {};
        }
        auto &Manager = Mass->GetMutableEntityManager();
        const UScriptStruct *Composition[] = {
            FMythicIdentityFragment::StaticStruct(), FMythicConditionFragment::StaticStruct(), FMythicPersonalityFragment::StaticStruct(),
            FMythicScheduleFragment::StaticStruct(), FMythicSignificanceFragment::StaticStruct()
        };
        const auto Entity = Manager.CreateEntity(Manager.CreateArchetype(MakeArrayView(Composition)));
        auto &Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
        MythicTestIdentity::SetRole(Identity, Role, Faction);
        if (!MythicNpcSpawner::CreateGeneratedIdentity(*Registry,
                EMythicEntityIdentityProvenance::SettlementPopulation, Identity, true)) {
            Manager.DestroyEntity(Entity);
            return {};
        }
        Manager.GetFragmentDataChecked<FMythicPersonalityFragment>(Entity) =
            FMythicNPCGenerator::GeneratePersonality(Identity.GetNameSeed(), Data.Ideology, Living->GetRoleCatalog().Find(Role));
        return Entity;
    }
};

namespace {
UAttackFragment *IncidentWeapon(FMythicWorldClockFixture &Server, AMythicPlayerController &Owner, int32 Hits) {
    auto *Factory = Server.Game->GetSubsystem<UMythicItemFactorySubsystem>();
    if (!Factory) return nullptr;
    FMythicCreateItemRequest Request;
    Request.OwningActor = &Owner;
    for (const auto &Path : Server.Living->GetRoleCatalog().ItemAssets) {
        auto *Definition = Cast<UItemDefinition>(Path.TryLoad());
        if (!Definition || !Definition->ItemType.MatchesTag(ITEMIZATION_TYPE_EQUIPMENT_WEAPON)
            || !UAttackFragment::FindPrimaryOnDefinition(Definition)) continue;
        Request.ItemDefinition = Definition;
        const auto Created = Factory->CreateItemReady(Request);
        if (!Created.IsSuccess()) continue;
        auto *Item = Created.Item.Get();
        const auto *Wear = Item->GetFragment<UDurabilityFragment>();
        if (Wear && Wear->GetCurrentDurability() < Hits) continue;
        const auto *Attack = UAttackFragment::FindPrimaryOnItem(Item);
        if (Attack && Attack->GetOwningItemInstance() == Item) return const_cast<UAttackFragment *>(Attack);
    }
    return nullptr;
}

bool ExerciseCombatIncident(FAutomationTestBase &Test, FMythicWorldClockFixture &Server, int32 Hits) {
    const double Window = GetDefault<UMythicCombatSettings>()->DisengageSeconds;
    if (!Test.TestTrue(TEXT("Combat has an authored inactivity window"), FMath::IsFinite(Window) && Window > 0.)) return false;
    Server.Clock->SetPaused(true);
    auto *Player = Server.World->SpawnActor<AMythicPlayerState>();
    if (!Test.TestNotNull(TEXT("the authority has a player"), Player)) return false;
    InitializeAbilityTestPlayer(Player);
    auto *Avatar = InitializeAbilityTestAvatar<AMythicPlayerController>(Player);
    auto *Source = Player->GetMythicAbilitySystemComponent();
    const auto Resident = Server.SpawnResident(MythicTestIdentity::GuardRole(), Server.Target);
    auto *Mass = Server.World->GetSubsystem<UMassEntitySubsystem>();
    if (!Test.TestTrue(TEXT("player and Mass resident are ready"), Avatar && Source && Mass && Resident.IsSet())) return false;
    auto &Manager = Mass->GetMutableEntityManager();
    const auto Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Resident);
    const auto Cell = Identity.Cell;
    const FVector Location = Server.Living->GetTerritoryGrid()->CellToWorld(Cell);
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto *Npc = Server.World->SpawnActor<AMythicNPCCharacter>(Location, FRotator::ZeroRotator, Spawn);
    if (!Test.TestNotNull(TEXT("Mass resident has an embodiment"), Npc)) return false;
    Npc->BindDesignerIdentity(Identity.GetEntityId());
    Npc->InitializeASC();
    auto *Brain = Npc->FindComponentByClass<UMythicCognitiveBrainComponent>();
    auto *Life = UMythicLifeComponent::FindHealthComponent(Npc);
    auto *Target = Npc->GetAbilitySystemComponent();
    if (!Test.TestTrue(TEXT("life and cognition are active"), Life && Target && Brain)) return false;
    Brain->InitializeBrain(Identity.GetFaction(), Cell, Manager.GetFragmentDataChecked<FMythicPersonalityFragment>(Resident),
                           Resident, Identity.GetFaction(), Identity.GetRoleTag());
    const float Full = 1000.f;
    const auto Health = UMythicAttributeSet_Life::GetHealthAttribute();
    Target->SetNumericAttributeBase(UMythicAttributeSet_Life::GetMaxHealthAttribute(), Full);
    Target->SetNumericAttributeBase(Health, Full);
    Target->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetShieldAttribute(), 0.f);
    Target->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetDodgeChanceAttribute(), 0.f);
    Target->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetIncomingDamageMultiplierAttribute(), 1.f);
    Source->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetOutgoingDamageMultiplierAttribute(), 1.f);
    Source->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetPowerAttribute(), 1.f);
    auto *Controller = Cast<AMythicPlayerController>(Avatar->GetController());
    if (!Test.TestNotNull(TEXT("the equipment owner is present"), Controller)) return false;
    auto *Attack = IncidentWeapon(Server, *Controller, Hits);
    if (!Test.TestNotNull(TEXT("a shipped weapon can deliver the full engagement"), Attack)) return false;
    const auto Handle = Source->GiveAbility(FGameplayAbilitySpec(UMythicGameplayAbility::StaticClass(), 1, INDEX_NONE, Attack));
    const auto *Spec = Source->FindAbilitySpecFromHandle(Handle);
    auto *Ability = Spec ? Cast<UMythicGameplayAbility>(Spec->GetPrimaryInstance()) : nullptr;
    if (!Test.TestNotNull(TEXT("a real damage ability is granted"), Ability)) return false;
    const auto Weapon = MythicWeaponDamage::MakeDamageContainer();
    FHitResult Hit;
    Hit.HitObjectHandle = FActorInstanceHandle(Npc);
    const auto PublishCombat = [&] {
        Server.PublishFrame();
        Server.Worker().FinishDispatchedWork();
    };
    PublishCombat();
    uint32 Cursor = Server.Fabric->GetTotalEventCount();
    TArray<FMythicWorldEvent> Rows;
    const auto ReadCombat = [&] {
        PublishCombat();
        Rows.Reset();
        Server.Fabric->ReadSince(Cursor, Rows);
        Rows.RemoveAll([&](const auto &Row) { return Row.VictimEntityId != Identity.GetEntityId(); });
    };
    Source->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetDamagePerHitAttribute(), 10.f);
    for (int32 Index = 1; Index < Hits; ++Index) {
        const float Before = Target->GetNumericAttribute(Health);
        Ability->ApplyDamageContainer(Weapon, {Hit}, {});
        const float After = Target->GetNumericAttribute(Health);
        if (!Test.TestTrue(TEXT("each opening strike removes health without killing"), After < Before && After > 0.f)
            || !Test.TestEqual(TEXT("Life counts each accepted weapon strike once"), Life->GetStrikeCount(), Index)) return false;
    }
    ReadCombat();
    Test.TestTrue(TEXT("nonlethal hits and immediate witness reactions leave the ring untouched"), Rows.IsEmpty());
    const double Now = Server.Clock->GetWorldTime();
    int32 Deliveries = 0;
    FGuid IncidentId;
    const auto Listener = Life->OnDeathResolved.AddLambda([&](const FMythicDeathRecord &Death) {
        ++Deliveries;
        IncidentId = Death.IncidentId;
        Test.TestTrue(TEXT("the terminal snapshot names both participants and the same Mass body"),
            Death.VictimId == Identity.GetEntityId() && Death.Entity == Resident && Death.KillerId == Player->GetPersistentEntityId());
        Test.TestTrue(TEXT("the snapshot uses the final location"), Death.Pose.GetLocation().Equals(Location));
        Test.TestEqual(TEXT("the event uses Clock time"), Death.WorldTime, Now);
        Test.TestTrue(TEXT("the item source reaches the terminal record"), Death.Origin == GAS_HIT_DIRECTWEAPON
            && Death.KillContext.CauseTags.HasTagExact(GAS_HIT_DIRECTWEAPON));
        Test.TestEqual(TEXT("corpse grading receives the same strikes"), Death.KillContext.HitsTaken, Hits);
    });
    Source->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetDamagePerHitAttribute(), Full * 10.f);
    Ability->ApplyDamageContainer(Weapon, {Hit}, {});
    Life->OnDeathResolved.Remove(Listener);
    ReadCombat();
    Test.TestEqual(TEXT("Combat delivered the death once"), Deliveries, 1);
    if (!Test.TestEqual(TEXT("only the incident and permanent death were published"), Rows.Num(), 2)) return false;
    const auto &Fight = Rows[0];
    const auto &Death = Rows[1];
    Test.TestTrue(TEXT("the permanent death points at its incident"), IncidentId.IsValid() && Fight.IncidentId == IncidentId
        && Death.IncidentId == IncidentId && Death.ParentEventId == Fight.EventId && Fight.EventTag == TAG_LIVINGWORLD_ACTION_VIOLENCE_ATTACK
        && Death.EventTag == TAG_WORLD_EVENT_DEATH_PERMANENT);
    Test.TestTrue(TEXT("both entries name the attacker"), Fight.PerpEntityId == Player->GetPersistentEntityId()
        && Death.PerpEntityId == Fight.PerpEntityId && Death.PerpEntityId != Identity.GetEntityId());
    Test.TestEqual(TEXT("no strike was lost"), Fight.Strikes, static_cast<uint32>(Hits));
    Test.TestTrue(TEXT("aggregate excludes overkill"), FMath::IsNearlyEqual(Fight.HealthLost, double(Full), .01));
    Test.TestEqual(TEXT("Clock stamps the terminal entry"), Death.WorldTime, Now);
    Test.TestTrue(TEXT("the resident is terminal"), Server.Living->GetPersistentNPCRegistry()->IsPermaDead(Identity.GetEntityId()));
    return true;
}

class FRunCombatIncident final : public IAutomationLatentCommand {
    FAutomationTestBase &Test;
    FMythicWorldClockFixture Server;
    FMythicTestItemCatalog Catalog;
    int32 Hits;
    bool bReady;

public:
    FRunCombatIncident(FAutomationTestBase &InTest, int32 InHits)
        : Test(InTest), Hits(InHits), bReady(Server.Open(InTest)) {}

    bool Update() override {
        return !bReady || Catalog.RunWhenReady(Test, *Server.Game, [&] {
            ExerciseCombatIncident(Test, Server, Hits);
        });
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicOneIncidentTest, "Mythic.Combat.Incident.OnePerEngagement",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicOneIncidentTest::RunTest(const FString &) {
    ADD_LATENT_AUTOMATION_COMMAND(FRunCombatIncident(*this, 20));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicDeathFieldsTest, "Mythic.Combat.DeathRecord.Fields",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicDeathFieldsTest::RunTest(const FString &) {
    ADD_LATENT_AUTOMATION_COMMAND(FRunCombatIncident(*this, 1));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicOneDayBand, "Mythic.Environment.Clock.OneDayBand",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicOneDayBand::RunTest(const FString &) {
    FMythicWorldClockFixture Server;
    if (!Server.Open(*this)) return false;
    const auto Resident = Server.SpawnResident(MythicTestIdentity::GuardRole(), Server.Target);
    auto *Mass = Server.World->GetSubsystem<UMassEntitySubsystem>();
    auto *Actions = Server.World->GetSubsystem<UMythicActionEventSubsystem>();
    const auto *Grid = Server.Living->GetTerritoryGrid();
    if (!TestTrue(TEXT("a Mass guard has a schedule and a hearing path"), Resident.IsSet() && Mass && Actions && Grid)) return false;
    auto &Manager = Mass->GetMutableEntityManager();
    auto *Witness = NewObject<UMythicWitnessPerceptionProcessor>(Server.World);
    auto *Schedule = NewObject<UMythicScheduleTransitionProcessor>(Server.World);
    Witness->CallInitialize(Server.World, Manager.AsShared());
    Schedule->CallInitialize(Server.World, Manager.AsShared());
    const auto Midnight = FTimespan::FromDays(Server.Clock->GetTimespan().GetDays() + 1);
    const auto &Perception = UMythicKnowledgeSettings::Get().Perception;
    const auto &ScheduleConfig = UMythicDecisionSettings::Get().Schedule;
    const float Weather = Server.Living->GetWeatherView().GetWeather().bImpairsPerception ? Perception.WeatherPerceptionMultiplier : 1.f;

    const auto Observe = [&](float Hour, EDayTime Expected) {
        Server.Clock->SetTimespan(Midnight + FTimespan::FromHours(Hour));
        const auto &Guard = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Resident);
        FMythicActionEvent Action;
        Action.ActionTag = TAG_LIVINGWORLD_ACTION_VIOLENCE_ATTACK;
        Action.OverrideCell = Guard.Cell;
        Action.PerpFactionOverride = Server.Origin;
        Action.VictimFactionOverride = Server.Target;
        Action.CategoryFlags = EMythicEventCategory::Combat;
        Actions->SubmitAction(Action);
        if (!TestTrue(TEXT("the real action reaches the witness queue"), !Actions->GetPendingEvents().IsEmpty())) return false;
        const auto Run = [&](UMassProcessor &Processor) {
            UE::Mass::FProcessingContext Context(Manager, static_cast<float>(Server.Time->SimulationInterval()));
            UE::Mass::Executor::Run(Processor, Context);
        };
        Run(*Witness);
        Run(*Schedule);
        const auto Phase = Manager.GetFragmentDataChecked<FMythicScheduleFragment>(Resident).Phase;
        const float Staggered = UMythicScheduleTransitionProcessor::ComputeStaggeredHour(
            Hour, Guard.GetNameSeed(), ScheduleConfig.ScheduleStaggerHours);
        const auto Activity = AMythicAIController::MakeActivityContext(*Server.Clock, Guard.GetRoleTag(),
                                                                       Grid->GetBiomeAtCell(Guard.Cell), Phase);
        const bool bDay = Expected != EDayTime::Night;
        TestEqual(TEXT("Clock resolves the requested day band"), Server.Clock->GetDayPhase(), Expected);
        TestEqual(TEXT("the controller uses the shared band for activity selection"), Activity.bIsDay, bDay);
        TestEqual(TEXT("the guard keeps the authored personal schedule offset"), Activity.Phase,
                  UMythicScheduleTransitionProcessor::GetPhaseForHour(Staggered, ScheduleConfig));
        TestTrue(TEXT("witness perception applies the night penalty only at night"), FMath::IsNearlyEqual(
            Actions->GetPerceptionMultiplier(), Weather * (bDay ? 1.f : Perception.NightPerceptionMultiplier)));
        return true;
    };
    return Observe(0.f, Night) && Observe(6.5f, Morning) && Observe(Server.Time->NightHour, Night);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicClockDeedReachesIdeologyTest,
    "Mythic.LivingWorld.Clock.DeedReachesIdeology",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicClockDeedReachesIdeologyTest::RunTest(const FString &Parameters) {
    FMythicWorldClockFixture Server;
    if (!Server.Open(*this)) {
        return false;
    }
    auto *Actions = Server.World->GetSubsystem<UMythicActionEventSubsystem>();
    if (!TestNotNull(TEXT("authority action intake"), Actions)) {
        return false;
    }
    Server.Clock->Restore(Server.Time->DayLengthSeconds);
    FMythicActionEvent Attack;
    Attack.ActionTag = TAG_LIVINGWORLD_ACTION_VIOLENCE_ATTACK;
    Attack.OverrideCell = FMythicCellCoord();
    Attack.PerpFactionOverride = Server.Origin;
    Attack.VictimFactionOverride = Server.Target;
    Attack.CategoryFlags = EMythicEventCategory::Combat;
    // A single attack can move the score without crossing an authored diplomatic band.
    const int32 EventScanCap = UMythicRelationsAndLawSettings::Get().Diplomacy.DiplomacyEventScanCap;
    for (int32 Index = 0; Index < EventScanCap; ++Index) {
        Attack.IncidentId = FGuid::NewGuid();
        Actions->SubmitAction(Attack);
    }
    Server.StopAutomaticTicks();
    Server.Step();
    TArray<FMythicWorldEvent> Deeds;
    const double Time = Server.Clock->GetWorldTime();
    Server.Fabric->QueryEventsByTag(Attack.ActionTag, Time, Time, EventScanCap, Deeds);
    if (!TestTrue(TEXT("the intake stamps the distinct incidents and resolves their moral vector"),
                  Deeds.Num() == EventScanCap && !Deeds.IsEmpty()
                      && Deeds[0].IncidentId == Attack.IncidentId && Deeds[0].MoralVector.HasDirection())) {
        return false;
    }
    FMythicFactionData Before;
    if (!TestTrue(TEXT("the acting faction is published"), Server.Factions->GetFaction(Server.Origin, Before))) {
        return false;
    }
    const auto PreviousRelation = Server.Factions->GetRelationship(Server.Origin, Server.Target);
    Server.Step();
    FMythicFactionData After;
    if (!TestTrue(TEXT("the next tick publishes the acting faction"), Server.Factions->GetFaction(Server.Origin, After))) {
        return false;
    }
    const float Violence = Deeds[0].MoralVector.AxisValues[static_cast<int32>(EMythicMoralAxis::Violence)] * Deeds[0].Significance;
    TestTrue(TEXT("ideology moves toward the authored violence signal"),
             FMath::Abs(After.Ideology.Violence - Violence) < FMath::Abs(Before.Ideology.Violence - Violence));
    const auto CurrentRelation = Server.Factions->GetRelationship(Server.Origin, Server.Target);
    TestTrue(TEXT("the same deeds worsen the relation"),
             Server.Factions->GetRelationStandingBaseline(CurrentRelation)
                 < Server.Factions->GetRelationStandingBaseline(PreviousRelation));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicClockSimEventReachesBeliefTest,
    "Mythic.LivingWorld.Clock.SimEventReachesBelief",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicClockSimEventReachesBeliefTest::RunTest(const FString &Parameters) {
    FMythicWorldClockFixture Server;
    if (!Server.Open(*this)) {
        return false;
    }
    Server.StopAutomaticTicks();
    Server.Clock->Restore(Server.Time->DayLengthSeconds);
    Server.PublishFrame();
    auto *Engine = Server.Living->GetSchemeEngine();
    const auto Resident = Server.SpawnResident(MythicTestIdentity::GuardRole(), Server.Target);
    if (!TestTrue(TEXT("the world has a scheme engine and a Mass guard"), Engine && Resident.IsSet())) {
        return false;
    }
    const auto &Manager = Server.World->GetSubsystem<UMassEntitySubsystem>()->GetEntityManager();
    const auto &Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Resident);
    const auto &Personality = Manager.GetFragmentDataChecked<FMythicPersonalityFragment>(Resident);
    FMythicScheme Raid;
    Raid.OriginFaction = Server.Origin;
    Raid.TargetFaction = Server.Target;
    Raid.TargetCell = Identity.Cell;
    Raid.Type = EMythicSchemeType::MilitaryRaid;
    Async(EAsyncExecution::ThreadPool, [&] {
        Server.Fabric->BeginSimulationTick();
        Engine->ExecuteScheme(Raid);
        Server.Fabric->CommitWrites();
    }).Get();
    const uint32 SchemeId = Server.Fabric->GetTotalEventCount();
    const auto Completion = Server.Fabric->GetEvent(SchemeId);
    if (!TestTrue(TEXT("the scheme commits in the Clock's frame"),
                  Completion && Completion->EventTag == TAG_LIVINGWORLD_EVENT_SCHEME_COMPLETED
                      && Completion->WorldTime == Server.Clock->GetWorldTime())) {
        return false;
    }
    auto *Brain = NewObject<UMythicCognitiveBrainComponent>(Server.World->GetWorldSettings());
    Brain->RegisterComponent();
    if (!Brain->HasBegunPlay()) {
        Brain->RegisterAllComponentTickFunctions(true);
        Brain->BeginPlay();
    }
    Brain->InitializeBrain(Identity.GetFaction(), Identity.Cell, Personality, Resident, Identity.GetTrueFaction(), Identity.GetRoleTag());
    FMythicCellRecordRead Read;
    Read.Cell = Identity.Cell;
    const double Now = Server.Clock->GetWorldTime();
    Server.Fabric->ReadCellsSince(MakeArrayView(&Read, 1), Now - Server.Time->BeliefWindowSeconds,
        Now, UMythicKnowledgeSettings::Get().BeliefMemory.MaxFabricQueriesPerThink);
    float Hunger, Thirst;
    if (!Server.Living->ReadNpcNeeds(Resident, Identity.GetEntityId(), Hunger, Thirst)) return false;
    Brain->UpdateBeliefs(Now, Read, Hunger);
    TestTrue(TEXT("the guard remembers the scheme by its record id"),
             Brain->GetBeliefs().ContainsByPredicate([SchemeId](const FMythicBelief &Belief) {
                 return Belief.SourceEventId == SchemeId && Belief.EventTag == TAG_LIVINGWORLD_EVENT_SCHEME_COMPLETED;
             }));
    Brain->DestroyComponent();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicClockShopSuccessionWaitsTest,
    "Mythic.LivingWorld.Clock.ShopSuccessionWaits",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicClockShopSuccessionWaitsTest::RunTest(const FString &Parameters) {
    FMythicWorldClockFixture Server;
    if (!Server.Open(*this)) {
        return false;
    }
    auto *Registry = Server.Living->GetSettlementRegistry();
    auto *Town = Server.World->SpawnActor<AMythicSettlement>();
    if (!TestTrue(TEXT("the settlement owner is available"), Registry && Town)) {
        return false;
    }
    Town->SettlementTag = FGameplayTag::RequestGameplayTag(TEXT("Settlement.IronHill"));
    const int32 Shop = Town->AuthoredShops.AddDefaulted();
    Town->AuthoredShops[Shop].RequiredRole = MythicTestIdentity::MerchantRole();
    Town->DispatchBeginPlay();
    TArray<int32> Ids;
    Registry->GetAllSettlementIds(Ids);
    const auto *Id = Ids.FindByPredicate([&](int32 Candidate) { return Registry->GetSettlementActor(Candidate) == Town; });
    if (!TestNotNull(TEXT("the town registered its shops"), Id)) {
        return false;
    }
    const auto Merchant = Server.SpawnResident(MythicTestIdentity::MerchantRole(), Server.Origin);
    const auto Successor = Server.SpawnResident(MythicTestIdentity::MerchantRole(), Server.Origin);
    if (!TestTrue(TEXT("two merchants enter Mass"), Merchant.IsSet() && Successor.IsSet())) {
        return false;
    }
    const auto &Manager = Server.World->GetSubsystem<UMassEntitySubsystem>()->GetEntityManager();
    const auto OwnerId = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Merchant).GetEntityId();
    const auto NextId = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Successor).GetEntityId();
    TestEqual(TEXT("the first merchant claims the shop"), Registry->ClaimVacantShop(*Id, OwnerId, MythicTestIdentity::MerchantRole()), Shop);
    Server.Clock->Restore(Server.Time->DayLengthSeconds);
    const double Death = Server.Clock->GetWorldTime();
    const double Delay = UMythicWorldSimulationSettings::Get().Evolution.ShopSuccessionDelaySeconds;
    if (!TestTrue(TEXT("the authority accepts the merchant's death"), FMythicDeathRecord(
            OwnerId, Server.Origin, MythicTestIdentity::MerchantRole(), {}).Publish(*Server.Living))) {
        return false;
    }
    Server.StopAutomaticTicks();
    Server.Clock->Restore(Death + Delay * .5);
    Server.Step();
    TestEqual(TEXT("the vacancy stays reserved during the delay"),
              Registry->ClaimVacantShop(*Id, NextId, MythicTestIdentity::MerchantRole()), INDEX_NONE);
    Server.Clock->Restore(Death + Delay);
    Server.Step();
    TestEqual(TEXT("the successor can claim at the deadline"),
              Registry->ClaimVacantShop(*Id, NextId, MythicTestIdentity::MerchantRole()), Shop);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicClockSaveRoundTripTest,
    "Mythic.LivingWorld.Clock.SaveRoundTrip",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicClockSaveRoundTripTest::RunTest(const FString &Parameters) {
    TArray<uint8> Bytes;
    FMythicEntityId GuardId;
    TArray<FMythicResidentPossession> Kit;
    double SavedTime = 0.;
    uint32 EventId = 0;
    {
        FMythicWorldClockFixture Server;
        if (!Server.Open(*this)) {
            return false;
        }
        Server.Clock->Restore(Server.Time->DayLengthSeconds, true);
        FMythicWorldEvent Event;
        Event.EventTag = TAG_LIVINGWORLD_EVENT_FACTION_RESTORATION;
        Event.CategoryFlags = EMythicEventCategory::Diplomacy;
        Event.PrimaryFaction = Server.Origin;
        Server.Living->SubmitWorldEvent(Event);
        Server.StopAutomaticTicks();
        const auto Guard = Server.SpawnResident(MythicTestIdentity::GuardRole(), Server.Origin);
        if (!TestTrue(TEXT("the guard enters Mass"), Guard.IsSet())) return false;
        const auto &Manager = Server.World->GetSubsystem<UMassEntitySubsystem>()->GetEntityManager();
        GuardId = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Guard).GetEntityId();
        FMythicResidentRecord Resident;
        Resident.Faction = Server.Origin;
        Resident.RoleTag = MythicTestIdentity::GuardRole();
        if (!TestTrue(TEXT("the guard joins the resident roster"), Server.Living->RegisterResident(GuardId, Resident))) return false;
        Kit = Server.Living->GetPersistentNPCRegistry()->FindResident(GuardId)->Possessions;
        if (!TestFalse(TEXT("the shipped guard has an authored kit"), Kit.IsEmpty())) return false;
        SavedTime = Server.Clock->GetWorldTime();
        FMemoryWriter Writer(Bytes);
        Server.Living->SaveLivingWorld(Writer);
        if (!TestFalse(TEXT("the authority world saves"), Writer.IsError())) {
            return false;
        }
        EventId = Server.Fabric->GetTotalEventCount();
    }
    FMythicWorldClockFixture Restored;
    if (!Restored.Open(*this)) {
        return false;
    }
    FName Diagnostic;
    if (!TestTrue(TEXT("the autosave passes preflight"), Restored.Living->PreflightLoadLivingWorld(Bytes, Diagnostic))) return false;
    FMemoryReader Reader(Bytes);
    Restored.Living->LoadLivingWorld(Reader);
    if (!TestFalse(TEXT("a fresh authority world restores"), Reader.IsError())) {
        return false;
    }
    const auto *Guard = Restored.Living->GetPersistentNPCRegistry()->FindResident(GuardId);
    if (!TestTrue(TEXT("the same guard and kit return"), Guard && Guard->Possessions.Num() == Kit.Num())) return false;
    for (int32 Index = 0; Index < Kit.Num(); ++Index) {
        const auto &Item = Guard->Possessions[Index];
        TestTrue(TEXT("the world archive preserves the definition and quantity"),
                 Item.Definition == Kit[Index].Definition && Item.Quantity == Kit[Index].Quantity);
    }
    TestEqual(TEXT("the fresh world resumes from the saved epoch"), Restored.Clock->GetWorldTime(), SavedTime);
    TArray<FMythicWorldEvent> Events;
    auto InWindow = [&] {
        const double Now = Restored.Clock->GetWorldTime();
        Restored.Fabric->QueryEventsByTag(TAG_LIVINGWORLD_EVENT_FACTION_RESTORATION,
                                         Now - Restored.Time->DiplomacyWindowSeconds, Now, MAX_int32, Events);
        return Events.ContainsByPredicate([&](const FMythicWorldEvent &Event) {
            return Event.EventId == EventId && Event.WorldTime == SavedTime;
        });
    };
    TestTrue(TEXT("the restored event is inside the current diplomacy window"), InWindow());
    TestTrue(TEXT("the saved clock stays paused until explicitly resumed"), Restored.Clock->IsPaused());
    Restored.Clock->Restore(SavedTime + Restored.Time->DiplomacyWindowSeconds + Restored.Time->SimulationInterval());
    TestFalse(TEXT("the event expires as the restored clock advances"), InWindow());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWeatherSaveRoundTrip, "Mythic.LivingWorld.Weather.SaveRoundTrip",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWeatherSaveRoundTrip::RunTest(const FString &Parameters) {
    TArray<uint8> Bytes;
    FMythicWeatherProjection Saved;
    FMythicWeatherProjection Expected;
    auto Continue = [&](FMythicWorldClockFixture &Server) {
        const double Step = Server.Time->SimulationInterval();
        const double Pause = Saved.BlendStartedAt + Step;
        Server.WeatherStep(Pause);
        const auto &Front = Server.Living->GetWeatherView().GetProjection();
        TestEqual(TEXT("the pending pause runs once at the next deadline"), Front.PausedAt, Pause);
        Server.WeatherStep(Pause + Server.Time->DayLengthSeconds);
        TestEqual(TEXT("the same blend survives a paused day"), Front.NextSeed, Saved.NextSeed);
        Server.Living->SetWeatherPaused(false);
        Server.WeatherStep(Pause + Server.Time->DayLengthSeconds + Step);
        TestTrue(TEXT("resume shifts the transition by the pause duration"),
                 FMath::IsNearlyEqual(Front.BlendStartedAt, Saved.BlendStartedAt + Server.Time->DayLengthSeconds + Step));
        const double Resume = Pause + Server.Time->DayLengthSeconds + Step;
        for (int32 Index = 1; Index <= Server.Living->GetWeatherView().GetCatalog().Num(); ++Index) {
            Server.WeatherStep(Resume + Server.Time->DayLengthSeconds * Index / Server.Living->GetWeatherView().GetCatalog().Num());
        }
        return Front;
    };
    {
        FMythicWorldClockFixture Server;
        if (!Server.Open(*this)) {
            return false;
        }
        Server.StopAutomaticTicks();
        if (!TestTrue(TEXT("clear and rain are authored"),
                      Server.Living->RequestWeather(Environment_Weather_Clear, true)
                          && Server.Living->RequestWeather(Environment_Weather_Rain, false))) {
            return false;
        }
        Server.Living->SetWindTarget(FLinearColor::Transparent);
        Server.WeatherStep(Server.Time->SimulationInterval());
        Saved = Server.Living->GetWeatherView().GetProjection();
        if (!TestTrue(TEXT("a blend has started without a presenter"), Saved.Next != INDEX_NONE && Saved.Goal != INDEX_NONE)) {
            return false;
        }
        Server.Living->SetWeatherPaused(true);
        FMemoryWriter Writer(Bytes);
        Server.Living->SaveLivingWorld(Writer);
        if (!TestFalse(TEXT("a blend with pending input saves"), Writer.IsError())) {
            return false;
        }
        Expected = Continue(Server);
    }
    FMythicWorldClockFixture Restored;
    if (!Restored.Open(*this)) {
        return false;
    }
    FMemoryReader Reader(Bytes);
    Restored.Living->LoadLivingWorld(Reader);
    if (!TestFalse(TEXT("a different authority restores the weather"), Reader.IsError())) {
        return false;
    }
    Restored.StopAutomaticTicks();
    const auto &Loaded = Restored.Living->GetWeatherView().GetProjection();
    TestTrue(TEXT("both assets, goal and seeds survive"), Saved.Current == Loaded.Current && Saved.Next == Loaded.Next
             && Saved.Goal == Loaded.Goal && Saved.CurrentSeed == Loaded.CurrentSeed && Saved.NextSeed == Loaded.NextSeed);
    TestTrue(TEXT("an explicit wind origin survives"), Loaded.Wind.bIsSet && Loaded.Wind.Position == Saved.Wind.Position);
    const auto Actual = Continue(Restored);
    TestTrue(TEXT("subsequent weather matches uninterrupted simulation"),
             Actual.Current == Expected.Current && Actual.CurrentSeed == Expected.CurrentSeed && Actual.Next == Expected.Next
             && Actual.NextSeed == Expected.NextSeed && Actual.BlendStartedAt == Expected.BlendStartedAt);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicClockDeadlines, "Mythic.LivingWorld.Clock.Deadlines",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicClockDeadlines::RunTest(const FString &Parameters) {
    FMythicWorldClockFixture Server;
    if (!Server.Open(*this)) {
        return false;
    }
    Server.StopAutomaticTicks();
    auto &Clock = *Server.Clock;
    auto Advance = [&] { Server.World->Tick(LEVELTICK_All, 0.f); };
    TestTrue(TEXT("the authored rate curve has a unique inverse"), Server.Time->HasValidRateCurve());
    for (const FVector2D &Point : Server.Time->RateCurve) {
        const double Seconds = Point.X * Server.Time->DayLengthSeconds;
        const double Elapsed = Server.Time->ConvertSeconds(Seconds, false);
        TestTrue(TEXT("the world epoch survives inversion at each breakpoint"),
                 FMath::IsNearlyEqual(Server.Time->ConvertSeconds(Elapsed, true), Seconds));
    }
    const double Now = Clock.GetWorldTime();
    int32 Calls = 0;
    Clock.ScheduleAt(Now, FSimpleDelegate::CreateLambda([&] {
        ++Calls;
        Clock.ScheduleAt(Now, FSimpleDelegate::CreateLambda([&] { ++Calls; }));
    }));
    const uint64 Cancelled = Clock.ScheduleAt(Now, FSimpleDelegate::CreateLambda([&] { AddError(TEXT("A cancelled deadline fired")); }));
    Clock.Cancel(Cancelled);
    Clock.SetPaused(true);
    Advance();
    TestEqual(TEXT("pause holds due work"), Calls, 0);
    Clock.SetPaused(false);
    Advance();
    TestEqual(TEXT("work queued during a callback waits for the next frame"), Calls, 1);
    Advance();
    TestEqual(TEXT("the nested callback runs once"), Calls, 2);
    Clock.ScheduleAt(Now, FSimpleDelegate::CreateLambda([&] { Clock.SetPaused(true); }));
    Clock.ScheduleAt(Now, FSimpleDelegate::CreateLambda([&] { ++Calls; }));
    Advance();
    TestEqual(TEXT("a callback pause holds remaining jobs"), Calls, 2);
    Clock.SetPaused(false);
    Advance();
    TestEqual(TEXT("resume releases exactly the held job"), Calls, 3);

    const auto *Row = Server.Time->Cadences.FindByPredicate([&](const FMythicCadence &Entry) {
        return Entry.Id == Server.Time->WeatherCadenceId;
    });
    if (!TestNotNull(TEXT("weather cadence is authored"), Row)) {
        return false;
    }
    TArray<uint64> Handles;
    int32 Jobs = 0;
    for (int32 Index = 0; Index <= Row->HostBudget; ++Index) {
        Handles.Add(Clock.RegisterCadence(Row->Id, Index, FSimpleDelegate::CreateLambda([&, Index] {
            ++Jobs;
            Clock.Cancel(Handles[Index]);
        })));
    }
    Clock.Restore(Clock.GetWorldTime() + Row->IntervalSeconds);
    Advance();
    TestEqual(TEXT("a full frame spends only the host budget"), Jobs, Row->HostBudget);
    Advance();
    TestEqual(TEXT("the next frame serves the remaining job"), Jobs, Handles.Num());
    Clock.Restore(Clock.GetWorldTime() + Row->IntervalSeconds);
    Advance();
    TestEqual(TEXT("a cadence can cancel itself without firing again"), Jobs, Handles.Num());

    int32 AfterRollback = 0;
    const uint64 Repeating = Clock.RegisterCadence(Row->Id, 0, FSimpleDelegate::CreateLambda([&] { ++AfterRollback; }));
    Clock.Restore(Now);
    Clock.Restore(Now + Row->IntervalSeconds);
    Advance();
    Advance();
    TestEqual(TEXT("rollback resumes a cadence within one interval"), AfterRollback, 1);
    Clock.Cancel(Repeating);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicClockTimeSkipCatchUp, "Mythic.Clock.TimeSkipCatchUp",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicClockTimeSkipCatchUp::RunTest(const FString &) {
    FMythicWorldClockFixture Server;
    if (!Server.Open(*this)) return false;
    auto &Worker = Server.Worker();
    Worker.FinishDispatchedWork();
    const auto *Row = Server.Time->SimulationCadence();
    if (!TestNotNull(TEXT("simulation has a Clock cadence"), Row)) return false;
    const uint64 Budget = Row->BudgetFor(Server.World->GetNetMode());
    const uint64 Before = Worker.GetTickCount();
    const double First = Worker.GetNextTickTime();
    const auto Target = Server.Clock->GetTimespan() + FTimespan::FromHours(8);
    const double Until = (Target - Server.Time->CalendarStart).GetTotalDays() * Server.Time->DayLengthSeconds;
    const uint64 Expected = 1 + static_cast<uint64>(FMath::FloorToInt64((Until - First) / Row->IntervalSeconds));
    if (!TestTrue(TEXT("the shipped skip spans several frames"), Expected > Budget && Budget > 1)) return false;

    // Two real front changes in one step must both reach authority subscribers, including on a headless server.
    if (!TestTrue(TEXT("clear and rain are authored"), Server.Living->RequestWeather(Environment_Weather_Clear, true)
            && Server.Living->RequestWeather(Environment_Weather_Rain, true))) return false;
    TArray<FGameplayTag> Fronts;
    const auto Handler = Server.Living->GetWeatherView().OnWeatherChanged.AddLambda([&] { Fronts.Add(Server.Living->GetWeatherView().GetWeather().Tag); });

    // The existing simulation registration precedes this callback on the same deadline.
    Server.Clock->ScheduleAt(First + Row->IntervalSeconds, FSimpleDelegate::CreateLambda([&] {
        Server.Clock->SetPaused(true);
    }));
    Server.Clock->SetTimespan(Target);
    TestTrue(TEXT("the epoch advances exactly eight hours"), FMath::IsNearlyEqual(Server.Clock->GetWorldTime(), Until));
    const double BeforeFrame = Server.World->GetTimeSeconds();
    Server.AdvanceFrame();
    Server.Living->GetWeatherView().OnWeatherChanged.Remove(Handler);
    // Unreal clamps even a zero delta to the world's minimum frame time before Clock dispatches the pause.
    const double Frame = Server.World->GetTimeSeconds() - BeforeFrame;
    const double PausedAt = Server.Time->ConvertSeconds(Server.Time->ConvertSeconds(Until, true) + Frame, false);
    TestTrue(TEXT("the pause includes exactly one world frame"), FMath::IsNearlyEqual(Server.Clock->GetWorldTime(), PausedAt));
    TestTrue(TEXT("coalesced commits retain ordered weather changes"),
             Fronts.Num() == 2 && Fronts[0] == Environment_Weather_Clear && Fronts[1] == Environment_Weather_Rain);
    if (!TestTrue(TEXT("the pause follows the tied step"), Server.Clock->IsPaused() && Worker.GetTickCount() == Before + 2)) {
        return false;
    }
    Server.AdvanceFrame();
    TestEqual(TEXT("pause holds the remaining work"), Worker.GetTickCount(), Before + 2);
    Server.Clock->SetPaused(false);

    uint64 Frames = 0;
    while (Worker.GetTickCount() - Before < Expected) {
        const uint64 Previous = Worker.GetTickCount();
        Server.AdvanceFrame();
        const uint64 Count = Worker.GetTickCount() - Previous;
        if (!TestTrue(TEXT("each resumed frame fills the available budget"),
                      Count == FMath::Min(Budget, Expected - (Previous - Before)))) return false;
        ++Frames;
    }
    Server.AdvanceFrame();
    TestEqual(TEXT("the skip owes exactly the elapsed fixed steps"), Worker.GetTickCount() - Before, Expected);
    TestTrue(TEXT("the next step is outside the skip"), Worker.GetNextTickTime() > Until
             && Worker.GetNextTickTime() <= Until + Row->IntervalSeconds);
    AddInfo(FString::Printf(TEXT("Eight calendar hours ran %llu steps in %llu grants including one interrupted grant"),
                            Expected, Frames + 1));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicClockSurvivesSave, "Mythic.Clock.SurvivesSave",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicClockSurvivesSave::RunTest(const FString &) {
    TArray<uint8> Bytes;
    double SavedTime = 0.;
    double NextDue = 0.;
    {
        FMythicWorldClockFixture Server;
        if (!Server.Open(*this)) return false;
        const auto *Row = Server.Time->SimulationCadence();
        if (!TestNotNull(TEXT("simulation cadence"), Row)) return false;
        Server.Worker().FinishDispatchedWork();
        const double First = Server.Worker().GetNextTickTime();
        // Keep the sample between boundaries so calendar precision cannot change the number of due slots.
        SavedTime = First + (Row->BudgetFor(Server.World->GetNetMode()) + .5) * Row->IntervalSeconds;
        Server.Clock->SetTimespan(Server.Time->GetTimespan(SavedTime));
        Server.AdvanceFrame();
        NextDue = Server.Worker().GetNextTickTime();
        SavedTime = Server.Clock->GetWorldTime();
        if (!TestTrue(TEXT("the save falls one deadline behind"), NextDue <= SavedTime
                && SavedTime < NextDue + Row->IntervalSeconds)) return false;
        FMemoryWriter Writer(Bytes);
        Server.Living->SaveLivingWorld(Writer);
        if (!TestFalse(TEXT("a skipped epoch saves"), Writer.IsError())) return false;
    }
    FMythicWorldClockFixture Restored;
    if (!Restored.Open(*this)) return false;
    FMemoryReader Reader(Bytes);
    Restored.Living->LoadLivingWorld(Reader);
    if (!TestFalse(TEXT("the skipped epoch restores"), Reader.IsError())) return false;
    auto &Worker = Restored.Worker();
    Worker.FinishDispatchedWork();
    TestEqual(TEXT("restore retains the advanced time"), Restored.Clock->GetWorldTime(), SavedTime);
    TestEqual(TEXT("restore retains the first unprocessed step"), Worker.GetNextTickTime(), NextDue);
    Restored.AdvanceFrame();
    Restored.AdvanceFrame();
    TestEqual(TEXT("only the outstanding step runs"), Worker.GetTickCount(), uint64{1});
    TestEqual(TEXT("the resumed deadline stays in phase"), Worker.GetNextTickTime(), NextDue + Restored.Time->SimulationInterval());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicClockCadenceBudget, "Mythic.Clock.CadenceBudget",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicClockCadenceBudget::RunTest(const FString &) {
    FMythicWorldClockFixture Server;
    if (!Server.Open(*this)) return false;
    Server.StopAutomaticTicks();
    const auto *Row = Server.Time->SimulationCadence();
    if (!TestNotNull(TEXT("simulation cadence"), Row)) return false;

    auto &Clock = *Server.Clock;
    const int32 Budget = Row->BudgetFor(Server.World->GetNetMode());
    const double First = Clock.GetWorldTime() + Row->IntervalSeconds;
    int32 Available = 0;
    int32 Accepted = 0;
    int32 Attempts = 0;
    const uint64 Handle = Clock.RegisterCadence(Row->Id, First, UMythicClockSubsystem::FCountedSteps::CreateLambda([&](int32 Count) {
        ++Attempts;
        if (Attempts <= 2) TestEqual(TEXT("the first grant and its retry stop before the intervening job"), Count, 1);
        const int32 Taken = FMath::Min(Count, Available);
        Accepted += Taken;
        Available -= Taken;
        return Taken;
    }));
    bool bReachedEnd = false;
    int32 AcceptedAtBoundary = INDEX_NONE;
    Clock.ScheduleAt(First + Row->IntervalSeconds / 2., FSimpleDelegate::CreateLambda([&] { AcceptedAtBoundary = Accepted; }));
    const double Last = First + (Budget + 1) * Row->IntervalSeconds;
    Clock.ScheduleAt(Last, FSimpleDelegate::CreateLambda([&] { bReachedEnd = true; }));
    const auto Frame = [&] { Server.World->Tick(LEVELTICK_All, 0.f); };
    Frame();
    TestEqual(TEXT("a future phase does not fire"), Attempts, 0);
    Clock.Restore(Last);
    Frame();
    TestEqual(TEXT("a blocked consumer is offered one grant without spinning"), Attempts, 1);
    TestEqual(TEXT("a refused step blocks the intervening job"), AcceptedAtBoundary, INDEX_NONE);
    TestFalse(TEXT("blocked work retains its place in the deadline heap"), bReachedEnd);
    Available = 1;
    Frame();
    TestEqual(TEXT("the next job sees exactly the first accepted step"), AcceptedAtBoundary, 1);
    TestEqual(TEXT("only accepted slots advance the phase"), Accepted, 1);
    TestFalse(TEXT("a partial grant still holds the later deadline"), bReachedEnd);
    Available = Budget + 1;
    Frame();
    TestEqual(TEXT("the whole frame shares the authored budget across grants"), Accepted, Budget + 1);
    TestFalse(TEXT("exhausting the budget defers the final step"), bReachedEnd);
    Frame();
    TestEqual(TEXT("every due slot runs once"), Accepted, Budget + 2);
    TestTrue(TEXT("the tied callback runs after the final slot"), bReachedEnd);
    Clock.Cancel(Handle);
    Available = Budget;
    Clock.Restore(Last + Row->IntervalSeconds);
    Frame();
    TestEqual(TEXT("cancelling the stable handle removes the next recurrence"), Accepted, Budget + 2);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicClockFamine, "Mythic.Clock.SettlementFamine",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicClockFamine::RunTest(const FString &) {
    TGuardValue<bool> NoTrading(GetMutableDefault<UMythicWorldSimulationSettings>()->bEnableTrading, false);
    FMythicWorldClockFixture Server;
    if (!Server.Open(*this)) return false;

    FMythicFactionId Governor;
    const auto *Town = Server.SpawnTown(Governor);
    if (!TestNotNull(TEXT("a shipped economy governs a rasterized town"), Town)) return false;
    const auto Cell = Town->GetSettlementData().CenterCell;
    const auto &Policies = GetDefault<UMythicWorldRecordSettings>()->GetRules();
    const auto *Policy = Policies->Find(TAG_LIVINGWORLD_EVENT_FACTION_FAMINE);
    const float Threshold = GetDefault<UMythicWorldSimulationSettings>()->FamineFoodThreshold;
    const float Maximum = GetDefault<UMythicWorldSimulationSettings>()->Economy.MaxReserve;
    if (!TestTrue(TEXT("the configured shortage can occur and inform witnesses"),
        Cell != FMythicCellCoord() && Threshold > -Maximum && Threshold <= 0.f && Policy && Policy->Significance > 0.f)) return false;
    auto &Worker = Server.Worker();
    const double First = Worker.GetNextTickTime();
    const auto Step = [&](float Supply, int32 Expected) {
        Worker.FinishDispatchedWork();
        Server.Factions->ForEachAliveFactionMutable([&](FMythicFactionId, FMythicFactionData &Faction) {
            if (Faction.bHasEconomy) Faction.Reserves.Food = Supply;
        });
        Server.Factions->CommitWrites();
        const double Last = Worker.GetNextTickTime();
        Server.Clock->Restore(Last);
        Server.AdvanceFrame();
        FMythicFactionData Final;
        if (!TestTrue(TEXT("the economy publishes the expected side of the famine threshold"),
            Server.Factions->GetFaction(Governor, Final) && (Final.Reserves.Food < Threshold) == (Supply < Threshold))) return false;
        TArray<FMythicWorldEvent> Events;
        Server.Fabric->QueryEventsByTag(TAG_LIVINGWORLD_EVENT_FACTION_FAMINE, First, Last, MAX_int32, Events);
        return TestEqual(TEXT("the shortage fires once and rearms after recovery"), Events.Num(), Expected)
            && TestFalse(TEXT("the local event belongs to the final governor and uses the authored policy"),
                Events.ContainsByPredicate([&](const auto &Event) {
                    return Event.PrimaryFaction != Governor || Event.Cell != Cell || Event.Significance != Policy->Significance
                        || Event.CategoryFlags != EMythicEventCategory::Diplomacy;
                }));
    };
    return Step(-Maximum, 1) && Step(-Maximum, 1) && Step(Maximum, 1) && Step(-Maximum, 2);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicClockTradeDeficits, "Mythic.Clock.TradeDeficits",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicClockTradeDeficits::RunTest(const FString &) {
    // Trading is optional. Exercise its enabled path with the same authored limits used by a real world.
    auto *WorldSim = GetMutableDefault<UMythicWorldSimulationSettings>();
    TGuardValue<bool> TradingEnabled(WorldSim->bEnableTrading, true);
    FMythicWorldClockFixture Server;
    if (!Server.Open(*this)) return false;
    if (!TestNotNull(TEXT("the authority ledger exists"), Server.World->GetSubsystem<UMythicTradeLedgerSubsystem>())) return false;

    FMythicFactionId Governor;
    auto *Town = Server.SpawnTown(Governor);
    if (!TestNotNull(TEXT("a shipped economy governs a rasterized town"), Town)) return false;
    const auto &Location = Town->GetSettlementData();

    auto &Worker = Server.Worker();
    const auto *Row = Server.Time->SimulationCadence();
    if (!TestNotNull(TEXT("simulation cadence"), Row)) return false;
    const int32 Steps = Row->BudgetFor(Server.World->GetNetMode());
    const auto &Trade = WorldSim->Trading;
    const float Share = Trade.MaxReserveInjectionPerAxisPerTick;
    const float Shortage = Trade.DeficitReserveThreshold - Share - Share;
    const float Delivery = Steps * Share;
    if (!TestTrue(TEXT("one full grant can repay and rearm the shortage"),
            Shortage >= -WorldSim->Economy.MaxReserve && Shortage + Delivery > Trade.DeficitRearmThreshold)) return false;

    const auto &Rules = GetDefault<UMythicWorldRecordSettings>()->GetRules();
    const auto Check = [&](FGameplayTag Tag, double First, double Last) {
        TArray<FMythicWorldEvent> Events;
        Server.Fabric->QueryEventsByTag(Tag, First, Last, MAX_int32, Events);
        if (!TestEqual(TEXT("the recovered shortage leaves exactly one public deed"), Events.Num(), 1)) return false;
        const auto *Rule = Rules->Find(Tag);
        const auto &Event = Events[0];
        return TestTrue(TEXT("the first due step records the governing faction, settlement and trade policy"),
            Rule && Event.PrimaryFaction == Governor && Event.Cell == Location.CenterCell && Event.WorldTime == First
            && Event.CategoryFlags == EMythicEventCategory::Trade && Event.Significance == Rule->Significance);
    };
    const auto RunShortage = [&] {
        Worker.FinishDispatchedWork();
        // Establish opening stocks at the writer barrier. Each capped delivery only applies during TickEconomy.
        Server.Factions->ForEachAliveFactionMutable([&](FMythicFactionId, FMythicFactionData &Faction) {
            if (Faction.bHasEconomy) Faction.Reserves.Materials = Faction.Reserves.Arms = Shortage;
        });
        Server.Factions->CommitWrites();
        Server.Living->EnqueuePlayerResourceDelta(Governor, EMythicResourceType::Materials, Delivery);
        Server.Living->EnqueuePlayerResourceDelta(Governor, EMythicResourceType::Arms, Delivery);
        const double First = Worker.GetNextTickTime();
        const double Last = First + (Steps - 1) * Row->IntervalSeconds;
        Server.Clock->Restore(Last);
        Server.AdvanceFrame();
        FMythicFactionData Final;
        if (!TestTrue(TEXT("the last snapshot alone misses both deficits"), Server.Factions->GetFaction(Governor, Final)
                && Final.Reserves.Materials > Trade.DeficitRearmThreshold && Final.Reserves.Arms > Trade.DeficitRearmThreshold)) {
            return false;
        }
        return Check(TAG_TRADING_EVENT_DEFICIT_MATERIALS, First, Last) && Check(TAG_TRADING_EVENT_DEFICIT_ARMS, First, Last);
    };
    return RunShortage() && RunShortage();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicClockServerTimeFilterTest, "Mythic.Clock.ServerTimeFilter",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicClockServerTimeFilterTest::RunTest(const FString &) {
    FMythicWorldClockFixture Server;
    if (!Server.Open(*this)) return false;
    AMythicGameState *State = Server.World->GetGameState<AMythicGameState>();
    if (!State) State = MythicSessionFixture::Install(Server.World);
    if (!TestNotNull(TEXT("GameState installed for server-time filter test"), State)) return false;

    {
        auto* WorldSettings = Server.World->GetWorldSettings();
        TGuardValue<bool> NetworkFrame(State->bUseAuthorityFrameTime, true);
        const double Start = FApp::GetCurrentTime();
        const double Limit = WorldSettings->MaxUndilatedFrameTime;
        const double Before = FMath::Clamp(FPlatformTime::Seconds() - Start, 0., Limit);
        const double Elapsed = State->GetServerWorldTimeSeconds() - Server.World->GetTimeSeconds();
        const double After = FMath::Clamp(FPlatformTime::Seconds() - Start, 0., Limit);
        TestTrue(TEXT("The network reading includes time spent since frame start"), Elapsed >= Before && Elapsed <= After);
        const float Dilation = WorldSettings->TimeDilation;
        WorldSettings->SetTimeDilation(Dilation * .5f);
        TestEqual(TEXT("Dilated simulation stays on world time"), State->GetServerWorldTimeSeconds(), Server.World->GetTimeSeconds());
        WorldSettings->SetTimeDilation(Dilation);
        bool bSimulationRead = false;
        const auto Handle = FWorldDelegates::OnWorldPreActorTick.AddLambda([&](UWorld* World, ELevelTick, float) {
            if (World != Server.World) return;
            bSimulationRead = true;
            TestEqual(TEXT("Effects in one tick share the simulation timestamp"), State->GetServerWorldTimeSeconds(), World->GetTimeSeconds());
        });
        Server.World->Tick(LEVELTICK_All, 0.f);
        FWorldDelegates::OnWorldPreActorTick.Remove(Handle);
        TestTrue(TEXT("Read the clock during simulation"), bSimulationRead);
    }

    const auto *Settings = Server.Time;
    const double Snap = Settings->ServerTimeSnapThresholdSeconds;
    const int32 Window = FMath::Max(1, Settings->ServerTimeFilterWindowSize);
    const double MaxLag = Settings->ServerTimeMaxLagCompensationSeconds;
    const int32 SnapConfirm = FMath::Max(1, Settings->ServerTimeSnapConfirmSamples);
    if (!TestTrue(TEXT("network time filter settings authored"),
                  Snap > 0. && Window >= 3 && MaxLag > 0. && SnapConfirm >= 2)) {
        return false;
    }

    // Initial sample anchors offset, then a single large outlier is rejected before confirming a real shift.
    State->RecordServerTimeSample(95.0, 90.0, 0.0);
    TestEqual(TEXT("first sample anchors offset"), State->PreciseServerTimeDelta, 5.0);

    State->RecordServerTimeSample(100.0, 90.0, 0.0);
    TestEqual(TEXT("single large outlier does not snap immediately"), State->PreciseServerTimeDelta, 5.0);

    for (int32 i = 1; i < SnapConfirm; ++i) {
        State->RecordServerTimeSample(100.0 + i, 90.0 + i, 0.0);
    }
    TestEqual(TEXT("consecutive consistent samples confirm step jump"), State->PreciseServerTimeDelta, 10.0);

    for (int32 i = 0; i < SnapConfirm; ++i) {
        State->ReplicatedWorldTimeSecondsDouble = FPlatformTime::Seconds() + 10.0 - Snap * (SnapConfirm + 1 - i);
        State->OnRep_ReplicatedWorldTimeSecondsDouble();
    }
    TestTrue(TEXT("a frame of queued packets waits for the latest server reading"), State->bServerTimePending);
    State->ApplyReceivedServerTime();
    TestEqual(TEXT("one delayed frame cannot confirm multiple outliers"), State->ConsecutiveSnapOutliers, 1);
    TestEqual(TEXT("a packet backlog cannot reset the clock"), State->PreciseServerTimeDelta, 10.0);

    // Populate steady window at 10.0, then inject both a delayed packet and an AvgLag spike.
    for (int32 i = 0; i < Window; ++i) {
        State->RecordServerTimeSample(100.0 + i, 90.0 + i, 0.0);
    }
    State->RecordServerTimeSample(200.0 - 0.10, 190.0, 0.0);
    TestEqual(TEXT("median filter rejects isolated server-time delay"), State->PreciseServerTimeDelta, 10.0);

    State->RecordServerTimeSample(201.0, 191.0, MaxLag * 4.0);
    TestEqual(TEXT("isolated AvgLag spike does not pull client clock ahead"), State->PreciseServerTimeDelta, 10.0);

    // Count the first delayed packet toward the burst delivered by a streaming hitch.
    const double Delay = FMath::Min(Snap, MaxLag);
    for (int32 i = 1; i < (Window - 1) / 2; ++i) {
        State->RecordServerTimeSample(201.0 + i - Delay, 191.0 + i, Delay);
    }
    TestEqual(TEXT("a minority burst cannot move the clock"), State->PreciseServerTimeDelta, 10.0);

    const double Shift = Delay * 0.5;
    for (int32 i = 0; i <= Window / 2; ++i) {
        State->RecordServerTimeSample(300.0 + i - Shift, 290.0 + i, 0.0);
    }
    const double Offset = State->PreciseServerTimeDelta;
    TestTrue(TEXT("a new median from uneven frames moves the clock without jumping to it"), Offset < 10. && Offset > 10. - Shift);
    for (int32 i = 0; i < Window; ++i) {
        State->RecordServerTimeSample(400.0 + i - Shift, 390.0 + i, 0.0);
    }
    TestNearlyEqual(TEXT("a consistent change settles within the window"), State->PreciseServerTimeDelta, 10. - Shift);

    for (int32 i = 0; i < SnapConfirm; ++i) {
        State->RecordServerTimeSample(500.0 + i, 490.0 + i, 0.0);
        if (i + 1 < SnapConfirm) {
            TestNearlyEqual(TEXT("An isolated early reading cannot push the clock ahead"), State->PreciseServerTimeDelta, 10. - Shift);
        }
    }
    TestTrue(TEXT("Confirmed receipt times lift a delayed median without snapping"),
             State->PreciseServerTimeDelta > 10. - Shift && State->PreciseServerTimeDelta < 10.);

    for (int32 i = 0; i < Window; ++i) {
        State->RecordServerTimeSample(100.0 + i, 90.0 + i, MaxLag * 4.0);
    }
    TestEqual(TEXT("sustained one-way lag compensation clamped by ServerTimeMaxLagCompensationSeconds"),
              State->PreciseServerTimeDelta, 10.0 + MaxLag);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicClockFarmAndPursuitCadenceTest, "Mythic.Clock.FarmAndPursuitCadence",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicClockFarmAndPursuitCadenceTest::RunTest(const FString &) {
    FMythicWorldClockFixture Server;
    if (!Server.Open(*this)) return false;

    const auto *ClockSettings = Server.Time;
    const FName CadenceIds[] = {
        ClockSettings->FarmingCadenceId, ClockSettings->AvengerPursuitCadenceId, ClockSettings->BountyPursuitCadenceId,
        ClockSettings->VendettaPursuitCadenceId, ClockSettings->ApexHuntCadenceId, ClockSettings->RegionalPressureCadenceId,
        ClockSettings->CampEventsCadenceId, ClockSettings->EncounterEvaluationCadenceId, ClockSettings->CrimeDrainCadenceId,
        ClockSettings->EmergentQuestCleanupCadenceId, ClockSettings->DesignerSpawnerCadenceId, ClockSettings->PlayerFeedbackCadenceId,
        ClockSettings->ScheduleTransitionCadenceId, ClockSettings->CreatureEcologyCadenceId, ClockSettings->PopulationSpawnerCadenceId,
        ClockSettings->TerritoryPatrolSpawnerCadenceId, ClockSettings->TravelerRouteCadenceId, ClockSettings->HabitatCadenceId,
        ClockSettings->GroupSpawnerCadenceId, ClockSettings->TravelerSpawnerCadenceId, ClockSettings->ReviveChannelCadenceId
    };
    for (const FName Id : CadenceIds) {
        const int32 Index = ClockSettings->FindCadence(Id);
        const FMythicCadence *Row = ClockSettings->Cadences.IsValidIndex(Index) ? &ClockSettings->Cadences[Index] : nullptr;
        if (!TestTrue(*FString::Printf(TEXT("cadence %s authored with positive budgets"), *Id.ToString()),
                      Row && Row->IntervalSeconds > 0. && Row->HostBudget > 0 && Row->ServerBudget > 0 && Row->ClientBudget > 0)) {
            return false;
        }
    }

    auto *Crop = NewObject<UMythicCropDefinition>(GetTransientPackage());
    Crop->StageDurations = {10.0f};
    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AMythicFarmPlot *Plot = Server.World->SpawnActor<AMythicFarmPlot>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
    if (!TestNotNull(TEXT("farm plot spawns in authority test world"), Plot)) return false;

    const double StartTime = Server.Clock->GetWorldTime();
    Plot->MoistureSampleTime = StartTime;
    Plot->PlotState.MoistureQ = 255;
    Plot->PlotState.bWithered = false;
    Plot->ApplyPlotState(Crop, 0);
    Plot->ArmGrowthTimerForModelSeconds(Crop->StageDurations[0], Plot->CurrentGrowthSpeed());
    if (!TestTrue(TEXT("planted crop starts immature with Clock deadline armed"),
                  !Plot->IsEmpty() && !Plot->IsMature() && Plot->GetRemainingModelSeconds() > 0.f)) return false;

    Server.Clock->Restore(StartTime + 10.5);
    Server.AdvanceFrame();
    TestTrue(TEXT("planted crop matures on Clock deadline without FTimerHandle"), Plot->IsMature());
    TestEqual(TEXT("mature crop has zero remaining growth seconds"), Plot->GetRemainingModelSeconds(), 0.f);
    if (Plot->FarmingConfig.MoistureDecayPerSecond > 0.f) {
        TestTrue(TEXT("moisture decays against Clock elapsed time"), Plot->GetMoisture01() < 1.0f);
    }
    return true;
}

#endif
