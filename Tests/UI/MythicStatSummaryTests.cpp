// Copyright Stellar Games. All Rights Reserved.

#include "Misc/AutomationTest.h"

#include "Engine/GameInstance.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/Combat/MythicWeaponOffenseProjection.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicStatContribution.h"
#include "GAS/MythicStatSummary.h"
#include "Itemization/Inventory/Fragments/Actionable/WeaponSecondaryAttackFragment.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/MythicTags_Inventory.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicCombatSettings.h"
#include "Tests/Itemization/MythicNpcEquipmentFixture.h"
#include "Tests/UI/MythicStatSummaryTestTypes.h"
#include "UI/ViewModels/MythicStatDisplay.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicStatSummaryComputeTest,
    "Mythic.UI.StatSummaryCompute",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatSummaryComputeTest::RunTest(const FString &Parameters) {
    UMythicStatSummaryDefinition *Definition = NewObject<UMythicStatSummaryDefinition>(GetTransientPackage());

    // A half-authored row reads as a plain zero, never a crash or a stale number.
    TestEqual(TEXT("no calculation class computes zero"), Definition->Compute(nullptr), 0.0f);

    Definition->CalculationClass = UMythicStatSummaryCalculation_Fixed::StaticClass();
    TestEqual(TEXT("compute runs the authored calculation"), Definition->Compute(nullptr), 1234.5f);

    return true;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicBasicAttackDamageSummaryTest,
    "Mythic.UI.BasicAttackDamageSummary",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

namespace {
void CheckWeaponSummary(FAutomationTestBase &Test, UGameInstance &Game) {
    using namespace MythicNpcPossessionTests;
    using Offense = UMythicAttributeSet_Offense;
    auto *Player = CreateWearer(Test, Game.GetWorld());
    if (!Player) return;
    auto *ASC = Player->GetMythicAbilitySystemComponent();
    auto *Inventory = Player->GetEquipmentInventory();
    auto *Factory = Game.GetSubsystem<UMythicItemFactorySubsystem>();
    FMythicCreateItemRequest Request;
    Request.OwningActor = Player->GetOwner();
    for (auto *Item : Game.GetSubsystem<UItemizationSubsystem>()->GetItemDefinitions()) {
        if (Item && Item->ItemType.MatchesTag(ITEMIZATION_TYPE_EQUIPMENT_WEAPON_AXE)
            && UItemDefinition::GetFragment<UWeaponSecondaryAttackFragment>(Item)) {
            Request.ItemDefinition = Item;
            break;
        }
    }
    if (!Test.TestTrue(TEXT("The catalog has an axe with a heavy swing"), Factory && Request.ItemDefinition)) return;
    const auto Made = Factory->CreateItemReady(Request);
    if (!Test.TestTrue(TEXT("The server issues the axe"), Made.IsSuccess())) return;
    auto *Axe = Made.Item.Get();
    const auto *Primary = UAttackFragment::FindPrimaryOnItem(Axe);
    const int32 Hand = FindSlot(*Inventory, *Axe, EMythicInventorySlotDomain::Equipment);
    if (!Test.TestTrue(TEXT("Equip both attacks on one item"), Primary && Axe->GetFragment<UWeaponSecondaryAttackFragment>()
        && Hand != INDEX_NONE && Inventory->TryTransferToSlot(Axe, Hand))) return;
    for (const auto &Spec : ASC->GetActivatableAbilities()) {
        Test.TestNull(TEXT("An axe grants neither a primary nor a heavy GAS ability"), Cast<UAttackFragment>(Spec.SourceObject.Get()));
    }

    const auto *Summary = GetDefault<UMythicBasicAttackDamageSummaryCalculation>();
    FGameplayTagContainer Tags;
    float Cadence = 0.f;
    if (!Test.TestTrue(TEXT("The equipped axe sets the primary swing speed without a grant"),
        MythicCombat::ResolveActiveWeaponTypeTags(ASC, Tags, &Cadence)
        && Tags.HasTag(ITEMIZATION_TYPE_EQUIPMENT_WEAPON_AXE)
        && FMath::IsNearlyEqual(Cadence * Primary->GetRuntimeNominalAttackCycleDuration(), 1.f))) return;

    FMythicWeaponDamageProjection Expected;
    if (!Test.TestTrue(TEXT("Combat can calculate this axe's damage"),
        MythicCombat::ResolveWeaponDamageProjection(ASC->GetNumericAttribute(Offense::GetDamagePerHitAttribute()),
            Tags, [ASC](const FGameplayAttribute &Stat) { return ASC->GetNumericAttribute(Stat); }, Expected))) return;
    float Minimum = 0.f, Maximum = 0.f;
    Test.TestTrue(TEXT("Damage on the sheet includes the same Power and axe bonus as combat"),
        Summary->CalculateRange(ASC, Minimum, Maximum) && Minimum > 0.f && Maximum > Minimum
        && Minimum == Expected.EffectiveMinimumDamage && Maximum == Expected.EffectiveMaximumDamage);
    const float Average = Summary->Calculate(ASC);
    const auto Pressure = ASC->GetCachedAuthorityPressureSnapshot(Player, Player);
    Test.TestEqual(TEXT("The summary uses the combat estimate"), Average, Expected.EffectiveAverageDamage, 0.f);
    Test.TestEqual(TEXT("NPC threat uses the same value as the summary"), Pressure.ExpectedDamagePerHit, Average, 0.f);
    // Combat scales the midpoint. Averaging the scaled endpoints rounds in a different order.
    Test.TestEqual(TEXT("The estimate is the midpoint of the shown range"), Average, (Minimum + Maximum) * 0.5f, UE_KINDA_SMALL_NUMBER);

    const int32 Bag = FindSlot(*Inventory, *Axe, EMythicInventorySlotDomain::Carried);
    if (!Test.TestTrue(TEXT("Stow the axe"), Bag != INDEX_NONE && Inventory->TryTransferToSlot(Axe, Bag))) return;
    Test.TestTrue(TEXT("Stowing clears the displayed range and cached threat"),
        !Summary->CalculateRange(ASC, Minimum, Maximum) && Minimum == 0.f && Maximum == 0.f
        && ASC->GetCachedAuthorityPressureSnapshot(Player, Player).ExpectedDamagePerHit == 0.f);
}
}

bool FMythicBasicAttackDamageSummaryTest::RunTest(const FString &Parameters) {
    ADD_LATENT_AUTOMATION_COMMAND(MythicNpcPossessionTests::FWaitForCatalog(*this, CheckWeaponSummary));
    return true;
}
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicStatSummaryLibraryAuditTest,
    "Mythic.UI.StatSummaryLibraryAudit",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicStatSummaryLibraryAuditTest::RunTest(const FString &Parameters) {
    const UMythicStatDisplaySettings *Display = GetDefault<UMythicStatDisplaySettings>();
    if (!Display || Display->SummaryLibrary.IsNull()) {
        AddInfo(TEXT("0 summaries audited: no summary library authored yet - the cards section stays absent."));
        return true;
    }

    const UMythicStatSummaryLibrary *Library = Display->SummaryLibrary.LoadSynchronous();
    if (!Library) {
        AddError(TEXT("a summary library is configured but does not load"));
        return false;
    }

    const FGameplayTag SummaryRoot = FGameplayTag::RequestGameplayTag(TEXT("Stat.Summary"), false);
    int32 Audited = 0;
    for (const UMythicStatSummaryDefinition *Definition : Library->Summaries) {
        if (!Definition) {
            AddError(TEXT("the library holds a null definition row"));
            continue;
        }
        ++Audited;
        const FString Name = Definition->GetName();
        TestTrue(FString::Printf(TEXT("%s: SummaryId sits under Stat.Summary"), *Name),
                 SummaryRoot.IsValid() && Definition->SummaryId.MatchesTag(SummaryRoot));
        TestFalse(FString::Printf(TEXT("%s: label is authored"), *Name), Definition->Label.IsEmpty());
        TestTrue(FString::Printf(TEXT("%s: a calculation is authored"), *Name),
                 Definition->CalculationClass != nullptr);
    }
    AddInfo(FString::Printf(TEXT("%d of %d summaries audited."), Audited, Library->Summaries.Num()));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicPrimaryAttributeRoundTripTest,
    "Mythic.UI.PrimaryAttributeRoundTrip",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPrimaryAttributeRoundTripTest::RunTest(const FString &Parameters) {
    // The tooltip asks for contributions BY the row's attribute; a primary whose attribute finds no rows
    // renders an empty hover, which reads as a broken feature rather than a missing one.
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
    if (!Settings) {
        AddError(TEXT("no combat settings"));
        return false;
    }
    const TArray<FMythicStatContribution> &Rows = Settings->StatContributions.Contributions;

    int32 PowerRows = 0;
    int32 StrengthRows = 0;
    for (const FMythicStatContribution &Row : Rows) {
        if (Row.SourceStat == UMythicAttributeSet_Offense::GetPowerAttribute()) {
            ++PowerRows;
        }
        if (Row.SourceStat == UMythicAttributeSet_Defense::GetStrengthAttribute()) {
            ++StrengthRows;
        }
    }
    AddInfo(FString::Printf(TEXT("%d rows total: %d from Power, %d from Strength."), Rows.Num(), PowerRows, StrengthRows));
    TestTrue(TEXT("Power feeds at least one contribution row"), PowerRows > 0);
    TestTrue(TEXT("Strength feeds at least one contribution row"), StrengthRows > 0);
    return true;
}
