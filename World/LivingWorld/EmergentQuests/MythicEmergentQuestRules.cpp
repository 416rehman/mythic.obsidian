#include "World/LivingWorld/EmergentQuests/MythicEmergentQuestRules.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicEmergentQuestRules)

FString FMythicEmergentQuestRule::FindMistake() const {
    if (!Kind.IsValid()) return TEXT("has no Kind");
    if (Events.IsEmpty()) return TEXT("has no Events, so nothing leads to it");
    if (Seconds <= 0.f) return TEXT("has no time. Set Seconds above zero");
    if (Count < 1) return TEXT("asks for nothing. Set Count to one or more");
    if (Line.IsEmpty() || DoneLine.IsEmpty()) return TEXT("needs both Line and Done Line");
    for (int32 Index = 0; Index < OnDone.Num(); ++Index) {
        const auto *Change = OnDone[Index].GetPtr<FMythicWorldChange>();
        const FString Mistake = Change ? Change->FindMistake() : TEXT("is empty");
        if (!Mistake.IsEmpty()) return FString::Printf(TEXT("has a mistake in On Done %d: %s"), Index + 1, *Mistake);
    }
    return FString();
}

int32 FMythicQuestOffer::CountDone() const {
    int32 Done = 0;
    for (const auto &Helper : Helpers) Done += FMath::Max(Helper.Done, 0);
    return Done;
}

bool FMythicQuestOffer::Credit(const FMythicEntityId &Who, int32 Units) {
    const int32 Before = CountDone();
    if (Before >= Count || Units == 0) return false;
    auto *Row = Helpers.FindByPredicate([&Who](const auto &Helper) { return Helper.Who == Who; });
    if (!Row) Row = &Helpers.Add_GetRef({Who});
    Row->Done = FMath::Min(Row->Done + Units, FMath::Max(Row->Done, 0) + Count - Before);
    return CountDone() != Before;
}

int32 FMythicQuestOffer::FindShare(int32 Helper) const {
    int64 Before = 0;
    for (int32 Index = 0; Index < Helper; ++Index) Before += FMath::Max(Helpers[Index].Done, 0);
    const auto UpTo = [this, All = FMath::Max(CountDone(), 1)](int64 Work) { return static_cast<int32>(Coins * Work / All); };
    return UpTo(Before + FMath::Max(Helpers[Helper].Done, 0)) - UpTo(Before);
}

namespace MythicEmergentQuests {
    TArray<const FMythicEmergentQuestRule *, TInlineAllocator<4>> FindRules(
        const FMythicEmergentQuestTuning &Tuning, const FGameplayTag &Event, float Significance) {
        TArray<const FMythicEmergentQuestRule *, TInlineAllocator<4>> Found;
        for (const auto &Rule : Tuning.Rules) {
            if (Significance >= Rule.MinSignificance && Event.MatchesAny(Rule.Events)) Found.Add(&Rule);
        }
        return Found;
    }

    int32 FindReward(int32 Wanted, int32 Has, float Share) {
        return FMath::Clamp(FMath::FloorToInt32(static_cast<float>(FMath::Max(Has, 0)) * Share), 0, FMath::Max(Wanted, 0));
    }
}
