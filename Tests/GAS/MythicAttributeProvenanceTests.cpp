#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameplayEffect.h"
#include "Misc/ScopeExit.h"

#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/Effects/MythicVitalSchedule.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicAttributeProvenance.h"
#include "GAS/MythicTags_GAS.h"
#include "Player/MythicPlayerState.h"
#include "Tests/Combat/MythicTestBody.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UI/ViewModels/MythicStatDisplay.h"

#include <limits>

namespace {

const TCHAR *const ProvenanceCritBuffPath =
    TEXT("/Game/Mythic/GAS/Effects/Buffs/GE_Buff_CritChance.GE_Buff_CritChance_C");

bool ProvenanceBitEqual(const float A, const float B) {
    return FMemory::Memcmp(&A, &B, sizeof(float)) == 0;
}

UGameplayEffect *MakeProvenanceEffect() {
    UGameplayEffect *Effect = NewObject<UGameplayEffect>(GetTransientPackage());
    Effect->DurationPolicy = EGameplayEffectDurationType::Infinite;
    return Effect;
}

UGameplayEffect *MakeNamedProvenanceEffect(const TCHAR *Name) {
    return NewObject<UGameplayEffect>(GetTransientPackage(),
                                      MakeUniqueObjectName(GetTransientPackage(), UGameplayEffect::StaticClass(), Name));
}

FGameplayModifierInfo &AddProvenanceModifier(UGameplayEffect &Effect, const FGameplayAttribute &Attribute,
                                             const EGameplayModOp::Type Op, const float Magnitude) {
    FGameplayModifierInfo &Modifier = Effect.Modifiers.AddDefaulted_GetRef();
    Modifier.Attribute = Attribute;
    Modifier.ModifierOp = Op;
    Modifier.ModifierMagnitude = FGameplayEffectModifierMagnitude(FScalableFloat(Magnitude));
    return Modifier;
}

UE::MassAbilities::FEffectHandle HoldProvenanceEffect(UMythicCombatComponent &AbilitySystem, const UGameplayEffect &Effect,
                                                      const double Seconds = 0.0) {
    return FMythicVitalSchedule::ForPlayer(AbilitySystem)->Hold(AbilitySystem, FMythicHeldEffect(Effect, FTimespan::FromSeconds(Seconds)));
}

const FMythicAttributeTerm *FindProvenanceTerm(const FMythicAttributeBreakdown &Breakdown, const UGameplayEffect *Effect,
                                               const int32 ModifierIndex) {
    return Breakdown.Terms.FindByPredicate([Effect, ModifierIndex](const FMythicAttributeTerm &Term) {
        return Term.Definition == Effect && Term.ModifierIndex == ModifierIndex;
    });
}

bool ContainsProvenanceAttribute(const TArray<FMythicAttributeBreakdown> &Breakdowns, const FGameplayAttribute &Attribute) {
    return Breakdowns.ContainsByPredicate([&Attribute](const FMythicAttributeBreakdown &Breakdown) {
        return Breakdown.Attribute == Attribute;
    });
}

FMythicAttributeTerm &AddFormatTerm(FMythicAttributeBreakdown &Breakdown, const UGameplayEffect *Definition,
                                    const EGameplayModOp::Type Op, const float Magnitude, const float TimeRemaining) {
    FMythicAttributeTerm &Term = Breakdown.Terms.AddDefaulted_GetRef();
    Term.Op = Op;
    Term.Magnitude = Magnitude;
    Term.PerStackMagnitude = Magnitude;
    Term.StackCount = 1;
    Term.bCounts = true;
    Term.Definition = Definition;
    Term.ModifierIndex = 0;
    Term.TimeRemaining = TimeRemaining;
    return Term;
}

int32 FindProvenanceLine(const TArray<FString> &Lines, const FString &Needle) {
    return Lines.IndexOfByPredicate([&Needle](const FString &Line) { return Line.Contains(Needle); });
}

/** Every attribute stores what the reader evaluates, and every modifier of every held effect is exactly one term. */
void ExpectProvenanceReproduces(FAutomationTestBase &Test, UMythicCombatComponent &AbilitySystem,
                                const TCHAR *Stage) {
    TMap<const UGameplayEffect *, int32> Held;
    FMythicVitalSchedule::ForPlayer(AbilitySystem)->VisitEffects(AbilitySystem, [&](const FMythicPlayerEffect &Effect) {
        ++Held.FindOrAdd(Effect.Definition);
    });
    TArray<FGameplayAttribute> Attributes;
    AbilitySystem.GetAllAttributes(Attributes);
    TMap<TPair<const UGameplayEffect *, int32>, int32> Listed;
    for (const FGameplayAttribute &Attribute : Attributes) {
        FMythicAttributeBreakdown Read;
        const FString What = FString::Printf(TEXT("%s: %s"), Stage, *Attribute.GetName());
        if (!Test.TestTrue(What + TEXT(" reads"), AbilitySystem.ReadAttribute(Attribute, Read))) {
            continue;
        }
        Test.TestTrue(What + TEXT(" stored is the live value bit for bit"),
                      ProvenanceBitEqual(Read.Stored, AbilitySystem.GetNumericAttribute(Attribute)));
        for (const FMythicAttributeTerm &Term : Read.Terms) {
            Test.TestTrue(What + TEXT(" names the effect behind each change"), Term.Definition && Term.ModifierIndex != INDEX_NONE);
            ++Listed.FindOrAdd({Term.Definition, Term.ModifierIndex});
        }
    }
    for (const auto &[Definition, Copies] : Held) {
        for (int32 ModifierIndex = 0; ModifierIndex < Definition->Modifiers.Num(); ++ModifierIndex) {
            Test.TestEqual(FString::Printf(TEXT("%s: %s modifier %d appears once for each copy"), Stage,
                                           *Definition->GetName(), ModifierIndex),
                           Listed.FindRef({Definition, ModifierIndex}), Copies);
        }
    }
}

struct FProvenanceClampCase {
    UMythicAttributeSet *Set;
    FGameplayAttribute Attribute;
    float Evaluated;
    float Expected;
    const TCHAR *Reason;
};

} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicAttributeProvenanceReproducesTest,
    "Mythic.Stats.Provenance.Reproduces",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicAttributeProvenanceReproducesTest::RunTest(const FString &Parameters) {
    if (!TestNotNull(TEXT("engine is available"), GEngine)) {
        return false;
    }
    UGameInstance *GameInstance = NewObject<UGameInstance>(GEngine);
    GameInstance->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(GameInstance); };

    UWorld *World = GameInstance->GetWorld();
    UClass *BuffClass = LoadClass<UGameplayEffect>(nullptr, ProvenanceCritBuffPath);
    if (!TestNotNull(TEXT("standalone world exists"), World)
        || !TestNotNull(TEXT("the shipped crit buff loads"), BuffClass)) {
        return false;
    }

    if (!TestTrue(TEXT("the world starts"), World->SetGameMode(FURL()))) return false;
    World->InitializeActorsForPlay(FURL());
    auto *Player = World->SpawnActor<AMythicPlayerState>();
    if (!TestNotNull(TEXT("the player spawns"), Player)) return false;
    InitializeAbilityTestPlayer(Player);
    if (!TestNotNull(TEXT("the player has a body"), InitializeAbilityTestAvatar(Player))) return false;
    auto &AbilitySystem = *Player->GetCombatComponent();
    ExpectProvenanceReproduces(*this, AbilitySystem, TEXT("player"));

    constexpr float Chance = 0.1f;
    constexpr float Seconds = 5.0f;
    const auto &Buff = *BuffClass->GetDefaultObject<UGameplayEffect>();
    const auto Held = FMythicHeldEffect::Bind(Buff, 1.0f, [&](FGameplayTag Tag) {
        return Tag == GAS_SETBYCALLER_GENERIC ? &Chance : Tag == GAS_SETBYCALLER_DURATION ? &Seconds : nullptr;
    });
    if (!TestTrue(TEXT("a player can hold the crit buff"), Held.IsSet())) return false;
    // The buff does not stack, so two applications are two effects and each reads as its own timed term.
    for (int32 Copy = 0; Copy < 2; ++Copy) {
        TestTrue(TEXT("the crit buff applies"), FMythicVitalSchedule::ForPlayer(AbilitySystem)->Hold(AbilitySystem, *Held).IsValid());
    }
    FMythicAttributeBreakdown CriticalRead;
    if (TestTrue(TEXT("CriticalHitChance reads"),
                 AbilitySystem.ReadAttribute(UMythicAttributeSet_Offense::GetCriticalHitChanceAttribute(), CriticalRead))) {
        int32 Copies = 0;
        for (const FMythicAttributeTerm &Term : CriticalRead.Terms) {
            if (Term.Definition != &Buff) continue;
            ++Copies;
            TestTrue(TEXT("a buff reads the time it has left"), Term.TimeRemaining > 0.0f && Term.TimeRemaining <= Seconds);
        }
        TestEqual(TEXT("each buff reads as its own term"), Copies, 2);
    }
    ExpectProvenanceReproduces(*this, AbilitySystem, TEXT("buffed player"));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicAttributeProvenanceTermsTest,
    "Mythic.Stats.Provenance.Terms",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicAttributeProvenanceTermsTest::RunTest(const FString &Parameters) {
    if (!TestNotNull(TEXT("engine is available"), GEngine)) {
        return false;
    }
    UGameInstance *GameInstance = NewObject<UGameInstance>(GEngine);
    GameInstance->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(GameInstance); };

    UWorld *World = GameInstance->GetWorld();
    if (!TestNotNull(TEXT("standalone world exists"), World)) {
        return false;
    }
    AActor *Owner = World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("attribute owner spawned"), Owner)) {
        return false;
    }
    UMythicCombatComponent *AbilitySystem = FMythicTestBody::Give<UMythicAttributeSet_Life, UMythicAttributeSet_Defense, UMythicAttributeSet_Utility>(*Owner);
    FMythicTestBody::Join(*AbilitySystem);

    const FGameplayAttribute Armor = UMythicAttributeSet_Defense::GetArmorAttribute();
    const FGameplayAttribute Dodge = UMythicAttributeSet_Defense::GetDodgeChanceAttribute();
    const FGameplayAttribute FallDamage = UMythicAttributeSet_Defense::GetFallDamageTakenAttribute();
    const FGameplayAttribute Incoming = UMythicAttributeSet_Defense::GetIncomingDamageMultiplierAttribute();
    const FGameplayAttribute Cooldown = UMythicAttributeSet_Utility::GetCooldownReductionAttribute();
    AbilitySystem->SetNumericAttributeBase(Armor, 10.0f);

    UGameplayEffect *Ops = MakeProvenanceEffect();
    AddProvenanceModifier(*Ops, Armor, EGameplayModOp::AddBase, 5.0f);
    AddProvenanceModifier(*Ops, Armor, EGameplayModOp::MultiplyAdditive, 1.5f);
    AddProvenanceModifier(*Ops, Armor, EGameplayModOp::DivideAdditive, 2.0f);
    AddProvenanceModifier(*Ops, Armor, EGameplayModOp::MultiplyCompound, 1.25f);
    AddProvenanceModifier(*Ops, Armor, EGameplayModOp::AddFinal, 3.0f);

    UGameplayEffect *Stacked = MakeProvenanceEffect();
    Stacked->DurationPolicy = EGameplayEffectDurationType::HasDuration;
    PRAGMA_DISABLE_DEPRECATION_WARNINGS
    Stacked->StackingType = EGameplayEffectStackingType::AggregateByTarget;
    PRAGMA_ENABLE_DEPRECATION_WARNINGS
    Stacked->StackLimitCount = 5;
    Stacked->bFactorInStackCount = true;
    AddProvenanceModifier(*Stacked, Armor, EGameplayModOp::AddBase, 2.0f);
    // A multiplier folds its stacks around a bias of 1, so neither magnitude is the other times the stack count.
    AddProvenanceModifier(*Stacked, FallDamage, EGameplayModOp::MultiplyAdditive, 1.5f);
    constexpr int32 StackedMultiplierModifier = 1;

    if (!TestTrue(TEXT("the effect with every op is held"), HoldProvenanceEffect(*AbilitySystem, *Ops).IsValid())) return false;
    for (int32 Application = 0; Application < 3; ++Application) {
        if (!TestTrue(TEXT("another stack is held"), HoldProvenanceEffect(*AbilitySystem, *Stacked, 60.0).IsValid())) return false;
    }

    FMythicAttributeBreakdown ArmorRead;
    if (!TestTrue(TEXT("Armor reads"), AbilitySystem->ReadAttribute(Armor, ArmorRead))) {
        return false;
    }
    const float ArmorLive = AbilitySystem->GetNumericAttribute(Armor);
    TestEqual(TEXT("live Armor applies every counting op with stacks folded"), ArmorLive, 22.6875f);
    TestTrue(TEXT("stored Armor is the live value bit for bit"), ProvenanceBitEqual(ArmorRead.Stored, ArmorLive));
    TestEqual(TEXT("Armor's base belongs to the character"), static_cast<int32>(ArmorRead.BaseOrigin),
              static_cast<int32>(EMythicAttributeBaseOrigin::Character));

    for (int32 ModifierIndex = 0; ModifierIndex < Ops->Modifiers.Num(); ++ModifierIndex) {
        const FString What = FString::Printf(TEXT("all-op modifier %d"), ModifierIndex);
        const FMythicAttributeTerm *Term = FindProvenanceTerm(ArmorRead, Ops, ModifierIndex);
        if (TestNotNull(What + TEXT(" is listed"), Term)) {
            TestTrue(What + TEXT(" keeps its op"), Term->Op == Ops->Modifiers[ModifierIndex].ModifierOp);
            TestEqual(What + TEXT(" has one stack"), Term->StackCount, 1);
            TestTrue(What + TEXT(" counts"), Term->bCounts);
            TestEqual(What + TEXT(" reads as infinite"), Term->TimeRemaining, -1.0f);
        }
    }
    const FMythicAttributeTerm *StackedTerm = FindProvenanceTerm(ArmorRead, Stacked, 0);
    if (TestNotNull(TEXT("the stacked modifier is listed"), StackedTerm)) {
        TestEqual(TEXT("stacked term reads its stack count from the effect"), StackedTerm->StackCount, 3);
        TestEqual(TEXT("stacked term reads one stack's magnitude from the effect"), StackedTerm->PerStackMagnitude, 2.0f);
        TestEqual(TEXT("stacked term carries the folded magnitude"), StackedTerm->Magnitude, 6.0f);
        TestTrue(TEXT("stacked term counts"), StackedTerm->bCounts);
    }

    FMythicAttributeBreakdown FallRead;
    if (TestTrue(TEXT("FallDamageTaken reads"), AbilitySystem->ReadAttribute(FallDamage, FallRead))) {
        TestEqual(TEXT("three 1.5 stacks fold into one 2.5 multiplier"), AbilitySystem->GetNumericAttribute(FallDamage),
                  2.5f);
        const FMythicAttributeTerm *Term = FindProvenanceTerm(FallRead, Stacked, StackedMultiplierModifier);
        if (TestNotNull(TEXT("the stacked multiplier is listed"), Term)) {
            TestEqual(TEXT("stacked multiplier reads its stack count from the effect"), Term->StackCount, 3);
            TestEqual(TEXT("stacked multiplier reads one stack from the effect, not the folded value over stacks"),
                      Term->PerStackMagnitude, 1.5f);
            TestEqual(TEXT("stacked multiplier carries the folded value, not one stack times stacks"),
                      Term->Magnitude, 2.5f);
        }
    }

    TestEqual(TEXT("Armor lists no other term"), ArmorRead.Terms.Num(), Ops->Modifiers.Num() + 1);

    UGameplayEffect *Timed = MakeProvenanceEffect();
    Timed->DurationPolicy = EGameplayEffectDurationType::HasDuration;
    AddProvenanceModifier(*Timed, Incoming, EGameplayModOp::AddBase, 0.5f);
    HoldProvenanceEffect(*AbilitySystem, *Timed, 5.0);
    FMythicAttributeBreakdown TimedRead;
    if (TestTrue(TEXT("IncomingDamageMultiplier reads"), AbilitySystem->ReadAttribute(Incoming, TimedRead))) {
        const FMythicAttributeTerm *Term = FindProvenanceTerm(TimedRead, Timed, 0);
        if (TestNotNull(TEXT("the timed effect is listed"), Term)) {
            TestEqual(TEXT("a fresh timed effect reads its whole duration"), Term->TimeRemaining, 5.0f);
        }
    }
    FMythicTestBody::Advance(*World, 7.0);
    TestTrue(TEXT("an effect whose time is up leaves the breakdown"),
             AbilitySystem->ReadAttribute(Incoming, TimedRead) && TimedRead.Terms.IsEmpty());

    UGameplayEffect *FirstOverride = MakeProvenanceEffect();
    AddProvenanceModifier(*FirstOverride, Dodge, EGameplayModOp::Override, 1.5f);
    UGameplayEffect *SecondOverride = MakeProvenanceEffect();
    AddProvenanceModifier(*SecondOverride, Dodge, EGameplayModOp::Override, 0.25f);
    UGameplayEffect *DodgeAdd = MakeProvenanceEffect();
    AddProvenanceModifier(*DodgeAdd, Dodge, EGameplayModOp::AddBase, 0.1f);
    for (const auto *Effect : {FirstOverride, SecondOverride, DodgeAdd}) HoldProvenanceEffect(*AbilitySystem, *Effect);

    FMythicAttributeBreakdown DodgeRead;
    if (!TestTrue(TEXT("DodgeChance reads"), AbilitySystem->ReadAttribute(Dodge, DodgeRead))) {
        return false;
    }
    const float DodgeLive = AbilitySystem->GetNumericAttribute(Dodge);
    TestTrue(TEXT("stored DodgeChance is the live value bit for bit"), ProvenanceBitEqual(DodgeRead.Stored, DodgeLive));
    TestEqual(TEXT("the winning Override sets the evaluated value"), DodgeRead.Evaluated, 1.5f);
    TestEqual(TEXT("the probability clamp caps the stored value"), DodgeRead.Stored, 1.0f);
    TestEqual(TEXT("the clamp names its rule"), DodgeRead.ClampReason, FName(TEXT("probability")));
    TestEqual(TEXT("DodgeChance base is the set default"), static_cast<int32>(DodgeRead.BaseOrigin),
              static_cast<int32>(EMythicAttributeBaseOrigin::SetDefault));

    const FMythicAttributeTerm *First = FindProvenanceTerm(DodgeRead, FirstOverride, 0);
    const FMythicAttributeTerm *Second = FindProvenanceTerm(DodgeRead, SecondOverride, 0);
    const FMythicAttributeTerm *Add = FindProvenanceTerm(DodgeRead, DodgeAdd, 0);
    if (TestNotNull(TEXT("first Override is listed"), First) && TestNotNull(TEXT("second Override is listed"), Second)
        && TestNotNull(TEXT("flat add is listed"), Add)) {
        TestTrue(TEXT("the first Override wins"), First->bOverrideWinner && First->bCounts);
        TestFalse(TEXT("the later Override neither wins nor counts"), Second->bOverrideWinner || Second->bCounts);
        TestFalse(TEXT("the flat add does not count under a winning Override"), Add->bCounts);
    }

    // No effect names CooldownReduction, so the reader takes the base-only path and must still apply the clamp.
    AbilitySystem->SetNumericAttributeBase(Cooldown, 0.9f);
    FMythicAttributeBreakdown CooldownRead;
    if (TestTrue(TEXT("CooldownReduction reads"), AbilitySystem->ReadAttribute(Cooldown, CooldownRead))) {
        const float CooldownLive = AbilitySystem->GetNumericAttribute(Cooldown);
        TestEqual(TEXT("a preserved base stays above its cap"), CooldownRead.Base, 0.9f);
        TestTrue(TEXT("base-only stored CooldownReduction is the live value bit for bit"),
                 ProvenanceBitEqual(CooldownRead.Stored, CooldownLive));
        TestEqual(TEXT("the live value is capped by MaxCooldownReduction"), CooldownLive,
                  AbilitySystem->GetNumericAttribute(UMythicAttributeSet_Utility::GetMaxCooldownReductionAttribute()));
        TestEqual(TEXT("the cap names its maximum"), CooldownRead.ClampReason, FName(TEXT("max MaxCooldownReduction")));
        TestEqual(TEXT("a bounded current is state"), static_cast<int32>(CooldownRead.BaseOrigin),
                  static_cast<int32>(EMythicAttributeBaseOrigin::State));
        TestEqual(TEXT("no term is invented"), CooldownRead.Terms.Num(), 0);
    }

    TArray<FMythicAttributeBreakdown> Modified;
    AbilitySystem->ReadModifiedAttributes(Modified);
    TestTrue(TEXT("modified list holds Armor"), ContainsProvenanceAttribute(Modified, Armor));
    TestTrue(TEXT("modified list holds DodgeChance"), ContainsProvenanceAttribute(Modified, Dodge));
    TestTrue(TEXT("modified list holds the clamped CooldownReduction"), ContainsProvenanceAttribute(Modified, Cooldown));
    TestFalse(TEXT("modified list skips an untouched attribute"),
              ContainsProvenanceAttribute(Modified, UMythicAttributeSet_Defense::GetBurnResistanceAttribute()));
    for (const FMythicAttributeBreakdown &Breakdown : Modified) {
        TestTrue(FString::Printf(TEXT("%s stored is the live value bit for bit"), *Breakdown.Attribute.GetName()),
                 ProvenanceBitEqual(Breakdown.Stored, AbilitySystem->GetNumericAttribute(Breakdown.Attribute)));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicAttributeProvenanceFormatTest,
    "Mythic.Stats.Provenance.Format",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicAttributeProvenanceFormatTest::RunTest(const FString &Parameters) {
    const UGameplayEffect *Gear = MakeNamedProvenanceEffect(TEXT("ProvenanceFormatGear"));
    const UGameplayEffect *Final = MakeNamedProvenanceEffect(TEXT("ProvenanceFormatFinal"));
    const UGameplayEffect *Talent = MakeNamedProvenanceEffect(TEXT("ProvenanceFormatTalent"));
    const UGameplayEffect *Weapon = MakeNamedProvenanceEffect(TEXT("ProvenanceFormatWeapon"));

    FMythicAttributeBreakdown Breakdown;
    Breakdown.Attribute = UMythicAttributeSet_Offense::GetCriticalHitChanceAttribute();
    Breakdown.Base = 0.05f;
    Breakdown.BaseOrigin = EMythicAttributeBaseOrigin::SetDefault;
    Breakdown.Evaluated = 2.074f;
    Breakdown.Stored = 1.0f;
    Breakdown.ClampReason = FName(TEXT("probability"));

    // Listed against the order they apply in, so the formatter has to sort the rows itself.
    AddFormatTerm(Breakdown, Final, EGameplayModOp::AddFinal, 0.5f, 0.0f);
    AddFormatTerm(Breakdown, Gear, EGameplayModOp::MultiplyCompound, 1.25f, -1.0f);
    constexpr int32 TalentStacks = 20;
    for (int32 Stack = 0; Stack < TalentStacks; ++Stack) {
        AddFormatTerm(Breakdown, Talent, EGameplayModOp::AddBase, 0.1f, Stack % 2 ? 4.6f : 4.1f);
    }
    AddFormatTerm(Breakdown, Weapon, EGameplayModOp::AddBase, 0.024f, -1.0f);

    TArray<FMythicAttributeTermGroup> Groups;
    MythicStatDisplay::GroupAttributeTerms(Breakdown.Terms, Groups);
    TestEqual(TEXT("each source reads as one group"), Groups.Num(), 4);
    const FMythicAttributeTermGroup *TalentGroup =
        Groups.FindByPredicate([&Breakdown, Talent](const FMythicAttributeTermGroup &Group) {
            return Breakdown.Terms[Group.First].Definition == Talent;
        });
    if (TestNotNull(TEXT("the talent terms form a group"), TalentGroup)) {
        TestEqual(TEXT("the talent group holds every stack"), TalentGroup->Count, TalentStacks);
        TestEqual(TEXT("the talent group keeps its shortest time left"), TalentGroup->MinTimeRemaining, 4.1f);
        TestEqual(TEXT("the talent group keeps its longest time left"), TalentGroup->MaxTimeRemaining, 4.6f);
    }

    TArray<FString> Lines;
    MythicStatDisplay::AppendBreakdownLines(Breakdown, Breakdown.Stored, Lines);
    TestEqual(TEXT("header, base, one line per group, evaluated and clamp"), Lines.Num(), 8);
    const int32 TalentLine = FindProvenanceLine(Lines, MythicStatDisplay::DescribeEffectName(Talent));
    const int32 WeaponLine = FindProvenanceLine(Lines, MythicStatDisplay::DescribeEffectName(Weapon));
    const int32 GearLine = FindProvenanceLine(Lines, MythicStatDisplay::DescribeEffectName(Gear));
    const int32 FinalLine = FindProvenanceLine(Lines, MythicStatDisplay::DescribeEffectName(Final));
    if (!TestTrue(TEXT("every group has a line"), TalentLine != INDEX_NONE && WeaponLine != INDEX_NONE
                  && GearLine != INDEX_NONE && FinalLine != INDEX_NONE)) {
        return false;
    }
    TestTrue(TEXT("twenty talent stacks collapse into one counted line"), Lines[TalentLine].Contains(TEXT(" x20 ")));
    TestTrue(TEXT("the collapsed line spans its shortest to longest time left"),
             Lines[TalentLine].Contains(TEXT("4.1-4.6 s left")));
    TestTrue(TEXT("a permanent effect reads permanent"), Lines[WeaponLine].Contains(TEXT("permanent")));
    TestTrue(TEXT("an expired effect reads no time left"), Lines[FinalLine].Contains(TEXT("0.0 s left")));
    TestTrue(TEXT("flat adds come before the more multiplier"), TalentLine < GearLine && WeaponLine < GearLine);
    TestTrue(TEXT("a final add comes after the multiplier"), GearLine < FinalLine);
    TestTrue(TEXT("the evaluated total follows every term"),
             Lines.Num() > 1 && Lines[Lines.Num() - 2].Contains(TEXT("evaluated")) && FinalLine < Lines.Num() - 2);
    TestTrue(TEXT("the clamp closes the breakdown"), Lines.Last().Contains(TEXT("probability")));

    const FString Summary = MythicStatDisplay::DescribeBreakdownSummary(Breakdown, Breakdown.Stored);
    TestTrue(TEXT("the summary names the evaluated value it clamped"), Summary.Contains(TEXT("evaluated 2.074")));
    TestTrue(TEXT("the summary names the clamp rule"), Summary.Contains(TEXT("clamp: probability")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicAttributeProvenanceClampReasonsTest,
    "Mythic.Stats.Provenance.ClampReasons",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicAttributeProvenanceClampReasonsTest::RunTest(const FString &Parameters) {
    UMythicAttributeSet_Offense *Offense = NewObject<UMythicAttributeSet_Offense>(GetTransientPackage());
    UMythicAttributeSet_Life *Life = NewObject<UMythicAttributeSet_Life>(GetTransientPackage());
    UMythicAttributeSet_Defense *Defense = NewObject<UMythicAttributeSet_Defense>(GetTransientPackage());
    const FGameplayAttribute Critical = UMythicAttributeSet_Offense::GetCriticalHitChanceAttribute();
    const FGameplayAttribute MaxShield = UMythicAttributeSet_Defense::GetMaxShieldAttribute();
    const FGameplayAttribute MaxHealth = UMythicAttributeSet_Life::GetMaxHealthAttribute();
    const FGameplayAttribute Armor = UMythicAttributeSet_Defense::GetArmorAttribute();

    const FProvenanceClampCase Cases[] = {
        {Offense, Critical, 1.7f, 1.0f, TEXT("probability")},
        {Offense, Critical, -0.2f, 0.0f, TEXT("probability")},
        {Offense, Critical, 0.3f, 0.3f, nullptr},
        {Defense, MaxShield, 50.0f, 50.0f, nullptr},
        {Defense, MaxShield, -5.0f, 0.0f, TEXT("non-negative")},
        {Defense, MaxShield, std::numeric_limits<float>::quiet_NaN(), 0.0f, TEXT("not finite")},
        {Life, MaxHealth, 0.25f, 1.0f, TEXT("floor")},
        {Defense, Armor, -3.0f, 0.0f, TEXT("non-negative")},
        {Defense, Armor, 4.0f, 4.0f, nullptr},
    };
    for (const FProvenanceClampCase &Case : Cases) {
        const FString What = FString::Printf(TEXT("%s from %g"), *Case.Attribute.GetName(), Case.Evaluated);
        float ThroughGas = Case.Evaluated;
        Case.Set->PreAttributeChange(Case.Attribute, ThroughGas);
        FName Reason;
        const float Clamped = Case.Set->ClampCurrentValue(Case.Attribute, Case.Evaluated, &Reason);
        TestTrue(What + TEXT(" clamps exactly as PreAttributeChange stores"), ProvenanceBitEqual(Clamped, ThroughGas));
        TestEqual(What + TEXT(" lands on the expected value"), Clamped, Case.Expected);
        TestEqual(*(What + TEXT(" names its rule")), Reason, Case.Reason ? FName(Case.Reason) : FName());
    }
    return true;
}

#endif
