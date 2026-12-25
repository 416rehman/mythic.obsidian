#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/AnimSequenceTransformProviderData.h"
#include "Character/Appearance/MythicAppearanceCatalog.h"
#include "Engine/SkeletalMesh.h"
#include "Materials/MaterialInstance.h"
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

    TestTrue(TEXT("All visible NPCs are inside the preparation radius"),
        Population.MaxDistance > 0.f && Population.MaxDistance <= Population.MaxPreparationDistance);
    TestTrue(TEXT("Both rigs share one visibility and streaming policy"),
        Population.Presentation.IsValid() && Population.LayersFor(EMythicNpcRig::Modular).IsValid()
        && Population.LayersFor(EMythicNpcRig::SingleMesh).IsValid());

    if (!TestTrue(TEXT("each shipped presentation map is populated"), !Population.PartProviders.IsEmpty()
        && !Population.PaletteMaterials.IsEmpty())) return false;
    for (const auto &[Mesh, Asset] : Population.PartProviders) {
        auto *Provider = Asset.LoadSynchronous();
        TestTrue(*Mesh.ToString(), Provider && Provider->GetSkinnedAsset() && Provider->GetSkinnedAsset() == Mesh.LoadSynchronous());
    }
    for (const auto &[Base, Variant] : Population.PaletteMaterials) {
        TestTrue(*Base.ToString(), Base.LoadSynchronous() && Variant.LoadSynchronous() && Base != Variant);
    }

    const auto *Catalog = UMythicAppearanceCatalog::Get();
    if (!TestNotNull(TEXT("The character catalog loads"), Catalog)) return false;
    for (const auto &Part : Catalog->Parts) {
        if (!Population.PartProviders.Contains(Part.Mesh)) continue;
        for (const auto &Binding : Part.Materials) {
            if (Binding.Channel.IsNone() || Binding.Material.IsNull()) continue;
            const auto *Variant = Population.PaletteMaterials.Find(Binding.Material);
            const auto *Crowd = Variant ? Cast<UMaterialInstance>(Variant->LoadSynchronous()) : nullptr;
            TestTrue(*FString::Printf(TEXT("%s %s has a crowd material made from its own"), *Part.Id.ToString(), *Binding.Slot.ToString()),
                Crowd && Crowd->Parent == Binding.Material.LoadSynchronous());
        }
    }
    return true;
}

#endif
