
#include "Misc/AutomationTest.h"
#include "AI/Creatures/MythicCreatureCharacter.h"
#include "Character/Appearance/MythicAppearanceCatalog.h"
#include "World/LivingWorld/Factions/FactionColor.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicAmbientOutfitCatalogTest,
    "Mythic.LivingWorld.Appearance.AmbientFittedCatalog",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMythicAmbientOutfitCatalogTest::RunTest(const FString& Parameters) {
    const UMythicAppearanceCatalog* Catalog = UMythicAppearanceCatalog::Get();
    if (!TestNotNull(TEXT("Configured Polyart catalog"), Catalog)) {
        return false;
    }
    for (const bool bFemale : {false, true}) {
        FMythicAppearancePublicState First;
        FMythicAppearancePublicState Second;
        if (!TestTrue(TEXT("Uniformed NPC resolves a fitted outfit"),
                      Catalog->ResolveAmbientOutfit(314, bFemale, true, First))) {
            continue;
        }
        TestTrue(TEXT("The same seed returns a fitted outfit"),
                 Catalog->ResolveAmbientOutfit(314, bFemale, true, Second));
        TestTrue(TEXT("The same seed reproduces parts and colors"), First.SameLook(Second));
        TestEqual(TEXT("Frame selected from the generated demographic"),
                  First.Frame, FName(bFemale ? TEXT("Female") : TEXT("Male")));
        TSet<FName> EquippedRegions;
        for (const FMythicAppearancePartState& State : First.Parts) {
            if (const FMythicAppearancePart* Part = Catalog->FindPart(State.Part)) {
                TestEqual(TEXT("Part is fitted for the selected frame"), Part->Frame, First.Frame);
                TestFalse(TEXT("Every equipped region supplies an actual mesh reference"), Part->Mesh.IsNull());
                EquippedRegions.Add(Part->Region);
            } else {
                AddError(FString::Printf(TEXT("Missing ambient part %s."), *State.Part.ToString()));
            }
        }
        TestTrue(TEXT("Uniform has headwear and shoulders"),
                 EquippedRegions.Contains(FName(TEXT("Headwear"))) && EquippedRegions.Contains(FName(TEXT("Shoulders"))));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCreatureEmbodimentClassTest,
    "Mythic.LivingWorld.Appearance.CreatureRequiresAuthoredBody",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCreatureEmbodimentClassTest::RunTest(const FString& Parameters) {
    TestFalse(TEXT("A missing creature class cannot materialize"),
              AMythicCreatureCharacter::CanUseEmbodimentClass(nullptr));
    TestFalse(TEXT("The native creature has no visible skeletal body"),
              AMythicCreatureCharacter::CanUseEmbodimentClass(AMythicCreatureCharacter::StaticClass()));
    TestFalse(TEXT("A humanoid fallback cannot stand in for wildlife"),
              AMythicCreatureCharacter::CanUseEmbodimentClass(AMythicNPCCharacter::StaticClass()));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicFactionColorTest,
    "Mythic.LivingWorld.FactionColor.DeterministicAndOverride",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicFactionColorTest::RunTest(const FString& Parameters) {
    for (int32 i = 0; i < 32; ++i) {
        const uint8 Idx = static_cast<uint8>(i);
        TestEqual(TEXT("DeterministicColorForId is stable"),
                  MythicFactionColor::DeterministicColorForId(Idx),
                  MythicFactionColor::DeterministicColorForId(Idx));
    }

    bool bAdjacentDiffer = true;
    for (int32 i = 0; i < 16; ++i) {
        const FColor A = MythicFactionColor::DeterministicColorForId(static_cast<uint8>(i));
        const FColor B = MythicFactionColor::DeterministicColorForId(static_cast<uint8>(i + 1));
        if (A == B) {
            bAdjacentDiffer = false;
            break;
        }
    }
    TestTrue(TEXT("Adjacent faction indices have distinct colors"), bAdjacentDiffer);

    TestEqual(TEXT("Deterministic faction color is opaque"),
              (int32)MythicFactionColor::DeterministicColorForId(7).A, 255);

    {
        FMythicFactionData Data;
        Data.bOverrideFactionColor = false;
        TestEqual(TEXT("No override uses the deterministic color"),
                  MythicFactionColor::GetFactionColor(Data, 5),
                  MythicFactionColor::DeterministicColorForId(5));
    }
    {
        FMythicFactionData Data;
        Data.bOverrideFactionColor = true;
        Data.FactionColor = FColor(10, 20, 30, 255);
        TestEqual(TEXT("Override returns the authored color"),
                  MythicFactionColor::GetFactionColor(Data, 5), FColor(10, 20, 30, 255));
    }
    return true;
}
