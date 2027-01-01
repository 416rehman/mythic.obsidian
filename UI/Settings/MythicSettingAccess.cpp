
#include "UI/Settings/MythicSettingAccess.h"
#include "Internationalization/Culture.h"
#include "Internationalization/FastDecimalFormat.h"
#include "Internationalization/Internationalization.h"

#include "AI/Party/PartySubsystem.h"
#include "AudioDevice.h"
#include "Engine/LocalPlayer.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameModes/GameState/MythicGameState.h"
#include "GameModes/MythicTags_Session.h"
#include "HAL/IConsoleManager.h"
#include "Mythic/Mythic.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "RenderUtils.h"
#include "Scalability.h"
#include "Settings/MythicSessionSettings.h"
#include "UI/MythicTags_UI.h"
#include "UI/Settings/MythicUserSettings.h"
#include "UObject/UnrealType.h"

namespace {

const FName SessionAdminRequirementName(TEXT("Settings.Requires.SessionAdmin"));

const FMythicSessionRuleDefinition *FindSessionRuleDefinition(const FGameplayTag &Rule) {
    return Rule.IsValid()
               ? FMythicSessionRules::FindDefinition(GetDefault<UMythicSessionSettings>()->Rules, Rule)
               : nullptr;
}

IConsoleVariable *FindCVar(FName Name) {
    return Name.IsNone() ? nullptr : IConsoleManager::Get().FindConsoleVariable(*Name.ToString());
}

const FProperty *FindSettingProperty(FName Name) {
    const FProperty *Property = FindFProperty<FProperty>(UMythicUserSettings::StaticClass(), Name);
    if (!Property || Property->ArrayDim != 1 || !Property->HasAnyPropertyFlags(CPF_Config)) {
        return nullptr;
    }
    return Property->IsA<FFloatProperty>() || Property->IsA<FIntProperty>()
        || Property->IsA<FByteProperty>() || Property->IsA<FBoolProperty>()
        || Property->IsA<FEnumProperty>() ? Property : nullptr;
}

bool CanStorePropertyValue(const FProperty &Property, float Value) {
    if (!FMath::IsFinite(Value)) {
        return false;
    }
    if (Property.IsA<FFloatProperty>()) {
        return true;
    }
    if (Value != FMath::TruncToFloat(Value)) {
        return false;
    }
    if (Property.IsA<FBoolProperty>()) {
        return Value == 0.0f || Value == 1.0f;
    }
    if (const FEnumProperty *Enum = CastField<FEnumProperty>(&Property)) {
        const UEnum *Choices = Enum->GetEnum();
        return Value >= 0 && Value < Choices->GetMaxEnumValue() && Choices->IsValidEnumValue(static_cast<int64>(Value));
    }
    if (Property.IsA<FByteProperty>()) {
        return Value >= 0.0f && Value <= MAX_uint8;
    }
    return static_cast<double>(Value) >= MIN_int32 && static_cast<double>(Value) <= MAX_int32;
}

// The nine engine scalability groups, addressed by the name a designer would author.
int32 ReadScalability(FName Group) {
    const Scalability::FQualityLevels Q = Scalability::GetQualityLevels();
    if (Group == TEXT("ViewDistance")) { return Q.ViewDistanceQuality; }
    if (Group == TEXT("Shadows")) { return Q.ShadowQuality; }
    if (Group == TEXT("GlobalIllumination")) { return Q.GlobalIlluminationQuality; }
    if (Group == TEXT("Reflections")) { return Q.ReflectionQuality; }
    if (Group == TEXT("Textures")) { return Q.TextureQuality; }
    if (Group == TEXT("Effects")) { return Q.EffectsQuality; }
    if (Group == TEXT("PostProcess")) { return Q.PostProcessQuality; }
    if (Group == TEXT("Foliage")) { return Q.FoliageQuality; }
    if (Group == TEXT("Shading")) { return Q.ShadingQuality; }
    return INDEX_NONE;
}

bool WriteScalability(FName Group, int32 Value) {
    Scalability::FQualityLevels Q = Scalability::GetQualityLevels();
    if (Group == TEXT("ViewDistance")) { Q.ViewDistanceQuality = Value; }
    else if (Group == TEXT("Shadows")) { Q.ShadowQuality = Value; }
    else if (Group == TEXT("GlobalIllumination")) { Q.GlobalIlluminationQuality = Value; }
    else if (Group == TEXT("Reflections")) { Q.ReflectionQuality = Value; }
    else if (Group == TEXT("Textures")) { Q.TextureQuality = Value; }
    else if (Group == TEXT("Effects")) { Q.EffectsQuality = Value; }
    else if (Group == TEXT("PostProcess")) { Q.PostProcessQuality = Value; }
    else if (Group == TEXT("Foliage")) { Q.FoliageQuality = Value; }
    else if (Group == TEXT("Shading")) { Q.ShadingQuality = Value; }
    else { return false; }
    Scalability::SetQualityLevels(Q);
    return true;
}

bool OptionPayloadsEqual(const FMythicSettingOption &A, const FMythicSettingOption &B) {
    if (!FMath::IsNearlyEqual(A.Value, B.Value, 0.001f) ||
        A.ExtraCVars.Num() != B.ExtraCVars.Num()) {
        return false;
    }
    for (const TPair<FName, float> &Extra : A.ExtraCVars) {
        const float *OtherValue = B.ExtraCVars.Find(Extra.Key);
        if (!OtherValue || !FMath::IsNearlyEqual(Extra.Value, *OtherValue, 0.001f)) {
            return false;
        }
    }
    return true;
}

int32 ResolveOptionIndex(TConstArrayView<FMythicSettingOption> Options, float Current,
                         bool bAllowValueOnlyFallback) {

    int32 ValueOnlyMatch = INDEX_NONE;
    int32 BestExactMatch = INDEX_NONE;
    int32 BestSpecificity = INDEX_NONE;
    for (int32 i = 0; i < Options.Num(); ++i) {
        if (!FMath::IsNearlyEqual(Options[i].Value, Current, 0.001f)) {
            continue;
        }
        if (ValueOnlyMatch == INDEX_NONE) {
            ValueOnlyMatch = i;
        }
        bool bExtrasMatch = true;
        for (const TPair<FName, float> &Extra : Options[i].ExtraCVars) {
            const IConsoleVariable *CVar = FindCVar(Extra.Key);
            if (!CVar || !FMath::IsNearlyEqual(CVar->GetFloat(), Extra.Value, 0.001f)) {
                bExtrasMatch = false;
                break;
            }
        }
        // Prefer the profile that proves the most companion state. An empty profile is still a valid
        // exact match, but it must not mask a later Hardware/Software variant sharing the primary value.
        if (bExtrasMatch && Options[i].ExtraCVars.Num() > BestSpecificity) {
            BestExactMatch = i;
            BestSpecificity = Options[i].ExtraCVars.Num();
        }
    }
    if (BestExactMatch != INDEX_NONE) {
        return BestExactMatch;
    }
    return bAllowValueOnlyFallback ? ValueOnlyMatch : INDEX_NONE;
}

} // namespace

int32 UMythicSettingAccess::ResolveDefaultOptionIndex(TConstArrayView<FMythicSettingOption> Options, float Default) {
    int32 MarkedDefault = INDEX_NONE;
    int32 MarkedCount = 0;
    for (int32 Index = 0; Index < Options.Num(); ++Index) {
        if (Options[Index].bIsDefault) {
            MarkedDefault = Index;
            ++MarkedCount;
        }
    }
    if (MarkedCount == 1) {
        return MarkedDefault;
    }
    if (MarkedCount > 1) {
        return INDEX_NONE;
    }

    // Existing unique-value catalogs need no redundant flag. A shared-value default does: choosing the
    // first match would make reorderings silently change which companion profile Reset restores.
    int32 UniqueValueMatch = INDEX_NONE;
    for (int32 Index = 0; Index < Options.Num(); ++Index) {
        if (!FMath::IsNearlyEqual(Options[Index].Value, Default, 0.001f)) {
            continue;
        }
        if (UniqueValueMatch != INDEX_NONE) {
            return INDEX_NONE;
        }
        UniqueValueMatch = Index;
    }
    return UniqueValueMatch;
}

void UMythicSettingAccess::PlayerControllerChanged(APlayerController *NewController) {
    Super::PlayerControllerChanged(NewController);
    // A pending rule belongs to the world that offered it.
    if (SessionController != NewController) {
        RevertStaged();
        SessionController = NewController;
    }
}

FGameplayTag UMythicSettingAccess::GetSessionRuleTag(const FMythicSettingDefinition &Def) {
    if (Def.Source != EMythicSettingSource::SessionRule || Def.SourceName.IsNone()) {
        return FGameplayTag();
    }
    return FGameplayTag::RequestGameplayTag(Def.SourceName, /*ErrorIfNotFound*/ false);
}

bool UMythicSettingAccess::IsSessionAdminRequirement(FGameplayTag Requirement) {
    return Requirement.GetTagName() == SessionAdminRequirementName;
}

bool UMythicSettingAccess::IsRequirementMet(FGameplayTag Requirement) {
    if (!Requirement.IsValid()) {
        return true;
    }
    // Fails CLOSED, unlike the hardware gates below: a row that writes for everyone in the session must never
    // open because the screen forgot to say whose session it is.
    if (IsSessionAdminRequirement(Requirement)) {
        const APlayerController *Controller = SessionController.Get();
        const AMythicPlayerState *State = Controller ? Controller->GetPlayerState<AMythicPlayerState>() : nullptr;
        return State && State->IsSessionAdmin();
    }
    const FString Name = Requirement.ToString();
    if (Name.EndsWith(TEXT("Nvidia"))) { return UMythicUserSettings::IsNvidiaGpu(); }
    if (Name.EndsWith(TEXT("DLSS"))) { return UMythicUserSettings::IsDLSSAvailable(); }
    if (Name.EndsWith(TEXT("FrameGeneration"))) { return UMythicUserSettings::IsFrameGenerationAvailable(); }
    if (Name.EndsWith(TEXT("RayReconstruction"))) { return UMythicUserSettings::IsRayReconstructionAvailable(); }
    if (Name.EndsWith(TEXT("HardwareRayTracing"))) { return UMythicUserSettings::IsHardwareRayTracingAvailable(); }
    if (Name.EndsWith(TEXT("Reflex"))) { return UMythicUserSettings::IsReflexAvailable(); }

    // An unrecognised requirement fails OPEN. A mistyped tag should surface a working row, never silently
    // hide a setting the player came here looking for.
    return true;
}

bool UMythicSettingAccess::IsSettingAvailable(const FMythicSettingDefinition &Def) {
    if (!IsRequirementMet(Def.Requires)) return false;
    if (Def.Source != EMythicSettingSource::Special) return true;
    if (Def.SourceName == FMythicDisplayMode::WindowMode) return FMythicDisplayMode::CanChange(GetWorld());
    if (Def.SourceName == FMythicDisplayMode::Resolution) {
        return DisplayModes.Num() > 1 && FMythicDisplayMode::CanChange(GetWorld())
            && RequestedDisplay().Mode != EWindowMode::WindowedFullscreen;
    }
    return true;
}

TArray<FMythicSettingOption> UMythicSettingAccess::GetAvailableOptions(const FMythicSettingDefinition &Def) {
    if (Def.SourceName == FMythicDisplayMode::Resolution) {
        TArray<FMythicSettingOption> Choices;
        Choices.Reserve(DisplayModes.Num());
        for (FIntPoint Size : DisplayModes) {
            const int32 Index = Choices.Num();
            auto &Item = Choices.AddDefaulted_GetRef();
            Item.Value = float(Index);
            Item.Label = FMythicDisplayMode::Dimensions(Size);
        }
        return Choices;
    }
    TArray<FMythicSettingOption> Options = Def.GetOptions();
    Options.RemoveAll([this](const FMythicSettingOption &Option) { return !IsRequirementMet(Option.Requires); });
    return Options;
}

int32 UMythicSettingAccess::HUDPreset(bool bPreview) {
    FMythicSettingDefinition Field;
    Field.Source = EMythicSettingSource::Property;
    int32 Preset = INDEX_NONE;
    for (FName Key : UMythicUserSettings::HUDKeys()) {
        Field.SourceName = Key;
        const int32 Value = FMath::RoundToInt(bPreview ? ReadValue(Field) : ReadCommittedValue(Field));
        if (Preset != INDEX_NONE && Preset != Value) return INDEX_NONE;
        Preset = Value;
    }
    return Preset;
}

float UMythicSettingAccess::ReadValue(const FMythicSettingDefinition &Def) {
    if (Def.SourceName == UMythicUserSettings::HUDPresetKey()) return HUDPreset(true);
    // A buffered change is what the player asked for, so it is what the row shows. Reading past it would
    // make every edit appear to do nothing until Apply.
    if (const FPending *Change = PendingChanges.Find(Def.SourceName)) {
        return Change->Value;
    }
    return ReadCommittedValue(Def);
}

void UMythicSettingAccess::UpdatePreview(FName Setting) {
    OnPreviewChanged.Broadcast(Setting);
    if (!Setting.IsNone() && Setting != UMythicUserSettings::MasterVolumeKey()) return;
    // Multi-client PIE can have a separate mixer for each world. Preview only on this player's device.
    const auto *Settings = UMythicUserSettings::Get();
    const auto *World = GetWorld();
    if (!Settings || !World) return;
    if (FAudioDeviceHandle Device = World->GetAudioDevice()) {
        const float Gain = ReadPreview(UMythicUserSettings::MasterVolumeKey(), Settings->GetMasterVolume());
        Device->SetTransientPrimaryVolume(FMath::Clamp(Gain, 0.f, 1.f));
    }
}

void UMythicSettingAccess::PreviewDrag(FName Setting, float Value) {
    DraggedSetting = Setting;
    DraggedValue = Value;
    UpdatePreview(Setting);
}

void UMythicSettingAccess::FinishDrag(FName Setting) {
    if (DraggedSetting != Setting) return;
    DraggedSetting = NAME_None;
    UpdatePreview(Setting);
}

float UMythicSettingAccess::ReadPreview(FName Name, float Saved) const {
    if (Name == DraggedSetting && !Name.IsNone()) return DraggedValue;
    const FPending *Change = PendingChanges.Find(Name);
    return Change ? Change->Value : Saved;
}

void UMythicSettingAccess::ReadDisplayModes(bool bReadMonitor) {
    if (BeforeDisplay) return;
    const auto Live = FMythicDisplayMode::Read(GetWorld());
    const auto *Settings = UMythicUserSettings::Get();
    const FIntPoint Desktop = Settings ? Settings->GetDesktopResolution() : FIntPoint::ZeroValue;
    if (bReadMonitor) {
        MonitorSizes.Reset();
        if (FMythicDisplayMode::CanChange(GetWorld())) UKismetSystemLibrary::GetSupportedFullscreenResolutions(MonitorSizes);
    }
    // An arbitrary window size can move the other entries. Keep a staged choice by dimensions.
    auto *Choice = PendingChanges.Find(FMythicDisplayMode::Resolution);
    const FIntPoint Wanted = Choice ? RequestedDisplay().Size : Live.Size;
    DisplayModes = FMythicDisplayMode::Resolutions(Desktop, Live.Size, MonitorSizes);
    if (Choice) {
        const int32 Index = DisplayModes.IndexOfByKey(Wanted);
        if (Index == INDEX_NONE || Wanted == Live.Size) {
            PendingChanges.Remove(FMythicDisplayMode::Resolution);
        } else {
            Choice->Value = Choice->Option.Value = float(Index);
        }
    }
}

bool UMythicSettingAccess::HasPendingDisplay() const {
    return IsStaged(FMythicDisplayMode::WindowMode) || IsStaged(FMythicDisplayMode::Resolution);
}

FMythicDisplayMode UMythicSettingAccess::RequestedDisplay() const {
    auto Target = BeforeDisplay.Get(FMythicDisplayMode::Read(GetWorld()));
    if (const auto *Mode = PendingChanges.Find(FMythicDisplayMode::WindowMode)) {
        Target.Mode = static_cast<EWindowMode::Type>(FMath::RoundToInt(Mode->Value));
    }
    if (Target.Mode == EWindowMode::WindowedFullscreen) {
        if (DisplayModes.Num()) Target.Size = DisplayModes[0];
    } else if (const auto *Size = PendingChanges.Find(FMythicDisplayMode::Resolution)) {
        const int32 Index = FMath::RoundToInt(Size->Value);
        if (DisplayModes.IsValidIndex(Index)) Target.Size = DisplayModes[Index];
    }
    return Target;
}

TOptional<FMythicDisplayMode> UMythicSettingAccess::TryDisplay() {
    if (!HasPendingDisplay() || BeforeDisplay || !FMythicDisplayMode::CanChange(GetWorld())) return {};
    const auto Target = RequestedDisplay();
    const auto Live = FMythicDisplayMode::Read(GetWorld());
    if (!Target.IsUsable() || Live == Target) return {};
    BeforeDisplay = Live;
    Target.Request();
    return Target;
}

bool UMythicSettingAccess::EndDisplayTrial(bool bKeep) {
    if (!BeforeDisplay) return false;
    const auto Live = FMythicDisplayMode::Read(GetWorld());
    const auto Target = RequestedDisplay();
    auto *Settings = UMythicUserSettings::Get();
    const bool bAccepted = bKeep && Settings && Live.IsUsable() && Live.Mode == Target.Mode && Live != *BeforeDisplay;
    if (bAccepted) {
        // The OS may have constrained a window to the current monitor. Remember the actual result.
        Settings->SetScreenResolution(Live.Size);
        Settings->SetFullscreenMode(Live.Mode);
        Settings->ConfirmVideoMode();
    } else {
        BeforeDisplay->Request();
    }
    BeforeDisplay.Reset();
    PendingChanges.Remove(FMythicDisplayMode::WindowMode);
    PendingChanges.Remove(FMythicDisplayMode::Resolution);
    if (bAccepted) ReadDisplayModes(false);
    return bAccepted;
}

float UMythicSettingAccess::ReadCommittedValue(const FMythicSettingDefinition &Def) {
    switch (Def.Source) {
        case EMythicSettingSource::Special: {
        if (Def.SourceName == UMythicUserSettings::HUDPresetKey()) return HUDPreset(false);
            const auto Live = BeforeDisplay.Get(FMythicDisplayMode::Read(GetWorld()));
            if (Def.SourceName == FMythicDisplayMode::WindowMode) return static_cast<float>(Live.Mode);
            if (Def.SourceName == FMythicDisplayMode::Resolution) {
                const int32 Index = DisplayModes.IndexOfByKey(Live.Size);
                return Index == INDEX_NONE ? Def.DefaultValue : float(Index);
            }
            return Def.DefaultValue;
        }
        case EMythicSettingSource::CVar: {
            const IConsoleVariable *CVar = FindCVar(Def.SourceName);
            return CVar ? CVar->GetFloat() : Def.DefaultValue;
        }
        case EMythicSettingSource::Property: {
            const UMythicUserSettings *Settings = UMythicUserSettings::Get();
            if (!Settings) {
                return Def.DefaultValue;
            }
            if (const FProperty *Prop = FindSettingProperty(Def.SourceName)) {
                if (const FFloatProperty *F = CastField<FFloatProperty>(Prop)) {
                    float Value;
                    F->GetValue_InContainer(Settings, &Value);
                    return Value;
                }
                if (const FIntProperty *I = CastField<FIntProperty>(Prop)) {
                    int32 Value;
                    I->GetValue_InContainer(Settings, &Value);
                    return static_cast<float>(Value);
                }
                if (const FEnumProperty *Enum = CastField<FEnumProperty>(Prop)) {
                    const void *Data = Enum->ContainerPtrToValuePtr<void>(Settings);
                    return static_cast<float>(Enum->GetUnderlyingProperty()->GetSignedIntPropertyValue(Data));
                }
                if (const FByteProperty *Byte = CastField<FByteProperty>(Prop)) {
                    uint8 Value;
                    Byte->GetValue_InContainer(Settings, &Value);
                    return static_cast<float>(Value);
                }
                if (const FBoolProperty *B = CastField<FBoolProperty>(Prop)) {
                    if (B->HasGetter()) {
                        bool bValue;
                        B->CallGetter(Settings, &bValue);
                        return bValue ? 1.0f : 0.0f;
                    }
                    return B->GetPropertyValue_InContainer(Settings) ? 1.0f : 0.0f;
                }
            }
            return Def.DefaultValue;
        }
        case EMythicSettingSource::Scalability: {
            const int32 Level = ReadScalability(Def.SourceName);
            return Level == INDEX_NONE ? Def.DefaultValue : static_cast<float>(Level);
        }
        case EMythicSettingSource::SessionRule: {
            const APlayerController *Controller = SessionController.Get();
            return AMythicGameState::ResolveSessionRule(Controller ? Controller->GetWorld() : nullptr,
                                                        GetSessionRuleTag(Def));
        }
        default:
            return Def.DefaultValue;
    }
}

bool UMythicSettingAccess::HasStagedChanges() {
    return PendingChanges.Num() > 0;
}

bool UMythicSettingAccess::IsPartySuspended(const FMythicSettingDefinition &Def) {
    if (GetSessionRuleTag(Def) != SESSION_RULE_SHAREDPARTY) return false;
    const auto *Controller = SessionController.Get();
    const bool bLive = AMythicGameState::ResolveSessionRuleBool(Controller ? Controller->GetWorld() : nullptr, SESSION_RULE_PVP);
    const bool bPvP = ReadPreview(SESSION_RULE_PVP.GetTag().GetTagName(), bLive) >= .5f;
    return !UMythicPartySubsystem::ShouldFormCoopParty(true, bPvP);
}

bool UMythicSettingAccess::HasLocalChanges() {
    for (const auto &Change : PendingChanges) {
        if (Change.Value.Def.Source != EMythicSettingSource::SessionRule) return true;
    }
    return false;
}

bool UMythicSettingAccess::OnlyCameraAndScaleChanged() {
    for (const auto &Change : PendingChanges) {
        const auto &Def = Change.Value.Def;
        if (Def.Source == EMythicSettingSource::SessionRule) continue;
        if (Def.Category == SETTINGS_CATEGORY_CAMERA) continue;
        if (Def.Source != EMythicSettingSource::Property) return false;
        if (Def.SourceName != UMythicUserSettings::UIScaleKey() && Def.SourceName != UMythicUserSettings::ScreenInsetKey()) return false;
    }
    return !PendingChanges.IsEmpty();
}

void UMythicSettingAccess::CommitStaged() {
    // Host rule changes can call WriteValue synchronously. Detach the batch before iterating.
    TMap<FName, FPending> Batch = MoveTemp(PendingChanges);
    if (!DraggedSetting.IsNone()) FinishDrag(DraggedSetting);
    for (const TPair<FName, FPending> &Pair : Batch) {
        const FPending &Change = Pair.Value;
        ApplyValueForReal(Change.Def, Change.Value);
        UpdatePreview(Pair.Key);

        if (Change.bHasOption) {
            // The authored payload is copied into the transaction. Re-filtering the option list on Apply
            // would make a hardware availability change shift an index onto a different profile.
            for (const TPair<FName, float> &Extra : Change.Option.ExtraCVars) {
                if (IConsoleVariable *CVar = FindCVar(Extra.Key)) {
                    CVar->Set(Extra.Value, ECVF_SetByGameOverride);
                }
            }
        }
    }
}

void UMythicSettingAccess::RevertStaged() {
    EndDisplayTrial(false);
    const bool bPreviewing = !DraggedSetting.IsNone() || HasStagedChanges();
    PendingChanges.Reset();
    DraggedSetting = NAME_None;
    if (bPreviewing) UpdatePreview(NAME_None);
}

void UMythicSettingAccess::WriteValue(const FMythicSettingDefinition &Def, float Value) {
    if (Def.SourceName.IsNone()) return;
    if (Def.SourceName == UMythicUserSettings::HUDPresetKey()) {
        if (Value != float(EMythicHUDMode::Contextual) && Value != float(EMythicHUDMode::Always)
            && Value != float(EMythicHUDMode::Off)) return;
        // Only real preferences enter the batch. A later edit to any one replaces exactly that entry.
        FMythicSettingDefinition Field = Def;
        Field.Source = EMythicSettingSource::Property;
        for (FName Key : UMythicUserSettings::HUDKeys()) {
            Field.SourceName = Key;
            WriteValue(Field, Value);
        }
        return;
    }
    if (FMath::IsNearlyEqual(Value, ReadCommittedValue(Def), 0.001f)) {
        PendingChanges.Remove(Def.SourceName);
    } else {
        FPending &Change = PendingChanges.FindOrAdd(Def.SourceName);
        Change.Def = Def;
        Change.Value = Value;
        Change.Option = FMythicSettingOption();
        Change.bHasOption = false;
    }
    UpdatePreview(Def.SourceName);
}

void UMythicSettingAccess::ApplyValueForReal(const FMythicSettingDefinition &Def, float Value) {
    switch (Def.Source) {
        case EMythicSettingSource::CVar: {
            if (IConsoleVariable *CVar = FindCVar(Def.SourceName)) {
                CVar->Set(Value, ECVF_SetByGameOverride);
            }
            break;
        }
        case EMythicSettingSource::Property: {
            UMythicUserSettings *Settings = UMythicUserSettings::Get();
            const FProperty *Prop = FindSettingProperty(Def.SourceName);
            if (Settings && Prop) {
                if (const FFloatProperty *F = CastField<FFloatProperty>(Prop)) {
                    F->SetValue_InContainer(Settings, Value);
                }
                else if (const FIntProperty *I = CastField<FIntProperty>(Prop)) {
                    I->SetValue_InContainer(Settings, FMath::RoundToInt(Value));
                }
                else if (const FEnumProperty *Enum = CastField<FEnumProperty>(Prop)) {
                    if (!CanStorePropertyValue(*Enum, Value)) return;
                    Enum->GetUnderlyingProperty()->SetIntPropertyValue(Enum->ContainerPtrToValuePtr<void>(Settings),
                                                                       static_cast<int64>(Value));
                }
                else if (const FByteProperty *Byte = CastField<FByteProperty>(Prop)) {
                    Byte->SetValue_InContainer(Settings, static_cast<uint8>(FMath::RoundToInt(FMath::Clamp(Value, 0.0f, 255.0f))));
                }
                else if (const FBoolProperty *B = CastField<FBoolProperty>(Prop)) {
                    const bool bEnabled = Value > 0.5f;
                    if (B->HasSetter()) {
                        B->CallSetter(Settings, &bEnabled);
                    } else {
                        B->SetPropertyValue_InContainer(Settings, bEnabled);
                    }
                }
                else {
                    break;
                }
            }
            break;
        }
        case EMythicSettingSource::Scalability:
            WriteScalability(Def.SourceName, FMath::RoundToInt(Value));
            break;
        case EMythicSettingSource::SessionRule: {
            // ServerSetSessionRule_Validate answers a tag outside Session.Rule by closing the admin's connection,
            // so a row naming an unregistered or foreign tag dies here instead.
            const FGameplayTag Rule = GetSessionRuleTag(Def);
            if (!Rule.IsValid() || !Rule.MatchesTag(SESSION_RULE)) {
                UE_LOG(Myth, Warning, TEXT("Session rule row '%s' names no registered Session.Rule tag; write dropped"),
                       *Def.SourceName.ToString());
                break;
            }
            AMythicPlayerController *Controller = Cast<AMythicPlayerController>(SessionController.Get());
            if (!Controller) {
                UE_LOG(Myth, Warning, TEXT("Session rule '%s' staged with no session context; write dropped"),
                       *Def.SourceName.ToString());
                break;
            }
            Controller->ServerSetSessionRule(Rule, Value);
            break;
        }
        default:
            break;
    }
}

int32 UMythicSettingAccess::ReadOptionIndex(const FMythicSettingDefinition &Def) {
    if (Def.SourceName == FMythicDisplayMode::Resolution) return DisplayModes.IndexOfByKey(RequestedDisplay().Size);
    const TArray<FMythicSettingOption> Options = GetAvailableOptions(Def);
    const FPending *Change = PendingChanges.Find(Def.SourceName);
    if (Change && Change->bHasOption) {
        // Two profiles can share a value. Preserve the exact choice while it is staged.
        return Options.IndexOfByPredicate([Change](const FMythicSettingOption &Option) {
            return OptionPayloadsEqual(Option, Change->Option);
        });
    }
    const float Value = ReadValue(Def);
    return ResolveOptionIndex(Options, Value, /*bAllowValueOnlyFallback*/ true);
}

void UMythicSettingAccess::WriteOptionIndex(const FMythicSettingDefinition &Def, int32 Index) {
    const TArray<FMythicSettingOption> Options = GetAvailableOptions(Def);
    if (!Options.IsValidIndex(Index) || Def.SourceName.IsNone()) {
        return;
    }

    if (Def.SourceName == UMythicUserSettings::HUDPresetKey()) {
        WriteValue(Def, Options[Index].Value);
        return;
    }
    if (Def.SourceName == FMythicDisplayMode::Resolution && !IsSettingAvailable(Def)) return;
    if (Def.SourceName == FMythicDisplayMode::WindowMode &&
        FMath::RoundToInt(Options[Index].Value) == EWindowMode::WindowedFullscreen) {
        PendingChanges.Remove(FMythicDisplayMode::Resolution);
    }
    if (Index == ResolveOptionIndex(Options, ReadCommittedValue(Def),
                                    /*bAllowValueOnlyFallback*/ false)) {
        PendingChanges.Remove(Def.SourceName);
        return;
    }
    // Copy the complete payload: two options can share a primary value and differ only by their companion
    // cvars, and replaying a filtered-array index later could target a different option.
    FPending &Change = PendingChanges.FindOrAdd(Def.SourceName);
    Change.Def = Def;
    Change.Value = Options[Index].Value;
    Change.Option = Options[Index];
    Change.bHasOption = true;
}

FText UMythicSettingAccess::GetDisplayText(const FMythicSettingDefinition &Def) {
    if (Def.SourceName == FMythicDisplayMode::Resolution) return FMythicDisplayMode::Dimensions(RequestedDisplay().Size);
    if (Def.Control == EMythicSettingControl::Select || Def.Control == EMythicSettingControl::Toggle) {
        const TArray<FMythicSettingOption> Options = GetAvailableOptions(Def);
        const int32 Index = ReadOptionIndex(Def);
        if (Index == INDEX_NONE && Def.SourceName == UMythicUserSettings::HUDPresetKey()) {
            return NSLOCTEXT("Mythic.Settings", "HUDPreset.Custom", "Custom");
        }
        return Options.IsValidIndex(Index) ? Options[Index].Label : FText::GetEmpty();
    }

    return FormatNumber(Def, ReadValue(Def));
}

namespace {
FText UnitPattern(EMythicSettingUnit Unit) {
    switch (Unit) {
        case EMythicSettingUnit::FramesPerSecond:
            return NSLOCTEXT("MythicSettings", "FrameLimit", "{0} FPS");
        case EMythicSettingUnit::Centimetres:
            return NSLOCTEXT("MythicSettings", "LengthCm", "{0} cm");
        case EMythicSettingUnit::Degrees:
            return NSLOCTEXT("MythicSettings", "AngleDegrees", "{0}°");
        default:
            return FText::GetEmpty();
    }
}
}

FText UMythicSettingAccess::FormatNumber(const FMythicSettingDefinition &Def, float Raw) {
    if (Def.DisplayUnit == EMythicSettingUnit::FramesPerSecond && Raw <= 0.f) {
        return Def.UncappedLabel;
    }
    const float Clamped = Def.MaxValue > Def.MinValue ? FMath::Clamp(Raw, Def.MinValue, Def.MaxValue) : Raw;
    const float Shown = (Clamped + Def.DisplayBias) * Def.EffectiveDisplayScale();

    FNumberFormattingOptions Format;
    Format.UseGrouping = false;
    Format.MinimumFractionalDigits = Def.DisplayDecimals;
    Format.MaximumFractionalDigits = Def.DisplayDecimals;
    if (Def.DisplayUnit == EMythicSettingUnit::Percent) {
        return FText::AsPercent(static_cast<double>(Shown) / 100., &Format);
    }
    const FText Number = FText::AsNumber(Shown, &Format);
    const FText Pattern = UnitPattern(Def.DisplayUnit);
    return Pattern.IsEmpty() ? Number : FText::Format(Pattern, Number);
}

TOptional<float> UMythicSettingAccess::ParseNumber(const FMythicSettingDefinition &Def, FString Input) {
    Input.TrimStartAndEndInline();
    const bool bFrameLimit = Def.DisplayUnit == EMythicSettingUnit::FramesPerSecond;
    if (bFrameLimit && Input.Equals(FormatNumber(Def, 0.f).ToString(), ESearchCase::IgnoreCase)) return 0.f;
    // A player may type a bare value or edit the complete localized display, including a prefix unit.
    const auto Locale = FInternationalization::Get().GetCurrentLocale();
    if (Def.DisplayUnit == EMythicSettingUnit::Percent) {
        const auto &Symbols = Locale->GetPercentFormattingRules();
        Input.RemoveFromStart(Symbols.PositivePrefixString.TrimStartAndEnd());
        Input.RemoveFromEnd(Symbols.PositiveSuffixString.TrimStartAndEnd());
    } else {
        FString Prefix, Suffix;
        if (UnitPattern(Def.DisplayUnit).ToString().Split(TEXT("{0}"), &Prefix, &Suffix)) {
            Input.RemoveFromStart(Prefix.TrimStartAndEnd());
            Input.RemoveFromEnd(Suffix.TrimStartAndEnd());
        }
    }
    Input.TrimStartAndEndInline();
    const auto &Rules = Locale->GetDecimalNumberFormattingRules();
    float Shown = 0.f;
    int32 Read = 0;
    if (Input.IsEmpty() || !FastDecimalFormat::StringToNumber(*Input, Rules, FNumberParsingOptions::DefaultNoGrouping(), Shown, &Read)
        || Read != Input.Len() || !FMath::IsFinite(Shown)) return {};
    if (bFrameLimit) {
        if (Shown < 0.f) return {};
        if (Shown == 0.f) return 0.f;
        return FMath::RoundToFloat(FMath::Clamp(Shown, Def.MinValue, Def.MaxValue));
    }
    return FMath::Clamp(Shown / Def.EffectiveDisplayScale() - Def.DisplayBias, Def.MinValue, Def.MaxValue);
}

bool UMythicSettingAccess::IsAtDefault(const FMythicSettingDefinition &Def) {
    if (Def.SourceName == UMythicUserSettings::HUDPresetKey()) return HUDPreset(true) == int32(EMythicHUDMode::Contextual);
    if (Def.Control == EMythicSettingControl::Select ||
        Def.Control == EMythicSettingControl::Toggle) {
        const auto Options = GetAvailableOptions(Def);
        const int32 DefaultIndex = ResolveDefaultOptionIndex(Options, Def.DefaultValue);
        if (DefaultIndex == INDEX_NONE) {
            return false;
        }
        if (const FPending *Change = PendingChanges.Find(Def.SourceName)) {
            if (Change->bHasOption) {
                return Options.IsValidIndex(DefaultIndex) &&
                       OptionPayloadsEqual(Change->Option, Options[DefaultIndex]);
            }
            return Options.IsValidIndex(DefaultIndex) &&
                   Options[DefaultIndex].ExtraCVars.IsEmpty() &&
                   FMath::IsNearlyEqual(Change->Value, Options[DefaultIndex].Value, 0.001f);
        }
        return ResolveOptionIndex(Options, ReadCommittedValue(Def),
                                  /*bAllowValueOnlyFallback*/ false) == DefaultIndex;
    }
    return FMath::IsNearlyEqual(ReadValue(Def), Def.DefaultValue, 0.001f);
}

void UMythicSettingAccess::StageDefault(const FMythicSettingDefinition &Def) {
    if (Def.Control == EMythicSettingControl::Select ||
        Def.Control == EMythicSettingControl::Toggle) {
        const auto Options = GetAvailableOptions(Def);
        const int32 DefaultIndex = ResolveDefaultOptionIndex(Options, Def.DefaultValue);
        if (DefaultIndex != INDEX_NONE) {
            WriteOptionIndex(Def, DefaultIndex);
            return;
        }
        UE_LOG(Myth, Error,
               TEXT("Setting '%s' has no unambiguous available default option; refusing a partial reset"),
               *Def.SourceName.ToString());
        return;
    }
    WriteValue(Def, Def.DefaultValue);
}

FText UMythicSettingAccess::DefaultText(const FMythicSettingDefinition &Def) {
    if (Def.Control == EMythicSettingControl::Slider) return FormatNumber(Def, Def.DefaultValue);
    const auto Options = GetAvailableOptions(Def);
    const int32 Index = ResolveDefaultOptionIndex(Options, Def.DefaultValue);
    return Options.IsValidIndex(Index) ? Options[Index].Label : FText::GetEmpty();
}

bool UMythicSettingAccess::CanRestore(const FMythicSettingDefinition &Row, const FMythicSettingDefinition &Selection,
                                      EMythicDefaultScope Scope) {
    // Restore and count individual choices once, even when a preset changed all of them.
    if (Row.SourceName == UMythicUserSettings::HUDPresetKey()) return false;
    constexpr auto Rule = EMythicSettingSource::SessionRule;
    if (Row.Category != Selection.Category || (Row.Source == Rule) != (Selection.Source == Rule)) return false;
    if (Scope == EMythicDefaultScope::Section && !Row.Group.EqualTo(Selection.Group)) return false;
    if (Scope == EMythicDefaultScope::Field && Row.SourceName != Selection.SourceName) return false;
    return Row.Control != EMythicSettingControl::Action && Row.Control != EMythicSettingControl::Keybind &&
           IsSettingAvailable(Row) && !IsPartySuspended(Row) && !IsAtDefault(Row);
}

void UMythicSettingAccess::RestoreDefaults(const UMythicSettingsCatalog *Catalog,
                                           const FMythicSettingDefinition &Selection, EMythicDefaultScope Scope) {
    // Snapshot first. Changing a rule can change another row's availability.
    for (const auto &Row : ChangedDefaults(Catalog, Selection, Scope)) StageDefault(Row);
}

bool UMythicSettingAccess::HasNonDefaultValues(const UMythicSettingsCatalog *Catalog,
                                               const FMythicSettingDefinition &Selection, EMythicDefaultScope Scope) {
    return Catalog && Catalog->Settings.ContainsByPredicate([&](const auto &Row) {
        return CanRestore(Row, Selection, Scope);
    });
}

TArray<FMythicSettingDefinition> UMythicSettingAccess::ChangedDefaults(
    const UMythicSettingsCatalog *Catalog, const FMythicSettingDefinition &Selection, EMythicDefaultScope Scope) {
    if (!Catalog) return {};
    return Catalog->Settings.FilterByPredicate([&](const auto &Row) {
        return CanRestore(Row, Selection, Scope);
    });
}

bool UMythicSettingAccess::ResolvesSource(const FMythicSettingDefinition &Def, FString &OutWhy) {
    switch (Def.Source) {
        case EMythicSettingSource::CVar:
            if (!FindCVar(Def.SourceName)) {
                OutWhy = FString::Printf(TEXT("console variable '%s' does not exist"), *Def.SourceName.ToString());
                return false;
            }
            return true;
        case EMythicSettingSource::Property: {
            const FProperty *Property = FindSettingProperty(Def.SourceName);
            if (!Property) {
                OutWhy = FString::Printf(TEXT("UMythicUserSettings has no supported config property '%s'"), *Def.SourceName.ToString());
                return false;
            }
            if (!CanStorePropertyValue(*Property, Def.DefaultValue)) {
                OutWhy = FString::Printf(TEXT("default %g does not fit the type of '%s'"), Def.DefaultValue, *Def.SourceName.ToString());
                return false;
            }
            if (Def.Control == EMythicSettingControl::Slider && (!CanStorePropertyValue(*Property, Def.MinValue)
                || !CanStorePropertyValue(*Property, Def.MaxValue))) {
                OutWhy = FString::Printf(TEXT("slider range %g to %g does not fit the type of '%s'"),
                    Def.MinValue, Def.MaxValue, *Def.SourceName.ToString());
                return false;
            }
            for (const FMythicSettingOption &Option : Def.GetOptions()) {
                if (!CanStorePropertyValue(*Property, Option.Value)) {
                    OutWhy = FString::Printf(TEXT("option value %g does not fit the type of '%s'"), Option.Value, *Def.SourceName.ToString());
                    return false;
                }
            }
            return true;
        }
        case EMythicSettingSource::Scalability:
            if (ReadScalability(Def.SourceName) == INDEX_NONE) {
                OutWhy = FString::Printf(TEXT("'%s' is not a scalability group"), *Def.SourceName.ToString());
                return false;
            }
            return true;
        case EMythicSettingSource::SessionRule:
            if (!FindSessionRuleDefinition(GetSessionRuleTag(Def))) {
                OutWhy = FString::Printf(TEXT("'%s' is not a rule in Mythic Session settings"),
                                         *Def.SourceName.ToString());
                return false;
            }
            return true;
        default:
            return true;
    }
}
