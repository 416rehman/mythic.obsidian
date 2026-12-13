#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Player/MythicPlayerState.h"
#include "Settings/MythicClockSettings.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicClockSleepAuthorityContract, "Mythic.Arch.Clock.SleepAuthority",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicClockSleepAuthorityContract::RunTest(const FString &) {
    auto *Player = AMythicPlayerState::StaticClass();
    const auto *Sleep = Player->FindFunctionByName(GET_FUNCTION_NAME_CHECKED(AMythicPlayerState, ServerSleepUntil));
    const auto *Wake = Player->FindFunctionByName(GET_FUNCTION_NAME_CHECKED(AMythicPlayerState, ServerWakeUp));
    if (!TestNotNull(TEXT("the player can request a wake hour"), Sleep)
        || !TestNotNull(TEXT("the player can get up"), Wake)) return false;
    for (const UFunction *Request : {Sleep, Wake}) {
        TestTrue(TEXT("the owning player sends only to the authority"),
            Request->HasAllFunctionFlags(FUNC_Net | FUNC_NetServer | FUNC_NetReliable)
            && !Request->HasAnyFunctionFlags(FUNC_NetMulticast | FUNC_NetClient));
    }
    TestTrue(TEXT("a wake hour is the entire request and waking needs no payload"),
        Sleep->NumParms == 1 && Wake->NumParms == 0);
    for (TFieldIterator<FProperty> It(Sleep); It; ++It) {
        if (It->HasAnyPropertyFlags(CPF_Parm)) {
            TestTrue(TEXT("sleep transmits a calendar hour without an epoch or player identifier"),
                CastField<FIntProperty>(*It) != nullptr && !It->HasAnyPropertyFlags(CPF_OutParm | CPF_ReturnParm));
        }
    }
    const auto *Clock = GetDefault<UMythicClockSettings>();
    const auto *Settle = FindFProperty<FDoubleProperty>(Clock->GetClass(),
        GET_MEMBER_NAME_CHECKED(UMythicClockSettings, SleepSettleSeconds));
    return TestTrue(TEXT("the Clock owns a designer-editable, nonnegative settle window"),
        Settle && Settle->HasAllPropertyFlags(CPF_Config | CPF_Edit)
        && FMath::IsFinite(Clock->SleepSettleSeconds) && Clock->SleepSettleSeconds >= 0.);
}

#endif
