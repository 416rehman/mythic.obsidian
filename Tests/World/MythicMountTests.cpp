#if WITH_DEV_AUTOMATION_TESTS
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Misc/AutomationTest.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicTagComponent.h"
#include "AI/Mounts/MythicRiddenPawn.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Mounts/MythicTags_Mounts.h"
#include "GAS/MythicTags_GAS.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameModeBase.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicMassRowEvents.h"
#include "Mass/MythicMassSignals.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommonFragments.h"
#include "MassEntitySubsystem.h"
#include "MassMovementFragments.h"
#include "Player/MythicPlayerController.h"
#include "Progression/MythicStatLedgerComponent.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicCombatSettings.h"
#include "Tests/Interaction/MythicActionStudy.h"
#include "Tests/Combat/MythicMassHit.h"
#include "Tests/Itemization/MythicNpcEquipmentFixture.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicEntityPresentationView.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcSpawner.h"
#include "World/LivingWorld/Spawn/MythicDomesticPopulation.h"

static bool ExerciseMounts(FAutomationTestBase& Test, UGameInstance& Game) {
    auto* World = Game.GetWorld();
    if (!World || !World->SetGameMode(FURL())) return false;
    World->InitializeActorsForPlay(FURL());
    auto* Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto* Domestic = Living->GetDomesticPopulation();
    auto& Manager = World->GetSubsystemChecked<UMassEntitySubsystem>()->GetMutableEntityManager();
    auto* Views = World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    auto* Clock = World->GetSubsystem<UMythicClockSubsystem>();
    auto* Player = World->SpawnActor<AMythicPlayerState>();
    InitializeAbilityTestPlayer(Player, false);
    auto* Rider = InitializeAbilityTestAvatar<AMythicPlayerController>(Player, World->GetAuthGameMode()->DefaultPawnClass.Get());
    auto* PC = Rider ? Rider->GetController<AMythicPlayerController>() : nullptr;
    if (!Test.TestTrue(TEXT("The player can approach an animal"), PC && Domestic && Views)) return false;
    const auto* Human = MythicNpcSpawner::GetKinds().RoleKind;
    const auto* Capsule = Rider->GetCapsuleComponent();
    Test.TestTrue(TEXT("The player can make physical contact at the authored human width"),
        Human && FMath::IsNearlyEqual(Capsule->GetUnscaledCapsuleRadius(), Human->Body.Radius)
        && Capsule->GetCollisionObjectType() == ECC_Pawn && Capsule->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block);
    Rider->ForEachComponent<UPrimitiveComponent>(true, [&Test](const UPrimitiveComponent* Part) {
        if (Part->IsQueryCollisionEnabled()) {
            Test.TestTrue(Part->GetName() + TEXT(" leaves the camera free"), Part->GetCollisionResponseToChannel(ECC_Camera) != ECR_Block);
        }
    });
    const auto Keeper = Player->GetPersistentEntityId();
    const auto Stranger = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::PlayerCharacter, FGuid::NewGuid());
    int32 Tested = 0;
    for (const auto& Entry : MythicNpcSpawner::GetKinds().Definitions) {
        const auto* Definition = Entry.Get();
        if (!Definition || !Definition->Riding.IsRideable()) continue;
        const FGameplayTag Kind = Definition->Profile.KindTag;
        const auto* Ledger = Player->GetStatLedgerComponent();
        const int64 Claims = Ledger->GetCounter(TAG_Stat_Mount_Claimed);
        const auto Placement = FGuid::NewGuid();
        const auto Id = Domestic->PlaceMount(Placement, Kind, FTransform::Identity);
        if (!Test.TestTrue(TEXT("A trained animal has a persistent identity"), Id.IsValid())) return false;
        Test.TestTrue(TEXT("Reloading an anchor reuses the animal"), Id == Domestic->PlaceMount(Placement, Kind, FTransform::Identity));
        const auto Animal = Domestic->Find(Id);
        MythicNpcSpawner::ActivateAgents(Manager, *Living, {{Animal, FVector::ZeroVector}});
        const auto* View = Views->Find(Animal);
        if (!Test.TestNotNull(TEXT("Full Mass contact published"), View)) return false;
        const auto Subject = View->Frame.Instance;
        Test.TestTrue(TEXT("A live NPC publishes reactions on its motion frame"),
            MythicMassRowEvents::RecordForEntity(*World, Animal, EMythicMassRowEventKind::Flinch)
            && View->Frame.Events.HasKind(EMythicMassRowEventKind::Flinch));
        const auto& Shape = Manager.GetFragmentDataChecked<FMythicCombatCapsuleFragment>(Animal);
        const FMythicEntityPresentationView Projection(World, Subject);
        const FVector Center = Shape.CenterAt(Manager.GetFragmentDataChecked<FTransformFragment>(Animal).GetTransform().GetLocation());
        Test.TestTrue(TEXT("Aim uses the same contact as combat, below the nameplate"),
            Projection.GetInteractionWorldLocation().Equals(Center, 1.)
            && Projection.GetPresentationAnchorWorldLocation().Z > Center.Z);
        FMythicActionStudy User(*PC);
        const auto Action = Definition->Riding.Action->ActionTag;
        const auto Step = Shape.Radius + Capsule->GetScaledCapsuleRadius();
        Rider->SetActorLocation(Center + FVector::ForwardVector * (Definition->Riding.Action->MaximumRangeCentimeters + 1.));
        Test.TestTrue(TEXT("Reach is measured from the body"), Domestic->AvailableMount(Animal, Keeper, Center, false) == Definition
            && !User.Do(Id, Action) && User.Failure == CONTEXT_ACTION_REASON_OUT_OF_RANGE);
        const bool bViewer = !World->IsNetMode(NM_DedicatedServer);
        TArray<FMassEntityHandle> Nearby;
        const auto Discover = [&](const FVector& At) {
            Views->GatherNearby(At, Step, Nearby);
            return Nearby.Contains(Animal);
        };
        Test.TestEqual(TEXT("Only rendering worlds index the trained animal"), Discover(FVector::ZeroVector), bViewer);
        Rider->SetActorLocation(FVector(Step, 0., Capsule->GetScaledCapsuleHalfHeight()));
        Rider->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
        auto* ASC = Rider->GetCombatComponent();
        const auto Revision = Manager.GetFragmentDataChecked<FMythicSaddleFragment>(Animal).Revision;
        FGameplayTag Failure;
        auto Mount = [&] { return User.Actions.Perform(Keeper, Id, Action, Revision, Failure); };
        UMythicTagComponent::Add(*ASC, FGameplayTagContainer(GAS_STATE_INCOMBAT));
        Test.TestFalse(TEXT("Combat suspends mounting"), Mount());
        UMythicTagComponent::Remove(*ASC, FGameplayTagContainer(GAS_STATE_INCOMBAT));
        // Domestic animals can be avoiding a nearby predator while standing at their tether.
        Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Animal).bEscaping = true;
        if (!Test.TestTrue(TEXT("Use the authored seat through the live action provider"), Mount())) return false;
        auto* Seat = PC->GetPawn<AMythicRiddenPawn>();
        if (!Test.TestNotNull(TEXT("Rider drives the predicted pawn"), Seat)) return false;
        Test.TestTrue(TEXT("The seat blocks movement and lets the camera fade pass through"),
            Seat->GetCapsuleComponent()->GetCollisionResponseToChannel(ECC_Camera) == ECR_Overlap
            && Seat->GetCapsuleComponent()->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block);
        Test.TestTrue(TEXT("The rider remains the player avatar"), ASC->GetAvatarActor() == Rider
            && UMythicTagComponent::Has(ASC, TAG_GAS_State_Mounted) && Rider->GetActorScale3D().Equals(FVector::OneVector));
        Test.TestTrue(TEXT("A rider can still take what they ride over"), User.Act().IsValid());
        Test.TestTrue(TEXT("Only the driver changes"), Views->Resolve(Subject) == Animal && Domestic->SelectedMount(Keeper) == Id
            && Manager.DoesEntityHaveElement<FMassCustomMovementTag>(Animal)
            && !Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Animal).bEscaping);
        FText Refusal;
        auto Call = [&] { return Domestic->CallMount(Keeper, *Rider, Refusal); };
        Test.TestTrue(TEXT("The occupied seat refuses a second mount or whistle"), !Mount() && !Call() && !Refusal.IsEmpty());
        const FVector Stop = -(FVector::ForwardVector + FVector::UpVector) * (Definition->Riding.CallDistance + Step);
        Seat->SetActorLocation(Seat->GetActorLocation() + Stop, false, nullptr, ETeleportType::TeleportPhysics);
        const auto Feet = Seat->GroundPose();
        Seat->ReleaseRider();
        Test.TestTrue(TEXT("Repossess without a replacement avatar"), PC->GetPawn() == Rider && !Rider->GetAttachParentActor()
            && !UMythicTagComponent::Has(ASC, TAG_GAS_State_Mounted));
        const auto& Floor = Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Animal).Floor;
        Test.TestTrue(TEXT("The first ground probe starts at the dismount layer"), Floor.Contact.Equals(Feet.GetLocation())
            && Floor.NavigationZ == Feet.GetLocation().Z && Floor.Check == EMythicFloorCheck::None);
        PC->SetViewTarget(Rider);
        TSet<FPrimitiveComponentId> Hidden;
        PC->BuildHiddenComponentList(Rider->GetActorLocation(), Hidden);
        Test.TestTrue(TEXT("A camera pushed into the rider hides the body"), Hidden.Contains(Rider->GetMesh()->GetPrimitiveSceneId()));
        Hidden.Reset();
        PC->BuildHiddenComponentList(Rider->GetActorLocation() - Stop, Hidden);
        Test.TestFalse(TEXT("Clearing the obstruction restores the body"), Hidden.Contains(Rider->GetMesh()->GetPrimitiveSceneId()));
        Test.TestTrue(TEXT("Resume movement from the exact stop"), !Manager.DoesEntityHaveElement<FMassCustomMovementTag>(Animal)
            && Views->Resolve(Subject) == Animal && Manager.GetFragmentDataChecked<FTransformFragment>(Animal).GetTransform().Equals(Feet)
            && Manager.GetFragmentDataChecked<FMythicDomesticFragment>(Animal).Center.Equals(Feet.GetLocation()));
        Views->Update(Manager);
        Test.TestFalse(TEXT("The original site no longer yields the animal"), Discover(FVector::ZeroVector));
        Test.TestEqual(TEXT("A moved animal appears at its new location"), Discover(Feet.GetLocation()), bViewer);
        Test.TestFalse(TEXT("The last offer expired"), Mount());
        Test.TestTrue(TEXT("A stranger cannot borrow the seat"), !Domestic->AvailableMount(Animal, Stranger, Feet.GetLocation(), false));
        const auto Range = Definition->Riding.CallDistance;
        Rider->SetActorLocation(Feet.GetLocation() + FVector::ForwardVector * (Range + Step));
        Test.TestTrue(TEXT("A distant mount explains the range limit"), !Call() && !Refusal.IsEmpty());
        const auto OutOfRange = Refusal;
        const FString* Reason = FTextInspector::GetSourceString(OutOfRange);
        Test.TestTrue(TEXT("The whistle explains the refusal without giving movement instructions"),
            OutOfRange.ShouldGatherForLocalization() && Reason && !Reason->Contains(TEXT("Move closer")));
        Rider->SetActorLocation(Feet.GetLocation() + FVector::ForwardVector * (Range * .5f));
        auto& Route = Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Animal);
        Route.bEngaged = true;
        Test.TestTrue(TEXT("The animal cannot abandon a fight"), !Call() && !Refusal.IsEmpty() && !Refusal.EqualTo(OutOfRange));
        const auto Fighting = Refusal;
        Route.bEngaged = false;
        UMythicTagComponent::Add(*ASC, FGameplayTagContainer(GAS_STATE_INCOMBAT));
        Test.TestTrue(TEXT("Combat prevents whistling as well as riding"), !Call() && !Refusal.IsEmpty() && !Refusal.EqualTo(Fighting));
        UMythicTagComponent::Remove(*ASC, FGameplayTagContainer(GAS_STATE_INCOMBAT));
        auto* Statuses = Game.GetSubsystem<UMythicStatusRegistry>();
        const auto* Stun = Statuses->FindStatusByMeter(EMythicStatusMeter::Stun);
        const float Longest = GetDefault<UMythicCombatSettings>()->MaxStatusDurationSeconds;
        const auto Afflict = [&](const UMythicStatusEffectDefinition* Status) {
            return MythicMassHit::NpcGivesNpcStatus(*Living, Animal, Animal, Status->StatusType, Longest);
        };
        const auto Recover = [&] {
            const double Now = Clock->GetWorldTime() + Longest;
            Clock->Restore(Now);
            Living->RefreshAgentMovement(Animal, Manager.GetFragmentDataChecked<FMythicConditionFragment>(Animal), Now);
        };
        if (!Test.TestTrue(TEXT("A stun immobilizes the mount"), Afflict(Stun) && Route.TopSpeed() == 0.f)) return false;
        Test.TestNull(TEXT("An immobilized mount cannot take a rider"), Domestic->AvailableMount(Animal, Keeper, Feet.GetLocation(), false));
        const auto& Animation = Manager.GetFragmentDataChecked<FMythicNpcAnimationFragment>(Animal);
        Route.bEscaping = true;
        Test.TestTrue(TEXT("The whistle requests a path without overriding the stun"), Call() && Refusal.IsEmpty()
            && Route.bTravel && !Route.bEscaping && Route.bReplan && Route.RouteSpeed() == 0.f && !Route.WantsRoute(Animation)
            && Manager.GetFragmentDataChecked<FTransformFragment>(Animal).GetTransform().Equals(Feet));
        const auto Goal = Route.Destination;
        Recover();
        Test.TestTrue(TEXT("Recovery resumes the same journey without another whistle"),
            Route.RouteSpeed() > 0.f && Route.bTravel && Route.WantsRoute(Animation) && Route.Destination == Goal);
        Test.TestTrue(TEXT("Repeating the same call keeps the path and explains why"),
            !Call() && !Refusal.IsEmpty() && Route.bTravel && Route.Destination == Goal);
        UMythicDomesticPopulation::FCheckpoint Save;
        Test.TestTrue(TEXT("One roster saves with the world"), Domestic->CaptureCheckpoint(Save)
            && Save.Rows.ContainsByPredicate([&](const auto& Row) {
                return Row.Id == Id && Row.Home.Owner == Keeper && Row.Saddle && Row.Saddle->bSelected
                    && !Row.Saddle->Seat.IsValid() && Row.Pose.Equals(Feet);
            }));
        Rider->SetActorLocation(Feet.GetLocation() + FVector(Step, 0., Capsule->GetScaledCapsuleHalfHeight()));
        if (!Test.TestTrue(TEXT("Mount again with a new offer"), User.Do(Id, Action))) return false;
        Test.TestEqual(TEXT("A first claim counts once across both rides"), Ledger->GetCounter(TAG_Stat_Mount_Claimed), Claims + 1);
        const auto* Movement = PC->GetPawn<AMythicRiddenPawn>()->GetCharacterMovement();
        const float Normal = Movement->MaxWalkSpeed;
        const auto* Slow = Statuses->FindStatusByMeter(EMythicStatusMeter::Slow);
        if (!Test.TestTrue(TEXT("The NPC accepts the authored slow"), Afflict(Slow))) return false;
        Test.TestTrue(TEXT("Slow affects prediction and the active Mass NPC"), Movement->MaxWalkSpeed < Normal
            && Movement->MaxWalkSpeed == Manager.GetFragmentDataChecked<FMythicNpcAgentFragment>(Animal).TopSpeed());
        Recover();
        Test.TestEqual(TEXT("Slow removal restores riding speed"), Movement->MaxWalkSpeed, Normal);
        Test.TestTrue(TEXT("An animal can die under its rider"), MythicMass::MarkDead(*World, Animal, Id));
        Test.TestTrue(TEXT("Losing the mount returns control and clears the selection"), PC->GetPawn() == Rider
            && !UMythicTagComponent::Has(ASC, TAG_GAS_State_Mounted) && !Domestic->SelectedMount(Keeper).IsValid() && !Domestic->Owns(Id));
        Test.TestTrue(TEXT("The same frame lingers for death and rejects later reactions"),
            !Views->Resolve(Subject).IsSet() && Views->Lingers(Animal)
            && !MythicMassRowEvents::RecordForEntity(*World, Animal, EMythicMassRowEventKind::Flinch));
        Views->Forget(MakeArrayView(&Animal, 1));
        Test.TestFalse(TEXT("Retiring the public frame retires its spatial entry"), Discover(Feet.GetLocation()));
        Test.TestTrue(TEXT("A retired frame cannot receive a delayed action"), !Views->Resolve(Subject).IsSet()
            && !MythicMassRowEvents::RecordForEntity(*World, Animal, EMythicMassRowEventKind::Swing));
        ++Tested;
    }
    return Test.TestTrue(TEXT("The game ships a rideable kind"), Tested > 0);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMountTest, "Mythic.World.Mounts",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMountTest::RunTest(const FString&) {
    ADD_LATENT_AUTOMATION_COMMAND(MythicNpcPossessionTests::FWaitForCatalog(*this, [](FAutomationTestBase& Test, UGameInstance& Game) {
        Test.TestTrue(TEXT("Every step with the mounts ran"), ExerciseMounts(Test, Game));
    }));
    return true;
}
#endif
