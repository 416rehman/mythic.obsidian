
#include "Misc/AutomationTest.h"

#include "System/MythicAssetManager.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "GameplayTagsManager.h"

#include "Itemization/Inventory/Fragments/FragmentTypes.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicProcContentTest,
    "Mythic.Content.TriggeredProcs",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicProcContentTest::RunTest(const FString &Parameters) {
    auto &Registry = UMythicAssetManager::DefinitionRegistry();

    TArray<FAssetData> TalentAssets;
    Registry.GetAssetsByClass(UTalentDefinition::StaticClass()->GetClassPathName(), TalentAssets);
    if (!TestTrue(TEXT("the project has talent definitions to check — an empty scan would pass for the wrong reason"),
                  TalentAssets.Num() > 0)) {
        return false;
    }

    const UGameplayTagsManager &Tags = UGameplayTagsManager::Get();
    int32 ProcTalents = 0;

    for (const FAssetData &Asset : TalentAssets) {
        UTalentDefinition *Talent = Cast<UTalentDefinition>(Asset.GetAsset());
        if (!TestNotNull(*Asset.AssetName.ToString(), Talent)) continue;
        ++ProcTalents;

        const FString Name = Asset.AssetName.ToString();
        if (!TestTrue(*FString::Printf(TEXT("%s has at least one trigger clause"), *Name), Talent->Triggers.Num() > 0)) {
            continue;
        }

        for (int32 Index = 0; Index < Talent->Triggers.Num(); ++Index) {
            const FMythicTriggerSpec &Spec = Talent->Triggers[Index];
            const FString Where = FString::Printf(TEXT("%s clause %d"), *Name, Index);
            TestTrue(*FString::Printf(TEXT("%s can apply a status to players and Mass NPCs"), *Where),
                     Spec.CanApplyToMass());

            // An unregistered tag still passes IsValid() in the editor, so ask the manager.
            TestTrue(*FString::Printf(TEXT("%s trigger event is a registered tag"), *Where),
                     Tags.RequestGameplayTag(Spec.TriggerEvent.GetTagName(), false).IsValid());
            if (Spec.StatusToApply.IsValid()) {
                TestTrue(*FString::Printf(TEXT("%s status is a registered tag"), *Where),
                         Tags.RequestGameplayTag(Spec.StatusToApply.GetTagName(), false).IsValid());
            }

            // A missing roll would silently use the rule's default.
            for (const TPair<FGameplayTag, const TCHAR *> &Param : {
                     TPair<FGameplayTag, const TCHAR *>(Spec.ChanceParameter, TEXT("chance")),
                     TPair<FGameplayTag, const TCHAR *>(Spec.MagnitudeParameter, TEXT("magnitude")),
                     TPair<FGameplayTag, const TCHAR *>(Spec.DurationParameter, TEXT("duration")),
                     TPair<FGameplayTag, const TCHAR *>(Spec.RadiusParameter, TEXT("radius"))}) {
                if (Param.Key.IsValid()) {
                    TestTrue(*FString::Printf(TEXT("%s %s parameter is rolled by the talent"), *Where, Param.Value),
                             Talent->AbilityDef.ParameterRolls.Contains(Param.Key));
                }
            }

            // A world gate outside Environment.* can never open: the world container holds only weather, time
            // and season, so the clause would be authored and permanently inert.
            if (Spec.Condition.RequiredWorldTag.IsValid()) {
                TestTrue(*FString::Printf(TEXT("%s world gate is a registered tag"), *Where),
                         Tags.RequestGameplayTag(Spec.Condition.RequiredWorldTag.GetTagName(), false).IsValid());
                TestTrue(*FString::Printf(TEXT("%s world gate is an Environment tag"), *Where),
                         Spec.Condition.RequiredWorldTag.ToString().StartsWith(TEXT("Environment.")));
            }

            if (Spec.Condition.RequiredEventTag.IsValid()) {
                TestTrue(*FString::Printf(TEXT("%s event gate is a registered tag"), *Where),
                         Tags.RequestGameplayTag(Spec.Condition.RequiredEventTag.GetTagName(), false).IsValid());
            }

            TestTrue(*FString::Printf(TEXT("%s has a valid recipient count"), *Where), Spec.MaxTargets >= 0);

            TestTrue(*FString::Printf(TEXT("%s source health window is not inverted"), *Where),
                     Spec.Condition.SourceHealthMin <= Spec.Condition.SourceHealthMax);
            TestTrue(*FString::Printf(TEXT("%s target health window is not inverted"), *Where),
                     Spec.Condition.TargetHealthMin <= Spec.Condition.TargetHealthMax);

            TestTrue(*FString::Printf(TEXT("%s fallback chance is a probability"), *Where),
                     Spec.Chance >= 0.0f && Spec.Chance <= 1.0f);
            TestTrue(*FString::Printf(TEXT("%s internal cooldown is not negative"), *Where), Spec.InternalCooldown >= 0.0f);
        }
    }

    TestTrue(TEXT("at least one talent is wired to a trigger proc"), ProcTalents > 0);
    return true;
}
