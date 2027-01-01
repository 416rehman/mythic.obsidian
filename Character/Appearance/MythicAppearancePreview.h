#pragma once
#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "Engine/StreamableManager.h"
#include "MythicAppearanceTypes.h"
#include "MythicAppearancePreview.generated.h"

class FPreviewScene;
class UTextureRenderTarget2D;
class USkeletalMeshComponent;
class USceneCaptureComponent2D;
class UMythicAppearanceRenderer;
class UDirectionalLightComponent;
class USkeletalMesh;

/** One light to try in the fitting room. The world clock and equipment colours are untouched. */
USTRUCT(BlueprintType)
struct FMythicPortraitLight {
    GENERATED_BODY()

    /** Name beside the lantern when this lighting is active. */
    UPROPERTY(EditAnywhere) FText Label;
    /** Light direction in degrees. A more negative pitch deepens the shadows around the eyes. */
    UPROPERTY(EditAnywhere) FRotator Direction = FRotator(-40, 165, 0);
    /** The face and hair pick up this colour on their lit side. */
    UPROPERTY(EditAnywhere) FLinearColor Tint = FLinearColor::White;
    /** Illumination in lux. Raise for brighter skin and metal highlights. Zero leaves only the bounce light. */
    UPROPERTY(EditAnywhere, meta=(ClampMin="0", Units="Lux")) float Illuminance = UE_PI;
    /** The colour of the light reaching shadows on the figure. */
    UPROPERTY(EditAnywhere) FLinearColor Bounce = FLinearColor::White;
    /** Bounce light in lux. Raise to distinguish dark hair from fabric. Zero leaves the shaded side unlit. */
    UPROPERTY(EditAnywhere, meta=(ClampMin="0", Units="Lux")) float Fill = UE_PI * 0.65f;
};

struct FMythicPortraitView {
    FVector Focus;
    float Height;

    FVector2f FloorUV(const FVector& Foot, const FVector& TowardCamera, float Width, float Distance) const;
};

/** One lens for creation and for the equipped character. The pose comes from the fitted head. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicPortraitLens {
    GENERATED_BODY()

    /** Pivot on the fitted head. Choose the bone that stays between the ears as the character turns. */
    UPROPERTY(EditAnywhere) FName Head = TEXT("head");
    /** Left eye on the visible head. The pair sets the eye line for both the figure and the close view. */
    UPROPERTY(EditAnywhere) FName LeftEye = TEXT("eye_l");
    /** Right eye on the visible head. Both eyes must exist on each fitted skeleton. */
    UPROPERTY(EditAnywhere) FName RightEye = TEXT("eye_r");
    /** Horizontal angle in degrees. A smaller angle moves the lens back to soften perspective on the face. */
    UPROPERTY(EditAnywhere, meta=(ClampMin="10", ClampMax="60", Units="deg")) float FieldOfView = 28.f;
    /** Extra height in cm above the eyes when fitting a standing figure, including hair or headgear. */
    UPROPERTY(EditAnywhere, meta=(ClampMin="0", Units="cm")) float Crown = 19.f;
    /** Fraction of the portrait filled by the standing figure. Lower it for more room above the hair and below the feet. */
    UPROPERTY(EditAnywhere, meta=(ClampMin="0.4", ClampMax="0.9")) float BodyFill = .8f;
    /** Height in cm visible at the face preset. Increase to include more shoulder. */
    UPROPERTY(EditAnywhere, meta=(ClampMin="48", Units="cm")) float FaceHeight = 62.f;
    /** Eye position from the top of the close portrait as a fraction of its height. Raise to leave room for hair. */
    UPROPERTY(EditAnywhere, meta=(ClampMin="0.35", ClampMax="0.5")) float EyeLine = .42f;
    /** Yaw in degrees from the front when resetting the whole figure. Positive angles show the other shoulder. */
    UPROPERTY(EditAnywhere, meta=(Units="deg")) float BodyYaw = 21.f;
    /** Yaw in degrees from the front when inspecting a face. Zero keeps both eyes equally close. */
    UPROPERTY(EditAnywhere, meta=(Units="deg")) float FaceYaw = 5.f;
    /** Fill light rotation in degrees from the lens. A small upward pitch brings out the shadowed eye as the view turns. */
    UPROPERTY(EditAnywhere) FRotator FillFromView = FRotator(8, -18, 0);
    /** Reflection strength from the main light. Lower it towards zero for less glare on hair, skin and metal. */
    UPROPERTY(EditAnywhere, meta=(ClampMin="0", ClampMax="1")) float Highlights = .35f;
    /** Zoom steps between the full figure and the face. One extra step is available beyond each preset. */
    UPROPERTY(EditAnywhere, meta=(ClampMin="6")) int32 ZoomSteps = 8;
    /** Time in seconds to move between both presets with a fully pressed trigger. Raise for slower zoom. */
    UPROPERTY(EditAnywhere, meta=(ClampMin="0.1", Units="s")) float ZoomSeconds = 1.6f;
    /** Degrees per press of a turn button. Smaller values make finer adjustments. */
    UPROPERTY(EditAnywhere, meta=(ClampMin="1", Units="deg")) float TurnStep = 30.f;
    /** Degrees per second at full stick deflection. Raise to inspect the back more quickly. */
    UPROPERTY(EditAnywhere, meta=(ClampMin="1")) float TurnSpeed = 90.f;
    /** Degrees turned by dragging across the width of the portrait. Raise to turn further on a short drag. */
    UPROPERTY(EditAnywhere, meta=(ClampMin="1", Units="deg")) float DragAngle = 270.f;
    /** Ignore smaller stick and trigger movements. Raise if a worn controller turns or zooms by itself. */
    UPROPERTY(EditAnywhere, meta=(ClampMin="0", ClampMax="0.95")) float DeadZone = .18f;

    FMythicPortraitView Compose(const FVector& Pivot, double EyeHeight, float Zoom) const;
};

/** One isolated scene per open editor. Contains no pawn, inventory, ASC or network driver. */
UCLASS()
class MYTHIC_API UMythicAppearancePreview : public UObject {
    GENERATED_BODY()
public:
    UMythicAppearancePreview();
    virtual ~UMythicAppearancePreview() override;
    virtual void BeginDestroy() override;
    bool Start(USkeletalMesh* Mesh, const FMythicPortraitLens& Setup);
    void Light(const FMythicPortraitLight& Setup, float Seconds);
    void Stop();
    void Apply(const FMythicAppearancePublicState& State);
    void Tick(float Delta, float SettleSeconds = 0.f);
    void Orbit(float Degrees);
    void Zoom(float Steps);
    bool CanZoom(float Steps) const { return !FMath::IsNearlyEqual(NextZoom(Steps), ZoomLevel); }
    void ResetView();
    void FrameFace(bool bClose);
    void TryBody(const FMythicBodyShape& Shape);
    UTextureRenderTarget2D* GetTexture() const { return Target; }
    const FLinearColor& GetFootprints() const { return Footprints; }
    float GetCloseWeight() const { return FMath::Clamp(CameraZoom / Lens.ZoomSteps, 0.f, 1.f); }
    bool IsReady() const;
    bool HasFailed() const;
private:
    bool PlaceCamera();
    FMythicPortraitLens Lens;
    TWeakObjectPtr<USkeletalMeshComponent> FittedPose;
    int32 Head = INDEX_NONE, LeftEye = INDEX_NONE, RightEye = INDEX_NONE;
    int32 LeftFoot = INDEX_NONE, RightFoot = INDEX_NONE;
    FLinearColor Footprints = FLinearColor::Transparent;
    void AdvanceLight(float Step);
    UPROPERTY(Transient) TObjectPtr<UDirectionalLightComponent> BounceLight;
    FMythicPortraitLight From, To;
    float LightTime = 0.f, LightDuration = 0.f;
    TUniquePtr<FPreviewScene> Scene;
    TSharedPtr<FStreamableHandle> IdleLoad;
    UPROPERTY(Transient) TObjectPtr<AActor> Avatar;
    UPROPERTY(Transient) TObjectPtr<USkeletalMeshComponent> Driver;
    UPROPERTY(Transient) TObjectPtr<UMythicAppearanceRenderer> Renderer;
    UPROPERTY(Transient) TObjectPtr<USceneCaptureComponent2D> Capture;
    UPROPERTY(Transient) TObjectPtr<UTextureRenderTarget2D> Target;
    FName Frame;
    FMythicAppearancePublicState PendingState;
    FTimerHandle IdleDeadline;
    bool bUpdateBody = false;
    bool bInspectFace = false;
    bool bIdleReady=false,bIdleFailed=false;
    uint32 Generation=0;
    float NextZoom(float Steps) const { return FMath::Clamp(ZoomLevel + Steps, -1.f, Lens.ZoomSteps + 1.f); }

    float Accumulator = 0.f, Yaw = 0.f, ZoomLevel = 0.f;
    float CameraYaw = 0.f, CameraZoom = 0.f;
    bool bFramed = false;
    bool bPoseFailed = false;
};
