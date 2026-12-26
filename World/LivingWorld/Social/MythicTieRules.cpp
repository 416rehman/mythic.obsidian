#include "World/LivingWorld/Social/MythicTieRules.h"

int32 FMythicTieRule::Roll(FRandomStream& Random) const {
    int32 Count = Fewest;
    for (int32 Extra = Fewest; Extra < Most; ++Extra) Count += Random.GetFraction() < Chance;
    return Count;
}

bool FMythicTieRule::IsValid() const {
    return Fewest >= 0 && Most >= Fewest && Chance >= 0.f && Chance <= 1.f && Weakest > 0.f && Strongest >= Weakest && Strongest <= 1.f;
}

void FMythicTieRules::Validate(const FString& Owner, TArray<FString>& Errors) const {
    const auto Check = [&](const TCHAR* Name, const FMythicTieRule& Rule) {
        if (Rule.IsValid()) return;
        Errors.Add(FString::Printf(TEXT("%s on %s needs Most at least Fewest, a chance from 0 to 1 and strengths above 0 and up to 1, weakest first."),
            Name, *Owner));
    };
    Check(TEXT("Household"), Household);
    Check(TEXT("Workmates"), Workmates);
    Check(TEXT("Friends"), Friends);
    Check(TEXT("Rivals"), Rivals);
}
