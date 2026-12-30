#include "UI/Widgets/MythicCombatUtilityOverlay.h"
#include "UI/MythicSignalPalette.h"
#include "UI/Settings/MythicUserSettings.h"
#include "CommonTextBlock.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Image.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Player/MythicPlayerController.h"
#include "Interaction/Attention/MythicEntityAttentionSubsystem.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "SceneView.h"
#include "Slate/SGameLayerManager.h"
#include "UI/MythicUIManagerSubsystem.h"
#include "UI/MythicUIStyle.h"
#include "UI/Nameplate/MythicNameplateDirector.h"
#include "UI/Widgets/MythicInterfaceAudioSubsystem.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"

FMythicSignalPlacement FMythicSignalPlacement::Fit(FVector2D Offset, bool bBehind, FVector2D ViewCentre, FVector2D Reach,
                                                    FVector2D Size, TConstArrayView<FBox2D> Taken) {
    const FVector2D Limit = (Reach - Size * .5).ComponentMax(FVector2D::ZeroVector);
    FVector2D Direction = FVector2D::ZeroVector;
    if (bBehind || FMath::Abs(Offset.X) > Limit.X || FMath::Abs(Offset.Y) > Limit.Y) {
        Direction = Offset.GetSafeNormal();
        if (Direction.IsNearlyZero()) Direction = FVector2D(0., 1.);
        const auto Distance = [](double Available, double Component) {
            return FMath::IsNearlyZero(Component) ? DBL_MAX : Available / FMath::Abs(Component);
        };
        Offset = Direction * FMath::Min(Distance(Limit.X, Direction.X), Distance(Limit.Y, Direction.Y));
    }

    const FVector2D Home = ViewCentre + Offset;
    const FVector2D Half = Size * .5;
    const auto Clear = [&](FVector2D At) {
        const FBox2D Bounds(At - Half, At + Half);
        return !Taken.ContainsByPredicate([&](const FBox2D &Area) { return Bounds.Intersect(Area); });
    };
    if (Clear(Home)) return {Home, Direction};

    const double Gap = FMythicUIStyle::Get().SpaceS;
    FVector2D Best = Home;
    double DistanceSq = DBL_MAX;
    const auto Try = [&](FVector2D Candidate) {
        const auto At = Candidate.ComponentMax(ViewCentre - Limit).ComponentMin(ViewCentre + Limit);
        const double Cost = FVector2D::DistSquared(Home, At);
        if (Cost < DistanceSq && Clear(At)) {
            Best = At;
            DistanceSq = Cost;
        }
    };
    for (const auto &Area : Taken) {
        const FVector2D Middle = Home.ComponentMax(Area.Min).ComponentMin(Area.Max);
        Try({Middle.X, Area.Min.Y - Half.Y - Gap});
        Try({Middle.X, Area.Max.Y + Half.Y + Gap});
        Try({Area.Min.X - Half.X - Gap, Middle.Y});
        Try({Area.Max.X + Half.X + Gap, Middle.Y});
    }
    return {Best, Direction};
}

bool UMythicPartySignalWidget::IsUrgent(const FMythicPartyPing &Call) {
    return Call.bRescue || Call.Intent == EMythicPingIntent::Danger || Call.Intent == EMythicPingIntent::NeedHelp;
}

void UMythicPartySignalWidget::Show(const FMythicPartyPing &Call, bool bAlways) {
    bKeepWords = bAlways || IsUrgent(Call);
    bTarget = Call.Subject.IsValid();
    const int32 Palette = FMythicSignalPalette::Selected();
    if (Call.PingId == Id && Palette == LastPalette) return;
    LastPalette = Palette;
    const auto *Kit = UMythicUIKit::Get();
    const auto *Art = Kit ? Kit->Signals.Find(Call.Intent) : nullptr;
    if (!ensure(Art)) return;
    const auto &Style = FMythicUIStyle::Get();
    Mark->SetBrush(FMythicSignalPalette::PartyMark(Call.Intent, Art->Symbol));
    if (Call.PingId == Id) return;
    Id = Call.PingId;
    Command->SetText(Call.Intent == EMythicPingIntent::Acknowledge
        ? NSLOCTEXT("Mythic", "SignalAcknowledged", "Acknowledged") : Art->Command);
    Command->SetColorAndOpacity(FSlateColor(Style.Ink));
    if (!Ink) Ink = LifeRing->GetDynamicMaterial();
    // The canvas origin can be far from the first valid bearing.
    bConcealed = true;
    SetRenderOpacity(0.f);
    SetVisibility(ESlateVisibility::HitTestInvisible);
    ForceLayoutPrepass();
}

void UMythicPartySignalWidget::YieldToAction(bool bCovered) {
    if (bConcealed == bCovered) return;
    bConcealed = bCovered;
    UMythicUIManagerSubsystem::Transition(this, ESlateVisibility::HitTestInvisible, {}, bCovered ? 0.f : 1.f);
}

void UMythicPartySignalWidget::Place(const FMythicSignalPlacement &Layout, float Remaining) {
    auto *Position = CastChecked<UCanvasPanelSlot>(Slot);
    if (!Position->GetPosition().Equals(Layout.Centre)) Position->SetPosition(Layout.Centre);
    if (Ink) Ink->SetScalarParameterValue(FMythicUIStyle::Get().HoldProgressParameter, Remaining);
    const bool bRead = bKeepWords || Remaining > .5f;
    if (bRead != bWordsVisible) {
        bWordsVisible = bRead;
        // Keep the signal's occupied bounds stable until the entire mark retires.
        UMythicUIManagerSubsystem::Transition(Command, ESlateVisibility::HitTestInvisible, {}, bRead ? 1.f : 0.f);
    }
    const bool bAtEdge = !Layout.Direction.IsNearlyZero();
    if (bEdge != bAtEdge) {
        bEdge = bAtEdge;
        UMythicUIManagerSubsystem::Transition(Bearing, bEdge ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    }
    if (bEdge) {
        Bearing->SetRenderTransformAngle(FMath::RadiansToDegrees(FMath::Atan2(Layout.Direction.Y, Layout.Direction.X)));
        const double Radius = (LifeRing->GetDesiredSize().Y + Bearing->GetDesiredSize().Y) * .5;
        Bearing->SetRenderTranslation(Layout.Direction * Radius);
    }
    if (bContact != (bTarget && !bEdge)) {
        bContact = bTarget && !bEdge;
        UMythicUIManagerSubsystem::Transition(Contact, bContact ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    }
}

void UMythicCombatUtilityOverlay::NativeConstruct() {
    Super::NativeConstruct();
    Unbind();
    SetVisibility(ESlateVisibility::Collapsed);
    bChoosing = false;
    Field->SetRenderOpacity(1.f);
    auto *PC = GetOwningPlayer();
    auto *LP = GetOwningLocalPlayer();
    if (!PC || !LP || !PC->IsLocalController()) return;
    if (auto *Settings = UMythicUserSettings::Get()) {
        Settings->OnAccessibilityChanged.AddUObject(this, &ThisClass::RefreshProjection);
    }
    Viewport = LP->ViewportClient;
    BoundUtility = PC->FindComponentByClass<UMythicCombatUtilityComponent>();
    if (auto *Utility = BoundUtility.Get()) {
        Utility->OnUtilityProjectionChanged.AddUniqueDynamic(this, &ThisClass::RefreshProjection);
        if (auto *Audio = LP->GetSubsystem<UMythicInterfaceAudioSubsystem>()) {
            SoundHandle = Utility->OnSignalReceived.AddUObject(Audio, &UMythicInterfaceAudioSubsystem::PlaySignal);
        }
    }
    if (const auto *State = GetWorld()->GetGameState(); State && SignalClass) {
        while (Markers.Num() < State->PlayerArray.Num()) {
            if (!AddMarker()) break;
        }
    }
    BoundAttention = LP->GetSubsystem<UMythicEntityAttentionSubsystem>();
    if (auto *Attention = BoundAttention.Get()) {
        AttentionHandle = Attention->OnAttentionUpdated.AddUObject(this, &ThisClass::HandleAttentionChanged);
    }
    BoundRegistry = GetWorld()->GetSubsystem<UMythicEntityPresentationRegistry>();
    if (auto *Registry = BoundRegistry.Get()) {
        RegisteredHandle = Registry->OnPresentationRegistered.AddUObject(this, &ThisClass::HandleRegistryChanged);
        UnregisteredHandle = Registry->OnPresentationUnregistered.AddUObject(this, &ThisClass::HandleRegistryChanged);
    }
    RefreshProjection();
}

void UMythicCombatUtilityOverlay::Unbind() {
    if (auto *Settings = UMythicUserSettings::Get()) Settings->OnAccessibilityChanged.RemoveAll(this);
    if (auto *Utility = BoundUtility.Get()) {
        Utility->OnUtilityProjectionChanged.RemoveDynamic(this, &ThisClass::RefreshProjection);
        Utility->OnSignalReceived.Remove(SoundHandle);
    }
    if (auto *Attention = BoundAttention.Get()) Attention->OnAttentionUpdated.Remove(AttentionHandle);
    if (auto *Registry = BoundRegistry.Get()) {
        Registry->OnPresentationRegistered.Remove(RegisteredHandle);
        Registry->OnPresentationUnregistered.Remove(UnregisteredHandle);
    }
    BoundUtility.Reset();
    BoundAttention.Reset();
    BoundRegistry.Reset();
    SetProjectionActive(false);
    Viewport.Reset();
    Pings.Reset();
    Active.Reset();
}

void UMythicCombatUtilityOverlay::NativeDestruct() {
    Unbind();
    UMythicUIManagerSubsystem::CancelTransition(Field);
    for (const auto &Marker : Markers) {
        UMythicUIManagerSubsystem::CancelTransition(Marker);
        Marker->Id.Invalidate();
    }
    Field->ClearChildren();
    Markers.Reset();
    SignalPool.ReleaseAll();
    SetVisibility(ESlateVisibility::Collapsed);
    Super::NativeDestruct();
}

double UMythicCombatUtilityOverlay::ServerTime() const {
    const auto *World = GetWorld();
    const auto *State = World ? World->GetGameState() : nullptr;
    return State ? State->GetServerWorldTimeSeconds() : World ? World->GetTimeSeconds() : 0.;
}

int32 UMythicCombatUtilityOverlay::GetActivePingCount() const {
    const auto *Utility = BoundUtility.Get();
    if (!Utility || Utility->GetOwner() != GetOwningPlayer() || Utility->GetWorld() != GetWorld()) return 0;
    int32 Count = 0;
    const double Now = ServerTime();
    for (const auto &Ping : Pings) if (Ping.ExpiryServerTime > Now) ++Count;
    return Count;
}

UMythicPartySignalWidget *UMythicCombatUtilityOverlay::Acquire() {
    for (auto &Marker : Markers) {
        if (!Marker->Id.IsValid() && !Marker->IsVisible()) return Marker;
    }
    return AddMarker();
}

UMythicPartySignalWidget *UMythicCombatUtilityOverlay::AddMarker() {
    auto *NewMark = SignalPool.GetOrCreateInstance<UMythicPartySignalWidget>(SignalClass);
    if (!NewMark) return nullptr;
    auto *Location = Field->AddChildToCanvas(NewMark);
    Location->SetAutoSize(true);
    Location->SetAlignment(FVector2D(.5));
    NewMark->SetVisibility(ESlateVisibility::Collapsed);
    Markers.Add(NewMark);
    return NewMark;
}

void UMythicCombatUtilityOverlay::Retire() {
    if (!Active.IsEmpty()) return;
    for (const auto &Marker : Markers) if (Marker->IsVisible()) return;
    SetVisibility(ESlateVisibility::Collapsed);
}

bool UMythicPartySignalWidget::ShouldShow(const FMythicPartyPing &Ping, EMythicHUDMode Mode) {
    // The fallen player already has a receipt beside the rescue timer.
    if (Ping.bRescue && Ping.bOwn) return false;
    return Mode != EMythicHUDMode::Off || Ping.bOwn || IsUrgent(Ping);
}

void UMythicCombatUtilityOverlay::RefreshProjection() {
    const auto *Utility = BoundUtility.Get();
    if (SignalClass && Utility && Utility->GetOwner() == GetOwningPlayer()) Utility->GatherActivePings(Pings);
    else Pings.Reset();
    const auto *Settings = UMythicUserSettings::Get();
    const auto Mode = Settings ? Settings->HUDMode(EMythicHUDGroup::Party) : EMythicHUDMode::Contextual;
    Pings.RemoveAll([Mode](const FMythicPartyPing &Ping) { return !UMythicPartySignalWidget::ShouldShow(Ping, Mode); });
    Active.Reset(Pings.Num());
    SetProjectionActive(!Pings.IsEmpty());
    if (!Pings.IsEmpty()) SetVisibility(ESlateVisibility::HitTestInvisible);
    for (const auto &Ping : Pings) {
        const auto *Previous = Markers.FindByPredicate([&](const auto &Marker) { return Marker->Id == Ping.PingId; });
        auto *Mark = Previous ? Previous->Get() : Acquire();
        if (Mark) Mark->Show(Ping, Mode == EMythicHUDMode::Always);
        Active.Add(Mark);
    }
    for (const auto &Marker : Markers) {
        if (Marker->Id.IsValid() && !Active.Contains(Marker.Get())) {
            Marker->Id.Invalidate();
            UMythicUIManagerSubsystem::Transition(Marker, ESlateVisibility::Collapsed, FSimpleDelegate::CreateUObject(this, &ThisClass::Retire));
        }
    }
    Retire();
}

void UMythicCombatUtilityOverlay::HandleAttentionChanged(uint64) {
    if (!Pings.IsEmpty()) RefreshProjection();
}

void UMythicCombatUtilityOverlay::HandleRegistryChanged(const FMythicEntityPresentationInstance &, UMythicEntityPresentationComponent *) {
    if (!Pings.IsEmpty()) RefreshProjection();
}

void UMythicCombatUtilityOverlay::ReleaseSlateResources(bool bReleaseChildren) {
    Super::ReleaseSlateResources(bReleaseChildren);
    SignalPool.ReleaseAllSlateResources();
}

void UMythicCombatUtilityOverlay::SetProjectionActive(bool bActive) {
    auto *Client = Viewport.Get();
    if (bActive && Client && !DrawHandle.IsValid()) {
        DrawHandle = Client->OnDrawn().AddUObject(this, &ThisClass::PlaceSignals);
    } else if (!bActive && DrawHandle.IsValid()) {
        if (Client) Client->OnDrawn().Remove(DrawHandle);
        DrawHandle.Reset();
    }
}

void UMythicCombatUtilityOverlay::PlaceSignals() {
    const auto &Geometry = GetCachedGeometry();
    if (Geometry.GetLocalSize().IsNearlyZero()) return;
    const auto *Utility = BoundUtility.Get();
    const auto *LP = GetOwningLocalPlayer();
    if (Pings.IsEmpty() || !Utility || !LP || !LP->ViewportClient || !LP->ViewportClient->Viewport) return;
    const auto *Controller = GetOwningPlayer<AMythicPlayerController>();
    const bool bBlocked = Controller && Controller->IsWorldInputBlocked();
    if (bChoosing != bBlocked) {
        bChoosing = bBlocked;
        UMythicUIManagerSubsystem::Transition(Field, ESlateVisibility::HitTestInvisible, {}, bChoosing ? 0.f : 1.f);
    }
    if (bChoosing) return;

    const auto Layers = LP->ViewportClient->GetGameLayerManager();
    FSceneViewProjectionData Projection;
    if (!Layers || !LP->GetProjectionData(LP->ViewportClient->Viewport, Projection)) return;
    FVector2D Pixels;
    LP->ViewportClient->GetViewportSize(Pixels);
    const FGeometry Host = Layers->GetViewportWidgetHostPaintGeometry();
    if (Pixels.X <= 0 || Pixels.Y <= 0 || Host.GetLocalSize().X <= 0 || Host.GetLocalSize().Y <= 0) return;
    const auto ToLocal = [&](FVector2D Pixel) {
        return Geometry.AbsoluteToLocal(Host.LocalToAbsolute(Pixel / Pixels * Host.GetLocalSize()));
    };
    const auto Rect = Projection.GetConstrainedViewRect();
    const FVector2D Min = ToLocal(FVector2D(Rect.Min)), Max = ToLocal(FVector2D(Rect.Max));
    const FVector2D Centre = (Min + Max) * .5, Half = (Max - Min) * .5;
    const FMatrix Matrix = Projection.ComputeViewProjectionMatrix();
    const double Now = ServerTime();
    const FVector2D Reach = Half - FVector2D(FMythicUIStyle::Get().SpaceL);
    const auto *Director = LP->GetSubsystem<UMythicNameplateDirector>();
    const auto *Rail = Director ? Director->GetDisplayedInteractionActionRail() : nullptr;
    const auto Origin = FVector2D(Rect.Min);
    const auto Protect = [&](const FBox2D &Box) {
        if (!Box.bIsValid) return;
        Occupied.Emplace(ToLocal(Box.Min + Origin), ToLocal(Box.Max + Origin));
    };
    Occupied.Reset(Active.Num());
    const auto *Viewer = GetOwningPlayerPawn();
    if (Viewer) Protect(UMythicNameplateDirector::ProjectBody(*Viewer, Projection));
    // A teammate between the camera and the viewer can fill the frame without being in focus.
    if (const auto *State = GetWorld()->GetGameState()) {
        for (const auto &Player : State->PlayerArray) {
            const APawn *Body = Player ? Player->GetPawn() : nullptr;
            if (Body && Body != Viewer && !Body->IsHidden() && Body->WasRecentlyRendered()) {
                Protect(UMythicNameplateDirector::ProjectBody(*Body, Projection));
            }
        }
    }
    if (Director) for (const auto &Box : Director->GetOccupiedBounds()) Protect(Box);
    for (int32 Index = 0; Index < Active.Num(); ++Index) {
        auto *Marker = Active[Index];
        if (!Marker) continue;
        const auto &Ping = Pings[Index];
        const bool bHasAction = Ping.bRescue && Rail && Ping.Subject.IsValid() && Ping.Subject == Rail->Instance;
        Marker->YieldToAction(bHasAction);
        if (bHasAction) continue;
        // A hidden subject may have moved since the last shared location.
        const FVector4 Clip = Matrix.TransformFVector4(FVector4(FVector(Ping.Location), 1.));
        if (Clip.ContainsNaN() || !FMath::IsFinite(Clip.W)) continue;
        FVector2D Offset = FVector2D(Clip.X, -Clip.Y) * Half / FMath::Max(UE_DOUBLE_SMALL_NUMBER, FMath::Abs(Clip.W));
        const FVector2D Size = Marker->GetDesiredSize();
        if (Size.IsNearlyZero()) continue;
        if (const auto *Name = Director && Ping.Subject.IsValid() ? Director->FindVisibleName(Ping.Subject) : nullptr) {
            const auto Top = ToLocal(Origin + FVector2D(Name->GetCenter().X, Name->Min.Y));
            const auto Limit = (Reach - Size * .5).ComponentMax(FVector2D::ZeroVector);
            const FVector2D Above = Top - Centre - FVector2D(0., Size.Y * .5 + FMythicUIStyle::Get().SpaceS);
            Offset = Above.ComponentMax(-Limit).ComponentMin(Limit);
        } else if (Clip.W > 0. && FMath::Abs(Offset.Y) + Size.Y <= Reach.Y) {
            Offset.Y -= Size.Y * .5;
        }
        const auto Layout = FMythicSignalPlacement::Fit(Offset, Clip.W <= 0., Centre, Reach, Size, Occupied);
        Occupied.Emplace(Layout.Centre - Size * .5, Layout.Centre + Size * .5);
        Marker->Place(Layout, FMath::Clamp((Ping.ExpiryServerTime - Now) / Ping.DurationSeconds, 0., 1.));
    }
}
