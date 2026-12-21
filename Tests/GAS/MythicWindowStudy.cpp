#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "Abilities/Tasks/AbilityTask_WaitGameplayEvent.h"
#include "Abilities/Tasks/AbilityTask_WaitGameplayTag.h"
#include "GAS/Abilities/MythicAbilityCost_Stamina.h"
#include "GAS/Abilities/MythicGA_AbilityWindow.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "GameModes/MythicTags_Session.h"
#include "GameFramework/GameModeBase.h"
#include "GameplayEffectComponents/AbilitiesGameplayEffectComponent.h"
#include "Itemization/Affixes/MythicItemizationDataRegistrySubsystem.h"
#include "MassAbilityActionCheckpoint.h"
#include "MassAbilityCheckpoint.h"
#include "MassAbilityLoadout.h"
#include "MassAbilitySet.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Settings/MythicCombatSettings.h"
#include "Stats/MythicStatDefinition.h"
#include "Tests/Combat/MythicAbilityTravelFixture.h"
#include "Tests/Combat/MythicAbilityWindowTestFixture.h"
#include "Tests/Combat/MythicSessionRulesTestGameState.h"
#include "Tests/GAS/MythicCastTimingProbe.h"
#include "Tests/GAS/MythicEffectStudy.h"
#include "Tests/GAS/MythicGA_RuneTestTypes.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "TimerManager.h"
#include "UObject/StrongObjectPtr.h"

namespace MythicWindowStudy {
using namespace UE::MassAbilities;
using FUtility = UMythicAttributeSet_Utility;

constexpr FParticipant Caster{1, 1};
constexpr uint32 FirstResident = Caster.Number + 1;

struct FReference {
    TWeakObjectPtr<UMythicSkillDefinition> Skill;
    TStrongObjectPtr<UMythicGA_AbilityWindow> Template;
    TStrongObjectPtr<UMassAbilityAction> Offered;
    FGameplayTagContainer RequiredTags;
    FGameplayTagContainer BlockedTags;
    FGameplayTagContainer CooldownTags;
    float CostReduction = 0.f;
    int32 Level = 0;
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

    bool Schedule(const UMythicSkillDefinition &DefinitionAsset, FMassAbilityActionSpec &Action) {
        const auto Param = [](const TArray<FMythicAbilityParameter> &Params, FName Name) {
            return Params.FindByPredicate([Name](const auto &Entry) { return Entry.Name == Name; });
        };
        const auto *Recovery = Param(DefinitionAsset.Parameters, TEXT("Recovery"));
        for (const auto &Profile : DefinitionAsset.Actions) {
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
        if (!FMassAbilityAmount::ReadTime(Seconds, Duration)) return false;
        if (Recovery) Action.Tasks.Add({{}, {{}, Seconds}, GAS_EVENT_SKILL_END, EMassAbilityResponse::Complete});
        return true;
    }
};

struct FNativeCast {
    UMythicAbilitySystemComponent *ASC = nullptr;
    UMythicLifeComponent *Vitals = nullptr;
    FGameplayAbilitySpecHandle Spec;
    FActiveGameplayEffectHandle Debt;
    const FReference *Rule = nullptr;
    TArray<FActionEvent> *Events = nullptr;
    FActionHandle Activation;
    FParticipant Source;
    double Started = 0.;

    void Cooled(const FGameplayEffectRemovalInfo &Removal) const {
        if (!Removal.bPrematureRemoval) Report(EActionStage::CooldownEnded, Rule->CooldownTag);
    }

    void Report(EActionStage Stage, FGameplayTag Tag = {}) const {
        const auto Elapsed = FTimespan::FromSeconds(ASC->GetWorld()->GetTimeSeconds() - Started);
        Events->Add({Activation, Source, {}, Elapsed, Stage, Tag});
    }
};

}

void UMythicCastTimingProbe::Configure(MythicWindowStudy::FNativeCast &Record) {
    CastRecord = &Record;
    const auto &Rule = *Record.Rule;
    ActivationRequiredTags = Rule.RequiredTags;
    ActivationBlockedTags = Rule.BlockedTags;
    AdditionalCosts = Rule.Template->AdditionalCosts;
}

const FGameplayTagContainer *UMythicCastTimingProbe::GetCooldownTags() const {
    return CastRecord ? &CastRecord->Rule->CooldownTags : nullptr;
}

void UMythicCastTimingProbe::ApplyCooldown(FGameplayAbilitySpecHandle, const FGameplayAbilityActorInfo *,
        FGameplayAbilityActivationInfo) const {
    auto &Row = *CastRecord;
    auto *ASC = Row.ASC;
    const auto &Rule = *Row.Rule;
    auto Effect = ASC->MakeOutgoingSpec(UMythicAbilityTestCooldown::StaticClass(), 1, ASC->MakeEffectContext());
    if (!Effect.IsValid()) return;
    Effect.Data->SetDuration(float(Rule.CooldownTime.GetTotalSeconds()), true);
    Effect.Data->DynamicGrantedTags.AddTag(Rule.CooldownTag);
    Row.Debt = ASC->ApplyGameplayEffectSpecToSelf(*Effect.Data.Get());
    if (auto *Removed = ASC->OnGameplayEffectRemoved_InfoDelegate(Row.Debt))
        Removed->AddRaw(&Row, &MythicWindowStudy::FNativeCast::Cooled);
}

void UMythicCastTimingProbe::ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo *Info,
        FGameplayAbilityActivationInfo Activation, const FGameplayEventData *) {
    if (!CastRecord || !CommitAbility(Handle, Info, Activation) || !CastRecord->Debt.IsValid()) {
        EndAbility(Handle, Info, Activation, false, true);
        return;
    }
    CastRecord->Report(UE::MassAbilities::EActionStage::Committed);
    const auto &Rule = *CastRecord->Rule;
    auto &Timers = GetWorld()->GetTimerManager();
    if (Rule.Windup.IsZero()) Ready();
    else {
        FTimerHandle Windup;
        Timers.SetTimer(Windup, this, &ThisClass::Ready, float(Rule.Windup.GetTotalSeconds()), false);
    }
    FTimerHandle End;
    Timers.SetTimer(End, this, &ThisClass::Complete, float((Rule.Windup + Rule.Duration).GetTotalSeconds()), false);
}

void UMythicCastTimingProbe::Ready() {
    CastRecord->Report(UE::MassAbilities::EActionStage::Ready);
}

void UMythicCastTimingProbe::Complete() {
    using UE::MassAbilities::EActionStage;
    if (CastRecord->Rule->bRecovery) CastRecord->Report(EActionStage::Signal, GAS_EVENT_SKILL_END);
    auto *Record = CastRecord;
    EndAbility(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo, false, false);
    Record->Report(EActionStage::Completed);
}

namespace MythicWindowStudy {

struct FProgress {
    EActionStage Stage = EActionStage::Pending;
    bool bCooldownEnded = false;
    FTimespan Drift = FTimespan::Zero();

    bool Observe(const FReference &Ref, const FActionHandle &Cast, const FActionEvent &Event, FTimespan Elapsed,
            FTimespan Tolerance = FTimespan::Zero()) {
        const auto OnTime = [&](FTimespan Expected) {
            const FTimespan Distance = (Elapsed - Expected).GetDuration();
            Drift = FMath::Max(Drift, Distance);
            return Distance <= Tolerance;
        };
        if (Event.Stage == EActionStage::CooldownEnded) {
            if (bCooldownEnded || Event.Tag != Ref.CooldownTag || !OnTime(Ref.CooldownTime)) return false;
            bCooldownEnded = true;
            return true;
        }
        if (Event.Handle != Cast || Event.Result != EActionResult::Accepted) return false;
        switch (Event.Stage) {
        case EActionStage::Committed:
            if (Stage != EActionStage::Pending || !Elapsed.IsZero()) return false;
            break;
        case EActionStage::Ready:
            if (Stage != EActionStage::Committed || !OnTime(Ref.Windup)) return false;
            break;
        case EActionStage::Signal:
            if (!Ref.bRecovery || Stage != EActionStage::Ready || Event.Tag != GAS_EVENT_SKILL_END
                    || !OnTime(Ref.Windup + Ref.Duration)) return false;
            break;
        case EActionStage::Completed:
            if (Stage != (Ref.bRecovery ? EActionStage::Signal : EActionStage::Ready)
                    || !OnTime(Ref.Windup + Ref.Duration)) return false;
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
        const auto *Stat = Registry->GetStatRegistry().FindBalance(FUtility::GetMaxStaminaAttribute());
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
        if (!Utility || !Skill.HasTimedCooldown() || Window.GetCostGameplayEffect() || Window.AdditionalCosts.Num() != 1) return false;
        const auto *Cost = Cast<UMythicAbilityCost_Stamina>(Window.AdditionalCosts[0]);
        if (!Cost || Cost->ShouldOnlyApplyCostOnHit()) return false;
        const float Raw = Cost->AtLevel(Spec.Level);
        ASC.SetNumericAttributeBase(FUtility::GetMaxStaminaAttribute(), Raw * 2);
        auto *Vitals = UMythicLifeComponent::FindHealthComponent(ASC.GetAvatarActor());
        if (!Vitals || !Vitals->AdjustStamina(-Vitals->GetCurrentStamina())) return false;
        const float Payment = FMythicLifeRules::EffectiveStaminaCost(Raw, Utility->GetStaminaCostReduction());
        if (!Test.TestEqual(TEXT("Empty balance gate"), Window.CheckCost(Handle, Info), Payment == 0.f)) return false;

        FGameplayTagContainer Required, Blocked;
        Window.ResolveActivationTags(ASC.AbilityTagRelationshipMapping, Required, Blocked);
        FReference &Ref = References.AddDefaulted_GetRef();
        Ref.Skill = &Skill;
        Ref.Template.Reset(CastChecked<UMythicGA_AbilityWindow>(Spec.Ability));
        Ref.Level = Spec.Level;
        Ref.CostReduction = Utility->GetStaminaCostReduction();
        Ref.RequiredTags = Required;
        Ref.BlockedTags = Blocked;
        Ref.CooldownTags.AddTag(Skill.CooldownTag);
        if (!Vitals->AdjustStamina(Utility->GetMaxStamina())) return false;
        ASC.GetOwnedGameplayTags(Ref.Context.Source);
        Ref.Before = Vitals->GetCurrentStamina();
        Ref.Offered.Reset(NewObject<UMassAbilityAction>());
        auto &Action = Ref.Offered->Action;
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
        if (!TryActivateTestWindow(ASC, Handle)) return false;
        if (Window.WindupSeconds > 0.f) {
            if (!Test.TestTrue(TEXT("The real skill waits for windup before payment"),
                Window.IsAwaitingCommit() && Lifecycle->Began.IsEmpty() && Ref.Before == Vitals->GetCurrentStamina()
                && Window.CheckCooldown(Handle, Info, nullptr))) return false;
            // Unreal can shorten a long world tick. Wait for the play clock to reach the release time.
            const double Release = BeganAt + Window.WindupSeconds;
            while (Window.IsAwaitingCommit() && Live.World->GetTimeSeconds() < Release) {
                const double Previous = Live.World->GetTimeSeconds();
                Live.World->Tick(LEVELTICK_All, float(Release - Previous) + KINDA_SMALL_NUMBER);
                if (Live.World->GetTimeSeconds() <= Previous) return false;
            }
        }
        if (!Test.TestTrue(TEXT("The equipped skill commits once"), Window.IsWindowAuthority()
                && Lifecycle->Began.Num() == 1 && Lifecycle->Began[0].IsValid()
                && Lifecycle->Began[0] == Window.GetWindowActivationId())) return false;
        Running = &Window;
        if (bHostile && !Test.TestTrue(TEXT("Hostile admission resolves the intended player"),
            Window.GetWindowTarget() == Target.Get())) return false;
        Ref.Paid = Ref.Before - Vitals->GetCurrentStamina();
        Ref.CooldownTime = Skills.GetCooldown(&Skill).GetDuration();
        Ref.CooldownTag = Skill.CooldownTag;
        if (!FMassAbilityAmount::ReadTime(Window.WindupSeconds, Ref.Windup)) return false;
        Test.AddInfo(FString::Printf(TEXT("WindowStudy skill=%s blocked=%d cost=%.4f start=%.4f cooldown=%.4f"),
            *Skill.GetName(), Blocked.Num(), Ref.Paid, Ref.Before, Ref.CooldownTime.GetTotalSeconds()));
        if (!Test.TestTrue(TEXT("Projection pays the same cost"), Runtime.Request(Input, Rows, Ref.Context, Cast)
                == EActionResult::Accepted && Balance.Current == Vitals->GetCurrentStamina())) return false;
        ++Input.Input;
        if (!Test.TestTrue(TEXT("Both activations respect the paid cooldown"), Skills.GetCooldownRemaining(&Skill) > 0.f
                && Runtime.Remaining(Caster, Ref.CooldownTag) == Ref.CooldownTime && !Window.CheckCooldown(Handle, Info, nullptr)
                && Runtime.Request(Input, Rows, Ref.Context, Cast) == EActionResult::Cooldown)) return false;
        if (!Runtime.Revoke(Grant)) return false;
        FActionEvent Event;
        const auto Now = Runtime.GetTime();
        while (Runtime.Poll(Now, Event)) {}
        const auto Owner = Player->GetPersistentEntityId().GetAuthorityGuid();
        FActionReferences From, To;
        FMassActionCheckpoint Saved;
        FActionRuntime Reloaded{Program};
        const FParticipant NewLife{Caster.Number, Caster.Generation + 1};
        TArray<FActionHandle> Handles;
        if (!From.Subject(Caster, Owner) || !To.Subject(NewLife, Owner)
            || !Runtime.WriteCheckpoint(From, Saved, Error) || !Reloaded.ReadCheckpoint(To, Saved, Handles, Error)) {
            Test.AddError(Error.ToString());
            return false;
        }
        if (!Test.TestTrue(TEXT("Removing the skill preserves its cooldown under the character identity"),
            Handles.IsEmpty() && Reloaded.Remaining(NewLife, Ref.CooldownTag) == Ref.CooldownTime
            && Reloaded.Remaining(Caster, Ref.CooldownTag).IsZero())) return false;
        FMassAbilityActionSpec Conditional;
        Conditional.Target = FGameplayTagQuery::MakeQuery_MatchTag(Ref.CooldownTag);
        const auto Probe = Reloaded.Give(Caster, Reloaded.Define(Conditional, Error));
        const FActionRequest Against{Caster, NewLife, Probe, 1};
        if (!Test.TestTrue(TEXT("Only the restored target carries the cooldown"),
            Reloaded.Forecast(Against, Rows, {}) == EActionResult::Accepted
            && Reloaded.Forecast({Caster, Caster, Probe, 1}, Rows, {}) == EActionResult::Target)) return false;
        const auto End = Now + Ref.CooldownTime;
        if (!Runtime.Poll(End, Event) || Event.Stage != EActionStage::CooldownEnded || Event.Time != End) return false;
        return Test.TestTrue(TEXT("Both clocks end the cooldown together"),
            Reloaded.Poll(Ref.CooldownTime, Event) && Event.Stage == EActionStage::CooldownEnded
            && Event.Source == NewLife && Event.Tag == Ref.CooldownTag && Event.Time == Ref.CooldownTime
            && !Runtime.NumTimers() && !Reloaded.NumTimers()
            && Reloaded.Forecast(Against, Rows, {}) == EActionResult::Target);
    }

    bool CheckTriggered(FAutomationTestBase &Test, FAbilityLoadout &Kit, TConstArrayView<FAbilitySetSource> Sources,
            FParticipant Resident, FGuid Catalyst) const {
        FReactionBatch Batch;
        FMassAbilityWorkspace Work;
        TArray<FReactionResult> Results;
        int32 Completed = 0;
        for (const auto Owner : {Caster, Resident}) {
            const auto Other = Owner == Caster ? Resident : Caster;
            FModifierValue Balance;
            FMassAbilityRows Rows{MakeArrayView(&Balance, 1), {}};
            if (!Kit.Initialize(Rows, {}, Work)) return false;
            const auto Rule = Kit.Give(Owner, Catalyst, Rows, Work);
            if (!Rule.IsValid()) return false;
            uint64 Input = 0, Sequence = 0;
            for (int32 I = 0; I < References.Num(); ++I) {
                const auto &Ref = References[I];
                const auto Set = Kit.Give(Owner, Sources[I].Id, Rows, Work);
                const auto Skill = Kit.Action(Set, Ref.Skill->GetFName());
                if (!Skill.IsValid() || !Kit.Program.SetBase(Rows, Stamina, Ref.Before, Work)) return false;
                const auto Admit = [&](const FReactionResponse &Reply, FMassAbilityContext &Current) {
                    Current.CopyFrom(Ref.Context);
                    return Reply.Grant.Owner == Owner && Reply.Target == Other ? ++Input : uint64(0);
                };
                const FReactionCommands Commands{Kit.Actions, Rows, Admit};
                const auto Start = Kit.Actions.GetTime();
                const auto Send = [&](bool bCritical) {
                    auto Tags = Ref.Context;
                    if (bCritical) Tags.Action.AddTag(GAS_HIT_CRITICAL);
                    return Kit.Reactions.Dispatch(Batch, {Owner, Other, GAS_EVENT_DMG_DELIVERED, ++Sequence, Start},
                        Tags, Rows.Values, {}, [](auto, auto) { return 0.f; }, [](const auto &) { return false; }, &Results, &Commands);
                };
                if (!Test.TestTrue(*Ref.Skill->GetName(),
                    Send(false) == EDelivery::Ineligible && Balance.Current == Ref.Before
                    && Send(true) == EDelivery::Applied && !Batch.Reset()
                    && Kit.Actions.Remaining(Owner, Ref.CooldownTag) == Ref.CooldownTime
                    && Send(true) == EDelivery::Ineligible && Results.Num() == 1 && Results[0].Request.IsSet()
                    && Results[0].Request.GetValue() == EActionResult::Cooldown && Balance.Current == Ref.Before - Ref.Paid
                    && Kit.Revoke(Set, Owner, Rows, Work) && !Kit.Command(Owner, GAS_EVENT_SKILL_BEGIN).IsValid()
                    && Send(true) == EDelivery::Ineligible && Results.Num() == 1
                    && Results[0].Reason == EReactionReason::Command)) return false;
                const auto Last = Start + FMath::Max(Ref.CooldownTime, Ref.Windup + Ref.Duration);
                FActionEvent Event;
                int32 Finished = 0;
                while (Kit.Actions.Poll(Last, Event)) {
                    Batch.Follow(Event);
                    if (Event.Stage == EActionStage::CooldownEnded) continue;
                    if (Event.Handle.Grant != Skill || Event.Target != Other || Event.Source != Owner) return false;
                    if (Event.Stage == EActionStage::Completed) {
                        if (Event.Time != Start + Ref.Windup + Ref.Duration) return false;
                        ++Finished;
                    }
                }
                if (Finished != 1 || !Batch.Reset()) return false;
                ++Completed;
            }
            if (!Kit.Revoke(Rule, Owner, Rows, Work)) return false;
        }
        Test.AddInfo(FString::Printf(TEXT("WindowStudy automatic=%d skills=%d"), Completed, References.Num()));
        return Completed == References.Num() * 2;
    }

    bool CheckSets(FAutomationTestBase &Test, FParticipant Resident) const {
        auto *Profile = NewObject<UMassAbilityProfile>();
        Profile->Parameters.Add({Stamina});
        TArray<FAbilitySetSource> Sources;
        Sources.Reserve(References.Num() + 1);
        for (const auto &Ref : References) {
            auto *Set = NewObject<UMassAbilitySet>();
            auto *Offered = NewObject<UMassAbilityAction>();
            Offered->Action = Ref.Offered->Action;
            Offered->Action.Command = GAS_EVENT_SKILL_BEGIN;
            Offered->Action.OnGrantRemoved = EMassGrantRemoval::FinishPaid;
            Set->Actions.Add(Ref.Skill->GetFName(), Offered);
#if WITH_EDITOR
            Profile->PreviewSets.Add({Set});
#endif
            Sources.Add({FGuid::NewDeterministicGuid(Ref.Skill->GetPathName()), Set});
        }
        auto *Item = NewObject<UMassAbilitySet>();
        auto *Relay = NewObject<UMassAbilityReaction>();
        Relay->Reaction.Listen = GAS_EVENT_DMG_DELIVERED;
        Relay->Reaction.Action = FGameplayTagQuery::MakeQuery_MatchTag(GAS_HIT_CRITICAL);
        Relay->Reaction.Target = EMassReactionSubject::Other;
        Relay->Reaction.Response = GAS_EVENT_SKILL_BEGIN;
        Relay->Reaction.bStartAction = true;
        const auto Catalyst = FGuid::NewDeterministicGuid(Relay->Reaction.Listen.ToString());
        Item->Reactions.Add(Relay->Reaction.Listen.GetTagName(), Relay);
        Sources.Add({Catalyst, Item});
        FText Error;
        auto Loadout = FAbilityLoadout::Compile(*Profile, Sources, Error);
        if (!Loadout) {
            Test.AddError(Error.ToString());
            return false;
        }
#if WITH_EDITOR
        const auto Options = Profile->GetPreviewCommands();
        if (Options.Num() != References.Num() + 1) return false;
        for (int32 I = 0; I < References.Num(); ++I) {
            const auto &Ref = References[I];
            Profile->Parameters[0].Base = Ref.Before;
            Profile->PreviewContext = Ref.Context;
            Profile->PreviewCommand = FName(*Options[I + 1]);
            Profile->PreviewCombination();
            const auto &Sample = Profile->PreviewResult;
            const float *Remaining = Sample.Results.Find(Stamina);
            if (!Sample.bValid || !Remaining || *Remaining != Ref.Before - Ref.Paid) {
                Test.AddError(FString::Printf(TEXT("Command %s expected stamina %g. %s"), *Options[I + 1],
                    Ref.Before - Ref.Paid, *Sample.Error.ToString()));
                return false;
            }
        }
#endif
        FMassAbilityWorkspace Work;
        auto Resumed = FAbilityLoadout::Compile(*Profile, Sources, Error);
        if (!Resumed) return false;
        FActionReferences From, To;
        FTimespan Last = FTimespan::Zero();
        for (int32 I = 0; I < References.Num(); ++I) {
            const auto &Ref = References[I];
            const FGuid Slot = Sources[I].Id;
            const FName Name = Ref.Skill->GetFName();
            if (!From.Define(Loadout->ActionDefinition(Slot, Name), Slot, Ref.Level)
                || !To.Define(Resumed->ActionDefinition(Slot, Name), Slot, Ref.Level)) return false;
            Last = FMath::Max(Last, FMath::Max(Ref.CooldownTime, Ref.Windup + Ref.Duration));
        }
        const auto NextLife = [](FParticipant Owner) { return FParticipant{Owner.Number, Owner.Generation + 1}; };
        for (FParticipant Owner : {Caster, Resident}) {
            const auto Id = Owner == Caster ? Player->GetPersistentEntityId().GetAuthorityGuid()
                : Group.Subjects[0].Id.GetAuthorityGuid();
            if (!From.Subject(Owner, Id) || !To.Subject(NextLife(Owner), Id)) return false;
            FModifierValue Balance;
            FMassAbilityRows Rows{MakeArrayView(&Balance, 1), {}};
            if (!Loadout->Initialize(Rows, {}, Work)) return false;
            for (int32 I = 0; I < References.Num(); ++I) {
                const int32 Index = Owner == Caster ? I : References.Num() - I - 1;
                const auto &Ref = References[Index];
                const auto Key = Ref.Skill->GetFName();
                const auto Grant = Loadout->Give(Owner, Sources[Index].Id, Rows, Work);
                const auto Action = Loadout->Action(Grant, Key);
                FActionHandle Cast;
                if (!Action.IsValid() || !Loadout->Program.SetBase(Rows, Stamina, Ref.Before, Work)
                    || Loadout->Actions.Request({Owner, {}, Action, 1}, Rows, Ref.Context, Cast) != EActionResult::Accepted
                    || Balance.Current != Ref.Before - Ref.Paid || !Loadout->Revoke(Grant, Owner, Rows, Work)
                    || Loadout->Action(Grant, Key).IsValid()
                    || Loadout->Actions.Remaining(Owner, Ref.CooldownTag) != Ref.CooldownTime) return false;
                if (Loadout->Actions.IsBound(Action) && !From.Grant(Action, FGuid::Combine(Id, Sources[Index].Id))) return false;
                FActionEvent Event;
                while (Loadout->Actions.Poll(FTimespan::Zero(), Event)) {
                    if (Event.Source != Owner || Event.Handle != Cast) return false;
                }
            }
        }
        FMassActionCheckpoint Saved;
        TArray<FActionHandle> Handles;
        if (!Loadout->Actions.WriteCheckpoint(From, Saved, Error) || Saved.Casts.IsEmpty()
            || !Resumed->Actions.ReadCheckpoint(To, Saved, Handles, Error) || Saved.Casts.Num() != Handles.Num()) {
            Test.AddError(Error.IsEmpty() ? TEXT("No paid set actions survived withdrawal") : Error.ToString());
            return false;
        }
        FActionEvent Expected, Actual;
        while (Loadout->Actions.Poll(Last, Expected)) {
            if (!Resumed->Actions.Poll(Last, Actual) || Actual.Source != NextLife(Expected.Source)
                || Actual.Stage != Expected.Stage || Actual.Time != Expected.Time || Actual.Tag != Expected.Tag
                || Actual.Result != Expected.Result || Actual.Magnitude != Expected.Magnitude) return false;
        }
        Test.AddInfo(FString::Printf(TEXT("WindowStudy restored_paid=%d"), Handles.Num()));
        return !Resumed->Actions.Poll(Last, Actual) && !Resumed->Actions.NumTimers() && !Resumed->Actions.NumActive()
            && CheckTriggered(Test, *Loadout, Sources, Resident, Catalyst);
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
        const float Remaining = Loaded->GetCooldownRemaining(Skill);
        const double Duration = Loaded->GetCooldown(Skill).GetDuration().GetTotalSeconds();
        return Test.TestTrue(TEXT("The same deadline survives on a fresh character without applying a GAS effect"),
            Remaining > 0.f && Remaining <= Seconds && Duration == Seconds
            && !Restored->GetMythicAbilitySystemComponent()->HasMatchingGameplayTag(Skill->CooldownTag));
    }

};

bool CheckEventTasks(const FTrial &Trial, const FNativeCast &Row) {
    auto *Spec = Row.ASC->FindAbilitySpecFromHandle(Row.Spec);
    if (!Spec || !Spec->IsActive()) return false;
    const FGameplayTag Hit = GAS_EVENT_HITBOX;
    const auto Family = Hit.RequestDirectParent();
    const auto &Rule = *Row.Rule;
    const auto Check = [&](FGameplayTag Listen, bool bIncludeChildren, bool bOnlyOnce) {
        FActionRuntime Actions{Trial.Program};
        FMassAbilityActionSpec Action;
        Action.Duration.Fixed = float(Rule.CooldownTime.GetTotalSeconds());
        auto &Task = Action.Tasks.AddDefaulted_GetRef();
        Task.Listen = Listen;
        Task.Event = GAS_EVENT_SKILL_END;
        Task.bIncludeChildren = bIncludeChildren;
        Task.bOnlyOnce = bOnlyOnce;
        FText Error;
        const auto Grant = Actions.Give(Row.Source, Actions.Define(Action, Error));
        FModifierValue Balance{Rule.Before, Rule.Before};
        FMassAbilityRows Rows{MakeArrayView(&Balance, 1), {}};
        FActionHandle Cast;
        if (Actions.Request({Row.Source, {}, Grant, 1}, Rows, Rule.Context, Cast) != EActionResult::Accepted) return false;
        const auto Now = FTimespan::Zero();
        FActionEvent Event;
        while (Actions.Poll(Now, Event)) {}

        auto *Receiver = NewObject<UMythicRuneTestDeferredTarget>();
        auto *Wait = UAbilityTask_WaitGameplayEvent::WaitGameplayEvent(Spec->GetPrimaryInstance(),
            Listen, nullptr, bOnlyOnce, !bIncludeChildren);
        Wait->EventReceived.AddDynamic(Receiver, &UMythicRuneTestDeferredTarget::Receive);
        Wait->ReadyForActivation();
        uint64 Sequence = 0;
        const auto Send = [&](FGameplayTag Input, float Amount) {
            const int32 Before = Receiver->Fires;
            FGameplayEventData Payload;
            Payload.EventMagnitude = Amount;
            Row.ASC->HandleGameplayEvent(Input, &Payload);
            const bool bMatched = Actions.Signal(Row.Source, Cast, ++Sequence, Input, Amount);
            if (Receiver->Fires != Before + int32(bMatched)) return false;
            if (bMatched && (!Actions.Poll(Now, Event) || Event.Stage != EActionStage::Signal
                || Event.Handle != Cast || Event.Source != Row.Source || Event.Tag != Task.Event
                || Event.InputTag != Receiver->Tag || Event.InputTag != Input
                || Event.Magnitude != Receiver->Amount || Event.Magnitude != Amount)) return false;
            return !Actions.Poll(Now, Event);
        };
        if (!Send(Rule.CooldownTag, Rule.Before) || !Send(Hit, -Rule.Before)
            || !Send(GAS_EVENT_SKILL_BEGIN, 0.f) || !Send(Family, Rule.Before)
            || !Send(Hit, 0.f) || !Send(Family, -Rule.Before) || !Receiver->Fires) return false;
        if (!bOnlyOnce) Wait->EndTask();
        if (!Actions.Finish(Row.Source, Cast, true) || !Actions.Poll(Now, Event)
            || Event.Stage != EActionStage::Cancelled) return false;
        const int32 Total = Receiver->Fires;
        return Send(Listen, Rule.Before) && Receiver->Fires == Total && !Actions.NumTimers();
    };
    for (const bool bOnce : {false, true}) {
        if (!Check(Family, false, bOnce) || !Check(Family, true, bOnce) || !Check(Hit, false, bOnce)) return false;
    }
    return true;
}

bool CheckTagTasks(const FTrial &Trial, const FNativeCast &Row) {
    const auto *Other = Trial.References.FindByPredicate([&](const FReference &Ref) {
        return !Row.ASC->HasMatchingGameplayTag(Ref.CooldownTag);
    });
    auto *Spec = Row.ASC->FindAbilitySpecFromHandle(Row.Spec);
    if (!Other || !Spec || !Spec->IsActive()) return false;
    const auto Tag = Other->CooldownTag;
    const auto Parent = Tag.RequestDirectParent();
    if (!Parent.IsValid()) return false;
    const int32 Existing = Row.ASC->GetGameplayTagCount(Parent);
    FGameplayTagContainer Granted(Tag);
    Granted.AddTag(Parent);
    auto *Ability = Spec->GetPrimaryInstance();
    auto *Gained = NewObject<UMythicRuneTestDeferredTarget>();
    auto *Lost = NewObject<UMythicRuneTestDeferredTarget>();
    auto *Once = NewObject<UMythicRuneTestDeferredTarget>();
    auto *Add = UAbilityTask_WaitGameplayTagAdded::WaitGameplayTagAdd(Ability, Tag);
    auto *Remove = UAbilityTask_WaitGameplayTagRemoved::WaitGameplayTagRemove(Ability, Tag);
    Add->Added.AddDynamic(Gained, &UMythicRuneTestDeferredTarget::Fire);
    Remove->Removed.AddDynamic(Lost, &UMythicRuneTestDeferredTarget::Fire);
    Add->ReadyForActivation();
    Remove->ReadyForActivation();

    const auto Owner = Row.Source;
    auto *Profile = NewObject<UMassAbilityProfile>();
    Profile->Parameters.Add({Trial.Stamina, Row.Rule->Before});
    auto *Set = NewObject<UMassAbilitySet>();
    Set->GrantedTags = Granted;
    auto *Buff = NewObject<UMassAbilityEffect>();
    Buff->Effect.Lifetime = EMassEffectLifetime::Infinite;
    Buff->Effect.GrantedTags = Granted;
    Buff->Effect.ApplicationTag = Tag;
    Set->Applications.Add(Buff);
    auto *Loan = NewObject<UMassAbilityEffect>();
    Loan->Effect.Lifetime = EMassEffectLifetime::Infinite;
    Loan->Effect.ApplicationTag = GAS_EVENT_SKILL_END;
    Loan->Effect.GrantedApplications.Add(Buff);
    Set->Applications.Add(Loan);
    const FAbilitySetSource Slot{FGuid::NewDeterministicGuid(Tag.ToString()), Set};
    FText Error;
    auto Kit = FAbilityLoadout::Compile(*Profile, MakeArrayView(&Slot, 1), Error);
    FMassAbilityWorkspace Work;
    FModifierValue Values[1];
    const FMassAbilityRows Rows{Values, {}};
    if (!Kit || !Kit->Initialize(Rows, Row.Rule->Context, Work)) return false;
    auto &Effects = Kit->Effects;
    auto &Runtime = Kit->Reactions;
    FMassAbilityActionSpec Check;
    Check.CooldownTag = Tag;
    const auto Command = Kit->Actions.Give(Owner, Kit->Actions.Define(Check, Error));
    if (!Command.IsValid()) return false;
    FReactionBatch Batch;
    FMassReactionSpec Watch;
    Watch.Listen = Tag;
    Watch.Trigger = EMassReactionTrigger::TagAdded;
    Watch.Response = GAS_EVENT_SKILL_BEGIN;
    const auto Gain = Runtime.Give(Owner, FGuid(1, 0, 0, 0), Runtime.Define(Watch, Error));
    Watch.Trigger = EMassReactionTrigger::TagRemoved;
    Watch.Response = GAS_EVENT_SKILL_END;
    const auto Loss = Runtime.Give(Owner, FGuid(2, 0, 0, 0), Runtime.Define(Watch, Error));

    uint64 Sequence = 0;
    int32 Gains = 0, Losses = 0, Singles = 0;
    const auto Observe = [&] {
        const auto Fact = FReactionEvent::Observe(Owner, ++Sequence, Effects.GetTime());
        Runtime.Dispatch(Batch, Fact, Row.Rule->Context, Values, {}, [](const FReactionGrant &, uint64) { return 0.f; },
            [&](const FReactionResponse &Response) {
                if (Response.Grant.Id == Gain.Id) ++Gains;
                else if (Response.Grant.Id == Loss.Id) ++Losses;
                else ++Singles;
                return true;
            });
        const auto Expected = Row.ASC->HasMatchingGameplayTag(Tag) ? EActionResult::Cooldown : EActionResult::Accepted;
        return Kit->Actions.Forecast({Owner, {}, Command, Sequence}, Rows, {}) == Expected
            && Gained->Fires == Gains && Lost->Fires == Losses && Once->Fires == Singles
            && Effects.CountTag(Owner, Tag) + Kit->CountEquipmentTag(Owner, Tag) == Row.ASC->GetGameplayTagCount(Tag)
            && Existing + Effects.CountTag(Owner, Parent) + Kit->CountEquipmentTag(Owner, Parent) == Row.ASC->GetGameplayTagCount(Parent);
    };
    const auto Resolve = [&](FEffectHandle &Handle) {
        FEffectDelivery Delivery;
        FGameplayTag Signal;
        if (!Effects.Poll(Effects.GetTime(), Delivery)) return false;
        Handle = Delivery.Get().Effect.Handle;
        return Effects.Resolve(Delivery, Rows, Row.Rule->Context, [](int32, float &) { return true; }, Signal)
            && Observe();
    };
    const auto Change = [&](bool bAdd, FEffectHandle &Handle) {
        if (bAdd) {
            Row.ASC->AddLooseGameplayTags(Granted);
            if (Effects.Apply({Effects.ApplicationDefinition(Tag), Owner, Owner, Sequence}, Values) != EEffectResult::Applied) return false;
        } else {
            Row.ASC->RemoveLooseGameplayTags(Granted);
            if (!Effects.Remove(Handle)) return false;
        }
        return Resolve(Handle);
    };

    FMassReactionSpec Report;
    Report.Listen = GAS_EVENT_SKILL_BEGIN;
    Report.Response = Tag;
    const auto Reply = Runtime.Give(Owner, FGuid(4, 0, 0, 0), Runtime.Define(Report, Error));
    const auto CheckBinding = [&](bool bEquipped) {
        const FReactionEvent Event{Owner, {}, Report.Listen, ++Sequence, Effects.GetTime()};
        int32 Signals = 0;
        const auto Accepted = Runtime.Dispatch(Batch, Event, {}, Values, {}, [](auto, auto) { return 0.f; },
            [&](const FReactionResponse &Response) {
                ++Signals;
                const auto Request = Effects.RequestFor(Response, Owner, Event.Sequence);
                return (Request.Definition != INDEX_NONE) == bEquipped;
            });
        return Accepted == EDelivery::Applied && Signals == 1;
    };
    FEffectHandle First, Second;
    if (!Observe() || !Change(true, First) || !CheckBinding(false)) return false;
    auto *Immediate = UAbilityTask_WaitGameplayTagAdded::WaitGameplayTagAdd(Ability, Tag, nullptr, true);
    Immediate->Added.AddDynamic(Once, &UMythicRuneTestDeferredTarget::Fire);
    Immediate->ReadyForActivation();
    Watch.Trigger = EMassReactionTrigger::TagAdded;
    Watch.Response = GAS_EVENT_SKILL_BEGIN;
    Watch.bOnlyOnce = true;
    const auto Single = Runtime.Give(Owner, FGuid(3, 0, 0, 0), Runtime.Define(Watch, Error));
    if (!Observe() || !Change(true, Second) || !Change(false, First) || !Change(false, Second)) return false;
    Row.ASC->AddLooseGameplayTags(Granted);
    const auto Gear = Kit->Give(Owner, Slot.Id, Rows, Work, Row.Rule->Context);
    FEffectHandle Borrowed;
    if (!Gear.IsValid() || !Observe() || !CheckBinding(true) || !Change(true, First)
        || Effects.Apply({Effects.ApplicationDefinition(Loan->Effect.ApplicationTag), Owner, Owner, Sequence}, Values)
            != EEffectResult::Applied || !Resolve(Borrowed)) return false;
    Row.ASC->RemoveLooseGameplayTags(Granted);
    if (!Kit->Revoke(Gear, Owner, Rows, Work, Row.Rule->Context) || !Observe() || !CheckBinding(true)
        || !Effects.Pause(Borrowed, true) || !Resolve(Borrowed) || !CheckBinding(false)
        || !Effects.Pause(Borrowed, false) || !Resolve(Borrowed) || !CheckBinding(true)
        || !Effects.Remove(Borrowed) || !Resolve(Borrowed) || !CheckBinding(false)
        || !Runtime.Revoke(Reply) || !Change(false, First)) return false;
    Add->EndTask();
    Remove->EndTask();
    return Gains == 2 && Losses == 3 && Singles == 1 && Runtime.Revoke(Gain) && Runtime.Revoke(Loss) && Runtime.Revoke(Single)
        && Change(true, First) && Change(false, First);
}

struct FComparison {
    TArray<FNativeCast> Casters;
    TArray<FParticipant> Subjects;
    TArray<FModifierValue> Balances;
    TArray<FGrantHandle> Grants;
    TArray<FActionHandle> Casts;
    TArray<FActionEvent> Events;
    TArray<FProgress> Progress;
    TArray<FTimespan> Deadlines;
    FAbilityCombatFixture Native;
    TStrongObjectPtr<UGameInstance> NativeGame{Native.Game};
    double GasCommit = 0.;
    double GasDrain = 0.;
    double GasWorstFrame = 0.;
    double StartTime = 0.;
    int64 Checked = 0;
    SIZE_T Bytes = 0;
    int32 Pass = 0;
    bool bWithdraw = false;
    int32 Held = 0;
    int32 Next = INDEX_NONE;
    uint64 LastFrame = MAX_uint64;

    ~FComparison() {
        // A cooldown can outlive the granting ability or an interrupted test.
        for (auto &Row : Casters) {
            if (!IsValid(Row.ASC) || !Row.Debt.IsValid()) continue;
            if (auto *Removed = Row.ASC->OnGameplayEffectRemoved_InfoDelegate(Row.Debt)) Removed->RemoveAll(&Row);
        }
    }

    bool Prepare(FAutomationTestBase &Test, FTrial &Trial) {
        const int32 Count = Trial.Group.Subjects.Num();
        Held = Trial.Group.Living->NumActiveHusks();
        if (!Native.World->AreActorsInitialized()) Native.World->InitializeActorsForPlay(FURL());
        Events.Reserve(Count * 5);
        Progress.Reserve(Count);
        for (const FReference &Ref : Trial.References) {
            if (Ref.Duration.IsZero() || !Ref.Skill.IsValid() || !Ref.Template) return false;
            if (!Ref.Windup.IsZero()) Deadlines.AddUnique(Ref.Windup);
            Deadlines.AddUnique(Ref.Windup + Ref.Duration);
            Deadlines.AddUnique(Ref.CooldownTime);
        }
        Deadlines.Sort();
        const double MassStart = FPlatformTime::Seconds();
        int64 WakeCount = 0;
        for (int32 I = 0; I < Trial.References.Num(); ++I) {
            const int32 Copies = Count / Trial.References.Num() + int32(I < Count % Trial.References.Num());
            WakeCount += int64(Copies) * Trial.Runtime.MaxTimersPerRequest(Trial.References[I].Definition);
        }
        if (WakeCount > MAX_int32) return false;
        Trial.Runtime.Reserve(Count, Count, int32(WakeCount));
        Balances.SetNum(Count);
        Casts.SetNum(Count);
        Grants.Reserve(Count);
        Subjects.Reserve(Count);
        for (int32 I = 0; I < Count; ++I) {
            const auto &Ref = Trial.References[I % Trial.References.Num()];
            const FParticipant Id{FirstResident + uint32(I), uint32(Trial.Group.Subjects[I].Entity.SerialNumber)};
            Subjects.Add(Id);
            Grants.Add(Trial.Runtime.Give(Id, Ref.Definition));
            if (!Grants.Last().IsValid()) return false;
        }
        const double MassSetup = FPlatformTime::Seconds() - MassStart;
        const auto Memory = FPlatformMemory::GetStats().UsedPhysical;
        const double GasStart = FPlatformTime::Seconds();
        Casters.SetNum(Count);
        for (int32 I = 0; I < Count; ++I) {
            const auto &Ref = Trial.References[I % Trial.References.Num()];
            auto &Row = Casters[I];
            Row.Source = Subjects[I];
            Row.Events = &Events;
            Row.Rule = &Ref;
            auto *ASC = Native.Combatant(false);
            Row.ASC = ASC;
            auto *Actor = ASC->GetOwner();
            ASC->AddAttributeSetSubobject(NewObject<FUtility>(Actor));
            auto *Life = NewObject<UMythicLifeComponent>(Actor);
            Actor->AddInstanceComponent(Life);
            Life->RegisterComponent();
            Life->InitializeWithAbilitySystem(ASC);
            Row.Vitals = Life;
            // Both ledgers must still show the payment after the last cooldown has expired.
            ASC->SetNumericAttributeBase(FUtility::GetStaminaRegenRateAttribute(), 0.f);
            ASC->SetNumericAttributeBase(FUtility::GetMaxStaminaAttribute(), Ref.Before);
            ASC->SetNumericAttributeBase(FUtility::GetStaminaCostReductionAttribute(), Ref.CostReduction);
            for (const auto Tag : Ref.Context.Source)
                if (!ASC->GetOwnedGameplayTags().HasTagExact(Tag)) ASC->AddLooseGameplayTag(Tag);
            Row.Spec = ASC->GiveAbility(FGameplayAbilitySpec(UMythicCastTimingProbe::StaticClass(), Ref.Level,
                INDEX_NONE, Ref.Skill.Get()));
            auto *Spec = ASC->FindAbilitySpecFromHandle(Row.Spec);
            auto *Ability = Spec ? Cast<UMythicCastTimingProbe>(Spec->GetPrimaryInstance()) : nullptr;
            if (!Ability) return false;
            Ability->Configure(Row);
        }
        const double GasSetup = FPlatformTime::Seconds() - GasStart;
        const int64 Delta = int64(FPlatformMemory::GetStats().UsedPhysical) - int64(Memory);
        for (const auto &Row : Casters) {
            auto *ASC = Row.ASC;
            if (!Row.Vitals->AdjustStamina(-Row.Vitals->GetCurrentStamina())) return false;
            const auto *Ability = ASC->FindAbilitySpecFromHandle(Row.Spec)->GetPrimaryInstance();
            if (Ability->CheckCost(Row.Spec, ASC->AbilityActorInfo.Get(), nullptr) != (Row.Rule->Paid == 0.f)) return false;
        }
        Test.AddInfo(FString::Printf(TEXT("WindowStudy setup=%d held=%d mass_ms=%.5f gas_ms=%.5f gas_bytes=%lld deadlines=%d reserved_timers=%lld"),
            Count, Held, MassSetup * 1000., GasSetup * 1000., Delta, Deadlines.Num(), WakeCount));
        MythicEffectStudy::UseStudyClock(*Native.World, float(Deadlines.Last().GetTotalSeconds()) + KINDA_SMALL_NUMBER);
        return true;
    }

    bool Check(FAutomationTestBase &Test, FTrial &Trial, FTimespan Start, bool bNative, double Commit, double Drain,
            double WorstFrame) {
        const auto Tolerance = bNative ? FTimespan::FromSeconds(MythicAbilityTravel::Step) : FTimespan::Zero();
        Progress.Reset();
        Progress.SetNum(Casters.Num());
        for (const auto &Event : Events) {
            const int32 I = int32(Event.Source.Number - FirstResident);
            if (!Subjects.IsValidIndex(I) || Event.Source != Subjects[I]) return false;
            const auto &Row = Casters[I];
            const auto &Handle = bNative ? Row.Activation : Casts[I];
            if (!Progress[I].Observe(*Row.Rule, Handle, Event, Event.Time - Start, Tolerance)) {
                Test.AddError(FString::Printf(TEXT("WindowStudy native=%d row=%d stage=%d at=%.6f drift=%.6f"),
                    bNative, I, int32(Event.Stage), (Event.Time - Start).GetTotalSeconds(), Progress[I].Drift.GetTotalSeconds()));
                return false;
            }
        }
        const bool bExpectGrant = !bWithdraw;
        FTimespan WorstDrift = FTimespan::Zero();
        for (int32 I = 0; I < Casters.Num(); ++I) {
            const auto &Row = Casters[I];
            const auto &Ref = *Row.Rule;
            const float Balance = bNative ? Row.Vitals->GetCurrentStamina() : Balances[I].Current;
            const auto &Item = Progress[I];
            if (!Item.bCooldownEnded || Item.Stage != EActionStage::Completed || Balance != Ref.Before - Ref.Paid) {
                Test.AddError(FString::Printf(TEXT("WindowStudy native=%d row=%d ended=%d final=%d paid=%g expected=%g"),
                    bNative, I, Item.bCooldownEnded, int32(Item.Stage), Ref.Before - Balance, Ref.Paid));
                return false;
            }
            if (bNative) {
                const auto *Spec = Row.ASC->FindAbilitySpecFromHandle(Row.Spec);
                if (Row.ASC->HasMatchingGameplayTag(Ref.CooldownTag) || (Spec && Spec->IsActive())) return false;
                if (bool(Spec) != bExpectGrant) return false;
            } else if (Trial.Runtime.IsBound(Grants[I]) != bExpectGrant) return false;
            WorstDrift = FMath::Max(WorstDrift, Item.Drift);
        }
        if (Trial.Group.Living->NumActiveHusks() != Held) return false;
        if (bWithdraw) return true;
        Checked += Events.Num();
        Test.AddInfo(FString::Printf(TEXT("WindowStudy method=%s pass=%d casts=%d events=%d held=%d commit_ms=%.5f drain_ms=%.5f total_ms=%.5f worst_frame_ms=%.5f drift_ms=%.5f"),
            bNative ? TEXT("GAS") : TEXT("Mass"), Pass, Casters.Num(), Events.Num(), Held, Commit * 1000., Drain * 1000.,
            (Commit + Drain) * 1000., WorstFrame * 1000., WorstDrift.GetTotalMilliseconds()));
        return true;
    }

    static bool CheckGrantedCast(const FTrial &Trial, const FNativeCast &Row, const FMassEffectSpec &Buff,
                                 FActionRuntime &Actions, FEffectRuntime &Effects, FGrantHandle Grant, FModifierValue &Balance) {
        const auto &Ref = *Row.Rule;
        FActionHandle Cast;
        if (Actions.Request({Row.Source, {}, Grant, 1}, {MakeArrayView(&Balance, 1), {}}, Ref.Context, Cast) != EActionResult::Accepted
            || Balance.Current != Ref.Before - Ref.Paid) return false;
        FAbilityStep Before;
        while (Before.Next(FTimespan::Zero(), Actions, Effects) == EAbilityStep::Action) {}
        const auto Owner = Trial.Group.Subjects[Row.Source.Number - FirstResident].Id.GetAuthorityGuid();
        const auto Skill = FGuid::NewDeterministicGuid(Ref.Skill->GetPathName());
        const auto GrantId = FGuid::NewDeterministicGuid(Owner.ToString() + Ref.Skill->GetPathName());
        const auto Bind = [&](FEffectReferences &Groups, FActionReferences &Skills,
                              const FEffectRuntime &Runtime, FParticipant Who) {
            return Groups.Subject(Who, Owner) && Skills.Subject(Who, Owner) && Groups.Context(1, GrantId)
                && Groups.Define(0, Skill, Ref.Level) && Skills.Define(Runtime.GrantedDefinition(0, 0), Skill, Ref.Level);
        };
        FText Error;
        FEffectReferences OldGroups, NewGroups;
        FActionReferences OldSkills, NewSkills;
        FMassEffectCheckpoint Groups;
        FMassActionCheckpoint Skills;
        if (!Bind(OldGroups, OldSkills, Effects, Row.Source) || !OldSkills.Grant(Grant, GrantId)
            || !Effects.WriteCheckpoint(OldGroups, Groups, Error, &OldSkills)
            || !Actions.WriteCheckpoint(OldSkills, Skills, Error) || Skills.Casts.Num() != 1) return false;

        const FParticipant Resident{Row.Source.Number, Row.Source.Generation + 1};
        FActionRuntime Resumed{Trial.Program};
        FEffectRuntime Restored{Trial.Program};
        FAbilityStep After;
        FModifierValue Loaded[]{{Balance.Base, Balance.Base}};
        FGameplayTag Signal;
        TArray<FActionHandle> Handles;
        if (!Restored.Compile(MakeArrayView(&Buff, 1), Error, &Resumed) || !Bind(NewGroups, NewSkills, Restored, Resident)
            || !Restored.ReadCheckpoint(NewGroups, Groups, Error)
            || After.Next(FTimespan::Zero(), Resumed, Restored) != EAbilityStep::Effect
            || !Restored.Resolve(After.Effect, {Loaded, {}}, Ref.Context, [](int32, float &) { return true; }, Signal)
            || After.Next(FTimespan::Zero(), Resumed, Restored) != EAbilityStep::RestoreActions
            || !Restored.RestoreActions(NewSkills, Skills, Handles, Error) || Handles.Num() != 1
            || Handles[0].Input != Cast.Input || Loaded[0].Current != Balance.Current
            || Resumed.Remaining(Resident, Ref.CooldownTag) != Ref.CooldownTime) return false;

        const auto End = FMath::Max(Ref.Windup + Ref.Duration, Ref.CooldownTime);
        int32 Finishes = 0;
        int32 Cooldowns = 0;
        for (;;) {
            const auto Next = Before.Next(End, Actions, Effects);
            if (After.Next(End, Resumed, Restored) != Next) return false;
            if (Next == EAbilityStep::Done) break;
            const auto &A = Before.Action;
            const auto &B = After.Action;
            if (Next != EAbilityStep::Action || A.Source != Row.Source || B.Source != Resident
                || A.Stage != B.Stage || A.Time != B.Time || A.Tag != B.Tag || A.Magnitude != B.Magnitude
                || A.Result != B.Result || A.Handle.Input != B.Handle.Input) return false;
            if (B.Stage == EActionStage::CooldownEnded) ++Cooldowns;
            else if (B.Handle != Handles[0] || B.Stage == EActionStage::Committed) return false;
            if (B.Stage == EActionStage::Completed) ++Finishes;
        }
        return Finishes == 1 && Cooldowns == 1 && !Resumed.NumTimers() && !Resumed.NumActive();
    }

    static bool CheckEffectGrant(const FTrial &Trial, FNativeCast &Row) {
        const auto &Ref = *Row.Rule;
        auto *ASC = Row.ASC;
        if (!Row.Vitals->AdjustStamina(Ref.Before)) return false;
        auto *NativeBuff = NewObject<UGameplayEffect>();
        NativeBuff->DurationPolicy = EGameplayEffectDurationType::Infinite;
        FGameplayAbilitySpecConfig Config;
        Config.Ability = UMythicCastTimingProbe::StaticClass();
        Config.LevelScalableFloat = FScalableFloat(float(Ref.Level));
        NativeBuff->AddComponent<UAbilitiesGameplayEffectComponent>().AddGrantedAbilityConfig(Config);
        auto Context = ASC->MakeEffectContext();
        Context.AddSourceObject(Ref.Skill.Get());
        auto NativeHandle = ASC->ApplyGameplayEffectToSelf(NativeBuff, Ref.Level, Context);

        FActionRuntime Actions{Trial.Program};
        FEffectRuntime Effects{Trial.Program};
        FMassEffectSpec Buff;
        Buff.Lifetime = EMassEffectLifetime::Infinite;
        Buff.GrantedActions.Add(Ref.Offered.Get());
        FText Error;
        FModifierValue Values[]{{Ref.Before, Ref.Before}};
        if (!NativeHandle.IsValid() || !Effects.Compile(MakeArrayView(&Buff, 1), Error, &Actions)
            || Effects.Apply({0, Row.Source, Row.Source, 1}, Values) != EEffectResult::Applied) return false;

        FAbilityStep Step;
        const auto Deliver = [&] {
            FGameplayTag Signal;
            return Step.Next(Actions.GetTime(), Actions, Effects) == EAbilityStep::Effect
                && Effects.Resolve(Step.Effect, {Values, {}}, Ref.Context, [](int32, float &) { return true; }, Signal);
        };
        if (!Deliver()) return false;
        const auto Group = Step.Effect.Get().Effect.Handle;
        const auto Available = [&] {
            const auto Grant = Effects.GrantedAction(Group, 0);
            const auto *Spec = ASC->FindAbilitySpecFromClass(Config.Ability);
            if (!Spec || Spec->GameplayEffectHandle != NativeHandle || Spec->Level != Ref.Level
                || Spec->SourceObject.Get() != Ref.Skill.Get()) return false;
            auto *Ability = CastChecked<UMythicCastTimingProbe>(Spec->GetPrimaryInstance());
            Ability->Configure(Row);
            FModifierValue Preview[]{Values[0]};
            return Ability->CanActivateAbility(Spec->Handle, ASC->AbilityActorInfo.Get(), nullptr, nullptr, nullptr)
                && Actions.Forecast({Row.Source, {}, Grant, 1}, {Preview, {}}, Ref.Context) == EActionResult::Accepted
                && Preview[0].Current == Ref.Before - Ref.Paid;
        };
        const auto Withdrawn = [&](FGrantHandle Grant) {
            return !ASC->FindAbilitySpecFromClass(Config.Ability) && !Effects.GrantedAction(Group, 0).IsValid()
                && !Actions.IsBound(Grant);
        };
        if (!Available()) return false;
        const auto Original = Effects.GrantedAction(Group, 0);
        NativeHandle = ASC->SetActiveGameplayEffectInhibit(MoveTemp(NativeHandle), true, false);
        if (!Effects.Pause(Group, true) || !Deliver() || !Withdrawn(Original)) return false;
        NativeHandle = ASC->SetActiveGameplayEffectInhibit(MoveTemp(NativeHandle), false, false);
        if (!Effects.Pause(Group, false) || !Deliver() || !Available()) return false;
        const auto Resumed = Effects.GrantedAction(Group, 0);
        return Resumed != Original && CheckGrantedCast(Trial, Row, Buff, Actions, Effects, Resumed, Values[0])
            && ASC->RemoveActiveGameplayEffect(NativeHandle)
            && Effects.Remove(Group) && Deliver() && Withdrawn(Resumed);
    }

    int32 SubjectIndex(int32 N) const {
        return Pass % 2 ? Casters.Num() - 1 - N : N;
    }

    bool RunMass(FAutomationTestBase &Test, FTrial &Trial) {
        auto &Runtime = Trial.Runtime;
        const auto Start = Runtime.GetTime();
        Events.Reset();
        const auto Drain = [&](FTimespan At) {
            FActionEvent Event;
            while (Runtime.Poll(At, Event)) Events.Add(Event);
        };
        const double Before = FPlatformTime::Seconds();
        for (int32 N = 0; N < Casters.Num(); ++N) {
            const int32 I = SubjectIndex(N);
            const FActionRequest Input{Subjects[I], {}, Grants[I], uint64(Pass) + 1};
            const FMassAbilityRows Rows{MakeArrayView(&Balances[I], 1), {}};
            if (Runtime.Request(Input, Rows, Casters[I].Rule->Context, Casts[I]) != EActionResult::Accepted) return false;
            if (bWithdraw) {
                FActionHandle Extra;
                auto Retry = Input;
                ++Retry.Input;
                if (!Runtime.Revoke(Grants[I], EMassGrantRemoval::FinishPaid) || !Runtime.IsBound(Grants[I])
                    || Runtime.Request(Retry, Rows, Casters[I].Rule->Context, Extra) != EActionResult::Revoked) return false;
            }
            Drain(Start);
        }
        double Last = FPlatformTime::Seconds();
        const double Commit = Last - Before;
        double Worst = Commit;
        for (const auto &At : Deadlines) {
            Drain(Start + At);
            const double After = FPlatformTime::Seconds();
            Worst = FMath::Max(Worst, After - Last);
            Last = After;
        }
        if (Pass && Runtime.GetWorkingSize() != Bytes) return false;
        Bytes = Runtime.GetWorkingSize();
        return !Runtime.NumTimers() && !Runtime.NumActive()
            && Check(Test, Trial, Start, false, Commit, Last - Before - Commit, Worst);
    }

    bool Begin(FAutomationTestBase &Test, FTrial &Trial) {
        StartTime = Native.World->GetTimeSeconds();
        for (int32 I = 0; I < Casters.Num(); ++I) {
            if (!Trial.Group.Matches(I)) return false;
            auto &Row = Casters[I];
            Row.Started = StartTime;
            Row.Activation = {Grants[I], uint64(Pass) + 1, I};
            Row.Debt = {};
            const float Full = Row.Rule->Before;
            if (!Row.Vitals->AdjustStamina(Full)) return false;
            if (Row.ASC->GetOwnedGameplayTags() != Row.Rule->Context.Source) {
                Test.AddError(FString::Printf(TEXT("WindowStudy source tags differ on row %d. GAS %s. Expected %s."), I,
                    *Row.ASC->GetOwnedGameplayTags().ToStringSimple(), *Row.Rule->Context.Source.ToStringSimple()));
                return false;
            }
            Balances[I] = {Full, Full};
        }
        if (!(Pass % 2) && !RunMass(Test, Trial)) return false;
        Events.Reset();
        const double Before = FPlatformTime::Seconds();
        for (int32 N = 0; N < Casters.Num(); ++N) {
            auto &Row = Casters[SubjectIndex(N)];
            if (!Row.ASC->TryActivateAbility(Row.Spec, false)) return false;
            if (bWithdraw) {
                Row.ASC->SetRemoveAbilityOnEnd(Row.Spec);
                const auto *Spec = Row.ASC->FindAbilitySpecFromHandle(Row.Spec);
                if (!Spec || !Spec->IsActive() || !Spec->RemoveAfterActivation || Row.ASC->TryActivateAbility(Row.Spec, false)) return false;
            }
        }
        GasCommit = FPlatformTime::Seconds() - Before;
        GasWorstFrame = GasCommit;
        GasDrain = 0.;
        if (Pass == 0 && !Test.TestTrue(TEXT("Match native event tasks for exact tags, child tags and single use"),
                CheckEventTasks(Trial, Casters[0]))) return false;
        if (Pass == 0 && !Test.TestTrue(TEXT("Match native tag tasks across overlapping grants, withdrawal and cancellation"),
                CheckTagTasks(Trial, Casters[0]))) return false;
        for (const auto &Row : Casters) {
            const auto *Cooldown = Row.ASC->GetActiveGameplayEffect(Row.Debt);
            FTimespan Duration;
            if (!Cooldown || !FMassAbilityAmount::ReadTime(Cooldown->Spec.GetDuration(), Duration) || Duration != Row.Rule->CooldownTime
                || !Row.ASC->HasMatchingGameplayTag(Row.Rule->CooldownTag)) return false;
        }
        LastFrame = GFrameCounter;
        Next = 0;
        return true;
    }

    bool Advance(FAutomationTestBase &Test, FTrial &Trial) {
        if (GFrameCounter == LastFrame) return true;
        LastFrame = GFrameCounter;
        // UE timers fire after the deadline. Step just beyond it and record the actual game time of every callback.
        const double Target = StartTime + Deadlines[Next].GetTotalSeconds() + KINDA_SMALL_NUMBER;
        const float Delta = float(FMath::Max(0., Target - Native.World->GetTimeSeconds()));
        const double Before = FPlatformTime::Seconds();
        MythicEffectStudy::StepClock(*Native.World, Delta);
        const double Elapsed = FPlatformTime::Seconds() - Before;
        GasDrain += Elapsed;
        GasWorstFrame = FMath::Max(GasWorstFrame, Elapsed);
        if (++Next < Deadlines.Num()) return true;
        if (!Check(Test, Trial, FTimespan::Zero(), true, GasCommit, GasDrain, GasWorstFrame)) return false;
        if (Pass % 2 && !RunMass(Test, Trial)) return false;
        ++Pass;
        return true;
    }
};

class FRun final : public IAutomationLatentCommand {
    FAutomationTestBase &Test;
    FTrial Trial;
    TUniquePtr<FComparison> Comparison;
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
        if (Comparison) {
            const int32 Pass = Comparison->Pass;
            if (!Test.TestTrue(TEXT("Advance native timers and compare both ledgers"), Comparison->Advance(Test, Trial))) return true;
            if (Comparison->Pass == Pass) return false;
            if (Comparison->Pass < Repeats)
                return !Test.TestTrue(TEXT("Activate every subject again"), Comparison->Begin(Test, Trial));
            if (!Comparison->bWithdraw) {
                Comparison->bWithdraw = true;
                return !Test.TestTrue(TEXT("Remove grants during all paid casts"), Comparison->Begin(Test, Trial));
            }
            if (!Test.TestTrue(TEXT("Player and Mass choose from the same sets in opposite order"),
                    Trial.CheckSets(Test, Comparison->Subjects[0]))) return true;
            const int32 Offers = FMath::Min(Trial.References.Num(), Comparison->Casters.Num());
            for (int32 I = 0; I < Offers; ++I) {
                if (!Test.TestTrue(TEXT("Resume a paid skill after a change of Mass generation and remove its grant"),
                        FComparison::CheckEffectGrant(Trial, Comparison->Casters[I]))) return true;
            }
            Test.AddInfo(FString::Printf(TEXT("WindowStudy withdrawal=%d effect_grants=%d"), Trial.Group.Subjects.Num(), Offers));
            Test.AddInfo(FString::Printf(TEXT("WindowStudy definitions=%d casts_per_method=%lld events_per_method=%lld mass_bytes=%llu"),
                Trial.References.Num(), int64(Trial.Group.Subjects.Num()) * Repeats, Comparison->Checked / 2, uint64(Comparison->Bytes)));
            return true;
        }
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
            if (!Test.TestTrue(TEXT("Capture and restore equipped cooldown"), Trial.CheckSavedCooldown(Test))) return true;
            Comparison = MakeUnique<FComparison>();
            return !Test.TestTrue(TEXT("Activate identical grants with every native component available"),
                Comparison->Prepare(Test, Trial) && Comparison->Begin(Test, Trial));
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
