#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/Combat/MythicCombatStats.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "GAS/Abilities/MythicAbilityActionTypes.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/MythicTags_GAS.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "Internationalization/StringTableRegistry.h"
#include "GameplayTagsManager.h"
#include "Itemization/Affixes/MythicAffixApplicationComponent.h"
#include "Itemization/Affixes/MythicAffixCompiler.h"
#include "Itemization/Affixes/MythicAffixDefinition.h"
#include "Itemization/Affixes/MythicAffixGeneration.h"
#include "Itemization/Affixes/MythicAffixRng.h"
#include "Itemization/Affixes/MythicItemizationDataRegistrySubsystem.h"
#include "Itemization/Affixes/MythicTags_Affixes.h"
#include "Misc/ScopeExit.h"
#include "Stats/MythicStatCategoryDefinition.h"
#include "Stats/MythicStatDefinition.h"

struct FMythicAffixApplicationTestAccessor {
    static bool SnapshotsEquivalent(const FRolledAffix &A, const FRolledAffix &B) {
        return UMythicAffixApplicationComponent::SnapshotsEquivalent(A, B);
    }

    static void SetAbilitySystem(UMythicAffixApplicationComponent &Application,
                                 UMythicAbilitySystemComponent &AbilitySystem) {
        Application.AttachTo(AbilitySystem);
    }

    static bool Transition(UMythicAffixApplicationComponent &Application,
                           TMap<FGuid, FMythicAppliedAffixState> Desired) {
        return Application.TransitionLedgerTransactional(MoveTemp(Desired));
    }

    static void FailNextApply(UMythicAffixApplicationComponent &Application) {
        Application.TestApplyFailureCountdown = 0;
    }

    static void FailNextRemove(UMythicAffixApplicationComponent &Application) {
        Application.TestRemoveFailureCountdown = 0;
    }

    static const FMythicAppliedAffixState *FindState(
        const UMythicAffixApplicationComponent &Application, const FGuid RollGuid) {
        return Application.Ledger.Find(RollGuid);
    }

    static void QuarantineSemanticRevision(
        UMythicAffixApplicationComponent &Application, const uint64 SemanticRevision) {
        Application.QuarantineApplicationAfterSemanticReconciliationFailure(
            SemanticRevision);
    }
};

namespace {
FMythicAppliedAffixState MakeRankedState(
    const FGuid RollGuid, const FGuid SourceItemGuid,
    const EMythicAffixStackingRule Rule, const float Magnitude,
    const EMythicStatComparisonDirection Direction =
        EMythicStatComparisonDirection::HigherIsBetter) {
    FMythicAppliedAffixState State;
    State.RollGuid = RollGuid;
    State.SourceItemGuid = SourceItemGuid;
    State.Snapshot.RollGuid = RollGuid;
    State.Snapshot.Magnitude = Magnitude;
    State.TargetStatTag = FGameplayTag::RequestGameplayTag(
        FName(TEXT("Stat.Attribute.Armor")), true);
    State.StackingGroup = AFFIX_SOURCE_SIGNATURE;
    State.StackingRule = Rule;
    State.ModifierOp = EGameplayModOp::AddBase;
    State.ComparisonDirection = Direction;
    State.NeutralValue = Direction == EMythicStatComparisonDirection::LowerIsBetter
        ? 1.0f : 0.0f;
    State.Magnitude = Magnitude;
    return State;
}

const FName ApplicationStringTableId(TEXT("MythicAffixApplicationTests"));

class FScopedApplicationStringTable {
public:
    FScopedApplicationStringTable() {
        FStringTableRegistry::Get().UnregisterStringTable(ApplicationStringTableId);
        FStringTableRegistry::Get().Internal_NewLocTable(
            ApplicationStringTableId, TEXT("MythicAffixApplicationTests"));
    }

    ~FScopedApplicationStringTable() {
        FStringTableRegistry::Get().UnregisterStringTable(ApplicationStringTableId);
    }

    FText Add(const TCHAR *Key, const TCHAR *Source) const {
        FStringTableRegistry::Get().Internal_SetLocTableEntry(
            ApplicationStringTableId, Key, Source);
        return FText::FromStringTable(ApplicationStringTableId, Key);
    }
};

FRolledAffix MakeApplicationSnapshot(UMythicAffixDefinition *Definition,
                                     const FGuid RollGuid,
                                     const FGuid SourceItemGuid,
                                     const float Magnitude) {
    FRolledAffix Snapshot;
    Snapshot.RollGuid = RollGuid;
    Snapshot.AffixDefinition.SetAsset(Definition);
    Snapshot.TierRank = 1;
    Snapshot.Magnitude = Magnitude;
    Snapshot.Provenance.RollGroup = AFFIX_ROLL_GROUP_PREFIX;
    Snapshot.Provenance.SourceKind = AFFIX_SOURCE_EXPLICIT;
    Snapshot.Provenance.SourceItemGuid = SourceItemGuid;
    Snapshot.Provenance.GeneratedItemLevel = 1;
    Snapshot.Provenance.AlgorithmVersion = 1;
    return Snapshot;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicAffixStackingWinnerTest,
    "Mythic.Itemization.Affixes.Application.StackingWinners",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicAffixStackingWinnerTest::RunTest(const FString &Parameters) {
    const FGuid ItemA(1, 0, 0, 0);
    const FGuid ItemB(2, 0, 0, 0);
    const FGuid WeakRoll(10, 0, 0, 0);
    const FGuid StrongRoll(20, 0, 0, 0);
    const FGuid OtherItemRoll(30, 0, 0, 0);

    TMap<FGuid, FMythicAppliedAffixState> Candidates;
    Candidates.Add(WeakRoll, MakeRankedState(
        WeakRoll, ItemA, EMythicAffixStackingRule::HighestPerItem, 5.0f));
    Candidates.Add(StrongRoll, MakeRankedState(
        StrongRoll, ItemA, EMythicAffixStackingRule::HighestPerItem, 9.0f));
    Candidates.Add(OtherItemRoll, MakeRankedState(
        OtherItemRoll, ItemB, EMythicAffixStackingRule::HighestPerItem, 7.0f));

    TSet<FGuid> Active;
    TestTrue(TEXT("HighestPerItem candidates produce a valid winner set"),
             FMythicActionAffixSnapshot::SelectActionRolls(Candidates, {}, {}, {}, Active));
    TestFalse(TEXT("weaker candidate on one item is suppressed"), Active.Contains(WeakRoll));
    TestTrue(TEXT("stronger candidate wins within its source item"), Active.Contains(StrongRoll));
    TestTrue(TEXT("another source item has an independent winner"),
             Active.Contains(OtherItemRoll));

    for (TPair<FGuid, FMythicAppliedAffixState> &Pair : Candidates) {
        Pair.Value.StackingRule = EMythicAffixStackingRule::HighestOverall;
    }
    TestTrue(TEXT("HighestOverall candidates produce a valid winner set"),
             FMythicActionAffixSnapshot::SelectActionRolls(Candidates, {}, {}, {}, Active));
    TestEqual(TEXT("HighestOverall activates exactly one candidate"), Active.Num(), 1);
    TestTrue(TEXT("HighestOverall chooses the greatest beneficial contribution"),
             Active.Contains(StrongRoll));

    Candidates.Reset();
    const FGuid LowerRoll(40, 0, 0, 0);
    const FGuid LowestRoll(50, 0, 0, 0);
    Candidates.Add(LowerRoll, MakeRankedState(
        LowerRoll, ItemA, EMythicAffixStackingRule::HighestOverall, 0.90f,
        EMythicStatComparisonDirection::LowerIsBetter));
    Candidates.Add(LowestRoll, MakeRankedState(
        LowestRoll, ItemB, EMythicAffixStackingRule::HighestOverall, 0.75f,
        EMythicStatComparisonDirection::LowerIsBetter));
    TestTrue(TEXT("lower-is-better candidates use stat comparison semantics"),
             FMythicActionAffixSnapshot::SelectActionRolls(Candidates, {}, {}, {}, Active));
    TestTrue(TEXT("the greatest beneficial reduction wins"), Active.Contains(LowestRoll));

    Candidates.Reset();
    const FGuid DivideHigherWeak(51, 0, 0, 0);
    const FGuid DivideHigherStrong(52, 0, 0, 0);
    FMythicAppliedAffixState DivideHalf = MakeRankedState(
        DivideHigherWeak, ItemA, EMythicAffixStackingRule::HighestOverall, 2.0f);
    FMythicAppliedAffixState DivideDouble = MakeRankedState(
        DivideHigherStrong, ItemB, EMythicAffixStackingRule::HighestOverall, 0.5f);
    DivideHalf.ModifierOp = EGameplayModOp::DivideAdditive;
    DivideDouble.ModifierOp = EGameplayModOp::DivideAdditive;
    Candidates.Add(DivideHigherWeak, DivideHalf);
    Candidates.Add(DivideHigherStrong, DivideDouble);
    TestTrue(TEXT("DivideAdditive higher-is-better candidates normalize through the inverse"),
             FMythicActionAffixSnapshot::SelectActionRolls(Candidates, {}, {}, {}, Active));
    TestTrue(TEXT("dividing by one half beats dividing by two for a higher-is-better stat"),
             Active.Contains(DivideHigherStrong));

    Candidates.Reset();
    const FGuid DivideLowerWeak(53, 0, 0, 0);
    const FGuid DivideLowerStrong(54, 0, 0, 0);
    FMythicAppliedAffixState DivideByOneQuarter = MakeRankedState(
        DivideLowerWeak, ItemA, EMythicAffixStackingRule::HighestOverall, 1.25f,
        EMythicStatComparisonDirection::LowerIsBetter);
    FMythicAppliedAffixState DivideByTwo = MakeRankedState(
        DivideLowerStrong, ItemB, EMythicAffixStackingRule::HighestOverall, 2.0f,
        EMythicStatComparisonDirection::LowerIsBetter);
    DivideByOneQuarter.ModifierOp = EGameplayModOp::DivideAdditive;
    DivideByTwo.ModifierOp = EGameplayModOp::DivideAdditive;
    Candidates.Add(DivideLowerWeak, DivideByOneQuarter);
    Candidates.Add(DivideLowerStrong, DivideByTwo);
    TestTrue(TEXT("DivideAdditive lower-is-better candidates normalize through the inverse"),
             FMythicActionAffixSnapshot::SelectActionRolls(Candidates, {}, {}, {}, Active));
    TestTrue(TEXT("dividing by two beats dividing by one point two five for a lower-is-better stat"),
             Active.Contains(DivideLowerStrong));

    Candidates.Reset();
    const FGuid ConflictWinner(60, 0, 0, 0);
    const FGuid ConflictRunnerUp(70, 0, 0, 0);
    FMythicAppliedAffixState Winner = MakeRankedState(
        ConflictWinner, ItemA, EMythicAffixStackingRule::StackAll, 1.0f);
    FMythicAppliedAffixState RunnerUp = MakeRankedState(
        ConflictRunnerUp, ItemB, EMythicAffixStackingRule::StackAll, 999.0f);
    Winner.ConflictGroups.AddTag(AFFIX_SOURCE_IMPLICIT);
    RunnerUp.ConflictGroups.AddTag(AFFIX_SOURCE_IMPLICIT);
    Candidates.Add(ConflictRunnerUp, RunnerUp);
    Candidates.Add(ConflictWinner, Winner);
    TestTrue(TEXT("cross-item conflict groups produce a deterministic winner set"),
             FMythicActionAffixSnapshot::SelectActionRolls(Candidates, {}, {}, {}, Active));
    TestEqual(TEXT("a conflict group activates exactly one candidate"), Active.Num(), 1);
    TestTrue(TEXT("conflicts use stable source identity rather than magnitude"),
             Active.Contains(ConflictWinner));

    FRolledAffix Changed = RunnerUp.Snapshot;
    Changed.Magnitude += 1.0f;
    TestFalse(TEXT("singular magnitude participates in snapshot equivalence"),
              FMythicAffixApplicationTestAccessor::SnapshotsEquivalent(
                  RunnerUp.Snapshot, Changed));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicAffixPermanentApplicationRollbackTest,
    "Mythic.Itemization.Affixes.Application.PermanentStatTransactionRollback",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicAffixPermanentApplicationRollbackTest::RunTest(const FString &Parameters) {
    if (!TestNotNull(TEXT("engine is available"), GEngine)) return false;
    UGameInstance *GameInstance = NewObject<UGameInstance>(GEngine);
    GameInstance->InitializeStandalone();
    ON_SCOPE_EXIT { GameInstance->Shutdown(); };
    UWorld *World = GameInstance->GetWorld();
    if (!TestNotNull(TEXT("standalone world exists"), World)) return false;

    FScopedApplicationStringTable Texts;
    UMythicStatCategoryDefinition *Category =
        NewObject<UMythicStatCategoryDefinition>(GetTransientPackage());
    Category->DeveloperName = TEXT("Defense");
    Category->DesignerPurpose = TEXT("Application fixture.");
    Category->CategoryTag = FGameplayTag::RequestGameplayTag(
        FName(TEXT("Stat.Category.Defense")), true);
    Category->DisplayName = Texts.Add(TEXT("Defense"), TEXT("Defense"));

    UMythicStatDefinition *Stat =
        NewObject<UMythicStatDefinition>(GetTransientPackage());
    Stat->DeveloperName = TEXT("Armor");
    Stat->DesignerPurpose = TEXT("Application fixture.");
    Stat->StatTag = FGameplayTag::RequestGameplayTag(
        FName(TEXT("Stat.Attribute.Armor")), true);
    Stat->Attribute = UMythicAttributeSet_Defense::GetArmorAttribute();
    Stat->DisplayName = Texts.Add(TEXT("Armor"), TEXT("Armor"));
    Stat->Category.SetAsset(Category);
    Stat->bCanBeAffixTarget = true;

    UMythicAffixDefinition *Definition =
        NewObject<UMythicAffixDefinition>(GetTransientPackage());
    Definition->DeveloperName = TEXT("Armor");
    Definition->DesignerPurpose = TEXT("Application fixture.");
    Definition->AffixTag = FGameplayTag::RequestGameplayTag(
        FName(TEXT("Itemization.Affix.Armor")), true);
    Definition->DisplayNameTemplate = Texts.Add(
        TEXT("ArmorAffix"), TEXT("Armor"));
    Definition->TargetStat.SetAsset(Stat);
    Definition->ModifierOp = EGameplayModOp::AddBase;
    Definition->StackingRule = EMythicAffixStackingRule::StackAll;
    FMythicAffixTierProgressionDefinition &Progression =
        Definition->TierProgressions.AddDefaulted_GetRef();
    Progression.DeveloperName = TEXT("Fallback");
    Progression.TuningContext = TEXT("Core");
    FMythicAffixTierDefinition &Tier = Progression.Tiers.AddDefaulted_GetRef();
    Tier.DeveloperName = TEXT("Rank1");
    Tier.Magnitude.Min = 1.0f;
    Tier.Magnitude.Max = 10.0f;

    UMythicItemizationDataRegistrySubsystem *Registry =
        GameInstance->GetSubsystem<UMythicItemizationDataRegistrySubsystem>();
    if (!TestNotNull(TEXT("itemization registry exists"), Registry)) return false;
    TArray<UObject *> Assets{Category, Stat, Definition};
    TArray<FText> Errors;
    if (!TestTrue(TEXT("live Definition and Stat graph publishes"),
                  Registry->PublishCoreSemanticAssetsForTests(Assets, Errors))) return false;

    AActor *Owner = World->SpawnActor<AActor>();
    UMythicAbilitySystemComponent *AbilitySystem =
        NewObject<UMythicAbilitySystemComponent>(Owner);
    AbilitySystem->RegisterComponent();
    AbilitySystem->InitAbilityActorInfo(Owner, Owner);
    AbilitySystem->AddAttributeSetSubobject(
        NewObject<UMythicAttributeSet_Defense>(Owner));
    AbilitySystem->SetNumericAttributeBase(Stat->Attribute, 100.0f);

    UMythicAffixApplicationComponent *Application =
        NewObject<UMythicAffixApplicationComponent>(Owner);
    FMythicAffixApplicationTestAccessor::SetAbilitySystem(*Application, *AbilitySystem);

    const FGuid RollGuid(101, 102, 103, 104);
    const FGuid SourceGuid(201, 202, 203, 204);
    FMythicAppliedAffixState Initial;
    Initial.RollGuid = RollGuid;
    Initial.SourceItemGuid = SourceGuid;
    Initial.Snapshot = MakeApplicationSnapshot(
        Definition, RollGuid, SourceGuid, 5.0f);
    TMap<FGuid, FMythicAppliedAffixState> InitialLedger;
    InitialLedger.Add(RollGuid, Initial);
    TestTrue(TEXT("initial permanent affix applies"),
             FMythicAffixApplicationTestAccessor::Transition(
                 *Application, InitialLedger));
    TestTrue(TEXT("live stat base includes the applied affix"),
             FMath::IsNearlyEqual(
                 AbilitySystem->GetNumericAttributeBase(Stat->Attribute), 105.0f));

    FMythicAppliedAffixState Replacement = Initial;
    Replacement.Snapshot.Magnitude = 9.0f;
    TMap<FGuid, FMythicAppliedAffixState> ReplacementLedger;
    ReplacementLedger.Add(RollGuid, Replacement);
    FMythicAffixApplicationTestAccessor::FailNextApply(*Application);
    TestFalse(TEXT("injected apply failure rejects the replacement"),
              FMythicAffixApplicationTestAccessor::Transition(
                  *Application, ReplacementLedger));
    const FMythicAppliedAffixState *AfterApplyFailure =
        FMythicAffixApplicationTestAccessor::FindState(*Application, RollGuid);
    TestTrue(TEXT("apply failure preserves the old snapshot and stat base"),
             AfterApplyFailure && AfterApplyFailure->Snapshot.Magnitude == 5.0f
             && FMath::IsNearlyEqual(
                 AbilitySystem->GetNumericAttributeBase(Stat->Attribute), 105.0f));

    FMythicAffixApplicationTestAccessor::FailNextRemove(*Application);
    TestFalse(TEXT("injected removal failure rejects unequip"),
              FMythicAffixApplicationTestAccessor::Transition(*Application, {}));
    TestTrue(TEXT("remove failure preserves the composed base"),
             FMath::IsNearlyEqual(
                 AbilitySystem->GetNumericAttributeBase(Stat->Attribute), 105.0f));

    AddExpectedErrorPlain(
        TEXT("quarantined 1 source item(s) because semantic revision 42 could not reconcile"),
        EAutomationExpectedErrorFlags::Contains, 1);
    FMythicAffixApplicationTestAccessor::QuarantineSemanticRevision(
        *Application, 42);
    TestTrue(TEXT("a rejected semantic revision visibly quarantines application"),
             Application->IsApplicationQuarantined());
    TestFalse(TEXT("semantic quarantine suppresses the previously active source"),
              Application->IsActive(RollGuid));
    TestTrue(TEXT("semantic quarantine removes the stale permanent stat contribution"),
             FMath::IsNearlyEqual(
                 AbilitySystem->GetNumericAttributeBase(Stat->Attribute), 100.0f));

    TestTrue(TEXT("cleanup transition succeeds after one-shot failures"),
             FMythicAffixApplicationTestAccessor::Transition(*Application, {}));
    TestTrue(TEXT("cleanup restores the unmodified base"),
             FMath::IsNearlyEqual(
                 AbilitySystem->GetNumericAttributeBase(Stat->Attribute), 100.0f));
    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicActionAffixEligibilityTest,"Mythic.Itemization.Affixes.ActionEligibilityAndComposition",EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FMythicActionAffixEligibilityTest::RunTest(const FString&) {
    const FGameplayTag Melee = ACTION_REACH_MELEE;
    const FGameplayTag Ranged = ACTION_REACH_RANGED;
    const auto Fire=FGameplayTag::RequestGameplayTag(TEXT("Ability.Action.Element.Fire"));
    const auto Power=UMythicAttributeSet_Offense::GetPowerAttribute();
    FMythicActionAffixSnapshot Snapshot; Snapshot.NonEquipmentBases.Add(Power,100);
    const FGuid Item(1,2,3,4);
    auto Add=[&](int32 Id,float Value,FGameplayTagQuery Query) {
        auto State=MakeRankedState(FGuid(Id,0,0,0),Item,EMythicAffixStackingRule::HighestOverall,Value);
        State.TargetAttribute=Power;
        if (!Query.IsEmpty()) { State.Application.Scope=EMythicAffixApplicationScope::Action; State.Application.ActionQuery=Query; }
        Snapshot.Candidates.Add(State.RollGuid,State);
    };
    Add(1,3,{}); Add(2,5,FGameplayTagQuery::MakeQuery_MatchTag(Melee)); Add(3,9,FGameplayTagQuery::MakeQuery_MatchTag(Ranged));
    FGameplayTagContainer WholeAbility; WholeAbility.AddTag(Melee); WholeAbility.AddTag(Ranged);
    Add(4,99,FGameplayTagQuery::MakeQuery_MatchAllTags(WholeAbility));
    TMap<FGameplayAttribute,float> MeleeBases,RangedBases;
    auto *Weapon = NewObject<UAttackFragment>();
    FGameplayTagContainer Sweep;
    Weapon->AppendActionFacets(Sweep);
    TestTrue(TEXT("The default sweep is melee"), Sweep.HasTagExact(Melee));
    TestTrue(TEXT("melee equipment resolves"), Snapshot.Resolve(Sweep, WholeAbility, {}, MeleeBases));
    TestTrue(TEXT("ranged equipment resolves"),Snapshot.Resolve(Ranged.GetSingleTagContainer(),WholeAbility,{},RangedBases));
    TestEqual(TEXT("ineligible strongest affixes never suppress melee"),MeleeBases.FindRef(Power),105.0f);
    TestEqual(TEXT("ranged action selects its own strongest eligible affix"),RangedBases.FindRef(Power),109.0f);
    auto FireOnly=Snapshot.Candidates.FindChecked(FGuid(4,0,0,0)); FireOnly.Application.ActionQuery=FGameplayTagQuery::MakeQuery_MatchTag(Fire);
    Snapshot.Candidates[FireOnly.RollGuid]=FireOnly;
    TestTrue(TEXT("source state is a separate query domain"),Snapshot.Resolve(Melee.GetSingleTagContainer(),WholeAbility,Fire.GetSingleTagContainer(),MeleeBases));
    TestEqual(TEXT("fire on the source cannot turn a contact action into fire"),MeleeBases.FindRef(Power),105.0f);
    auto* Game=NewObject<UGameInstance>(GEngine); Game->InitializeStandalone(); ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    auto* Actor=Game->GetWorld()->SpawnActor<AActor>(); auto* ASC=NewObject<UMythicAbilitySystemComponent>(Actor);
    Actor->AddInstanceComponent(ASC); ASC->RegisterComponent(); ASC->InitAbilityActorInfo(Actor,Actor);
    ASC->AddAttributeSetSubobject(NewObject<UMythicAttributeSet_Offense>(Actor)); ASC->SetNumericAttributeBase(Power,100);
    const auto Equipment = MakeShared<FMythicEquippedAffixes>();
    Equipment->Conditional = Snapshot;
    ASC->SetWornGear(Equipment);
    FString Refusal;
    if (!TestTrue(TEXT("the character wears the item"), ASC->SetPermanentStats(
            {{FGuid(1, 0, 0, 0), Power, EGameplayModOp::AddBase, 3.f}}, Refusal))) return false;
    auto* Effect=NewObject<UGameplayEffect>(); Effect->DurationPolicy=EGameplayEffectDurationType::Infinite;
    auto& Mod=Effect->Modifiers.AddDefaulted_GetRef(); Mod.Attribute=Power; Mod.ModifierOp=EGameplayModOp::Multiplicitive;
    Mod.ModifierMagnitude=FGameplayEffectModifierMagnitude(FScalableFloat(2));
    ASC->ApplyGameplayEffectToSelf(Effect,1,ASC->MakeEffectContext());
    int32 Changes=0; const auto Listener=ASC->GetGameplayAttributeValueChangeDelegate(Power).AddLambda([&](const FOnAttributeChangeData&){++Changes;});
    const int32 EffectCount=ASC->GetActiveEffects(FGameplayEffectQuery()).Num();
    float MeleeValue=0,RangedValue=0;
    TestTrue(TEXT("The action evaluates its melee base without mutation"),FMythicAbilityActionSource::CaptureStat(ASC,Power,{},MeleeBases,MeleeValue));
    TestTrue(TEXT("The action evaluates its ranged base without mutation"),FMythicAbilityActionSource::CaptureStat(ASC,Power,{},RangedBases,RangedValue));
    TestEqual(TEXT("temporary multiplication applies above melee equipment"),MeleeValue,210.0f);
    TestEqual(TEXT("temporary multiplication applies above ranged equipment"),RangedValue,218.0f);
    const auto Stats = UMythicAbilitySystemComponent::PlayerStats(*ASC);
    if (!TestTrue(TEXT("the worn item has a permanent winner"),
            FMythicActionAffixSnapshot::SelectPermanent(Snapshot.Candidates, Equipment->ActiveRollGuids))) return false;
    TMap<FGameplayAttribute, float> Bases;
    const auto CheckAction = [&](const TCHAR *Label, const FGameplayTagContainer &Action, float Expected) {
        float Result = 0.f;
        TestTrue(Label, Stats->ResolveEquipment(Action, WholeAbility, {}, Bases)
            && Stats->Read(Power, Action, {}, Result, &Bases) && Result == Expected);
    };
    CheckAction(TEXT("the player and NPC agree on a melee bonus"), Sweep, MeleeValue);
    CheckAction(TEXT("the same item chooses its ranged roll"), Ranged.GetSingleTagContainer(), RangedValue);
    CheckAction(TEXT("an unrelated action keeps the permanent bonus"), {}, 206.f);
    TestTrue(TEXT("unchanged gear needs no replacement bases"), Bases.IsEmpty());
    Equipment->Conditional.Candidates.Remove(FGuid(2, 0, 0, 0));
    CheckAction(TEXT("removing the melee roll restores the underlying bonus"), Sweep, 206.f);
    CheckAction(TEXT("removing one roll preserves the ranged bonus"), Ranged.GetSingleTagContainer(), RangedValue);
    const int32 Settled = Changes;
    Equipment->ActiveRollGuids.Reset();
    Equipment->Conditional.Candidates.Remove(FGuid(1, 0, 0, 0));
    TestTrue(TEXT("the permanent roll comes off"), ASC->SetPermanentStats({}, Refusal));
    CheckAction(TEXT("an action-only item uses the current base before the multiplier"), Ranged.GetSingleTagContainer(), RangedValue);
    TestTrue(TEXT("the permanent roll goes back on"), ASC->SetPermanentStats(
        {{FGuid(1, 0, 0, 0), Power, EGameplayModOp::AddBase, 3.f}}, Refusal));
    Changes = Settled;
    FMythicGameplayEffectContext Swing;
    Swing.HitBases = MakeShared<TMap<FGameplayAttribute, float>>(MeleeBases);
    float Value = 0.f;
    TestTrue(TEXT("The sweep evaluates its conditional value"), Swing.ReadSource(*ASC, Power, Sweep, {}, Value));
    TestEqual(TEXT("The attack uses the same equipped base under the temporary multiplier"), Value, MeleeValue);
    Swing.HitBases.Reset();
    TestTrue(TEXT("The next attack can still read the live value"), Swing.ReadSource(*ASC, Power, Sweep, {}, Value));
    TestEqual(TEXT("No conditional roll carries into the next hit"), Value, 206.f);
    TestTrue(TEXT("Weapon affixes can affect the base weapon roll"),
        FMythicAbilityActionSource::CanModifyHit(UMythicAttributeSet_Offense::GetDamagePerHitAttribute()));
    TestEqual(TEXT("live equipment base is untouched"),ASC->GetNumericAttributeBase(Power),103.0f);
    TestEqual(TEXT("live aggregate is untouched"),ASC->GetNumericAttribute(Power),206.0f);
    TestEqual(TEXT("snapshot evaluation emitted no attribute change"),Changes,0);
    TestEqual(TEXT("snapshot evaluation added no gameplay effect"),ASC->GetActiveEffects(FGameplayEffectQuery()).Num(),EffectCount);
    ASC->GetGameplayAttributeValueChangeDelegate(Power).Remove(Listener);

    auto *Bonus = NewObject<UGameplayEffect>();
    Bonus->DurationPolicy = EGameplayEffectDurationType::Infinite;
    auto &Conditional = Bonus->Modifiers.AddDefaulted_GetRef();
    Conditional.Attribute = Power;
    Conditional.ModifierOp = EGameplayModOp::AddBase;
    Conditional.ModifierMagnitude = FGameplayEffectModifierMagnitude(FScalableFloat(10.f));
    Conditional.SourceTags.RequireTags.AddTag(Melee);
    const auto Grant = ASC->ApplyGameplayEffectToSelf(Bonus, 1.f, ASC->MakeEffectContext());
    TestEqual(TEXT("The melee bonus leaves the character sheet unchanged"), ASC->GetNumericAttribute(Power), 206.f);
    TestTrue(TEXT("The next melee contact gains the new bonus before multiplication"),
        Swing.ReadSource(*ASC, Power, Sweep, {}, Value) && Value == 226.f);
    TestTrue(TEXT("An ineligible action still has only the ordinary multiplier"),
        Swing.ReadSource(*ASC, Power, Ranged.GetSingleTagContainer(), {}, Value) && Value == 206.f);
    ASC->RemoveActiveGameplayEffect(Grant);
    TestTrue(TEXT("The next melee contact loses just the expired bonus"),
        Swing.ReadSource(*ASC, Power, Sweep, {}, Value) && Value == 206.f);
    TestTrue(TEXT("power feeds authored action damage"),FMythicAbilityActionSource::IsSupportedStat(Power));
    TestFalse(TEXT("health/armor-only strength is not an action source stat"),FMythicAbilityActionSource::IsSupportedStat(UMythicAttributeSet_Defense::GetStrengthAttribute()));
    TestFalse(TEXT("weapon rolls cannot replace ability action damage"),FMythicAbilityActionSource::IsSupportedStat(UMythicAttributeSet_Offense::GetDamagePerHitAttribute()));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicAffixCanonicalPreEncodingParityTest,
    "Mythic.Itemization.Affixes.CanonicalPreEncodingParity",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicAffixCanonicalPreEncodingParityTest::RunTest(const FString & /*Parameters*/) {
    const FPrimaryAssetId ProfileId(FPrimaryAssetType(TEXT("AffixProfile")), TEXT("Mixed\\Case_Weapon_Profile"));
    const FPrimaryAssetId DefinitionId(FPrimaryAssetType(TEXT("AffixDefinition")), TEXT("Sword/Tier\\Power_Strike"));

    TArray<uint8> CanonicalProfileBytes;
    TArray<uint8> CanonicalDefinitionBytes;
    if (!TestTrue(TEXT("canonical profile bytes encode"),
                  FMythicAffixRngFactory::EncodeCanonicalPrimaryAssetId(ProfileId, CanonicalProfileBytes))
        || !TestTrue(TEXT("canonical definition bytes encode"),
                     FMythicAffixRngFactory::EncodeCanonicalPrimaryAssetId(DefinitionId, CanonicalDefinitionBytes))) {
        return false;
    }

    const FGuid OriginGuid(0x11111111u, 0x22222222u, 0x33333333u, 0x44444444u);
    const FGuid PoolRowGuid(0x55555555u, 0x66666666u, 0x77777777u, 0x88888888u);
    for (const EMythicAffixRngPurpose Purpose : {
             EMythicAffixRngPurpose::SliceSelection,
             EMythicAffixRngPurpose::RowSelection,
             EMythicAffixRngPurpose::TierSelection,
             EMythicAffixRngPurpose::Magnitude}) {
        FMythicAffixRngV1 LegacyRng(0, 0);
        FMythicAffixRngV1 CanonicalRng(0, 0);
        TestTrue(TEXT("legacy substream builds"),
                 FMythicAffixRngFactory::BuildSubstream(
                     0x9ABCDEF012345678ULL, 1, ProfileId, OriginGuid, PoolRowGuid, DefinitionId, 2, 3, Purpose,
                     LegacyRng));
        TestTrue(TEXT("canonical substream builds"),
                 FMythicAffixRngFactory::BuildSubstreamCanonical(
                     0x9ABCDEF012345678ULL, 1, ProfileId, CanonicalProfileBytes, OriginGuid, PoolRowGuid, DefinitionId,
                     CanonicalDefinitionBytes, 2, 3, Purpose, CanonicalRng));
        for (int32 DrawIndex = 0; DrawIndex < 4; ++DrawIndex) {
            TestEqual(TEXT("canonical pre-encoded substream produces identical draws"),
                      CanonicalRng.NextUInt32(), LegacyRng.NextUInt32());
        }
    }

    UMythicAffixDefinition *DefObj0 = NewObject<UMythicAffixDefinition>(GetTransientPackage());
    UMythicAffixDefinition *DefObj1 = NewObject<UMythicAffixDefinition>(GetTransientPackage());
    UMythicAffixDefinition *DefObj2 = NewObject<UMythicAffixDefinition>(GetTransientPackage());
    DefObj0->AffixTag = UGameplayTagsManager::Get().RequestGameplayTag(TEXT("Itemization.Affix.Power"), true);
    DefObj1->AffixTag = UGameplayTagsManager::Get().RequestGameplayTag(TEXT("Itemization.Affix.Strength"), true);
    DefObj2->AffixTag = AFFIX_SOURCE_SIGNATURE;
    UMythicAffixDefinition *DefObjects[3] = {DefObj0, DefObj1, DefObj2};

    auto MakeProfile = [&](const bool bPopulateCanonicalBytes) {
        FCompiledAffixProfile Profile;
        Profile.ProfileId = ProfileId;
        if (bPopulateCanonicalBytes) {
            Profile.CanonicalProfileIdBytes = CanonicalProfileBytes;
        }
        Profile.ProfileRevision = 1;
        Profile.GameplayContentHash.Word0 = 1;
        Profile.Policy.PolicyId = FPrimaryAssetId(FPrimaryAssetType(TEXT("AffixRollPolicy")), TEXT("Default"));
        Profile.Policy.Revision = 1;
        Profile.Policy.AlgorithmVersion = 1;
        Profile.Policy.bDisallowDuplicateTargetStat = false;
        Profile.Policy.ShortfallMode = EMythicAffixShortfallMode::AllowPartial;

        FCompiledAffixRarityBudget &Budget = Profile.Policy.Budgets.Add(EItemRarity::Rare);
        Budget.Rarity = EItemRarity::Rare;
        Budget.RandomRollCount = 2;
        Budget.bUnlimitedMagnitudeBudget = true;
        const FGameplayTag RollGroup = AFFIX_ROLL_GROUP_PREFIX;
        Budget.RollGroupCaps.Add(RollGroup, 4);

        FCompiledAffixSlice &Slice = Profile.RandomSlices.AddDefaulted_GetRef();
        Slice.SliceGuid = OriginGuid;
        Slice.PoolId = FPrimaryAssetId(FPrimaryAssetType(TEXT("AffixPool")), TEXT("PrimaryPool"));
        Slice.PoolRevision = 1;
        Slice.SourceKind = AFFIX_SOURCE_EXPLICIT;
        Slice.Priority = 1;
        Slice.SliceWeight = 100;

        for (int32 RowIndex = 0; RowIndex < 3; ++RowIndex) {
            FCompiledAffixPoolRow &Row = Slice.Rows.AddDefaulted_GetRef();
            Row.PoolRowGuid = FGuid(0xA0000000u + RowIndex, 1u, 2u, 3u);
            Row.RowRevision = 1;
            Row.RollGroup = RollGroup;
            Row.SelectionWeight = 100 + RowIndex * 50;

            FCompiledAffixDefinition &Def = Row.Affix.Definition;
            Def.Definition.SetAsset(DefObjects[RowIndex]);
            Def.DefinitionId = DefObjects[RowIndex]->GetPrimaryAssetId();
            if (bPopulateCanonicalBytes) {
                FMythicAffixRngFactory::EncodeCanonicalPrimaryAssetId(
                    Def.DefinitionId, Def.CanonicalDefinitionIdBytes);
            }
            Def.TargetStatTag = FGameplayTag::RequestGameplayTag(FName(TEXT("Stat.Attribute.Armor")), true);
            Def.TargetAttribute = UMythicAttributeSet_Defense::GetArmorAttribute();
            Def.ModifierOp = EGameplayModOp::AddBase;
            Def.Application.Scope = EMythicAffixApplicationScope::Permanent;
            Def.Quantization.Mode = EMythicAffixQuantizationMode::Step;
            Def.Quantization.Step = 0.01f;

            FCompiledAffixTierProgression &Prog = Row.Affix.Progressions.AddDefaulted_GetRef();
            Prog.DeveloperName = TEXT("Core");
            Prog.SelectionPriority = 1;
            FCompiledAffixTier &Tier = Prog.Tiers.AddDefaulted_GetRef();
            Tier.TierRank = 1;
            Tier.TierWeight = FMythicAffixCompiler::FixedPointScale;
            Tier.MinItemLevel = 1;
            Tier.Magnitude.ScaleMode = EMythicAffixScaleMode::None;
            Tier.Magnitude.Min = 5.0f + RowIndex;
            Tier.Magnitude.Max = 15.0f + RowIndex;
        }
        return Profile;
    };

    const FCompiledAffixProfile PreEncodedProfile = MakeProfile(true);
    const FCompiledAffixProfile FallbackProfile = MakeProfile(false);
    FMythicAffixRollRequest Request;
    Request.ItemInstanceGuid = FGuid(0xCAFEBABEu, 0x1111u, 0x2222u, 0x3333u);
    Request.ProfileId = ProfileId;
    Request.ItemLevel = 10;
    Request.Rarity = EItemRarity::Rare;
    Request.Seed = 0x13579BDF2468ACE0ULL;
    Request.AlgorithmVersion = 1;

    TArray<FRolledAffix> OutPreEncodedNoTrace;
    TArray<FRolledAffix> OutPreEncodedTrace;
    TArray<FRolledAffix> OutFallbackNoTrace;
    FMythicAffixRollTrace RollTrace;
    TestTrue(TEXT("generate succeeds with canonical cache and no trace"),
             FMythicAffixGenerator::Generate(Request, PreEncodedProfile, OutPreEncodedNoTrace, nullptr));
    TestTrue(TEXT("generate succeeds with canonical cache and trace"),
             FMythicAffixGenerator::Generate(Request, PreEncodedProfile, OutPreEncodedTrace, &RollTrace));
    TestTrue(TEXT("generate succeeds without canonical cache"),
             FMythicAffixGenerator::Generate(Request, FallbackProfile, OutFallbackNoTrace, nullptr));
    TestEqual(TEXT("traced and untraced roll counts match"),
              OutPreEncodedNoTrace.Num(), OutPreEncodedTrace.Num());
    TestEqual(TEXT("pre-encoded and fallback roll counts match"),
              OutPreEncodedNoTrace.Num(), OutFallbackNoTrace.Num());
    TestEqual(TEXT("rare budget rolled 2 affixes"), OutPreEncodedNoTrace.Num(), 2);
    for (int32 Index = 0; Index < OutPreEncodedNoTrace.Num(); ++Index) {
        TestEqual(TEXT("trace vs no-trace RollGuid identical"),
                  OutPreEncodedNoTrace[Index].RollGuid, OutPreEncodedTrace[Index].RollGuid);
        TestEqual(TEXT("trace vs no-trace Magnitude identical"),
                  OutPreEncodedNoTrace[Index].Magnitude, OutPreEncodedTrace[Index].Magnitude);
        TestEqual(TEXT("pre-encoded vs fallback RollGuid identical"),
                  OutPreEncodedNoTrace[Index].RollGuid, OutFallbackNoTrace[Index].RollGuid);
        TestEqual(TEXT("pre-encoded vs fallback Magnitude identical"),
                  OutPreEncodedNoTrace[Index].Magnitude, OutFallbackNoTrace[Index].Magnitude);
    }
    return true;
}
#endif
