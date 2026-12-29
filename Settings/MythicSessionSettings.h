#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "Engine/DeveloperSettings.h"
#include "GameplayTagContainer.h"
#include "GameModes/GameState/MythicSessionRuleValues.h"
#include "MythicSessionSettings.generated.h"

UENUM(BlueprintType)
enum class EMythicSessionRuleKind : uint8 {
    Toggle,
    Number
};

/** One rule the host may set for everyone in the session. The tag is the identity every consumer reads it by. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicSessionRuleDefinition {
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Session", meta = (Categories = "Session.Rule"))
    FGameplayTag Id;

    /** What the settings page and the HUD notice call this rule. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Session")
    FText Label;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Session")
    EMythicSessionRuleKind Kind = EMythicSessionRuleKind::Toggle;

    /** Value a fresh world starts with, and what a missing live row resolves to. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Session")
    float DefaultValue = 0.0f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Session")
    float MinValue = 0.0f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Session")
    float MaxValue = 1.0f;

    /** Written into the world save and restored with it; false means the rule resets to its default every session. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Session")
    bool bPersistsWithWorld = true;
};

USTRUCT(BlueprintType)
struct MYTHIC_API FMythicSessionRulesConfig {
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Session")
    TArray<FMythicSessionRuleDefinition> Rules;

    bool IsConfigured() const { return !Rules.IsEmpty(); }
};

UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Mythic Session"))
class MYTHIC_API UMythicSessionSettings : public UDeveloperSettings {
    GENERATED_BODY()

public:
    UMythicSessionSettings();

    virtual FName GetCategoryName() const override { return FName("Game"); }

    /** Total people, including the host, in a new advertised game. Raising this increases host and network work. */
    UPROPERTY(config, EditAnywhere, Category = "Hosting", meta = (ClampMin = "2"))
    int32 CooperativeCapacity;

    /** Seconds to wait for a session lookup, host or join before restoring the menu. At least one. Lower values time out more often on slow networks. */
    UPROPERTY(config, EditAnywhere, Category = "Hosting", meta = (ClampMin = "1", Units = "s"))
    float ConnectionTimeoutSeconds;

    /** Player-facing name of the starting world, used before a location is known. */
    UPROPERTY(config, EditAnywhere, Category = "Hosting")
    FText StartingWorldName;

    /** Every rule a host may set. A tag with no row here is not a rule and every write to it is refused. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Rules")
    FMythicSessionRulesConfig Rules;

    /** Whether the player hosting a listen server is the session admin. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Admin")
    bool bListenHostIsAdmin = true;

    /**
     * Unique net ids allowed to change rules on a dedicated server. The id compared is the UniqueNetId the client
     * announces on login, so this list is only trustworthy behind an online subsystem that validates auth tickets
     * (Steam, EOS); without one any client can announce a listed id. Authored in the deployment's Game.ini, never in
     * DefaultGame.ini, so an id never ships in the build.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Admin")
    TArray<FString> DedicatedServerAdminNetIds;

    /**
     * The name a player's character carries when it was created without one, such as a character the server makes
     * for a player who joins with no save. Every player sees it over that character's head and in the party roster,
     * and the character keeps it until renamed. Plain text, localised; an empty value leaves such a character
     * nameless. Read by the save system when it writes the character and by the nameplates when a player state
     * carries no name.
     */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Players")
    FText UnnamedPlayerName;

    /** Use one punctuation mark between a visit number and a name in Party and Join. Longer marks leave less room for names. */
    UPROPERTY(config, EditAnywhere, Category = "Players")
    FText NameNumberMark;

    FText PublicName(const FText &Name, uint32 Number, bool bNamesake) const;

    /** Rule writes one controller may land per second before the rest are dropped. */
    UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Admin", meta = (ClampMin = "1"))
    int32 MaxRuleWritesPerSecond = 8;
};

/** The pure rules over the authored table. No UObject state, so every path resolves the same way. */
struct MYTHIC_API FMythicSessionRules {
    static const FMythicSessionRuleDefinition *FindDefinition(const FMythicSessionRulesConfig &Config,
                                                              const FGameplayTag &Rule) {
        for (const FMythicSessionRuleDefinition &Def : Config.Rules) {
            if (Def.Id.IsValid() && Def.Id == Rule) {
                return &Def;
            }
        }
        return nullptr;
    }

    /** A toggle snaps to 0 or 1; a non-finite value falls back to the default rather than poisoning the table. */
    static float ClampToDefinition(const FMythicSessionRuleDefinition &Def, float Value) {
        if (!FMath::IsFinite(Value)) {
            Value = Def.DefaultValue;
        }
        Value = FMath::Clamp(Value, FMath::Min(Def.MinValue, Def.MaxValue), FMath::Max(Def.MinValue, Def.MaxValue));
        if (Def.Kind == EMythicSessionRuleKind::Toggle) {
            return Value >= 0.5f ? 1.0f : 0.0f;
        }
        return Value;
    }

    /** Live value, else the authored default, else 0 so an unknown rule denies. */
    static float Resolve(const FMythicSessionRuleSet &Live, const FMythicSessionRulesConfig &Config,
                         const FGameplayTag &Rule) {
        float Value = 0.0f;
        if (Live.TryGet(Rule, Value) && FMath::IsFinite(Value)) {
            return Value;
        }
        const FMythicSessionRuleDefinition *Def = FindDefinition(Config, Rule);
        return Def ? Def->DefaultValue : 0.0f;
    }

    static bool ResolveBool(const FMythicSessionRuleSet &Live, const FMythicSessionRulesConfig &Config,
                            const FGameplayTag &Rule) {
        return Resolve(Live, Config, Rule) >= 0.5f;
    }

    /**
     * Every authored rule at its default, overridden by the saved rows that still have a definition. Unknown tags
     * are dropped and every value is clamped, so a stale or edited save can never install a rule the table lacks.
     */
    static TArray<FMythicSessionRuleValue> Merge(const FMythicSessionRulesConfig &Config,
                                                 TConstArrayView<FMythicSessionRuleValue> Saved) {
        TArray<FMythicSessionRuleValue> Out;
        Out.Reserve(Config.Rules.Num());
        for (const FMythicSessionRuleDefinition &Def : Config.Rules) {
            if (!Def.Id.IsValid()) {
                continue;
            }
            FMythicSessionRuleValue &Row = Out.AddDefaulted_GetRef();
            Row.Rule = Def.Id;
            Row.Value = ClampToDefinition(Def, Def.DefaultValue);
            for (const FMythicSessionRuleValue &SavedRow : Saved) {
                if (SavedRow.Rule == Def.Id) {
                    Row.Value = ClampToDefinition(Def, SavedRow.Value);
                    break;
                }
            }
        }
        return Out;
    }
};
