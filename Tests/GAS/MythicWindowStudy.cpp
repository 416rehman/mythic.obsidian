#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "GAS/Abilities/MythicAbilityCost_Stamina.h"
#include "GAS/Abilities/MythicGA_AbilityWindow.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "GameModes/MythicTags_Session.h"
#include "GameFramework/GameModeBase.h"
#include "Itemization/Affixes/MythicItemizationDataRegistrySubsystem.h"
#include "MassAbilityRuntime.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Settings/MythicCombatSettings.h"
#include "Stats/MythicStatDefinition.h"
#include "Tests/Combat/MythicAbilityTravelFixture.h"
#include "Tests/Combat/MythicAbilityWindowTestFixture.h"
#include "Tests/Combat/MythicSessionRulesTestGameState.h"
#include "Tests/GAS/MythicEffectStudy.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "UObject/StrongObjectPtr.h"

namespace MythicWindowStudy {
using namespace UE::MassAbilities;
using FUtility = UMythicAttributeSet_Utility;

constexpr FParticipant Caster{1, 1};
constexpr uint32 FirstResident = Caster.Number + 1;

struct FReference {
    bool bRecovery = false;
    int32 Definition = INDEX_NONE;
    float Before = 0.f;
    float Paid = 0.f;
    FTimespan Windup;
    FTimespan Duration;
    FTimespan CooldownTime;
    FGameplayTag CooldownTag;
    FMassAbilityContext Context;
    float Transit = 0;
    float Distance = 0;
    FName Movement;

    bool Schedule(const UMythicSkillDefinition &Skill, FMassAbilityActionSpec &Action) {
        const auto Param = [](const TArray<FMythicAbilityParameter> &Params, FName Name) {
            return Params.FindByPredicate([Name](const auto &Entry) { return Entry.Name == Name; });
        };
        const auto *Recovery = Param(Skill.Parameters, TEXT("Recovery"));
        for (const auto &Profile : Skill.Actions) {
            if (Profile.Work != EMythicAbilityActionWork::Utility) continue;
            const auto *Time = Param(Profile.Parameters, TEXT("Transit"));
            if (!Time) continue;
            if (Recovery) return false;
            const auto *Length = Param(Profile.Parameters, TEXT("Distance"));
            Recovery = Param(Profile.Parameters, TEXT("Recovery"));
            if (!Length || !Recovery) return false;
            Transit = Time->Value;
            Distance = Length->Value;
            Movement = Profile.ActionId;
        }
        bRecovery = Recovery != nullptr;
        const float Seconds = Recovery ? Transit + Recovery->Value : Action.Duration.Fixed;
        Duration = FTimespan::FromSeconds(Seconds);
        if (Recovery) Action.Tasks.Add({{}, {{}, Seconds}, GAS_EVENT_SKILL_END, EMassAbilityResponse::Complete});
        return true;
    }
};

struct FProgress {
    EActionStage Stage = EActionStage::Pending;
    bool bCooldownEnded = false;

    bool Observe(const FReference &Ref, const FActionHandle &Cast, const FActionEvent &Event, FTimespan Elapsed) {
        if (Event.Stage == EActionStage::CooldownEnded) {
            if (bCooldownEnded || Event.Tag != Ref.CooldownTag || Elapsed != Ref.CooldownTime) return false;
            bCooldownEnded = true;
            return true;
        }
        if (Event.Handle != Cast || Event.Result != EActionResult::Accepted) return false;
        switch (Event.Stage) {
        case EActionStage::Committed:
            if (Stage != EActionStage::Pending || !Elapsed.IsZero()) return false;
            break;
        case EActionStage::Ready:
            if (Stage != EActionStage::Committed || Elapsed != Ref.Windup) return false;
            break;
        case EActionStage::Signal:
            if (!Ref.bRecovery || Stage != EActionStage::Ready || Event.Tag != GAS_EVENT_SKILL_END
                    || Elapsed != Ref.Windup + Ref.Duration) return false;
            break;
        case EActionStage::Completed:
            if (Stage != (Ref.bRecovery ? EActionStage::Signal : EActionStage::Ready)
                    || Elapsed != Ref.Windup + Ref.Duration) return false;
            break;
        default:
            return false;
        }
        Stage = Event.Stage;
        return true;
    }
};

struct FLifecycle {
    TArray<FGuid> Began;
    TArray<FGuid> Finished;
    TArray<FMythicAbilityMovementReceipt> Travel;
    double ArrivedAt = 0;

    void Receive(const FMythicAbilityMovementReceipt &Receipt, UWorld *World) {
        Travel.Add(Receipt);
        ArrivedAt = World->GetTimeSeconds();
    }

    void Observe(const FGameplayEventData *Event) {
        const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Event->ContextHandle);
        auto &Ids = Event->EventTag == GAS_EVENT_SKILL_BEGIN ? Began : Finished;
        Ids.Add(Context ? Context->SourceActivationId : FGuid{});
    }
};

FGameplayTagQuery Requirements(const FGameplayTagContainer &Required, const FGameplayTagContainer &Blocked) {
    if (Required.IsEmpty() && Blocked.IsEmpty()) return {};
    FGameplayTagQueryExpression Both;
    Both.AllExprMatch();
    if (!Required.IsEmpty()) Both.AddExpr(FGameplayTagQueryExpression().AllTagsMatch().AddTags(Required));
    if (!Blocked.IsEmpty()) Both.AddExpr(FGameplayTagQueryExpression().NoTagsMatch().AddTags(Blocked));
    return FGameplayTagQuery::BuildQuery(Both);
}

struct FTrial {
    MythicEffectStudy::FCohort Group;
    // Step real character movement without advancing the pinned Mass population.
    FAbilityCombatFixture Live;
    TWeakObjectPtr<AMythicCharacter_Player> Avatar;
    TWeakObjectPtr<AMythicCharacter_Player> Target;
    FMassAbilityProgram Program;
    FActionRuntime Runtime{Program};
    TWeakObjectPtr<AMythicPlayerState> Player;
    TWeakObjectPtr<UMythicGA_AbilityWindow> Running;
    TSharedRef<FLifecycle> Lifecycle = MakeShared<FLifecycle>();
    double BeganAt = 0;
    uint64 LastFrame = MAX_uint64;
    FGameplayTag Stamina;
    TArray<FReference> References;

    bool Load(FAutomationTestBase &Test, int32 Count, int32 Held) {
        if (!Group.Create(Count, Held) || !Group.CheckRecipients(Test)) return false;
        if (!Test.TestNotNull(TEXT("Install the session rules"), MythicSessionFixture::Install(Live.World))) return false;
        Player = Live.World->SpawnActor<AMythicPlayerState>();
        if (!Test.TestNotNull(TEXT("Player"), Player.Get())) return false;
        InitializeAbilityTestPlayer(Player.Get(), false);
        auto *Mode = Group.Fixture.World->GetAuthGameMode();
        if (!Mode) return false;
        Avatar = InitializeAbilityTestAvatar(Player.Get(), Mode->DefaultPawnClass.Get());
        const auto *Settings = GetDefault<UMythicCombatSettings>();
        auto *Opponent = Live.World->SpawnActor<AMythicPlayerState>();
        if (!Opponent) return false;
        InitializeAbilityTestPlayer(Opponent, false);
        Target = InitializeAbilityTestAvatar(Opponent, Mode->DefaultPawnClass.Get());
        if (!Test.TestNotNull(TEXT("Opponent"), Target.Get())) return false;
        Target->SetActorLocation(FVector(0, -Settings->AbilityQueries.Radius.Max, Target->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()));
        if (!Test.TestNotNull(TEXT("Possessed avatar"), Avatar.Get()) ||
            !Test.TestTrue(TEXT("Start player world"), MythicAbilityTravel::Begin(*Avatar, Settings->AbilityQueries.Radius.Max))) return false;
        auto *Mapping = Settings->DefaultAbilityTagRelationshipMapping.LoadSynchronous();
        auto *Registry = Live.Game->GetSubsystem<UMythicItemizationDataRegistrySubsystem>();
        if (!Registry || !Mapping) return false;
        auto *ASC = Player->GetMythicAbilitySystemComponent();
        ASC->SetTagRelationshipMapping(Mapping);
        const auto *Stat = Registry->FindStat(FUtility::GetCurrentStaminaAttribute());
        if (!Test.TestNotNull(TEXT("Stamina stat"), Stat)) return false;
        Stamina = Stat->StatTag;
        const FMassAbilityParameter Parameter{Stamina};
        FText Error;
        if (!Program.Compile(MakeArrayView(&Parameter, 1), {}, Error)) {
            Test.AddError(Error.ToString());
            return false;
        }

        for (const auto &Tag : {GAS_EVENT_SKILL_BEGIN.GetTag(), GAS_EVENT_SKILL_END.GetTag()})
            ASC->GenericGameplayEventCallbacks.FindOrAdd(Tag).AddSP(Lifecycle, &FLifecycle::Observe);
        return !Player->GetSkillComponent()->GetCatalog()->GetDefinitions().IsEmpty();
    }

    bool Next(FAutomationTestBase &Test) {
        auto *Skills = Player->GetSkillComponent();
        const auto &Skill = Skills->GetCatalog()->GetDefinitions()[References.Num()];
        if (!Skill->RuntimeAbility.LoadSynchronous()) return false;
        Skills->LearnSkill(Skill);
        Skills->ServerEquipSkill(0, Skill);
        auto *ASC = Player->GetMythicAbilitySystemComponent();
        auto *Spec = FindAbilityTestSpec(ASC, Skill);
        auto *Window = Spec ? Cast<UMythicGA_AbilityWindow>(Spec->GetPrimaryInstance()) : nullptr;
        return Test.TestNotNull(*Skill->GetName(), Window) && Reference(Test, *ASC, *Skills, *Skill, *Spec, *Window);
    }

    bool Advance(FAutomationTestBase &Test) {
        auto *Window = Running.Get();
        if (!Window || !Window->IsWindowAuthority() || !Lifecycle->Finished.IsEmpty()) return false;
        if (LastFrame == GFrameCounter) return true;
        LastFrame = GFrameCounter;
        if (!Avatar.IsValid() || !MythicAbilityTravel::Advance(*Avatar)) return false;
        const auto &Ref = References.Last();
        const double Elapsed = Live.World->GetTimeSeconds() - BeganAt;
        const double Expected = Ref.Windup.GetTotalSeconds() + Ref.Duration.GetTotalSeconds();
        // Windup, movement and recovery each resolve on the first frame after a deadline.
        constexpr double Frame = MythicAbilityTravel::Step;
        const double Slack = Frame * (1 + !Ref.Windup.IsZero() + !Ref.Movement.IsNone()) + KINDA_SMALL_NUMBER;
        if (Window->IsWindowAuthority()) return Elapsed <= Expected + Slack;
        Running.Reset();
        Test.AddInfo(FString::Printf(TEXT("WindowStudy lifecycle=%s begins=%d ends=%d windup=%.4f duration=%.4f elapsed=%.4f"),
            *Window->GetName(), Lifecycle->Began.Num(), Lifecycle->Finished.Num(), Ref.Windup.GetTotalSeconds(),
            Ref.Duration.GetTotalSeconds(), Elapsed));
        if (!Test.TestTrue(TEXT("Blueprint recovery ends exactly the original cast"),
            Lifecycle->Finished == Lifecycle->Began && Elapsed + KINDA_SMALL_NUMBER >= Expected && Elapsed <= Expected + Slack)) return false;
        if (Ref.Movement.IsNone()) return Lifecycle->Travel.IsEmpty();
        if (!Test.TestEqual(TEXT("One travel receipt for this cast"), Lifecycle->Travel.Num(), 1)) return false;
        const auto &Receipt = Lifecycle->Travel[0];
        const double TravelTime = Lifecycle->ArrivedAt - BeganAt - Ref.Windup.GetTotalSeconds();
        const double Distance = FVector::Dist2D(Receipt.Start, Receipt.ActualEnd);
        const double Recovery = Elapsed - TravelTime - Ref.Windup.GetTotalSeconds();
        Test.AddInfo(FString::Printf(TEXT("WindowStudy movement=%s outcome=%d distance=%.3f transit=%.4f recovery=%.4f"),
            *Receipt.ActionId.ToString(), int32(Receipt.Outcome), Distance, TravelTime, Recovery));
        return Test.TestTrue(TEXT("The equipped action moves the capsule and recovers on schedule"),
            Receipt.ActionId == Ref.Movement && Receipt.ActivationId == Lifecycle->Began[0]
            && Receipt.Outcome == EMythicAbilityMovementOutcome::Reached
            && FMath::Abs(Distance - Ref.Distance) <= 2 && Receipt.ActualEnd.Equals(Avatar->GetActorLocation(), 2)
            && FMath::Abs(TravelTime - Ref.Transit) <= Frame + KINDA_SMALL_NUMBER
            && FMath::Abs(Recovery - (Ref.Duration.GetTotalSeconds() - Ref.Transit)) <= Frame + KINDA_SMALL_NUMBER);
    }

    bool Reference(FAutomationTestBase &Test, UMythicAbilitySystemComponent &ASC, UMythicSkillComponent &Skills,
            UMythicSkillDefinition &Skill, const FGameplayAbilitySpec &Spec, UMythicGA_AbilityWindow &Window) {
        const auto Handle = Spec.Handle;
        const auto *Info = ASC.AbilityActorInfo.Get();
        const auto *Utility = ASC.GetSet<FUtility>();
        if (!Utility || !Skill.HasTimedCooldown() || Window.AdditionalCosts.Num() != 1) return false;
        const auto *Cost = Cast<UMythicAbilityCost_Stamina>(Window.AdditionalCosts[0]);
        if (!Cost || Cost->ShouldOnlyApplyCostOnHit()) return false;
        const float Raw = Cost->AtLevel(Spec.Level);
        ASC.SetNumericAttributeBase(FUtility::GetMaxStaminaAttribute(), Raw * 2);
        ASC.SetNumericAttributeBase(FUtility::GetCurrentStaminaAttribute(), 0);
        const float Payment = UMythicLifeComponent::EffectiveStaminaCost(Raw, Utility->GetStaminaCostReduction());
        if (!Test.TestEqual(TEXT("Empty balance gate"), Window.CheckCost(Handle, Info), Payment == 0.f)) return false;

        FGameplayTagContainer Required, Blocked;
        Window.ResolveActivationTags(ASC.AbilityTagRelationshipMapping, Required, Blocked);
        FReference &Ref = References.AddDefaulted_GetRef();
        ASC.GetOwnedGameplayTags(Ref.Context.Source);
        ASC.SetNumericAttributeBase(FUtility::GetCurrentStaminaAttribute(), Utility->GetMaxStamina());
        Ref.Before = Utility->GetCurrentStamina();
        FMassAbilityActionSpec Action;
        Action.Source = Requirements(Required, Blocked);
        Action.Tags = Window.GetAssetTags();
        Action.Costs.Add({Stamina, {{}, Payment}});
        Action.CooldownTag = Skill.CooldownTag;
        Action.Cooldown.Fixed = Window.ResolveCooldownSeconds(Skill.CooldownSeconds, &ASC);
        Action.Duration.Fixed = Window.Duration;
        Action.Windup.Fixed = Window.WindupSeconds;
        if (!Test.TestTrue(TEXT("Resolve authored task timing"), Ref.Schedule(Skill, Action))) return false;
        FText Error;
        Ref.Definition = Runtime.Define(Action, Error);
        if (Ref.Definition == INDEX_NONE) {
            Test.AddError(Error.ToString());
            return false;
        }

        const auto Grant = Runtime.Give(Caster, Ref.Definition);
        FModifierValue Balance{};
        FMassAbilityRows Rows{MakeArrayView(&Balance, 1), {}};
        FActionHandle Cast;
        FActionRequest Input{Caster, {}, Grant, 1};
        if (Payment > 0.f && !Test.TestTrue(TEXT("Reject the same empty balance"),
                Runtime.Request(Input, Rows, Ref.Context, Cast) == EActionResult::Cost)) return false;
        Balance = {Ref.Before, Ref.Before};
        for (const auto &Tag : Blocked) {
            ASC.AddLooseGameplayTag(Tag);
            FMassAbilityContext WithBlock = Ref.Context;
            WithBlock.Source.AddTag(Tag);
            ++Input.Input;
            const bool bDenied = !Window.DoesAbilitySatisfyTagRequirements(ASC)
                && Runtime.Request(Input, Rows, WithBlock, Cast) == EActionResult::Source;
            ASC.RemoveLooseGameplayTag(Tag);
            if (!Test.TestTrue(*Tag.ToString(), bDenied && Balance.Base == Ref.Before)) return false;
        }
        ++Input.Input;
        if (!Test.TestTrue(TEXT("GAS ready"), Window.DoesAbilitySatisfyTagRequirements(ASC)
                && Window.CheckCost(Handle, Info) && Window.CheckCooldown(Handle, Info, nullptr))) return false;

        const bool bHostile = Window.InitialIntent == EMythicAbilityIntent::Hostile;
        if (bHostile) {
            if (!MythicSessionFixture::SetRule(Live.World, SESSION_RULE_PVP, 1)) return false;
            Avatar->GetController()->SetControlRotation(FRotator::ZeroRotator);
            const auto Aim = Avatar->GetBaseAimRotation().Vector();
            Target->SetActorLocation(Avatar->GetActorLocation() + Aim.GetSafeNormal2D() * (Window.IntentRange / 4));
            auto *Shape = Target->GetCapsuleComponent();
            Shape->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
            Shape->SetCollisionObjectType(ECC_Pawn);
            Shape->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
        }
        Lifecycle->Began.Reset();
        Lifecycle->Finished.Reset();
        Lifecycle->Travel.Reset();
        Window.OnUtilityMovementResolved.AddSP(Lifecycle, &FLifecycle::Receive, Live.World);
        BeganAt = Live.World->GetTimeSeconds();
        LastFrame = GFrameCounter;
        if (!Test.TestTrue(TEXT("Activate equipped skill"), TryActivateTestWindow(ASC, Handle) && Window.IsWindowAuthority()
                && Lifecycle->Began.Num() == 1 && Lifecycle->Began[0].IsValid()
                && Lifecycle->Began[0] == Window.GetWindowActivationId())) return false;
        Running = &Window;
        if (bHostile && !Test.TestTrue(TEXT("Hostile admission resolves the intended player"),
            Window.GetWindowTarget() == Target.Get())) return false;
        Ref.Paid = Ref.Before - Utility->GetCurrentStamina();
        float Remaining, Duration;
        Skills.GetCooldownDisplay(&Skill, Remaining, Duration);
        Ref.CooldownTag = Skill.CooldownTag;
        Ref.CooldownTime = FTimespan::FromSeconds(Duration);
        Ref.Windup = FTimespan::FromSeconds(Window.WindupSeconds);
        Test.AddInfo(FString::Printf(TEXT("WindowStudy skill=%s blocked=%d cost=%.4f start=%.4f cooldown=%.4f"),
            *Skill.GetName(), Blocked.Num(), Ref.Paid, Ref.Before, Duration));
        if (!Test.TestTrue(TEXT("Projection pays the same cost"), Runtime.Request(Input, Rows, Ref.Context, Cast)
                == EActionResult::Accepted && Balance.Current == Utility->GetCurrentStamina())) return false;
        ++Input.Input;
        if (!Test.TestTrue(TEXT("Projection shares the GAS cooldown boundary"), Remaining > 0.f
                && Runtime.Remaining(Caster, Ref.CooldownTag) == Ref.CooldownTime && !Window.CheckCooldown(Handle, Info, nullptr)
                && Runtime.Request(Input, Rows, Ref.Context, Cast) == EActionResult::Cooldown)) return false;
        if (!Runtime.Revoke(Grant)) return false;
        FActionEvent Event;
        const auto End = Runtime.GetTime() + Ref.CooldownTime;
        while (Runtime.Poll(End, Event)) {}
        return Test.TestEqual(TEXT("Revocation leaves no queued tasks after cooldown"), Runtime.NumTimers(), 0);
    }

    bool CheckSavedCooldown(FAutomationTestBase &Test) const {
        auto *Skills = Player->GetSkillComponent();
        auto *Skill = Skills->GetCatalog()->GetDefinitions().Last().Get();
        const float Seconds = FTimespan::FromHours(2).GetTotalSeconds();
        if (!Test.TestTrue(TEXT("Long duration accepted"), Skills->StartCooldown(Skill, Seconds))) return false;
        const auto Saved = Skills->CaptureAbilityCooldowns();
        auto *Restored = Live.World->SpawnActor<AMythicPlayerState>();
        if (!Restored) return false;
        InitializeAbilityTestPlayer(Restored, false);
        auto *Loaded = Restored->GetSkillComponent();
        Loaded->RestoreAbilityCooldowns(Saved);
        float Remaining, Duration;
        Loaded->GetCooldownDisplay(Skill, Remaining, Duration);
        return Test.TestTrue(TEXT("Full duration restored onto a fresh ASC"),
            Remaining == Seconds && Duration == Seconds && Restored->GetMythicAbilitySystemComponent()->HasMatchingGameplayTag(Skill->CooldownTag));
    }

    bool Run(FAutomationTestBase &Test, int32 Repeats) {
        const int32 Count = Group.Subjects.Num();
        const int32 Held = Group.Living->NumActiveHusks();
        Runtime.Reserve(Count, Count, Count * 4);
        TArray<FParticipant> Participants;
        TArray<FModifierValue> Balances;
        TArray<FGrantHandle> Grants;
        TArray<FActionHandle> Casts;
        Balances.SetNum(Count);
        Casts.SetNum(Count);
        TArray<FActionEvent> Events;
        TArray<FProgress> Progress;
        Events.Reserve(Count * 5);
        Grants.Reserve(Count);
        Participants.Reserve(Count);
        FTimespan Through = FTimespan::Zero();
        for (int32 I = 0; I < Count; ++I) {
            const FReference &Ref = References[I % References.Num()];
            Through = FMath::Max(Through, FMath::Max(Ref.CooldownTime, Ref.Windup + Ref.Duration));
            const FParticipant Id{FirstResident + uint32(I), uint32(Group.Subjects[I].Entity.SerialNumber)};
            Participants.Add(Id);
            Grants.Add(Runtime.Give(Id, Ref.Definition));
        }
        SIZE_T Bytes = 0;
        int64 Total = 0;
        for (int32 Pass = 0; Pass < Repeats; ++Pass) {
            for (int32 I = 0; I < Count; ++I) {
                if (!Group.Matches(I)) return false;
                const float Initial = References[I % References.Num()].Before;
                Balances[I] = {Initial, Initial};
            }
            const auto Start = Runtime.GetTime();
            Events.Reset();
            const auto Drain = [&](FTimespan At) {
                FActionEvent Event;
                while (Runtime.Poll(At, Event)) Events.Add(Event);
            };
            const double Before = FPlatformTime::Seconds();
            for (int32 N = 0; N < Count; ++N) {
                const int32 I = Pass % 2 ? Count - 1 - N : N;
                const auto &Ref = References[I % References.Num()];
                const FActionRequest Input{Participants[I], {}, Grants[I], uint64(Pass) + 1};
                const FMassAbilityRows Rows{MakeArrayView(&Balances[I], 1), {}};
                if (Runtime.Request(Input, Rows, Ref.Context, Casts[I]) != EActionResult::Accepted) return false;
                Drain(Start);
            }
            const double Paid = FPlatformTime::Seconds();
            Drain(Start + Through);
            const double Finished = FPlatformTime::Seconds();

            Progress.SetNum(Count);
            for (const FActionEvent &Event : Events) {
                const int32 I = int32(Event.Source.Number - FirstResident);
                if (!Participants.IsValidIndex(I) || Event.Source != Participants[I]) return false;
                const auto &Ref = References[I % References.Num()];
                if (!Progress[I].Observe(Ref, Casts[I], Event, Event.Time - Start)) return false;
            }
            for (int32 I = 0; I < Count; ++I) {
                const auto &Ref = References[I % References.Num()];
                if (!Progress[I].bCooldownEnded || Progress[I].Stage != EActionStage::Completed
                        || Balances[I].Current != Ref.Before - Ref.Paid) return false;
            }
            Progress.Reset();
            if (Pass && Runtime.GetWorkingSize() != Bytes) return false;
            Bytes = Runtime.GetWorkingSize();
            if (Runtime.NumTimers() || Runtime.NumActive() || Group.Living->NumActiveHusks() != Held) return false;
            Total += Events.Num();
            Test.AddInfo(FString::Printf(TEXT("WindowStudy pass=%d casts=%d events=%d held=%d bytes=%llu commit_ms=%.5f drain_ms=%.5f total_ms=%.5f"),
                Pass, Count, Events.Num(), Held, uint64(Bytes), (Paid - Before) * 1000., (Finished - Paid) * 1000., (Finished - Before) * 1000.));
        }
        Test.AddInfo(FString::Printf(TEXT("WindowStudy definitions=%d casts=%lld events=%lld"),
            References.Num(), int64(Count) * Repeats, Total));
        return true;
    }
};

class FRun final : public IAutomationLatentCommand {
    FAutomationTestBase &Test;
    FTrial Trial;
    int32 Repeats = 2;
    TStrongObjectPtr<UGameInstance> Game{Trial.Live.Game};
    TStrongObjectPtr<UGameInstance> Population{Trial.Group.Fixture.Game};
    const double Deadline = FPlatformTime::Seconds() + 20.;

public:
    explicit FRun(FAutomationTestBase &InTest) : Test(InTest) {
        Trial.Live.World->SetShouldTick(false);
        Trial.Group.Fixture.World->SetShouldTick(false);
    }

    virtual bool Update() override {
        const auto *Registry = Game->GetSubsystem<UMythicItemizationDataRegistrySubsystem>();
        const auto *Catalog = Game->GetSubsystem<UMythicAbilityCatalog>();
        if (!Registry->IsCoreSemanticReady() || !Catalog->IsReady()) {
            if (FPlatformTime::Seconds() < Deadline) return false;
            Test.AddError(TEXT("The stat registry and ability catalogue must finish loading before the trial."));
            return true;
        }
        if (Trial.Player.IsValid()) {
            if (!Trial.Running.IsExplicitlyNull()) return !Test.TestTrue(TEXT("Advance the live GAS sequence"), Trial.Advance(Test));
            if (Trial.References.Num() < Catalog->GetDefinitions().Num())
                return !Test.TestTrue(TEXT("Compare equipped GAS skill"), Trial.Next(Test));
            Test.TestTrue(TEXT("Capture and restore equipped cooldown"), Trial.CheckSavedCooldown(Test));
            Test.TestTrue(TEXT("Resolve every activation and deadline"), Trial.Run(Test, Repeats));
            return true;
        }
        const int32 Slots = UMythicPopulationSettings::Get().HuskPool.HuskLimit(Trial.Group.Fixture.World->GetNetMode());
        int32 Count = Slots + 1, Available = 0;
        FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRecipients="), Count);
        FParse::Value(FCommandLine::Get(), TEXT("MythicStudyAvailable="), Available);
        FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRepeats="), Repeats);
        if (Count < 1 || Count > MAX_int32 / 5 || Available < 0 || Available > Slots || Repeats < 1) {
            Test.AddError(TEXT("Invalid activation study size, availability or repeat count."));
            return true;
        }
        return !Test.TestTrue(TEXT("Load the equipped GAS catalogue"), Trial.Load(Test, Count, Slots - Available));
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWindowStudy, "Mythic.GAS.MassExperiment.AbilityWindows",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicWindowStudy::RunTest(const FString &) {
    ADD_LATENT_AUTOMATION_COMMAND(MythicWindowStudy::FRun(*this));
    return true;
}

#endif
