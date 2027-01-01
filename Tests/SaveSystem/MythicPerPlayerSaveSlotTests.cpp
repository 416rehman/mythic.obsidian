
#include "Misc/AutomationTest.h"
#include "Character/Appearance/MythicAppearanceCatalog.h"
#include "Misc/ScopeExit.h"
#include "Engine/GameInstance.h"
#include "GameFramework/OnlineReplStructs.h"
#include "OnlineSubsystemNames.h"
#include "OnlineSubsystemTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Subsystem/SaveSystem/MythicSaveGame.h"
#include "Tests/SaveSystem/MythicSlotFrameFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicPerPlayerSaveSlotTest,
    "Mythic.SaveSystem.PerPlayerSlot",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPerPlayerSaveSlotTest::RunTest(const FString &Parameters) {
    const FString SlotA = UMythicSaveGameSubsystem::ResolveAccountCharacterSlot(TEXT("accountA"));
    const FString SlotB = UMythicSaveGameSubsystem::ResolveAccountCharacterSlot(TEXT("accountB"));
    TestNotEqual(TEXT("two different accounts resolve to two different slots"), SlotA, SlotB);

    TestEqual(TEXT("the same account is stable across calls"),
              UMythicSaveGameSubsystem::ResolveAccountCharacterSlot(TEXT("accountA")), SlotA);

    // EOS ids join two account ids with a bar, which no save file name may hold.
    TestFalse(TEXT("an EOS-style id resolves to a slot that is a valid file name"),
              UMythicSaveGameSubsystem::ResolveAccountCharacterSlot(TEXT("0002a1b2|0003c4d5")).Contains(TEXT("|")));

    const auto Local = [](const TCHAR *Id, FName Service, int32 Index) {
        const FUniqueNetIdRef User = FUniqueNetIdString::Create(FString(Id), Service);
        return UMythicSaveGameSubsystem::ResolveLocalProfile(FUniqueNetIdRepl(User), Index);
    };
    const FString Offline = UMythicSaveGameSubsystem::ResolveLocalProfile({}, 0);
    TestFalse(TEXT("The first offline player has a profile"), Offline.IsEmpty());
    TestEqual(TEXT("A LAN id keeps the offline roster"), Local(TEXT("first"), NULL_SUBSYSTEM, 0), Offline);
    TestEqual(TEXT("Restarting the LAN service keeps that roster"), Local(TEXT("later"), NULL_SUBSYSTEM, 0), Offline);
    TestNotEqual(TEXT("A second local player has a separate roster"), Local(TEXT("first"), NULL_SUBSYSTEM, 1), Offline);
    TestTrue(TEXT("No roster without a local player or account"), Local(TEXT("later"), NULL_SUBSYSTEM, INDEX_NONE).IsEmpty());
    TestEqual(TEXT("An account keeps its own roster"), Local(TEXT("accountA"), TEXT("TestAccount"), 1), SlotA);
    TestNotEqual(TEXT("Changing accounts does not adopt the offline roster"), SlotA, Offline);

    const FString FirstGuest = UMythicSaveGameSubsystem::ResolveGuestCharacterSlot(FGuid::NewGuid());
    TestNotEqual(TEXT("two guest profiles have different slots"), FirstGuest,
                 UMythicSaveGameSubsystem::ResolveGuestCharacterSlot(FGuid::NewGuid()));
    TestTrue(TEXT("no profile cannot open a slot"), UMythicSaveGameSubsystem::ResolveGuestCharacterSlot({}).IsEmpty());
    TestNotEqual(TEXT("a guest never lands on an account's slot"), FirstGuest, SlotA);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCreateNewCharacterStubTest,
    "Mythic.SaveSystem.CreateNewCharacterStub",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCreateNewCharacterStubTest::RunTest(const FString &Parameters) {
    const FString ExplicitID = TEXT("AutomationStubCharacter");
    const FString DisplayName = TEXT("StubHero");

    if (UGameplayStatics::DoesSaveGameExist(ExplicitID, 0)) {
        UGameplayStatics::DeleteGameInSlot(ExplicitID, 0);
    }

    // The subsystem's ClassWithin is GameInstance, so a bare transient-package outer trips an ensure.
    UGameInstance *OuterGI = NewObject<UGameInstance>(GetTransientPackage());
    UMythicSaveGameSubsystem *SaveSys = NewObject<UMythicSaveGameSubsystem>(OuterGI);
    if (!TestNotNull(TEXT("subsystem instance"), SaveSys)) {
        return false;
    }

    const FString ReturnedID = SaveSys->CreateNewCharacter(DisplayName, TEXT(""), false, ExplicitID);
    TestEqual(TEXT("explicit id is returned unchanged"), ReturnedID, ExplicitID);
    TestTrue(TEXT("stub save exists on disk"), UGameplayStatics::DoesSaveGameExist(ReturnedID, 0));

    UMythicSaveGame *Loaded = FMythicSlotFrameFixture::Read(ReturnedID);
    if (TestNotNull(TEXT("stub save loads back"), Loaded)) {
        TArray<uint8> Bytes;
        if (!TestTrue(TEXT("the new slot has a complete frame"),
                      UGameplayStatics::LoadDataFromSlot(Bytes, ReturnedID, 0) && !Bytes.IsEmpty())) return false;
        Bytes.Last() ^= 1;
        TestNull(TEXT("damaging the integrity check rejects the slot"), UMythicSaveGame::ReadFrame(Bytes));

        TestEqual(TEXT("display name round-trips as the character name"), Loaded->CharacterData.CharacterName, DisplayName);
        TestEqual(TEXT("stub is stamped with the current save version"),
                  Loaded->CharacterData.DataVersion, static_cast<int32>(CurrentCharacterSaveVersion));

        FString ValidationError;
        TestTrue(TEXT("stub passes character data validation"),
                 UMythicSaveGameSubsystem::ValidateCharacterData(Loaded->CharacterData, ValidationError));
    }

    bool bListed = false;
    for (const FMythicCharacterMetadata &Meta : SaveSys->GetCharacterList()) {
        if (Meta.CharacterID == ReturnedID) {
            bListed = true;
            TestEqual(TEXT("manifest keeps the display name"), Meta.DisplayName, DisplayName);
        }
    }
    TestTrue(TEXT("manifest lists the new character"), bListed);

    TestTrue(TEXT("delete reports success"), SaveSys->DeleteCharacter(ReturnedID));
    TestFalse(TEXT("save file is gone after delete"), UGameplayStatics::DoesSaveGameExist(ReturnedID, 0));

    bool bStillListed = false;
    for (const FMythicCharacterMetadata &Meta : SaveSys->GetCharacterList()) {
        if (Meta.CharacterID == ReturnedID) {
            bStillListed = true;
        }
    }
    TestFalse(TEXT("manifest entry is gone after delete"), bStillListed);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicFirstVisitTest, "Mythic.Arch.UI.FirstVisit",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMythicFirstVisitTest::RunTest(const FString &) {
    const auto *Catalog = UMythicAppearanceCatalog::Get();
    if (!TestNotNull(TEXT("the appearance catalogue is ready"), Catalog)) return false;
    auto *Saves = NewObject<UMythicSaveGameSubsystem>(NewObject<UGameInstance>());
    const FString Slot = UMythicSaveGameSubsystem::ResolveGuestCharacterSlot(FGuid::NewGuid());
    if (!TestFalse(TEXT("the test visit has its own slot"), UGameplayStatics::DoesSaveGameExist(Slot, 0))) return false;
    ON_SCOPE_EXIT {
        if (UGameplayStatics::DoesSaveGameExist(Slot, 0)) Saves->DeleteCharacter(Slot);
    };

    FText Error;
    FMythicFirstVisit Visit;
    Visit.DisplayName = TEXT("  ");
    Visit.Look = Catalog->DefaultRecipe;
    TestFalse(TEXT("the host refuses a blank name"), Saves->CreateVisitor(Slot, Visit, Error));
    Visit.DisplayName = TEXT("  Maia Vale  ");
    Visit.Look.Head = TEXT("MissingFirstVisitHead");
    TestFalse(TEXT("the host refuses an invalid look"), Saves->CreateVisitor(Slot, Visit, Error));
    TestFalse(TEXT("no partial character was created"), UGameplayStatics::DoesSaveGameExist(Slot, 0));

    Visit.Look = Catalog->DefaultRecipe;
    Visit.Look.Hair = Visit.Look.Hair == TEXT("Bald") ? TEXT("Adventurer") : TEXT("Bald");
    if (!TestTrue(TEXT("the server wrote the first visit"), Saves->CreateVisitor(Slot, Visit, Error))) return false;
    TestTrue(TEXT("an earlier refusal is cleared"), Error.IsEmpty());
    const auto SavedLook = Visit.Look;
    Visit.DisplayName = TEXT("Other");
    Visit.Look = Catalog->DefaultRecipe;
    TestFalse(TEXT("a returning guest cannot replace the host's character"), Saves->CreateVisitor(Slot, Visit, Error));
    const auto *Loaded = FMythicSlotFrameFixture::Read(Slot);
    if (!TestNotNull(TEXT("the host can read the visit"), Loaded)) return false;
    const auto &Character = Loaded->CharacterData;
    TestEqual(TEXT("the slot came from the server"), Character.CharacterID, Slot);
    TestEqual(TEXT("the first name survived"), Character.CharacterName, FString(TEXT("Maia Vale")));
    TestTrue(TEXT("the original look survived"), Character.bHasAppearanceRecipe && Character.AppearanceRecipe == SavedLook);
    TestTrue(TEXT("the host still supplies starting gear"), Character.bStartingLoadoutPending);
    return true;
}
