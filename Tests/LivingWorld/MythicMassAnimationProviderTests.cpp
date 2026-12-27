#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Settings/MythicPopulationSettings.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimSequenceTransformProviderData.h"
#include "Animation/BlendProfile.h"
#include "Animation/BlendSpace.h"
#include "Animation/Skeleton.h"
#include "AnimationRuntime.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Character/Appearance/MythicAppearanceCatalog.h"
#include "Engine/DataTable.h"
#include "Mass/MythicMassPlayback.h"
#include "Mass/MythicNpcPresentation.h"
#include "Materials/Material.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/AutomationTest.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindTypes.h"

namespace {
bool MatchesSwing(FAutomationTestBase& Test, const FAnimSegment& Segment, const UAnimSequence& Fitted, float Start, float End) {
    const auto* Source = Cast<UAnimSequence>(Segment.GetAnimReference().Get());
    const auto* Original = Source ? Source->GetDataModel() : nullptr;
    const auto* Clip = Fitted.GetDataModel();
    if (!Original || !Clip || Fitted.IsValidAdditive()
        || !FMath::IsNearlyEqual(Fitted.GetPlayLength(), Segment.AnimEndTime - Segment.AnimStartTime, UE_KINDA_SMALL_NUMBER)) return false;

    // Section markers snap independently of segment cuts. Neither edge may drift by a source frame.
    const double SourceFrame = Original->GetFrameRate().AsInterval() / FMath::Abs(Segment.GetValidPlayRate());
    if (FMath::Abs(Start - Segment.StartPos) >= SourceFrame
        || FMath::Abs(End - Segment.StartPos - Segment.GetLength()) >= SourceFrame) return false;
    // The fitted rig adjusts limb lengths, so compare joint rotations in the actual montage window.
    for (const FName Joint : {FName(TEXT("pelvis")), FName(TEXT("spine_03")), FName(TEXT("upperarm_r")),
                              FName(TEXT("lowerarm_r")), FName(TEXT("hand_r")), FName(TEXT("hand_l"))}) {
        if (!Original->IsValidBoneTrackName(Joint) || !Clip->IsValidBoneTrackName(Joint)) return false;
        for (int32 Key = 0; Key <= Clip->GetNumberOfFrames(); ++Key) {
            const double At = Clip->GetFrameRate().AsSeconds(FFrameNumber(Key)) + Segment.AnimStartTime;
            const auto Frame = Original->GetFrameRate().AsFrameTime(At);
            const auto A = Original->EvaluateBoneTrackTransform(Joint, Frame, Source->Interpolation);
            const auto B = Clip->GetBoneTrackTransform(Joint, FFrameNumber(Key));
            const double Angle = A.GetRotation().GetNormalized().AngularDistance(B.GetRotation().GetNormalized());
            if (FMath::RadiansToDegrees(Angle) > .1) {
                Test.AddError(FString::Printf(TEXT("%s key %d %s rotation differs by %.5f degrees"),
                    *Fitted.GetName(), Key, *Joint.ToString(), FMath::RadiansToDegrees(Angle)));
                return false;
            }
        }
    }
    return true;
}

constexpr const TCHAR* BodyBones[] = {TEXT("spine_01"), TEXT("neck_01"), TEXT("upperarm_l"), TEXT("upperarm_r")};

void CheckBodyLayer(FAutomationTestBase& Test, const UAnimSequenceTransformProviderData& Provider, const UAnimSequence& LongLegs, const UAnimSequence& ShortLegs) {
    const FString Name = Provider.GetName() + TEXT(" ");
    FMythicNpcGait Gait;
    if (!Test.TestTrue(Name + TEXT("has a layer that fits clips to the body"), MythicNpcPlayback::ConfigureGait(Provider, Gait) && Gait.BodyLayer != INDEX_NONE)) return;
    const auto& Layer = Provider.GetLayers()[Gait.BodyLayer];
    Test.TestTrue(Name + TEXT("body layer uses the shared clips without root motion"), Provider.GetSequences()[Gait.LongLegsSequence].Sequence == &LongLegs
        && Provider.GetSequences()[Gait.ShortLegsSequence].Sequence == &ShortLegs && Layer.Weight == 1.f && Layer.RootMotionWeight == 0.f);
    auto* Rig = Provider.GetSkinnedAsset()->GetSkeleton();
    const auto* Mask = Rig ? Rig->GetBlendProfile(Layer.BoneMaskProfileName) : nullptr;
    if (!Test.TestTrue(Name + TEXT("body layer has a bone mask"), Mask && Mask->IsBlendMask())) return;
    // An unmasked bone would add its bind length a second time and stretch the body.
    const auto& Bones = Rig->GetReferenceSkeleton();
    for (int32 Bone = 0; Bone < Bones.GetNum(); ++Bone) {
        const FName BoneName = Bones.GetBoneName(Bone);
        const bool bMoves = Algo::AnyOf(BodyBones, [&](const TCHAR* Moved) { return BoneName == Moved; });
        if (Mask->GetBoneBlendScale(Bone) != (bMoves ? 1.f : 0.f)) {
            Test.AddError(Name + TEXT("body mask should only cover the back, neck and upper arms, check ") + BoneName.ToString());
        }
    }
    // The clips' own skeleton has to set the bone lengths. Otherwise the layer adds the bind length of the masked bones too.
    for (const auto* Clip : {&LongLegs, &ShortLegs}) {
        const auto* ClipRig = Clip->GetSkeleton();
        if (!Test.TestNotNull(Name + TEXT("body clip has a skeleton"), ClipRig)) return;
        for (const TCHAR* Bone : BodyBones) {
            const auto Length = FAnimationRuntime::GetBoneTranslationRetargetingMode(Rig->GetUseRetargetModesFromCompatibleSkeleton(),
                ClipRig->GetReferenceSkeleton().FindBoneIndex(Bone), Bones.FindBoneIndex(Bone), ClipRig, Rig, false);
            Test.TestTrue(Name + Clip->GetName() + TEXT(" keeps the length of ") + Bone, Length == EBoneTranslationRetargetingMode::Animation);
        }
    }
}

/** Size that the crowd shader gives each body bone. The engine stores an additive size as one less than its key. */
bool CheckBodyClip(FAutomationTestBase& Test, const UAnimSequence* Clip, float& OutBack) {
    const FString Name = GetNameSafe(Clip) + TEXT(" ");
    if (!Test.TestTrue(Name + TEXT("is additive"), Clip && Clip->IsValidAdditive())) return false;
    const auto* Model = Clip->GetDataModel();
    TArray<FName> Tracks;
    Model->GetBoneTrackNames(Tracks);
    if (!Test.TestEqual(Name + TEXT("only moves the back, neck and upper arms"), Tracks.Num(), int32(UE_ARRAY_COUNT(BodyBones)))) return false;
    for (const TCHAR* Bone : BodyBones) {
        TArray<FTransform> Keys;
        Model->GetBoneTrackTransforms(Bone, Keys);
        if (!Test.TestTrue(Name + TEXT("has keys for ") + Bone, Keys.Num() > 1)) return false;
        const auto& Rest = Clip->GetSkeleton()->GetReferenceSkeleton();
        const auto Bind = Rest.GetRefBonePose()[Rest.FindBoneIndex(Bone)].GetTranslation();
        Test.TestTrue(Name + TEXT("never moves ") + Bone, Algo::AllOf(Keys, [&](const FTransform& Key) { return Key.GetTranslation().Equals(Bind, .001); }));
        const float First = Keys[0].GetScale3D().X - 1., Last = Keys.Last().GetScale3D().X - 1.;
        if (FName(Bone) == BodyBones[0]) OutBack = First;
        else Test.TestEqual(Name + TEXT("keeps the size beyond the back for ") + Bone, First * OutBack, 1.f, .001f);
        Test.TestEqual(Name + TEXT("ends at the normal size for ") + Bone, Last, 1.f, .001f);
        const bool bArm = FName(Bone) == TEXT("upperarm_l") || FName(Bone) == TEXT("upperarm_r");
        Test.TestEqual(Name + TEXT("ends with only the arms turned, check ") + Bone,
            Keys[0].GetRotation().AngularDistance(Keys.Last().GetRotation()) > FMath::DegreesToRadians(10.), bArm);
    }
    return true;
}

void CheckLocomotion(FAutomationTestBase& Test, const UAnimSequenceTransformProviderData& Provider, int32 NumLayers,
                     int32 LayerIndex, TConstArrayView<int32> SequenceIndices, float Walk, float Run) {
    const FString Name = Provider.GetName() + TEXT(" ");
    const auto& Layers = Provider.GetLayers();
    const auto& Sequences = Provider.GetSequences();
    const auto& Spaces = Provider.GetBlendSpaces();
    if (!Test.TestEqual(Name + TEXT("layers"), Layers.Num(), NumLayers)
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
        const auto* Rig = Entry.Sequence ? Entry.Sequence->GetSkeleton() : nullptr;
        const bool bFits = Rig && (Rig == Space.GetSkeleton() || (Entry.Sequence->IsValidAdditive() && Space.GetSkeleton()->IsCompatibleForEditor(Rig)));
        Test.TestTrue(Name + TEXT("sequence fits the mesh rig and locks its root"), bFits && Entry.RootMotionMode == EAnimSequenceRootMotionMode::RefPose);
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
    const auto& Providers = UMythicPopulationSettings::Get().PartProviders;
    const auto& Events = UMythicPopulationSettings::Get().LayersFor(EMythicNpcRig::Modular);
    const auto* Montage = LoadObject<UAnimMontage>(nullptr, TEXT("/Game/Mythic/Anims/AM_AxeAttack.AM_AxeAttack"));
    if (!TestTrue(TEXT("NPC melee sections map to animation variants"), Montage && !Montage->SlotAnimTracks.IsEmpty()
        && Events.Swing.VariantCount == Montage->GetNumSections())) return false;
    const int32 GaitSequences[] = {1, 4, 5};
    const auto* Landing = LoadObject<UAnimSequence>(nullptr,
        TEXT("/Game/Mythic/LivingWorld/Mass/Humanoids/AS_HumanoidMassLanding.AS_HumanoidMassLanding"));
    const auto* Locomotion = LoadObject<UBlendSpace>(nullptr,
        TEXT("/Game/Mythic/LivingWorld/Mass/Humanoids/BS_HumanoidMassLocomotion.BS_HumanoidMassLocomotion"));
    const auto* LongLegs = LoadObject<UAnimSequence>(nullptr,
        TEXT("/Game/Mythic/LivingWorld/Mass/Humanoids/AS_HumanoidMassLongLegs.AS_HumanoidMassLongLegs"));
    const auto* ShortLegs = LoadObject<UAnimSequence>(nullptr,
        TEXT("/Game/Mythic/LivingWorld/Mass/Humanoids/AS_HumanoidMassShortLegs.AS_HumanoidMassShortLegs"));
    float ShortBack = 1.f, LongBack = 1.f;
    if (!TestNotNull(TEXT("Shared landing"), Landing) || !TestNotNull(TEXT("Shared locomotion"), Locomotion)
        || !CheckBodyClip(*this, LongLegs, ShortBack) || !CheckBodyClip(*this, ShortLegs, LongBack)) return false;
    TestTrue(TEXT("Long legs come with a short back and short legs with a long one"), ShortBack < 1.f && FMath::IsNearlyEqual(ShortBack + LongBack, 2.f, .001f));
    TestFalse(TEXT("Landing can override the masked bones"), Landing->IsValidAdditive());
    const auto* Model = Landing->GetDataModel();
    if (!TestTrue(TEXT("Landing has a right upper-arm track"), Model && Model->IsValidBoneTrackName(TEXT("upperarm_r")))) return false;
    TArray<FTransform> Arm;
    Model->GetBoneTrackTransforms(TEXT("upperarm_r"), Arm);
    TestTrue(TEXT("Landing visibly rotates the right upper arm over the brace window"), Arm.Num() > 10
        && Arm[3].GetRotation().AngularDistance(Arm[10].GetRotation()) > FMath::DegreesToRadians(10.));

    const int32 Seated = UMythicPopulationSettings::Get().Presentation.SeatedSequence;
    TArray<const UAnimSequence*> Swings;
    Swings.SetNumZeroed(Montage->GetNumSections());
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
        CheckLocomotion(*this, *Provider, 4, 1, GaitSequences, 230.f, 500.f);
        CheckBodyLayer(*this, *Provider, *LongLegs, *ShortLegs);
        if (Part.Region == TEXT("Head")) {
            TArray<FTransform> Pose;
            FAnimationRuntime::FillUpComponentSpaceTransforms(Mesh->GetRefSkeleton(), Mesh->GetRefSkeleton().GetRefBonePose(), Pose);
            const auto HeightOf = [&](const TCHAR* Bone) { return Pose[Mesh->GetRefSkeleton().FindBoneIndex(Bone)].GetLocation().Z; };
            const auto Bounds = Mesh->GetImportedBounds();
            const float Change = (1.f - ShortBack) * (HeightOf(BodyBones[1]) - HeightOf(BodyBones[0])) / (Bounds.Origin.Z + Bounds.BoxExtent.Z);
            TestEqual(Name + TEXT("leg reach matches the clips, so everybody keeps their height"), UMythicPopulationSettings::Get().BodyShapes.LegReach, Change, .004f);
        }
        const auto& Sequences = Provider->GetSequences();
        if (!TestTrue(Name + TEXT("combat clips"), Sequences.IsValidIndex(Events.Death.SequenceIndex)
            && Sequences.IsValidIndex(Events.Flinch.SequenceIndex) && Sequences.IsValidIndex(3)) || Provider->GetNumLayers() != 4) continue;
        for (int32 Index = 0; Index < Montage->GetNumSections(); ++Index) {
            float Start, End;
            Montage->GetSectionStartAndEndTime(Index, Start, End);
            const auto* Segment = Montage->SlotAnimTracks[0].AnimTrack.GetSegmentAtTime((Start + End) * .5f);
            const int32 Slot = Events.Swing.SequenceIndex + Index;
            const auto* Clip = Sequences.IsValidIndex(Slot) ? Sequences[Slot].Sequence.Get() : nullptr;
            if (!TestNotNull(Name + TEXT("equipped swing"), Clip)) continue;
            if (Swings[Index]) {
                TestTrue(Name + TEXT("all outfit parts follow the same swing"), Swings[Index] == Clip);
                continue;
            }
            Swings[Index] = Clip;
            TestTrue(Clip->GetName() + TEXT(" follows the montage cut used in play"), Segment
                && MatchesSwing(*this, *Segment, *Clip, Start, End));
        }
        TestTrue(Name + TEXT("has a whole pose for sitting on a mount"), Sequences.IsValidIndex(Seated) && Sequences[Seated].Sequence
            && !Sequences[Seated].Sequence->IsValidAdditive() && Sequences[Seated].Sequence != Sequences[0].Sequence);
        const auto* Hit = Sequences[Events.Flinch.SequenceIndex].Sequence.Get();
        const auto* Fall = Sequences[Events.Death.SequenceIndex].Sequence.Get();
        TestTrue(Name + TEXT("distinct non-additive reactions"), Hit && Fall && Hit != Fall && Hit != Landing && Fall != Landing
            && !Hit->IsValidAdditive() && !Fall->IsValidAdditive());
        const auto& Layers = Provider->GetLayers();
        TestTrue(Name + TEXT("full-body idle uses the reference-pose root"), Layers[0].BoneMaskProfileName.IsNone()
            && Layers[0].Weight == 1.f && Sequences[0].RootMotionMode == EAnimSequenceRootMotionMode::RefPose);
        TestTrue(Name + TEXT("frame-specific idle"), Sequences[0].Sequence
            && Sequences[0].Sequence->GetFName() == (Part.Frame == TEXT("Female") ? TEXT("MF_Idle") : TEXT("MM_Idle")));
        TestTrue(Name + TEXT("shared locomotion"), Provider->GetBlendSpaces().Num() == 1 && Provider->GetBlendSpaces()[0].BlendSpace == Locomotion);
        TestTrue(Name + TEXT("manual landing uses shared motion"), Sequences[3].Sequence == Landing);
        TestTrue(Name + TEXT("bounds allow for the additive arms"), Provider->GetBoundsQuality() != EAnimSequenceBoundsQuality::PerSequence);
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPackCoverageTest, "Mythic.Arch.Art.PackCoverage",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMythicPackCoverageTest::RunTest(const FString&) {
    // Modular shells and habitat variants share a skeleton. Count each source rig once.
    auto& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    Registry.SearchAllAssets(true);
    FARFilter Filter;
    Filter.PackagePaths.Add(TEXT("/Game/StylizedCreaturesBundle/Meshes"));
    Filter.ClassPaths.Add(USkeleton::StaticClass()->GetClassPathName());
    Filter.bRecursivePaths = true;
    TArray<FAssetData> Rigs;
    Registry.GetAssets(Filter, Rigs);
    TestTrue(TEXT("All 21 N-Hance rigs are installed"), Rigs.Num() >= 21);

    const auto CheckMaterial = [this](const UMaterialInterface* Material) {
        const auto* Master = Material ? Material->GetMaterial() : nullptr;
        TestTrue(GetNameSafe(Material) + TEXT(" supports instanced skinning"), Master && Master->GetUsageByFlag(MATUSAGE_InstancedSkinnedMesh));
    };
    TSet<const USkeletalMesh*> Checked;
    const auto CheckMesh = [&](const USkeletalMesh* Mesh) {
        if (!Mesh || Checked.Contains(Mesh)) return;
        Checked.Add(Mesh);
        const auto* LOD = Mesh->GetLODInfo(0);
        TestTrue(Mesh->GetName() + TEXT(" is built for instancing"), LOD && LOD->BuildSettings.bOptimizeForInstancing);
        if (const auto* Render = Mesh->GetResourceForRendering()) {
            TestTrue(Mesh->GetName() + TEXT(" has a unified bone map"), Render->HasUnifiedBoneMap());
        }
        for (const auto& Slot : Mesh->GetMaterials()) CheckMaterial(Slot.MaterialInterface);
    };
    TSet<FName> Presented;
    for (const auto& Entry : MythicNpcSpawner::GetKinds().Definitions) {
        const auto& Kind = *Entry.Get();
        if (Kind.Presentation.Provider.IsNull()) continue;
        const auto* Mesh = Kind.Body.Rig.Get();
        const auto* Provider = Kind.Presentation.Provider.LoadSynchronous();
        if (Mesh && Mesh->GetSkeleton() && Provider && Provider->GetSkinnedAsset() == Mesh) {
            Presented.Add(Mesh->GetSkeleton()->GetOutermost()->GetFName());
            CheckMesh(Mesh);
            for (const auto& Coat : Kind.Presentation.Variation.Coats) {
                for (const auto& Material : Coat.Materials) CheckMaterial(Material);
                if (Coat.Shape.IsNull()) continue;
                const auto* Shape = Coat.Shape.LoadSynchronous();
                const auto* Variant = Shape ? Cast<USkeletalMesh>(Shape->GetSkinnedAsset()) : nullptr;
                if (TestNotNull(TEXT("Alternate shape must resolve to a skinned mesh"), Variant)) CheckMesh(Variant);
            }
        }
    }
    for (const auto& Rig : Rigs) {
        if (!Presented.Contains(Rig.PackageName)) AddError(Rig.PackageName.ToString() + TEXT(" has no playable Mass kind."));
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNpcRigAnimationTest, "Mythic.LivingWorld.Mass.Animation.NpcProviders",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMythicNpcRigAnimationTest::RunTest(const FString& Parameters) {
    const auto& Kinds = MythicNpcSpawner::GetKinds();
    const int32 GaitSequences[] = {0, 2, 3};
    TestTrue(TEXT("The shipped catalog includes Mass providers"), Kinds.Providers > 0);
    for (const auto& Definition : Kinds.Definitions) {
        const auto* Row = &Definition->Presentation;
        if (Row->Provider.IsNull()) continue;
        const auto& Body = Definition->Body;
        const FString Name = Definition->Profile.KindTag.ToString() + TEXT(" ");
        const auto* Provider = Row->Provider.LoadSynchronous();
        if (!TestNotNull(Name + TEXT("configured provider"), Provider)) continue;
        CheckLocomotion(*this, *Provider, 3, 2, GaitSequences, Row->WalkSpeed, Row->RunSpeed);
        const auto& Sequences = Provider->GetSequences();
        const auto& Events = UMythicPopulationSettings::Get().LayersFor(EMythicNpcRig::SingleMesh);
        if (!TestTrue(Name + TEXT("movement and combat sequences"), Provider->GetSkinnedAsset() == Body.Rig.Get() && Sequences.IsValidIndex(3)
            && Sequences.IsValidIndex(Events.Flinch.SequenceIndex) && Sequences.IsValidIndex(Events.Death.SequenceIndex))
            || Provider->GetNumLayers() != 3) continue;
        const auto* Hit = Sequences[Events.Flinch.SequenceIndex].Sequence.Get();
        TestTrue(Name + TEXT("hit is separate from attention and death"), Hit && Hit != Sequences[1].Sequence && Hit != Body.Death.Get());
        TestTrue(Name + TEXT("same death clip at every distance"), Body.Death.Get()
            && Sequences[Events.Death.SequenceIndex].Sequence.Get() == Body.Death.Get());
        if (Body.Strike.Get()) {
            TestTrue(Name + TEXT("strike matches the damage window"), Sequences.IsValidIndex(Events.Swing.SequenceIndex)
                && Sequences[Events.Swing.SequenceIndex].Sequence.Get() == Body.Strike.Get());
        }
        const auto& Attention = Provider->GetLayers()[1];
        TestTrue(Name + TEXT("attention retains its independent manual layer"), Sequences[1].Sequence
            && Sequences[1].Sequence != Sequences[0].Sequence && Attention.Weight > 0.f && Attention.Weight < 1.f && Attention.RootMotionWeight == 0.f);
    }
    return true;
}

#endif
