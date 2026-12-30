#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "Input/MythicControlsComponent.h"
#include "Input/MythicControlUserSettings.h"
#include "Player/MythicPlayerController.h"
#include "EnhancedInputSubsystems.h"
#include "EnhancedInputDeveloperSettings.h"
#include "Engine/LocalPlayer.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "UObject/StrongObjectPtr.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "ICommonInputModule.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/ScopeExit.h"

struct FMythicControlsProfileStartupTestAccess {
    static bool Initialized(const UMythicControlsComponent* Controls) { return Controls->bInitialized; }
    static UEnhancedInputUserSettings* Settings(const UMythicControlsComponent* Controls) { return Controls->UserSettings.Get(); }
    static void Cleanup(UMythicControlsComponent* Controls,UEnhancedInputLocalPlayerSubsystem* Subsystem) {
        // This test does not begin world play; release only its own startup registrations explicitly.
        Subsystem->ControlMappingsRebuiltDelegate.RemoveAll(Controls);
        if (Controls->MappingContext) {
            Subsystem->RemoveMappingContext(Controls->MappingContext);
            if (auto* Settings=Subsystem->GetUserSettings()) Settings->UnregisterInputMappingContext(Controls->MappingContext);
        }
        Controls->CancelHeldInput();
    }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicControlsProfileStartup,
    "Mythic.Controls.RealLocalPlayerProfileStartup",
    EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FMythicControlsProfileStartup::RunTest(const FString&) {
    auto* Policy=GetMutableDefault<UEnhancedInputDeveloperSettings>();
    if (!TestTrue(TEXT("user settings enabled by actual project policy"),Policy->bEnableUserSettings)) return false;
    const FString FixtureSlot=TEXT("Mythic_Controls_Startup_")+FGuid::NewGuid().ToString(EGuidFormats::Digits);
    TGuardValue<FString> SlotGuard(Policy->InputSettingsSaveSlotName,FixtureSlot);
    // No SaveSettings/AsyncSaveSettings call occurs. The unique nonexistent slot prevents personal-profile reads.
    TestFalse(TEXT("isolated startup slot starts absent"),UGameplayStatics::DoesSaveGameExist(FixtureSlot,0));
    auto* Game=NewObject<UGameInstance>(GEngine); Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    auto* World=Game->GetWorld();
    auto* Context=Game->GetWorldContext();
    if (!TestNotNull(TEXT("owned standalone world context"),Context)
        || !TestTrue(TEXT("context belongs to this fixture world"),Context->World()==World)
        || !TestNull(TEXT("fixture has no borrowed viewport"),Context->GameViewport.Get())
        || !TestTrue(TEXT("automation Slate application exists"),FSlateApplication::IsInitialized())) return false;
    // LocalPlayer resolves both world and game instance through ViewportClient, even before SetPlayer.
    // Bind an actual viewport client to this owned context; never replace GEngine->GameViewport.
    TStrongObjectPtr<UGameViewportClient> Viewport(NewObject<UGameViewportClient>(GEngine));
    Viewport->Init(*Context,Game,false);
    Context->GameViewport=Viewport.Get();
    // DestroyOwnedAbilityTestWorld owns context teardown: SetCurrentWorld(nullptr) clears Init's world ref.
    if (!TestTrue(TEXT("viewport resolves the owned world"),Viewport->GetWorld()==World)
        || !TestTrue(TEXT("viewport resolves the owned game instance"),Viewport->GetGameInstance()==Game)
        || !TestTrue(TEXT("game instance resolves its own viewport"),Game->GetGameViewportClient()==Viewport.Get())) return false;
    auto* Local=NewObject<ULocalPlayer>(GEngine);
    const int32 Index=Game->AddLocalPlayer(Local,FPlatformUserId::CreateFromInternalId(0));
    if (!TestEqual(TEXT("owned local player registered"),Index,0)) return false;
    ON_SCOPE_EXIT { Game->RemoveLocalPlayer(Local); };
    if (!TestTrue(TEXT("local player has a valid world before input startup"),Local->GetWorld()==World)
        || !TestTrue(TEXT("local player has its owned game instance"),Local->GetGameInstance()==Game)) return false;
    auto* Subsystem=Local->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>();
    if (!TestNotNull(TEXT("actual local subsystem collection"),Subsystem)) return false;
    TestNull(TEXT("no settings before player input startup"),Subsystem->GetUserSettings());
    // Register spawned controllers through their real component initialization lifecycle.
    World->InitializeActorsForPlay(FURL());
    if (!TestTrue(TEXT("owned world actors initialized"),World->AreActorsInitialized())) return false;
    auto* PC=World->SpawnActor<AMythicPlayerController>();
    if (!TestNotNull(TEXT("real production controller"),PC)) return false;
    auto* Controls=PC->FindComponentByClass<UMythicControlsComponent>();
    if (!TestNotNull(TEXT("real production controls"),Controls)) return false;
    ON_SCOPE_EXIT { FMythicControlsProfileStartupTestAccess::Cleanup(Controls,Subsystem); };
    // Exercise the early pending path, then the exact SetPlayer -> SetupInputComponent -> ReceivedPlayer order.
    Controls->InitializeLocalInput();
    TestFalse(TEXT("early call cannot permanently cache unavailable input/settings"),FMythicControlsProfileStartupTestAccess::Initialized(Controls));
    PC->SetPlayer(Local);
    if (!TestTrue(TEXT("local player resolves its registered controller"),Local->GetPlayerController(World)==PC)) return false;
    auto* Settings=Subsystem->GetUserSettings();
    if (!TestNotNull(TEXT("real engine settings initialized"),Settings)) return false;
    auto* Profile=Settings->GetActiveKeyProfile();
    if (!TestNotNull(TEXT("active engine profile"),Profile)) return false;
    TestTrue(TEXT("router retains the same actual engine settings object"),FMythicControlsProfileStartupTestAccess::Settings(Controls)==Settings);
    TestTrue(TEXT("startup completes only after profile readiness"),FMythicControlsProfileStartupTestAccess::Initialized(Controls));
    for (const auto& Binding:GetDefault<UMythicControlsSettings>()->Bindings) for (bool bGamepad:{false,true}) {
        const FKey Key=bGamepad?Binding.Gamepad:Binding.Keyboard; if (!Key.IsValid()) continue;
        const FName Name=UMythicControlsSettings::MappingName(Binding.Control,bGamepad);
        const auto* Row=Profile->FindKeyMappingRow(Name);
        if (!TestNotNull(*FString::Printf(TEXT("real registered row %s"),*Name.ToString()),Row)) return false;
        int32 FirstCount=0;
        for (const auto& Mapping:Row->Mappings) if (Mapping.GetSlot()==EPlayerMappableKeySlot::First) {
            ++FirstCount; TestEqual(TEXT("new profile contains actual authored key"),Mapping.GetCurrentKey(),Key);
        }
        TestEqual(TEXT("one first-slot mapping per control/device"),FirstCount,1);
    }
    const auto *Catalog = GetDefault<UMythicControlsSettings>();
    if (!TestNotNull(TEXT("Navigation context is available"), Catalog->MovementContext.LoadSynchronous())) return false;
    using C = EMythicControl;
    for (C Move : {C::MoveForward, C::MoveBackward, C::MoveLeft, C::MoveRight}) {
        TestTrue(TEXT("The gamepad follows the actual stick axis"),
            Catalog->GetStickDirection(Move, Settings->GetActiveKeyProfileId()).IsGamepadKey());
        TestFalse(TEXT("There is no assignable gamepad cell for an axis"), Catalog->CanAssign(Move, true));
    }
    C Swap;
    for (bool Pad : {true, false}) {
        TestFalse(TEXT("The settings route cannot be cleared"), Controls->ReviewBinding(C::SystemMenu, Pad, EKeys::Invalid, Swap).IsEmpty());
    }
    TestFalse(TEXT("Gear opens the other pages on a controller"),
        Controls->ReviewBinding(C::CharacterMenu, true, EKeys::Invalid, Swap).IsEmpty());
    TestTrue(TEXT("The Gear button can still move"),
        Controls->ReviewBinding(C::CharacterMenu, true, Controls->GetEffectiveKey(C::Jump, true), Swap).IsEmpty()
        && Swap == C::Jump);
    TestFalse(TEXT("Keep Road reachable even with no keyboard"),
        Controls->ReviewBinding(C::Inspect, true, EKeys::Invalid, Swap).IsEmpty());
    TestTrue(TEXT("A keyboard player can clear Inspect without losing travel controls"),
        Controls->ReviewBinding(C::Inspect, false, EKeys::Invalid, Swap).IsEmpty());
    TestTrue(TEXT("Two distinct keyboard actions can be traded"), Controls->ReviewBinding(C::Interact, false,
        Controls->GetEffectiveKey(C::MoveForward, false), Swap).IsEmpty() && Swap == C::MoveForward);
    for (C Action : {C::Jump, C::Dash, C::Secondary, C::SkillQ, C::SkillE, C::SkillR, C::SkillT}) {
        TestTrue(TEXT("Interact can trade places with any direct action"),
            Controls->ReviewBinding(Action, true, Controls->GetEffectiveKey(C::Interact, true), Swap).IsEmpty()
            && Swap == C::Interact);
    }
    const int32 RowCount=Profile->GetPlayerMappingRows().Num();
    FMapPlayerKeyArgs Args; Args.MappingName=UMythicControlsSettings::MappingName(EMythicControl::MoveForward,false);
    Args.ProfileIdString=Settings->GetActiveKeyProfileId(); Args.Slot=EPlayerMappableKeySlot::First;
    Args.NewKey=EKeys::Up; Args.bCreateMatchingSlotIfNeeded=false;
    FGameplayTagContainer Errors; Settings->MapPlayerKey(Args,Errors);
    TestTrue(TEXT("real registered row accepts an in-memory remap"),Errors.IsEmpty());
    Subsystem->ControlMappingsRebuiltThisFrame();
    TestEqual(TEXT("router consumes the actual active profile remap"),Controls->GetEffectiveKey(EMythicControl::MoveForward,false),EKeys::Up);
    Local->ReceivedPlayerController(PC); Controls->InitializeLocalInput();
    TestTrue(TEXT("later engine notification retains the same settings object"),Subsystem->GetUserSettings()==Settings);
    TestEqual(TEXT("repeat startup does not duplicate profile rows"),Profile->GetPlayerMappingRows().Num(),RowCount);
    TestEqual(TEXT("repeat startup preserves the customized key"),Controls->GetEffectiveKey(EMythicControl::MoveForward,false),EKeys::Up);

    const UInputAction *Interact = Controls->GetInputAction(EMythicControl::Interact);
    if (!TestNotNull(TEXT("the CommonUI Interact action is available"), Interact)) {
        return false;
    }
    TestEqual(TEXT("Interact uses the authored action asset"),
              Interact, static_cast<const UInputAction *>(GetDefault<UMythicControlsSettings>()->InteractAction.LoadSynchronous()));
    Args.MappingName = UMythicControlsSettings::MappingName(EMythicControl::Interact, false);
    Args.NewKey = EKeys::F11;
    Errors.Reset();
    Settings->MapPlayerKey(Args, Errors);
    TestTrue(TEXT("the same Interact profile row accepts a keyboard remap"), Errors.IsEmpty());
    FModifyContextOptions ImmediateRebuild;
    ImmediateRebuild.bForceImmediately = true;
    Subsystem->RequestRebuildControlMappings(ImmediateRebuild);
    const TArray<FKey> InteractKeys = Subsystem->QueryKeysMappedToAction(Interact);
    TestTrue(TEXT("the stock action resolves the remapped keyboard key"),
             InteractKeys.Contains(EKeys::F11) && !InteractKeys.Contains(EKeys::F));
    TestTrue(TEXT("remapping the keyboard preserves the gamepad binding"),
             InteractKeys.Contains(EKeys::Gamepad_DPad_Left));

    const UInputAction *Back = ICommonInputModule::GetSettings().GetEnhancedInputBackAction();
    const UInputMappingContext *Navigation = LoadObject<UInputMappingContext>(nullptr,
        TEXT("/Game/Mythic/Player/Input/Actions/UI/IMC_UI_Navigation.IMC_UI_Navigation"));
    if (!TestNotNull(TEXT("CommonUI has a default Back action"), Back)
        || !TestNotNull(TEXT("The default navigation context is available"), Navigation)) {
        return false;
    }
    Subsystem->AddMappingContext(Navigation, 0, ImmediateRebuild);
    const TArray<FKey> BackKeys = Subsystem->QueryKeysMappedToAction(Back);
    TestTrue(TEXT("The gameplay menu control leaves Escape available to CommonUI"), BackKeys.Contains(EKeys::Escape));
    TestTrue(TEXT("The gameplay dash control leaves controller Back available to CommonUI"),
        BackKeys.Contains(EKeys::Gamepad_FaceButton_Right));

    Args.NewKey = EKeys::Invalid;
    Errors.Reset();
    Settings->MapPlayerKey(Args, Errors);
    Subsystem->ControlMappingsRebuiltThisFrame();
    TestTrue(TEXT("Clearing an action leaves an assignable slot"), Errors.IsEmpty() && Catalog->CanAssign(C::Interact, false)
        && !Controls->GetEffectiveKey(C::Interact, false).IsValid());
    TestFalse(TEXT("An empty slot cannot trade away someone else's key"),
        Controls->ReviewBinding(C::Interact, false, Controls->GetEffectiveKey(C::MoveForward, false), Swap).IsEmpty());
    TestTrue(TEXT("The cleared slot accepts a free key"),
        Controls->ReviewBinding(C::Interact, false, EKeys::F11, Swap).IsEmpty() && Swap == C::Count);
    Args.MappingName = UMythicControlsSettings::MappingName(C::SkillQ, true);
    Settings->MapPlayerKey(Args, Errors);
    Subsystem->ControlMappingsRebuiltThisFrame();
    TestTrue(TEXT("Clearing LB leaves the other three skills independent"),
        Errors.IsEmpty() && !Controls->GetEffectiveKey(C::SkillQ, true).IsValid()
        && Controls->GetEffectiveKey(C::SkillE, true) == EKeys::Gamepad_RightShoulder
        && Controls->GetEffectiveKey(C::SkillR, true) == EKeys::Gamepad_FaceButton_Left
        && Controls->GetEffectiveKey(C::SkillT, true) == EKeys::Gamepad_FaceButton_Top);
    TestTrue(TEXT("A single free button restores the ability"),
        Controls->ReviewBinding(C::SkillQ, true, EKeys::Gamepad_LeftShoulder, Swap).IsEmpty() && Swap == C::Count);

    const FKey Gear = Controls->GetEffectiveKey(C::CharacterMenu, true);
    Args.MappingName = UMythicControlsSettings::MappingName(C::CharacterMenu, true);
    Args.NewKey = EKeys::Invalid;
    Errors.Reset();
    Settings->MapPlayerKey(Args, Errors);
    Subsystem->ControlMappingsRebuiltThisFrame();
    TestTrue(TEXT("A profile saved without Gear can still assign it"),
        Errors.IsEmpty() && !Controls->GetEffectiveKey(C::CharacterMenu, true).IsValid()
        && Catalog->CanAssign(C::CharacterMenu, true)
        && Controls->ReviewBinding(C::CharacterMenu, true, Gear, Swap).IsEmpty() && Swap == C::Count);
    Settings->ResetAllPlayerKeysInRow(Args, Errors);
    Subsystem->ControlMappingsRebuiltThisFrame();
    TestTrue(TEXT("Restoring Gear alone keeps the other edits"),
        Errors.IsEmpty() && Controls->GetEffectiveKey(C::CharacterMenu, true) == Gear
        && !Controls->GetEffectiveKey(C::SkillQ, true).IsValid()
        && Controls->GetEffectiveKey(C::MoveForward, false) == EKeys::Up);
    TestFalse(TEXT("no personal or fixture save was issued"),UGameplayStatics::DoesSaveGameExist(FixtureSlot,0));
    return true;
}
#endif
