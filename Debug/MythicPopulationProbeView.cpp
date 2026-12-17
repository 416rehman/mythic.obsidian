#include "Debug/MythicPopulationProbeView.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Animation/AnimSequence.h"
#include "Animation/AnimSequenceTransformProviderData.h"
#include "Animation/Skeleton.h"
#include "Character/Appearance/MythicAppearanceCatalog.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Mass/MythicNpcPresentation.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Replication/MythicNpcReplication.h"
#include "MassEntitySubsystem.h"
#include "MassRepresentationSubsystem.h"
#include "Player/MythicOcclusionMaterialCameraNode.h"
#include "Settings/MythicPopulationSettings.h"

namespace MythicPopulationProbe {

void VectorField(FJsonObject& Object, const TCHAR* Key, const FVector& Value);
void Outfit(FJsonObject& Out, const FMythicAppearancePublicState& State);

static void ColorField(FJsonObject& Out, FName Name, const FLinearColor& Color) {
    Out.SetArrayField(Name.ToString(), {MakeShared<FJsonValueNumber>(Color.R), MakeShared<FJsonValueNumber>(Color.G),
        MakeShared<FJsonValueNumber>(Color.B), MakeShared<FJsonValueNumber>(Color.A)});
}

static void SamplePaletteCatalog(FJsonObject& Out, const UMythicAppearanceCatalog& Catalog) {
    auto Schema = MakeShared<FJsonObject>();
    auto Palettes = MakeShared<FJsonObject>();
    for (const auto& Palette : Catalog.Palettes) {
        auto Values = MakeShared<FJsonObject>();
        for (const auto& P : Palette.Scalars) Values->SetNumberField(P.Parameter.ToString(), P.Value);
        for (const auto& P : Palette.Vectors) ColorField(*Values, P.Parameter, P.Value);
        Palettes->SetObjectField(Palette.Domain.ToString() / Palette.Id.ToString(), Values);
    }
    Schema->SetObjectField(TEXT("palettes"), Palettes);
    auto Definitions = MakeShared<FJsonObject>();
    for (const auto& Definition : Catalog.Parts) {
        auto Part = MakeShared<FJsonObject>();
        Part->SetStringField(TEXT("mesh"), Definition.Mesh.ToSoftObjectPath().ToString());
        TArray<TSharedPtr<FJsonValue>> Bindings;
        for (const auto& Binding : Definition.Materials) {
            auto Row = MakeShared<FJsonObject>();
            Row->SetStringField(TEXT("slot"), Binding.Slot.ToString());
            Row->SetStringField(TEXT("channel"), Binding.Channel.ToString());
            Row->SetStringField(TEXT("domain"), Binding.PaletteDomain.ToString());
            Row->SetStringField(TEXT("source"), Binding.Material.ToSoftObjectPath().ToString());
            Bindings.Add(MakeShared<FJsonValueObject>(Row));
        }
        Part->SetArrayField(TEXT("bindings"), Bindings);
        Definitions->SetObjectField(Definition.Id.ToString(), Part);
    }
    Schema->SetObjectField(TEXT("parts"), Definitions);
    auto Adapters = MakeShared<FJsonObject>();
    for (const auto& Pair : UMythicPopulationSettings::Get().PaletteMaterials) {
        Adapters->SetStringField(Pair.Key.ToSoftObjectPath().ToString(), Pair.Value.ToSoftObjectPath().ToString());
    }
    Schema->SetObjectField(TEXT("material_adapters"), Adapters);
    TArray<TSharedPtr<FJsonValue>> Vectors, Scalars;
    for (FName Name : MythicMassPalette::VectorNames) Vectors.Add(MakeShared<FJsonValueString>(Name.ToString()));
    for (FName Name : MythicMassPalette::ScalarNames) Scalars.Add(MakeShared<FJsonValueString>(Name.ToString()));
    Schema->SetArrayField(TEXT("vectors"), Vectors);
    Schema->SetArrayField(TEXT("scalars"), Scalars);
    Out.SetObjectField(TEXT("palette_catalog"), Schema);
}

static TArray<TSharedPtr<FJsonValue>> SampleMaterials(const UMeshComponent& Mesh, const USkinnedAsset& Asset) {
    TArray<TSharedPtr<FJsonValue>> Slots;
    for (int32 I = 0; I < Mesh.GetNumMaterials(); ++I) {
        auto Slot = MakeShared<FJsonObject>();
        const UMaterialInterface* Material = Mesh.GetMaterial(I);
        const auto* Dynamic = Cast<UMaterialInstanceDynamic>(Material);
        Slot->SetBoolField(TEXT("dynamic"), Dynamic != nullptr);
        Slot->SetStringField(TEXT("asset"), GetPathNameSafe(Dynamic ? Dynamic->Parent.Get() : Material));
        if (Asset.GetMaterials().IsValidIndex(I)) {
            const auto& Source = Asset.GetMaterials()[I];
            Slot->SetStringField(TEXT("slot"), Source.MaterialSlotName.ToString());
            Slot->SetStringField(TEXT("mesh_default"), GetPathNameSafe(Source.MaterialInterface.Get()));
        }
        TArray<TSharedPtr<FJsonValue>> Parents;
        for (const UMaterialInterface* Parent = Dynamic ? Dynamic->Parent.Get() : Material; Parent;) {
            Parents.Add(MakeShared<FJsonValueString>(Parent->GetPathName()));
            const auto* Instance = Cast<UMaterialInstance>(Parent);
            Parent = Instance ? Instance->Parent.Get() : nullptr;
        }
        Slot->SetArrayField(TEXT("source_chain"), Parents);
        float Mask = 0;
        if (Material && Material->GetScalarParameterValue(MythicMassPalette::SlotMaskParameter, Mask)) Slot->SetNumberField(TEXT("slot_mask"), Mask);
        if (Dynamic) {
            auto Scalars = MakeShared<FJsonObject>();
            for (const auto& Param : Dynamic->ScalarParameterValues) {
                Scalars->SetNumberField(Param.ParameterInfo.Name.ToString(), Param.ParameterValue);
            }
            Slot->SetObjectField(TEXT("scalars"), Scalars);
            auto Vectors = MakeShared<FJsonObject>();
            for (const auto& Param : Dynamic->VectorParameterValues) ColorField(*Vectors, Param.ParameterInfo.Name, Param.ParameterValue);
            Slot->SetObjectField(TEXT("vectors"), Vectors);
        }
        Slots.Add(MakeShared<FJsonValueObject>(Slot));
    }
    return Slots;
}

static void SequenceFeet(FJsonObject& Row, const UAnimSequence& Sequence, double Position, const FTransform& WorldTransform) {
    const USkeleton* Skeleton = Sequence.GetSkeleton();
    if (!Skeleton || Sequence.GetPlayLength() <= 0.f) {
        return;
    }
    const FReferenceSkeleton& Ref = Skeleton->GetReferenceSkeleton();
    const FAnimExtractContext Context(FMath::Clamp(Position, 0., double(Sequence.GetPlayLength())));
    for (const FName Name : {FName(TEXT("foot_l")), FName(TEXT("foot_r"))}) {
        int32 Bone = Ref.FindBoneIndex(Name);
        if (Bone == INDEX_NONE) {
            continue;
        }
        FTransform Foot = FTransform::Identity;
        for (; Bone != INDEX_NONE; Bone = Ref.GetParentIndex(Bone)) {
            FTransform Local;
            Sequence.GetBoneTransform(Local, FSkeletonPoseBoneIndex(Bone), Context, false);
            Foot *= Local;
        }
        VectorField(Row, *Name.ToString(), (Foot * WorldTransform).GetLocation());
    }
}

// Copy engine values during the frame. The report writer can then expand every track without blocking the next pose.
struct FLayerSample {
    int32 Mode;
    int32 SequenceIndex;
    int32 BlendSpace;
    float Weight;
    double Position;
    FVector2f Input = FVector2f::ZeroVector;
    FString Sequence;
    TSharedPtr<FJsonObject> Feet;
};

struct FTrackSample {
    FString Asset;
    FVector Location;
    uint32 Component;
    int32 Descriptor;
    int32 Primitive;
    int32 Track;
    bool bRendered;
    bool bVisible;
    bool bHasCustom;
    float Custom[MythicMassPalette::NumFloats];
    TArray<FLayerSample> Layers;

    void CaptureLayers(const UAnimSequenceTransformProviderDataInstance& Player, const FTransform& Transform, bool bSampleFeet) {
        Layers.Reserve(Player.GetNumLayers());
        for (int32 Index = 0; Index < Player.GetNumLayers(); ++Index) {
            auto& Layer = Layers.AddDefaulted_GetRef();
            Layer.Mode = static_cast<int32>(Player.GetTrackMode(Track, Index));
            Layer.SequenceIndex = Player.GetSequenceIndex(Track, Index);
            Layer.BlendSpace = Player.GetBlendSpaceIndex(Track, Index);
            Layer.Weight = Player.GetLayerWeight(Track, Index);
            Layer.Position = Player.GetPosition(Track, Index).TargetPosition;
            if (Layer.BlendSpace != INDEX_NONE) Layer.Input = Player.GetBlendSpacePosition(Track, Index);
            if (!Player.GetSequences().IsValidIndex(Layer.SequenceIndex)) continue;
            const UAnimSequence* Clip = Player.GetSequences()[Layer.SequenceIndex].Sequence;
            if (!Clip) continue;
            Layer.Sequence = Clip->GetPathName();
            if (Index == 0 && bSampleFeet) {
                Layer.Feet = MakeShared<FJsonObject>();
                SequenceFeet(*Layer.Feet, *Clip, Layer.Position, Transform);
            }
        }
    }

    TSharedPtr<FJsonValue> Encode() const {
        auto Part = MakeShared<FJsonObject>();
        Part->SetStringField(TEXT("asset"), Asset);
        Part->SetNumberField(TEXT("track"), Track);
        Part->SetBoolField(TEXT("render_state"), bRendered);
        Part->SetBoolField(TEXT("visible"), bVisible);
        VectorField(*Part, TEXT("world"), Location);
        Part->SetNumberField(TEXT("component"), Component);
        Part->SetNumberField(TEXT("descriptor"), Descriptor);
        Part->SetNumberField(TEXT("primitive"), Primitive);
        if (bHasCustom) {
            TArray<TSharedPtr<FJsonValue>> Floats;
            Floats.Reserve(UE_ARRAY_COUNT(Custom));
            for (float Value : Custom) Floats.Add(MakeShared<FJsonValueNumber>(Value));
            Part->SetArrayField(TEXT("custom"), MoveTemp(Floats));
        }
        TArray<TSharedPtr<FJsonValue>> Values;
        Values.Reserve(Layers.Num());
        for (const FLayerSample& Sample : Layers) {
            auto Layer = MakeShared<FJsonObject>();
            Layer->SetNumberField(TEXT("layer"), Values.Num());
            Layer->SetNumberField(TEXT("mode"), Sample.Mode);
            Layer->SetNumberField(TEXT("sequence_index"), Sample.SequenceIndex);
            Layer->SetNumberField(TEXT("blend_space"), Sample.BlendSpace);
            Layer->SetNumberField(TEXT("position"), Sample.Position);
            Layer->SetNumberField(TEXT("weight"), Sample.Weight);
            if (Sample.BlendSpace != INDEX_NONE) {
                Layer->SetNumberField(TEXT("blend_x"), Sample.Input.X);
                Layer->SetNumberField(TEXT("blend_y"), Sample.Input.Y);
            }
            if (!Sample.Sequence.IsEmpty()) Layer->SetStringField(TEXT("sequence_asset"), Sample.Sequence);
            if (Sample.Feet) Layer->SetObjectField(TEXT("base_clip_feet_world"), Sample.Feet);
            Values.Add(MakeShared<FJsonValueObject>(Layer));
        }
        Part->SetArrayField(TEXT("layers"), MoveTemp(Values));
        return MakeShared<FJsonValueObject>(Part);
    }
};

struct FVisualSample {
    FMythicNpcFrame Frame;
    FVector Location;
    bool bVisible = false;
    int32 Gait = INDEX_NONE;
    int32 Descriptors = INDEX_NONE;
    TArray<FTrackSample> Tracks;
};

template<typename Visitor>
static int32 VisitTracks(FMassInstancedSkinnedMeshInfoArrayView& Infos, const FMythicNpcVisual& Visual,
                        FMassEntityHandle Entity, Visitor&& Visit) {
    int32 Retained = 0;
    for (const auto Handle : Visual.Meshes) {
        if (!Infos.IsValidIndex(Handle.ToIndex())) {
            continue;
        }
        const auto* Range = Infos[Handle.ToIndex()].GetLODSignificanceRange(0.f);
        if (!Range || !Range->InstancedSkinnedMeshSharedDataPtr) {
            continue;
        }
        for (const auto& Key : Range->SkinnedMeshComponentRefs) {
            const auto* Data = Range->InstancedSkinnedMeshSharedDataPtr->GetDataForKey(Key);
            const auto* Component = Data ? Data->GetInstancedSkinnedMeshComponent() : nullptr;
            const auto* Track = Data ? Data->GetEntityToTrackMap().Find(Entity) : nullptr;
            const auto* Primitive = Data ? Data->GetEntityToPrimitiveIdMap().Find(Entity) : nullptr;
            if (!Visual.bSubmitted) {
                Retained += Track || Primitive;
                continue;
            }
            const auto* Player = Component ? Cast<UAnimSequenceTransformProviderDataInstance>(Component->GetTransformProvider()) : nullptr;
            FTransform Transform;
            if (!Component || !Component->GetSkinnedAsset() || !Player || !Track || !Primitive
                    || !Component->GetInstanceTransform(*Primitive, Transform, true)) {
                continue;
            }
            Visit(Handle, Component, Track, Primitive, Player, Transform);
        }
    }
    return Retained;
}

void SampleJumpTracks(FJsonObject& Out, UWorld& World, const FMythicEntityPresentationInstance& Instance, EMythicNpcRig Rig) {
    const auto* Presentation = World.GetSubsystem<UMythicNpcPresentationSubsystem>();
    auto* Representation = World.GetSubsystem<UMassRepresentationSubsystem>();
    const auto* Mass = World.GetSubsystem<UMassEntitySubsystem>();
    if (!Presentation || !Representation || !Mass) return;
    const auto Entity = Presentation->FindVisual(Instance);
    const auto& Manager = Mass->GetEntityManager();
    if (!Manager.IsEntityActive(Entity)) return;
    const auto* Visual = Manager.GetFragmentDataPtr<FMythicNpcVisual>(Entity);
    if (!Visual || !Visual->bNativeVisible) return;
    const auto& Clip = UMythicPopulationSettings::Get().LayersFor(Rig).Landing;
    TArray<TSharedPtr<FJsonValue>> Tracks;
    auto Infos = Representation->GetMutableInstancedSkinnedMeshInfos();
    VisitTracks(Infos, *Visual, Entity, [&](auto, auto* Component, auto* Track, auto* Primitive, auto* Player, const FTransform& Pose) {
        if (!Component->IsRenderStateCreated() || !Component->IsVisible() || Component->bHiddenInGame) return;
        auto Part = MakeShared<FJsonObject>();
        Part->SetNumberField(TEXT("component"), Component->GetUniqueID());
        Part->SetNumberField(TEXT("track"), *Track);
        Part->SetNumberField(TEXT("primitive"), Primitive->GetAsIndex());
        Part->SetNumberField(TEXT("z"), Pose.GetLocation().Z);
        if (Clip.IsValid() && Clip.LayerIndex > 0 && Clip.LayerIndex < Player->GetNumLayers()
            && Player->GetSequenceIndex(*Track, Clip.LayerIndex) == Clip.SequenceIndex) {
            Part->SetNumberField(TEXT("brace"), Player->GetLayerWeight(*Track, Clip.LayerIndex));
        }
        Tracks.Add(MakeShared<FJsonValueObject>(Part));
    });
    Out.SetNumberField(TEXT("expected"), Visual->Meshes.Num());
    Out.SetArrayField(TEXT("tracks"), Tracks);
}

FEncodeView SampleNpcView(FJsonObject& Out, UWorld& World, const FString& FocusInstance, bool& bCatalogSampled) {
    if (const auto* Occlusion = World.GetSubsystem<UMythicCameraOcclusionSubsystem>()) {
        Out.SetNumberField(TEXT("camera_occluded_components"), Occlusion->GetNumOccludedComponents());
    }
    const auto* Presentation = World.GetSubsystem<UMythicNpcPresentationSubsystem>();
    const auto* Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
    auto* Representation = World.GetSubsystem<UMassRepresentationSubsystem>();
    auto* Mass = World.GetSubsystem<UMassEntitySubsystem>();
    if (!Presentation || !Representation || !Mass || !Views) {
        return {};
    }
    const auto& Stats = Presentation->GetPresentationStats();
    if (!bCatalogSampled && Stats.Instances > 0) {
        if (const auto* Catalog = UMythicAppearanceCatalog::Get()) {
            SamplePaletteCatalog(Out, *Catalog);
            bCatalogSampled = true;
        }
    }
    Out.SetNumberField(TEXT("mass_instances"), Stats.Instances);
    Out.SetNumberField(TEXT("mass_outside_view"), Stats.OutsideView);
    Out.SetNumberField(TEXT("mass_part_instances"), Stats.PartInstances);
    Out.SetNumberField(TEXT("mass_ready"), Stats.Ready);
    Out.SetNumberField(TEXT("mass_tracks_ready"), Stats.ReadyPartTracks);
    Out.SetNumberField(TEXT("mass_palette_instances"), Stats.PaletteInstances);
    Out.SetNumberField(TEXT("mass_active_batches"), Stats.ActiveMaterialBatches);
    Out.SetNumberField(TEXT("material_batches"), Stats.MaterialBatches);
    auto Infos = Representation->GetMutableInstancedSkinnedMeshInfos();
    FMassEntityManager& Manager = Mass->GetMutableEntityManager();
    auto ComponentMaterials = MakeShared<FJsonObject>();
    int32 HiddenTracks = 0;
    const double PoseTime = UMythicClockSubsystem::Now(World);
    TArray<FVisualSample> Samples;
    Samples.Reserve(Views->GetViews().Num());
    for (const auto& [Agent, View] : Views->GetViews()) {
        const auto& Frame = View.Frame;
        if (Frame.IsStationary()) continue;
        const auto Entity = Presentation->FindVisual(Frame.Instance);
        const auto* Visual = Manager.IsEntityActive(Entity) ? Manager.GetFragmentDataPtr<FMythicNpcVisual>(Entity) : nullptr;
        auto& Sample = Samples.AddDefaulted_GetRef();
        Sample.Frame = Frame;
        Sample.Location = View.Sample(PoseTime).GetLocation();
        if (Visual && Visual->Agent == Agent) {
            Sample.bVisible = Visual->bNativeVisible;
            Sample.Gait = Visual->Gait.Layer;
            Sample.Descriptors = Visual->Meshes.Num();
            if (Visual->bSubmitted) Sample.Tracks.Reserve(Sample.Descriptors);
            bool bSampleFeet = Frame.Instance.ToDebugString() == FocusInstance;
            HiddenTracks += VisitTracks(Infos, *Visual, Entity, [&](auto Handle, auto* Component, auto* Track, auto* Primitive, auto* Player,
                                                    const FTransform& Transform) {
                auto& Part = Sample.Tracks.AddDefaulted_GetRef();
                Part.Asset = Component->GetSkinnedAsset()->GetPathName();
                Part.Track = *Track;
                Part.bRendered = Component->IsRenderStateCreated();
                Part.bVisible = Component->IsVisible() && !Component->bHiddenInGame;
                Part.Location = Transform.GetLocation();
                Part.Component = Component->GetUniqueID();
                const FString ComponentKey = LexToString(Part.Component);
                if (!ComponentMaterials->HasField(ComponentKey)) {
                    ComponentMaterials->SetArrayField(ComponentKey, SampleMaterials(*Component, *Component->GetSkinnedAsset()));
                }
                Part.Descriptor = Handle.ToIndex();
                Part.Primitive = Primitive->GetAsIndex();
                Part.bHasCustom = Component->GetNumCustomDataFloats() == MythicMassPalette::NumFloats
                    && Component->GetCustomData(*Primitive, MakeArrayView(Part.Custom));
                Part.CaptureLayers(*Player, Transform, bSampleFeet);
                bSampleFeet = false;
            });
        }
    }
    Out.SetNumberField(TEXT("mass_hidden_tracks"), HiddenTracks);
    Out.SetObjectField(TEXT("component_materials"), ComponentMaterials);
    return [Samples = MoveTemp(Samples)](FJsonObject& Report) {
        TArray<TSharedPtr<FJsonValue>> Results;
        Results.Reserve(Samples.Num());
        for (const FVisualSample& Sample : Samples) {
            const auto& Frame = Sample.Frame;
            auto Entry = MakeShared<FJsonObject>();
            auto& Row = *Entry;
            Row.SetStringField(TEXT("instance"), Frame.Instance.ToDebugString());
            Row.SetNumberField(TEXT("kind_index"), Frame.KindId.GetIndex());
            Row.SetNumberField(TEXT("network_speed"), Frame.Motion.Speed);
            Row.SetNumberField(TEXT("motion_sequence"), Frame.MotionSequence);
            Row.SetNumberField(TEXT("row_event_count"), Frame.Events.Events.Num());
            Row.SetNumberField(TEXT("latest_row_event_sequence"), Frame.Events.LatestSequence());
            Row.SetNumberField(TEXT("latest_row_event_kind"),
                Frame.Events.Events.IsEmpty() ? 0 : static_cast<int32>(Frame.Events.Events.Last().Kind));
            Row.SetBoolField(TEXT("native_visible"), Sample.bVisible);
            VectorField(Row, TEXT("owner_location"), Frame.Motion.Location);
            VectorField(Row, TEXT("sampled_location"), Sample.Location);
            Outfit(Row, Frame.Outfit);
            if (Sample.Descriptors != INDEX_NONE) {
                Row.SetNumberField(TEXT("gait_layer"), Sample.Gait);
                Row.SetNumberField(TEXT("descriptor_count"), Sample.Descriptors);
            }
            TArray<TSharedPtr<FJsonValue>> Parts;
            Parts.Reserve(Sample.Tracks.Num());
            for (const auto& Part : Sample.Tracks) Parts.Add(Part.Encode());
            Row.SetArrayField(TEXT("parts"), MoveTemp(Parts));
            Results.Add(MakeShared<FJsonValueObject>(Entry));
        }
        Report.SetArrayField(TEXT("visuals"), MoveTemp(Results));
    };
}
}
#endif
