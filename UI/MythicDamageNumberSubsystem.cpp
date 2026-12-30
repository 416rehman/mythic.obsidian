// Copyright Stellar Games. All Rights Reserved.

#include "MythicDamageNumberSubsystem.h"
#include "UI/MythicSignalPalette.h"
#include "UI/Settings/MythicUserSettings.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "Settings/MythicCombatSettings.h"
#include "UI/MythicUIStyle.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/World.h"
#include "CanvasItem.h"
#include "CanvasTypes.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"

DEFINE_LOG_CATEGORY_STATIC(LogMythicDamageNumbers, Log, All);

namespace {
constexpr int32 DefaultActiveNumberBudget = 256;
constexpr int32 MaximumActiveNumberBudget = 2048;
constexpr float MinimumNumberLifetime = 0.05f;

bool IsFiniteVector(const FVector &Value) {
    return FMath::IsFinite(Value.X) && FMath::IsFinite(Value.Y) && FMath::IsFinite(Value.Z);
}

bool IsFiniteColor(const FLinearColor &Value) {
    return FMath::IsFinite(Value.R) && FMath::IsFinite(Value.G)
        && FMath::IsFinite(Value.B) && FMath::IsFinite(Value.A);
}

float ResolveDefaultLifetime(const UMythicDamageNumberConfig *Config) {
    const float AuthoredLifetime = Config && FMath::IsFinite(Config->DefaultLifetime)
                                       ? Config->DefaultLifetime
                                       : 1.0f;
    return FMath::Max(MinimumNumberLifetime, AuthoredLifetime);
}

int32 ResolveActiveNumberBudget(const UMythicDamageNumberConfig *Config) {
    const int32 AuthoredBudget = Config && Config->MaxActiveNumbers > 0
                                     ? Config->MaxActiveNumbers
                                     : DefaultActiveNumberBudget;
    return FMath::Clamp(AuthoredBudget, 1, MaximumActiveNumberBudget);
}

FLinearColor ResolveColor(const FLinearColor &AuthoredColor, const FLinearColor &FallbackColor) {
    return IsFiniteColor(AuthoredColor) ? AuthoredColor : FallbackColor;
}
}

void UMythicDamageNumberSubsystem::Initialize(FSubsystemCollectionBase &Collection) {
    Super::Initialize(Collection);

    if (const UMythicUIStyleSettings *StyleSettings = GetDefault<UMythicUIStyleSettings>()) {
        Config = StyleSettings->DamageNumberConfig.LoadSynchronous();
        if (Config) {
            UE_LOG(LogMythicDamageNumbers, Log, TEXT("Loaded DamageNumberConfig: %s"), *Config->GetName());
        }
    }

    if (const UMythicCombatSettings *CombatSettings = GetDefault<UMythicCombatSettings>()) {
        if (!CombatSettings->StatusEffectLibrary.IsNull()) {
            LoadedStatusEffectLibrary = CombatSettings->StatusEffectLibrary.LoadSynchronous();
            if (!LoadedStatusEffectLibrary) {
                UE_LOG(LogMythicDamageNumbers, Error, TEXT("Failed to preload StatusEffectLibrary: %s"),
                       *CombatSettings->StatusEffectLibrary.ToString());
            }
        }
    }

    ActiveDamageNumbers.Reserve(ResolveActiveNumberBudget(Config));

    HUDDrawDelegateHandle = AHUD::OnHUDPostRender.AddUObject(this, &UMythicDamageNumberSubsystem::OnHUDPostRender);

    UE_LOG(LogMythicDamageNumbers, Log, TEXT("DamageNumberSubsystem initialized"));
}

void UMythicDamageNumberSubsystem::Deinitialize() {
    AHUD::OnHUDPostRender.Remove(HUDDrawDelegateHandle);
    ActiveDamageNumbers.Empty();
    LoadedStatusEffectLibrary = nullptr;

    Super::Deinitialize();
}

bool UMythicDamageNumberSubsystem::ShouldCreateSubsystem(UObject *Outer) const {
    if (const UWorld *World = Cast<UWorld>(Outer)) {
        return World->IsGameWorld() && World->GetNetMode() != NM_DedicatedServer;
    }
    return false;
}

bool UMythicDamageNumberSubsystem::ShouldPresentResolvedEvent(const uint8 DamageNumberMode,
                                                              const bool bOutgoingForViewer) {
    switch (DamageNumberMode) {
    case 0:
        return false;
    case 1:
        return bOutgoingForViewer;
    case 2:
        return true;
    default:
        return false;
    }
}

void UMythicDamageNumberSubsystem::OnHUDPostRender(AHUD *HUD, UCanvas *Canvas) {
    if (!HUD || !Canvas) {
        return;
    }

    if (HUD->GetWorld() != GetWorld()) {
        return;
    }

    APlayerController *PC = HUD->GetOwningPlayerController();
    if (!PC) {
        return;
    }

    DrawDamageNumbers(Canvas, PC);
}

void UMythicDamageNumberSubsystem::CleanupExpired() {
    const float CurrentTime = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
    for (int32 i = ActiveDamageNumbers.Num() - 1; i >= 0; --i) {
        if (ActiveDamageNumbers[i].IsExpired(CurrentTime)) {
            ActiveDamageNumbers.RemoveAtSwap(i, EAllowShrinking::No);
        }
    }
}

void UMythicDamageNumberSubsystem::EnforceActiveBudget(const int32 PendingEntries) {
    const int32 Budget = ResolveActiveNumberBudget(Config);
    const int32 SafePendingEntries = FMath::Max(0, PendingEntries);
    while (ActiveDamageNumbers.Num() + SafePendingEntries > Budget && !ActiveDamageNumbers.IsEmpty()) {
        int32 OldestIndex = 0;
        for (int32 Index = 1; Index < ActiveDamageNumbers.Num(); ++Index) {
            const FMythicDamageNumberData &Candidate = ActiveDamageNumbers[Index];
            const FMythicDamageNumberData &Oldest = ActiveDamageNumbers[OldestIndex];
            if (Candidate.SpawnTime < Oldest.SpawnTime
                || (Candidate.SpawnTime == Oldest.SpawnTime && Candidate.ID < Oldest.ID)) {
                OldestIndex = Index;
            }
        }
        ActiveDamageNumbers.RemoveAtSwap(OldestIndex, EAllowShrinking::No);
    }
}

void UMythicDamageNumberSubsystem::ApplyRandomMotion(FMythicDamageNumberData &Data) const {
    if (!Config) {
        return;
    }
    const float HorizontalRange = FMath::IsFinite(Config->RandomHorizontalOffsetRange)
                                      ? FMath::Max(0.0f, Config->RandomHorizontalOffsetRange)
                                      : 0.0f;
    const float VerticalRange = FMath::IsFinite(Config->RandomVerticalSpeedRange)
                                    ? FMath::Max(0.0f, Config->RandomVerticalSpeedRange)
                                    : 0.0f;
    Data.RandomOffsetX = FMath::RandRange(-HorizontalRange, HorizontalRange);
    Data.ExtraVerticalSpeed = FMath::RandRange(0.0f, VerticalRange);
}

FMythicDamageNumberData *UMythicDamageNumberSubsystem::FindMergeCandidate(
    const FMythicResolvedCombatTextEvent &Event,
    const float CurrentTime,
    const FVector &ResolvedWorldLocation) {
    const float MergeWindow = Config && FMath::IsFinite(Config->MergeWindowSeconds)
                                  ? FMath::Clamp(Config->MergeWindowSeconds, 0.0f, 0.25f)
                                  : 0.075f;
    if (MergeWindow <= 0.0f) {
        return nullptr;
    }

    AActor *const EventTarget = Event.TargetActor.Get();
    AActor *const EventSource = Event.SourceActor.Get();
    const TWeakObjectPtr<AActor> EventTargetKey(EventTarget);
    const TWeakObjectPtr<AActor> EventSourceKey(EventSource);
    UMythicStatusEffectDefinition *const EventStatus = Event.StatusDefinition.Get();
    for (int32 Index = ActiveDamageNumbers.Num() - 1; Index >= 0; --Index) {
        FMythicDamageNumberData &Candidate = ActiveDamageNumbers[Index];
        const float Age = CurrentTime - Candidate.SpawnTime;
        if (!Candidate.bResolvedEvent || Age < 0.0f || Age > MergeWindow
            || Candidate.TargetActor != EventTargetKey
            || Candidate.SourceActor != EventSourceKey
            || Candidate.StatusDefinition.Get() != EventStatus
            || Candidate.Origin != Event.Origin
            || Candidate.bOutgoingForViewer != Event.bOutgoingForViewer
            || Candidate.PresentationTag != Event.PresentationTag) {
            continue;
        }

        // Actor-less fallback events need a spatial key so unrelated hazards do not collapse into one number.
        if (!EventTarget && !Candidate.WorldLocation.Equals(ResolvedWorldLocation, 1.0f)) {
            continue;
        }
        return &Candidate;
    }
    return nullptr;
}

void UMythicDamageNumberSubsystem::AddResolvedCombatText(const FMythicResolvedCombatTextEvent &Event) {
    if (!FMath::IsFinite(Event.Magnitude) || Event.Magnitude <= 0.0f || !GetWorld()) {
        return;
    }
    if (const UMythicUserSettings *UserSettings = UMythicUserSettings::Get()) {
        if (!ShouldPresentResolvedEvent(UserSettings->GetDamageNumberMode(), Event.bOutgoingForViewer)) {
            return;
        }
    }

    if (Event.Origin == EMythicCombatTextOrigin::Callout) {
        UE_LOG(LogMythicDamageNumbers, Warning,
               TEXT("Rejected a callout through the resolved-number path; callouts carry text, use AddCombatText"));
        return;
    }

    const bool bStatusTick = Event.Origin == EMythicCombatTextOrigin::StatusTick;
    UMythicStatusEffectDefinition *const StatusDefinition = Event.StatusDefinition.Get();
    if (bStatusTick && !::IsValid(StatusDefinition)) {
        UE_LOG(LogMythicDamageNumbers, Warning,
               TEXT("Rejected a status-tick combat number without its canonical status definition"));
        return;
    }

    const FVector PresentationOffset = Config && IsFiniteVector(Config->WorldOffset)
                                           ? Config->WorldOffset
                                           : FVector(0.0f, 0.0f, 50.0f);
    AActor *const TargetActor = Event.TargetActor.Get();
    const FVector BaseLocation = ::IsValid(TargetActor) ? TargetActor->GetActorLocation() : FVector(Event.WorldLocation);
    if (!IsFiniteVector(BaseLocation)) {
        return;
    }
    const FVector ResolvedWorldLocation = BaseLocation + PresentationOffset;
    if (!IsFiniteVector(ResolvedWorldLocation)) {
        return;
    }

    CleanupExpired();
    const float CurrentTime = GetWorld()->GetTimeSeconds();
    if (FMythicDamageNumberData *Existing = FindMergeCandidate(Event, CurrentTime, ResolvedWorldLocation)) {
        const double CombinedMagnitude = static_cast<double>(Existing->Magnitude) + static_cast<double>(Event.Magnitude);
        if (FMath::IsFinite(CombinedMagnitude)
            && CombinedMagnitude <= static_cast<double>(TNumericLimits<float>::Max())) {
            Existing->Magnitude = static_cast<float>(CombinedMagnitude);
            Existing->CachedText = FormatMagnitude(Existing->Magnitude);
            Existing->WorldLocation = ResolvedWorldLocation;
            Existing->TargetOffset = PresentationOffset;
            Existing->bIsCritical |= Event.bCritical && !bStatusTick
                && Event.Origin != EMythicCombatTextOrigin::Healing;
            if (Existing->bIsCritical && !bStatusTick && !Existing->PresentationTag.IsValid()) {
                Existing->Color = Config ? ResolveColor(Config->CriticalHitColor, FLinearColor::Yellow) : FLinearColor::Yellow;
                Existing->AnimStyle = Config ? Config->CriticalAnimStyle : EMythicDamageNumberAnimStyle::Bounce;
            }
            return;
        }
    }

    EnforceActiveBudget(1);
    FMythicDamageNumberData NewData;
    NewData.WorldLocation = ResolvedWorldLocation;
    NewData.TargetOffset = PresentationOffset;
    NewData.TargetActor = TargetActor;
    NewData.SourceActor = Event.SourceActor.Get();
    NewData.StatusDefinition = StatusDefinition;
    NewData.Origin = Event.Origin;
    NewData.Magnitude = Event.Magnitude;
    NewData.CachedText = FormatMagnitude(Event.Magnitude);
    NewData.SpawnTime = CurrentTime;
    NewData.Lifetime = ResolveDefaultLifetime(Config);
    NewData.ID = NextID++;
    NewData.bIsCritical = Event.bCritical && !bStatusTick && Event.Origin != EMythicCombatTextOrigin::Healing;
    NewData.bOutgoingForViewer = Event.bOutgoingForViewer;
    NewData.bResolvedEvent = true;
    NewData.PresentationTag = Event.PresentationTag;

    if (bStatusTick) {
        const FLinearColor StatusColor = StatusDefinition->DisplayColor;
        const FLinearColor DefaultColor = Config ? ResolveColor(Config->DefaultColor, FLinearColor::White) : FLinearColor::White;
        NewData.Color = ResolveColor(StatusColor, DefaultColor);
        NewData.AnimStyle = Config ? Config->StatusAnimStyle : EMythicDamageNumberAnimStyle::Shake;
        const float StatusScale = Config && FMath::IsFinite(Config->StatusScaleMultiplier)
                                      ? Config->StatusScaleMultiplier
                                      : 0.85f;
        const float StatusLifetime = Config && FMath::IsFinite(Config->StatusLifetimeMultiplier)
                                         ? Config->StatusLifetimeMultiplier
                                         : 0.85f;
        NewData.ScaleMultiplier = FMath::Clamp(StatusScale, 0.1f, 2.0f);
        const float ScaledLifetime = NewData.Lifetime * FMath::Clamp(StatusLifetime, 0.1f, 3.0f);
        if (FMath::IsFinite(ScaledLifetime)) {
            NewData.Lifetime = FMath::Max(MinimumNumberLifetime, ScaledLifetime);
        }
    }
    else if (Event.Origin == EMythicCombatTextOrigin::ShieldAbsorption) {
        NewData.Color = Config
                            ? ResolveColor(Config->ShieldAbsorptionColor, FLinearColor(0.4f, 0.7f, 1.0f))
                            : FLinearColor(0.4f, 0.7f, 1.0f);
        NewData.AnimStyle = Config
                                ? Config->ShieldAbsorptionAnimStyle
                                : EMythicDamageNumberAnimStyle::FloatUp;
    }
    else if (Event.Origin == EMythicCombatTextOrigin::Healing) {
        NewData.Color = Config
                            ? ResolveColor(Config->HealColor, FLinearColor(0.0f, 1.0f, 0.3f))
                            : FLinearColor(0.0f, 1.0f, 0.3f);
        NewData.AnimStyle = Config ? Config->HealAnimStyle : EMythicDamageNumberAnimStyle::Pulse;
    }
    else if (const FMythicCombatTextStyle *TaggedStyle = FindTaggedStyle(Event.PresentationTag)) {
        NewData.Color = ResolveColor(TaggedStyle->Color,
                                     Config ? ResolveColor(Config->DefaultColor, FLinearColor::White) : FLinearColor::White);
        NewData.AnimStyle = TaggedStyle->AnimStyle;
        NewData.ScaleMultiplier = FMath::IsFinite(TaggedStyle->ScaleMultiplier)
                                      ? FMath::Clamp(TaggedStyle->ScaleMultiplier, 0.1f, 3.0f)
                                      : 1.0f;
        const float ScaledLifetime = NewData.Lifetime * (FMath::IsFinite(TaggedStyle->LifetimeMultiplier)
                                                             ? FMath::Clamp(TaggedStyle->LifetimeMultiplier, 0.1f, 3.0f)
                                                             : 1.0f);
        if (FMath::IsFinite(ScaledLifetime)) {
            NewData.Lifetime = FMath::Max(MinimumNumberLifetime, ScaledLifetime);
        }
    }
    else if (NewData.bIsCritical) {
        NewData.Color = Config ? ResolveColor(Config->CriticalHitColor, FLinearColor::Yellow) : FLinearColor::Yellow;
        NewData.AnimStyle = Config ? Config->CriticalAnimStyle : EMythicDamageNumberAnimStyle::Bounce;
    }
    else {
        NewData.Color = Config ? ResolveColor(Config->DefaultColor, FLinearColor::White) : FLinearColor::White;
        NewData.AnimStyle = Config ? Config->DefaultAnimStyle : EMythicDamageNumberAnimStyle::FloatUp;
    }

    ApplyRandomMotion(NewData);
    ActiveDamageNumbers.Add(MoveTemp(NewData));
}

const FMythicCombatTextStyle *UMythicDamageNumberSubsystem::FindTaggedStyle(const FGameplayTag &PresentationTag) const {
    if (!Config || !PresentationTag.IsValid()) {
        return nullptr;
    }
    for (FGameplayTag Tag = PresentationTag; Tag.IsValid(); Tag = Tag.RequestDirectParent()) {
        if (const FMythicCombatTextStyle *Style = Config->TaggedStyles.Find(Tag)) {
            return Style;
        }
    }
    return nullptr;
}

void UMythicDamageNumberSubsystem::AddDodgeNumber(FVector WorldLocation) {
    const FLinearColor DodgeColor = Config ? ResolveColor(Config->DodgeColor, FLinearColor::Gray) : FLinearColor::Gray;
    const EMythicDamageNumberAnimStyle DodgeStyle = Config
                                                        ? Config->DodgeAnimStyle
                                                        : EMythicDamageNumberAnimStyle::FloatUpSlow;
    AddCombatTextInternal(WorldLocation, NSLOCTEXT("MythicCombat", "Dodge", "Dodge"), DodgeColor, 1.0f, DodgeStyle,
                          EMythicCombatTextOrigin::DirectDamage);
}

void UMythicDamageNumberSubsystem::AddCombatText(FVector WorldLocation, const FString &Text, FLinearColor Color,
                                                 float Lifetime, EMythicCombatTextOrigin Origin) {
    AddCombatText(WorldLocation, FText::FromString(Text), Color, Lifetime, Origin);
}

void UMythicDamageNumberSubsystem::AddCombatText(FVector WorldLocation, const FText &Text, FLinearColor Color,
                                                 float Lifetime, EMythicCombatTextOrigin Origin) {
    EMythicDamageNumberAnimStyle AnimStyle = Config ? Config->DefaultAnimStyle : EMythicDamageNumberAnimStyle::FloatUp;
    float ScaleMultiplier = 1.0f;
    float ResolvedLifetime = Lifetime;
    switch (Origin) {
    case EMythicCombatTextOrigin::Callout: {
        const FMythicCombatTextStyle Style = Config ? Config->CalloutStyle : FMythicCombatTextStyle();
        AnimStyle = Config ? Style.AnimStyle : EMythicDamageNumberAnimStyle::RiseAndSettle;
        ScaleMultiplier = FMath::IsFinite(Style.ScaleMultiplier) ? FMath::Clamp(Style.ScaleMultiplier, 0.1f, 3.0f) : 1.0f;
        if (FMath::IsFinite(Style.LifetimeMultiplier)) {
            ResolvedLifetime = Lifetime * FMath::Clamp(Style.LifetimeMultiplier, 0.1f, 3.0f);
        }
    }
    break;
    case EMythicCombatTextOrigin::Healing:
        AnimStyle = Config ? Config->HealAnimStyle : EMythicDamageNumberAnimStyle::Pulse;
        break;
    case EMythicCombatTextOrigin::ShieldAbsorption:
        AnimStyle = Config ? Config->ShieldAbsorptionAnimStyle : EMythicDamageNumberAnimStyle::FloatUp;
        break;
    case EMythicCombatTextOrigin::StatusTick:
        AnimStyle = Config ? Config->StatusAnimStyle : EMythicDamageNumberAnimStyle::Shake;
        break;
    default:
        break;
    }
    AddCombatTextInternal(WorldLocation, Text, Color, ResolvedLifetime, AnimStyle, Origin, ScaleMultiplier);
}

void UMythicDamageNumberSubsystem::AddCombatTextInternal(FVector WorldLocation, const FText &Text,
                                                         FLinearColor Color, float Lifetime,
                                                         EMythicDamageNumberAnimStyle AnimStyle,
                                                         EMythicCombatTextOrigin Origin, float ScaleMultiplier) {
    if (!IsFiniteVector(WorldLocation) || !IsFiniteColor(Color) || !FMath::IsFinite(Lifetime) || Lifetime <= 0.0f
        || Text.IsEmptyOrWhitespace() || !GetWorld()) {
        return;
    }
    CleanupExpired();
    EnforceActiveBudget(1);
    FMythicDamageNumberData NewData;
    NewData.WorldLocation = WorldLocation;
    NewData.CachedText = Text;
    NewData.Color = Color;
    NewData.Origin = Origin;
    NewData.SpawnTime = GetWorld()->GetTimeSeconds();
    NewData.Lifetime = FMath::Max(MinimumNumberLifetime, Lifetime);
    NewData.ScaleMultiplier = ScaleMultiplier;
    NewData.ID = NextID++;
    NewData.bIsCritical = false;
    NewData.AnimStyle = AnimStyle;

    // A callout is one deliberate line above the owner's pawn; scattering it like a hit number makes it read as noise.
    if (Origin != EMythicCombatTextOrigin::Callout) {
        ApplyRandomMotion(NewData);
    }

    ActiveDamageNumbers.Add(MoveTemp(NewData));
}

void UMythicDamageNumberSubsystem::SetConfig(UMythicDamageNumberConfig *NewConfig) {
    Config = NewConfig;
    EnforceActiveBudget();
    ActiveDamageNumbers.Reserve(ResolveActiveNumberBudget(Config));
}

void UMythicDamageNumberSubsystem::ClearAll() {
    ActiveDamageNumbers.Empty();
}

void UMythicDamageNumberSubsystem::DrawDamageNumbers(UCanvas *Canvas, APlayerController *PC) {
    if (ActiveDamageNumbers.Num() == 0) {
        return;
    }

    const float CurrentTime = GetWorld()->GetTimeSeconds();

    FVector CameraLocation;
    FRotator CameraRotation;
    PC->GetPlayerViewPoint(CameraLocation, CameraRotation);

    UFont *Font = nullptr;
    if (Config && Config->Font.Get()) {
        Font = Config->Font.Get();
    }
    if (!Font) {
        Font = GEngine->GetSmallFont();
    }

    bool bReducedMotion = false;
    bool bSteadyScale = false;
    float BaseScale = Config ? Config->FontScaleMultiplier : 1.0f;
    if (const UMythicUserSettings *UserSettings = UMythicUserSettings::Get()) {
        BaseScale *= UserSettings->GetDamageNumberScale();
        bReducedMotion = UserSettings->GetReducedInterfaceMotion();
        bSteadyScale = bReducedMotion || UserSettings->GetQuietFlashes();
    }
    const auto *Palette = FMythicSignalPalette::Find(FMythicSignalPalette::Selected());
    const bool bOutline = Config ? Config->bEnableOutline : true;
    const FLinearColor OutlineColor = Config ? Config->OutlineColor : FLinearColor::Black;
    const float CritScaleMultiplier = Config ? Config->CriticalHitScaleMultiplier : 1.3f;

    for (int32 i = ActiveDamageNumbers.Num() - 1; i >= 0; --i) {
        FMythicDamageNumberData &Data = ActiveDamageNumbers[i];

        if (Data.IsExpired(CurrentTime)) {
            ActiveDamageNumbers.RemoveAtSwap(i, EAllowShrinking::No);
            continue;
        }

        FVector DrawLocation = Data.WorldLocation;
        if (AActor *TargetActor = Data.TargetActor.Get(); ::IsValid(TargetActor)) {
            DrawLocation = TargetActor->GetActorLocation() + Data.TargetOffset;
        }

        FVector2D ScreenPos;
        if (!UGameplayStatics::ProjectWorldToScreen(PC, DrawLocation, ScreenPos, true)) {
            continue;
        }

        const FVector2D AnimOffset = bReducedMotion ? FVector2D::ZeroVector : CalculateAnimationOffset(Data, CurrentTime);
        ScreenPos.X += AnimOffset.X;
        ScreenPos.Y += AnimOffset.Y;

        const float Alpha = Data.GetAlpha(CurrentTime);

        const float BurstScale = Config ? Config->BurstScaleMultiplier : 1.5f;
        const float BurstDuration = Config ? Config->BurstDuration : 0.15f;
        const float BurstScaleFactor = bSteadyScale ? 1.f : Data.GetBurstScale(CurrentTime, BurstScale, BurstDuration);

        const float AnimScaleFactor = bSteadyScale ? 1.f : CalculateAnimationScale(Data, CurrentTime);

        float FinalScale = BaseScale * Data.ScaleMultiplier * BurstScaleFactor * AnimScaleFactor;
        if (Data.bIsCritical) {
            FinalScale *= CritScaleMultiplier;
        }

        FLinearColor FinalColor = Data.Color;
        if (Palette && Data.Magnitude > 0.f) {
            const auto Role = Data.Origin == EMythicCombatTextOrigin::Healing ? EMythicSignalRole::Recovery
                : Data.Origin == EMythicCombatTextOrigin::ShieldAbsorption ? EMythicSignalRole::Ward
                : EMythicSignalRole::Harm;
            FinalColor = Palette->Ink(Role, FinalColor);
        }
        FinalColor.A *= Alpha;

        FCanvasTextItem TextItem(
            FVector2D(ScreenPos.X, ScreenPos.Y),
            Data.CachedText,
            Font,
            FinalColor
            );
        TextItem.Scale = FVector2D(FinalScale, FinalScale);
        TextItem.bCentreX = true;
        TextItem.bCentreY = true;
        TextItem.bOutlined = bOutline;
        TextItem.OutlineColor = OutlineColor;

        Canvas->DrawItem(TextItem);
    }
}

FText UMythicDamageNumberSubsystem::FormatMagnitude(float Magnitude) const {
    // Only finite, positive hits enter the feed. Never present a small hit as a miss.
    if (Magnitude < 1.f) {
        return FText::Format(NSLOCTEXT("MythicCombat", "BelowOne", "<{0}"), FText::AsNumber(1));
    }

    FNumberFormattingOptions Digits;
    Digits.SetRoundingMode(ERoundingMode::HalfFromZero);
    if (Config && Config->bAbbreviateLargeNumbers) {
        Digits.SetMaximumFractionalDigits(1);
        // At one decimal, the last 50 points of a million would otherwise read as 1,000K.
        const bool bThousands = Magnitude >= Config->ThousandThreshold;
        if (Magnitude >= Config->MillionThreshold ||
            (bThousands && Magnitude >= 999950.f && Config->MillionThreshold == 1000000.f)) {
            return FText::Format(NSLOCTEXT("MythicCombat", "Millions", "{0}M"), FText::AsNumber(Magnitude / 1000000., &Digits));
        }
        if (bThousands) {
            return FText::Format(NSLOCTEXT("MythicCombat", "Thousands", "{0}K"), FText::AsNumber(Magnitude / 1000., &Digits));
        }
    }
    Digits.SetMaximumFractionalDigits(0);
    return FText::AsNumber(Magnitude, &Digits);
}

FVector2D UMythicDamageNumberSubsystem::CalculateAnimationOffset(const FMythicDamageNumberData &Data, float CurrentTime) const {
    const float Age = CurrentTime - Data.SpawnTime;
    const float NormalizedAge = FMath::Clamp(Age / Data.Lifetime, 0.0f, 1.0f);
    const float BaseVerticalSpeed = Config ? Config->VerticalFloatSpeed : 50.0f;

    FVector2D Offset(Data.RandomOffsetX, 0.0f);

    switch (Data.AnimStyle) {
    case EMythicDamageNumberAnimStyle::FloatUp:
        Offset.Y = -Age * (BaseVerticalSpeed + Data.ExtraVerticalSpeed);
        break;

    case EMythicDamageNumberAnimStyle::FloatUpSlow:
        Offset.Y = -Age * (BaseVerticalSpeed * 0.5f + Data.ExtraVerticalSpeed);
        break;

    case EMythicDamageNumberAnimStyle::Bounce: {
        const float BouncePhase = FMath::Clamp(Age * 4.0f, 0.0f, 1.0f);
        const float BounceCurve = FMath::Sin(BouncePhase * PI) * 0.3f;
        Offset.Y = -Age * BaseVerticalSpeed - BounceCurve * 30.0f;
    }
    break;

    case EMythicDamageNumberAnimStyle::ArcLeft: {
        Offset.Y = -Age * BaseVerticalSpeed;
        Offset.X += -FMath::Sin(NormalizedAge * PI) * 40.0f;
    }
    break;

    case EMythicDamageNumberAnimStyle::ArcRight: {
        Offset.Y = -Age * BaseVerticalSpeed;
        Offset.X += FMath::Sin(NormalizedAge * PI) * 40.0f;
    }
    break;

    case EMythicDamageNumberAnimStyle::Shake: {
        const float ShakeIntensity = 4.0f * (1.0f - NormalizedAge);
        const float ShakeFrequency = 20.0f;
        Offset.X += FMath::Sin(Age * ShakeFrequency) * ShakeIntensity;
        Offset.Y = -Age * BaseVerticalSpeed;
    }
    break;

    case EMythicDamageNumberAnimStyle::Pulse:
        Offset.Y = -Age * BaseVerticalSpeed;
        break;

    case EMythicDamageNumberAnimStyle::RiseAndSettle: {
        const float RiseHeight = Config && FMath::IsFinite(Config->CalloutRiseHeight)
                                     ? FMath::Max(0.0f, Config->CalloutRiseHeight)
                                     : 36.0f;
        const float SettleSeconds = Config && FMath::IsFinite(Config->CalloutSettleSeconds)
                                        ? FMath::Max(KINDA_SMALL_NUMBER, Config->CalloutSettleSeconds)
                                        : 0.35f;
        const float Overshoot = Config && FMath::IsFinite(Config->CalloutOvershoot)
                                    ? FMath::Max(0.0f, Config->CalloutOvershoot)
                                    : 1.7f;
        const float T = FMath::Clamp(Age / SettleSeconds, 0.0f, 1.0f) - 1.0f;
        const float Eased = 1.0f + (Overshoot + 1.0f) * T * T * T + Overshoot * T * T;
        Offset.Y = -RiseHeight * Eased;
    }
    break;
    }

    return Offset;
}

float UMythicDamageNumberSubsystem::CalculateAnimationScale(const FMythicDamageNumberData &Data, float CurrentTime) const {
    if (Data.AnimStyle != EMythicDamageNumberAnimStyle::Pulse) {
        return 1.0f;
    }

    const float Age = CurrentTime - Data.SpawnTime;
    const float NormalizedAge = FMath::Clamp(Age / Data.Lifetime, 0.0f, 1.0f);
    const float PulseFrequency = 6.0f;
    const float PulseAmount = 0.1f * (1.0f - NormalizedAge);
    return 1.0f + FMath::Sin(Age * PulseFrequency) * PulseAmount;
}
