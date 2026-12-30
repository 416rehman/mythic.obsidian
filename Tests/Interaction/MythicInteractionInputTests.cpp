#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "EnhancedInputComponent.h"
#include "Misc/ScopeExit.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UObject/UnrealType.h"
#include "EnhancedPlayerInput.h"
#include "Input/MythicControlsComponent.h"
#include "InputAction.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/ContextActions/MythicContextActionProjectionPolicy.h"
#include "Interaction/ContextActions/MythicEntityActionGrantComponent.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Interaction/MythicInteractionFocusRules.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Replication/MythicNpcReplication.h"
#include "Tests/Combat/MythicNpcTestWorld.h"
#include "Tests/Interaction/MythicActionStudy.h"
#include "Tests/Interaction/MythicLocalViewer.h"
#include "UI/Nameplate/MythicNameplateActionRailWidget.h"
#include "UI/Nameplate/MythicNameplateDirector.h"
#include "UI/Nameplate/MythicNameplateLayer.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/Sites/MythicWorldSites.h"
#include "World/Switches/MythicSwitchComponent.h"
#include "World/Switches/MythicSwitches.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicInteractionFocusRankingTest,
    "Mythic.Interaction.FocusRanking",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicInteractionFocusRankingTest::RunTest(const FString &Parameters) {
    const FVector PawnLocation = FVector::ZeroVector;
    const FVector EyeLocation(-100.0, 0.0, 60.0);
    const FVector Forward = FVector::ForwardVector;
    const auto Score = [&](const FVector &Anchor, const FVector &Facing) {
        return MythicInteractionFocusRules::Score(Anchor, PawnLocation, Facing, EyeLocation, Forward, 350.0f);
    };

    const FVector FarCenter(260.0, 0.0, 60.0);
    const FVector NearCenter(100.0, 0.0, 60.0);
    const FVector NearSide(100.0, 110.0, 60.0);
    TestTrue(TEXT("A clear aim wins over a closer item off to the side"),
        Score(FarCenter, Forward) > Score(NearSide, Forward) + MythicInteractionFocusRules::IncumbentBonus);
    TestTrue(TEXT("The closer target wins at the same screen aim"), Score(NearCenter, Forward) > Score(FarCenter, Forward));
    TestTrue(TEXT("Facing helps resolve similar targets"), Score(NearCenter, Forward) > Score(NearCenter, -Forward));
    TestTrue(TEXT("A target behind the camera cannot win"), Score(FVector(-200.0, 0.0, 60.0), Forward) < 0.0f);
    return true;
}

/** The prompt for one subject as a local player has it on screen, with the leases behind it. */
struct FMythicControlsInteractionTestAccess {
    FMythicControlsInteractionTestAccess(FMythicNpcTestWorld &InFixture, UInputAction &Action)
        : Fixture(InFixture), Local(*Fixture.Game, *Fixture.Controller), Controls(*Fixture.Controller->ControlsComponent),
          Director(*Fixture.Controller->GetLocalPlayer()->GetSubsystem<UMythicNameplateDirector>()),
          Layer(NewObject<UMythicNameplateLayer>(Fixture.Game.Get())) {
        Controls.EffectiveBindings = GetDefault<UMythicControlsSettings>()->Bindings;
        Controls.Actions.Add(EMythicControl::Interact, &Action);
        Controls.BindInteractionInput();
        Layer->ActionRailWidget = NewObject<UMythicNameplateActionRailWidget>(Layer.Get());
        Rail = Layer->ActionRailWidget->TakeWidget();
        Director.PresentationLayer = Layer.Get();
        if (!Fixture.Controller->ContextActionProjectionPolicy) {
            Fixture.Controller->ContextActionProjectionPolicy = NewObject<UMythicContextActionProjectionPolicy>(Fixture.Controller);
        }
    }

    ~FMythicControlsInteractionTestAccess() {
        Director.ActiveEntries.Reset();
        Director.ExpandingActionRailInstance.Reset();
        Director.PresentationLayer.Reset();
    }

    /** Shows what the player can do with Id now. */
    void Show(const FMythicEntityId &Id, const UMythicContextActionDefinition *ShortAction = nullptr) {
        const auto *Views = Fixture.World->GetSubsystem<UMythicNpcReplicationSubsystem>();
        const auto Subject = Views->Find(Fixture.Living->GetSites()->FindView(Id))->Frame.Instance;
        auto &Grants = *Fixture.Player->GetEntityActionGrantComponent();
        Fixture.Controller->AuthorityRequestedContextActionSubject = Subject;
        const auto Offers = FMythicActionStudy(*Fixture.Controller).Gather(Id);
        Grants.AuthorityReplaceActionOffers(Subject, Offers, UMythicEntityActionGrantComponent::MaximumReplicatedGrantsPerSubject);

        FMythicNameplateActionRailProjection Shown;
        Shown.Instance = Subject;
        for (const auto &Offer : Offers) {
            FMythicReplicatedContextActionGrant Grant;
            if (!Grants.FindActionGrant(Subject, Offer.Definition->ActionTag, Grant)) continue;
            auto &Action = Shown.Actions.AddDefaulted_GetRef();
            Action.ActionTag = Grant.ActionTag;
            Action.ResolvedLabel = Offer.Definition->DisplayName;
            Action.InputActionTag = FGameplayTag::RequestGameplayTag(TEXT("UI.Action.ContextPrimary"));
            Action.OfferRevision = Grant.OfferRevision;
            Action.HoldDurationSeconds = Offer.Definition->HoldDurationSeconds;
            Action.bAvailable = Grant.State == EMythicContextActionGrantState::Available;
        }
        if (ShortAction && !Shown.Actions.IsEmpty()) {
            // Expose a second verb without granting a second action on the server.
            auto &Tap = Shown.Actions.AddDefaulted_GetRef();
            Tap.ActionTag = ShortAction->ActionTag;
            Tap.ResolvedLabel = ShortAction->DisplayName;
            Tap.InputActionTag = Shown.Actions[0].InputActionTag;
            Tap.bAvailable = true;
        }
        Layer->ActionRailInstance = Subject;
        Layer->ActionRailWidget->ApplyProjection(Shown);
        Director.ExpandingActionRailInstance = Subject;
        auto &Entry = Director.ActiveEntries.IsEmpty() ? Director.ActiveEntries.AddDefaulted_GetRef() : Director.ActiveEntries[0];
        Entry.Projection.Instance = Subject;
        Entry.Projection.DisclosureTier = EMythicNameplateDisclosureTier::Focus;
        Entry.ActionRailProjection = Shown;
    }

    bool IsHolding() const { return Controls.InteractionHoldSeconds > 0.f; }

private:
    FMythicNpcTestWorld &Fixture;
    FMythicLocalViewer Local;

public:
    UMythicControlsComponent &Controls;

private:
    UMythicNameplateDirector &Director;
    TStrongObjectPtr<UMythicNameplateLayer> Layer;
    /** A widget counts as visible only while something holds its Slate part. */
    TSharedPtr<SWidget> Rail;
};

namespace {
constexpr float FrameSeconds = .1f;

/** A lever whose two actions take a tap, or a hold of this length. */
FMythicEntityId PlaceLever(FMythicNpcTestWorld &Fixture, UMythicSwitchComponent &Lever, float HoldSeconds) {
    const auto Copy = [&](const TCHAR *Path) {
        const auto *Shipped = LoadObject<UMythicContextActionDefinition>(nullptr, Path);
        auto *Action = Shipped ? DuplicateObject(Shipped, &Lever) : nullptr;
        if (Action) Action->HoldDurationSeconds = HoldSeconds;
        return Action;
    };
    // The look of a grave stands in for a lever, because a switch takes any identity.
    Lever.Identity = TSoftObjectPtr<UMythicEntityIdentityDefinition>(
        FSoftObjectPath(TEXT("/Game/Mythic/World/Entity/Identity/DA_Identity_Grave.DA_Identity_Grave")));
    Lever.UseAction = Copy(TEXT("/Game/Mythic/Interaction/ContextActions/Definitions/DA_Action_Open.DA_Action_Open"));
    Lever.ReturnAction = Copy(TEXT("/Game/Mythic/Interaction/ContextActions/Definitions/DA_Action_Close.DA_Action_Close"));
    FMythicSiteSpot Spot;
    Spot.Id = FGuid::NewGuid();
    Spot.Pose = FTransform(Fixture.Pawn->GetActorLocation() + FVector::ForwardVector * 100.);
    Spot.Anchor = Spot.Pose.GetLocation();
    auto &Sites = *Fixture.Living->GetSites();
    const auto Id = UMythicWorldSites::MakeId(Spot.Id);
    return Sites.Add(Lever, Spot) && Sites.Show(*Fixture.Manager, Id) ? Id : FMythicEntityId();
}

bool ExerciseInput(FAutomationTestBase &Test, FMythicNpcTestWorld &Fixture) {
    auto *Settings = UMythicUserSettings::Get();
    const auto *Option = FindFProperty<FBoolProperty>(UMythicUserSettings::StaticClass(), UMythicUserSettings::OnePressKey());
    if (!Test.TestNotNull(TEXT("Local preferences"), Settings) || !Test.TestNotNull(TEXT("Hold option"), Option)) return false;
    const bool bSaved = Settings->GetOnePressActions();
    ON_SCOPE_EXIT { Option->SetPropertyValue_InContainer(Settings, bSaved); };
    Option->SetPropertyValue_InContainer(Settings, false);
    auto *Action = GetDefault<UMythicControlsSettings>()->InteractAction.LoadSynchronous();
    if (!Test.TestNotNull(TEXT("The project has an Interact input action"), Action) || !Fixture.SpawnPlayer()) return false;
    FMythicControlsInteractionTestAccess Prompt(Fixture, *Action);
    auto *Input = Cast<UEnhancedInputComponent>(Fixture.Controller->InputComponent);
    if (!Test.TestNotNull(TEXT("The controller has an Enhanced Input component"), Input)) return false;
    auto *Keys = NewObject<UEnhancedPlayerInput>(Fixture.Controller);
    const auto Frame = [&](bool bPressed) {
        // Input counts frames, and the server counts real time.
        FPlatformProcess::Sleep(FrameSeconds);
        Keys->InjectInputForAction(Action, FInputActionValue(bPressed));
        Keys->ProcessInputStack({Input}, FrameSeconds, false);
    };

    const TStrongObjectPtr<UMythicSwitchComponent> Tapped(NewObject<UMythicSwitchComponent>());
    const auto Tap = PlaceLever(Fixture, *Tapped, 0.f);
    const auto &Used = Fixture.Living->GetSwitches()->GetUsed();
    const auto IsOn = [&](const UMythicSwitchComponent &Lever, const FMythicEntityId &Id) {
        const auto *Site = Fixture.Living->GetSites()->Find(Id);
        return Site && FMythicActionStudy(*Fixture.Controller).Offers(Id, Lever.ReturnAction.Get());
    };
    if (!Test.TestTrue(TEXT("A lever stands in reach"), Tap.IsValid() && Used.IsEmpty())) return false;
    Prompt.Show(Tap);
    Test.TestFalse(TEXT("The Interact key belongs to Enhanced Input"), Prompt.Controls.HandleKey(EKeys::F, IE_Pressed));
    Test.TestFalse(TEXT("So does its gamepad button"), Prompt.Controls.HandleKey(EKeys::Gamepad_DPad_Left, IE_Pressed));
    Test.TestFalse(TEXT("A raw key changes nothing"), IsOn(*Tapped, Tap));
    Frame(true);
    Test.TestTrue(TEXT("A press pulls the lever at once"), IsOn(*Tapped, Tap));
    Frame(false);
    Test.TestTrue(TEXT("Letting go does nothing more"), IsOn(*Tapped, Tap));
    Frame(true);
    Frame(false);
    Test.TestTrue(TEXT("The offer that was used does not work again"), IsOn(*Tapped, Tap));

    constexpr float HoldSeconds = 1.f;
    const int32 HoldFrames = FMath::CeilToInt(HoldSeconds / FrameSeconds) + 2;
    const TStrongObjectPtr<UMythicSwitchComponent> Held(NewObject<UMythicSwitchComponent>());
    const auto Hold = PlaceLever(Fixture, *Held, HoldSeconds);
    if (!Test.TestTrue(TEXT("A stiff lever stands in reach"), Hold.IsValid())) return false;
    Prompt.Show(Hold);
    Frame(true);
    Test.TestTrue(TEXT("A press starts a hold"), Prompt.IsHolding() && !IsOn(*Held, Hold));
    Frame(false);
    Test.TestTrue(TEXT("Letting go at once ends it"), !Prompt.IsHolding() && !IsOn(*Held, Hold));
    Frame(true);
    Test.TestTrue(TEXT("The next press starts afresh"), Prompt.IsHolding());
    for (int32 Index = 0; Index < HoldFrames / 2; ++Index) Frame(true);
    Frame(false);
    Test.TestTrue(TEXT("Half a hold pulls nothing"), !Prompt.IsHolding() && !IsOn(*Held, Hold));
    for (int32 Index = 0; Index < HoldFrames; ++Index) Frame(true);
    Test.TestTrue(TEXT("A whole hold pulls it"), IsOn(*Held, Hold));
    Prompt.Show(Hold);
    for (int32 Index = 0; Index < HoldFrames; ++Index) Frame(true);
    Test.TestTrue(TEXT("Keeping the key down does not push it back"), IsOn(*Held, Hold));
    Frame(false);
    Test.TestTrue(TEXT("Neither does letting go"), IsOn(*Held, Hold));

    Option->SetPropertyValue_InContainer(Settings, true);
    const auto AssistedFrame = [&](bool bDown) {
        Frame(bDown);
        Prompt.Controls.AdvanceInput(FrameSeconds);
    };
    Prompt.Show(Hold);
    AssistedFrame(true);
    AssistedFrame(false);
    Test.TestTrue(TEXT("Letting go retains an assisted hold and does not complete it"),
        Prompt.IsHolding() && IsOn(*Held, Hold));
    AssistedFrame(true);
    AssistedFrame(false);
    Test.TestTrue(TEXT("A second press cancels without pulling the lever"), !Prompt.IsHolding() && IsOn(*Held, Hold));
    AssistedFrame(true);
    AssistedFrame(false);
    Prompt.Show(Tap);
    AssistedFrame(false);
    Test.TestTrue(TEXT("Moving to another subject breaks the assisted hold"), !Prompt.IsHolding() && IsOn(*Held, Hold));

    Prompt.Show(Hold, Held->UseAction.Get());
    const FKey Shortcut = Prompt.Controls.GetEffectiveKey(EMythicControl::Inspect, true);
    if (!Test.TestTrue(TEXT("A pad has a mapped secondary verb"), Shortcut.IsValid())) return false;
    Prompt.Controls.HandleKey(Shortcut, IE_Pressed);
    Prompt.Show(Tap);
    Prompt.Controls.HandleKey(Shortcut, IE_Released);
    Test.TestFalse(TEXT("A secondary release cannot move to another target"), Prompt.IsHolding());
    Prompt.Show(Hold, Held->UseAction.Get());
    Prompt.Controls.HandleKey(Shortcut, IE_Pressed);
    Prompt.Controls.HandleKey(Shortcut, IE_Released);
    Test.TestTrue(TEXT("The second verb starts without a chord"), Prompt.IsHolding());
    Prompt.Controls.CancelHeldInput();
    Test.TestTrue(TEXT("A menu or loss of focus ends assistance"), !Prompt.IsHolding() && IsOn(*Held, Hold));

    Prompt.Show(Hold);
    AssistedFrame(true);
    for (int32 Index = 0; Index < HoldFrames; ++Index) AssistedFrame(false);
    Test.TestTrue(TEXT("One press lasts the full time and executes once"), !Prompt.IsHolding() && !IsOn(*Held, Hold));
    Prompt.Show(Tap);
    AssistedFrame(true);
    AssistedFrame(false);
    Test.TestFalse(TEXT("A tap-only action still works immediately"), IsOn(*Tapped, Tap));

    const TStrongObjectPtr<UMythicSwitchComponent> Barred(NewObject<UMythicSwitchComponent>());
    Barred->bLocked = true;
    const auto Lock = PlaceLever(Fixture, *Barred, 0.f);
    if (!Test.TestTrue(TEXT("A locked lever stands in reach"), Lock.IsValid())) return false;
    Prompt.Show(Lock);
    Frame(true);
    Frame(false);
    Test.TestFalse(TEXT("A refused action does not happen"), IsOn(*Barred, Lock));
    return true;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicInteractionInputTest, "Mythic.Interaction.Input",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicInteractionInputTest::RunTest(const FString &) {
    return FPlatformProperties::IsServerOnly() || RunNpcTest(*this, ExerciseInput);
}
#endif
