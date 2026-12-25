#include "Character/Appearance/MythicBodyShape.h"

#include "Algo/AllOf.h"
#include "Algo/BinarySearch.h"
#include "Character/Appearance/MythicAppearanceMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Settings/MythicPopulationSettings.h"

bool FMythicBodyShape::operator==(const FMythicBodyShape& Other) const {
    const auto IsSame = [&](const auto Slider) { return this->*Slider == Other.*Slider; };
    return BodyMassIndex == Other.BodyMassIndex && Muscle == Other.Muscle && Belly == Other.Belly && Hips == Other.Hips
        && Algo::AllOf(MythicBodyShape::FigureSliders, IsSame) && Algo::AllOf(MythicBodyShape::FaceSliders, IsSame)
        && Algo::AllOf(MythicBodyShape::PoseAndToneSliders, IsSame);
}

bool FMythicBodyShape::IsValid() const {
    const auto IsSlider = [this](const auto Slider) { return FMath::Abs(this->*Slider) <= 1.f; };
    return FMath::IsFinite(BodyMassIndex) && BodyMassIndex >= 0.f && IsSlider(&FMythicBodyShape::Muscle)
        && IsSlider(&FMythicBodyShape::Belly) && IsSlider(&FMythicBodyShape::Hips)
        && Algo::AllOf(MythicBodyShape::FigureSliders, IsSlider) && Algo::AllOf(MythicBodyShape::FaceSliders, IsSlider)
        && Algo::AllOf(MythicBodyShape::PoseAndToneSliders, IsSlider);
}

void FMythicBodyShape::ApplyTo(TConstArrayView<UMythicAppearanceMeshComponent*> Parts) const {
    const auto& Parameters = UMythicPopulationSettings::Get().BodyShapes.Material;
    TArray<const USkinnedAsset*, TInlineAllocator<16>> Worn;
    for (const auto* Part : Parts) Worn.Add(Part->GetSkeletalMeshAsset());
    for (auto* Part : Parts) {
        const auto* Shape = UMythicBodyShapeData::Find(Part->GetSkeletalMeshAsset());
        if (!Shape) continue;
        float Values[MythicBodyShape::NumFloats];
        Shape->Encode(*this, Shape->FindCovers(Worn), Values);
        const auto& Slots = Part->GetSkeletalMeshAsset()->GetMaterials();
        for (int32 Slot = 0; Slot < Slots.Num(); ++Slot) {
            auto* Material = Part->FindPaletteMaterial(Slot);
            if (!Material) Material = Part->GetPaletteMaterial(Slot, Slots[Slot].MaterialInterface.Get());
            if (!Material) continue;
            Shape->Bind(*Material);
            for (int32 Index = 0; Index < Parameters.Values.Num(); ++Index) {
                const float* Vector = Values + 4 * Index;
                Material->SetVectorParameterValue(Parameters.Values[Index],
                    FLinearColor(Vector[0], Vector[1], Vector[2], Vector[3]));
            }
        }
    }
}

const UMythicBodyShapeData* UMythicBodyShapeData::Find(const USkinnedAsset* Mesh) {
    const auto* Holder = Cast<IInterface_AssetUserData>(Mesh);
    const auto* Data = Holder ? Holder->GetAssetUserDataArray() : nullptr;
    if (!Data) return nullptr;
    for (const auto* Entry : *Data) {
        if (const auto* Shape = Cast<UMythicBodyShapeData>(Entry)) return Shape->Texture ? Shape : nullptr;
    }
    return nullptr;
}

uint32 UMythicBodyShapeData::FindCovers(TConstArrayView<const USkinnedAsset*> Worn) const {
    uint32 Covers = 0;
    for (const auto* Mesh : Worn) {
        const int32 Cover = Mesh ? CoveredBy.Find(Mesh->GetFName()) : INDEX_NONE;
        if (Cover != INDEX_NONE) Covers |= 1u << Cover;
    }
    return Covers;
}

void UMythicBodyShapeData::Bind(UMaterialInstanceDynamic& Material) const {
    const auto& Parameters = UMythicPopulationSettings::Get().BodyShapes.Material;
    Material.SetTextureParameterValue(Parameters.Shapes, Texture);
    Material.SetVectorParameterValue(Parameters.Layout,
        FLinearColor(RowsPerBlock, BodyMassIndices.Num(), NumFaceSliders ? NumBlocks() - NumFaceSliders : 0, DrawLayer));
}

void UMythicBodyShapeData::Encode(const FMythicBodyShape& Body, uint32 Covers, TArrayView<float> Out) const {
    check(Out.Num() == MythicBodyShape::NumFloats && !BodyMassIndices.IsEmpty());
    const auto& Tuning = UMythicPopulationSettings::Get().BodyShapes;
    const bool bSculpted = Body.BodyMassIndex <= 0.f;
    MythicBodyShape::FMaterialValues Values;
    Values.Weight = -1.f;
    if (!bSculpted) {
        const int32 Upper = FMath::Clamp(Algo::UpperBound(BodyMassIndices, Body.BodyMassIndex), 1, BodyMassIndices.Num() - 1);
        const float Low = BodyMassIndices[Upper - 1];
        Values.Weight = Upper - 1 + FMath::Clamp((Body.BodyMassIndex - Low) / (BodyMassIndices[Upper] - Low), 0.f, 1.f);
    }
    const float Strength = bSculpted ? 1.f : Tuning.ShareAt(Tuning.MuscleByWeight, Body.BodyMassIndex);
    const float Figure = bSculpted ? 1.f : Tuning.ShareAt(Tuning.FigureByWeight, Body.BodyMassIndex);
    Values.Muscle = Body.Muscle * Strength;
    Values.Belly = Body.Belly * Figure;
    Values.Hips = Body.Hips * Figure;
    uint8 Bytes[UE_ARRAY_COUNT(Values.Packed) * MythicBodyShape::BytesPerFloat] = {static_cast<uint8>(Covers)};
    uint8* Next = Bytes + 1;
    const auto Pack = [&](TConstArrayView<float FMythicBodyShape::*> Sliders, float Share) {
        for (const auto Slider : Sliders) {
            const float Value = FMath::Clamp(Body.*Slider * Share, -1.f, 1.f);
            *Next++ = static_cast<uint8>(static_cast<int8>(FMath::RoundToInt(Value * MythicBodyShape::SliderSteps)));
        }
    };
    Pack(MythicBodyShape::FigureSliders, Strength);
    Pack(MythicBodyShape::FaceSliders, 1.f);
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(Values.Packed); ++Index) {
        const uint8* Triple = Bytes + Index * MythicBodyShape::BytesPerFloat;
        Values.Packed[Index] = Triple[0] | Triple[1] << 8 | Triple[2] << 16;
    }
    FMemory::Memcpy(Out.GetData(), &Values, sizeof(Values));
}
