#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Algo/AllOf.h"
#include "Character/Appearance/MythicAppearanceCatalog.h"
#include "Character/Appearance/MythicAppearanceMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/Texture2D.h"
#include "Mass/MythicMassPalette.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionPerInstanceCustomData.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Settings/MythicPopulationSettings.h"
#include "UObject/StrongObjectPtr.h"

namespace {
constexpr auto BodyShapeTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicBodyPopulationTest, "Mythic.Appearance.Body.Population", BodyShapeTestFlags)

bool FMythicBodyPopulationTest::RunTest(const FString&) {
    const auto& Bodies = UMythicPopulationSettings::Get().BodyShapes;
    if (!TestTrue(TEXT("Shipped body tuning"), Bodies.IsValid())) return false;
    constexpr int32 People = 4096;
    TArray<float> Weights;
    TSet<uint32> Looks;
    float Shortest = 1.f, Tallest = 1.f;
    struct FGroup {
        int32 People = 0;
        float Legs = 0.f, HeadShare = 0.f;
        FFloatRange LegRange = FFloatRange::Empty();
    } Short, Tall;
    for (int32 Seed = 0; Seed < People; ++Seed) {
        const auto Body = Bodies.Sample(Seed);
        if (!TestTrue(TEXT("Every sampled body is valid"), Body.IsValid() && Body.BodyMassIndex >= Bodies.WeightRange.X
            && Body.BodyMassIndex <= Bodies.WeightRange.Y) || !TestTrue(TEXT("A person keeps their body"), Body == Bodies.Sample(Seed))) return false;
        Weights.Add(Body.BodyMassIndex);
        Looks.Add(FCrc::MemCrc32(&Body, sizeof(Body)));
        const auto Stature = Bodies.SampleStature(Seed);
        TestTrue(TEXT("A body wears the legs and head of its height"), Body.Legs == Stature.Legs && Body.HeadSize == Stature.HeadSize);
        const float Height = Stature.Scale * (1.f - Bodies.LegReach * Stature.Legs);
        Shortest = FMath::Min(Shortest, Height);
        Tallest = FMath::Max(Tallest, Height);
        if (FMath::Abs(Height - 1.f) < Bodies.HeightSpread) continue;
        auto& Group = Height < 1.f ? Short : Tall;
        ++Group.People;
        Group.Legs += Stature.Legs;
        Group.HeadShare += Stature.Scale * (1.f + Bodies.HeadReach * Stature.HeadSize) / Height;
        Group.LegRange = FFloatRange::Hull(Group.LegRange, FFloatRange::Inclusive(Stature.Legs, Stature.Legs));
    }
    Weights.Sort();
    TestTrue(TEXT("Bodies do not repeat"), Looks.Num() > People * 99 / 100);
    TestEqual(TEXT("Half of the people are lighter than the typical weight"), Weights[People / 2], Bodies.TypicalWeight, Bodies.TypicalWeight * .03f);
    TestTrue(TEXT("Starved and very heavy people exist"), Weights[0] < FMath::Lerp(Bodies.WeightRange.X, Bodies.TypicalWeight, .2f)
        && Weights.Last() > FMath::Lerp(Bodies.TypicalWeight, Bodies.WeightRange.Y, .8f));
    const float Reach = Bodies.HeightSpread * Bodies.SpreadLimit;
    TestTrue(TEXT("Heights vary within their limit"), Shortest < 1.f - Reach / 2.f && Shortest >= 1.f - Reach - UE_KINDA_SMALL_NUMBER
        && Tallest > 1.f + Reach / 2.f && Tallest <= 1.f + Reach + UE_KINDA_SMALL_NUMBER);
    if (!TestTrue(TEXT("Short and tall people exist"), Short.People > 0 && Tall.People > 0)) return false;
    TestTrue(TEXT("Tall people have longer legs"), Tall.Legs / Tall.People > Short.Legs / Short.People);
    TestTrue(TEXT("Tall people have a smaller head for their height"), Tall.HeadShare / Tall.People < Short.HeadShare / Short.People);
    TestTrue(TEXT("People of one height still have long or short legs"), Short.LegRange.Contains(0.f) && Tall.LegRange.Contains(0.f));
    return true;
}

namespace {
/** Every shape that moves a vertex must have its bit in the first block, or the material never reads it. */
void CheckMoves(FAutomationTestBase& Test, const FString& Name, const UMythicBodyShapeData& Shape) {
    TArray64<uint8> Bytes;
    if (!Test.TestTrue(Name + TEXT("texture can be read"), Shape.Texture->Source.GetMipData(Bytes, 0))) return;
    // The bits count through every positive half float with a normal exponent, then through the negative ones.
    constexpr int32 FirstNormal = 1 << 10, NumNormals = 30 << 10;
    const auto Decode = [](FFloat16 Half) { return (Half.Encoded & MAX_int16) - FirstNormal + (Half.Encoded >> 15) * NumNormals; };
    const TConstArrayView64<FFloat16Color> Texels(reinterpret_cast<const FFloat16Color*>(Bytes.GetData()), Bytes.Num() / sizeof(FFloat16Color));
    const int64 PerBlock = Shape.Texture->Source.GetSizeX() * Shape.RowsPerBlock;
    const int32 First = MythicBodyShape::NumMoveBlocks + Shape.BodyMassIndices.Num();
    const int32 FirstFace = Shape.NumBuildSliders + Shape.CoveredBy.Num();
    constexpr float Tolerance = .003f;
    int32 Skipped = 0, Read = 0;
    for (int64 Vertex = 0; Vertex < PerBlock; ++Vertex) {
        const auto& Bits = Texels[Vertex];
        const int32 Codes[] = {Decode(Bits.R), Decode(Bits.G), Decode(Bits.B), Decode(Bits.A)};
        for (int32 Block = First; Block < Shape.NumBlocks(); ++Block) {
            const int32 Order = Block - First;
            const int32 Bit = Order < FirstFace ? Order : Order - Shape.CoveredBy.Num() + MythicBodyShape::MaxCovers;
            const bool bRead = Codes[Bit / MythicBodyShape::MovesPerChannel] >> Bit % MythicBodyShape::MovesPerChannel & 1;
            const auto& Move = Texels[Block * PerBlock + Vertex];
            Read += bRead;
            Skipped += !bRead && FVector3f(Move.R, Move.G, Move.B).GetAbsMax() > Tolerance;
        }
    }
    Test.TestEqual(Name + TEXT("reads every shape that moves a vertex"), Skipped, 0);
    Test.TestTrue(Name + TEXT("skips shapes that move nothing"), Read > 0 && Read < PerBlock * (Shape.NumBlocks() - First));
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicBodyShapeDataTest, "Mythic.Appearance.Body.Shapes", BodyShapeTestFlags)

bool FMythicBodyShapeDataTest::RunTest(const FString&) {
    const auto* Catalog = UMythicAppearanceCatalog::Get();
    const auto& Tuning = UMythicPopulationSettings::Get().BodyShapes;
    const auto& Range = Tuning.WeightRange;
    if (!TestNotNull(TEXT("Configured appearance catalog"), Catalog)) return false;
    TSet<FName> Meshes;
    for (const auto& Part : Catalog->Parts) Meshes.Add(*Part.Mesh.GetAssetName());
    TArray<float> Weights;
    for (const auto& Part : Catalog->Parts) {
        const auto* Mesh = Part.Mesh.LoadSynchronous();
        const FString Name = Part.Id.ToString() + TEXT(" ");
        const auto* Shape = UMythicBodyShapeData::Find(Mesh);
        if (!TestNotNull(Name + TEXT("follows the body"), Shape)) continue;
        // Skin and gear only stay together when they bend at the same weights.
        if (Weights.IsEmpty()) Weights = Shape->BodyMassIndices;
        TestTrue(Name + TEXT("shares the weights of the skin"), Weights == Shape->BodyMassIndices);
        TestTrue(Name + TEXT("covers every weight"), Shape->BodyMassIndices[0] <= Range.X && Shape->BodyMassIndices.Last() >= Range.Y);
        for (const FName Cover : Shape->CoveredBy) {
            TestTrue(Name + TEXT("is covered by a mesh of the same frame: ") + Cover.ToString(), Meshes.Contains(Cover) == Catalog->Parts.ContainsByPredicate(
                [&](const auto& Other) { return Other.Frame == Part.Frame && Other.Mesh.GetAssetName() == Cover.ToString(); }));
        }
        const int32 Columns = Shape->Texture->Source.GetSizeX();
        TestEqual(Name + TEXT("texture holds every shape"), Shape->Texture->Source.GetSizeY(), int64(Shape->RowsPerBlock * Shape->NumBlocks()));
        TestTrue(Name + TEXT("texture keeps exact values"), Shape->Texture->Source.GetFormat() == TSF_RGBA16F
            && Shape->Texture->CompressionSettings == TC_HDR && Shape->Texture->MipGenSettings == TMGS_NoMipmaps);
        CheckMoves(*this, Name, *Shape);
        TSet<int32> Numbers;
        int32 Vertices = 0;
        const auto& Lods = Mesh->GetImportedModel()->LODModels;
        for (int32 Level = 0; Level < Lods.Num(); ++Level) {
            const auto& Map = Mesh->GetLODInfo(Level)->LODMaterialMap;
            for (int32 Index = 0; Index < Lods[Level].Sections.Num(); ++Index) {
                const auto& Section = Lods[Level].Sections[Index];
                const int32 Slot = Map.IsValidIndex(Index) && Map[Index] != INDEX_NONE ? Map[Index] : Section.MaterialIndex;
                TestTrue(FString::Printf(TEXT("%sdraws all of itself at LOD %d"), *Name, Level),
                    !Section.bDisabled && Mesh->GetMaterials().IsValidIndex(Slot) && Mesh->GetMaterials()[Slot].MaterialInterface);
                for (const auto& Vertex : Section.SoftVertices) {
                    const auto& Place = Vertex.UVs[static_cast<int32>(EMythicCharacterUV::BodyShape)];
                    if (Place.X >= 0.f && Place.X < Columns && Place.Y >= 0.f && Place.Y < Shape->RowsPerBlock) {
                        Numbers.Add(FMath::FloorToInt32(Place.X) + FMath::RoundToInt32(Place.Y) * Columns);
                    }
                    ++Vertices;
                }
            }
        }
        TestEqual(Name + TEXT("every vertex has its own number"), Numbers.Num(), Vertices);
        for (int32 Slot = 0; Slot < Mesh->GetMaterials().Num(); ++Slot) {
            const auto* Material = Mesh->GetMaterials()[Slot].MaterialInterface.Get();
            if (!Material) continue;
            FLinearColor Value;
            UTexture* Texture = nullptr;
            bool bReads = Material->GetTextureParameterValue(Tuning.Material.Shapes, Texture)
                && Material->GetVectorParameterValue(Tuning.Material.Layout, Value);
            for (const FName Vector : Tuning.Material.Values) bReads &= Material->GetVectorParameterValue(Vector, Value);
            TestTrue(Name + Material->GetName() + TEXT(" reads body shapes"), bReads);
        }

        FMythicBodyShape Body;
        float Values[MythicBodyShape::NumFloats];
        Shape->Encode(Body, 0, Values);
        TestTrue(Name + TEXT("keeps the sculpted body when nobody chose a weight"), Values[0] < 0.f);
        TestEqual(Name + TEXT("follows every body slider"), Shape->NumBuildSliders, MythicBodyShape::NumBuildSliders);
        TestTrue(Name + TEXT("follows every face slider or none"), Shape->NumFaceSliders == 0 || Shape->NumFaceSliders == MythicBodyShape::NumFaceSliders);
        TestTrue(Name + TEXT("has a bit for every cover"), Shape->CoveredBy.Num() <= MythicBodyShape::MaxCovers);
        for (int32 Index = 0; Index < Weights.Num(); ++Index) {
            Body.BodyMassIndex = Weights[Index];
            Shape->Encode(Body, 0, Values);
            TestEqual(Name + TEXT("reaches each built weight"), Values[0], float(Index), UE_KINDA_SMALL_NUMBER);
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicBodyValuesTest, "Mythic.Appearance.Body.Values", BodyShapeTestFlags)

bool FMythicBodyValuesTest::RunTest(const FString&) {
    auto* Shape = NewObject<UMythicBodyShapeData>();
    Shape->BodyMassIndices = {UMythicPopulationSettings::Get().BodyShapes.WeightRange.X, UMythicPopulationSettings::Get().BodyShapes.WeightRange.Y};
    TArray<float FMythicBodyShape::*> Sliders(MythicBodyShape::FigureSliders, MythicBodyShape::NumFigureSliders);
    Sliders.Append(MythicBodyShape::FaceSliders, MythicBodyShape::NumFaceSliders);
    const int32 NumShapes = Sliders.Num();
    Sliders.Append(MythicBodyShape::PoseAndToneSliders, UE_ARRAY_COUNT(MythicBodyShape::PoseAndToneSliders));
    FMythicBodyShape Body;
    for (int32 Index = 0; Index < Sliders.Num(); ++Index) Body.*Sliders[Index] = FMath::GetRangeValue(FVector2f(-1.f, 1.f), float(Index) / (Sliders.Num() - 1));
    constexpr uint8 Covers = MAX_uint8 - 2;
    MythicBodyShape::FMaterialValues Values;
    Shape->Encode(Body, Covers, MakeArrayView(reinterpret_cast<float*>(&Values), MythicBodyShape::NumFloats));
    const auto Read = [&](int32 Index) {
        return static_cast<uint8>(static_cast<uint32>(Values.Packed[Index / MythicBodyShape::BytesPerFloat]) >> 8 * (Index % MythicBodyShape::BytesPerFloat));
    };
    TestEqual(TEXT("The worn covers reach the material"), Read(0), Covers);
    for (int32 Index = 0; Index < NumShapes; ++Index) {
        TestEqual(TEXT("Every shape reaches the material"), static_cast<int8>(Read(Index + 1)) / float(MythicBodyShape::SliderSteps),
            Body.*Sliders[Index], 1.f / MythicBodyShape::SliderSteps);
    }
    const FMythicBodyShape Same = Body;
    for (const auto Slider : Sliders) {
        auto Changed = Same;
        Changed.*Slider = Same.*Slider > 0.f ? -1.f : 1.f;
        TestTrue(TEXT("Every slider makes another person"), Same == Body && !(Changed == Same) && Changed.IsValid());
        Changed.*Slider = 2.f;
        TestFalse(TEXT("No slider leaves its range"), Changed.IsValid());
    }
    Shape->Encode(FMythicBodyShape(), 0, MakeArrayView(reinterpret_cast<float*>(&Values), MythicBodyShape::NumFloats));
    return TestTrue(TEXT("Zero keeps the sculpted body and face"), Algo::AllOf(Values.Packed, [](float Value) { return Value == 0.f; }));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicBodyPaintTest, "Mythic.Appearance.Body.Paint", BodyShapeTestFlags)

bool FMythicBodyPaintTest::RunTest(const FString&) {
    const auto* Catalog = UMythicAppearanceCatalog::Get();
    if (!TestNotNull(TEXT("Configured appearance catalog"), Catalog)) return false;
    const auto& Bodies = UMythicPopulationSettings::Get().BodyShapes;
    const FMythicBodyShape Body{.BodyMassIndex = Bodies.WeightRange.Y};
    int32 Shared = 0;
    for (const auto& Part : Catalog->Parts) {
        auto* Mesh = Part.Mesh.LoadSynchronous();
        const auto* Shape = Mesh ? UMythicBodyShapeData::Find(Mesh) : nullptr;
        if (!Shape) continue;
        TStrongObjectPtr<UMythicAppearanceMeshComponent> Worn(NewObject<UMythicAppearanceMeshComponent>());
        Worn->SetSkeletalMeshAsset(Mesh);
        FMythicAppearancePartState Look;
        Look.Part = Part.Id;
        for (const auto& Binding : Part.Materials) {
            Binding.Material.LoadSynchronous();
            const auto* Palette = Catalog->Palettes.FindByPredicate([&Binding](const auto& Entry) { return !Binding.Channel.IsNone() && Entry.Domain == Binding.PaletteDomain; });
            if (Palette) Look.Colors.Add({Binding.Channel, Palette->Id});
        }
        Worn->Paint(*Catalog, Look, Body);
        Body.ApplyTo({Worn.Get()});

        float Expected[MythicBodyShape::NumFloats];
        Shape->Encode(Body, Shape->FindCovers({Mesh}), Expected);
        TSet<FName> Slots;
        for (const auto& Binding : Part.Materials) {
            const FString Name = Part.Id.ToString() + TEXT(" ") + Binding.Slot.ToString() + TEXT(" ") + Binding.Channel.ToString();
            auto* Material = Cast<UMaterialInstanceDynamic>(Worn->GetMaterial(Worn->GetMaterialIndex(Binding.Slot)));
            if (!TestNotNull(Name + TEXT(" has its own material"), Material)) continue;
            Shared += Slots.Contains(Binding.Slot);
            Slots.Add(Binding.Slot);
            FLinearColor Build;
            TestTrue(Name + TEXT(" shows the weight"), Material->GetVectorParameterValue(Bodies.Material.Values[0], Build) && Build.R == Expected[0]);
            const auto* Color = Look.Colors.FindByPredicate([&Binding](const auto& Entry) { return Entry.Channel == Binding.Channel; });
            if (!Color) continue;
            for (const auto& Row : Catalog->FindPalette(Color->Palette)->Toned(Body).Vectors) {
                FLinearColor Shown;
                TestTrue(Name + TEXT(" keeps its color"), Material->GetVectorParameterValue(Row.Parameter, Shown) && Shown.Equals(Row.Value));
            }
        }
    }
    return TestTrue(TEXT("Some materials hold several colors"), Shared > 0);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicBodyMaterialTest, "Mythic.Appearance.Body.Material", BodyShapeTestFlags)

bool FMythicBodyMaterialTest::RunTest(const FString&) {
    const auto* Catalog = UMythicAppearanceCatalog::Get();
    if (!TestNotNull(TEXT("Configured appearance catalog"), Catalog)) return false;
    TSet<const UMaterial*> Checked;
    for (const auto& Part : Catalog->Parts) {
        const auto* Mesh = Part.Mesh.LoadSynchronous();
        if (!Mesh) continue;
        for (const auto& Slot : Mesh->GetMaterials()) {
            const auto* Material = Slot.MaterialInterface ? Slot.MaterialInterface->GetMaterial() : nullptr;
            if (!Material || Checked.Contains(Material)) continue;
            Checked.Add(Material);
            TArray<const UMaterialExpressionPerInstanceCustomData*> Readers;
            Material->GetAllExpressionsInMaterialAndFunctionsOfType(Readers);
            TestTrue(Material->GetName() + TEXT(" reads the body from its place in the per person values"), Readers.ContainsByPredicate(
                [](const auto* Reader) { return Reader->DataIndex == MythicMassPalette::BodyOffset; }));
        }
    }
    return TestFalse(TEXT("Character materials were checked"), Checked.IsEmpty());
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNaturalColorTest, "Mythic.Appearance.Body.Colors", BodyShapeTestFlags)

bool FMythicNaturalColorTest::RunTest(const FString&) {
    const auto* Catalog = UMythicAppearanceCatalog::Get();
    const auto& Tuning = UMythicPopulationSettings::Get().BodyShapes;
    if (!TestNotNull(TEXT("Configured appearance catalog"), Catalog)) return false;
    const FName Skin(TEXT("Skin")), Personal[] = {TEXT("Hair"), TEXT("Eyes")};
    struct FPeople {
        int32 Count = 0;
        TMap<FName, int32> Colors;
        float Share(FName Color) const { return float(Colors.FindRef(Color)) / FMath::Max(Count, 1); }
    } Pale, Dark;
    TSet<FName> Seen;
    constexpr int32 People = 2048;
    for (int32 Person = 0; Person < People; ++Person) {
        FMythicAppearancePublicState State;
        if (!TestTrue(TEXT("Everybody gets an outfit"), Catalog->ResolveAmbientOutfit(GetTypeHash(Person), Person % 2 != 0, false, State))) return false;
        TMap<FName, FName> Colors;
        for (const auto& Part : State.Parts) {
            for (const auto& Color : Part.Colors) Colors.Add(Color.Channel, Color.Palette);
        }
        const auto* SkinColor = Catalog->FindPalette(Colors.FindRef(Skin), Skin);
        if (!TestNotNull(TEXT("Everybody has a skin color"), SkinColor)) return false;
        auto& Group = SkinColor->Darkness < .5f ? Pale : Dark;
        ++Group.Count;
        for (const FName Domain : Personal) {
            const FName Color = Colors.FindRef(Domain);
            Seen.Add(Color);
            ++Group.Colors.FindOrAdd(Color);
        }
    }
    for (const auto& Palette : Catalog->Palettes) {
        if (!MakeArrayView(Personal).Contains(Palette.Domain)) continue;
        const FString Name = Palette.Id.ToString() + TEXT(" ");
        const auto& Share = Palette.NaturalShare;
        TestTrue(Name + TEXT("appears exactly when people are born with it"), Seen.Contains(Palette.Id) == Share.GetMax() > 0.f);
        if (Share.X > 2.f * Share.Y) TestTrue(Name + TEXT("belongs to pale skin"), Pale.Share(Palette.Id) > Dark.Share(Palette.Id));
        if (Share.Y > 2.f * Share.X) TestTrue(Name + TEXT("belongs to dark skin"), Dark.Share(Palette.Id) > Pale.Share(Palette.Id));
    }

    struct FTone { FName Domain; const FMythicToneTuning& Tuning; float FMythicBodyShape::* Slider; };
    for (const auto& Tone : {FTone{Skin, Tuning.SkinTone, &FMythicBodyShape::SkinTone}, FTone{Personal[0], Tuning.HairTone, &FMythicBodyShape::HairTone},
                             FTone{Personal[1], Tuning.EyeTone, &FMythicBodyShape::EyeTone}}) {
        FMythicBodyShape Body;
        Body.*Tone.Slider = 1.f;
        for (const auto& Palette : Catalog->Palettes) {
            const auto Toned = Palette.Toned(Body);
            const FString Name = Palette.Id.ToString() + TEXT(" ");
            bool bChanged = false;
            const auto Check = [&](FName Parameter, float Before, float After) {
                const bool bTone = Parameter == Tone.Tuning.Parameter;
                bChanged |= bTone && After > Before;
                TestEqual(Name + TEXT("only follows its own tone"), After, bTone ? Before * (1.f + Tone.Tuning.Reach) : Before);
            };
            for (int32 Row = 0; Row < Palette.Scalars.Num(); ++Row) Check(Palette.Scalars[Row].Parameter, Palette.Scalars[Row].Value, Toned.Scalars[Row].Value);
            for (int32 Row = 0; Row < Palette.Vectors.Num(); ++Row) Check(Palette.Vectors[Row].Parameter, Palette.Vectors[Row].Value.B, Toned.Vectors[Row].Value.B);
            TestEqual(Name + TEXT("has a tone when it belongs to a person"), bChanged, Palette.Domain == Tone.Domain);
        }
    }
    return true;
}

#endif
