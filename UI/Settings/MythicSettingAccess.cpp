
#include "UI/Settings/MythicSettingAccess.h"
#include "Internationalization/Culture.h"
#include "Internationalization/FastDecimalFormat.h"
#include "Internationalization/Internationalization.h"

#include "AI/Party/PartySubsystem.h"
#include "Engine/LocalPlayer.h"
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

int32 ResolveOptionIndex(const FMythicSettingDefinition &Def, float Current,
                         bool bAllowValueOnlyFallback) {
    const TArray<FMythicSettingOption> Options = UMythicSettingAccess::GetAvailableOptions(Def);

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

int32 ResolveDefaultOptionIndex(const FMythicSettingDefinition &Def) {
    const TArray<FMythicSettingOption> Options = UMythicSettingAccess::GetAvailableOptions(Def);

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
        if (!FMath::IsNearlyEqual(Options[Index].Value, Def.DefaultValue, 0.001f)) {
            continue;
        }
        if (UniqueValueMatch != INDEX_NONE) {
            return INDEX_NONE;
        }
        UniqueValueMatch = Index;
    }
    return UniqueValueMatch;
}

} // namespace

TMap<TWeakObjectPtr<ULocalPlayer>, TWeakObjectPtr<APlayerController>> UMythicSettingAccess::SessionContexts;
TWeakObjectPtr<ULocalPlayer> UMythicSettingAccess::ActiveSessionPlayer;

void UMythicSettingAccess::SetSessionContext(APlayerController *Controller) {
    if (!Controller) {
        return;
    }
    const TWeakObjectPtr<ULocalPlayer> Player = Controller->GetLocalPlayer();
    SessionContexts.Add(Player, Controller);
    ActiveSessionPlayer = Player;
}

void UMythicSettingAccess::ClearSessionContext(const APlayerController *Controller) {
    for (auto It = SessionContexts.CreateIterator(); It; ++It) {
        if (!It->Value.IsValid() || It->Value.Get() == Controller) {
            It.RemoveCurrent();
        }
    }
    if (SessionContexts.Contains(ActiveSessionPlayer)) {
        return;
    }
    ActiveSessionPlayer.Reset();
    for (const TPair<TWeakObjectPtr<ULocalPlayer>, TWeakObjectPtr<APlayerController>> &Entry : SessionContexts) {
        ActiveSessionPlayer = Entry.Key;
        break;
    }
}

void UMythicSettingAccess::ClearSessionContext() {
    SessionContexts.Reset();
    ActiveSessionPlayer.Reset();
}

APlayerController *UMythicSettingAccess::GetSessionContext() {
    const TWeakObjectPtr<APlayerController> *Found = SessionContexts.Find(ActiveSessionPlayer);
    return Found ? Found->Get() : nullptr;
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
        const APlayerController *Controller = GetSessionContext();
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
    return IsRequirementMet(Def.Requires);
}

TArray<FMythicSettingOption> UMythicSettingAccess::GetAvailableOptions(const FMythicSettingDefinition &Def) {
    TArray<FMythicSettingOption> Options = Def.GetOptions();
    Options.RemoveAll([](const FMythicSettingOption &Option) { return !IsRequirementMet(Option.Requires); });
    return Options;
}

float UMythicSettingAccess::ReadValue(const FMythicSettingDefinition &Def) {
    // A buffered change is what the player asked for, so it is what the row shows. Reading past it would
    // make every edit appear to do nothing until Apply.
    if (const FPending *Change = PendingChanges.Find(Def.SourceName)) {
        return Change->Value;
    }
    return ReadValueUncached(Def);
}

float UMythicSettingAccess::ReadPreview(FName Name, float Saved) {
    const FPending *Change = PendingChanges.Find(Name);
    return Change ? Change->Value : Saved;
}

float UMythicSettingAccess::ReadValueUncached(const FMythicSettingDefinition &Def) {
    switch (Def.Source) {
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
            const APlayerController *Controller = GetSessionContext();
            return AMythicGameState::ResolveSessionRule(Controller ? Controller->GetWorld() : nullptr,
                                                        GetSessionRuleTag(Def));
        }
        default:
            return Def.DefaultValue;
    }
}

TMap<FName, UMythicSettingAccess::FPending> UMythicSettingAccess::PendingChanges;

void UMythicSettingAccess::BeginStaging() {
    PendingChanges.Empty();
}

bool UMythicSettingAccess::HasStagedChanges() {
    return PendingChanges.Num() > 0;
}

bool UMythicSettingAccess::IsPartySuspended(const FMythicSettingDefinition &Def) {
    if (GetSessionRuleTag(Def) != SESSION_RULE_SHAREDPARTY) return false;
    const auto *Controller = GetSessionContext();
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
        if (Def.Category != SETTINGS_CATEGORY_CAMERA &&
            (Def.Source != EMythicSettingSource::Property || Def.SourceName != UMythicUserSettings::UIScaleKey())) return false;
    }
    return !PendingChanges.IsEmpty();
}

void UMythicSettingAccess::CommitStaged() {
    // Replay every buffered change for real, in one pass, then let the caller save. Doing the whole set
    // at once is also why Apply costs one scalability rebuild instead of one per keystroke.
    // The batch is detached first: a session-rule write lands synchronously on a host and its change
    // delegate re-enters WriteValue, which would otherwise remove the entry this loop is reading.
    TMap<FName, FPending> Batch = MoveTemp(PendingChanges);
    PendingChanges.Reset();
    for (const TPair<FName, FPending> &Pair : Batch) {
        const FPending &Change = Pair.Value;
        ApplyValueForReal(Change.Def, Change.Value);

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
    // Nothing was ever applied, so discarding is just forgetting. No restore pass, and therefore no way
    // for a restore to disagree with what was actually set.
    PendingChanges.Empty();
}

float UMythicSettingAccess::ReadCommittedValue(const FMythicSettingDefinition &Def) {
    return ReadValueUncached(Def);
}

void UMythicSettingAccess::WriteValue(const FMythicSettingDefinition &Def, float Value) {
    // BUFFERED, not applied. The row will read this back and show it, but the game does not hear about it
    // until Apply. Settings that reach the renderer the instant you touch them cannot be explored.
    if (Def.SourceName.IsNone()) {
        return;
    }

    // Dirty means different from the committed value, not merely "the row was touched". Returning a
    // slider or toggle to where it started must disable Apply and make Back read as Back again.
    if (FMath::IsNearlyEqual(Value, ReadValueUncached(Def), 0.001f)) {
        PendingChanges.Remove(Def.SourceName);
        return;
    }

    FPending &Change = PendingChanges.FindOrAdd(Def.SourceName);
    Change.Def = Def;
    Change.Value = Value;
    Change.Option = FMythicSettingOption();
    Change.bHasOption = false;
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
            AMythicPlayerController *Controller = Cast<AMythicPlayerController>(GetSessionContext());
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
    if (const FPending *Change = PendingChanges.Find(Def.SourceName)) {
        if (Change->bHasOption) {
            const TArray<FMythicSettingOption> Options = GetAvailableOptions(Def);
            return Options.IndexOfByPredicate(
                [Change](const FMythicSettingOption &Option) {
                    return OptionPayloadsEqual(Option, Change->Option);
                });
        }
        return ResolveOptionIndex(Def, Change->Value, /*bAllowValueOnlyFallback*/ true);
    }
    /**
     * Two options can share a primary value and differ only in the profile that rides them. Exact extra
     * cvar matches therefore win over a bare value match; a live value matching nothing reports NONE.
     */
    return ResolveOptionIndex(Def, ReadValueUncached(Def), /*bAllowValueOnlyFallback*/ true);
}

void UMythicSettingAccess::WriteOptionIndex(const FMythicSettingDefinition &Def, int32 Index) {
    const TArray<FMythicSettingOption> Options = GetAvailableOptions(Def);
    if (!Options.IsValidIndex(Index) || Def.SourceName.IsNone()) {
        return;
    }

    if (Index == ResolveOptionIndex(Def, ReadValueUncached(Def),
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
    if (Def.Control == EMythicSettingControl::Select || Def.Control == EMythicSettingControl::Toggle) {
        const TArray<FMythicSettingOption> Options = GetAvailableOptions(Def);
        const int32 Index = ReadOptionIndex(Def);
        return Options.IsValidIndex(Index) ? Options[Index].Label : FText::GetEmpty();
    }

    return FormatNumber(Def, ReadValue(Def));
}

FText UMythicSettingAccess::FormatNumber(const FMythicSettingDefinition &Def, float Raw) {
    const float Clamped = Def.MaxValue > Def.MinValue ? FMath::Clamp(Raw, Def.MinValue, Def.MaxValue) : Raw;
    const float Shown = (Clamped + Def.DisplayBias) * Def.EffectiveDisplayScale();

    FNumberFormattingOptions Format;
    Format.UseGrouping = false;
    Format.MinimumFractionalDigits = Def.DisplayDecimals;
    Format.MaximumFractionalDigits = Def.DisplayDecimals;
    const FText Number = FText::AsNumber(Shown, &Format);

    return Def.DisplaySuffix.IsEmpty()
               ? Number
               : FText::Format(INVTEXT("{0}{1}"), Number, FText::FromString(Def.DisplaySuffix));
}

TOptional<float> UMythicSettingAccess::ParseNumber(const FMythicSettingDefinition &Def, FString Input) {
    Input.TrimStartAndEndInline();
    if (!Def.DisplaySuffix.IsEmpty()) {
        Input.RemoveFromEnd(Def.DisplaySuffix.TrimStartAndEnd(), ESearchCase::IgnoreCase);
        Input.TrimEndInline();
    }
    const auto &Rules = FInternationalization::Get().GetCurrentLocale()->GetDecimalNumberFormattingRules();
    float Shown = 0.f;
    int32 Read = 0;
    if (Input.IsEmpty() || !FastDecimalFormat::StringToNumber(*Input, Rules, FNumberParsingOptions::DefaultNoGrouping(), Shown, &Read)
        || Read != Input.Len() || !FMath::IsFinite(Shown)) return {};
    return FMath::Clamp(Shown / Def.EffectiveDisplayScale() - Def.DisplayBias, Def.MinValue, Def.MaxValue);
}

bool UMythicSettingAccess::IsAtDefault(const FMythicSettingDefinition &Def) {
    if (Def.Control == EMythicSettingControl::Select ||
        Def.Control == EMythicSettingControl::Toggle) {
        const int32 DefaultIndex = ResolveDefaultOptionIndex(Def);
        if (DefaultIndex == INDEX_NONE) {
            return false;
        }
        if (const FPending *Change = PendingChanges.Find(Def.SourceName)) {
            const TArray<FMythicSettingOption> Options = GetAvailableOptions(Def);
            if (Change->bHasOption) {
                return Options.IsValidIndex(DefaultIndex) &&
                       OptionPayloadsEqual(Change->Option, Options[DefaultIndex]);
            }
            return Options.IsValidIndex(DefaultIndex) &&
                   Options[DefaultIndex].ExtraCVars.IsEmpty() &&
                   FMath::IsNearlyEqual(Change->Value, Options[DefaultIndex].Value, 0.001f);
        }
        return ResolveOptionIndex(Def, ReadValueUncached(Def),
                                  /*bAllowValueOnlyFallback*/ false) == DefaultIndex;
    }
    return FMath::IsNearlyEqual(ReadValue(Def), Def.DefaultValue, 0.001f);
}

void UMythicSettingAccess::StageDefault(const FMythicSettingDefinition &Def) {
    if (Def.Control == EMythicSettingControl::Select ||
        Def.Control == EMythicSettingControl::Toggle) {
        const int32 DefaultIndex = ResolveDefaultOptionIndex(Def);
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

void UMythicSettingAccess::RestoreDefaults(const UMythicSettingsCatalog *Catalog) {
    if (!Catalog) {
        return;
    }
    // Reset is one proposal like every other edit. It must remain reversible until Apply, otherwise the
    // screen's Cancel button lies: pressing Reset and then Cancel would already have saved the reset.
    PendingChanges.Empty();
    for (const FMythicSettingDefinition &Def : Catalog->Settings) {
        // A row this player cannot touch is not theirs to reset either; staging it would make Apply send a
        // write the server refuses.
        if (IsSettingAvailable(Def)) {
            StageDefault(Def);
        }
    }
}

bool UMythicSettingAccess::HasNonDefaultValues(const UMythicSettingsCatalog *Catalog) {
    if (!Catalog) {
        return false;
    }
    for (const FMythicSettingDefinition &Def : Catalog->Settings) {
        if (IsSettingAvailable(Def) && !IsAtDefault(Def)) {
            return true;
        }
    }
    return false;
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
