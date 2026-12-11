// Appearance fields in the character save: what reaches the checksum and what persists.
#include "Misc/AutomationTest.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Subsystem/SaveSystem/MythicSaveGame.h"
#include "Kismet/GameplayStatics.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "Misc/SecureHash.h"

namespace AppearanceChecksumProbe {
static TArray<uint8> SerializeForChecksum(UMythicSaveGame* Save) {
    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes); // Match production: nonpersistent, normal tagged delta.
    FObjectAndNameAsStringProxyArchive Archive(Writer,false);
    Save->Serialize(Archive);
    return Bytes;
}
static FString Digest(const TArray<uint8>& Bytes) {
    FSHAHash Hash;
    FSHA1::HashBuffer(Bytes.GetData(),Bytes.Num(),Hash.Hash);
    return Hash.ToString();
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicAppearanceSaveChecksum,
    "Mythic.Character.Appearance.SaveChecksum",
    EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FMythicAppearanceSaveChecksum::RunTest(const FString&) {
    using namespace AppearanceChecksumProbe;
    auto* Save=NewObject<UMythicSaveGame>();
    Save->CharacterData.DataVersion=CurrentCharacterSaveVersion;
    Save->CharacterData.CharacterID=TEXT("AppearanceChecksumFixture");
    Save->CharacterData.CharacterName=TEXT("Nondefault parent struct");
    Save->CharacterData.Inventories.AddDefaulted();
    Save->CharacterData.Inventories[0].StableContainerId=TEXT("FixtureInventory");
    Save->DataChecksum.Reset();
    const auto DefaultBytes=SerializeForChecksum(Save);

    // In-flight evidence must not enter either checksum or persistent payload.
    auto& Stamp=Save->CharacterData.AppearanceStamp;
    Stamp.Route=TEXT("FixtureRoute"); Stamp.Session=FGuid::NewGuid(); Stamp.Revision=9;
    Stamp.Recipe.Frame=TEXT("Female");
    FMythicAppearanceItemStamp Item; Item.ItemGuid=FGuid::NewGuid(); Item.Revision=4;
    Stamp.Items.Add(Item); Save->CharacterData.Inventories[0].AppearanceStamps.Add(Item);
    TestTrue(TEXT("native capture stamps do not alter checksum bytes"),
        DefaultBytes==SerializeForChecksum(Save));

    Save->CharacterData.bHasAppearanceRecipe=true;
    Save->CharacterData.AppearanceRecipe.Frame=TEXT("Female");
    Save->CharacterData.AppearanceRecipe.Head=TEXT("Adventurer");
    Save->CharacterData.AppearanceRecipe.Hair=TEXT("Bald");
    Save->DataChecksum=Digest(SerializeForChecksum(Save));
    const FString ExpectedChecksum=Save->DataChecksum;
    TArray<uint8> DiskBytes;
    if (!TestTrue(TEXT("real persistent save archive"),UGameplayStatics::SaveGameToMemory(Save,DiskBytes))) return false;
    auto* Loaded=Cast<UMythicSaveGame>(UGameplayStatics::LoadGameFromMemory(DiskBytes));
    if (!TestNotNull(TEXT("persistent archive rehydrates correct class"),Loaded)) return false;
    TestEqual(TEXT("stored checksum preserved"),Loaded->DataChecksum,ExpectedChecksum);
    Loaded->DataChecksum.Reset();
    TestEqual(TEXT("persistent roundtrip matches production checksum"),Digest(SerializeForChecksum(Loaded)),ExpectedChecksum);
    TestTrue(TEXT("personal recipe presence survives"),Loaded->CharacterData.bHasAppearanceRecipe);
    TestTrue(TEXT("complete nondefault recipe survives"),Loaded->CharacterData.AppearanceRecipe==Save->CharacterData.AppearanceRecipe);
    TestFalse(TEXT("native session stamp is not persisted"),Loaded->CharacterData.AppearanceStamp.Session.IsValid());
    TestTrue(TEXT("native item coverage stamps are not persisted"),Loaded->CharacterData.Inventories[0].AppearanceStamps.IsEmpty());
    TestTrue(TEXT("source in-flight stamp remains available"),Save->CharacterData.AppearanceStamp.Session==Stamp.Session && Stamp.Items.Num()==1);
    return true;
}

#endif
