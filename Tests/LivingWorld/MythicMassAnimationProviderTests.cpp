#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimSequenceTransformProviderData.h"
#include "Animation/BlendProfile.h"
#include "Animation/BlendSpace.h"
#include "Animation/Skeleton.h"
#include "Character/Appearance/MythicAppearanceCatalog.h"
#include "Engine/DataTable.h"
#include "Engine/SkeletalMesh.h"
#include "Mass/MythicMassHumanoids.h"
#include "Mass/MythicMassWildlife.h"
#include "Misc/AutomationTest.h"
#include "Settings/MythicDeveloperSettings.h"
#include "World/LivingWorld/Creatures/CreatureVariationTypes.h"

namespace {
void CheckLocomotion(FAutomationTestBase& Test, const UAnimSequenceTransformProviderData& Provider,
                     int32 LayerIndex, TConstArrayView<int32> SequenceIndices, float Walk, float Run) {
    const FString Name = Provider.GetName() + TEXT(" ");
    const auto& Layers = Provider.GetLayers();
    const auto& Sequences = Provider.GetSequences();
    const auto& Spaces = Provider.GetBlendSpaces();
    if (!Test.TestEqual(Name + TEXT("layers"), Layers.Num(), 3)
        || !Test.TestEqual(Name + TEXT("locomotion blend spaces"), Spaces.Num(), 1)
        || !Test.TestNotNull(Name + TEXT("locomotion blend space"), Spaces[0].BlendSpace.Get())) return;

    const UBlendSpace& Space = *Spaces[0].BlendSpace;
    const auto& Layer = Layers[LayerIndex];
    Test.TestTrue(Name + TEXT("full-body locomotion"), Layer.BoneMaskProfileName.IsNone()
        && Layer.BlendMode == EAnimSequenceTransformProviderLayerBlendMode::Override && Layer.Weight == 1.f);
    Test.TestEqual(Name + TEXT("locomotion root contribution"), Layer.RootMotionWeight, 0.f);
    Test.TestTrue(Name + TEXT("blend skeleton"), Provider.GetSkinnedAsset()
        && Space.GetSkeleton() == Provider.GetSkinnedAsset()->GetSkeleton());
    Test.TestTrue(Name + TEXT("uses the speed axis only"), Space.GetDimensionIndices() == TArray<int32>{0});

    for (const auto& Entry : Sequences) {
        Test.TestTrue(Name + TEXT("sequence uses the mesh rig and locks its root"), Entry.Sequence
            && Entry.Sequence->GetSkeleton() == Space.GetSkeleton() && Entry.RootMotionMode == EAnimSequenceRootMotionMode::RefPose);
    }
    const float Speeds[] = {0.f, Walk, Run};
    const auto& Samples = Space.GetBlendSamples();
    if (!Test.TestEqual(Name + TEXT("idle, walk and run samples"), Samples.Num(), 3)) return;
    int32 SampleIndices[3] = {};
    for (int32 Gait = 0; Gait < 3; ++Gait) {
        const int32 Index = Samples.IndexOfByPredicate([&](const FBlendSample& Sample) {
            return FMath::IsNearlyEqual(Sample.SampleValue.X, static_cast<double>(Speeds[Gait]), 0.001);
        });
        if (!Test.TestTrue(Name + FString::Printf(TEXT("sample at %.3f cm/s"), Speeds[Gait]), Index != INDEX_NONE)) return;
        SampleIndices[Gait] = Index;
        Test.TestTrue(Name + TEXT("sample references its provider sequence"), Sequences.IsValidIndex(SequenceIndices[Gait])
            && Samples[Index].Animation == Sequences[SequenceIndices[Gait]].Sequence);
    }
    const auto Weights = Space.GetSampleWeightsAtPosition(FVector((Walk + Run) * .5f, 0, 0));
    for (const int32 Gait : {1, 2}) {
        Test.TestTrue(Name + TEXT("mid-stride blends walk and run equally"), Weights.ContainsByPredicate([&](const FWeightedBlendSample& Weight) {
            return Weight.SampleIndex == SampleIndices[Gait] && FMath::IsNearlyEqual(Weight.SampleWeight, .5f, .01f);
        }));
    }
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicFittedMassAnimationTest, "Mythic.LivingWorld.Mass.Animation.FittedProviders",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMythicFittedMassAnimationTest::RunTest(const FString& Parameters) {
    const auto* Catalog = UMythicAppearanceCatalog::Get();
    if (!TestNotNull(TEXT("Configured appearance catalog"), Catalog)) return false;
    const auto& Providers = GetDefault<UMythicMassHumanoidSettings>()->PartProviders;
    const int32 GaitSequences[] = {1, 4, 5};
    const auto* Landing = LoadObject<UAnimSequence>(nullptr,
        TEXT("/Game/Mythic/LivingWorld/Mass/Humanoids/AS_HumanoidMassLanding.AS_HumanoidMassLanding"));
    const auto* Locomotion = LoadObject<UBlendSpace>(nullptr,
        TEXT("/Game/Mythic/LivingWorld/Mass/Humanoids/BS_HumanoidMassLocomotion.BS_HumanoidMassLocomotion"));
    if (!TestNotNull(TEXT("Shared landing"), Landing) || !TestNotNull(TEXT("Shared locomotion"), Locomotion)) return false;
    TestFalse(TEXT("Landing can override the masked bones"), Landing->IsValidAdditive());
    const auto* Model = Landing->GetDataModel();
    if (!TestTrue(TEXT("Landing has a right upper-arm track"), Model && Model->IsValidBoneTrackName(TEXT("upperarm_r")))) return false;
    TArray<FTransform> Arm;
    Model->GetBoneTrackTransforms(TEXT("upperarm_r"), Arm);
    TestTrue(TEXT("Landing visibly rotates the right upper arm over the brace window"), Arm.Num() > 10
        && Arm[3].GetRotation().AngularDistance(Arm[10].GetRotation()) > FMath::DegreesToRadians(10.));

    TMap<FName, int32> PartCounts;
    TSet<const USkeletalMesh*> Meshes;
    for (const auto& Part : Catalog->Parts) {
        const FString Name = Part.Id.ToString() + TEXT(" ");
        ++PartCounts.FindOrAdd(Part.Frame);
        const auto* Ref = Providers.Find(Part.Mesh);
        auto* Mesh = Part.Mesh.LoadSynchronous();
        auto* Provider = Ref ? Ref->LoadSynchronous() : nullptr;
        if (!TestNotNull(Name + TEXT("catalog mesh"), Mesh) || !TestNotNull(Name + TEXT("configured provider"), Provider)) continue;
        Meshes.Add(Mesh);
        TestTrue(Name + TEXT("provider owns the exact fitted mesh"), Mesh == Provider->GetSkinnedAsset());
        CheckLocomotion(*this, *Provider, 1, GaitSequences, 230.f, 500.f);
        const auto& Sequences = Provider->GetSequences();
        if (!TestEqual(Name + TEXT("source sequences"), Sequences.Num(), 6) || Provider->GetNumLayers() != 3) continue;
        const auto& Layers = Provider->GetLayers();
        TestTrue(Name + TEXT("full-body idle uses the reference-pose root"), Layers[0].BoneMaskProfileName.IsNone()
            && Layers[0].Weight == 1.f && Sequences[0].RootMotionMode == EAnimSequenceRootMotionMode::RefPose);
        TestTrue(Name + TEXT("frame-specific idle"), Sequences[0].Sequence
            && Sequences[0].Sequence->GetFName() == (Part.Frame == TEXT("Female") ? TEXT("MF_Idle") : TEXT("MM_Idle")));
        TestTrue(Name + TEXT("shared locomotion"), Provider->GetBlendSpaces().Num() == 1 && Provider->GetBlendSpaces()[0].BlendSpace == Locomotion);
        TestTrue(Name + TEXT("manual landing uses shared motion and per-sequence bounds"),
            Sequences[3].Sequence == Landing && Provider->GetBoundsQuality() == EAnimSequenceBoundsQuality::PerSequence);
        const auto& Brace = Layers[2];
        TestTrue(Name + TEXT("upper-body override has no root motion"), Brace.BoneMaskProfileName == TEXT("UpperBodyMask")
            && Brace.BlendMode == EAnimSequenceTransformProviderLayerBlendMode::Override && Brace.Weight == 1.f && Brace.RootMotionWeight == 0.f);
        auto* Rig = Mesh->GetSkeleton();
        const auto* Mask = Rig ? Rig->GetBlendProfile(Brace.BoneMaskProfileName) : nullptr;
        if (!TestTrue(Name + TEXT("upper-body blend mask exists on fitted rig"), Mask && Mask->IsBlendMask())) continue;
        for (const FName Bone : {FName(TEXT("upperarm_l")), FName(TEXT("upperarm_r"))}) {
            TestTrue(Name + Bone.ToString() + TEXT(" follows landing"), Mask->GetBoneBlendScale(Bone) > 0.f);
        }
        for (const FName Bone : {FName(TEXT("pelvis")), FName(TEXT("thigh_l")), FName(TEXT("thigh_r")), FName(TEXT("foot_l")), FName(TEXT("foot_r"))}) {
            TestEqual(Name + Bone.ToString() + TEXT(" stays in locomotion"), Mask->GetBoneBlendScale(Bone), 0.f);
        }
    }
    TestTrue(TEXT("Both catalog frames are covered"), PartCounts.FindRef(TEXT("Male")) >= 12 && PartCounts.FindRef(TEXT("Female")) >= 12);
    TestEqual(TEXT("All configured fitted meshes are in the catalog"), Meshes.Num(), Providers.Num());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicWildlifeMassAnimationTest, "Mythic.LivingWorld.Mass.Animation.WildlifeProviders",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMythicWildlifeMassAnimationTest::RunTest(const FString& Parameters) {
    const auto& Providers = GetDefault<UMythicMassWildlifeSettings>()->SpeciesProviders;
    auto* Table = GetDefault<UMythicDeveloperSettings>()->CreaturePresentationTable.LoadSynchronous();
    if (!TestNotNull(TEXT("Configured creature presentation table"), Table)) return false;
    TMap<uint8, const FMythicCreaturePresentationRow*> Rows;
    Table->ForeachRow<FMythicCreaturePresentationRow>(TEXT("Mass locomotion"), [&](const FName&, const FMythicCreaturePresentationRow& Row) {
        Rows.Add(Row.SpeciesId, &Row);
    });
    const int32 GaitSequences[] = {0, 2, 3};
    TestTrue(TEXT("All eleven authored species are represented"), Providers.Num() >= 11);
    for (const auto& Pair : Providers) {
        const FString Name = FString::Printf(TEXT("Species %d "), Pair.Key);
        const auto* Row = Rows.FindRef(Pair.Key);
        const auto* Provider = Pair.Value.LoadSynchronous();
        if (!TestNotNull(Name + TEXT("presentation data"), Row) || !TestNotNull(Name + TEXT("configured provider"), Provider)) continue;
        CheckLocomotion(*this, *Provider, 2, GaitSequences, Row->WalkSpeed, Row->RunSpeed);
        const auto& Sequences = Provider->GetSequences();
        if (!TestEqual(Name + TEXT("idle, attention, walk and run sequences"), Sequences.Num(), 4) || Provider->GetNumLayers() != 3) continue;
        const auto& Attention = Provider->GetLayers()[1];
        TestTrue(Name + TEXT("attention retains its independent manual layer"), Sequences[1].Sequence
            && Sequences[1].Sequence != Sequences[0].Sequence && Attention.Weight > 0.f && Attention.Weight < 1.f && Attention.RootMotionWeight == 0.f);
    }
    return true;
}

#endif
