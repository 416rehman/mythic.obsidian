
#pragma once

#include "AI/Cognition/CognitiveTypes.h"
#include "CoreMinimal.h"
#include "World/LivingWorld/Dialogue/MythicDialogueTypes.h"
#include "World/LivingWorld/LivingWorldTypes.h"

struct FMythicPersonalityFragment;

struct FMythicDialogueContext {
    FGameplayTag RoleTag;

    FGameplayTag FactionTag;

    /** What the speaker knows, and the player they talk to. */
    TConstArrayView<FMythicBelief> Memories;
    FMythicEntityId Listener;
    double Now = 0.;

    const float* PressureChannels = nullptr;
    int32 PressureChannelCount = 0;

    int32 DominantPressureChannel = -1;

    uint8 RecentEventSeverity = 0;

    bool bIsCompanionCommentary = false;
    float PlayerActionMoralScore = 0.0f;
};

struct FMythicDialogueResult {
    const FMythicDialogueTemplate* Template = nullptr;
    /** What the line is about, or else what the speaker remembers best. Null for somebody who remembers nothing. */
    const FMythicBelief* Memory = nullptr;

    FText ResolvedText;

    bool IsValid() const { return Template != nullptr; }
};

struct FMythicDialogueVariables {
    FString FactionName;
    FString RecentEvent;
    FString PlayerReputationDescriptor;
    FString NPCName;
    FString SettlementName;
    FString SpeakerMood;
    FString TargetName;
};

struct MYTHIC_API FMythicDialogueSelector {
    /** The clearest memory that Template can be about. */
    static const FMythicBelief* FindMemory(const FMythicDialogueTemplate& Template, const FMythicDialogueContext& Context);

    static FMythicDialogueResult SelectTemplate(
        TConstArrayView<FMythicDialogueTemplate> Templates,
        const FMythicDialogueContext& Context);

    static FText ResolveVariables(
        const FText& TemplateText,
        const FMythicDialogueVariables& Variables);

    static bool TemplateConstrainsSeverity(uint8 MinSeverity, uint8 MaxSeverity);
};
