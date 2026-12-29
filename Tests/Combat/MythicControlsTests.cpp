#include "Misc/AutomationTest.h"
#include "Input/MythicControlsComponent.h"
#include "Input/MythicControlUserSettings.h"
#include "Input/MythicControlsSettings.h"
#include "UI/Controls/MythicGameplayWheel.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "PlayerMappableKeySettings.h"
#include "Engine/LocalPlayer.h"
#include "Engine/Engine.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicControlsDefaultContracts,"Mythic.Controls.DefaultContracts",EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FMythicControlsDefaultContracts::RunTest(const FString&) {
    const auto& Bindings=GetDefault<UMythicControlsSettings>()->Bindings;
    using C = EMythicControl;
    const auto Resolve = [&](FKey Key) { return UMythicControlsComponent::ResolvePress(Bindings, Key); };
    TSet<EMythicControl> Actions;
    TSet<FKey> Keys;
    for (const auto &Binding : Bindings) {
        TestFalse(TEXT("Each action appears once"), Actions.Contains(Binding.Control));
        Actions.Add(Binding.Control);
        TestFalse(TEXT("Each action has a label"), Binding.Label.IsEmpty());
        for (const bool Pad : {false, true}) {
            const FKey Key = Pad ? Binding.Gamepad : Binding.Keyboard;
            if (!Key.IsValid()) continue;
            TestEqual(TEXT("Right device"), Key.IsGamepadKey(), Pad);
            TestFalse(TEXT("A press cannot start two actions"), Keys.Contains(Key));
            Keys.Add(Key);
            TestEqual(TEXT("The advertised key reaches the action"), Resolve(Key), Binding.Control);
        }
    }
    TestEqual(TEXT("The designer supplies every action"), Actions.Num(), static_cast<int32>(C::Count));
    TestEqual(TEXT("RT strikes"), Resolve(EKeys::Gamepad_RightTrigger), C::Primary);
    TestEqual(TEXT("LT uses the other hand"), Resolve(EKeys::Gamepad_LeftTrigger), C::Secondary);
    TestEqual(TEXT("LB is the first ability"), Resolve(EKeys::Gamepad_LeftShoulder), C::SkillQ);
    TestEqual(TEXT("RB is the second ability"), Resolve(EKeys::Gamepad_RightShoulder), C::SkillE);
    TestEqual(TEXT("X is the third ability"), Resolve(EKeys::Gamepad_FaceButton_Left), C::SkillR);
    TestEqual(TEXT("Y is the fourth ability"), Resolve(EKeys::Gamepad_FaceButton_Top), C::SkillT);
    TestEqual(TEXT("A jumps"), Resolve(EKeys::Gamepad_FaceButton_Bottom), C::Jump);
    TestEqual(TEXT("B dashes"), Resolve(EKeys::Gamepad_FaceButton_Right), C::Dash);
    TestEqual(TEXT("L3 crouches"), Resolve(EKeys::Gamepad_LeftThumbstick), C::Crouch);
    TestEqual(TEXT("R3 locks"), Resolve(EKeys::Gamepad_RightThumbstick), C::LockTarget);
    TestEqual(TEXT("Left interacts"), Resolve(EKeys::Gamepad_DPad_Left), C::Interact);
    TestEqual(TEXT("Up heals"), Resolve(EKeys::Gamepad_DPad_Up), C::Heal);
    TestEqual(TEXT("Right signals"), Resolve(EKeys::Gamepad_DPad_Right), C::Ping);
    TestEqual(TEXT("Down inspects"), Resolve(EKeys::Gamepad_DPad_Down), C::Inspect);
    TestTrue(TEXT("Holding Inspect reaches Road"), UMythicControlsComponent::IsWheel(C::Inspect));
    for (const C ViaRoad : {C::CameraMode, C::Whistle, C::ShowHUD}) {
        FKey Direction;
        const auto *Mark = UMythicGameplayWheel::RoadMark(ViaRoad, &Direction);
        TestTrue(TEXT("Each Road action shows a stick direction beside the opener"), Direction.IsGamepadKey());
        TestTrue(TEXT("Road and Controls share each travel mark"), Mark && Mark->GetResourceObject());
        TestFalse(TEXT("Travel actions leave the combat buttons free"),
            GetDefault<UMythicControlsSettings>()->CanAssign(ViaRoad, true));
    }
    TestNull(TEXT("Road cannot trigger an attack"), UMythicGameplayWheel::RoadMark(C::Primary));
    TestEqual(TEXT("Alt inspects"), Resolve(EKeys::LeftAlt), C::Inspect);
    TestEqual(TEXT("H calls the mount"), Resolve(EKeys::H), C::Whistle);
    TestEqual(TEXT("B shows HUD details"), Resolve(EKeys::B), C::ShowHUD);
    TestEqual(TEXT("C cycles the camera"), Resolve(EKeys::C), C::CameraMode);
    TestEqual(TEXT("M opens the map"), Resolve(EKeys::M), C::WorldMap);
    TestEqual(TEXT("J opens the journal"), Resolve(EKeys::J), C::Journal);
    TestEqual(TEXT("R is slot three"), Resolve(EKeys::R), C::SkillR);
    TestEqual(TEXT("T is slot four"), Resolve(EKeys::T), C::SkillT);
    TestEqual(TEXT("Shift only dashes"), Resolve(EKeys::LeftShift), C::Dash);
    TestEqual(TEXT("Z selects healing"), Resolve(EKeys::Z), C::Heal);
    TestEqual(TEXT("Invalid keys cannot trigger an empty binding"), Resolve(EKeys::Invalid), C::Count);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicControlProfileClear,"Mythic.Controls.ProfileClearAndReset",EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FMythicControlProfileClear::RunTest(const FString&) {
    // Pure in-memory Enhanced Input profile. No automation write touches the user's saved bindings.
    auto* Settings=NewObject<UMythicControlUserSettings>(); auto* Local=NewObject<ULocalPlayer>(GEngine); Settings->Initialize(Local);
    auto* Profile=Cast<UMythicControlKeyProfile>(Settings->GetActiveKeyProfile());
    if (!TestNotNull(TEXT("configured profile preserves explicit unbinds"),Profile)) return false;
    auto* Context=NewObject<UInputMappingContext>(); auto* Action=NewObject<UInputAction>();
    auto& Mapping=Context->MapKey(Action,EKeys::Gamepad_LeftShoulder);
    TestTrue(TEXT("mapping metadata configured"),MythicControlMapping::Configure(Mapping,Context,UMythicControlsSettings::MappingName(EMythicControl::SkillQ,true),FText::GetEmpty()));
    TestTrue(TEXT("registered first ability"),Settings->RegisterInputMappingContext(Context));
    FMapPlayerKeyArgs Args; Args.MappingName=Mapping.GetMappingName(); Args.ProfileIdString=Settings->GetActiveKeyProfileId(); Args.Slot=EPlayerMappableKeySlot::First; Args.NewKey=EKeys::Invalid; Args.bCreateMatchingSlotIfNeeded=false;
    FGameplayTagContainer Failures; Settings->MapPlayerKey(Args,Failures);
    TestTrue(TEXT("clear accepted"),Failures.IsEmpty());
    TArray<FKey> Keys; Profile->GetPlayerMappedKeysForRebuildControlMappings(Mapping,Keys);
    TestEqual(TEXT("rebuild receives one explicit sentinel"),Keys.Num(),1);
    TestTrue(TEXT("cleared gamepad key does not resurrect LB"),Keys.Num()==1 && !Keys[0].IsValid());
    Settings->ResetAllPlayerKeysInRow(Args,Failures); Keys.Reset(); Profile->GetPlayerMappedKeysForRebuildControlMappings(Mapping,Keys);
    TestTrue(TEXT("reset restores authored LB"),Keys.Num()==1 && Keys[0]==EKeys::Gamepad_LeftShoulder);
    return true;
}
#endif
