#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "Misc/AutomationTest.h"
#include "Stats/MythicTags_Stats.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/Party/PartySubsystem.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/Life/MythicLifeComponent.h"
#include "GAS/Life/MythicLifeState.h"
#include "GAS/Executions/MythicDeathRecord.h"
#include "GAS/MythicTagComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "World/Entity/MythicEntityPresentationView.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/MythicTags_Inventory.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Tags/MythicMassTags.h"
#include "Mass/Processors/MythicNpcFightProcessor.h"
#include "MassEntityManager.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicIdentitySettings.h"
#include "Settings/MythicPopulationSettings.h"
#include "Tests/Combat/MythicMassHit.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/Interaction/MythicActionStudy.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Death/MythicCorpses.h"
#include "Replication/MythicNpcReplication.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"

namespace {
bool ExerciseNpcDeath(FAutomationTestBase &Test, FMythicNpcTestWorld &Fixture) {
    auto &World = *Fixture.World;
    auto &Living = *Fixture.Living;
    auto &Manager = *Fixture.Manager;
    const auto *Clock = World.GetSubsystem<UMythicClockSubsystem>();
    auto *Actions = World.GetSubsystem<UMythicActionEventSubsystem>();
    auto *Visitor = World.SpawnActor<AMythicPlayerState>();
    const auto VisitorId = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::PlayerCharacter, FGuid::NewGuid());
    if (!Clock || !Actions || !Visitor || !Visitor->AuthoritySetPersistentEntityId(VisitorId)) return false;
    constexpr auto Authored = EMythicEntityIdentityProvenance::AuthoredNPC;
    const auto Guard = Fixture.Place(MythicTestIdentity::GuardRole(), Authored, FVector(580., 0., 0.));
    const auto Rival = Fixture.Place(MythicTestIdentity::BanditRole(), Authored, FVector(650., 0., 0.));
    const auto GuardId = Fixture.Read(Guard).Subject;
    const auto RivalId = Fixture.Read(Rival).Subject;
    Manager.GetFragmentDataChecked<FMythicNpcFightFragment>(Guard).Order(VisitorId, Clock->GetWorldTime());
    const auto ClearOfThreats = [&] {
        const auto &Join = UMythicIdentitySettings::Get().PlayerPlacement.Join;
        const FVector Point = FVector::ForwardVector * Join.Minimum;
        const FMythicNpcArrivalQuery Threats(*Visitor, {}, Point, Join.Maximum);
        double Proximity;
        return Threats.IsConcealed(Point, Proximity);
    };
    Test.TestFalse(TEXT("The active guard blocks a visible arrival"), ClearOfThreats());

    TGuardValue<float> NoDodge(GetMutableDefault<UMythicCombatSettings>()->MaxDodgeChance, 0.f);
    const auto Wound = MythicMassHit::NpcHitsNpc(Living, Rival, Guard, GetDefault<UMythicCombatSettings>()->MinChipDamage);
    if (!Test.TestTrue(TEXT("the guard survives the first hit"), Wound.Lost > 0.f && !Wound.bKilled)) return false;
    auto &Values = Manager.GetFragmentDataChecked<FMythicConditionFragment>(Guard).Values;
    FGameplayTagContainer States;
    bool bStaggered = false;
    for (int32 Blow = 0; Blow < 20 && !bStaggered; ++Blow) {
        Values.Health.Value = Values.MaxHealth;
        MythicMassHit::NpcHitsNpc(Living, Rival, Guard, Values.MaxHealth / 2.f);
        bStaggered = Living.ReadBodyStates(Guard, GuardId, States) && States.HasTagExact(GAS_DEBUFF_STAGGER);
    }
    Test.TestTrue(TEXT("heavy blows stagger the guard"), bStaggered);
    const auto Kill = MythicMassHit::NpcHitsNpc(Living, Rival, Guard, Values.MaxHealth * 10.f);
    if (!Test.TestTrue(TEXT("the second hit kills the guard"), Kill.bKilled)) return false;
    const auto *Stored = Actions->GetCombatLifeStates().FindState(GuardId);
    Test.TestTrue(TEXT("Mass and the shared life record agree that the guard is dead"),
        Manager.GetFragmentDataChecked<FMythicConditionFragment>(Guard).Values.Life.IsDead() && Stored && Stored->IsDead() && Manager.DoesEntityHaveElement<FMythicDeadTag>(Guard));
    Test.TestTrue(TEXT("the guard never comes back"), Living.GetPersistentNPCRegistry()->IsPermaDead(GuardId));
    Test.TestTrue(TEXT("A dead guard no longer blocks arrival"), ClearOfThreats());

    if (!Test.TestTrue(TEXT("the world can save the death"), Living.CaptureLivingWorld().IsValid())) return false;
    const auto &Record = *Living.GetCausalFabric();
    TArray<FMythicWorldEvent> Events;
    Record.QueryEventsBySubject(GuardId, 0., MAX_dbl, Record.GetCapacity(), Events);
    Events.RemoveAll([](const auto &Event) { return Event.EventTag != TAG_WORLD_EVENT_DEATH_PERMANENT; });
    if (!Test.TestEqual(TEXT("the World Record holds one death"), Events.Num(), 1)) return false;
    Test.TestTrue(TEXT("the World Record names the victim"), Events[0].VictimEntityId == GuardId);
    return Test.TestTrue(TEXT("the World Record names the killer"), Events[0].PerpEntityId == RivalId);
}

bool ExerciseBodyImpact(FAutomationTestBase &Test, FMythicNpcTestWorld &Fixture) {
    auto &Living = *Fixture.Living;
    if (!Fixture.SpawnPlayer()) return false;
    auto &Player = *Fixture.Player->GetCombatComponent();
    TGuardValue<float> NoDodge(GetMutableDefault<UMythicCombatSettings>()->MaxDodgeChance, 0.f);
    // Heavy people fly less far, so both victims need the same size and weight.
    auto &Bodies = GetMutableDefault<UMythicPopulationSettings>()->BodyShapes;
    auto SameBody = Bodies;
    SameBody.WeightRange = FVector2f(Bodies.TypicalWeight);
    SameBody.HeightSpread = SameBody.LegSpread = 0.f;
    TGuardValue<FMythicBodyTuning> SameBodies(Bodies, SameBody);
    auto *Sword = NewObject<UItemDefinition>(Fixture.Controller);
    Sword->ItemType = ITEMIZATION_TYPE_EQUIPMENT_WEAPON_SWORD;
    auto *Item = NewObject<UMythicItemInstance>(Fixture.Controller);
    Item->SetOwner(Fixture.Controller);
    Item->InitializeFixtureForTests(Sword, 1, 1);
    auto *Weapon = NewObject<UAttackFragment>(Item);
    Weapon->SetOwnerItemInstance(Item);
    const auto Fall = [&](float DeathImpact, const FVector &Location) -> const FMythicCorpseMotion * {
        const auto Victim = Fixture.Place(MythicTestIdentity::BanditRole(), EMythicEntityIdentityProvenance::Runtime, Location);
        const auto Id = MythicMassHit::Subject(Living, Victim).Id;
        const auto &Shape = Fixture.Manager->GetFragmentDataChecked<FMythicCombatCapsuleFragment>(Victim);
        Weapon->DeathImpactScale = DeathImpact;
        FHitResult High;
        High.bBlockingHit = true;
        High.ImpactPoint = Shape.CenterAt(Location) + FVector::UpVector * Shape.HalfHeight / 2.;
        const auto Kill = MythicMassHit::PlayerHitsNpc(Living, Player, Victim, 1000000.f, false, Weapon, High);
        const auto *Body = Fixture.FindCorpse(Id);
        return Kill.bKilled && Body ? Body->Look->Fall.GetPtrOrNull() : nullptr;
    };
    const auto *Light = Fall(.5f, FVector(400., 0., 0.));
    const auto *Heavy = Fall(1.5f, FVector(400., 300., 0.));
    if (!Test.TestTrue(TEXT("both blows leave a body"), Light && Heavy)) return false;
    Test.TestEqual(TEXT("the light weapon's setting reaches the body"), Light->GetWeaponImpactScale(), .5f);
    Test.TestEqual(TEXT("the heavy weapon's setting reaches the body"), Heavy->GetWeaponImpactScale(), 1.5f);
    Test.TestTrue(TEXT("a heavy weapon throws the body harder"), Heavy->ImpactVelocity.Size() > Light->ImpactVelocity.Size());
    return Test.TestTrue(TEXT("the body falls from where the blow landed"), Heavy->Source == EMythicCorpseImpactSource::HitContact
        && Heavy->ContactHeight == 50 && Heavy->ContactSide == 0);
}

bool ExerciseCompanionRescue(FAutomationTestBase &Test, FMythicNpcTestWorld &Fixture, bool bSurrender) {
    auto &World = *Fixture.World;
    auto *Parties = World.GetSubsystem<UMythicPartySubsystem>();
    auto *Player = World.SpawnActor<AMythicPlayerState>();
    if (!Player || !Parties) return false;
    InitializeAbilityTestPlayer(Player, false);
    auto *Body = InitializeAbilityTestAvatar<AMythicPlayerController>(Player);
    auto *Life = UMythicLifeComponent::FindHealthComponent(Body);
    if (!Life) return false;
    Parties->RegisterController(CastChecked<AMythicPlayerController>(Body->GetController()));
    const auto Near = Body->GetActorLocation() + FVector::ForwardVector * 100.;
    const auto Friend = Fixture.Place(MythicTestIdentity::CivilianRole(), EMythicEntityIdentityProvenance::Runtime, Near);
    const auto Id = Fixture.Read(Friend).Subject;
    const auto &Leader = Player->GetPersistentEntityId();
    Test.TestFalse(TEXT("a nearby stranger does not promise a rescue"), Life->HasNearbyRescuer());
    Test.TestTrue(TEXT("the party accepts the active companion"), Parties->AddCompanion(Leader, Id));
    const auto Companion = FMythicParticipant::Find(World, Id);
    Test.TestTrue(TEXT("the companion can act and use their hands"), Companion && Companion->HasHands());
    Test.TestTrue(TEXT("a companion can help a solo player"), Life->HasNearbyRescuer());
    if (!bSurrender) Test.TestTrue(TEXT("a dismissed companion leaves the rescue roster"),
        Parties->RemoveCompanion(Leader, Id) && !Life->HasNearbyRescuer());
    const TGuardValue<float> NoDodge(GetMutableDefault<UMythicCombatSettings>()->MaxDodgeChance, 0.f);
    const auto Attacker = Fixture.Place(MythicTestIdentity::GuardRole(), EMythicEntityIdentityProvenance::Runtime, Near);
    const auto Fall = [&] {
        MythicMassHit::NpcHitsPlayer(*Fixture.Living, Attacker, *Body, Life->GetMaxHealth() * 5.f, GAS_HIT_NATURALATTACK);
        return Life->GetLifeState().BleedOutAt;
    };
    const double First = Fall();
    if (!bSurrender) return Test.TestTrue(TEXT("death goes straight to the return when nobody can help"), Life->IsDead() && First == 0.);

    const float Hold = GetDefault<UMythicCombatSettings>()->GiveInHoldSeconds;
    if (!Test.TestTrue(TEXT("there is time to change one's mind"), Life->IsDowned() && Hold > 0.f
        && Hold < Life->GetBleedOutRemaining(UMythicClockSubsystem::Now(World)))) return false;
    Life->ServerStartGivingIn(First);
    Life->ServerFinishGivingIn(First, true);
    Test.TestTrue(TEXT("a tap cannot give in"), Life->IsDowned());
    Life->ServerStartGivingIn(First);
    Life->ServerFinishGivingIn(First, false);
    Fixture.Step(Hold);
    Life->ServerFinishGivingIn(First, true);
    Test.TestTrue(TEXT("the original press ended at release"), Life->IsDowned());
    const float Difference = .12f;
    Life->ServerStartGivingIn(First);
    Fixture.Step(Hold - Difference);
    Life->ServerFinishGivingIn(First, true);
    Test.TestTrue(TEXT("an early receipt still needs the server deadline"), Life->IsDowned());
    Life->ServerReviveFromDowned();
    const double Second = Fall();
    if (!Test.TestTrue(TEXT("rescued and then downed again"), Second > First && Life->IsDowned())) return false;
    Life->ServerStartGivingIn(First);
    Fixture.Step(Hold);
    Life->ServerFinishGivingIn(First, true);
    Life->ServerFinishGivingIn(Second, true);
    Test.TestTrue(TEXT("the old press does not belong to this fall"), Life->IsDowned());
    int32 Deaths = 0;
    const auto Observer = Life->OnDeathResolved.AddLambda([&](const FMythicDeathRecord &) { ++Deaths; });
    Life->ServerStartGivingIn(Second);
    Fixture.Step(Hold - Difference);
    Life->ServerFinishGivingIn(Second, true);
    Life->ServerFinishGivingIn(Second, true);
    Test.TestTrue(TEXT("an early repeat cannot shorten the hold"), Life->IsDowned());
    Fixture.Step(Difference);
    Test.TestTrue(TEXT("a full press ends this fall early"), Life->IsDead());
    Life->ServerFinishGivingIn(Second, true);
    Fixture.Step(Second - UMythicClockSubsystem::Now(World) + Hold);
    Life->OnDeathResolved.Remove(Observer);
    return Test.TestEqual(TEXT("neither a repeated release nor the old countdown causes another death"), Deaths, 1);
}

bool ExercisePlayerLife(FAutomationTestBase &Test, FMythicNpcTestWorld &Fixture) {
    auto *CombatSettings = GetMutableDefault<UMythicCombatSettings>();
    const TGuardValue<bool> CoopDown(CombatSettings->bCoopDownStateEnabled, true);
    const TGuardValue<float> BleedOut(CombatSettings->DownedBleedOutSeconds, 10.f);
    const TGuardValue<float> ReviveFraction(CombatSettings->ReviveHealthFraction, .5f);
    const TGuardValue<float> NoDodge(CombatSettings->MaxDodgeChance, 0.f);
    const float Interval = CombatSettings->MovementSampleIntervalSeconds;
    const float MovingThreshold = CombatSettings->MovingSpeedThresholdCmPerSec;
    auto *World = Fixture.World;
    const auto *Actions = World->GetSubsystem<UMythicActionEventSubsystem>();
    if (!Test.TestTrue(TEXT("movement sampling and stagger are configured"),
        Actions && Interval > 0.f && CombatSettings->Poise.ForcePerPoint > 0.f)) return false;

    AMythicPlayerState *VictimPS = World->SpawnActor<AMythicPlayerState>();
    AMythicPlayerState *ReviverPS = World->SpawnActor<AMythicPlayerState>();
    if (!Test.TestTrue(TEXT("player states spawned"), VictimPS != nullptr && ReviverPS != nullptr)) {
        return false;
    }
    InitializeAbilityTestPlayer(VictimPS, false);
    InitializeAbilityTestPlayer(ReviverPS, false);
    AMythicCharacter_Player *VictimPawn = InitializeAbilityTestAvatar<AMythicPlayerController>(VictimPS);
    AMythicCharacter_Player *ReviverPawn = InitializeAbilityTestAvatar<AMythicPlayerController>(ReviverPS);
    if (!Test.TestTrue(TEXT("player avatars possessed"), VictimPawn != nullptr && ReviverPawn != nullptr)) {
        return false;
    }
    UMythicLifeComponent *VictimLife = UMythicLifeComponent::FindHealthComponent(VictimPawn);
    UMythicCombatComponent *VictimASC = VictimPS->GetCombatComponent();
    if (!Test.TestTrue(TEXT("the victim has a life component and stats"), VictimLife && VictimASC)) {
        return false;
    }
    VictimPawn->SetActorLocation(FVector(500.0f, 0.0f, 0.0f));
    auto *Parties = World->GetSubsystem<UMythicPartySubsystem>();
    if (!Test.TestNotNull(TEXT("party membership is available"), Parties)) return false;
    auto *Second = CastChecked<AMythicPlayerController>(ReviverPawn->GetController());
    Parties->RegisterController(CastChecked<AMythicPlayerController>(VictimPawn->GetController()));
    Parties->RegisterController(Second);
    ReviverPawn->SetActorLocation(VictimPawn->GetActorLocation() + FVector::ForwardVector * (CombatSettings->RescueRadius + 1.f));
    Test.TestFalse(TEXT("a distant partner cannot open a rescue window"), VictimLife->HasNearbyRescuer());
    ReviverPawn->SetActorLocation(FVector(620.0f, 0.0f, 0.0f));
    Test.TestTrue(TEXT("a partner within reach can rescue"), VictimLife->HasNearbyRescuer());
    Parties->UnregisterController(Second);
    Test.TestFalse(TEXT("a departing partner no longer counts"), VictimLife->HasNearbyRescuer());
    Parties->RegisterController(Second);

    const auto Attacker = Fixture.Place(MythicTestIdentity::GuardRole(), EMythicEntityIdentityProvenance::Runtime, FVector(400., 0., 0.));
    const auto Strike = [&](float Damage) {
        MythicMassHit::NpcHitsPlayer(*Fixture.Living, Attacker, *VictimPawn, Damage, GAS_HIT_NATURALATTACK);
    };

    const float MaxHealth = 200.0f;
    VictimASC->SetStatBase(STAT_MAX_HEALTH, MaxHealth);
    UMythicCombatComponent::SeedHealth(*VictimASC, MaxHealth);
    UMythicCombatComponent::SeedShield(*VictimASC, 0.0f);
    VictimASC->SetStatBase(STAT_INCOMING_DAMAGE_MULTIPLIER, 1.0f);
    VictimASC->SetStatBase(STAT_POISE, CombatSettings->BasePoise);

    // Movement sampling on player via Clock.
    Fixture.Step(Interval * 1.001);
    VictimPawn->GetCharacterMovement()->Velocity = FVector(MovingThreshold + 150.0f, 0.0f, 0.0f);
    VictimPawn->SetActorLocation(FVector(590.0f, 0.0f, 0.0f));
    Fixture.Step(Interval * 1.001);
    Test.TestTrue(TEXT("player movement sampling activates GAS.State.Moving on Clock"),
             UMythicTagComponent::Has(VictimASC, GAS_STATE_MOVING));
    Test.TestTrue(TEXT("player odometer accrues distance"), VictimLife->GetDistanceSinceStill() > 0.0f);

    // Heavy-hit Stagger on player.
    const float HeavyBlow = CombatSettings->BasePoise * CombatSettings->Poise.HeavyBand / CombatSettings->Poise.ForcePerPoint;
    Strike(HeavyBlow);
    Test.TestTrue(TEXT("heavy hit staggers player"), UMythicTagComponent::Has(VictimASC, GAS_DEBUFF_STAGGER));

    int32 PhaseChanges = 0;
    const FDelegateHandle Observer = VictimLife->OnLifePhaseChanged.AddLambda([&PhaseChanges] { ++PhaseChanges; });
    Strike(MaxHealth * 5.0f);
    Test.TestEqual(TEXT("the owner sees one fall"), PhaseChanges, 1);
    Test.TestEqual(TEXT("the rescue deadline starts on the world clock"), VictimLife->GetLifeState().BleedOutAt,
        UMythicClockSubsystem::Now(*World) + CombatSettings->DownedBleedOutSeconds);
    Test.TestTrue(TEXT("player enters co-op downed state"), VictimLife->IsDowned());
    const auto Bystander = Fixture.Place(MythicTestIdentity::CivilianRole(), EMythicEntityIdentityProvenance::Runtime, FVector(600., 100., 0.));
    // The Blueprint of the player character names this action.
    FindFProperty<FObjectProperty>(AMythicCharacter_Player::StaticClass(), TEXT("ReviveContextActionDefinition"))->SetObjectPropertyValue_InContainer(
        VictimPawn, LoadObject<UObject>(nullptr, TEXT("/Game/Mythic/Interaction/ContextActions/Definitions/DA_Action_Revive.DA_Action_Revive")));
    const auto CanHelp = [&](const FMythicEntityId& Id) {
        const auto Offers = FMythicActionStudy(*Fixture.Living, Id).Gather(VictimPS->GetPersistentEntityId());
        return Offers.Num() == 1 && Offers[0].IsAvailable() && Offers[0].Effect.Helps == VictimPS->GetPersistentEntityId();
    };
    const auto *Action = VictimPawn->GetReviveAction();
    if (!Test.TestTrue(TEXT("the rescue has an authored hold and reach"),
            Action && Action->HoldDurationSeconds > 0.f && Action->MaximumRangeCentimeters > 0.f)) return false;
    const FVector Contact = VictimPawn->GetActorLocation();
    const FVector Eyes = VictimPawn->GetPawnViewLocation();
    const FVector From = Eyes - FVector::ForwardVector * Action->MaximumRangeCentimeters;
    Test.TestEqual(TEXT("aiming at the face sees a player in first person"),
        FMythicEntityPresentationView::LookPoint(VictimPawn, Contact, From, FVector::ForwardVector), Eyes);
    const FVector Crown = Contact + FVector::UpVector * VictimPawn->GetSimpleCollisionCylinderExtent().Z;
    const FVector NearFace = Crown - FVector::ForwardVector * VictimPawn->GetSimpleCollisionRadius();
    Test.TestEqual(TEXT("the very top of the head is in focus up close"),
        FMythicEntityPresentationView::LookPoint(VictimPawn, Contact, NearFace, FVector::ForwardVector), Crown);
    Test.TestEqual(TEXT("looking at the waist still works"),
        FMythicEntityPresentationView::LookPoint(VictimPawn, Contact, From, (Contact - From).GetSafeNormal()), Contact);
    Test.TestEqual(TEXT("a prop keeps its own point"),
        FMythicEntityPresentationView::LookPoint(nullptr, Contact, From, FVector::ForwardVector), Contact);
    const auto HelperId = Fixture.Manager->GetFragmentDataChecked<FMythicIdentityFragment>(Bystander).GetEntityId();
    const auto Reviver = FMythicParticipant::Find(*World, ReviverPS->GetPersistentEntityId());
    const auto Neighbour = FMythicParticipant::Find(*World, HelperId);
    if (!Test.TestTrue(TEXT("a player and an NPC are offered the same help"), Reviver && Neighbour
        && CanHelp(ReviverPS->GetPersistentEntityId()) && CanHelp(HelperId))) return false;

    int32 Interruptions = 0;
    const auto Begin = [&] {
        return VictimLife->ServerBeginReviveHold(*Reviver, FSimpleDelegate::CreateWeakLambda(Second, [&] { ++Interruptions; }));
    };
    const double Sample = Action->HoldDurationSeconds * .25;
    Test.TestFalse(TEXT("a tap cannot rescue"), VictimLife->ServerPerformRevive(*Reviver));
    Test.TestTrue(TEXT("an ally starts to help"), Begin());
    Fixture.Step(Sample);
    Test.TestTrue(TEXT("the fallen player sees progress during the press"), VictimLife->GetReviveProgress01() > 0.f);
    Test.TestFalse(TEXT("an early completion cannot turn a press into automatic help"), VictimLife->ServerPerformRevive(*Reviver));
    Test.TestFalse(TEXT("a second helper cannot steal the rescue"), VictimLife->ServerPerformRevive(*Neighbour));
    VictimLife->CancelReviveHold(VictimPawn);
    Test.TestTrue(TEXT("only the original helper can release"), VictimLife->GetReviveProgress01() > 0.f);
    VictimLife->CancelReviveHold(Second);
    Test.TestEqual(TEXT("releasing clears progress"), VictimLife->GetReviveProgress01(), 0.f);
    Test.TestEqual(TEXT("releasing is quiet"), Interruptions, 0);

    Test.TestTrue(TEXT("a released action can start over"), Begin());
    const auto Near = ReviverPawn->GetActorLocation();
    ReviverPawn->SetActorLocation(VictimPawn->GetActorLocation() + FVector::ForwardVector * (Action->MaximumRangeCentimeters + 1.f));
    Fixture.Step(Sample);
    Test.TestEqual(TEXT("moving out interrupts the helper once"), Interruptions, 1);
    Test.TestFalse(TEXT("starting outside reach fails"), Begin());
    ReviverPawn->SetActorLocation(Near);
    Test.TestTrue(TEXT("returning allows another hold"), Begin());
    MythicMassHit::NpcHitsPlayer(*Fixture.Living, Attacker, *ReviverPawn, 12.f, GAS_HIT_NATURALATTACK);
    UMythicLifeComponent::FindHealthComponent(ReviverPawn)->ServerSetHealthFraction(1.f);
    Fixture.Step(Sample);
    Test.TestEqual(TEXT("a hit breaks the press even when healed before the next sample"), Interruptions, 2);
    Test.TestFalse(TEXT("late completion cannot revive after damage"), VictimLife->ServerPerformRevive(*Reviver));
    Test.TestTrue(TEXT("a new press starts at zero"), Begin() && VictimLife->GetReviveProgress01() == 0.f);
    Fixture.Step(Action->HoldDurationSeconds + Sample);
    Test.TestTrue(TEXT("a full bar still needs the same player's completion"),
        VictimLife->GetReviveProgress01() == 1.f && VictimLife->IsDowned());
    Test.TestTrue(TEXT("one completed press stands the player up"), VictimLife->ServerPerformRevive(*Reviver));
    Test.TestFalse(TEXT("player revived cleanly from downed state"), VictimLife->IsDowned());
    Test.TestEqual(TEXT("getting up clears the old deadline"), VictimLife->GetLifeState().BleedOutAt, 0.);
    Test.TestEqual(TEXT("revive progress does not replay the fall"), PhaseChanges, 2);
    VictimLife->OnLifePhaseChanged.Remove(Observer);
    Test.TestTrue(TEXT("revived player has authored revive health"),
             VictimLife->GetHealth() >= MaxHealth * CombatSettings->ReviveHealthFraction - KINDA_SMALL_NUMBER
             && VictimLife->GetHealth() <= MaxHealth);

    Strike(MaxHealth * 5.0f);
    Test.TestTrue(TEXT("the NPC uses the same reach and time"), VictimLife->ServerPerformRevive(*Neighbour));
    Fixture.Step(Sample);
    Test.TestTrue(TEXT("NPC help is visible while underway"), VictimLife->IsDowned() && VictimLife->GetReviveProgress01() > 0.f);
    Fixture.Step(Action->HoldDurationSeconds);
    Test.TestFalse(TEXT("an NPC can complete the rescue"), VictimLife->IsDowned());

    int32 PlayerDeaths = 0;
    FMythicDeathRecord PlayerDeathRecord;
    VictimLife->OnDeathResolved.AddLambda([&](const FMythicDeathRecord &Record) {
        ++PlayerDeaths;
        PlayerDeathRecord = Record;
    });
    Strike(MaxHealth * 5.0f);
    Test.TestTrue(TEXT("player re-enters downed state"), VictimLife->IsDowned());
    const auto Saved = VictimLife->GetLifeState();
    Fixture.Step(CombatSettings->DownedBleedOutSeconds * .5f);
    VictimLife->ServerReviveFromDowned();
    VictimLife->RestoreLifeState(Saved, UMythicClockSubsystem::Now(*World));
    Test.TestEqual(TEXT("restoring a rescue does not grant a fresh window"), VictimLife->GetLifeState().BleedOutAt, Saved.BleedOutAt);
    Fixture.Step(CombatSettings->DownedBleedOutSeconds * .5f + 1.);
    Test.TestTrue(TEXT("player dies after Clock bleed-out"), VictimLife->IsDead());
    Test.TestTrue(TEXT("player has GAS.State.Dead"), UMythicTagComponent::Has(VictimASC, GAS_STATE_DEAD));
    Test.TestEqual(TEXT("player bleed-out emits one DeathRecord"), PlayerDeaths, 1);
    Test.TestTrue(TEXT("the death record names the player and the guard who struck them down"),
        PlayerDeathRecord.VictimId == VictimPS->GetPersistentEntityId()
        && PlayerDeathRecord.KillerId == MythicMassHit::Subject(*Fixture.Living, Attacker).Id);
    const FMythicEntityLifeState *PlayerStored = Actions->GetCombatLifeStates().FindState(VictimPS->GetPersistentEntityId());
    Test.TestTrue(TEXT("entity life store retains Dead phase for player"), PlayerStored && PlayerStored->IsDead());
    return true;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSoloDeathTest, "Mythic.Combat.Life.SoloAndCompanion",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSoloDeathTest::RunTest(const FString &) {
    return RunNpcTest(*this, [](auto &Test, auto &Fixture) { return ExerciseCompanionRescue(Test, Fixture, false); });
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicGiveInTest, "Mythic.Combat.Life.GiveIn",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicGiveInTest::RunTest(const FString &) {
    return RunNpcTest(*this, [](auto &Test, auto &Fixture) { return ExerciseCompanionRescue(Test, Fixture, true); });
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNpcDeathTest, "Mythic.Combat.Life.NpcDeath",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicNpcDeathTest::RunTest(const FString &) {
    return RunNpcTest(*this, ExerciseNpcDeath);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicBodyImpactTest, "Mythic.Combat.Life.WeaponThrowsBody",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicBodyImpactTest::RunTest(const FString &) {
    return RunNpcTest(*this, ExerciseBodyImpact);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPlayerLifeTest, "Mythic.Combat.Life.EntityKeyed",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPlayerLifeTest::RunTest(const FString &) {
    return RunNpcTest(*this, ExercisePlayerLife);
}

#endif
