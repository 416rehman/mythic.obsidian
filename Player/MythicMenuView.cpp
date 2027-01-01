// Copyright Stellar Games. All Rights Reserved.

#include "Player/MythicLocalPlayer.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Player/MythicPlayerCameraManager.h"
#include "Player/MythicPortraitPath.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "Replication/MythicNpcReplication.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicEntityPresentationView.h"

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Character/Appearance/MythicAppearanceMeshComponent.h"
#include "Character/Appearance/MythicAppearanceRenderer.h"
#include "Character/Appearance/MythicStance.h"
#include "World/Death/MythicCorpseConfig.h"
#include "Components/SkeletalMeshComponent.h"
#include "Input/CommonBoundActionBar.h"
#include "PrimaryGameLayout.h"
#include "SceneUtils.h"
#include "Camera/CameraTypes.h"
#include "CollisionShape.h"
#include "Components/CapsuleComponent.h"
#include "Components/PanelWidget.h"
#include "Components/PrimitiveComponent.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "LandscapeHeightfieldCollisionComponent.h"
#include "LandscapeInfo.h"
#include "LandscapeProxy.h"
#include "Player/MythicAbilityIntentComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicTagComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/PlayerController.h"
#include "Itemization/Loot/MythicWorldItemVisualSubsystem.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "NiagaraComponent.h"
#include "Misc/App.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UI/MythicUIStyle.h"
#include "UnrealClient.h"
#include "SceneView.h"
#include "SceneInterface.h"
#include "SceneViewExtension.h"
#include "PrimitiveSceneProxy.h"
#include "InstanceDataSceneProxy.h"

#include <limits>

namespace {
// Resolve bounds after scene updates. This view's mask must include moving props and clothing without physics.
class FMythicFigureVisibility final : public ISceneViewExtension {
public:
    FMythicFigureVisibility(const FSceneView &View, const ACharacter &Character, const FVector &Eye,
        const ALandscapeProxy *Terrain, const TOptional<FVector> &Companion)
        : ViewState(View.State), Player(View.PlayerIndex) {
        const auto *Body = Character.GetCapsuleComponent();
        const double Radius = Body->GetScaledCapsuleRadius();
        Sight = {Eye, Body->GetComponentLocation(), FVector(Radius, Radius, Body->GetScaledCapsuleHalfHeight())};
        Region = FBox(Sight.Centre - Sight.Extent, Sight.Centre + Sight.Extent);
        Region += Eye;
        if (Companion) {
            // A real counter can hide the keeper's legs, but a post must not cut across their face.
            const FVector Head = *Companion + FVector::UpVector * (Sight.Extent.Z - Radius);
            Face.Emplace(FMythicPortraitSight{Eye, Head, FVector(Radius)});
            Region += FBox(Head - Face->Extent, Head + Face->Extent);
        }

        auto Keep = [this](const AActor &Actor) {
            Actor.ForEachComponent<UPrimitiveComponent>(true, [this](const UPrimitiveComponent *Part) {
                Protected.Add(Part->GetPrimitiveSceneId());
            });
        };
        Keep(Character);
        TArray<AActor *> Equipment;
        Character.GetAttachedActors(Equipment, true, true);
        for (const AActor *Item : Equipment) if (Item) Keep(*Item);
        if (const auto *Ground = Character.GetCharacterMovement()->CurrentFloor.HitResult.GetComponent()) {
            Protected.Add(Ground->GetPrimitiveSceneId());
        }
        if (Terrain) KeepGrass(*Terrain);
    }

    void PreRenderView_RenderThread(FRDGBuilder &, FSceneView &View) override {
        if (View.State != ViewState || Player != View.PlayerIndex || View.bIsSceneCapture || !View.Family->Scene) return;
        TRACE_CPUPROFILER_EVENT_SCOPE(MythicMenuForeground);
        for (const FPrimitiveSceneProxy *Part : View.Family->Scene->GetPrimitiveSceneProxies()) {
            if (!Part || !Region.Intersect(Part->GetBounds().GetBox())) continue;
            if (!Part->IsDrawnInGame() || !Part->ShouldRenderInMainPass() || Part->IsLandscapeProxy()
                || Part->IsLandscapeNaniteProxy() || Protected.Contains(Part->GetPrimitiveComponentId())) continue;
            if (BlocksFigure(*Part, Sight) || (Face && !Part->IsSkinnedMesh() && BlocksFigure(*Part, *Face))) {
                View.HiddenPrimitives.Add(Part->GetPrimitiveComponentId());
            }
        }
    }

private:
    // Nanite proxies need not carry the mesh name. Match the loaded mesh on the game thread,
    // including grass across a streaming boundary, then hand only scene IDs to the renderer.
    void KeepGrass(const ALandscapeProxy &Terrain) {
        const auto *Grass = FMythicUIStyle::Get().PortraitGrass.Get();
        const auto *Info = Terrain.GetLandscapeInfo();
        if (!Grass || !Info || Terrain.ComponentSizeQuads <= 0) return;
        const FBox Local = Region.InverseTransformBy(Terrain.LandscapeActorToWorld());
        const auto Tile = [&](double X) { return FMath::FloorToInt32(X / Terrain.ComponentSizeQuads); };
        TArray<const ALandscapeProxy *, TInlineAllocator<4>> Seen;
        for (int32 X = Tile(Local.Min.X); X <= Tile(Local.Max.X); ++X) {
            for (int32 Y = Tile(Local.Min.Y); Y <= Tile(Local.Max.Y); ++Y) {
                const auto *Cell = Info->XYtoCollisionComponentMap.FindRef(FIntPoint(X, Y));
                const auto *Owner = Cell ? Cell->GetLandscapeProxy() : nullptr;
                if (!Owner || Seen.Contains(Owner)) continue;
                Seen.Add(Owner);
                for (const auto &Part : Owner->FoliageComponents) {
                    if (Part && Part->GetStaticMesh() == Grass && Region.Intersect(Part->Bounds.GetBox())) {
                        Protected.Add(Part->GetPrimitiveSceneId());
                    }
                }
            }
        }
    }

    bool BlocksFigure(const FPrimitiveSceneProxy &Part, const FMythicPortraitSight &Line) const {
        const FBox Box = Part.GetBounds().GetBox();
        if (!Line.Intersects(Box)) return false;
        // A cluster can span a settlement. Test each instance against this player's sight line.
        if (Part.HasInstanceDataBuffers()) {
            // One skinned proxy can dress dozens of people. The camera avoids those people individually.
            if (Part.IsSkinnedMesh()) return false;
            const auto *Instances = Part.GetInstanceSceneDataBuffers();
            if (!Instances || Instances->IsInstanceDataGPUOnly()) return false;
            for (int32 Index = 0; Index < Instances->GetNumInstances(); ++Index) {
                const FBox Instance = Instances->GetInstanceWorldBounds(Index).GetBox();
                if (Instance.IsInside(Region) || !Line.Intersects(Instance)) continue;
                const FBox Local = Instances->GetInstanceLocalBounds(Index).ToBoxSphereBounds().GetBox();
                if (Line.IntersectsLocal(Local, Instances->GetInstanceToWorld(Index))) return true;
            }
            return false;
        }
        return !Box.IsInside(Region);
    }

    const FSceneViewStateInterface *ViewState;
    int32 Player;
    FMythicPortraitSight Sight;
    TOptional<FMythicPortraitSight> Face;
    FBox Region;
    TSet<FPrimitiveComponentId> Protected;
};
}

/** The player's existing camera keeps running. Only the view submitted to this local viewport is framed. */
struct FMythicMenuView {
    TWeakObjectPtr<const UObject> Owner;
    TWeakObjectPtr<ACharacter> Character;
    TOptional<FVector> Partner;
    FMythicEntityPresentationInstance Speaker;
    TOptional<FVector> Companion;
    TWeakObjectPtr<UMaterialInstanceDynamic> SubjectGrade;
    TWeakObjectPtr<UWidget> Commands;
    TWeakObjectPtr<UWidget> IncomingPage;
    TWeakObjectPtr<UWidget> IncomingActions;
    TArray<TWeakObjectPtr<USkeletalMeshComponent>> AddedDepth;
    TArray<USkeletalMeshComponent *> Clothes;
    TWeakObjectPtr<UMythicAppearanceMeshComponent> Outfitted;
    TSharedPtr<FMythicPortraitStance> Stance;
    uint64 LastViewFrame = MAX_uint64;
    float Position = 0.f;
    float StartX = FMythicUIStyle::Get().PackSubjectX;
    float TargetX = StartX;
    float Alignment = 1.f;
    bool bClosing = false;
    bool bStill = false;
    TOptional<double> PortraitYaw;
    double StartYaw = 0.;
    double FramedAspect = 0.;
    double ConversationDepth = 0.;
    bool bFirstPerson = false;
    float OpeningTime = FMythicUIStyle::Get().CharacterOpenSeconds;
    float ClosingTime = FMythicUIStyle::Get().CharacterCloseSeconds;

    void FinishPage() {
        if (auto *Page = IncomingPage.Get()) Page->SetRenderOpacity(1.f);
        if (auto *Actions = IncomingActions.Get()) Actions->SetRenderOpacity(1.f);
        IncomingPage.Reset();
        IncomingActions.Reset();
    }

    ~FMythicMenuView() {
        FinishPage();
        for (const auto &Part : AddedDepth) {
            if (auto *Mesh = Part.Get()) Mesh->SetRenderCustomDepth(false);
        }
    }

    float CameraProgress() const {
        return bStill && Position > 0.f ? 1.f : Position;
    }

    void SettleBoots(const ACharacter &Body) {
        const auto *Movement = Body.GetCharacterMovement();
        const auto *Look = Body.FindComponentByClass<UMythicAppearanceRenderer>();
        auto *Driver = Look ? Cast<UMythicAppearanceMeshComponent>(Look->GetWorldPoseDriver()) : nullptr;
        const auto &Bones = FMythicCorpseConfig::Get().Bones;
        if (auto *Grade = SubjectGrade.Get()) {
            const auto Contact = [&](FName Bone) {
                if (!Driver || !Movement || !Movement->IsMovingOnGround() || !Movement->CurrentFloor.IsWalkableFloor()
                    || Driver->GetBoneIndex(Bone) == INDEX_NONE) return FLinearColor::Transparent;
                const auto &Surface = Movement->CurrentFloor.HitResult;
                const auto *Shape = Body.GetCapsuleComponent();
                return FMythicPortraitPath::FootContact(Shape->GetComponentLocation(), Shape->GetScaledCapsuleHalfHeight(),
                    FPlane(Surface.ImpactPoint, Surface.ImpactNormal), Driver->GetSocketLocation(Bone));
            };
            const auto &Style = FMythicUIStyle::Get();
            Grade->SetVectorParameterValue(Style.PortraitLeftFootParameter, Contact(Bones.LeftFoot));
            Grade->SetVectorParameterValue(Style.PortraitRightFootParameter, Contact(Bones.RightFoot));
        }
        if (!Driver || !Driver->GetSkeletalMeshAsset() || !Movement || !Movement->IsMovingOnGround()
            || !Movement->Velocity.IsNearlyZero() || !Movement->CurrentFloor.IsWalkableFloor()) {
            Stance.Reset();
            return;
        }
        const auto &Hit = Movement->CurrentFloor.HitResult;
        if (Hit.ImpactNormal.Equals(FVector::UpVector) || Hit.ImpactNormal.Z <= 0.) {
            Stance.Reset();
            return;
        }
        if (!Stance || Outfitted != Driver) {
            Stance = MakeShared<FMythicPortraitStance>(*Driver->GetSkeletalMeshAsset(), Bones.LeftFoot, Bones.RightFoot);
            Driver->SetStance(Stance);
            Outfitted = Driver;
        }
        const auto &Mesh = Driver->GetComponentTransform();
        const FVector Floor = Mesh.InverseTransformPosition(Hit.ImpactPoint);
        const FVector Normal = Mesh.InverseTransformVectorNoScale(Hit.ImpactNormal).GetSafeNormal();
        Stance->Ground = FPlane(Floor, Normal);
        Stance->Forward = Mesh.InverseTransformVectorNoScale(Body.GetActorForwardVector());
        Stance->Blend = FMath::SmoothStep(0.f, 1.f, CameraProgress());
    }

    // Only the local post process reads this mask. Leave pre-existing depth writers and
    // their stencil values alone. Equipment can change while the menu stays open.
    void UpdatePortraitDepth(const ACharacter &Body) {
        auto *Material = SubjectGrade.Get();
        if (!Material) return;
        Clothes.Reset();
        if (IsCustomDepthPassEnabled()) {
            if (const auto *Look = Body.FindComponentByClass<UMythicAppearanceRenderer>()) Look->GetWorldParts(Clothes);
            for (auto *Part : Clothes) {
                if (Part->bRenderCustomDepth) continue;
                Part->SetRenderCustomDepth(true);
                AddedDepth.AddUnique(Part);
            }
        }
        Material->SetScalarParameterValue(FMythicUIStyle::Get().PortraitMaskParameter, Clothes.IsEmpty() ? 0.f : 1.f);
        Clothes.Reset();
    }

    // A separate landscape bit for each local view prevents one player's grass mask from affecting another.
    static void LowerGrass(FSceneView &View, const ACharacter &Body, int32 LocalIndex, float Progress) {
        const auto &Style = FMythicUIStyle::Get();
        auto *Positions = Style.PortraitPositions.Get();
        if (!Positions || Style.PortraitGrass.IsNull() || !Positions->VectorParameters.IsValidIndex(LocalIndex)) return;
        const int32 Bit = Style.PortraitFirstViewBit + LocalIndex;
        if (Bit < 0 || Bit >= std::numeric_limits<int32>::digits) return;
        const FName Foot = Positions->VectorParameters[LocalIndex].ParameterName;

        const auto *Capsule = Body.GetCapsuleComponent();
        const float Height = Capsule->GetScaledCapsuleHalfHeight();
        const FVector Base = Capsule->GetComponentLocation() - FVector(0., 0., Height);
        const float Eased = FMath::SmoothStep(0.f, Style.MenuClearFraction, Progress);
        auto *Data = Body.GetWorld()->GetParameterCollectionInstance(Positions);
        if (!Data || !Data->SetVectorParameterValue(Foot, FLinearColor(Base.X, Base.Y, Base.Z, Height * Eased))) return;
        View.FinalPostProcessSettings.UserFlags |= 1 << Bit;
    }

    void Advance(bool bReducedMotion) {
        // Deprojection and secondary views can request the same frame several times.
        if (LastViewFrame == GFrameCounter) return;
        LastViewFrame = GFrameCounter;
        const auto &Style = FMythicUIStyle::Get();
        bStill = bReducedMotion;
        if (bStill) {
            Position = FMythicPortraitPath::StillProgress(Position, FApp::GetDeltaTime(), bClosing,
                Style.ReducedFadeSeconds, Style.MinimumFadeSteps);
            Alignment = 1.f;
            return;
        }
        const float Step = FMath::Clamp(float(FApp::GetDeltaTime()), 0.f, 1.f / Style.PortraitMinimumFPS);
        const float Delta = bClosing ? -Step / ClosingTime : Step / OpeningTime;
        Position = FMath::Clamp(Position + Delta, 0.f, 1.f);
        if (Alignment < 1.f) {
            const float Duration = IncomingPage.IsValid() ? Style.RetireSeconds + Style.RevealSeconds : OpeningTime;
            Alignment = FMath::Min(1.f, Alignment + Step / Duration);
        }
    }

    float SubjectX() const {
        return FMath::Lerp(StartX, TargetX, FMath::SmoothStep(0.f, 1.f, Alignment));
    }

    void RevealPanel(float ProgressRatio) {
        const auto *Screen = Cast<UUserWidget>(Owner.Get());
        UWidget *Panel = Screen ? Screen->GetRootWidget() : nullptr;
        const auto &Style = FMythicUIStyle::Get();
        const float Alpha = Panel ? FMath::SmoothStep(bStill ? 0.f : Style.MenuClearFraction, 1.f, ProgressRatio) : 1.f;
        if (Panel && Panel->GetRenderOpacity() != Alpha) Panel->SetRenderOpacity(Alpha);
        // The switcher can finish its fade before the shoulder clears the next sheet.
        if (auto *Page = IncomingPage.Get()) {
            const float Arrival = FMath::SmoothStep(Style.MenuClearFraction, 1.f, Alignment);
            if (Alignment >= 1.f) FinishPage();
            else if (Page->GetRenderOpacity() != Arrival) Page->SetRenderOpacity(Arrival);
            if (auto *Actions = IncomingActions.Get(); Actions && Actions->GetRenderOpacity() != Arrival)
                Actions->SetRenderOpacity(Arrival);
        }
        const float Footer = Screen ? Alpha * Screen->GetRenderOpacity() : Alpha;
        if (auto *Bar = Commands.Get(); Bar && Bar->GetRenderOpacity() != Footer) Bar->SetRenderOpacity(Footer);
    }

    static bool CanFrame(const ACharacter &Body, const APlayerController &PC, bool bAlreadyOpen = false) {
        const auto *Movement = Body.GetCharacterMovement();
        if (Body.GetAttachParentActor() || !Movement) return false;
        // A brief loss of floor contact must not strand a still-open menu in the playing camera.
        if (!Movement->IsMovingOnGround() && !(bAlreadyOpen && Movement->IsFalling())) return false;
        const auto *Combat = UMythicCombatComponent::Find(PC.PlayerState);
        const auto &States = UMythicTagComponent::Read(Combat);
        return Combat && !States.HasTag(GAS_STATE_INCOMBAT) && !States.HasTag(GAS_STATE_DOWNED)
            && !States.HasTag(GAS_STATE_DEAD);
    }

    void Focus(FMinimalViewInfo &View, const FVector &Subject, double Height, float Blend) const {
        const auto &Style = FMythicUIStyle::Get();
        const FVector Offset = Subject - View.Location;
        const FVector Forward = View.Rotation.Vector();
        const double Depth = FVector::DotProduct(Offset, Forward);
        // Focusing on a hidden shoulder would blur the entire world on the way back to the eyes.
        Blend *= float(Path.FocusWeight(Depth));
        if (Blend <= 0.f) return;

        // The camera can supply overrides with zero weight. Keep them disabled when adding ours.
        auto &Post = View.PostProcessSettings;
        if (View.PostProcessBlendWeight <= 0.f) {
            Post = FPostProcessSettings();
            View.PostProcessBlendWeight = 1.f;
        }
        const FVector Other = Companion ? Companion.GetValue() - View.Location : FVector::ZeroVector;
        if (Style.SubjectFStop > 0.f) {
            const auto Lens = Path.Focus(Depth, FVector::DotProduct(Other, Forward),
                Style.SubjectFStop, Style.PortraitRestFStop, Blend);
            Post.bOverride_DepthOfFieldFocalDistance = true;
            Post.DepthOfFieldFocalDistance = float(Lens.Depth);
            Post.bOverride_DepthOfFieldFstop = true;
            // A linear opening in aperture diameter avoids a sudden snap into shallow focus.
            Post.DepthOfFieldFstop = 1.f / FMath::Lerp(1.f / Style.PortraitRestFStop, 1.f / float(Lens.FStop), Blend);
        }
        auto *Grade = SubjectGrade.Get();
        if (!Grade) return;
        const FVector Right = View.Rotation.RotateVector(FVector::RightVector);
        const FVector Key = (-Forward - Right + FVector::UpVector).GetSafeNormal();
        const FVector Edge = (Forward + Right + FVector::UpVector).GetSafeNormal();
        Grade->SetVectorParameterValue(Style.PortraitAnchorParameter, FLinearColor(Offset.X, Offset.Y, Offset.Z, 1. / Height));
        const FLinearColor Reflected(Other.X, Other.Y, Other.Z, Companion ? 1. / Height : 0.);
        Grade->SetVectorParameterValue(Style.PortraitCompanionParameter, Reflected);
        Grade->SetVectorParameterValue(Style.PortraitLightParameter, FLinearColor(Key.X, Key.Y, Key.Z));
        Grade->SetVectorParameterValue(Style.PortraitRimParameter, FLinearColor(Edge.X, Edge.Y, Edge.Z));
        Grade->SetScalarParameterValue(Style.PortraitAmountParameter, Blend);
        Post.AddBlendable(Grade, 1.f);
    }

    TArray<FMassEntityHandle> Nearby;
    FMythicPortraitPath Path;
    uint64 CrowdFrame = MAX_uint64;

    TWeakObjectPtr<const ALandscapeProxy> Terrain;
    FVector LastGroundStart = FVector::ZeroVector;
    FVector LastGroundEnd = FVector::ZeroVector;
    double LastGroundPitch = 0.;

    double GroundPitch(const FVector &Centre, const FVector &Pivot, double Pan, double Pitch, double Arm) {
        const auto *Surface = Terrain.Get();
        if (!Surface || Arm <= Path.Shoulder) return Pitch;
        const FVector End = Centre + FRotator(Pitch, Pan, 0.).Vector() * Arm;
        const FVector Feet = Pivot - FVector::UpVector * Path.HalfHeight;
        if (Feet.Equals(LastGroundStart) && End.Equals(LastGroundEnd)) return LastGroundPitch;
        LastGroundStart = Feet;
        LastGroundEnd = End;
        const FVector Direction = FVector::ForwardVector.RotateAngleAxis(Pan, FVector::UpVector);
        LastGroundPitch = Path.OverGround(Pitch, Arm, Centre.Z - Feet.Z, [&](double Run) -> TOptional<double> {
            const auto Height = Surface->GetHeightAtLocation(Centre + Direction * Run, EHeightfieldSource::Complex);
            if (Height.IsSet()) return *Height - Feet.Z;
            return {};
        });
        return LastGroundPitch;
    }

    void ReadSurroundings(const ACharacter &Body, const FVector &Pivot, double Reach) {
        if (CrowdFrame == GFrameCounter) return;
        CrowdFrame = GFrameCounter;
        Path.People.Reset();
        const auto *Shape = Body.GetCapsuleComponent();
        Path.Shoulder = Shape->GetScaledCapsuleRadius();
        Path.Clearance = FMythicUIStyle::Get().MenuCameraRadius;
        const double HalfHeight = Shape->GetScaledCapsuleHalfHeight();
        Path.HalfHeight = HalfHeight;
        auto *World = Body.GetWorld();
        if (const auto *Floor = Cast<ALandscapeProxy>(Body.GetCharacterMovement()->CurrentFloor.HitResult.GetActor())) {
            Terrain = Floor;
        } else if (!Terrain.IsValid() || !Pivot.Equals(LastGroundStart + FVector::UpVector * HalfHeight)) {
            Terrain.Reset();
            // A prop can support the player while the camera still crosses the hill behind it.
            TArray<FHitResult> Hits;
            World->LineTraceMultiByObjectType(Hits, Pivot, Pivot - FVector::UpVector * (Reach + HalfHeight),
                FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(SCENE_QUERY_STAT(MythicPortraitGround), false, &Body));
            for (const FHitResult &Hit : Hits) {
                if (const auto *Surface = Cast<ALandscapeProxy>(Hit.GetActor())) {
                    Terrain = Surface;
                    break;
                }
            }
        }
        Companion.Reset();
        if (Speaker.IsValid()) {
            const FMythicEntityPresentationView Person(World, Speaker);
            if (Person.IsVisible() && !Person.IsSite() && !Person.IsBody()) {
                Companion = Person.GetComponent()
                    ? Person.GetPresentationAnchorWorldLocation() - FVector::UpVector * FMythicUIStyle::Get().SpeakerDrop
                    : Person.GetInteractionWorldLocation();
            }
        }
        const auto *Rows = World->GetSubsystem<UMythicNpcReplicationSubsystem>();
        if (!Rows) return;
        const double Extra = Companion ? FVector::Dist(Pivot, *Companion) : 0.;
        Rows->GatherNearby(Pivot, Reach + HalfHeight + Extra, Nearby);
        const double Now = UMythicClockSubsystem::Now(*World);
        for (const auto Entity : Nearby) {
            const auto *Row = Rows->Find(Entity);
            if (!Row || !Row->Frame.IsCharacter() || !Row->Frame.ContactRadius
                || !FMythicEntityPresentationView(World, Row->Frame.Instance).IsVisible()) continue;
            const auto Volume = Row->ContactAt(Now);
            const auto Offset = Volume.Center - Pivot;
            if (FMath::Abs(Offset.Z) > HalfHeight + Volume.HalfHeight + Path.Clearance) continue;
            Path.People.Add({Offset, Volume.Radius, Volume.HalfHeight});
        }
    }

    FVector2D ConversationAngles(const FVector &Pivot, double Distance, double Span) const {
        const auto &Style = FMythicUIStyle::Get();
        const FVector Offset = Companion.Get(Partner.GetValue()) - Pivot;
        const double Slope = Span * (Style.VisitSubjectX - Style.PackSubjectX);
        return FMythicPortraitPath::SpeakerYaws(Offset, Style.VisitViewPitch, Distance, Slope);
    }

    // A post can hide a shoulder even when the head and feet are clear.
    double FindPortraitYaw(const ACharacter &Body, const FVector &Pivot, double Distance, double Span) const {
        const auto &Style = FMythicUIStyle::Get();
        const auto *World = Body.GetWorld();
        const auto *Capsule = Body.GetCapsuleComponent();
        const FCollisionQueryParams Params(SCENE_QUERY_STAT(MythicPortraitSight), true, &Body);
        const auto Probe = FCollisionShape::MakeSphere(Style.MenuCameraRadius);
        const auto Blocked = [&](const FVector &Start, const FVector &End) {
            return World->SweepTestByChannel(Start, End, FQuat::Identity, ECC_Camera, Probe, Params)
                || World->SweepTestByChannel(Start, End, FQuat::Identity, ECC_Visibility, Probe, Params);
        };
        // Hiding an awning affects one view. Hiding a shared skinned proxy removes a whole crowd.
        TOptional<double> FreeArc, FreeEnd;
        const auto Clear = [&](double Yaw) {
            if (!Path.CanSweep(Yaw, Yaw, Distance)) return false;
            if (!FreeEnd) FreeEnd = Yaw;
            if (!Path.CanSweep(StartYaw, Yaw, Distance)) return false;
            if (!FreeArc) FreeArc = Yaw;
            const FRotator Orbit(Partner ? Style.VisitViewPitch : Style.PackViewPitch, Yaw, 0.);
            const FVector End = Pivot + Orbit.Vector() * Distance;
            const FVector Rise = FVector::UpVector * (Capsule->GetScaledCapsuleHalfHeight() - Style.MenuCameraRadius);
            const FVector Shoulder = Orbit.RotateVector(FVector::RightVector) * Capsule->GetScaledCapsuleRadius();
            return !Blocked(Pivot, End) && !Blocked(Pivot + Rise, End) && !Blocked(Pivot - Rise, End)
                && !Blocked(Pivot + Shoulder, End) && !Blocked(Pivot - Shoulder, End);
        };
        const double Front = Body.GetActorRotation().Yaw;
        if (Partner) {
            auto Pair = ConversationAngles(Pivot, Distance, Span);
            FVector Facing = FVector::ZeroVector;
            if (const auto *Rows = Companion ? World->GetSubsystem<UMythicNpcReplicationSubsystem>() : nullptr) {
                if (const auto *Person = Rows->FindView(Speaker)) {
                    Facing = Person->Sample(UMythicClockSubsystem::Now(*World)).GetUnitAxis(EAxis::X);
                }
            }
            const auto Faces = [&](double Yaw) {
                const FVector Lens = FRotator(Style.VisitViewPitch, Yaw, 0.).Vector() * Distance;
                return FMythicPortraitPath::Faces(Lens, Body.GetActorForwardVector(), Companion.Get(*Partner) - Pivot, Facing);
            };
            auto First = Faces(Pair.X);
            auto Second = Faces(Pair.Y);
            if (Second.PreferTo(First)) {
                Swap(Pair.X, Pair.Y);
                Swap(First, Second);
            }
            if (Clear(Pair.X)) return Pair.X;
            // Lift over a passer-by instead of ending the visit behind either face.
            if (FreeEnd && ((First.ShowsBoth() && !Second.ShowsBoth()) || (First.Player >= 0. && Second.Player < 0.)))
                return Pair.X;
            if (Clear(Pair.Y)) return Pair.Y;
            if (FreeEnd) return FreeArc.Get(FreeEnd.GetValue());
        }
        for (const double Angle : {double(Style.PackViewYaw), -double(Style.PackViewYaw),
                double(Style.PackSideAngle), -double(Style.PackSideAngle)}) {
            if (Clear(Front + Angle)) return Front + Angle;
        }
        // Lift clears passing bystanders so the camera can still settle in front.
        if (FreeEnd) return FreeArc.Get(FreeEnd.GetValue());
        for (const double Angle : {90., -90.}) {
            if (Clear(Front + Angle)) return Front + Angle;
        }
        return FreeArc.Get(FreeEnd.Get(Front + Style.PackViewYaw));
    }

    void Frame(FMinimalViewInfo &View, const ACharacter &Body, float Blend, float Aspect) {
        const auto &Style = FMythicUIStyle::Get();
        const auto *Capsule = Body.GetCapsuleComponent();
        const double HalfHeight = Capsule->GetScaledCapsuleHalfHeight();
        const double Radius = Capsule->GetScaledCapsuleRadius();
        const FVector Pivot = Capsule->GetComponentLocation();
        const FVector From = View.Location - Pivot;
        if (HalfHeight <= 0 || From.ContainsNaN()) return;

        const float TargetFov = Partner ? Style.VisitViewFOV : Style.PackViewFOV;
        const double HalfWidth = FMath::Tan(FMath::DegreesToRadians(TargetFov * .5));
        // Limit the portrait by width too, or equipment overlaps the shoulders in narrow windows.
        const double Usable = FMythicUIStyle::SafeFraction();
        const double Field = FMythicUIStyle::ReadingFraction(Aspect, Usable);
        const double FrameAspect = FMath::Max(double(Aspect), double(Style.ReadingAspect));
        const double PortraitDistance = HalfHeight * FrameAspect / (Style.PackBodyFraction * HalfWidth * Usable);
        const bool bClose = bFirstPerson || From.Size() < HalfHeight;
        const FRotator Start = bClose ? (-View.Rotation.Vector()).Rotation() : From.Rotation();
        ReadSurroundings(Body, Pivot, FMath::Max(PortraitDistance, From.Size()));
        const double Span = 2. * HalfWidth * Field;
        if (!PortraitYaw && Companion) {
            // Keep the frame steady when the speaker shifts weight or the player switches to trade.
            const double Across = Span * PortraitDistance * (Style.VisitSubjectX - Style.PackSubjectX);
            ConversationDepth = FMythicPortraitPath::ConversationDepth(*Companion - Pivot, Style.VisitViewPitch, Across);
        }
        const double Distance = PortraitDistance + ConversationDepth;
        if (!PortraitYaw) {
            StartYaw = Start.Yaw;
            const double End = FindPortraitYaw(Body, Pivot, Distance, Span);
            PortraitYaw = StartYaw + FMath::FindDeltaAngleDegrees(StartYaw, End);
        } else if (Partner && !FMath::IsNearlyEqual(FramedAspect, double(Aspect))) {
            const double Previous = PortraitYaw.GetValue();
            const double Next = FMythicPortraitPath::NearestAngle(Previous, ConversationAngles(Pivot, Distance, Span));
            if (Path.CanSweep(Previous, Next, Distance)) PortraitYaw = Next;
        }
        FramedAspect = Aspect;
        const double Sweep = PortraitYaw.GetValue() - StartYaw;
        const double Pull = bClose ? FMath::SmoothStep(0., double(Style.PortraitPullFraction), double(CameraProgress())) : double(Blend);
        const double Turn = bClose ? FMath::SmoothStep(Radius / Distance, 1., double(Blend)) : double(Blend);
        const double Pan = StartYaw + FMath::FindDeltaAngleDegrees(StartYaw, Start.Yaw) * (1. - Turn) + Sweep * Turn;
        const double Pitch = FMath::Lerp(Start.Pitch, double(Partner ? Style.VisitViewPitch : Style.PackViewPitch), Pull);
        // Interpolate visible width so the character cannot shrink in the middle of a lens change.
        const float FieldAngle = FMath::Lerp(View.FOV, TargetFov, Blend);
        const double StartWidth = bClose ? 0. : From.Size() * FMath::Tan(FMath::DegreesToRadians(View.FOV * .5));
        const double Arm = FMath::Lerp(StartWidth, Distance * HalfWidth, Pull)
            / FMath::Tan(FMath::DegreesToRadians(FieldAngle * .5));
        const FVector Centre = bClose ? Pivot + Path.Retreat(From, Arm, Pull) : Pivot;
        const FRotator AimOffset = bClose ? FRotator::ZeroRotator : (View.Rotation - (-From).Rotation()).GetNormalized();
        const double Lift = Path.Lift(Pan, Pitch, Arm);
        const double Raised = FMath::Lerp(Pitch, Lift, FMath::SmoothStep(0., double(Style.PortraitClearFraction), double(Blend)));
        const FRotator Orbit(GroundPitch(Centre, Pivot, Pan, Raised, Arm), Pan, 0.);
        View.Location = Centre + Orbit.Vector() * Arm;
        View.Rotation = ((-Orbit.Vector()).Rotation() + AimOffset * (1.f - Blend)).GetNormalized();

        // Shifting the lens keeps the body in the same gap at every aspect ratio.
        View.FOV = FieldAngle;
        if (!View.bConstrainAspectRatio) View.AspectRatio = FMath::Lerp(View.AspectRatio, Aspect, Blend);
        const auto Framing = FVector2D((1. - 2. * SubjectX()) * Field, 2. * Style.PackSubjectY - 1.);
        View.OffCenterProjectionOffset = FMath::Lerp(View.OffCenterProjectionOffset, Framing, double(Blend));

        Focus(View, Pivot, HalfHeight, bStill ? FMath::SmoothStep(0.f, 1.f, Position) : Blend);
    }
};

void UMythicLocalPlayer::FrameCharacter(const UObject &Owner) {
    const auto *Settings = UMythicUserSettings::Get();
    const auto &Style = FMythicUIStyle::Get();
    if (!Settings || !Settings->GetFrameMenuSubject() || Style.PackBodyFraction <= 0.f
        || Style.PackViewFOV <= 0.f || Style.CharacterOpenSeconds <= 0.f || Style.CharacterCloseSeconds <= 0.f
        || Style.VisitOpenSeconds <= 0.f || Style.VisitCloseSeconds <= 0.f) return;
    const auto *PC = GetPlayerController(GetWorld());
    auto *Body = PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
    if (!Body || PC->GetViewTarget() != Body || !FMythicMenuView::CanFrame(*Body, *PC)) return;
    if (MenuView && MenuView->Character.Get() == Body && (!MenuView->Partner || MenuView->Owner.Get() == &Owner)) {
        if (MenuView->Owner != &Owner) MenuView->RevealPanel(1.f);
        MenuView->Owner = &Owner;
        MenuView->bClosing = false;
        AlignMenuView(Owner, Style.PackSubjectX);
        MenuView->RevealPanel(MenuView->Position);
        return;
    }
    if (MenuView) MenuView->RevealPanel(1.f);
    MenuView = MakeShared<FMythicMenuView>();
    // Unreal's fallback post-process material draws a bright border. Never introduce it mid-turn.
    if (auto *Material = Style.SubjectMaterial.Get(); Material && Material->IsComplete()) {
        if (!SubjectGrade) SubjectGrade = UMaterialInstanceDynamic::Create(Material, this);
        MenuView->SubjectGrade = SubjectGrade;
    }
    if (auto *Layout = UPrimaryGameLayout::GetPrimaryGameLayout(this); Layout && Layout->WidgetTree) {
        Layout->WidgetTree->ForEachWidget([this](UWidget *Widget) {
            // The page verbs and CommonUI Back share the row but have separate input owners.
            if (auto *Bar = Cast<UCommonBoundActionBar>(Widget)) MenuView->Commands = Bar->GetParent();
        });
    }
    MenuView->Character = Body;
    const auto *Intent = PC->FindComponentByClass<UMythicAbilityIntentComponent>();
    MenuView->bFirstPerson = Intent && Intent->GetSelectedCameraMode().bHideOwnerHead;
    MenuView->Owner = &Owner;
    MenuView->RevealPanel(0.f);
}

void UMythicLocalPlayer::FrameConversation(const UObject &Owner, const FVector &Subject,
    const FMythicEntityPresentationInstance &Speaker) {
    if (Subject.ContainsNaN()) return;
    // Opening a counter from dialogue must not restart a partly completed turn.
    if (MenuView && MenuView->Partner && Speaker.IsValid() && MenuView->Speaker == Speaker) {
        if (MenuView->Owner != &Owner) MenuView->RevealPanel(1.f);
        MenuView->Owner = &Owner;
        MenuView->bClosing = false;
        AlignMenuView(Owner, FMythicUIStyle::Get().PackSubjectX);
        MenuView->Partner = Subject;
        MenuView->RevealPanel(MenuView->Position);
        return;
    }
    FrameCharacter(Owner);
    if (MenuView && MenuView->Owner == &Owner) {
        MenuView->Partner = Subject;
        MenuView->Speaker = Speaker;
        MenuView->OpeningTime = FMythicUIStyle::Get().VisitOpenSeconds;
        MenuView->ClosingTime = FMythicUIStyle::Get().VisitCloseSeconds;
    }
}

void UMythicLocalPlayer::AlignMenuView(const UObject &Owner, float Centre, UWidget *IncomingPage, UWidget *PageActions) {
    if (!MenuView || MenuView->Owner != &Owner) return;
    if (!FMath::IsNearlyEqual(Centre, MenuView->TargetX)) {
        MenuView->StartX = MenuView->SubjectX();
        MenuView->TargetX = Centre;
        MenuView->Alignment = MenuView->Position > 0.f ? 0.f : 1.f;
    }
    if (IncomingPage && MenuView->Alignment < 1.f && MenuView->IncomingPage != IncomingPage) {
        MenuView->FinishPage();
        MenuView->IncomingPage = IncomingPage;
        MenuView->IncomingActions = PageActions;
        MenuView->RevealPanel(MenuView->Position);
    }
}

bool UMythicLocalPlayer::IsFramingPlayer(const APawn &Pawn) const {
    return MenuView && MenuView->Character.Get() == &Pawn;
}

void UMythicLocalPlayer::ReleaseMenuView(const UObject &Owner, bool bKeepPanelVisible) {
    if (!MenuView || MenuView->Owner != &Owner) return;
    MenuView->bClosing = true;
    MenuView->FinishPage();
    if (bKeepPanelVisible) {
        MenuView->RevealPanel(1.f);
        MenuView->Owner.Reset();
    }
}

void UMythicLocalPlayer::SetCameraPreview(const UObject &Owner, bool bPreview, bool bFromEyes,
                                          FVector2D Sides, const UWidget *Actions) {
    if (bPreview) {
        CameraPreview = &Owner;
        bEyeLevel = bFromEyes;
        PreviewSides = Sides;
        PreviewActions = Actions;
    } else if (CameraPreview == &Owner) {
        CameraPreview.Reset();
        PreviewActions.Reset();
    }
}

void UMythicLocalPlayer::WatchWind(UMaterialInstanceDynamic &Brush) {
    const FName Parameter = FMythicUIStyle::Get().ClothWindViewParameter;
    FLinearColor Previous;
    if (!Brush.GetVectorParameterValue(Parameter, Previous)) return;
    WindBrushes.AddUnique(&Brush);
    Brush.SetVectorParameterValue(Parameter, WindView);
}

void UMythicLocalPlayer::ReleaseWind(UMaterialInstanceDynamic &Brush) {
    WindBrushes.RemoveSingleSwap(&Brush, EAllowShrinking::No);
}

void UMythicLocalPlayer::UpdateWindView(const FVector &Camera, double ViewYaw) {
    // The player feels the wind at their feet, even when the camera circles them or rises overhead.
    const auto *PC = GetPlayerController(GetWorld());
    const APawn *Body = PC ? PC->GetPawn() : nullptr;
    const FVector WindSample = Body ? Body->GetActorLocation() : Camera;
    double Sin, Cos;
    FMath::SinCos(&Sin, &Cos, FMath::DegreesToRadians(ViewYaw));
    const FLinearColor View(WindSample.X, WindSample.Y, -Sin, Cos);
    if (WindView.Equals(View)) return;
    WindView = View;
    const FName Parameter = FMythicUIStyle::Get().ClothWindViewParameter;
    for (int32 Index = WindBrushes.Num() - 1; Index >= 0; --Index) {
        if (auto *Brush = WindBrushes[Index].Get()) {
            Brush->SetVectorParameterValue(Parameter, View);
        } else {
            WindBrushes.RemoveAtSwap(Index, 1, EAllowShrinking::No);
        }
    }
}

FSceneView *UMythicLocalPlayer::CalcSceneView(FSceneViewFamily *Family, FVector &Location, FRotator &Rotation,
    FViewport *Viewport, FViewElementDrawer *Drawer, int32 StereoViewIndex) {
    const auto *Settings = UMythicUserSettings::Get();
    if (MenuView) {
        MenuView->Advance(Settings && Settings->GetReducedInterfaceMotion());
        if (const auto *Body = MenuView->Character.Get()) {
            MenuView->SettleBoots(*Body);
            MenuView->UpdatePortraitDepth(*Body);
        }
    }
    if (CameraPreview.IsValid() || PreviewBlend > 0.f) {
        const auto &Style = FMythicUIStyle::Get();
        const bool bOpening = CameraPreview.IsValid();
        const auto *Screen = Cast<UWidget>(CameraPreview.Get());
        if (Screen && PreviewActions.IsValid()) {
            const auto &Page = Screen->GetCachedGeometry();
            const auto &Actions = PreviewActions->GetCachedGeometry();
            const double Height = Page.GetLocalSize().Y;
            if (Height > 0. && Actions.GetLocalSize().Y > 0.) {
                const auto Above = Actions.LocalToAbsolute(FVector2D(0., -Actions.GetLocalSize().Y));
                const double LocalFootLine = 2. * Page.AbsoluteToLocal(Above).Y / Height - 1.;
                FootLine = FMath::Clamp(LocalFootLine, 0., 1.) * FMythicUIStyle::SafeFraction();
            }
        }
        const float Duration = bOpening ? Style.RevealSeconds : Style.RetireSeconds;
        const float Step = Settings && Settings->GetReducedInterfaceMotion() ? 1.f
            : float(FApp::GetDeltaTime()) / Duration;
        PreviewBlend = FMath::Clamp(PreviewBlend + (bOpening ? Step : -Step), 0.f, 1.f);
    }
    if (CameraPreview.IsValid() || PausedPreview.IsValid()) {
        auto *PC = GetPlayerController(GetWorld());
        if (Family->bWorldIsPaused && PC && (CameraPreview.IsValid() || PausedPreview == PC)) {
            // Continue the return blend after the page closes if the pause menu is still up.
            PausedPreview = PC;
            if (auto *Manager = Cast<AMythicPlayerCameraManager>(PC->PlayerCameraManager)) {
                Manager->RefreshPausedPreview();
                Family->bWorldIsPaused = false;
            }
        } else {
            PausedPreview.Reset();
        }
    }
    FSceneView *View = Super::CalcSceneView(Family, Location, Rotation, Viewport, Drawer, StereoViewIndex);
    if (View && !WindBrushes.IsEmpty()) UpdateWindView(Location, Rotation.Yaw);
    if (View && View->UnscaledViewRect.Size() != PreviousViewSize) {
        PreviousViewSize = View->UnscaledViewRect.Size();
        if (Family->bWorldIsPaused) {
            // The cloud pass otherwise keeps sampling the old viewport until play resumes.
            View->bCameraCut = true;
            Family->bWorldIsPaused = false;
        }
    }
    if (MenuView) MenuView->RevealPanel(MenuView->Position);
    if (View && (MenuView || CameraPreview.IsValid() || PreviewBlend > 0.f)) {
        // The loot beams share one effect that can extend far beyond the picked item.
        const auto *Loot = GetWorld()->GetSubsystem<UMythicWorldItemVisualSubsystem>();
        if (const auto *Glow = Loot ? Loot->GetLootGlows() : nullptr) {
            View->HiddenPrimitives.Add(Glow->GetPrimitiveSceneId());
        }
        const auto *PC = GetPlayerController(GetWorld());
        const auto *Body = PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
        if (Body && PC->GetViewTarget() == Body && Body->GetCharacterMovement()
            && FVector::DistSquared(Location, Body->GetActorLocation()) > FMath::Square(Body->GetCapsuleComponent()->GetScaledCapsuleHalfHeight())) {
            const float Reveal = MenuView ? FMath::Max(MenuView->CameraProgress(), PreviewBlend) : PreviewBlend;
            FMythicMenuView::LowerGrass(*View, *Body, GetLocalPlayerIndex(), Reveal);
            const auto *Terrain = MenuView ? MenuView->Terrain.Get()
                : Cast<ALandscapeProxy>(Body->GetCharacterMovement()->CurrentFloor.HitResult.GetActor());
            Family->ViewExtensions.Add(MakeShared<FMythicFigureVisibility, ESPMode::ThreadSafe>(*View, *Body,
                Location, Terrain, MenuView ? MenuView->Companion : TOptional<FVector>()));
        }
    }
    if (View && Settings && !Settings->GetCameraVignette()) {
        // Apply the player's choice after camera and level volumes have blended for this viewport.
        View->FinalPostProcessSettings.VignetteIntensity = 0.f;
    }
    return View;
}

void UMythicLocalPlayer::FramePreview(FMinimalViewInfo &View) const {
    const auto *PC = GetPlayerController(GetWorld());
    const auto *Body = PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
    if (!Body || PC->GetViewTarget() != Body || !ViewportClient || !ViewportClient->Viewport) return;
    const FIntPoint Pixels = ViewportClient->Viewport->GetSizeXY();
    const FIntPoint Extent(FMath::TruncToInt(Pixels.X * Size.X), FMath::TruncToInt(Pixels.Y * Size.Y));
    if (Extent.X <= 0 || Extent.Y <= 0) return;
    const double Field = FMythicUIStyle::ReadingFraction(double(Extent.X) / Extent.Y, FMythicUIStyle::SafeFraction());
    FVector2D Pan((PreviewSides.Y - PreviewSides.X) * Field, 0.);
    const auto *Capsule = Body->GetCapsuleComponent();
    const FVector ToBody = Capsule->GetComponentLocation() - View.Location;
    const FVector Forward = View.Rotation.Vector();
    const double Depth = FVector::DotProduct(ToBody, Forward);
    const double HalfHeight = Capsule->GetScaledCapsuleHalfHeight();
    if (Depth > HalfHeight && View.FOV > 0.f) {
        // A wide window may preserve vertical FOV. Project with the same axis and lens as the game.
        FSceneViewProjectionData Data;
        Data.SetViewRectangle(FIntRect(FIntPoint::ZeroValue, Extent));
        FMinimalViewInfo Lens = View;
        FMinimalViewInfo::CalculateProjectionMatrixGivenView(Lens, AspectRatioAxisConstraint, ViewportClient->Viewport, Data);

        const double Radius = Capsule->GetScaledCapsuleRadius();
        const double Across = Data.ProjectionMatrix.M[0][0] / Depth;
        const double Gap = (1. - PreviewSides.X - PreviewSides.Y) * Field;
        const double Room = FMath::Max(0., Gap - Radius * Across);
        const double Side = FVector::DotProduct(ToBody, View.Rotation.RotateVector(FVector::RightVector)) * Across;
        const double Clear = FMath::SmoothStep(HalfHeight, HalfHeight + Radius, Depth);
        Pan.X += (Side - FMath::Clamp(Side, -Room, Room)) * Clear;

        // A close-up can fill the screen. Do not chase the feet if it would cut off the head.
        const FVector Down = -View.Rotation.RotateVector(FVector::UpVector);
        const auto Y = [&](const FVector &Point) {
            const double Z = FMath::Max(UE_DOUBLE_SMALL_NUMBER, FVector::DotProduct(Point, Forward));
            return FVector::DotProduct(Point, Down) * Data.ProjectionMatrix.M[1][1] / Z;
        };
        const FVector Crown = FVector::UpVector * HalfHeight;
        // A planted foot can project below the centre of the capsule on a slope.
        const FVector Stance = Forward.GetSafeNormal2D() * Radius;
        const FVector Base = ToBody - Crown;
        const double Lowest = FMath::Max(Y(Base - Stance), Y(Base + Stance));
        const double Above = FMath::Max(0., FootLine + Y(ToBody + Crown));
        const double Below = FMath::Max(0., Lowest - FootLine);
        Pan.Y -= FMath::Min(Above, Below) * Clear;
    }
    View.OffCenterProjectionOffset += Pan * FMath::SmoothStep(0.f, 1.f, PreviewBlend);
}

void UMythicLocalPlayer::GetViewPoint(FMinimalViewInfo &View) const {
    Super::GetViewPoint(View);
    if (!MenuView) {
        if (PreviewBlend > 0.f && View.ProjectionMode == ECameraProjectionMode::Perspective) FramePreview(View);
        return;
    }
    const auto *PC = GetPlayerController(GetWorld());
    const auto *Body = MenuView->Character.Get();
    const auto *Settings = UMythicUserSettings::Get();
    if (!Body || !PC || PC->GetPawn() != Body || PC->GetViewTarget() != Body ||
        !Settings || !Settings->GetFrameMenuSubject() || View.ProjectionMode != ECameraProjectionMode::Perspective) {
        MenuView->RevealPanel(1.f);
        MenuView.Reset();
        return;
    }
    if (!MenuView->Owner.IsValid() || !FMythicMenuView::CanFrame(*Body, *PC, true)) MenuView->bClosing = true;
    const float Progress = MenuView->CameraProgress();
    if (MenuView->bClosing && Progress <= 0.f) {
        MenuView->RevealPanel(1.f);
        MenuView.Reset();
        return;
    }
    const FIntPoint ViewportDimensions = ViewportClient && ViewportClient->Viewport
        ? ViewportClient->Viewport->GetSizeXY() : FIntPoint::ZeroValue;
    const double Width = ViewportDimensions.X * Size.X;
    const double Height = ViewportDimensions.Y * Size.Y;
    const float Aspect = View.bConstrainAspectRatio || Width <= 0. || Height <= 0.
        ? View.AspectRatio : static_cast<float>(Width / Height);
    MenuView->Frame(View, *Body, FMath::SmoothStep(0.f, 1.f, Progress), FMath::Max(1.f, Aspect));
    View.DesiredFOV = View.FOV;
}
