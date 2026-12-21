#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "GameplayTagsManager.h"
#include "Itemization/Inventory/Fragments/ActionableItemFragment.h"
#include "Itemization/Inventory/Fragments/Actionable/ConsumableEffectFragment.h"
#include "Tests/GAS/MythicGA_RuneTestTypes.h"
#include <limits>
#if UE_WITH_IRIS
#include "Iris/ReplicationState/ReplicationStateDescriptorBuilder.h"
#include "Iris/ReplicationState/ReplicationStateDescriptor.h"
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicConsumableEffectWireTest, "Mythic.Controls.ConsumableEffectWire",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicConsumableEffectWireTest::RunTest(const FString &) {
    auto *Type = UConsumableEffectFragment::StaticClass();
    const auto *Definition = FindFProperty<FStructProperty>(Type, GET_MEMBER_NAME_CHECKED(UConsumableEffectFragment, ConsumableEffectConfig));
    if (!TestNotNull(TEXT("the editor exposes the shared definition"), Definition)) return false;
    TestFalse(TEXT("effect classes, levels and descriptions stay on the definition"),
        Definition->HasAnyPropertyFlags(CPF_Net | CPF_SaveGame));
    const auto *Batch = FindFProperty<FArrayProperty>(Type, TEXT("Rolls"));
    if (!TestNotNull(TEXT("the physical stack carries batch values"), Batch)) return false;
    TestTrue(TEXT("save and replication preserve rolls"), Batch->HasAllPropertyFlags(CPF_Net | CPF_SaveGame));
    TestFalse(TEXT("no ability component or input grant is part of an effect item"),
        Type->IsChildOf(UActionableItemFragment::StaticClass()));

#if UE_WITH_IRIS
    using namespace UE::Net;
    FReplicationStateDescriptorBuilder::FResult States;
    FReplicationStateDescriptorBuilder::FParameters Parameters;
    // The inherited item pointer requires a live Iris connection. This check covers the fragment's own fields.
    Parameters.IncludeSuper = false;
    FReplicationStateDescriptorBuilder::CreateDescriptorsForClass(States, Type, Parameters);
    bool bFound = false;
    for (const auto &State : States) {
        if (!State->MemberProperties) continue;
        for (uint16 Index = 0; Index < State->MemberCount; ++Index) {
            const FProperty *Field = State->MemberProperties[Index];
            if (!Field || Field->GetOwnerClass() != Type) continue;
            TestTrue(TEXT("Iris only sends batch values for effect items"), Field == Batch);
            bFound |= Field == Batch;
        }
    }
    TestTrue(TEXT("the roll array has an Iris descriptor"), bFound);
#endif

    FConsumableEffectConfig Config;
    TestFalse(TEXT("empty effect lists are not usable"), Config.IsValid());
    FGameplayTagContainer Tags;
    UGameplayTagsManager::Get().RequestAllGameplayTags(Tags, true);
    auto &Entry = Config.Effects.AddDefaulted_GetRef();
    Entry.GameplayEffectClass = UMythicRuneTestHealMetaEffect::StaticClass();
    for (const auto &Tag : Tags) {
        Entry.SetByCallerMagnitudes.Add(Tag, 1.f);
        if (Entry.SetByCallerMagnitudes.Num() > 64) break;
    }
    if (!TestTrue(TEXT("the authored map exceeds the old transfer limit"), Entry.SetByCallerMagnitudes.Num() > 64)) return false;
    const FConsumableEffectEntry First = Entry;
    while (Config.Effects.Num() <= 32) Config.Effects.Add(First);
    TestTrue(TEXT("the authored definition sets the number of effects and values"), Config.IsValid());
    Config.Effects.Last().EffectLevel = 0.f;
    TestFalse(TEXT("an invalid final effect still rejects the definition"), Config.IsValid());
    Config.Effects.Last().EffectLevel = 1.f;
    Config.Effects.Last().SetByCallerMagnitudes.Add(Tags.First(), std::numeric_limits<float>::quiet_NaN());
    TestFalse(TEXT("non-finite amounts remain invalid"), Config.IsValid());
    return true;
}
#endif
