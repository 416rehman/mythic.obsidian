#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/BoxComponent.h"
#include "Components/WidgetComponent.h"
#include "EnhancedInputComponent.h"
#include "EnhancedPlayerInput.h"
#include "GameFramework/Character.h"
#include "GameFramework/WorldSettings.h"
#include "Input/MythicControlsComponent.h"
#include "InputAction.h"
#include "Interaction/MythicInteractionComponent.h"
#include "Interaction/MythicInteractionFocusRules.h"
#include "Misc/App.h"
#include "Misc/ScopeExit.h"
#include "Player/MythicPlayerController.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "World/Interactables/MythicToggleable.h"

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

struct FMythicControlsInteractionTestAccess {
    static void SetUp(UMythicControlsComponent &Controls, UMythicInteractionComponent &Interaction,
                      AMythicPlayerController &Controller, UInputAction *Action) {
        Controls.EffectiveBindings = GetDefault<UMythicControlsSettings>()->Bindings;
        Controls.Actions.Add(EMythicControl::Interact, Action);
        Controls.BindInteractionInput();
        Focus(Interaction, Controller);
    }

    static void Focus(UMythicInteractionComponent &Interaction, AMythicPlayerController &Controller) {
        Interaction.OwningController = &Controller;
        Interaction.ScanForInteractableActors();
    }

    static AActor *GetFocus(const UMythicInteractionComponent &Interaction) {
        return Interaction.CurrentFocusedActor;
    }

    static bool HasPrompt(const UMythicInteractionComponent &Interaction) {
        return Interaction.InteractionPromptWidget || Interaction.ActiveInteractionWidgetComponent;
    }

    static void GivePromptWidget(UMythicInteractionComponent &Interaction) {
        Interaction.InteractionPromptWidget = NewObject<UMythicInteractionPromptWidget>(&Interaction);
    }

    static const AActor *GetPromptOwner(const UMythicInteractionComponent &Interaction) {
        return Interaction.ActiveInteractionWidgetComponent ? Interaction.ActiveInteractionWidgetComponent->GetOwner() : nullptr;
    }

    static bool IsHolding(const UMythicControlsComponent &Controls, const UMythicInteractionComponent &Interaction) {
        return Controls.FocusedInteraction.Get() == &Interaction;
    }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicLateCharacterPromptTest, "Mythic.Interaction.LateCharacterPrompt",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicLateCharacterPromptTest::RunTest(const FString &) {
    if (FPlatformProperties::IsServerOnly()) return true;
    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    UWorld *World = Game->GetWorld();
    if (!World->AreActorsInitialized()) World->InitializeActorsForPlay(FURL());
    World->GetWorldSettings()->NotifyBeginPlay();

    AMythicPlayerController *Controller = World->SpawnActor<AMythicPlayerController>();
    Controller->SetPlayer(NewObject<ULocalPlayer>(GEngine));
    UMythicInteractionComponent *Interaction = NewObject<UMythicInteractionComponent>(Controller);
    Controller->AddInstanceComponent(Interaction);
    Interaction->RegisterComponent();
    TestTrue(TEXT("The component starts before the character arrives"), Interaction->HasBegunPlay() && !Controller->GetPawn());
    FMythicControlsInteractionTestAccess::GivePromptWidget(*Interaction);

    // A remote client learns about its character through replication, which never possesses it.
    ACharacter *First = World->SpawnActor<ACharacter>();
    Controller->SetPawnFromRep(First);
    TestEqual(TEXT("A character that arrives after its controller carries the prompt"),
        FMythicControlsInteractionTestAccess::GetPromptOwner(*Interaction), static_cast<const AActor *>(First));
    ACharacter *Second = World->SpawnActor<ACharacter>();
    Controller->SetPawnFromRep(Second);
    TestEqual(TEXT("A replacement character takes the prompt over"),
        FMythicControlsInteractionTestAccess::GetPromptOwner(*Interaction), static_cast<const AActor *>(Second));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicInteractableInputTest, "Mythic.Interaction.InteractableInput",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicInteractableInputTest::RunTest(const FString &) {
    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    UWorld *World = Game->GetWorld();
    if (!World->AreActorsInitialized()) {
        World->InitializeActorsForPlay(FURL());
    }

    AMythicPlayerController *Controller = World->SpawnActor<AMythicPlayerController>();
    AMythicPlayerState *State = World->SpawnActor<AMythicPlayerState>();
    ACharacter *Character = World->SpawnActor<ACharacter>();
    AMythicToggleable *Lever = World->SpawnActor<AMythicToggleable>(
        FVector(100.0, 0.0, 0.0), FRotator::ZeroRotator);
    if (!Controller || !State || !Character || !Lever) {
        AddError(TEXT("Could not spawn the interactable fixture."));
        return false;
    }
    InitializeAbilityTestPlayer(State);
    Controller->PlayerState = State;
    State->SetOwner(Controller);
    if (!FPlatformProperties::IsServerOnly()) Controller->SetPlayer(NewObject<ULocalPlayer>(GEngine));
    Controller->Possess(Character);

    UMythicControlsComponent *Controls = Controller->ControlsComponent;
    if (!TestNotNull(TEXT("native controls"), Controls)) {
        return false;
    }
    UMythicInteractionComponent *Interaction = NewObject<UMythicInteractionComponent>(Controller);
    Interaction->InteractionPromptWidgetClass = UMythicInteractionPromptWidget::StaticClass();
    Controller->AddInstanceComponent(Interaction);
    Interaction->RegisterComponent();

    UBoxComponent *Collider = NewObject<UBoxComponent>(Lever);
    Lever->AddInstanceComponent(Collider);
    Collider->SetupAttachment(Lever->GetRootComponent());
    Collider->SetBoxExtent(FVector(10.0));
    Collider->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    Collider->SetCollisionResponseToAllChannels(ECR_Ignore);
    Collider->SetCollisionResponseToChannel(ECC_Visibility, ECR_Overlap);
    Collider->RegisterComponent();
    World->Tick(LEVELTICK_All, 0.0f);

    const FVector BeyondReach = Character->GetActorLocation()
        + FVector::ForwardVector * (Interaction->InteractionRange + Collider->GetScaledBoxExtent().X);
    if (FPlatformProperties::IsServerOnly()) {
        FMythicControlsInteractionTestAccess::Focus(*Interaction, *Controller);
        TestEqual(TEXT("Server scan resolves the same target"),
            FMythicControlsInteractionTestAccess::GetFocus(*Interaction), static_cast<AActor *>(Lever));
        TestFalse(TEXT("Server focus never creates a player prompt"), FMythicControlsInteractionTestAccess::HasPrompt(*Interaction));
        TestFalse(TEXT("A server cannot begin local input"), Interaction->StartFocusedInteract());
        Controller->ServerInteractPrimary(Lever);
        TestTrue(TEXT("The authority accepts an in-range action without a local player"), Lever->IsOn());
        Lever->SetActorLocation(BeyondReach);
        Controller->ServerInteractPrimary(Lever);
        TestTrue(TEXT("The authority rejects a previously valid target beyond reach"), Lever->IsOn());
        return true;
    }

    UInputAction *Action = GetDefault<UMythicControlsSettings>()->InteractAction.LoadSynchronous();
    if (!TestNotNull(TEXT("the project defines a stock Interact Input Action"), Action)) {
        return false;
    }
    UEnhancedInputComponent *InputComponent = Cast<UEnhancedInputComponent>(Controller->InputComponent);
    if (!TestNotNull(TEXT("the controller has an Enhanced Input component"), InputComponent)) {
        return false;
    }
    UEnhancedPlayerInput *EnhancedInput = NewObject<UEnhancedPlayerInput>(Controller);
    const TArray<UInputComponent *> InputStack{InputComponent};
    const auto InputFrame = [&](bool bPressed) {
        EnhancedInput->InjectInputForAction(Action, FInputActionValue(bPressed));
        EnhancedInput->ProcessInputStack(InputStack, 0.1f, false);
    };

    FMythicControlsInteractionTestAccess::SetUp(*Controls, *Interaction, *Controller, Action);
    TestEqual(TEXT("an overlap-only world actor receives focus"),
              FMythicControlsInteractionTestAccess::GetFocus(*Interaction), static_cast<AActor *>(Lever));
    if (!FApp::CanEverRender()) {
        TestFalse(TEXT("Headless focus creates no prompt or widget component"),
            FMythicControlsInteractionTestAccess::HasPrompt(*Interaction));
    }

    TestFalse(TEXT("raw F leaves Interact to Enhanced Input"), Controls->HandleKey(EKeys::F, IE_Pressed));
    TestFalse(TEXT("raw gamepad Interact leaves the same action to Enhanced Input"),
              Controls->HandleKey(EKeys::Gamepad_FaceButton_Left, IE_Pressed));
    TestFalse(TEXT("raw keys do not execute the world action"), Lever->IsOn());
    InputFrame(true);
    TestTrue(TEXT("Enhanced Input starts the focused primary action"), Lever->IsOn());
    InputFrame(false);
    TestTrue(TEXT("releasing the same action does not execute it twice"), Lever->IsOn());

    Lever->SetActorLocation(BeyondReach);
    InputFrame(true);
    InputFrame(false);
    TestTrue(TEXT("Enhanced Input rejects a formerly focused actor beyond reach"), Lever->IsOn());

    const FStructProperty *ActionProperty = FindFProperty<FStructProperty>(
        Lever->GetClass(), TEXT("InteractionAction"));
    if (!TestNotNull(TEXT("the toggleable has a native action definition"), ActionProperty)) {
        return false;
    }
    FMythicInteractionAction *InteractionAction = ActionProperty->ContainerPtrToValuePtr<FMythicInteractionAction>(Lever);
    InteractionAction->HoldDurationSeconds = 1.0f;
    Lever->SetActorLocation(FVector(100.0, 0.0, 0.0));
    FMythicControlsInteractionTestAccess::SetUp(*Controls, *Interaction, *Controller, Action);

    int32 TapTriggers = 0;
    int32 HoldTriggers = 0;
    const uint32 TriggerBinding = InputComponent->BindActionInstanceLambda(
        Action, ETriggerEvent::Triggered, [&](const FInputActionInstance &Instance) {
            if (Instance.GetValue().Get<bool>()) {
                ++HoldTriggers;
            } else {
                ++TapTriggers;
            }
        }).GetHandle();
    ON_SCOPE_EXIT { InputComponent->RemoveBindingByHandle(TriggerBinding); };

    InputFrame(true);
    TestTrue(TEXT("a hold does not trigger on action start"), Lever->IsOn());
    InputFrame(false);
    TestTrue(TEXT("releasing a hold-only action early cancels it"), Lever->IsOn());
    TestEqual(TEXT("the native Tap event carries the released action value"), TapTriggers, 1);
    TestEqual(TEXT("the early release does not emit the Hold event"), HoldTriggers, 0);

    InputFrame(true);
    TestTrue(TEXT("pressing again on the next frame starts a fresh hold"),
             FMythicControlsInteractionTestAccess::IsHolding(*Controls, *Interaction));
    for (int32 Frame = 1; Frame < 5; ++Frame) {
        InputFrame(true);
    }
    InputFrame(false);
    TestTrue(TEXT("releasing halfway through the hold does not execute it"), Lever->IsOn());
    TestFalse(TEXT("releasing halfway clears the captured hold"),
              FMythicControlsInteractionTestAccess::IsHolding(*Controls, *Interaction));
    TestEqual(TEXT("a deliberate hold released early does not emit the stock Tap event"), TapTriggers, 1);
    TestEqual(TEXT("a deliberate hold released early does not emit the stock Hold event"), HoldTriggers, 0);

    InputFrame(true);
    TestTrue(TEXT("a press immediately after cancellation starts a fresh hold"),
             FMythicControlsInteractionTestAccess::IsHolding(*Controls, *Interaction));
    for (int32 Frame = 1; Frame < 12; ++Frame) {
        InputFrame(true);
    }
    TestFalse(TEXT("the stock Hold trigger executes the action once"), Lever->IsOn());
    for (int32 Frame = 0; Frame < 12; ++Frame) {
        InputFrame(true);
    }
    TestFalse(TEXT("keeping the input held does not start a second hold"), Lever->IsOn());
    InputFrame(false);
    TestFalse(TEXT("releasing after completion does not repeat the action"), Lever->IsOn());
    TestEqual(TEXT("the native Hold event carries the actuated value exactly once"), HoldTriggers, 1);
    TestEqual(TEXT("release after Hold does not re-trigger Tap"), TapTriggers, 1);

    InteractionAction->bAvailable = false;
    InteractionAction->UnavailableReason = FText::FromString(TEXT("Requires Iron Key"));
    InteractionAction->HoldDurationSeconds = 0.0f;
    TestTrue(TEXT("a blocked action is still offered"), InteractionAction->IsOffered());
    InputFrame(true);
    InputFrame(false);
    TestFalse(TEXT("a blocked tap does not execute the offered action"), Lever->IsOn());

    InteractionAction->HoldDurationSeconds = 1.0f;
    InteractionAction->bAvailable = true;
    InputFrame(true);
    TestTrue(TEXT("the hold captures the initially available action"),
             FMythicControlsInteractionTestAccess::IsHolding(*Controls, *Interaction));
    InteractionAction->bAvailable = false;
    for (int32 Frame = 1; Frame < 12; ++Frame) {
        InputFrame(true);
    }
    InputFrame(false);
    TestFalse(TEXT("an action that becomes blocked before the hold completes does not execute"), Lever->IsOn());
    return true;
}
#endif
