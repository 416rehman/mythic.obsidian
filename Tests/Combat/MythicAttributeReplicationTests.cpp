
#include "AttributeSet.h"
#include "Misc/AutomationTest.h"
#include "Net/UnrealNetwork.h"
#include "UObject/UObjectIterator.h"

#include "GAS/AttributeSets/MythicAttributeSet.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicAttributeReplicationIndexTest,
    "Mythic.Combat.AttributeReplicationIndices",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

/**
 * Reading an attribute set's lifetime props must give one entry per replicated attribute, on a class nothing has
 * replicated yet.
 *
 * RegisterReplicatedLifetimeProperty matches an already-registered entry by FProperty::RepIndex alone, and
 * RepIndex starts at 0 for every property until UClass::SetUpRuntimeReplicationData assigns it - which the engine
 * does lazily, only off the replication path. A caller that reads lifetime props without going near that path
 * therefore sees one class-wide index of 0: the set folds into a single entry when its conditions agree, and
 * asserts inside FLifetimeProperty::operator== when they do not. The Gameplay Debugger is such a caller (#148).
 *
 * This test deliberately does not force the setup itself. That is the whole point - it fails if the setup call in
 * UWorldTierAttributes::GetLifetimeReplicatedProps is ever removed.
 */
bool FMythicAttributeReplicationIndexTest::RunTest(const FString &Parameters) {
    TArray<UClass *> SetClasses;
    for (TObjectIterator<UClass> It; It; ++It) {
        UClass *Class = *It;
        if (Class->IsChildOf(UMythicAttributeSet::StaticClass()) && !Class->HasAnyClassFlags(CLASS_Abstract)) {
            SetClasses.Add(Class);
        }
    }
    SetClasses.Sort([](const UClass &A, const UClass &B) { return A.GetName() < B.GetName(); });

    if (!TestTrue(TEXT("the sweep found attribute sets to check"), SetClasses.Num() > 3)) {
        return false;
    }

    int32 LazyOnEntry = 0;
    int32 Checked = 0;
    for (UClass *Class : SetClasses) {
        LazyOnEntry += Class->HasAnyClassFlags(CLASS_ReplicationDataIsSetUp) ? 0 : 1;

        TArray<FLifetimeProperty> LifetimeProps;
        Class->GetDefaultObject()->GetLifetimeReplicatedProps(LifetimeProps);

        TArray<uint16> Indices;
        for (TFieldIterator<FProperty> Prop(Class); Prop; ++Prop) {
            if (Prop->HasAnyPropertyFlags(CPF_Net)) {
                // A fixed array has one reflected field but one lifetime entry per element.
                for (int32 Element = 0; Element < Prop->ArrayDim; ++Element) {
                    Indices.Add(Prop->RepIndex + Element);
                }
            }
        }
        if (Indices.Num() == 0) {
            continue;
        }
        ++Checked;

        TSet<uint16> Missing(Indices);
        TestEqual(*FString::Printf(TEXT("%s assigns unique replication indices"), *Class->GetName()),
                  Missing.Num(), Indices.Num());
        for (const FLifetimeProperty &Entry : LifetimeProps) {
            TestEqual(*FString::Printf(TEXT("%s registers index %u exactly once"), *Class->GetName(), Entry.RepIndex),
                      Missing.Remove(Entry.RepIndex), 1);
        }
        TestTrue(*FString::Printf(TEXT("%s registers every replicated element"), *Class->GetName()), Missing.IsEmpty());
    }

    // A sweep that checked nothing would report the same clean bill of health as one that checked everything.
    TestTrue(TEXT("the sweep found sets with replicated attributes"), Checked > 0);
    AddInfo(FString::Printf(TEXT("%d attribute set classes, %d with replicated attributes; %d had no replication data set up on entry"),
                            SetClasses.Num(), Checked, LazyOnEntry));

    return true;
}
