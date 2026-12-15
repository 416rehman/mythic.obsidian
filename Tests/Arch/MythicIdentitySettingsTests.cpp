#include "Misc/AutomationTest.h"
#include "World/LivingWorld/NPCGeneration/MythicPedFactory.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/ConfigCacheIni.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Settings/MythicIdentitySettings.h"
#include "Settings/MythicPopulationSettings.h"
#include "UObject/UObjectHash.h"
#include "UObject/UnrealType.h"
#include "World/LivingWorld/NPCGeneration/NPCGenerator.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicIdentitySettingsTest, "Mythic.Settings.OneSectionPerOwner.Identity",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicIdentitySettingsTest::RunTest(const FString &) {
    const auto &Identity = UMythicIdentitySettings::Get();
    UClass *Owner = Identity.GetClass();
    const FString Section = Owner->GetPathName();
    TestTrue(TEXT("Identity is a Game settings section"), Owner->ClassConfigName == NAME_Game
        && Owner->HasAnyClassFlags(CLASS_DefaultConfig) && Identity.GetCategoryName() == NAME_Game);
#if WITH_EDITOR
    TestEqual(TEXT("Identity has its designer-facing name"), Identity.GetSectionText().ToString(), FString(TEXT("Mythic Identity")));
#endif
    TestNull(TEXT("UMythicLivingWorldSettings is retired"),
        FindObject<UClass>(FTopLevelAssetPath(TEXT("/Script/Mythic.MythicLivingWorldSettings"))));
    TArray<UClass *> Sections;
    GetDerivedClasses(UDeveloperSettings::StaticClass(), Sections, true);
    for (TFieldIterator<FProperty> It(Owner); It; ++It) {
        if (It->GetOwnerStruct() != Owner) continue;
        const FString Key = It->GetName();
        FString Authored;
        TestTrue(*FString::Printf(TEXT("%s is authored in Identity"), *Key), It->HasAllPropertyFlags(CPF_Edit | CPF_Config)
            && GConfig->GetString(*Section, *Key, Authored, GGameIni) && !Authored.IsEmpty());
#if WITH_EDITOR
        TestTrue(*FString::Printf(TEXT("%s has designer guidance"), *Key), It->GetMetaData(TEXT("ToolTip")).Contains(TEXT(" ")));
#endif
        for (const UClass *Other : Sections) {
            if (Other == Owner || Other->GetOutermost() != Owner->GetOutermost() || !Other->HasAnyClassFlags(CLASS_Native)
                || Other->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists)) continue;
            FString Extra;
            TestFalse(*FString::Printf(TEXT("%s also owns %s"), *Other->GetName(), *Key),
                Other->FindPropertyByName(It->GetFName()) || GConfig->GetString(*Other->GetPathName(), *Key, Extra, GGameIni));
        }
    }

    if (!TestTrue(TEXT("generation rows fit the saved identity and name formats"), Identity.HasValidGeneration())
        || !TestTrue(TEXT("placement satisfies physical and navigation bounds"), Identity.HasValidPlacement())) return false;

    const auto &Population = UMythicPopulationSettings::Get();
    TestTrue(TEXT("Population schedules body and placement work"),
        Population.MaxBodyWorkPerTick > 0 && Population.MaxPlacementValidationsPerTick > 0);
    const FMythicPlacementParams Local;
    TestTrue(TEXT("Director and placed NPCs share the local policy"), Local.ScatterRadius == Identity.LocalScatterRadius
        && Local.NavExtent.X == Identity.NavProjectionExtent.X && Local.NavExtent.Y == Identity.NavProjectionExtent.Y
        && Local.NavExtent.Z == Identity.GroundNavExtentZ && Local.RetryBudget == Identity.SpawnRetryBudget
        && Local.bRequireReachability == Identity.bRequireReachability && Local.CapsuleRadius == Identity.PlacementCapsuleRadius
        && Local.CapsuleHalfHeight == Identity.PlacementCapsuleHalfHeight);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicIdentityGenerationTest, "Mythic.LivingWorld.Identity.AuthoredGeneration",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicIdentityGenerationTest::RunTest(const FString &) {
    const auto &Settings = UMythicIdentitySettings::Get();
    if (!TestTrue(TEXT("the shipped distributions are valid"), Settings.HasValidGeneration())) return false;
    auto *Registry = NewObject<UMythicPersistentNPCRegistry>();
    TArray<FMythicIdentityFragment> Generated;
    for (int32 Index = 0; Index < Settings.NameCultures.Num(); ++Index) {
        const auto &Culture = Settings.NameCultures[Index];
        for (int32 Start = 0; Start < Culture.Starts.Num(); ++Start) {
            auto &Person = Generated.AddDefaulted_GetRef();
            MythicTestIdentity::Edit(Person).Faction.Index = static_cast<uint8>(Index);
            const uint32 Seed = static_cast<uint32>(Start);
            if (!TestTrue(TEXT("server generation gives each NPC a distinct id"),
                MythicPedFactory::CreateGeneratedIdentity(*Registry, EMythicEntityIdentityProvenance::SettlementPopulation,
                    Person, true, Seed) && Registry->GetIdentityCount() == Generated.Num())) return false;
            const FString Name = FMythicNPCGenerator::ReconstructNameFromHash(Person.GetNameSeed(), Person.GetFaction().Index).ToString();
            const uint32 Ending = FMythicNPCGenerator::HashStep(Seed) % Culture.Ends.Num();
            TestTrue(*Culture.Label.ToString(), Person.GetNameSeed() == Seed && Name.StartsWith(Culture.Starts[Start])
                && Name.EndsWith(Culture.Ends[Ending]) && Person.GetVisualArchetype() < Settings.VisualArchetypeCount
                && (Person.GetDemographicFlags() >> 5) < Settings.CivilianAgeBounds.Num());
            const uint8 ServiceAge = FMythicNPCGenerator::GenerateDemographicFlags(Seed, false) >> 5;
            TestTrue(TEXT("service generation excludes children"), ServiceAge > 0 && ServiceAge < Settings.ServiceAgeBounds.Num());
        }
    }
    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    Registry->Serialize(Writer);
    if (!TestFalse(TEXT("generated roster saves"), Writer.IsError())) return false;
    auto *Restored = NewObject<UMythicPersistentNPCRegistry>();
    FMemoryReader Reader(Bytes);
    Restored->Serialize(Reader);
    if (!TestFalse(TEXT("generated roster restores"), Reader.IsError())) return false;
    for (const auto &Person : Generated) {
        const auto *Record = Restored->FindIdentityRecord(Person.GetEntityId());
        if (!TestNotNull(TEXT("each identity survived save and load"), Record)) return false;
        TestTrue(TEXT("reload reconstructs the same name, age and variant"),
            FMythicNPCGenerator::ReconstructNameFromHash(Record->NameSeed, Person.GetFaction().Index)
                == FMythicNPCGenerator::ReconstructNameFromHash(Person.GetNameSeed(), Person.GetFaction().Index)
            && FMythicNPCGenerator::GenerateDemographicFlags(Record->NameSeed, true) == Person.GetDemographicFlags()
            && FMythicNPCGenerator::GenerateVisualArchetype(Record->NameSeed) == Person.GetVisualArchetype());
    }
    return true;
}

#endif
