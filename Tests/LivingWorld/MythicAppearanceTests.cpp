
#include "Misc/AutomationTest.h"
#include "Character/Appearance/MythicAppearanceCatalog.h"
#include "Character/Appearance/MythicAppearanceMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Settings/MythicPopulationSettings.h"
#include "Itemization/Inventory/ItemDefinition.h"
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicBaseClothTest,
    "Mythic.Arch.UI.BaseCloth", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicBaseClothTest::RunTest(const FString&) {
    const auto* Catalog = UMythicAppearanceCatalog::Get();
    if (!TestNotNull(TEXT("Appearance catalog"), Catalog)) return false;
    const auto& Settings = UMythicPopulationSettings::Get();
    const auto& Cloth = Settings.BaseCloth;
    TSet<FName> Checked;
    for (const auto& Frame : Catalog->Frames) {
        bool bClothed = false;
        for (FName Id : Frame.BaseParts) {
            const auto* Part = Catalog->FindPart(Id);
            if (!Part) continue;
            const auto* Binding = Part->Materials.FindByPredicate([&](const auto& Row) { return Row.Slot == Cloth.Slot; });
            if (!Binding) continue;
            auto* Parent = Binding->Material.LoadSynchronous();
            auto* Mesh = Part->Mesh.LoadSynchronous();
            if (!TestNotNull(TEXT("Fitted body material"), Parent) || !TestNotNull(TEXT("Fitted mesh"), Mesh)) continue;
            auto* Component = NewObject<UMythicAppearanceMeshComponent>();
            Component->SetSkeletalMesh(Mesh);
            const int32 Index = Component->GetMaterialIndex(Cloth.Slot);
            FLinearColor Original;
            if (!TestTrue(TEXT("The mask exists"), Parent->GetVectorParameterValue(Cloth.Parameter, Original))) continue;
            const bool bWorn = Cloth.Parts.Contains(Id);
            if (bWorn) {
                Checked.Add(Id);
                bClothed = true;
                TestFalse(TEXT("Linen is distinct from the untinted mask"), Original.Equals(Cloth.Dye));
            }
            const auto Expected = bWorn ? Cloth.Dye : Original;
            for (const auto& Palette : Catalog->Palettes) {
                if (Palette.Domain != Binding->PaletteDomain) continue;
                FMythicAppearancePartState State;
                State.Part = Id;
                State.Colors.Add({Binding->Channel, Palette.Id});
                Component->Paint(*Catalog, State, {});
                const auto* Material = Component->FindPaletteMaterial(Index);
                FLinearColor Value;
                TestTrue(Id.ToString() + TEXT(" / ") + Palette.Id.ToString(),
                    Material && Material->GetVectorParameterValue(Cloth.Parameter, Value) && Value.Equals(Expected));
            }
            const auto* Variant = Settings.PaletteMaterials.Find(Binding->Material);
            auto* Instanced = Variant ? Variant->LoadSynchronous() : nullptr;
            if (!TestNotNull(TEXT("Instanced NPC body material"), Instanced)) continue;
            auto* Batch = UMaterialInstanceDynamic::Create(Instanced, GetTransientPackage());
            Cloth.Apply(*Batch, Id, Binding->Slot);
            FLinearColor Value;
            TestTrue(TEXT("Crowd batch and fitted parts agree"),
                Batch->GetVectorParameterValue(Cloth.Parameter, Value) && Value.Equals(Expected));
        }
        TestTrue(TEXT("Every frame has base clothing"), bClothed);
    }
    TestEqual(TEXT("Only distinct base parts have the cloth tint"), Checked.Num(), Cloth.Parts.Num());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicOutfitPresentationTest,
    "Mythic.Arch.UI.FittedEquipment", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicOutfitPresentationTest::RunTest(const FString&) {
    const auto* Catalog = UMythicAppearanceCatalog::Get();
    if (!TestTrue(TEXT("An outfit can be shown"), Catalog && !Catalog->Gear.IsEmpty() && !Catalog->Frames.IsEmpty())) return false;
    for (const auto& Gear : Catalog->Gear) {
        FMythicAppearanceEquippedItem Worn;
        Worn.Item = Gear.Item.LoadSynchronous();
        Worn.Slot = Gear.Slot;
        const FString Name = Gear.Item.GetAssetName();
        if (!TestNotNull(Name, Worn.Item)) continue;
        TestFalse(Name + TEXT(" has a label"), Worn.Item->Name.IsEmpty());
        TestNotNull(Name + TEXT(" has an illustration"), Worn.Item->Icon2d.LoadSynchronous());
        TestTrue(Name + TEXT(" accepts the original dye"), Catalog->ValidateItemChanges(Gear, Worn.Item->OriginalDyes));
        for (const auto& Frame : Catalog->Frames) {
            auto Recipe = Catalog->DefaultRecipe;
            Recipe.Frame = Frame.Id;
            Recipe.Head = Frame.HeadId;
            const auto* Fit = Gear.Fits.FindByPredicate([&](const auto& Candidate) { return Candidate.Frame == Frame.Id; });
            const FString Case = Name + TEXT(" / ") + Frame.Id.ToString();
            if (!TestTrue(Case, Fit && !Fit->Parts.IsEmpty())) continue;
            FMythicAppearancePublicState Original;
            Worn.Appearance.Colors.Reset();
            if (!TestTrue(Case + TEXT(" fits"), Catalog->ResolveOutfit(Recipe, {Worn}, Original))) continue;
            TSet<FName> Channels;
            for (const FName Id : Fit->Parts) {
                const auto* Part = Catalog->FindPart(Id);
                const auto* Look = Original.Parts.FindByPredicate([Id](const auto& P) { return P.Part == Id; });
                if (!TestTrue(Id.ToString(), Part && Look)) continue;
                TestEqual(Id.ToString() + TEXT(" owner visibility in first person"),
                    Part->bHideOwnerHead, Gear.Slot == EInventorySlotType::Helmet);
                for (const auto& Binding : Part->Materials) {
                    const FName Channel = Binding.Channel;
                    if (Channel.IsNone() || Channels.Contains(Channel)) continue;
                    const auto UsesChannel = [Channel](const auto& Color) { return Color.Channel == Channel; };
                    const auto* Base = Worn.Item->OriginalDyes.FindByPredicate(UsesChannel);
                    if (Base) TestTrue(Case + TEXT(" starts in its own colour"), Look->Colors.Contains(*Base));
                    const auto* Dye = Catalog->Palettes.FindByPredicate([&](const auto& Color) {
                        return Color.Domain == Binding.PaletteDomain && (!Base || Color.Id != Base->Palette);
                    });
                    if (!Dye || !Catalog->ValidateItemChanges(Gear, {{Channel, Dye->Id}})) continue;
                    Channels.Add(Channel);
                    Worn.Appearance.Colors = {{Channel, Dye->Id}};
                    FMythicAppearancePublicState Changed;
                    TestTrue(Case + TEXT(" shows the selected dye"), Catalog->ResolveOutfit(Recipe, {Worn}, Changed)
                        && Changed.Parts.ContainsByPredicate([&](const auto& Piece) {
                            return Piece.Part == Id && Piece.Colors.Contains(Worn.Appearance.Colors[0]);
                        }));
                    Worn.Appearance.Colors = {{Channel, NAME_None}};
                    FMythicAppearancePublicState Restored;
                    TestTrue(Case + TEXT(" restores its original colour"), Catalog->ResolveOutfit(Recipe, {Worn}, Restored)
                        && Original.SameLook(Restored));
                }
            }
            TestFalse(Case + TEXT(" has an editable colour"), Channels.IsEmpty());
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicShapeChoicesTest,
    "Mythic.LivingWorld.Appearance.ShapeChoices", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicShapeChoicesTest::RunTest(const FString&) {
    const auto* Catalog = UMythicAppearanceCatalog::Get();
    if (!TestNotNull(TEXT("Appearance catalog"), Catalog)) return false;
    const auto& Original = Catalog->DefaultRecipe;
    auto Look = Original;
    Look.Body.Muscle = 1.f;
    Look.Body.FaceWidth = -.75f;
    Look.Body.EyeDepth = .2f;
    TestTrue(TEXT("Valid adjustments"), Catalog->ValidatePersonalChange(Original, Look));
    FMythicAppearancePublicState Worn;
    TestTrue(TEXT("The body reaches the outfit with no gear"), Catalog->ResolveOutfit(Look, {}, Worn) && Worn.Body == Look.Body);
    Look.Body.FaceWidth = -1.1f;
    TestFalse(TEXT("A value outside the face control is refused"), Catalog->ValidatePersonalChange(Original, Look));
    Look = Original;
    Look.Body.BodyMassIndex = 1000.f;
    TestFalse(TEXT("A new weight must be supported by the rig"), Catalog->ValidatePersonalChange(Original, Look));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicOriginalHoodColorTest,
    "Mythic.LivingWorld.Appearance.OriginalHoodColor",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMythicOriginalHoodColorTest::RunTest(const FString&) {
    const auto* Catalog = UMythicAppearanceCatalog::Get();
    if (!TestNotNull(TEXT("Appearance catalog"), Catalog)) return false;
    const auto* Hood = Catalog->Gear.FindByPredicate([](const FMythicAppearanceGear& Gear) {
        return Gear.Item.GetAssetName() == TEXT("Gear_WardensHelm");
    });
    if (!TestNotNull(TEXT("Warden's hood"), Hood)) return false;
    FMythicAppearanceEquippedItem Worn;
    Worn.Item = Hood->Item.LoadSynchronous();
    Worn.Slot = Hood->Slot;
    if (!TestNotNull(TEXT("Physical item"), Worn.Item)) return false;
    TestTrue(TEXT("Original colours suit both fits"), Catalog->ValidateItemChanges(*Hood, Worn.Item->OriginalDyes));

    const FName Cloth(TEXT("Cloth"));
    const FName Charcoal(TEXT("ClothSecondary.Charcoal"));
    const FName Forest(TEXT("ClothSecondary.Forest"));
    for (const auto& Fit : Hood->Fits) {
        auto Recipe = Catalog->DefaultRecipe;
        Recipe.Frame = Fit.Frame;
        const auto WornColor = [&](FName Dye) {
            Worn.Appearance.Colors.Reset();
            if (!Dye.IsNone()) Worn.Appearance.Colors.Add({Cloth, Dye});
            FMythicAppearancePublicState Look;
            if (Catalog->ResolveOutfit(Recipe, {Worn}, Look)) {
                for (const auto& Part : Look.Parts) {
                    if (!Fit.Parts.Contains(Part.Part)) continue;
                    for (const auto& Color : Part.Colors) {
                        if (Color.Channel == Cloth) return Color.Palette;
                    }
                }
            }
            return FName();
        };
        TestEqual(TEXT("The original hood is charcoal"), WornColor(NAME_None), Charcoal);
        TestTrue(TEXT("Resolving an outfit leaves the physical dye data empty"), Worn.Appearance.Colors.IsEmpty());
        TestEqual(TEXT("An explicit colour wins"), WornColor(Forest), Forest);
        TestEqual(TEXT("Reset restores the authored colour"), WornColor(NAME_None), Charcoal);
        TestEqual(TEXT("A dye from an incompatible channel restores the original"), WornColor(Recipe.EyePalette), Charcoal);
    }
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
