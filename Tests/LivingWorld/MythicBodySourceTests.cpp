#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

#include "AI/NPCs/MythicNpcHusk.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassEntitySubsystem.h"
#include "Replication/MythicMassViewers.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicDirectorSettings.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/LivingWorld/Encounters/EncounterDirector.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"

namespace {
class FWaitForRaidRetirement final : public IAutomationLatentCommand {
public:
    explicit FWaitForRaidRetirement(FAutomationTestBase& InTest) : Test(InTest) {}

    bool Update() override {
        if (FPlatformTime::Seconds() >= Deadline) {
            Test.AddError(FString::Printf(TEXT("Timed out waiting for %s on the island"), WaitingFor));
            return Finish();
        }
        for (const auto& Context : GEngine->GetWorldContexts()) {
            UWorld* World = Context.World();
            if (Context.WorldType == EWorldType::Game && World && World->HasBegunPlay() && World->IsNetMode(NM_Standalone)) {
                return CheckRaid(*World);
            }
        }
        return false;
    }

private:
    FAutomationTestBase& Test;
    const double Deadline = FPlatformTime::Seconds() + 90.;
    const TCHAR* WaitingFor = TEXT("a standalone world");
    TWeakObjectPtr<APlayerController> Controller;
    TWeakObjectPtr<APawn> Target;
    int32 Attempts = 0;
    FMassEntityHandle Member;
    FMythicEntityId Id;

    bool Finish() {
        if (Controller.IsValid() && Target.IsValid() && !Controller->GetPawn()) Controller->Possess(Target.Get());
        return true;
    }

    bool CheckRaid(UWorld& World) {
        auto* Director = World.GetSubsystem<UMythicEncounterDirector>();
        auto* Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
        auto* Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
        auto* Mass = World.GetSubsystem<UMassEntitySubsystem>();
        WaitingFor = TEXT("the authority and navigation");
        if (!Director || !Living || !Living->IsSystemActive() || !Views || !Mass) return false;
        auto& Manager = Mass->GetMutableEntityManager();
        const auto& Raid = UMythicDirectorSettings::Get().FarmRaids;
        if (!Member.IsSet()) {
            WaitingFor = TEXT("a grounded player");
            for (const auto& Viewer : FMythicMassViewers::Read(World).All()) {
                if (!Viewer.bTracksBody || Viewer.bLoading || !Viewer.Pawn.IsValid() || !Viewer.Pawn->GetActorEnableCollision()) continue;
                Target = Viewer.Pawn;
                const auto* Player = Target->FindComponentByClass<UMythicEntityPresentationComponent>();
                if (!Player || !Player->GetAuthorityEntityId().IsValid()) return false;
                WaitingFor = TEXT("a concealed raid site");
                const auto Arrival = Director->RequestEncounter({Raid.RaidNPCType, Target->GetActorLocation(),
                    Raid.MinSpawnDistance, Raid.MaxSpawnDistance, Target.Get(), 1, Attempts++});
                if (!Arrival.Lead.IsSet()) return false;
                FMythicPlacementParams Placement;
                MythicPlacement::SetCapsuleDimensions(Living->GetRoleBodyClass(), Placement);
                Placement.CellCenterXY = Arrival.Location;
                Placement.ScatterRadius = 0.f;
                Placement.ReachableGoal = Target->GetActorLocation();
                FTransform Site;
                Test.TestTrue(TEXT("The concealed site has a complete route to the report"),
                    MythicPlacement::FindValidSpawn(&World, Placement, Site));
                Placement.ReachableGoal = Placement.CellCenterXY + FVector::UpVector * HALF_WORLD_MAX;
                Test.TestFalse(TEXT("The same site cannot dispatch to an unreachable goal"),
                    MythicPlacement::FindValidSpawn(&World, Placement, Site));
                Member = Arrival.Lead;
                const auto& Record = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Member);
                Id = Record.GetEntityId();
                const auto* Identity = Living->GetPersistentNPCRegistry()->FindIdentityRecord(Id);
                const auto* Fight = Manager.GetFragmentDataPtr<FMythicNpcFightFragment>(Member);
                Test.TestTrue(TEXT("The raider has a Mass record, role, faction and encounter origin"),
                    Identity && Identity->Provenance == EMythicEntityIdentityProvenance::Encounter && Record.GetRoleTag().IsValid()
                    && Record.GetFaction().IsValid() && Manager.DoesEntityHaveElement<FMythicEncounterEntityTag>(Member));
                Test.TestTrue(TEXT("One ordered attacker, one public body and no pawn"),
                    Fight && Fight->Focus == Player->GetAuthorityEntityId() && Fight->bOrdered && Fight->Reach > 0.f
                    && Views->Find(Member) && !Living->FindEmbodiedActor(Member)
                    && Director->CountPursuers(Raid.RaidNPCType, Target.Get()) == 1);
                return false;
            }
            return false;
        }
        if (!Controller.IsValid()) {
            WaitingFor = TEXT("contact with the raider");
            if (!Test.TestTrue(TEXT("The dispatch survives until contact"), Manager.IsEntityActive(Member))) return Finish();
            auto* Host = Living->FindHusk(Member);
            if (!Host) return false;
            Test.TestTrue(TEXT("The combat lease belongs to this raider"),
                Host->GetEntityId() == Id && Host->GetMassSource() == Member && Views->Find(Member) && !Living->FindEmbodiedActor(Member));
            if (!Test.TestTrue(TEXT("The target remains present until contact"), Target.IsValid())) return Finish();
            Controller = Cast<APlayerController>(Target->GetController());
            if (!Test.TestTrue(TEXT("The target is a possessed player"), Controller.IsValid())) return Finish();
            Controller->UnPossess();
            return false;
        }
        WaitingFor = TEXT("retirement after losing the target");
        if (Director->CountPursuers(Raid.RaidNPCType) || Living->HasHuskDemand(Member) || Views->Find(Member)
            || (Manager.IsEntityActive(Member) && Manager.DoesEntityHaveElement<FMythicEncounterEntityTag>(Member))) return false;
        Test.TestFalse(TEXT("The player lost a pursuer without killing it"), Living->GetPersistentNPCRegistry()->IsPermaDead(Id));
        Test.TestFalse(TEXT("No body or reservation remains"), Living->FindEmbodiedActor(Member) || Living->FindHusk(Member));
        return Finish();
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSurvivorsRelease, "Mythic.Mass.Bodies.SurvivorsRelease",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FMythicSurvivorsRelease::RunTest(const FString&) {
    ADD_LATENT_AUTOMATION_COMMAND(FWaitForRaidRetirement(*this));
    return true;
}
#endif
