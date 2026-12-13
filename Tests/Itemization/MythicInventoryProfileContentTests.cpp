#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Algo/Reverse.h"
#include "Itemization/Inventory/InventoryProfile.h"
#include "Misc/CommandLine.h"
#include "Subsystem/SaveSystem/Character/SavedInventory.h"
#include "Misc/DataValidation.h"
#include "UObject/UObjectGlobals.h"

namespace {
TArray<int32> MatchSlotsBySearch(const TArray<FSoftObjectPath> &Saved, const TArray<FSoftObjectPath> &Live) {
    TArray<int32> Matches;
    Matches.Init(INDEX_NONE, Saved.Num());
    TBitArray<> Used(false, Live.Num());
    for (int32 I = 0; I < Saved.Num(); ++I) {
        if (Live.IsValidIndex(I) && Saved[I] == Live[I]) {
            Matches[I] = I;
            Used[I] = true;
        }
    }
    for (int32 I = 0; I < Saved.Num(); ++I) {
        if (Matches[I] != INDEX_NONE) continue;
        for (int32 J = 0; J < Live.Num(); ++J) {
            if (!Used[J] && Saved[I] == Live[J]) {
                Matches[I] = J;
                Used[J] = true;
                break;
            }
        }
    }
    return Matches;
}

bool CheckProfileRestore(FAutomationTestBase &Test, const UInventoryProfile &Profile) {
    TArray<FSoftObjectPath> Live;
    for (const auto &Pair : Profile.SlotGroups) {
        for (const auto &Entry : Pair.Value.Slots) {
            if (!Test.TestNotNull(TEXT("the shipped profile binds every slot"), Entry.SlotDefinition.Get())) return false;
            const FSoftObjectPath Path(Entry.SlotDefinition.Get());
            for (int32 I = 0; I < Entry.Count; ++I) Live.Add(Path);
        }
    }
    if (!Test.TestFalse(TEXT("there are slots to restore"), Live.IsEmpty())) return false;
    int32 Passes = 0;
    FParse::Value(FCommandLine::Get(), TEXT("MythicRestorePasses="), Passes);
    TArray<FSoftObjectPath> Saved = Live;
    for (const bool bReverse : {false, true}) {
        if (bReverse) Algo::Reverse(Saved);
        const auto Expected = MatchSlotsBySearch(Saved, Live);
        const auto Resolve = [&] { return FSerializedInventoryData::ComputeSlotRestoreMapping(Saved, Live); };
        if (!Test.TestTrue(TEXT("exact slots take precedence, then duplicate slots in order"), Resolve() == Expected)) return false;
        if (Passes <= 0) continue;
        TArray<double> Search;
        TArray<double> Indexed;
        Search.Reserve(Passes);
        Indexed.Reserve(Passes);
        for (int32 Pass = 0; Pass < Passes; ++Pass) {
            const bool bSearchFirst = (Pass & 1) == 0;
            for (const bool bIndexed : {!bSearchFirst, bSearchFirst}) {
                const double Start = FPlatformTime::Seconds();
                const auto Mapping = bIndexed ? Resolve() : MatchSlotsBySearch(Saved, Live);
                const double Duration = FPlatformTime::Seconds() - Start;
                (bIndexed ? Indexed : Search).Add(Duration * 1.e6);
                if (Mapping != Expected) return false;
            }
        }
        Search.Sort();
        Indexed.Sort();
        const int32 P50 = Passes / 2;
        const int32 P95 = FMath::FloorToInt((Passes - 1) * .95);
        Test.AddInfo(FString::Printf(TEXT("Profile restore slots=%d reversed=%d passes=%d search_us_p50=%.3f search_us_p95=%.3f ")
                                     TEXT("indexed_us_p50=%.3f indexed_us_p95=%.3f"),
                                     Live.Num(), bReverse, Passes, Search[P50], Search[P95], Indexed[P50], Indexed[P95]));
    }
    return true;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicPlayerLoadoutDomainContentTest,
    "Mythic.Itemization.Inventory.PlayerLoadoutDomains",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicPlayerLoadoutDomainContentTest::RunTest(const FString & /*Parameters*/) {
    const UInventoryProfile *Profile = LoadObject<UInventoryProfile>(
        nullptr,
        TEXT("/Game/Mythic/Itemization/Profiles/Player/DA_InvProfile_Player.DA_InvProfile_Player"));
    if (!TestNotNull(TEXT("the shipped player inventory profile loads"), Profile)) {
        return false;
    }

    if (!CheckProfileRestore(*this, *Profile)) return false;

    // Weapon and Tools sit here beside armor: a tool in its slot is passive gear that is never wielded, so the
    // whole loadout shares the one gear domain.
    const TSet<FName> ExpectedLoadoutGroups = {
        TEXT("Inventory.Group.Equipment.Armor"),
        TEXT("Inventory.Group.Equipment.Accessories"),
        TEXT("Inventory.Group.Equipment.QuickPouch"),
        TEXT("Inventory.Group.Equipment.Weapon"),
        TEXT("Inventory.Group.Equipment.Tools"),
    };

    int32 EquipmentGroupsSeen = 0;
    int32 CarriedGroupsSeen = 0;
    for (const TPair<FGameplayTag, FInventorySlotGroup> &Pair : Profile->SlotGroups) {
        const FName GroupName = Pair.Key.GetTagName();
        if (ExpectedLoadoutGroups.Contains(GroupName)) {
            ++EquipmentGroupsSeen;
            TestEqual(*FString::Printf(TEXT("%s declares the Equipment domain"), *GroupName.ToString()),
                      static_cast<int32>(Pair.Value.SlotDomain),
                      static_cast<int32>(EMythicInventorySlotDomain::Equipment));
            const bool bExpectedEffects=GroupName!=FName(TEXT("Inventory.Group.Equipment.QuickPouch"));
            TestEqual(*FString::Printf(TEXT("%s has the shipped worn-effect policy"),*GroupName.ToString()),
                      Pair.Value.bAppliesEquipmentEffects,bExpectedEffects);
            continue;
        }
        ++CarriedGroupsSeen;
        TestEqual(*FString::Printf(TEXT("%s is carried storage"), *GroupName.ToString()),
                  static_cast<int32>(Pair.Value.SlotDomain),
                  static_cast<int32>(EMythicInventorySlotDomain::Carried));
    }

    // Without this the loop above passes vacuously on a profile that lost its equipment groups entirely.
    TestEqual(TEXT("every expected loadout group is present in the shipped profile"),
              EquipmentGroupsSeen, ExpectedLoadoutGroups.Num());
    TestTrue(TEXT("the profile also carries ordinary inventory groups"), CarriedGroupsSeen > 0);

    FDataValidationContext ValidationContext;
    TestEqual(TEXT("the shipped player profile passes its own authoring rules"),
              Profile->IsDataValid(ValidationContext), EDataValidationResult::Valid);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicInventoryProfileValidationTest,
    "Mythic.Itemization.Inventory.EquipmentGroupDomainValidation",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicInventoryProfileValidationTest::RunTest(const FString & /*Parameters*/) {
    UInventoryProfile *Profile = NewObject<UInventoryProfile>(GetTransientPackage());
    if (!TestNotNull(TEXT("a profile fixture constructs"), Profile)) {
        return false;
    }

    FInventorySlotGroup Group;
    FInventoryProfileEntry Entry;
    Entry.SlotDefinition = NewObject<UInventorySlotDefinition>(Profile);
    Entry.Count = 1;
    Group.Slots.Add(Entry);
    Group.SlotDomain = EMythicInventorySlotDomain::Carried;

    const FGameplayTag EquipmentGroup =
        FGameplayTag::RequestGameplayTag(TEXT("Inventory.Group.Equipment.Armor"));
    if (!TestTrue(TEXT("the canonical equipment group tag is registered"), EquipmentGroup.IsValid())) {
        return false;
    }
    Profile->SlotGroups.Add(EquipmentGroup, Group);

    {
        FDataValidationContext Context;
        TestEqual(TEXT("an equipment group left on the Carried default is rejected"),
                  Profile->IsDataValid(Context), EDataValidationResult::Invalid);
        bool bNamedTheDomain = false;
        for (const FDataValidationContext::FIssue &Issue : Context.GetIssues()) {
            bNamedTheDomain |= Issue.Message.ToString().Contains(TEXT("Carried domain"));
        }
        TestTrue(TEXT("the rejection explains which domain is missing"), bNamedTheDomain);
    }

    Profile->SlotGroups[EquipmentGroup].SlotDomain = EMythicInventorySlotDomain::Equipment;
    {
        FDataValidationContext Context;
        TestEqual(TEXT("declaring the Equipment domain satisfies the rule"),
                  Profile->IsDataValid(Context), EDataValidationResult::Valid);
    }

    return true;
}

#endif
