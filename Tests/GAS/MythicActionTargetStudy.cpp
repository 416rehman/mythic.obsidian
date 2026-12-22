#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "AI/Party/PartySubsystem.h"
#include "GAS/Abilities/MythicAbilityCost_Stamina.h"
#include "GAS/Abilities/MythicGA_AbilityWindow.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GameFramework/GameModeBase.h"
#include "MassAbilityTargeting.h"
#include "MassCommonFragments.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "Player/MythicFactionStandingComponent.h"
#include "Progression/Skills/MythicAbilityCatalog.h"
#include "Replication/MythicMassViewers.h"
#include "Settings/MythicCombatSettings.h"
#include "Tests/Combat/MythicAbilityTravelFixture.h"
#include "Tests/Combat/MythicAbilityWindowTestFixture.h"
#include "Tests/Combat/MythicSessionRulesTestGameState.h"
#include "Tests/GAS/MythicAbilityStudyTimings.h"
#include "Tests/GAS/MythicModifierTrial.h"
#include "Tests/Itemization/MythicTestItemCatalog.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"

namespace MythicActionTargets {
using namespace UE::MassAbilities;
using namespace MythicEffectStudy;

struct FSeeker {
    FParticipant Subject;
    FMythicEntityId Id;
};

UMythicGA_AbilityWindow *Activate(FAutomationTestBase &Test, AMythicPlayerState &Player, FName &ActionId, FGameplayTag &Status) {
    auto *ASC = Player.GetMythicAbilitySystemComponent();
    auto *Skills = Player.GetSkillComponent();
    ASC->SetTagRelationshipMapping(GetDefault<UMythicCombatSettings>()->DefaultAbilityTagRelationshipMapping.LoadSynchronous());
    // Keep the shipped damage rule, but let the test choose the number of recipients independently of aiming.
    const auto &Definitions = Skills->GetCatalog()->GetDefinitions();
    const FMythicAbilityActionProfile *Damage = nullptr;
    for (const auto &Definition : Definitions) {
        Damage = Definition->Actions.FindByPredicate([](const FMythicAbilityActionProfile &Profile) {
            return Profile.Work == EMythicAbilityActionWork::Offensive && Profile.MinimumDamage > 0.f
                && Profile.StatusApplication == EMythicAbilityStatusApplication::Direct && Profile.StatusChance == 1.f
                && Profile.StatusType.IsValid();
        });
        if (Damage) break;
    }
    if (!Test.TestNotNull(TEXT("A damaging skill always attempts a status"), Damage)) return nullptr;
    for (const auto &Definition : Definitions) {
        const auto *Class = Definition->RuntimeAbility.LoadSynchronous();
        const auto *Default = Class ? Cast<UMythicGA_AbilityWindow>(Class->GetDefaultObject()) : nullptr;
        if (!Default || Default->InitialIntent != EMythicAbilityIntent::Self || Default->AdditionalCosts.Num() != 1) continue;
        const auto *Cost = Cast<UMythicAbilityCost_Stamina>(Default->AdditionalCosts[0]);
        if (!Cost) continue;
        auto *Skill = DuplicateObject<UMythicSkillDefinition>(Definition, &Player);
        ActionId = Damage->ActionId;
        Status = Damage->StatusType;
        auto *Action = Skill->Actions.FindByPredicate([&](const auto &Row) { return Row.ActionId == ActionId; });
        if (!Action) Action = &Skill->Actions.AddDefaulted_GetRef();
        *Action = *Damage;
        Action->MaximumTargets = 0;
        Action->bOneTargetPerShare = false;
        RegisterAbilityTestDefinition(Skills, Skill, true, Skill->bUseLegacyModifierProgression);
        Skills->ServerEquipSkill(0, Skill);
        auto *Window = Skills->GetWindow(0);
        if (!Test.TestNotNull(*Skill->GetName(), Window)) return nullptr;
        auto *Life = UMythicLifeComponent::FindHealthComponent(ASC->GetAvatarActor());
        if (!Test.TestNotNull(TEXT("The equipped player has a stamina record"), Life)) return nullptr;
        const float Capacity = Life->GetStaminaSample().Maximum;
        if (!Test.TestTrue(TEXT("The character can pay for the learned skill at full stamina"),
            Life->AdjustStamina(Capacity) && Life->CanSpendStamina(Cost->AtLevel(Skills->GetSkillLevel(Skill))))) return nullptr;
        if (!Test.TestTrue(*Skill->GetName(), Skills->PressSkill(0))) return nullptr;
        if (Window->IsAwaitingCommit()) Player.GetWorld()->Tick(LEVELTICK_All, Window->WindupSeconds + UE_KINDA_SMALL_NUMBER);
        return Test.TestTrue(TEXT("The equipped cast commits after windup"), Window->IsWindowAuthority()) ? Window : nullptr;
    }
    return nullptr;
}

struct FSearch {
    FCohort &Group;
    AMythicPlayerState &Player;
    UMythicPartySubsystem &Parties;
    FVector Center;
    float Radius;
    FGameplayTag Status;
    FSeeker Opponent;
    FMythicCombatQueryContext Context;
    TMap<FMassEntityHandle, int32> Rows;
    TArray<FTargetIdentity> Identities;
    FTargetSelection Selection;
    TArray<int32> Accepted;

    bool Place(FMythicFactionId Faction, int32 Count, int32 Held) {
        const int32 Width = FMath::CeilToInt(FMath::Sqrt(double(Count)));
        const int32 Total = Count + Held + 1;
        TArray<FMythicNpcSpawn> Population;
        TArray<MythicNpcSpawner::FAgentSite> Sites;
        Population.Reserve(Total);
        Sites.Reserve(Total);
        for (int32 I = 0; I < Total; ++I) {
            FMythicNpcSpawnRequest Request;
            Request.Seed = I + 1;
            if (I == Count) {
                Request.Role = MythicTestIdentity::BanditRole();
                Request.Purpose = EMythicNpcPurpose::Ambush;
                Request.Faction = Group.Living->GetRoleCatalog().EnemyFaction;
            } else {
                Request.Role = MythicTestIdentity::GuardRole();
                Request.Purpose = EMythicNpcPurpose::Patrol;
                Request.SourceFaction = Faction;
            }
            // Distinct, increasing distances give an expected order independent of grid iteration.
            const double Angle = UE_DOUBLE_TWO_PI * (I % Width) / Width;
            const double Distance = Radius * (I < Count ? FMath::Sqrt((I + 1.) / (Count + 1.)) : 2. + double(I - Count) / Total);
            Request.Location = Center + FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.) * Distance;
            Request.Cell = Group.Living->GetTerritoryGrid()->WorldToCell(Request.Location);
            if (!MythicNpcSpawner::PrepareSpawn(*Group.Living, Request, Population.AddDefaulted_GetRef())) return false;
            Sites.Add({{}, Request.Location});
        }
        if (!Group.Activate(Population, Sites)) return false;
        Group.Subjects.Reserve(Count + Held);
        Rows.Reserve(Count);
        Identities.Reserve(Count);
        for (int32 I = 0; I < Total; ++I) {
            const auto Entity = Sites[I].Entity;
            const auto Id = Population[I].Identity.GetEntityId();
            if (I == Count) {
                Opponent = {Participant(Entity), Id};
                continue;
            }
            Group.Subjects.Add({Entity, Id});
            if (I < Count) {
                Rows.Add(Entity, I);
                Identities.Add({Participant(Entity), Id.GetAuthorityGuid()});
            }
        }
        Selection.Reserve(Count, Count);
        Accepted.Reserve(Count);
        return true;
    }

    bool Select(const FSeeker &Owner, int32 Limit) {
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicActionTargets_Select);
        if (!Selection.Begin({nullptr, Radius, Limit}, Owner.Subject, Identities)) return false;
        FMythicCombatQueryFilter Filter;
        Filter.SourceEntityId = Owner.Id;
        Filter.bIncludeActors = false;
        Filter.bExcludeDowned = true;
        int32 Found = 0;
        if (!FMythicCombatQueryResolver::VisitMassSphere(Context, Center, Radius, Filter,
                [&](FMassEntityHandle Entity, const FMythicEntityId &Id) {
                    const auto *Index = Rows.Find(Entity);
                    if (!Index || Group.Subjects[*Index].Id != Id) return;
                    const auto &Pose = Group.Manager->GetFragmentDataChecked<FTransformFragment>(Entity).GetTransform();
                    if (Selection.Offer(*Index, FVector::Distance(Center, Pose.GetLocation()), {}, {}) == ETargetResult::Candidate)
                        ++Found;
                }) || Found != Identities.Num()) return false;
        Accepted.Reset();
        const int32 Selected = Selection.Visit([&](const FTargetChoice &Choice) {
            const int32 I = Choice.Index;
            const auto &Id = Group.Subjects[I].Id;
            if (!Group.Matches(I) || Participant(Group, I) != Choice.Subject || Id.GetAuthorityGuid() != Choice.Identity
                || !UMythicCombatRelationshipLibrary::IsHostileForAbilityEffects(Group.Fixture.World, Owner.Id, Id)) return false;
            Accepted.Add(I);
            return true;
        });
        return Selected == Accepted.Num();
    }

    bool Expect(FAutomationTestBase &Test, const FSeeker &Owner, int32 Limit, int32 First, int32 Repeats) {
        const int32 Count = Identities.Num();
        const int32 Expected = FMath::Min(Count - First, Limit ? Limit : Count);
        const int32 Held = Group.Living->NumActiveHusks();
        MythicAbilityStudy::FTimings Timing;
        Timing.Milliseconds.Reserve(Repeats);
        for (int32 Iteration = 0; Iteration < Repeats; ++Iteration) {
            if (!Timing.Sample([&] { return Select(Owner, Limit); })
                || !Test.TestEqual(TEXT("Eligible identities"), Accepted.Num(), Expected)
                || !Test.TestEqual(TEXT("Search acquires no bodies"), Group.Living->NumActiveHusks(), Held)) return false;
            for (int32 I = 0; I < Expected; ++I) {
                if (Accepted[I] != I + First) {
                    Test.AddError(FString::Printf(TEXT("Expected target %d at place %d, got %d"), I + First, I, Accepted[I]));
                    return false;
                }
            }
        }
        const auto Label = FString::Printf(TEXT("ActionTargets source=%s limit=%d excluded=%d selected=%d held=%d scratch=%llu"),
            Owner.Id == Opponent.Id ? TEXT("npc") : TEXT("player"), Limit, First, Expected, Held, uint64(Selection.GetWorkingSize()));
        Timing.Report(Test, *Label, Count);
        return true;
    }

    bool PrepareGuards(FAutomationTestBase &Test, TConstArrayView<FMythicAbilityRecipient> Targets) const {
        auto *World = Group.Fixture.World;
        auto *Brain = World->GetSubsystem<UMythicCognitiveBrainSubsystem>();
        const auto *Registry = Group.Living->GetPersistentNPCRegistry();
        const int32 Budget = UMythicPopulationSettings::Get().Agents.EquipmentPerFrame;
        if (!Brain || !Registry || Budget <= 0 || Targets.IsEmpty()) return false;
        // Leave the last group waiting so the same attack also exercises immediate equipment.
        const int32 Steps = FParse::Param(FCommandLine::Get(), TEXT("MythicStudyImmediate")) ? 0 : (Targets.Num() - 1) / Budget;
        const double Now = UMythicClockSubsystem::Now(*World);
        double Total = 0., Worst = 0.;
        for (int32 Step = 0; Step < Steps; ++Step) {
            const double Begin = FPlatformTime::Seconds();
            Group.Living->MassCombat().Advance(*Group.Manager, *Brain, Now);
            const double Elapsed = FPlatformTime::Seconds() - Begin;
            Total += Elapsed;
            Worst = FMath::Max(Worst, Elapsed);
        }
        int32 Ready = 0;
        for (const auto &Target : Targets) {
            const auto *Record = Registry->FindNpcInventory(Target.Id);
            Ready += Record && Record->Gear.IsValid();
        }
        Test.AddInfo(FString::Printf(TEXT("Equipment ready=%d waiting=%d steps=%d total_ms=%.3f worst_ms=%.3f"),
            Ready, Targets.Num() - Ready, Steps, Total * 1000., Worst * 1000.));
        return Test.TestEqual(TEXT("Each step prepares the configured number of guards"), Ready, Steps * Budget);
    }

    FGuid GrantWard(FAutomationTestBase &Test, UMythicGA_AbilityWindow &Window, FName ActionId,
                    const FMythicAbilityRecipient &Ally, FMythicCondition &Reserve) const {
        if (!Test.TestTrue(TEXT("Recruit the guard"), Parties.AddCompanion(Player.GetCanonicalPlayerKey(), Ally.Id))) return {};
        FMythicAbilityQuery Query;
        Query.Radius = Radius;
        Query.bParty = true;
        Query.bRequireLOS = false;
        const auto Found = Window.QueryAbilityRecipients(Query, Center, FVector::ZeroVector);
        const auto *Target = Found.FindByPredicate([&](const auto &Candidate) { return Candidate.Id == Ally.Id; });
        if (!Test.TestTrue(TEXT("Party search returns the guard without an actor"),
                Target && Target->IsMass() && !Target->Actor.IsValid())) return {};
        const float Duration = GetDefault<UMythicLifeComponent>()->CombatTagDuration;
        const float Amount = Window.GetAbilityMaxHealth(Window.GetWindowAvatar());
        if (!Test.TestTrue(TEXT("The caster can supply a ward"), Amount > 0.f && Duration > 0.f)) return {};
        auto *State = Group.Fixture.World->GetGameState<AMythicGameState>();
        if (!Test.TestNotNull(TEXT("The server clock has a game state"), State)) return {};
        const auto First = Window.GrantShieldToRecipient(*Target, ActionId, Amount, Duration);
        if (!Test.TestTrue(TEXT("Grant the first ward"), First.IsValid())) return {};
        FGuid Grant;
        {
            const MythicSessionFixture::FNetworkFrame Networked(*State);
            Grant = Window.GrantShieldToRecipient(*Target, ActionId, Amount, Duration);
        }
        if (!Test.TestTrue(TEXT("Recasting replaces the ward"), Grant.IsValid() && First != Grant)
            || !Test.TestEqual(TEXT("The first grant retired"), Window.GetOwnedShieldRemaining(First), 0.f)
            || !Group.Living->ReadBodyCondition(Ally.Entity, Ally.Id, Reserve)) return {};
        const float Shield = Reserve.Shield.Value;
        const float Limit = Reserve.MaxShield;
        Group.Living->MassCombat().KeepPermanentShield(Ally.Entity, Reserve);
        if (!Test.TestTrue(TEXT("Saved limit excludes the ward"), Limit > Reserve.MaxShield)
            || !Test.TestEqual(TEXT("Saved balance excludes the ward"),
                Shield - Reserve.Shield.Value, Window.GetOwnedShieldRemaining(Grant), KINDA_SMALL_NUMBER)
            || !Test.TestTrue(TEXT("Dismiss the guard"), Parties.RemoveCompanionFromAnyParty(Ally.Id))
            || !Test.TestFalse(TEXT("Cannot refresh a ward on a hostile guard"),
                Window.GrantShieldToRecipient(*Target, ActionId, Amount, Duration).IsValid())) return {};
        return Grant;
    }

    bool ExpectDamage(FAutomationTestBase &Test, UMythicGA_AbilityWindow &Window, FName ActionId,
                      TConstArrayView<FMythicAbilityRecipient> Targets) const {
        if (!PrepareGuards(Test, Targets)) return false;
        const auto Action = Window.BeginAbilityAction(ActionId);
        if (!Test.TestTrue(TEXT("Open the damage action"), Action.IsValid())) return false;
        ON_SCOPE_EXIT { Window.EndAbilityAction(Action); };
        const int32 Held = Group.Living->NumActiveHusks();
        const FGuid Cast = Window.GetWindowActivationId();
        int32 Hurt = 0, Dodged = 0, Shielded = 0, Applied = 0;
        double ApplySeconds = 0.;
        FMythicCondition Before, After, Reserve;
        for (int32 I = 0; I < Targets.Num(); ++I) {
            const auto &Target = Targets[I];
            FGuid Grant;
            float Given = 0.f;
            if (Shielded == 0) {
                Grant = GrantWard(Test, Window, ActionId, Target, Reserve);
                if (!Test.TestTrue(TEXT("Protect the companion before the attack"), Grant.IsValid())) return false;
                Given = Window.GetOwnedShieldRemaining(Grant);
            }
            if (!Group.Living->ReadBodyCondition(Target.Entity, Target.Id, Before)) return false;
            const double Begin = FPlatformTime::Seconds();
            const auto Hit = Window.ApplyActionToRecipient(Target, Action);
            ApplySeconds += FPlatformTime::Seconds() - Begin;
            if (!Hit.bAccepted || Window.ApplyActionToRecipient(Target, Action).bAccepted
                || !Group.Living->ReadBodyCondition(Target.Entity, Target.Id, After)) {
                Test.AddError(FString::Printf(TEXT("Expected one accepted hit on recipient %d, first accepted %d"), I, Hit.bAccepted));
                return false;
            }
            if (Grant.IsValid()) {
                const float Remaining = Window.GetOwnedShieldRemaining(Grant);
                Window.RemoveOwnedShield(Grant);
                if (!Group.Living->ReadBodyCondition(Target.Entity, Target.Id, After)
                    || !Test.TestEqual(TEXT("Withdrawing the ward preserves the reserve"), After.Shield.Value, Reserve.Shield.Value, KINDA_SMALL_NUMBER)
                    || !Test.TestEqual(TEXT("Withdrawing the ward restores the limit"), After.MaxShield, Reserve.MaxShield)
                    || !Test.TestEqual(TEXT("Hit and ward agree on the cost"), Remaining + Hit.ShieldAbsorbed, Given, KINDA_SMALL_NUMBER)) return false;
                if (!Hit.bDodged) {
                    Test.AddInfo(FString::Printf(TEXT("Party ward granted=%g absorbed=%g remaining=%g held=%d"), Given, Hit.ShieldAbsorbed, Remaining, Held));
                    if (!Test.TestTrue(TEXT("The ward pays before health"),
                        Hit.ShieldAbsorbed > 0.f && (Hit.HealthLost == 0.f || Remaining == 0.f))) return false;
                }
            }
            const float Start = Before.IsSet() ? Before.Health.Value : After.MaxHealth;
            if (!FMath::IsNearlyEqual(Start - After.Health.Value, Hit.HealthLost, KINDA_SMALL_NUMBER)) {
                Test.AddError(FString::Printf(TEXT("Recipient %d started at %g, lost %g and finished at %g"),
                    I, Start, Hit.HealthLost, After.Health.Value));
                return false;
            }
            if (After.Statuses.ContainsByPredicate([&](const FMythicStatusSpill &Effect) {
                return Effect.Status == Status && Effect.Activation == Cast && Effect.Remaining > 0.;
            })) {
                if (Hit.bDodged || Hit.bKilled) {
                    Test.AddError(FString::Printf(TEXT("A dodged or lethal hit left a status on recipient %d"), I));
                    return false;
                }
                ++Applied;
            }
            Hurt += Hit.HealthLost > 0.f && Hit.ShieldAbsorbed == 0.f;
            Dodged += Hit.bDodged;
            Shielded += Hit.ShieldAbsorbed > 0.f;
        }
        int32 Equipped = 0;
        int32 Archived = 0;
        const auto *Registry = Group.Living->GetPersistentNPCRegistry();
        if (!Registry) return false;
        for (const auto &Target : Targets) {
            if (const auto *Row = Registry->FindNpcInventory(Target.Id)) {
                Equipped += Row->Gear.IsValid();
                Archived += !Row->InventorySnapshot.IsEmpty();
            }
        }
        Test.AddInfo(FString::Printf(TEXT("Ability hits=%d health only=%d dodges=%d shields=%d held=%d apply_ms=%.3f equipped=%d archives=%d %s=%d"),
            Targets.Num(), Hurt, Dodged, Shielded, Held, ApplySeconds * 1000., Equipped, Archived, *Status.ToString(), Applied));
        return Test.TestTrue(TEXT("A hit spends the companion ward"), Shielded > 0)
            && Test.TestEqual(TEXT("Every other hit reaches health or misses"), Hurt + Shielded + Dodged, Targets.Num())
            && Test.TestTrue(TEXT("The cast leaves its status on Mass recipients"), Applied > 0)
            && Test.TestEqual(TEXT("Every guard uses its equipment"), Equipped, Targets.Num())
            && Test.TestEqual(TEXT("Hitting a fresh guard never writes a save archive"), Archived, 0)
            && Test.TestEqual(TEXT("The attack borrows no ability actor"), Group.Living->NumActiveHusks(), Held);
    }

    bool ExpectSkill(FAutomationTestBase &Test, UMythicGA_AbilityWindow &Window, FName ActionId, int32 Limit, int32 Repeats) const {
        const int32 Count = Identities.Num();
        const int32 Expected = Limit ? FMath::Min(Count, Limit) : Count;
        const int32 Held = Group.Living->NumActiveHusks();
        FMythicAbilityQuery Query;
        Query.Radius = Radius;
        Query.MaxTargets = Limit;
        Query.bRequireLOS = false;
        MythicAbilityStudy::FTimings Timing;
        Timing.Milliseconds.Reserve(Repeats);
        TArray<FMythicAbilityRecipient> Targets;
        for (int32 Iteration = 0; Iteration < Repeats; ++Iteration) {
            Timing.Sample([&] {
                Targets = Window.QueryAbilityRecipients(Query, Center, FVector::ZeroVector);
                return true;
            });
            if (!Test.TestEqual(TEXT("The skill reaches every ranked target"), Targets.Num(), Expected)
                || !Test.TestEqual(TEXT("The skill borrows no ability actor"), Group.Living->NumActiveHusks(), Held)) return false;
            for (int32 I = 0; I < Targets.Num(); ++I) {
                const auto &Subject = Group.Subjects[I];
                if (Targets[I].Entity != Subject.Entity || Targets[I].Id != Subject.Id) {
                    Test.AddError(FString::Printf(TEXT("The skill chose a different identity at place %d"), I));
                    return false;
                }
            }
        }
        const auto Label = FString::Printf(TEXT("ActionTargets source=skill limit=%d selected=%d held=%d"), Limit, Expected, Held);
        Timing.Report(Test, *Label, Count);
        return Limit != 0 || ExpectDamage(Test, Window, ActionId, Targets);
    }
};

bool Compare(FAutomationTestBase &Test, FCohort &Group) {
    auto *World = Group.Fixture.World;
    if (!World) return false;
    const auto &Bounds = GetDefault<UMythicCombatSettings>()->AbilityQueries;
    auto &Config = GetMutableDefault<UMythicPopulationSettings>()->HuskPool;
    const int32 Normal = Config.HuskLimit(World->GetNetMode());
    int32 Count = Normal + 1, Available = Normal, Repeats = 1;
    FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRecipients="), Count);
    FParse::Value(FCommandLine::Get(), TEXT("MythicStudyAvailable="), Available);
    FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRepeats="), Repeats);
    const bool bPlayerBusy = FParse::Param(FCommandLine::Get(), TEXT("MythicStudyPlayerBusy"));
    if (bPlayerBusy && (Available != 0 || Config.HusksPerPlayer >= Normal || Config.HusksPerPlayer <= 0)) return false;
    const int32 Slots = FMath::Max(Normal, Available);
    if (Count <= 0 || Count > MAX_int32 - Slots - 1 || Available < 0 || Repeats <= 0) return false;
    TOptional<TGuardValue<FMythicHuskPoolConfig>> Expanded;
    if (Available > Normal) {
        if (Available != Count) return false;
        auto Capacity = Config;
        Capacity.HostHuskLimit = Capacity.ServerHuskLimit = Capacity.HusksPerPlayer = Count;
        Expanded.Emplace(Config, Capacity);
    }
    if (!Group.Start()) return false;
    auto *Mode = World->GetAuthGameMode();
    const auto Faction = MythicTestIdentity::CivicFaction(*Group.Living);
    auto *Parties = World->GetSubsystem<UMythicPartySubsystem>();
    auto *Player = World->SpawnActor<AMythicPlayerState>();
    if (!Player || !Mode || !Parties || !Faction.IsValid()) return false;
    InitializeAbilityTestPlayer(Player, false);
    auto *Avatar = InitializeAbilityTestAvatar(Player, Mode->DefaultPawnClass.Get());
    if (!Avatar || !MythicAbilityTravel::Begin(*Avatar, Bounds.Radius.Max)) return false;
    Player->GetFactionStanding()->SetStanding(Faction, Player->GetFactionStanding()->GetHostileThreshold());
    auto &Diplomacy = *Group.Living->GetFactionDatabase();
    const auto Enemy = Diplomacy.FindFactionId(Group.Living->GetRoleCatalog().EnemyFaction);
    if (!Enemy.IsValid() || Enemy == Faction) return false;
    Diplomacy.SetRelationship(Enemy, Faction, EMythicFactionRelation::Hostile);
    Diplomacy.CommitWrites();
    FName ActionId;
    FGameplayTag Status;
    auto *Window = Activate(Test, *Player, ActionId, Status);
    if (!Test.TestNotNull(TEXT("Open a learned skill"), Window)) return false;
    ON_SCOPE_EXIT { Window->EndAbilityWindow(EMythicAbilityWindowEnd::Cancelled); };

    FSearch Search{Group, *Player, *Parties, Avatar->GetActorLocation(), Bounds.Radius.Max, Status};
    const int32 Held = bPlayerBusy ? Config.HusksPerPlayer : Slots - Available;
    if (!Test.TestTrue(TEXT("Place guards in range and other NPCs outside"), Search.Place(Faction, Count, Held))) return false;
    if (bPlayerBusy) {
        if (!Test.TestEqual(TEXT("One viewer for hit claims"), FMythicMassViewers::Read(*World).All().Num(), 1)) return false;
        for (int32 I = Count; I < Group.Subjects.Num(); ++I) {
            const auto &Other = Group.Subjects[I];
            if (!Group.Living->ClaimHit(Other.Entity, Other.Id)) return false;
        }
        if (!Test.TestEqual(TEXT("Only the player's share is busy"), Group.Living->NumActiveHusks(), Held)) return false;
    } else if (!Test.TestTrue(TEXT("Reserve unrelated slots without charging the player"), Group.HoldOthers(Count))) return false;
    if (!Test.TestTrue(TEXT("NPC sees the patrol as hostile"),
            UMythicCombatRelationshipLibrary::IsHostileForAbilityEffects(World, Search.Opponent.Id, Group.Subjects[0].Id))) return false;
    MythicAbilityStudy::FTimings Capture;
    for (int32 I = 0; I < Repeats; ++I) {
        if (!Capture.Sample([&] {
            Search.Context.Capture(*World, FMythicCombatQueryContext::EActorQueries::Direct);
            return Search.Context.IsValid();
        })) return false;
    }
    Capture.Report(Test, TEXT("ActionTargets source=capture"), Count);
    const FSeeker Owner{{1, 1}, Player->GetPersistentEntityId()};
    const int32 Limits[] = {1, FMath::Max(1, Count / 2), 0};
    for (const int32 Limit : Limits) {
        if (!Search.Expect(Test, Owner, Limit, 0, Repeats) || !Search.Expect(Test, Search.Opponent, Limit, 0, Repeats)) return false;
    }
    const auto &Nearest = Group.Subjects[0].Id;
    if (!Parties->AddCompanion(Player->GetCanonicalPlayerKey(), Nearest)
        || !Search.Expect(Test, Owner, 1, 1, 1)
        || !Parties->RemoveCompanionFromAnyParty(Nearest)
        || !Search.Expect(Test, Owner, 1, 0, 1)) return false;
    for (const int32 Limit : Limits) {
        if (!Test.TestTrue(TEXT("Compare current skill recipients"), Search.ExpectSkill(Test, *Window, ActionId, Limit, Repeats))) return false;
    }
    return bPlayerBusy || Group.ReleaseOthers(Count);
}

class FCompareActions final : public IAutomationLatentCommand {
    FAutomationTestBase &Test;
    FStatCohort Group;
    FMythicTestItemCatalog Equipment;

public:
    explicit FCompareActions(FAutomationTestBase &InTest) : Test(InTest) {}

    virtual bool Update() override {
        const auto *Catalog = Group.Game.IsValid() ? Group.Game->GetSubsystem<UMythicAbilityCatalog>() : nullptr;
        if (!Catalog || !Catalog->IsReady() || !Group.Stats()) {
            if (Catalog && FPlatformTime::Seconds() < Group.Deadline) return false;
            Test.AddError(TEXT("The ability catalogue and stat registry must load before choosing a skill."));
            return true;
        }
        return Equipment.RunWhenReady(Test, *Group.Game, [&] {
            Test.TestTrue(TEXT("Compare targets of a learned skill"), Compare(Test, Group));
        });
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicActionTargetStudy, "Mythic.GAS.MassExperiment.ActionTargets",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMythicActionTargetStudy::RunTest(const FString &) {
    ADD_LATENT_AUTOMATION_COMMAND(MythicActionTargets::FCompareActions(*this));
    return true;
}

#endif
