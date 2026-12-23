#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "GAS/Abilities/MythicAbilityCost_Stamina.h"
#include "GAS/Abilities/MythicGA_AbilityWindow.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/MythicEventComponent.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTagComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "GameFramework/GameModeBase.h"
#include "GameModes/MythicTags_Session.h"
#include "Itemization/Affixes/MythicItemizationDataRegistrySubsystem.h"
#include "Settings/MythicCombatSettings.h"
#include "Tests/Combat/MythicAbilityCombatFixture.h"
#include "Tests/Combat/MythicAbilityTravelFixture.h"
#include "Tests/Combat/MythicSessionRulesTestGameState.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "UObject/StrongObjectPtr.h"

namespace MythicShippedCast {
using FUtility = UMythicAttributeSet_Utility;

/** What a skill's own data says about its timing, in seconds. */
struct FSchedule {
    float Active = 0.f;
    float Transit = 0.f;
    float Distance = 0.f;
    FName Movement;

    bool Read(const UMythicSkillDefinition &Skill, const UMythicGA_AbilityWindow &Window) {
        const auto Find = [](const TArray<FMythicAbilityParameter> &Parameters, FName Name) {
            return Parameters.FindByPredicate([Name](const auto &Entry) { return Entry.Name == Name; });
        };
        const auto *Recovery = Find(Skill.Parameters, TEXT("Recovery"));
        for (const auto &Action : Skill.Actions) {
            const auto *Time = Action.Work == EMythicAbilityActionWork::Utility ? Find(Action.Parameters, TEXT("Transit")) : nullptr;
            if (!Time) continue;
            const auto *Length = Find(Action.Parameters, TEXT("Distance"));
            if (Recovery || !Length) return false;
            Recovery = Find(Action.Parameters, TEXT("Recovery"));
            if (!Recovery) return false;
            Transit = Time->Value;
            Distance = Length->Value;
            Movement = Action.ActionId;
        }
        Active = Recovery ? Transit + Recovery->Value : Window.Duration;
        return true;
    }
};

struct FCastLog {
    TArray<FGuid> Began;
    TArray<FGuid> Finished;
    TArray<FMythicAbilityMovementReceipt> Travel;
    double ArrivedAt = 0.;

    void Move(const FMythicAbilityMovementReceipt &Receipt, UWorld *World) {
        Travel.Add(Receipt);
        ArrivedAt = World->GetTimeSeconds();
    }

    void Hear(const FGameplayEventData *Event) {
        const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Event->ContextHandle);
        auto &Ids = Event->EventTag == GAS_EVENT_SKILL_BEGIN ? Began : Finished;
        Ids.Add(Context ? Context->SourceActivationId : FGuid());
    }
};

/** Casts every skill in the live catalogue, one world step per engine frame. */
class FRun final : public IAutomationLatentCommand {
    FAutomationTestBase &Test;
    FAbilityCombatFixture Fixture;
    TStrongObjectPtr<UGameInstance> Game{Fixture.Game};
    TWeakObjectPtr<AMythicPlayerState> Player;
    TWeakObjectPtr<AMythicCharacter_Player> Avatar, Target;
    TWeakObjectPtr<UMythicGA_AbilityWindow> Running;
    TSharedRef<FCastLog> Log = MakeShared<FCastLog>();
    FSchedule Schedule;
    double BeganAt = 0.;
    float Windup = 0.f;
    uint64 LastFrame = MAX_uint64;
    int32 Next = 0;
    const double Deadline = FPlatformTime::Seconds() + 20.;

    bool Prepare() {
        auto &World = *Fixture.World;
        const auto *Mode = MythicSessionFixture::GameModeDefaults();
        if (!Mode || !MythicSessionFixture::Install(&World) || !MythicSessionFixture::SetRule(&World, SESSION_RULE_PVP, 1)) return false;
        const auto Join = [&](AMythicPlayerState &State) {
            InitializeAbilityTestPlayer(&State, false);
            return InitializeAbilityTestAvatar(&State, Mode->DefaultPawnClass.Get());
        };
        Player = World.SpawnActor<AMythicPlayerState>();
        Avatar = Join(*Player);
        Target = Join(*World.SpawnActor<AMythicPlayerState>());
        const auto *Settings = GetDefault<UMythicCombatSettings>();
        const double Reach = Settings->AbilityQueries.Radius.Max;
        if (!Avatar.IsValid() || !Target.IsValid() || !MythicAbilityTravel::Begin(*Avatar, Reach)) return false;
        Target->SetActorLocation(FVector(0, -Reach, Target->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()));
        auto &Combat = *Player->GetCombatComponent();
        Combat.SetTagRelationshipMapping(Settings->DefaultAbilityTagRelationshipMapping.LoadSynchronous());
        for (const auto &Tag : {GAS_EVENT_SKILL_BEGIN.GetTag(), GAS_EVENT_SKILL_END.GetTag()}) {
            UMythicEventComponent::On(Combat, Tag).AddSP(Log, &FCastLog::Hear);
        }
        return !Player->GetSkillComponent()->GetCatalog()->GetDefinitions().IsEmpty();
    }

    /** Puts the target in front of a skill that needs one. */
    void Aim(float Range) const {
        Avatar->GetController()->SetControlRotation(FRotator::ZeroRotator);
        const FVector Ahead = Avatar->GetBaseAimRotation().Vector().GetSafeNormal2D();
        Target->SetActorLocation(Avatar->GetActorLocation() + Ahead * (Range / 4));
        auto *Shape = Target->GetCapsuleComponent();
        Shape->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
        Shape->SetCollisionObjectType(ECC_Pawn);
        Shape->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    }

    bool Cast(UMythicSkillDefinition &Skill) {
        auto &Skills = *Player->GetSkillComponent();
        auto &Combat = *Player->GetCombatComponent();
        if (!Skill.RuntimeAbility.LoadSynchronous()) return false;
        Skills.LearnSkill(&Skill);
        Skills.ServerEquipSkill(0, &Skill);
        auto *Window = Skills.GetWindow(0);
        const auto *Cost = Window && Window->AdditionalCosts.Num() == 1 ? ::Cast<UMythicAbilityCost_Stamina>(Window->AdditionalCosts[0]) : nullptr;
        if (!Test.TestTrue(TEXT("the skill equips, costs stamina and has a cooldown"), Cost && Skill.HasTimedCooldown())) return false;
        Schedule = {};
        if (!Test.TestTrue(TEXT("the skill's timing can be read from its data"), Schedule.Read(Skill, *Window))) return false;

        const float Raw = Cost->AtLevel(Skills.GetSkillLevel(&Skill));
        Combat.SetNumericAttributeBase(FUtility::GetMaxStaminaAttribute(), Raw * 2);
        auto *Life = UMythicLifeComponent::FindHealthComponent(Avatar.Get());
        if (!Life || !Life->AdjustStamina(-Life->GetCurrentStamina())) return false;
        const auto *Utility = Combat.GetSet<FUtility>();
        const float Price = FMythicLifeRules::EffectiveStaminaCost(Raw, Utility->GetStaminaCostReduction());
        Test.TestEqual(TEXT("an empty stamina bar refuses a skill that costs stamina"), Window->CanStart(), Price == 0.f);
        if (!Life->AdjustStamina(Utility->GetMaxStamina())) return false;
        const float Full = Life->GetCurrentStamina();

        FGameplayTagContainer Required, Blocked;
        Window->ResolveActivationTags(Combat, Skills.GetEffectiveClassification(&Skill), Required, Blocked);
        for (const auto &Tag : Blocked) {
            const FGameplayTagContainer State(Tag);
            UMythicTagComponent::Add(Combat, State);
            Test.TestFalse(*(Tag.ToString() + TEXT(" refuses the skill")), Window->CanStart());
            UMythicTagComponent::Remove(Combat, State);
        }
        const bool bHostile = Window->InitialIntent == EMythicAbilityIntent::Hostile;
        if (bHostile) Aim(Window->IntentRange);

        *Log = {};
        Window->OnUtilityMovementResolved.AddSP(Log, &FCastLog::Move, Fixture.World);
        BeganAt = Fixture.World->GetTimeSeconds();
        LastFrame = GFrameCounter;
        Windup = Window->WindupSeconds;
        if (!Test.TestTrue(TEXT("the funded skill starts"), Window->CanStart() && Skills.PressSkill(0))) return false;
        if (Windup > 0.f && !Test.TestTrue(TEXT("a windup comes before the payment"), Window->IsAwaitingCommit() && Log->Began.IsEmpty()
                && Life->GetCurrentStamina() == Full && Skills.GetCooldownRemaining(&Skill) == 0.f)) return false;
        while (Window->IsAwaitingCommit() && Fixture.World->GetTimeSeconds() < BeganAt + Windup) {
            const double Previous = Fixture.World->GetTimeSeconds();
            Fixture.World->Tick(LEVELTICK_All, float(BeganAt + Windup - Previous) + KINDA_SMALL_NUMBER);
            if (Fixture.World->GetTimeSeconds() <= Previous) return false;
        }
        if (!Test.TestTrue(TEXT("the cast commits once"), Window->IsWindowAuthority() && Log->Began.Num() == 1
                && Log->Began[0].IsValid() && Log->Began[0] == Window->GetWindowActivationId())) return false;
        Test.TestEqual(TEXT("the cast pays its price once"), Full - Life->GetCurrentStamina(), Price, UE_KINDA_SMALL_NUMBER);
        Test.TestTrue(TEXT("the cooldown refuses a second cast"), Skills.GetCooldownRemaining(&Skill) > 0.f && !Window->CanStart());
        if (bHostile) Test.TestTrue(TEXT("a hostile skill finds the player in front"), Window->GetWindowTarget() == Target.Get());
        Running = Window;
        return true;
    }

    /** False once the cast has gone wrong. */
    bool Advance() {
        if (LastFrame == GFrameCounter) return true;
        LastFrame = GFrameCounter;
        if (!MythicAbilityTravel::Advance(*Avatar)) return false;
        const double Elapsed = Fixture.World->GetTimeSeconds() - BeganAt;
        const double Expected = Windup + Schedule.Active;
        // Windup, movement and recovery each resolve on the first frame after a deadline.
        constexpr double Frame = MythicAbilityTravel::Step;
        const double Slack = Frame * (1 + (Windup > 0.f) + !Schedule.Movement.IsNone()) + KINDA_SMALL_NUMBER;
        if (Running->IsWindowAuthority()) return Test.TestTrue(TEXT("the cast ends on time"), Elapsed <= Expected + Slack);
        const FString Name = Running->GetClass()->GetName();
        Running.Reset();
        if (!Test.TestTrue(*(Name + TEXT(" ends the cast it began")), Log->Finished == Log->Began)
            || !Test.TestTrue(*FString::Printf(TEXT("%s lasts %.3f s (took %.3f s)"), *Name, Expected, Elapsed),
                Elapsed + KINDA_SMALL_NUMBER >= Expected && Elapsed <= Expected + Slack)) return false;
        if (Schedule.Movement.IsNone()) return Test.TestTrue(*(Name + TEXT(" stands still")), Log->Travel.IsEmpty());
        if (!Test.TestEqual(*(Name + TEXT(" moves once")), Log->Travel.Num(), 1)) return false;
        const auto &Move = Log->Travel[0];
        const double Took = Log->ArrivedAt - BeganAt - Windup;
        return Test.TestTrue(*(Name + TEXT(" covers its distance in time")), Move.ActionId == Schedule.Movement
            && Move.ActivationId == Log->Began[0] && Move.Outcome == EMythicAbilityMovementOutcome::Reached
            && FMath::Abs(FVector::Dist2D(Move.Start, Move.ActualEnd) - Schedule.Distance) <= 2.
            && Move.ActualEnd.Equals(Avatar->GetActorLocation(), 2.) && FMath::Abs(Took - Schedule.Transit) <= Frame + KINDA_SMALL_NUMBER);
    }

public:
    explicit FRun(FAutomationTestBase &InTest) : Test(InTest) {
        Fixture.World->SetShouldTick(false);
    }

    virtual bool Update() override {
        const auto *Catalog = Game->GetSubsystem<UMythicAbilityCatalog>();
        if (!Catalog->IsReady() || !Game->GetSubsystem<UMythicItemizationDataRegistrySubsystem>()->IsCoreSemanticReady()) {
            if (FPlatformTime::Seconds() < Deadline) return false;
            Test.AddError(TEXT("The stat registry and the skill catalogue did not load in time."));
            return true;
        }
        if (!Player.IsValid()) return !Test.TestTrue(TEXT("two players stand in a session with PvP"), Prepare());
        if (Running.IsValid()) return !Advance();
        if (Next == Catalog->GetDefinitions().Num()) return true;
        auto &Skill = *Catalog->GetDefinitions()[Next++];
        Test.PushContext(Skill.GetName());
        const bool bCast = Cast(Skill);
        Test.PopContext();
        return !bCast;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicShippedCastTest, "Mythic.Combat.Abilities.ShippedCasts",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

/** Every live skill checks its price and its blocking states, pays once, starts its cooldown and ends when its data says. */
bool FMythicShippedCastTest::RunTest(const FString &) {
    ADD_LATENT_AUTOMATION_COMMAND(MythicShippedCast::FRun(*this));
    return true;
}

#endif
