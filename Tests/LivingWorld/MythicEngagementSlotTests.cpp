#if WITH_DEV_AUTOMATION_TESTS

#include "AI/Cognition/MythicEngagement.h"
#include "Misc/AutomationTest.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicEngagementSlotTest, "Mythic.Decision.EngagementSlots",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicEngagementSlotTest::RunTest(const FString &) {
    constexpr EMythicStrikeRole Roles[] = {EMythicStrikeRole::Melee, EMythicStrikeRole::Flank, EMythicStrikeRole::Ranged};
    const auto &Policy = *GetDefault<UMythicDecisionSettings>();
    if (!TestTrue(TEXT("The shipped reach facet is registered"), Policy.RangedReach.IsValid())) return false;
    auto *Registry = NewObject<UMythicPersistentNPCRegistry>();
    const auto Allocate = [Registry] {
        return Registry->AllocateEntityIdentity(Registry->AllocateNameSeedSerial(),
            EMythicEntityIdentityProvenance::SettlementPopulation);
    };

    const auto Target = Allocate();
    const auto Next = Allocate();
    TArray<FMythicEntityId> Attackers;
    for (int32 Index = 0; Index < 100; ++Index) Attackers.Add(Allocate());
    for (const bool bPlayer : {true, false}) {
        const auto &Limits = Policy.SlotsFor({}, bPlayer);
        if (!TestTrue(TEXT("Shipped targets support all three attack roles"),
                Limits.Melee > 0 && Limits.Flank > 0 && Limits.Ranged > 0)) return false;
        FMythicEngagementSlots Slots;
        TSet<EMythicEngagementAction> Support;
        TArray<FMythicEntityId> Front;
        int32 Ranged = 0;
        int32 Flank = 0;
        for (int32 Index = 0; Index < Attackers.Num(); ++Index) {
            const auto &Attacker = Attackers[Index];
            const auto Role = Roles[Index % UE_ARRAY_COUNT(Roles)];
            const auto Action = Slots.Request(Attacker, Target, Role, Limits);
            TestTrue(TEXT("Repeating the same request preserves the role or seeded response"),
                Slots.Request(Attacker, Target, Role, Limits) == Action);
            if (Action != EMythicEngagementAction::Strike) {
                TestFalse(TEXT("Supporters cannot strike"), Slots.Holds(Attacker));
                Support.Add(Action);
            } else {
                TestTrue(TEXT("Strike belongs to exactly this target"), Slots.Holds(Attacker, Target));
                if (Role == EMythicStrikeRole::Melee) Front.Add(Attacker);
                else if (Role == EMythicStrikeRole::Flank) ++Flank;
                else ++Ranged;
            }
        }
        if (!TestEqual(TEXT("Frontal cap"), Front.Num(), Limits.Melee)
            || !TestEqual(TEXT("Flank cap"), Flank, Limits.Flank)
            || !TestEqual(TEXT("Ranged cap"), Ranged, Limits.Ranged)) return false;
        TestTrue(TEXT("Overflow includes circling, threatening and waiting"),
            Support.Contains(EMythicEngagementAction::Circle) && Support.Contains(EMythicEngagementAction::Threaten)
            && Support.Contains(EMythicEngagementAction::Wait));
        TestTrue(TEXT("A melee reservation cannot bypass a full ranged role"),
            Slots.Request(Front[0], Target, EMythicStrikeRole::Ranged, Limits) != EMythicEngagementAction::Strike
            && !Slots.Holds(Front[0]));
        TestTrue(TEXT("The original role is immediately reusable"),
            Slots.Request(Front[0], Target, EMythicStrikeRole::Melee, Limits) == EMythicEngagementAction::Strike);
        Slots.Request(Front[0], Next, EMythicStrikeRole::Melee, Limits);
        TestTrue(TEXT("Changing target transfers one reservation"),
            Slots.Holds(Front[0], Next) && !Slots.Holds(Front[0], Target));
        const auto Replacement = Allocate();
        TestTrue(TEXT("The released slot is immediately reusable"),
            Slots.Request(Replacement, Target, EMythicStrikeRole::Melee, Limits) == EMythicEngagementAction::Strike);
        const auto SupportAction = Slots.Request(Replacement, Target, EMythicStrikeRole::Melee, Limits, false);
        TestTrue(TEXT("Losing a place before the swing releases the reservation and keeps the same support action"),
            SupportAction != EMythicEngagementAction::Strike && !Slots.Holds(Replacement)
            && Slots.Request(Replacement, Target, EMythicStrikeRole::Melee, Limits, false) == SupportAction);
        TestTrue(TEXT("A freed place admits the attacker again"),
            Slots.Request(Replacement, Target, EMythicStrikeRole::Melee, Limits) == EMythicEngagementAction::Strike);
        Slots.Release(Replacement);
        Slots.Release(Replacement);
        Slots.Retire(Target);
        TestTrue(TEXT("Retiring one target leaves the other fight intact"), Slots.Holds(Front[0], Next));
        Slots.Retire(Front[0]);
        for (const auto &Id : Attackers) TestFalse(TEXT("No stale strike after retirement"), Slots.Holds(Id));
    }
    return true;
}

#endif
