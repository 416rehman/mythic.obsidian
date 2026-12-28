#include "Misc/AutomationTest.h"
#include "Input/MythicControlsComponent.h"
#include "Input/MythicControlUserSettings.h"
#include "Input/MythicControlsSettings.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "PlayerMappableKeySettings.h"
#include "Engine/LocalPlayer.h"
#include "Engine/Engine.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicControlsDefaultContracts,"Mythic.Controls.DefaultContracts",EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FMythicControlsDefaultContracts::RunTest(const FString&) {
    const auto& Bindings=GetDefault<UMythicControlsSettings>()->Bindings;
    const auto Resolve=[&](FKey Key,bool Layer){return UMythicControlsComponent::ResolvePress(Bindings,Key,Layer);};
    TestEqual(TEXT("RT primary without modifier"),Resolve(EKeys::Gamepad_RightTrigger,false),EMythicControl::Primary);
    TestEqual(TEXT("LB RT ability Q"),Resolve(EKeys::Gamepad_RightTrigger,true),EMythicControl::SkillQ);
    TestEqual(TEXT("LB X ability R owns interaction key"),Resolve(EKeys::Gamepad_FaceButton_Left,true),EMythicControl::SkillR);
    TestEqual(TEXT("X interacts without modifier"),Resolve(EKeys::Gamepad_FaceButton_Left,false),EMythicControl::Interact);
    TestEqual(TEXT("LB A still jumps"),Resolve(EKeys::Gamepad_FaceButton_Bottom,true),EMythicControl::Jump);
    TestEqual(TEXT("LB B still dashes"),Resolve(EKeys::Gamepad_FaceButton_Right,true),EMythicControl::Dash);
    TestEqual(TEXT("LB LT still secondary"),Resolve(EKeys::Gamepad_LeftTrigger,true),EMythicControl::Secondary);
    TestEqual(TEXT("R is slot three, no reload"),Resolve(EKeys::R,false),EMythicControl::SkillR);
    TestEqual(TEXT("T is slot four"),Resolve(EKeys::T,false),EMythicControl::SkillT);
    TestEqual(TEXT("Shift only dashes"),Resolve(EKeys::LeftShift,false),EMythicControl::Dash);
    TestEqual(TEXT("Z selects healing"),Resolve(EKeys::Z,false),EMythicControl::Heal);
    TestEqual(TEXT("DPad up retains healing"),Resolve(EKeys::Gamepad_DPad_Up,true),EMythicControl::Heal);
    for (bool Layer : {false,true}) {
        TestEqual(TEXT("4 has no utility action"),Resolve(EKeys::Four,Layer),EMythicControl::Count);
        TestEqual(TEXT("H calls the mount"),Resolve(EKeys::H,Layer),EMythicControl::Whistle);
        TestEqual(TEXT("DPad down calls the mount"),Resolve(EKeys::Gamepad_DPad_Down,Layer),EMythicControl::Whistle);
    }
    auto LegacyBindings=Bindings;
    FMythicControlBinding Retired; Retired.Control=EMythicControl::Utility; Retired.Keyboard=EKeys::H;
    Retired.Gamepad=EKeys::Gamepad_DPad_Down; LegacyBindings.Insert(Retired,0);
    TestEqual(TEXT("old configured utility row cannot revive on a remapped key"),
        UMythicControlsComponent::ResolvePress(LegacyBindings,EKeys::H,false),EMythicControl::Whistle);
    TestFalse(TEXT("retired utility is not a wheel"),UMythicControlsComponent::IsWheel(EMythicControl::Utility));
    TestEqual(TEXT("serialized enum slot remains reserved"),static_cast<uint8>(EMythicControl::Utility),uint8(16));
    TestEqual(TEXT("V has no heavy action"),Resolve(EKeys::V,false),EMythicControl::Count);
    TestEqual(TEXT("L3 has no sprint or zoom"),Resolve(EKeys::Gamepad_LeftThumbstick,false),EMythicControl::Count);
    TestEqual(TEXT("Alt inspects"), Resolve(EKeys::LeftAlt, false), EMythicControl::Inspect);
    TestEqual(TEXT("Y inspects"), Resolve(EKeys::Gamepad_FaceButton_Top, false), EMythicControl::Inspect);
    TestEqual(TEXT("LB Y is still a skill"), Resolve(EKeys::Gamepad_FaceButton_Top, true), EMythicControl::SkillT);
    TestEqual(TEXT("RB shows HUD details"), Resolve(EKeys::Gamepad_RightShoulder, false), EMythicControl::ShowHUD);
    TestEqual(TEXT("LB RB is still a skill"), Resolve(EKeys::Gamepad_RightShoulder, true), EMythicControl::SkillE);
    TestEqual(TEXT("LB L3 changes perspective"), Resolve(EKeys::Gamepad_LeftThumbstick, true), EMythicControl::CameraMode);
    TestTrue(TEXT("camera legend includes modifier"), UMythicControlsSettings::UsesModifier(EMythicControl::CameraMode));
    TestFalse(TEXT("Inspect legend has no modifier"), UMythicControlsSettings::UsesModifier(EMythicControl::Inspect));
    TestEqual(TEXT("B shows HUD details"), Resolve(EKeys::B, false), EMythicControl::ShowHUD);
    TestEqual(TEXT("M opens the map"), Resolve(EKeys::M, false), EMythicControl::WorldMap);
    TestEqual(TEXT("J opens the journal"), Resolve(EKeys::J, false), EMythicControl::Journal);
    TestEqual(TEXT("invalid key never triggers an unauthored cell"),Resolve(EKeys::Invalid,true),EMythicControl::Count);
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
    TestTrue(TEXT("mapping metadata configured"),MythicControlMapping::Configure(Mapping,Context,UMythicControlsSettings::MappingName(EMythicControl::AbilityLayer,true),FText::GetEmpty()));
    TestTrue(TEXT("registered authored modifier"),Settings->RegisterInputMappingContext(Context));
    FMapPlayerKeyArgs Args; Args.MappingName=Mapping.GetMappingName(); Args.ProfileIdString=Settings->GetActiveKeyProfileId(); Args.Slot=EPlayerMappableKeySlot::First; Args.NewKey=EKeys::Invalid; Args.bCreateMatchingSlotIfNeeded=false;
    FGameplayTagContainer Failures; Settings->MapPlayerKey(Args,Failures);
    TestTrue(TEXT("clear accepted"),Failures.IsEmpty());
    TArray<FKey> Keys; Profile->GetPlayerMappedKeysForRebuildControlMappings(Mapping,Keys);
    TestEqual(TEXT("rebuild receives one explicit sentinel"),Keys.Num(),1);
    TestTrue(TEXT("cleared gamepad key does not resurrect LB"),Keys.Num()==1 && !Keys[0].IsValid());
    Settings->ResetAllPlayerKeysInRow(Args,Failures); Keys.Reset(); Profile->GetPlayerMappedKeysForRebuildControlMappings(Mapping,Keys);
    TestTrue(TEXT("reset restores authored LB"),Keys.Num()==1 && Keys[0]==EKeys::Gamepad_LeftShoulder);
    auto& RetiredMapping=Context->MapKey(Action,EKeys::Four);
    MythicControlMapping::Configure(RetiredMapping,Context,
        UMythicControlsSettings::MappingName(EMythicControl::Utility,false),FText::GetEmpty());
    Keys.Reset(); Profile->GetPlayerMappedKeysForRebuildControlMappings(RetiredMapping,Keys);
    TestTrue(TEXT("retired mapping suppresses even an old context's authored default"),Keys.Num()==1 && !Keys[0].IsValid());
    return true;
}
#endif
