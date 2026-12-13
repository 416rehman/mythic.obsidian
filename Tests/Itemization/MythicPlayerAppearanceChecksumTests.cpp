// Appearance fields in the character save: what reaches the checksum and what persists.
#include "Misc/AutomationTest.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Subsystem/SaveSystem/MythicSaveGame.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicAppearanceSaveChecksum,
    "Mythic.Character.Appearance.SaveChecksum",
    EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FMythicAppearanceSaveChecksum::RunTest(const FString&) {
    auto* Save=NewObject<UMythicSaveGame>();
    Save->CharacterData.DataVersion=CurrentCharacterSaveVersion;
    Save->CharacterData.CharacterID=TEXT("AppearanceChecksumFixture");
    Save->CharacterData.CharacterName=TEXT("Nondefault parent struct");
    Save->CharacterData.Inventories.AddDefaulted();
    Save->CharacterData.Inventories[0].StableContainerId=TEXT("FixtureInventory");
    TArray<uint8> DefaultBytes;
    if (!TestTrue(TEXT("original appearance snapshot"), Save->CaptureArchive(DefaultBytes))) return false;

    // In-flight evidence must not enter either checksum or persistent payload.
    auto& Stamp=Save->CharacterData.AppearanceStamp;
    Stamp.Route=TEXT("FixtureRoute"); Stamp.Session=FGuid::NewGuid(); Stamp.Revision=9;
    Stamp.Recipe.Frame=TEXT("Female");
    FMythicAppearanceItemStamp Item; Item.ItemGuid=FGuid::NewGuid(); Item.Revision=4;
    Stamp.Items.Add(Item); Save->CharacterData.Inventories[0].AppearanceStamps.Add(Item);
    TArray<uint8> Stamped;
    TestTrue(TEXT("native capture stamps do not alter checksum bytes"),
             Save->CaptureArchive(Stamped) && DefaultBytes == Stamped);

    Save->CharacterData.bHasAppearanceRecipe=true;
    Save->CharacterData.AppearanceRecipe.Frame=TEXT("Female");
    Save->CharacterData.AppearanceRecipe.Head=TEXT("Adventurer");
    Save->CharacterData.AppearanceRecipe.Hair=TEXT("Bald");
    TArray<uint8> DiskBytes;
    if (!TestTrue(TEXT("real persistent save frame"), Save->CaptureArchive(DiskBytes)
                  && UMythicSaveGame::SealFrame(DiskBytes, Save->WorldData.LivingWorldBlob))) return false;
    auto *Loaded = UMythicSaveGame::ReadFrame(DiskBytes);
    if (!TestNotNull(TEXT("persistent archive restores the right class"), Loaded)) return false;
    TArray<uint8> RoundTrip;
    TestTrue(TEXT("the loaded recipe writes the same bytes and checksum"), Loaded->CaptureArchive(RoundTrip)
             && UMythicSaveGame::SealFrame(RoundTrip, Loaded->WorldData.LivingWorldBlob)
             && RoundTrip == DiskBytes);
    TestTrue(TEXT("personal recipe presence survives"),Loaded->CharacterData.bHasAppearanceRecipe);
    TestTrue(TEXT("complete nondefault recipe survives"),Loaded->CharacterData.AppearanceRecipe==Save->CharacterData.AppearanceRecipe);
    TestFalse(TEXT("native session stamp is not persisted"),Loaded->CharacterData.AppearanceStamp.Session.IsValid());
    TestTrue(TEXT("native item coverage stamps are not persisted"),Loaded->CharacterData.Inventories[0].AppearanceStamps.IsEmpty());
    TestTrue(TEXT("source in-flight stamp remains available"),Save->CharacterData.AppearanceStamp.Session==Stamp.Session && Stamp.Items.Num()==1);
    return true;
}

#endif
