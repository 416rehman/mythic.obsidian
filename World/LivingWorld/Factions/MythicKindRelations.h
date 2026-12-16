#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "MythicKindRelations.generated.h"

USTRUCT()
struct MYTHIC_API FMythicKindStance {
    GENERATED_BODY()

    /** Food value from zero to one. Raise to make hungry NPCs pursue this kind or lower to favor other prey. */
    UPROPERTY(EditAnywhere, Category = "Relations", meta = (ClampMin = "0", ClampMax = "1"))
    float Predation = 0.f;

    /** Perceived danger from zero to one. Raise to spread greater alarm or lower to let NPCs approach. */
    UPROPERTY(EditAnywhere, Category = "Relations", meta = (ClampMin = "0", ClampMax = "1"))
    float Threat = 0.f;

    /** Rivalry for space or food from zero to one. Raise to encourage contests near home or lower to tolerate neighbors. */
    UPROPERTY(EditAnywhere, Category = "Relations", meta = (ClampMin = "0", ClampMax = "1"))
    float Competition = 0.f;

    /** Bond within a group from zero to one. Raise to share more alarm and support or lower to make members act independently. */
    UPROPERTY(EditAnywhere, Category = "Relations", meta = (ClampMin = "0", ClampMax = "1"))
    float Affinity = 0.f;
};

enum class EMythicStanceLayer : uint8 { Kind, Faction, Memory };

struct FMythicRegard {
    float Faction = 0.f;
    float Memory = 0.f;
    bool bPack = false;
};

struct FMythicStance {
    FMythicKindStance Weights;
    float Grievance = 0.f;
    EMythicStanceLayer Layer = EMythicStanceLayer::Kind;
};

USTRUCT()
struct MYTHIC_API FMythicKindRule {
    GENERATED_BODY()

    /** Kind judging the encounter. Use its parent to cover more observers or its exact tag to narrow this rule. */
    UPROPERTY(EditAnywhere, Category = "Relations", meta = (Categories = "Npc.Kind"))
    FGameplayTag Observer;

    /** Kind being judged. Use its parent to cover more targets or its exact tag for a more specific match. Reversing the pair needs a separate rule. */
    UPROPERTY(EditAnywhere, Category = "Relations", meta = (Categories = "Npc.Kind"))
    FGameplayTag Target;

    /** Weights read by Decision and Mass. The most specific row replaces all four values together. */
    UPROPERTY(EditAnywhere, Category = "Relations", meta = (ShowOnlyInnerProperties))
    FMythicKindStance Stance;
};

// These indices belong to a single compiled catalog. Saves and authored references always use the tag.
struct MYTHIC_API FMythicKindId {
    bool IsValid() const { return Index != MAX_uint16; }
    bool operator==(const FMythicKindId&) const = default;

private:
    friend struct FMythicKindRelations;
    uint16 Index = MAX_uint16;
};

struct MYTHIC_API FMythicKindRelations {
    void Compile(const TMap<FGameplayTag, uint8>& Sources, FGameplayTag RoleKind, TConstArrayView<FMythicKindRule> Rules,
                 TArray<FString>& Errors);

    FMythicKindId Find(FGameplayTag Tag) const { return ByTag.FindRef(Tag); }
    FMythicKindId FromSource(uint8 Key) const { return BySource[Key]; }
    int32 NumKinds() const { return Tags.Num(); }
    int32 NumPairs() const { return Entries.Num(); }
    int32 ResolvedPairs() const { return Matched; }
    int32 UsedRules() const { return Used; }
    TConstArrayView<FGameplayTag> GetTags() const { return Tags; }
    FGameplayTag TagFor(FMythicKindId Id) const { return Tags.IsValidIndex(Id.Index) ? Tags[Id.Index] : FGameplayTag(); }

#if WITH_EDITOR
    int32 WinningRule(FMythicKindId Observer, FMythicKindId Target) const {
        if (!Tags.IsValidIndex(Observer.Index) || !Tags.IsValidIndex(Target.Index)) return INDEX_NONE;
        const int32 Index = Observer.Index * Tags.Num() + Target.Index;
        return MatchedRules.IsValidIndex(Index) ? MatchedRules[Index] : INDEX_NONE;
    }
#endif

    FMythicStance Resolve(FMythicKindId Observer, FMythicKindId Target, FMythicRegard Regard) const;
    bool HuntsSource(uint8 Key) const { return Hunts(FromSource(Key)); }
    bool Hunts(FMythicKindId Kind) const { return Hunters.IsValidIndex(Kind.Index) && Hunters[Kind.Index]; }
    FMythicKindStance Get(FMythicKindId Observer, FMythicKindId Target) const {
        return Tags.IsValidIndex(Observer.Index) && Tags.IsValidIndex(Target.Index)
            ? Entries[Observer.Index * Tags.Num() + Target.Index] : FMythicKindStance{};
    }

private:
#if WITH_EDITOR
    TArray<int32> MatchedRules;
#endif
    TArray<FGameplayTag> Tags;
    TArray<FMythicKindStance> Entries;
    TArray<uint8> Hunters;
    TMap<FGameplayTag, FMythicKindId> ByTag;
    FMythicKindId BySource[MAX_uint8 + 1];
    int32 Matched = 0;
    int32 Used = 0;
};
