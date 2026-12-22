
#include "Misc/AutomationTest.h"

#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GameplayEffect.h"
#include "Camera/CameraShakeBase.h"
#include "GameFramework/ForceFeedbackEffect.h"
#include "NiagaraSystem.h"
#include "Sound/SoundBase.h"
#include "GameplayEffectComponents/TargetTagsGameplayEffectComponent.h"
#include "GameplayTagsManager.h"
#include "Misc/DataValidation.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicValuesSettings.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Itemization/Affixes/MythicAffixDefinition.h"
#include "Stats/MythicStatDefinition.h"

namespace MythicTest {
// Every stat reached by a shipped Affix Definition that owns at least one embedded tier progression. Read from the
// registry so a newly authored build stat counts automatically.
static TSet<FString> GatherRollableAttributes() {
    FAssetRegistryModule &Module = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
    IAssetRegistry &Registry = Module.Get();
    Registry.SearchAllAssets(true);

    TSet<FPrimaryAssetId> ReferencedStatIds;
    TArray<FAssetData> DefinitionAssets;
    Registry.GetAssetsByClass(UMythicAffixDefinition::StaticClass()->GetClassPathName(), DefinitionAssets);
    for (const FAssetData &DefinitionAsset : DefinitionAssets) {
        const UMythicAffixDefinition *Definition = Cast<UMythicAffixDefinition>(DefinitionAsset.GetAsset());
        if (!Definition || Definition->TierProgressions.IsEmpty()
            || !Definition->TargetStat.IsValid()) {
            continue;
        }
        ReferencedStatIds.Add(Definition->TargetStat.GetPrimaryAssetId());
    }

    TSet<FString> Out;
    TArray<FAssetData> StatAssets;
    Registry.GetAssetsByClass(UMythicStatDefinition::StaticClass()->GetClassPathName(), StatAssets);
    for (const FAssetData &StatAsset : StatAssets) {
        const UMythicStatDefinition *Stat = Cast<UMythicStatDefinition>(StatAsset.GetAsset());
        if (Stat && ReferencedStatIds.Contains(Stat->GetPrimaryAssetId()) && Stat->Attribute.IsValid()) {
            Out.Add(Stat->Attribute.GetName());
        }
    }
    return Out;
}
}

#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicStatusDesignerErrorsTest,
    "Mythic.Combat.Status.DesignerErrors",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatusDesignerErrorsTest::RunTest(const FString &Parameters) {
    const auto Problems = [](const UObject &Asset) {
        FDataValidationContext Context;
        Asset.IsDataValid(Context);
        TArray<FText> Warnings, Errors;
        Context.SplitIssues(Warnings, Errors);
        return FText::Join(FText::FromString(TEXT("\n")), Errors).ToString();
    };
    TestEqual(TEXT("the shipped survival effects pass"), Problems(*GetDefault<UMythicValuesSettings>()), FString());

    const UMythicStatusEffectDefinition *Exposure = nullptr;
    const auto *Library = GetDefault<UMythicCombatSettings>()->StatusEffectLibrary.LoadSynchronous();
    if (!TestNotNull(TEXT("StatusEffectLibrary loads"), Library)) return false;
    for (const UMythicStatusEffectDefinition *Status : Library->Statuses) {
        if (!Status) continue;
        TestEqual(Status->GetName() + TEXT(" passes"), Problems(*Status), FString());
        if (Status->bWorldExposure) Exposure = Status;
    }
    if (!TestNotNull(TEXT("a world exposure ships"), Exposure)) return false;

    auto *Buildup = DuplicateObject(Exposure, GetTransientPackage());
    Buildup->bWorldExposure = false;
    Buildup->Meter = EMythicStatusMeter::Poison;
    TestTrue(TEXT("stat changes an NPC would ignore are named"), Problems(*Buildup).Contains(GetNameSafe(Buildup->EffectToApply.GetDefaultObject())));

    auto *Empty = DuplicateObject(Exposure, GetTransientPackage());
    Empty->EffectToApply = nullptr;
    TestFalse(TEXT("a status without an effect is rejected"), Problems(*Empty).IsEmpty());

    auto *Values = DuplicateObject(GetDefault<UMythicValuesSettings>(), GetTransientPackage());
    Values->SurvivalColdEffect = Exposure->EffectToApply.Get();
    TestTrue(TEXT("a survival effect that times out is named by its setting"), Problems(*Values).Contains(TEXT("Survival Cold Effect")));
    return true;
}
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicStatusLibraryTest,
    "Mythic.Combat.StatusLibrary",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatusLibraryTest::RunTest(const FString &Parameters) {
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
    if (!TestNotNull(TEXT("combat settings exist"), Settings)) {
        return false;
    }
    if (!TestFalse(TEXT("StatusEffectLibrary is configured — without it no status can be applied"), Settings->StatusEffectLibrary.IsNull())) {
        return false;
    }

    UMythicStatusEffectLibrary *Library = Settings->StatusEffectLibrary.LoadSynchronous();
    if (!TestNotNull(TEXT("StatusEffectLibrary loads"), Library)) {
        return false;
    }
    TestTrue(TEXT("library authors at least one status"), Library->Statuses.Num() > 0);

    const FString TypePrefix = TEXT("Status.Type.");
    const FString RunePrefix = TEXT("Status.Rune");
    TSet<FGameplayTag> Referenced;
    const auto CheckCue = [&](FGameplayTag Tag) {
        if (!Tag.IsValid() || Referenced.Contains(Tag)) return;
        Referenced.Add(Tag);
        const auto *Burst = Library->Bursts.Find(Tag);
        const FString Name = Tag.ToString();
        if (!TestNotNull(*FString::Printf(TEXT("%s resolves a status burst"), *Name), Burst)) return;
        TestTrue(*FString::Printf(TEXT("%s has a presentation"), *Name),
            !Burst->Particles.IsNull() || !Burst->Sound.IsNull() || !Burst->Shake.IsNull() || !Burst->Rumble.IsNull());
        TestTrue(*FString::Printf(TEXT("%s assets load"), *Name),
            (Burst->Particles.IsNull() || Burst->Particles.LoadSynchronous())
            && (Burst->Sound.IsNull() || Burst->Sound.LoadSynchronous())
            && (Burst->Shake.IsNull() || Burst->Shake.LoadSynchronous())
            && (Burst->Rumble.IsNull() || Burst->Rumble.LoadSynchronous()));
        TestTrue(*FString::Printf(TEXT("%s has valid falloff and distances"), *Name),
            Burst->InnerRadius >= 0.f && Burst->OuterRadius >= Burst->InnerRadius
            && Burst->ShakeScale >= 0.f && Burst->Falloff >= 0.f && Burst->ViewDistance >= 0.f);
    };
    TSet<FGameplayTag> SeenTypes;
    TSet<EMythicStatusMeter> CoveredBuildups;
    int32 DebuffsChecked = 0;
    int32 RuneBuffsExempt = 0;

    for (const UMythicStatusEffectDefinition *Definition : Library->Statuses) {
        if (!TestNotNull(TEXT("library holds no null status entries"), Definition)) {
            continue;
        }
        const FString Label = Definition->GetName();

        // Rune buffs share the library so the badge row can draw them, but nothing builds them up, resists them or
        // lands them on hit, so the debuff-only rules do not apply to them.
        const bool bRuneBuff = Definition->StatusType.ToString().StartsWith(RunePrefix)
            || Definition->PresentationCategory == EMythicStatusPresentationCategory::Buff;
        if (bRuneBuff) {
            ++RuneBuffsExempt;
        }
        else {
            ++DebuffsChecked;
        }

        TestTrue(*FString::Printf(TEXT("%s has a StatusType tag"), *Label), Definition->StatusType.IsValid());
        if (!bRuneBuff) {
            TestTrue(*FString::Printf(TEXT("%s StatusType lives under Status.Type"), *Label), Definition->StatusType.ToString().StartsWith(TypePrefix));
        }

        // An unregistered tag still round-trips through the asset but resolves to nothing at runtime, so
        // IsValid() alone passes while the status can never be found. Ask the manager directly.
        const FGameplayTag Registered = UGameplayTagsManager::Get().RequestGameplayTag(Definition->StatusType.GetTagName(), false);
        TestTrue(*FString::Printf(TEXT("%s StatusType %s is registered with the tag manager"), *Label, *Definition->StatusType.ToString()),
                 Registered.IsValid());
        TestFalse(*FString::Printf(TEXT("%s StatusType is unique"), *Label), SeenTypes.Contains(Definition->StatusType));
        SeenTypes.Add(Definition->StatusType);

        TestNotNull(*FString::Printf(TEXT("%s has an EffectToApply"), *Label), Definition->EffectToApply.Get());
        TestTrue(*FString::Printf(TEXT("%s has a GrantedStateTag"), *Label), Definition->GrantedStateTag.IsValid());
        if (Definition->bWorldExposure) {
            TestTrue(TEXT("world exposure has no weapon, buildup or control roll"), !bRuneBuff
                && !Definition->OnHitChanceAttribute.IsValid() && Definition->Meter == EMythicStatusMeter::None
                && !Definition->bHardCrowdControl && !Definition->ResistanceAttribute.IsValid());
        } else if (!bRuneBuff) {
            TestTrue(*FString::Printf(TEXT("%s has an OnsetCueTag"), *Label), Definition->OnsetCueTag.IsValid());
            TestTrue(*FString::Printf(TEXT("%s has a meter"), *Label), Definition->Meter < EMythicStatusMeter::None);
            TestTrue(*FString::Printf(TEXT("%s has a ResistanceAttribute"), *Label), Definition->ResistanceAttribute.IsValid());
        }
        TestFalse(*FString::Printf(TEXT("%s has a display name"), *Label), Definition->DisplayName.IsEmpty());
        TestFalse(*FString::Printf(TEXT("%s has an icon"), *Label), Definition->Icon.IsNull());

        // GrantedStateTag drives UI and damage modifiers, but the tag is really granted by the effect.
        // If the two drift apart the status silently stops matching anything that reads it.
        if (Definition->EffectToApply && Definition->GrantedStateTag.IsValid()) {
            const UGameplayEffect *EffectCDO = GetDefault<UGameplayEffect>(Definition->EffectToApply);
            const UTargetTagsGameplayEffectComponent *TagComponent =
                EffectCDO ? EffectCDO->FindComponent<UTargetTagsGameplayEffectComponent>() : nullptr;
            if (TestNotNull(*FString::Printf(TEXT("%s effect grants target tags"), *Label), TagComponent)) {
                TestTrue(*FString::Printf(TEXT("%s GrantedStateTag %s matches what the effect actually grants"), *Label,
                                          *Definition->GrantedStateTag.ToString()),
                         TagComponent->GetConfiguredTargetTagChanges().CombinedTags.HasTagExact(Definition->GrantedStateTag));
            }
        }

        CheckCue(Definition->OnsetCueTag);
        for (const FMythicStatusReaction &Reaction : Definition->Reactions) {
            CheckCue(Reaction.ReactionCueTag);
            TestTrue(*FString::Printf(TEXT("%s reaction has a RequiredTargetTag"), *Label), Reaction.RequiredTargetTag.IsValid());
        }

        if (Definition->Meter < EMythicStatusMeter::None) {
            TestFalse(TEXT("a saved meter has one owner"), CoveredBuildups.Contains(Definition->Meter));
            CoveredBuildups.Add(Definition->Meter);
        }
    }
    TestEqual(TEXT("every saved buildup meter has a definition"), CoveredBuildups.Num(), FMythicStatusMeters::Count);
    TestEqual(TEXT("Every status burst can play from a shipped status"), Referenced.Num(), Library->Bursts.Num());

    // An exemption that swallowed the debuffs would report the same clean bill as one that matched nothing.
    AddInfo(FString::Printf(TEXT("%d debuffs checked, %d rune buffs exempt"), DebuffsChecked, RuneBuffsExempt));
    TestTrue(TEXT("every pipeline debuff went through the full check"), DebuffsChecked >= FMythicStatusMeters::Count);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicStatusRollableTest,
    "Mythic.Combat.StatusRollable",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatusRollableTest::RunTest(const FString &Parameters) {
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
    UMythicStatusEffectLibrary *Library = Settings ? Settings->StatusEffectLibrary.LoadSynchronous() : nullptr;
    if (!TestNotNull(TEXT("status library loads"), Library)) {
        return false;
    }

    const TSet<FString> RollableAttributes = MythicTest::GatherRollableAttributes();
    if (!TestTrue(TEXT("the project ships an Affix Definition with embedded tiers"), RollableAttributes.Num() > 0)) {
        return false;
    }

    // A status a player cannot roll for is a status no build can be made of. This is the check that would have
    // caught Poison and Freeze being absent from Affix Definitions while still looking wired up in code.
    int32 DebuffsChecked = 0;
    int32 RuneBuffsExempt = 0;
    for (const UMythicStatusEffectDefinition *Definition : Library->Statuses) {
        if (!Definition || !Definition->StatusType.IsValid()) {
            continue;
        }
        const FString TagPath = Definition->StatusType.ToString();
        // A rune buff is granted by its rune, never rolled onto a weapon.
        if (TagPath.StartsWith(TEXT("Status.Rune"))
            || Definition->PresentationCategory == EMythicStatusPresentationCategory::Buff) {
            ++RuneBuffsExempt;
            continue;
        }
        if (Definition->bWorldExposure) {
            TestFalse(TEXT("a world exposure does not roll on gear"), Definition->OnHitChanceAttribute.IsValid());
            continue;
        }
        if (Definition->Meter == EMythicStatusMeter::Stagger) {
            TestTrue(TEXT("Poise opposes force"), !Definition->OnHitChanceAttribute.IsValid()
                && Definition->ResistanceAttribute == UMythicAttributeSet_Defense::GetPoiseAttribute());
            continue;
        }
        ++DebuffsChecked;
        if (!TestTrue(*FString::Printf(TEXT("%s has an on-hit attribute"), *TagPath),
                      Definition->OnHitChanceAttribute.IsValid())) continue;
        const FString ChanceAttribute = Definition->OnHitChanceAttribute.GetName();
        TestTrue(*FString::Printf(TEXT("%s can be rolled by loot (%s has an embedded affix tier set)"), *TagPath, *ChanceAttribute),
                 RollableAttributes.Contains(ChanceAttribute));
    }

    AddInfo(FString::Printf(TEXT("%d debuffs checked, %d rune buffs exempt"), DebuffsChecked, RuneBuffsExempt));
    TestTrue(TEXT("the exemption left the debuffs in"), DebuffsChecked > 0);

    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicBuildStatsRollableTest,
    "Mythic.Combat.BuildStatsRollable",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicBuildStatsRollableTest::RunTest(const FString &Parameters) {
    const TSet<FString> RollableAttributes = MythicTest::GatherRollableAttributes();
    if (!TestTrue(TEXT("the project ships an Affix Definition with embedded tiers"), RollableAttributes.Num() > 0)) {
        return false;
    }

    /**
     * The stats a build is made of. Each is read by the damage pipeline, so any of them affix data does not roll is a
     * lever the player can see working in code and never obtain. IncreasedDamageToEnemiesUnderStatusEffects and
     * BonusDamageToSuperiorEnemies were both in exactly that state: live in the execution, granted by nothing.
     * This list is the specification — add to it when a new build stat ships.
     */
    const TCHAR *BuildStats[] = {
        TEXT("Power"),
        TEXT("CriticalHitChance"),
        TEXT("CriticalHitDamage"),
        TEXT("BonusSkillDamage"),
        TEXT("StatusBuildupMultiplier"),
        TEXT("IncreasedDamageToEnemiesUnderStatusEffects"),
        TEXT("BonusDamageToSuperiorEnemies"),
        TEXT("DecreasedDamageFromEnemiesUnderStatusEffects"),
        TEXT("MovementSpeedMultiplier"),
        TEXT("Armor"),
        TEXT("MaxHealth"),
    };

    for (const TCHAR *Stat : BuildStats) {
        TestTrue(*FString::Printf(TEXT("%s can be rolled by loot"), Stat), RollableAttributes.Contains(FString(Stat)));
    }

    return true;
}
