#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/Cognition/MythicErrandPlan.h"
#include "Interaction/WorldActions/MythicParticipant.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Settings/MythicDecisionSettings.h"
#include "UObject/StrongObjectPtr.h"

namespace {
/** Goods and errands that no content knows, so only the links between them can decide. */
struct FPlanStudy {
    FPlanStudy() {
        Tuning.MaxSteps = 4;
        Tuning.StepShare = 0.9f;
        Tuning.UnknownShare = 0.7f;
    }

    const UItemDefinition* MakeGoods() {
        return Goods.Emplace_GetRef(NewObject<UItemDefinition>()).Get();
    }

    int32 Add(float Worth, float Cost, TConstArrayView<const UItemDefinition*> Yields, TConstArrayView<const UItemDefinition*> Needs = {}) {
        auto& Row = Rows.AddDefaulted_GetRef();
        Row.Worth = Worth;
        Row.Cost = Cost;
        for (const auto* Item : Yields) Row.Goods.Add({Item});
        for (const auto* Item : Needs) {
            const FMythicNeededGoods Need{[Item](const FMythicCarriedStack& Stack) { return Stack.Definition == Item; }, 1};
            Row.Needs.Add(Need);
            if (!Carried.ContainsByPredicate(Need.Fits)) Row.Missing.Add(Need);
        }
        return Rows.Num() - 1;
    }

    void Carry(const UItemDefinition* Item) { Carried.Add(FMythicCarriedStack::Of(*Item)); }

    FMythicErrandPlan Plan() const { return FMythicErrandPlan(Rows, Carried, 0.2f, Tuning); }

    /** The best thing to do now, or INDEX_NONE. */
    int32 First() const {
        const auto Made = Plan();
        return Made.GetSteps().IsEmpty() ? INDEX_NONE : Made.GetSteps()[0].Index;
    }

    FMythicErrandTuning Tuning;
    TArray<TStrongObjectPtr<UItemDefinition>> Goods;
    TArray<FMythicCarriedStack> Carried;
    TArray<FMythicOpportunity> Rows;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicErrandPlanTest, "Mythic.Decision.ErrandPlan",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicErrandPlanTest::RunTest(const FString&) {
    {
        FPlanStudy Study;
        const auto* Tool = Study.MakeGoods();
        const auto* Metal = Study.MakeGoods();
        const int32 Work = Study.Add(0.9f, 0.05f, {}, {Tool});
        const int32 Forge = Study.Add(0.f, 0.05f, {Tool}, {Metal});
        const int32 Pit = Study.Add(0.f, 0.05f, {Metal});
        const auto Plan = Study.Plan();
        TestEqual(TEXT("Only the step that needs nothing can be done now"), Plan.GetSteps().Num(), 1);
        TestEqual(TEXT("And it is the start of the chain"), Study.First(), Pit);
        TestTrue(TEXT("The plan knows what it is for"), Plan.FindPurpose(Pit) == TArray<int32>{Forge, Work});
        const auto Wants = Plan.FindWants(Pit);
        TestTrue(TEXT("What each later step needs is wanted"), Wants.Num() == 2 && Wants[0].Goods.Fits(FMythicCarriedStack::Of(*Metal))
            && Wants[1].Goods.Fits(FMythicCarriedStack::Of(*Tool)) && Wants[1].Worth > Wants[0].Worth);

        const int32 Close = Study.Add(0.f, 0.05f, {Tool});
        TestEqual(TEXT("A ready tool is a shorter way"), Study.First(), Close);
        Study.Rows[Close].Cost = 0.5f;
        TestEqual(TEXT("Unless it costs more than making one"), Study.First(), Pit);
        const int32 Meal = Study.Add(0.95f, 0.f, {});
        TestEqual(TEXT("Something worth more in itself comes first"), Study.First(), Meal);
    }
    {
        FPlanStudy Study;
        const auto* Handle = Study.MakeGoods();
        const auto* Blade = Study.MakeGoods();
        Study.Add(0.9f, 0.f, {}, {Handle, Blade});
        const int32 Stick = Study.Add(0.f, 0.05f, {Handle});
        const float Alone = Study.Plan().GetUtility(Stick);
        TestEqual(TEXT("Somebody starts with the half that can be found"), Study.First(), Stick);
        Study.Tuning.UnknownShare = 0.f;
        TestEqual(TEXT("People who only finish what they start do not"), Study.First(), static_cast<int32>(INDEX_NONE));
        Study.Add(0.f, 0.3f, {Blade});
        TestEqual(TEXT("Once the other half can be had, the easy part comes first"), Study.First(), Stick);
        TestTrue(TEXT("And is worth more than before"), Study.Plan().GetUtility(Stick) > Alone);
    }
    {
        FPlanStudy Study;
        const auto* Handle = Study.MakeGoods();
        const auto* Blade = Study.MakeGoods();
        Study.Carry(Handle);
        const int32 Sword = Study.Add(0.9f, 0.f, {}, {Handle, Blade});
        TestEqual(TEXT("There is nothing to do until the other half turns up"), Study.First(), static_cast<int32>(INDEX_NONE));
        const auto Kept = Study.Plan().FindKept();
        TestTrue(TEXT("Until then the first half is kept"), Kept.ContainsByPredicate([Handle](const FMythicWant& Want) {
            return Want.Goods.Fits(FMythicCarriedStack::Of(*Handle));
        }));
        const int32 Trade = Study.Add(0.3f, 0.f, {}, {Handle});
        TestEqual(TEXT("Something small may use it while the big plan is out of reach"), Study.First(), Trade);
        const int32 Find = Study.Add(0.f, 0.f, {Blade});
        TestEqual(TEXT("But not once the plan can go on"), Study.First(), Find);
        TestTrue(TEXT("The plan is what it is for"), Study.Plan().FindPurpose(Find) == TArray<int32>{Sword});
    }
    {
        // Selling the bread to buy the same bread again would go on forever.
        FPlanStudy Study;
        const auto* Bread = Study.MakeGoods();
        const auto* Coins = Study.MakeGoods();
        Study.Carry(Bread);
        Study.Add(0.f, 0.f, {Coins}, {Bread});
        Study.Add(0.f, 0.f, {Bread}, {Coins});
        Study.Add(0.8f, 0.f, {}, {Bread, Coins});
        TestEqual(TEXT("Nobody gives away what the same plan needs"), Study.First(), static_cast<int32>(INDEX_NONE));
    }
    {
        FPlanStudy Study;
        const auto* First = Study.MakeGoods();
        const auto* Second = Study.MakeGoods();
        Study.Add(0.9f, 0.f, {First}, {Second});
        Study.Add(0.9f, 0.f, {Second}, {First});
        TestEqual(TEXT("Two things that need each other lead nowhere"), Study.First(), static_cast<int32>(INDEX_NONE));
    }
    {
        FPlanStudy Study;
        const UItemDefinition* Next = nullptr;
        for (int32 Step = 0; Step < Study.Tuning.MaxSteps + 1; ++Step) {
            const auto* Needed = Study.MakeGoods();
            Study.Add(Next ? 0.f : 1.f, 0.f, Next ? MakeConstArrayView(&Next, 1) : TConstArrayView<const UItemDefinition*>(), {Needed});
            Next = Needed;
        }
        Study.Add(0.f, 0.f, {Next});
        TestEqual(TEXT("A chain with too many steps is left alone"), Study.First(), static_cast<int32>(INDEX_NONE));
        Study.Tuning.MaxSteps += 2;
        TestNotEqual(TEXT("With more foresight it is not"), Study.First(), static_cast<int32>(INDEX_NONE));
    }
    {
        FPlanStudy Study;
        const auto* Tool = Study.MakeGoods();
        Study.Add(0.9f, 0.f, {}, {Tool});
        const int32 Unlikely = Study.Add(0.f, 0.f, {Tool});
        Study.Rows[Unlikely].Goods[0].Odds = 0.1f;
        TestEqual(TEXT("A slim chance is not worth the way"), Study.First(), static_cast<int32>(INDEX_NONE));
        const int32 Sure = Study.Add(0.f, 0.2f, {Tool});
        TestEqual(TEXT("A certain one is"), Study.First(), Sure);
    }
    return true;
}
#endif
