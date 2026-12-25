#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Character/Appearance/MythicAppearanceCatalog.h"
#include "Mass/MythicMassPalette.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassPaletteTest, "Mythic.LivingWorld.Mass.Appearance.InstancePalette",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMythicMassPaletteTest::RunTest(const FString& Parameters) {
    using namespace MythicMassPalette;
    auto* Catalog = NewObject<UMythicAppearanceCatalog>();
    auto& Dye = Catalog->Palettes.AddDefaulted_GetRef();
    Dye.Id = TEXT("Tint");
    Dye.Domain = TEXT("Skin");
    Dye.Vectors.Add({VectorNames[0], FLinearColor(2.f, .25f, .5f, -4.f)});
    Dye.Scalars.Add({ScalarNames[6], .75f});
    FMythicAppearancePart Part;
    auto& Binding = Part.Materials.AddDefaulted_GetRef();
    Binding.Slot = TEXT("Face");
    Binding.Channel = TEXT("Primary");
    Binding.PaletteDomain = Dye.Domain;
    FMythicAppearancePartState Row;
    Row.Colors.Add({Binding.Channel, Dye.Id});
    TMap<FName, uint16> Masks;
    TArray<float> Data;
    if (!TestTrue(TEXT("Compatible fitted slot"), GetSlotMasks(*Catalog, Part, Masks))
        || !TestTrue(TEXT("Encodes a signed, unbounded palette"), Encode(*Catalog, Part, Row, {}, Masks, Data))) return false;
    TestEqual(TEXT("Skinned instance custom-data stride"), Data.Num(), NumFloats);
    TestEqual(TEXT("Vector zero and scalar six present"), Data[0], 32769.f);
    TestEqual(TEXT("Linear HDR red"), Data[VectorOffset], 2.f);
    TestEqual(TEXT("Signed vendor contrast alpha"), Data[VectorOffset + 3], -4.f);
    TestEqual(TEXT("Last scalar lane"), Data[ScalarOffset + 6], .75f);
    FMythicAppearanceMaterial Second = Binding;
    Second.Slot = TEXT("Arms");
    Second.Channel = TEXT("Secondary");
    Part.Materials.Add(Second);
    TestTrue(TEXT("Two compatible slot masks"), GetSlotMasks(*Catalog, Part, Masks));
    TestFalse(TEXT("Original arms and dyed face need independent values"), Encode(*Catalog, Part, Row, {}, Masks, Data));
    Row.Colors.Add({Second.Channel, Dye.Id});
    TestTrue(TEXT("The same dye on both slots shares the payload"), Encode(*Catalog, Part, Row, {}, Masks, Data));
    Row.Colors.Reset();
    TestTrue(TEXT("Original material on every slot"), Encode(*Catalog, Part, Row, {}, Masks, Data));
    TestEqual(TEXT("Original does not select any payload"), Data[0], 0.f);
    Dye.Scalars.Add({TEXT("Future authored parameter"), 1.f});
    TestFalse(TEXT("A new unsupported material parameter keeps the rich outfit"), GetSlotMasks(*Catalog, Part, Masks));
    return true;
}

#endif
