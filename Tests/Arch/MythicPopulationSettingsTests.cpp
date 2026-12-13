#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/AnimSequenceTransformProviderData.h"
#include "Engine/SkeletalMesh.h"
#include "Materials/MaterialInterface.h"
#include "Misc/ConfigCacheIni.h"
#include "Settings/MythicPopulationSettings.h"
#include "UObject/UObjectHash.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPopulationSettingsTest, "Mythic.Settings.OneSectionPerOwner.Population",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPopulationSettingsTest::RunTest(const FString &) {
    const auto &Population = UMythicPopulationSettings::Get();
    UClass *Owner = Population.GetClass();
    const FString Section = Owner->GetPathName();
    TestTrue(TEXT("Population is a Game settings section"), Owner->ClassConfigName == NAME_Game
        && Owner->HasAnyClassFlags(CLASS_DefaultConfig) && Population.GetCategoryName() == NAME_Game);
#if WITH_EDITOR
    TestEqual(TEXT("Population has its designer-facing name"), Population.GetSectionText().ToString(), FString(TEXT("Mythic Population")));
#endif
    TArray<UClass *> Sections;
    GetDerivedClasses(UDeveloperSettings::StaticClass(), Sections, true);
    for (TFieldIterator<FProperty> It(Owner); It; ++It) {
        if (It->GetOwnerStruct() != Owner) continue;
        const FString Key = It->GetName();
        FString Authored;
        TestTrue(*FString::Printf(TEXT("%s is authored in Population"), *Key), It->HasAllPropertyFlags(CPF_Edit | CPF_Config)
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

    const auto Modular = Population.ModularView();
    const auto Species = Population.SpeciesView();
    TestTrue(TEXT("returning to a close body cannot cause an immediate second swap"),
        Population.ExitDistance >= 0 && Population.ExitDistance < Population.EnterDistance
        && Population.EnterDistance < Population.MaxDistance);
    for (const auto &View : {Modular, Species}) {
        TestTrue(TEXT("both camera paths use the same authored handoff distances"),
            View.NearestSquared(false) == FMath::Square(Population.EnterDistance)
            && View.NearestSquared(true) == FMath::Square(Population.ExitDistance)
            && View.MaxSquared == FMath::Square(Population.MaxDistance) && FMath::IsFinite(View.MaxSquared));
        TestTrue(TEXT("each configured view fits the connection budget"), Population.AcceptsViewRows(View.Limit));
    }
    TestTrue(TEXT("neither representation silently clips the authored budget"),
        Modular.Limit == Population.MaxModularInstancesPerView && Species.Limit == Population.MaxSpeciesInstancesPerView);
    TestTrue(TEXT("the server accepts a full acknowledgement and refuses the next row"),
        Population.AcceptsViewRows(Population.MaxViewRows) && Population.MaxViewRows < MAX_int32
        && !Population.AcceptsViewRows(Population.MaxViewRows + 1));
    TestTrue(TEXT("the retention ceiling covers the shipped idle population"),
        Population.RetainedLimit() > 0 && Population.RetainedLimit() == Population.MaxRetainedPerView);
    TestTrue(TEXT("NPC movement consumes the authored yaw and idle floor policy"),
        Population.NPCRotation.bRotateInMovementComponent && Population.NPCRotation.RotationRate().Yaw > 0.
        && Population.NPCRotation.RotationRate().Yaw == Population.NPCRotation.YawRateDegreesPerSecond
        && !Population.NPCFloor.bAlwaysCheckFloor);

    if (!TestTrue(TEXT("each shipped presentation map is populated"), !Population.PartProviders.IsEmpty()
        && !Population.SpeciesProviders.IsEmpty() && !Population.PaletteMaterials.IsEmpty())) return false;
    for (const auto &[Mesh, Asset] : Population.PartProviders) {
        auto *Provider = Asset.LoadSynchronous();
        TestTrue(*Mesh.ToString(), Provider && Provider->GetSkinnedAsset() && Provider->GetSkinnedAsset() == Mesh.LoadSynchronous());
    }
    for (const auto &[Id, Asset] : Population.SpeciesProviders) {
        auto *Provider = Asset.LoadSynchronous();
        TestTrue(*FString::Printf(TEXT("species %u has a skinned provider"), static_cast<uint32>(Id)),
            Provider && Provider->GetSkinnedAsset());
    }
    for (const auto &[Base, Variant] : Population.PaletteMaterials) {
        TestTrue(*Base.ToString(), Base.LoadSynchronous() && Variant.LoadSynchronous() && Base != Variant);
    }
    return true;
}

#endif
