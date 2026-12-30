// Copyright Stellar Games. All Rights Reserved.

#include "UI/MythicSignalPalette.h"

#include "Input/MythicCombatUtilityComponent.h"
#include "UI/MythicUIKit.h"
#include "UI/Settings/MythicUserSettings.h"

int32 FMythicSignalPalette::Selected() {
    const auto *Settings = UMythicUserSettings::Get();
    return Settings ? Settings->GetSignalPalette() : 0;
}

const FMythicSignalPalette *FMythicSignalPalette::Find(int32 Choice) {
    if (Choice <= 0) return nullptr;
    const auto *Kit = UMythicUIKit::Get();
    return Kit && Kit->SignalPalettes.IsValidIndex(Choice - 1) ? &Kit->SignalPalettes[Choice - 1] : nullptr;
}

FLinearColor FMythicSignalPalette::Ink(EMythicSignalRole Role, FLinearColor Authored) const {
    const auto *Colour = Marks.Find(Role);
    return Colour ? Colour->CopyWithNewOpacity(Authored.A) : Authored;
}

FLinearColor FMythicSignalPalette::Grade(int32 Tier, FLinearColor Authored) const {
    return Ranks.IsValidIndex(Tier) ? Ranks[Tier].CopyWithNewOpacity(Authored.A) : Authored;
}

FLinearColor FMythicSignalPalette::Signal(EMythicSignalRole Role, FLinearColor Authored) {
    const auto *Palette = Find(Selected());
    return Palette ? Palette->Ink(Role, Authored) : Authored;
}

FLinearColor FMythicSignalPalette::Rank(int32 Tier, FLinearColor Authored) {
    const auto *Palette = Find(Selected());
    return Palette ? Palette->Grade(Tier, Authored) : Authored;
}

FSlateBrush FMythicSignalPalette::PartyMark(EMythicPingIntent Intent, const FSlateBrush &Artwork) {
    const auto *Palette = Find(Selected());
    if (!Palette) return Artwork;
    EMythicSignalRole Role;
    switch (Intent) {
    case EMythicPingIntent::Danger: Role = EMythicSignalRole::Danger; break;
    case EMythicPingIntent::DefendHere: Role = EMythicSignalRole::Ward; break;
    case EMythicPingIntent::NeedHelp: Role = EMythicSignalRole::Recovery; break;
    case EMythicPingIntent::Regroup:
    case EMythicPingIntent::Acknowledge: Role = EMythicSignalRole::Ally; break;
    default: return Artwork;
    }

    FSlateBrush Mark = Artwork;
    Mark.TintColor = Palette->Ink(Role, Artwork.TintColor.GetSpecifiedColor());
    return Mark;
}
