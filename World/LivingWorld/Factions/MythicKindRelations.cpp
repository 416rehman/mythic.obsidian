#include "World/LivingWorld/Factions/MythicKindRelations.h"

#include "GameplayTagsManager.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"

namespace {
bool IsKindWeight(float Value) {
    return FMath::IsFinite(Value) && Value >= 0.f && Value <= 1.f;
}
}

void FMythicKindRelations::Compile(const TMap<FGameplayTag, uint8>& Sources, FGameplayTag RoleKind,
    TConstArrayView<FMythicKindRule> Rules, TArray<FString>& Errors) {
    *this = {};
    const int32 InitialErrors = Errors.Num();
    if (!RoleKind.MatchesTag(TAG_NPC_KIND) || RoleKind == TAG_NPC_KIND) {
        Errors.Add(TEXT("Mythic Identity needs a specific kind for players and role spawns."));
        return;
    }
    if (Sources.Num() > static_cast<int32>(UE_ARRAY_COUNT(BySource))) {
        Errors.Add(TEXT("More NPC kinds than available spawn keys."));
        return;
    }
    Sources.GenerateKeyArray(Tags);
    Tags.AddUnique(RoleKind);
    Tags.Sort([](FGameplayTag A, FGameplayTag B) { return A.GetTagName().LexicalLess(B.GetTagName()); });

    FGameplayTagContainer Available;
    for (int32 Index = 0; Index < Tags.Num(); ++Index) {
        const FGameplayTag Tag = Tags[Index];
        if (!Tag.MatchesTag(TAG_NPC_KIND) || Tag == TAG_NPC_KIND) {
            Errors.Add(FString::Printf(TEXT("Invalid kind key %s."), *Tag.ToString()));
            continue;
        }
        FMythicKindId Id;
        Id.Index = static_cast<uint16>(Index);
        ByTag.Add(Tag, Id);
        Available.AddTag(Tag);
        if (const uint8* Source = Sources.Find(Tag)) {
            if (BySource[*Source].IsValid()) {
                Errors.Add(FString::Printf(TEXT("Duplicate kind key %d."), *Source));
            }
            BySource[*Source] = Id;
        }
    }
    const auto Registered = UGameplayTagsManager::Get().RequestGameplayTagChildren(TAG_NPC_KIND);
    for (const FGameplayTag Tag : Registered) {
        if (!Available.HasTag(Tag)) Errors.Add(FString::Printf(TEXT("Registered kind %s has no spawn source."), *Tag.ToString()));
    }

    TArray<int32> Priorities;
    Priorities.Reserve(Rules.Num());
    for (const FMythicKindRule& Row : Rules) {
        const auto& Weights = Row.Stance;
        if (!Available.HasTag(Row.Observer) || !Row.Observer.MatchesTag(TAG_NPC_KIND)
            || !Available.HasTag(Row.Target) || !Row.Target.MatchesTag(TAG_NPC_KIND)
            || !IsKindWeight(Weights.Predation) || !IsKindWeight(Weights.Threat)
            || !IsKindWeight(Weights.Competition) || !IsKindWeight(Weights.Affinity)) {
            Errors.Add(FString::Printf(TEXT("Invalid kind selectors or weights for %s to %s."),
                *Row.Observer.ToString(), *Row.Target.ToString()));
        }
        Priorities.Add(Row.Observer.MatchesTagDepth(Row.Observer) + Row.Target.MatchesTagDepth(Row.Target));
    }
    if (Errors.Num() != InitialErrors) {
        *this = {};
        return;
    }

    TBitArray<> Winners(false, Rules.Num());
    Entries.Reserve(Tags.Num() * Tags.Num());
#if WITH_EDITOR
    MatchedRules.Reserve(Tags.Num() * Tags.Num());
#endif
    Hunters.SetNumZeroed(Tags.Num());
    for (int32 Index = 0; Index < Tags.Num(); ++Index) {
        const FGameplayTag Observer = Tags[Index];
        for (FGameplayTag Target : Tags) {
            int32 Best = INDEX_NONE;
            bool bAmbiguous = false;
            for (int32 Rule = 0; Rule < Rules.Num(); ++Rule) {
                if (Best != INDEX_NONE && Priorities[Rule] < Priorities[Best]) continue;
                if (!Observer.MatchesTag(Rules[Rule].Observer) || !Target.MatchesTag(Rules[Rule].Target)) continue;
                bAmbiguous = Best != INDEX_NONE && Priorities[Rule] == Priorities[Best];
                Best = Rule;
            }
#if WITH_EDITOR
            MatchedRules.Add(bAmbiguous ? INDEX_NONE : Best);
#endif
            if (Best == INDEX_NONE || bAmbiguous) {
                Errors.Add(FString::Printf(TEXT("%s kind relation for %s to %s."),
                    bAmbiguous ? TEXT("Equally specific") : TEXT("Missing"), *Observer.ToString(), *Target.ToString()));
                Entries.AddDefaulted();
                continue;
            }
            ++Matched;
            Winners[Best] = true;
            Entries.Add(Rules[Best].Stance);
            if (Rules[Best].Stance.Predation > 0.f) Hunters[Index] = true;
        }
    }
    for (int32 Rule = 0; Rule < Rules.Num(); ++Rule) {
        if (Winners[Rule]) {
            ++Used;
        } else {
            Errors.Add(FString::Printf(TEXT("No pair uses %s to %s. Check for duplicate or shadowed rules."),
                *Rules[Rule].Observer.ToString(), *Rules[Rule].Target.ToString()));
        }
    }
}

FMythicStance FMythicKindRelations::Resolve(FMythicKindId Observer, FMythicKindId Target, FMythicRegard Regard) const {
    FMythicStance Result;
    auto& Weights = Result.Weights;
    Weights = Get(Observer, Target);
    const float Bond = Regard.bPack ? Weights.Affinity : 0.f;
    const float Standing = FMath::Clamp(Bond + Regard.Faction + Regard.Memory, -1.f, 1.f);
    const float Trust = FMath::Max(0.f, Standing);
    Result.Grievance = Standing < 0.f ? -Standing : 0.f;
    const float Instinct = FMath::Max(Bond, FMath::Max3(Weights.Predation, Weights.Threat, Weights.Competition));
    const float Memory = FMath::Abs(Regard.Memory);
    const float Faction = FMath::Abs(Regard.Faction);
    if (Memory > 0.f && Memory >= FMath::Max(Instinct, Faction)) {
        Result.Layer = EMythicStanceLayer::Memory;
    } else if (Faction > 0.f && Faction >= Instinct) {
        Result.Layer = EMythicStanceLayer::Faction;
    }
    Weights.Predation *= 1.f - Trust;
    Weights.Competition *= 1.f - Trust;
    Weights.Threat *= 1.f - Trust;
    return Result;
}
