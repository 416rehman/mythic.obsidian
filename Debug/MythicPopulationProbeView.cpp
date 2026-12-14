#include "Debug/MythicPopulationProbeView.h"
#include "Settings/MythicPopulationSettings.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "AI/Creatures/MythicCreatureCharacter.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimSequenceTransformProviderData.h"
#include "Animation/Skeleton.h"
#include "Character/Appearance/MythicAppearanceCatalog.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/GameStateBase.h"
#include "HAL/FileManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MassEntityQuery.h"
#include "MassExecutionContext.h"
#include "Mass/MythicMassHumanoids.h"
#include "Mass/MythicMassHumanoidView.h"
#include "Mass/MythicMassPalette.h"
#include "MassEntitySubsystem.h"
#include "MassCharacterTrajectoryFragments.h"
#include "MassCharacterTrajectoryTypes.h"
#include "MassSpringMovementFragments.h"
#include "MassRepresentationSubsystem.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Player/MythicOcclusionMaterialCameraNode.h"
#include "Serialization/JsonSerializer.h"
#include "World/Entity/MythicEntityPresentationComponent.h"

namespace MythicPopulationProbe {
constexpr int32 GestureLayer = 2;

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

void SampleMaterials(FJsonObject& Out, const UMeshComponent& Mesh, const USkinnedAsset& Asset) {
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
    Out.SetArrayField(TEXT("materials"), Slots);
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

static void Layers(FJsonObject& Row, const UAnimSequenceTransformProviderDataInstance& Player, int32 Track,
        const FTransform& WorldTransform, bool bSampleFeet) {
    TArray<TSharedPtr<FJsonValue>> Layers;
    for (int32 Index = 0; Index < Player.GetNumLayers(); ++Index) {
        auto Layer = MakeShared<FJsonObject>();
        const int32 SequenceIndex = Player.GetSequenceIndex(Track, Index);
        const auto Position = Player.GetPosition(Track, Index);
        const int32 BlendSpace = Player.GetBlendSpaceIndex(Track, Index);
        Layer->SetNumberField(TEXT("layer"), Index);
        Layer->SetNumberField(TEXT("mode"), static_cast<int32>(Player.GetTrackMode(Track, Index)));
        Layer->SetNumberField(TEXT("sequence_index"), SequenceIndex);
        Layer->SetNumberField(TEXT("blend_space"), BlendSpace);
        Layer->SetNumberField(TEXT("position"), Position.TargetPosition);
        Layer->SetNumberField(TEXT("weight"), Player.GetLayerWeight(Track, Index));
        if (BlendSpace != INDEX_NONE) {
            const FVector2f Input = Player.GetBlendSpacePosition(Track, Index);
            Layer->SetNumberField(TEXT("blend_x"), Input.X);
            Layer->SetNumberField(TEXT("blend_y"), Input.Y);
        }
        if (Player.GetSequences().IsValidIndex(SequenceIndex)) {
            if (const UAnimSequence* Sequence = Player.GetSequences()[SequenceIndex].Sequence) {
                Layer->SetStringField(TEXT("sequence_asset"), Sequence->GetPathName());
                if (Index == 0 && bSampleFeet) {
                    auto Feet = MakeShared<FJsonObject>();
                    SequenceFeet(*Feet, *Sequence, Position.TargetPosition, WorldTransform);
                    Layer->SetObjectField(TEXT("base_clip_feet_world"), Feet);
                }
            }
        }
        Layers.Add(MakeShared<FJsonValueObject>(Layer));
    }
    Row.SetArrayField(TEXT("layers"), Layers);
}

void SampleHumanoidView(FJsonObject& Out, UWorld& World, APlayerController& Viewer, const FString& FocusInstance, bool& bCatalogSampled) {
    if (const auto* Occlusion = World.GetSubsystem<UMythicCameraOcclusionSubsystem>()) {
        Out.SetNumberField(TEXT("camera_occluded_components"), Occlusion->GetNumOccludedComponents());
    }
    auto* Humanoids = World.GetSubsystem<UMythicMassHumanoidSubsystem>();
    auto* Representation = World.GetSubsystem<UMassRepresentationSubsystem>();
    auto* Mass = World.GetSubsystem<UMassEntitySubsystem>();
    if (!Humanoids || !Representation || !Mass) {
        return;
    }
    const auto Stats = Humanoids->GetPresentationStats();
    if (!bCatalogSampled && Stats.Instances > 0) {
        if (const auto* Catalog = UMythicAppearanceCatalog::Get()) {
            SamplePaletteCatalog(Out, *Catalog);
            bCatalogSampled = true;
        }
    }
    Out.SetNumberField(TEXT("mass_instances"), Stats.Instances);
    Out.SetNumberField(TEXT("mass_part_instances"), Stats.PartInstances);
    Out.SetNumberField(TEXT("replaced_bodies"), Stats.ReplacedBodies);
    Out.SetNumberField(TEXT("material_batches"), Stats.MaterialBatches);
    Out.SetNumberField(TEXT("mass_view_budget"), UMythicPopulationSettings::Get().ModularView().Limit);
    TMap<FMythicEntityPresentationInstance, TSharedPtr<FJsonObject>> Rows;
    if (const auto* View = Viewer.FindComponentByClass<UMythicMassHumanoidView>()) {
        for (const auto& Sample : View->GetVisible()) {
            auto Row = MakeShared<FJsonObject>();
            Row->SetBoolField(TEXT("owner_row"), true);
            Row->SetNumberField(TEXT("network_speed"), Sample.SpeedCmS);
            Row->SetNumberField(TEXT("motion_epoch"), Sample.MotionEpoch);
            Row->SetNumberField(TEXT("last_brace_server_time"), Sample.LastBraceServerTime);
            Row->SetNumberField(TEXT("row_event_count"), Sample.RowEvents.Events.Num());
            Row->SetNumberField(TEXT("latest_row_event_sequence"), Sample.RowEvents.LatestSequence());
            Row->SetNumberField(TEXT("latest_row_event_kind"),
                Sample.RowEvents.Events.IsEmpty() ? 0 : static_cast<int32>(Sample.RowEvents.Events.Last().Kind));
            Row->SetBoolField(TEXT("embodied"), Sample.bEmbodied);
            Row->SetBoolField(TEXT("needs_body"), Sample.bNeedsBody);
            VectorField(*Row, TEXT("owner_location"), Sample.Location);
            Outfit(*Row, Sample.Outfit);
            Rows.Add(Sample.Instance, Row);
        }
    }
    for (TActorIterator<AMythicNPCCharacter> It(&World); It; ++It) {
        const auto* Public = It->GetEntityPresentationComponent_Implementation();
        if (It->IsA<AMythicCreatureCharacter>() || !Public || !Public->GetPublicIdentitySnapshot().IsActive()) {
            continue;
        }
        if (!Rows.Contains(Public->GetPresentationInstance()) && Humanoids->FindVisual(Public->GetPresentationInstance()).IsSet()) {
            Rows.Add(Public->GetPresentationInstance(), MakeShared<FJsonObject>());
        }
    }
    auto Infos = Representation->GetMutableInstancedSkinnedMeshInfos();
    FMassEntityManager& Manager = Mass->GetMutableEntityManager();
    TArray<TSharedPtr<FJsonValue>> Results;
    int32 FeetSampled = 0;
    for (const auto& Pair : Rows) {
        auto& Row = *Pair.Value;
        Row.SetStringField(TEXT("instance"), Pair.Key.ToDebugString());
        const FMassEntityHandle Entity = Humanoids->FindVisual(Pair.Key);
        const auto* Visual = Manager.IsEntityValid(Entity) ? Manager.GetFragmentDataPtr<FMythicMassHumanoidVisual>(Entity) : nullptr;
        TArray<TSharedPtr<FJsonValue>> Parts;
        if (Visual) {
            if (const auto* Spring = Manager.GetFragmentDataPtr<FSpringMovementRuntime>(Entity)) {
                VectorField(Row, TEXT("spring_world"), Spring->CurrentPosition);
                Row.SetNumberField(TEXT("spring_speed"), Spring->CurrentVelocity.Size());
            }
            if (const auto* Trajectory = Manager.GetFragmentDataPtr<FCharacterTrajectoryFragment>(Entity)) {
                const auto& Samples = Trajectory->Trajectory.Samples;
                Row.SetNumberField(TEXT("trajectory_samples"), Samples.Num());
                if (!Samples.IsEmpty()) VectorField(Row, TEXT("trajectory_last_world"), FVector(Samples.Last().Position));
            }
            Row.SetBoolField(TEXT("replaced"), Visual->bReplacedParts);
            Row.SetNumberField(TEXT("descriptor_count"), Visual->Meshes.Num());
            bool bSampleFeet = FeetSampled < 4 || Pair.Key.ToDebugString() == FocusInstance;
            for (const auto Handle : Visual->Meshes) {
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
                    const auto* Player = Component ? Cast<UAnimSequenceTransformProviderDataInstance>(Component->GetTransformProvider()) : nullptr;
                    FTransform Transform;
                    if (!Component || !Component->GetSkinnedAsset() || !Player || !Track || !Primitive
                            || !Component->GetInstanceTransform(*Primitive, Transform, true)) {
                        continue;
                    }
                    auto Part = MakeShared<FJsonObject>();
                    Part->SetStringField(TEXT("asset"), Component->GetSkinnedAsset()->GetPathName());
                    Part->SetNumberField(TEXT("track"), *Track);
                    Part->SetBoolField(TEXT("render_state"), Component->IsRenderStateCreated());
                    Part->SetBoolField(TEXT("visible"), Component->IsVisible() && !Component->bHiddenInGame);
                    VectorField(*Part, TEXT("world"), Transform.GetLocation());
                    SampleMaterials(*Part, *Component, *Component->GetSkinnedAsset());
                    Part->SetNumberField(TEXT("component"), Component->GetUniqueID());
                    Part->SetNumberField(TEXT("descriptor"), Handle.ToIndex());
                    Part->SetNumberField(TEXT("primitive"), Primitive->GetAsIndex());
                    TArray<float> Custom;
                    Custom.SetNumUninitialized(MythicMassPalette::NumFloats);
                    if (Component->GetNumCustomDataFloats() == Custom.Num() && Component->GetCustomData(*Primitive, Custom)) {
                        TArray<TSharedPtr<FJsonValue>> Floats;
                        for (float Value : Custom) Floats.Add(MakeShared<FJsonValueNumber>(Value));
                        Part->SetArrayField(TEXT("custom"), Floats);
                    }
                    Layers(*Part, *Player, *Track, Transform, bSampleFeet);
                    if (bSampleFeet) {
                        ++FeetSampled;
                        bSampleFeet = false;
                    }
                    Parts.Add(MakeShared<FJsonValueObject>(Part));
                }
            }
        }
        Row.SetArrayField(TEXT("parts"), Parts);
        Results.Add(MakeShared<FJsonValueObject>(Pair.Value));
    }
    Out.SetArrayField(TEXT("visuals"), Results);
}

void SampleNativeGestures(UWorld& World, const FString& File) {
    const auto* Humanoids = World.GetSubsystem<UMythicMassHumanoidSubsystem>();
    auto* Representation = World.GetSubsystem<UMassRepresentationSubsystem>();
    const auto* Mass = World.GetSubsystem<UMassEntitySubsystem>();
    const auto* PC = World.GetFirstPlayerController();
    const auto* View = PC ? PC->FindComponentByClass<UMythicMassHumanoidView>() : nullptr;
    if (!Humanoids || !Representation || !Mass || !View) return;
    const double Now = World.GetGameState()->GetServerWorldTimeSeconds();
    TArray<TSharedPtr<FJsonValue>> Rows;
    const auto& Manager = Mass->GetEntityManager();
    for (const auto& Sample : View->GetVisible()) {
        if (!Sample.bNeedsBody && (Sample.LastBraceServerTime < 0.f || Now - Sample.LastBraceServerTime > 1.5)) continue;
        const auto Entity = Humanoids->FindVisual(Sample.Instance);
        const auto* Visual = Manager.IsEntityValid(Entity) ? Manager.GetFragmentDataPtr<FMythicMassHumanoidVisual>(Entity) : nullptr;
        auto Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("instance"), Sample.Instance.ToDebugString());
        Row->SetNumberField(TEXT("authoritative_stamp"), Sample.LastBraceServerTime);
        Row->SetBoolField(TEXT("needs_body"), Sample.bNeedsBody);
        Row->SetBoolField(TEXT("has_local_body"), Visual && Visual->Body.IsValid());
        Row->SetBoolField(TEXT("returning"), Visual && Visual->ReturnStart >= 0.);
        Row->SetBoolField(TEXT("native_visible"), false);
        Row->SetNumberField(TEXT("track"), -1);
        Row->SetNumberField(TEXT("sequence"), -1);
        Row->SetNumberField(TEXT("position"), 0.);
        Row->SetNumberField(TEXT("weight"), 0.);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
        if (!Visual || Visual->Meshes.IsEmpty()) continue;
        auto Infos = Representation->GetMutableInstancedSkinnedMeshInfos();
        if (!Infos.IsValidIndex(Visual->Meshes[0].ToIndex())) continue;
        const auto* Range = Infos[Visual->Meshes[0].ToIndex()].GetLODSignificanceRange(0.f);
        if (!Range || Range->SkinnedMeshComponentRefs.IsEmpty() || !Range->InstancedSkinnedMeshSharedDataPtr) continue;
        const auto* Data = Range->InstancedSkinnedMeshSharedDataPtr->GetDataForKey(Range->SkinnedMeshComponentRefs[0]);
        const auto* Component = Data ? Data->GetInstancedSkinnedMeshComponent() : nullptr;
        const auto* Id = Data ? Data->GetEntityToPrimitiveIdMap().Find(Entity) : nullptr;
        FTransform Transform;
        Row->SetBoolField(TEXT("native_visible"), Visual->bTracksReady && Id && Component && Component->GetInstanceTransform(*Id, Transform)
            && !Transform.GetScale3D().IsNearlyZero());
        const auto* Track = Data ? Data->GetEntityToTrackMap().Find(Entity) : nullptr;
        const auto* Player = Component ? Cast<UAnimSequenceTransformProviderDataInstance>(Component->GetTransformProvider()) : nullptr;
        if (!Track || !Player || Player->GetNumLayers() <= GestureLayer
            || Player->GetTrackMode(*Track, GestureLayer) != EAnimSequenceTrackMode::Manual) continue;
        Row->SetNumberField(TEXT("track"), *Track);
        Row->SetNumberField(TEXT("sequence"), Player->GetSequenceIndex(*Track, GestureLayer));
        Row->SetNumberField(TEXT("position"), Player->GetPosition(*Track, GestureLayer).TargetPosition);
        Row->SetNumberField(TEXT("weight"), Player->GetLayerWeight(*Track, GestureLayer));
    }
    if (Rows.IsEmpty()) return;
    auto Event = MakeShared<FJsonObject>();
    Event->SetNumberField(TEXT("server_time"), Now);
    Event->SetArrayField(TEXT("gestures"), Rows);
    FString Line;
    auto Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Line);
    FJsonSerializer::Serialize(Event, Writer);
    Line += LINE_TERMINATOR;
    FFileHelper::SaveStringToFile(Line, *FPaths::ChangeExtension(File, TEXT("gestures.jsonl")),
        FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(), FILEWRITE_Append | FILEWRITE_AllowRead);
}
}
#endif
