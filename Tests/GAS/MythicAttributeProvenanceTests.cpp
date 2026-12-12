#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameplayEffect.h"
#include "GameplayEffectComponents/TargetTagRequirementsGameplayEffectComponent.h"
#include "Misc/ScopeExit.h"

#include "AI/NPCs/MythicNPCCharacter.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicAttributeProvenance.h"
#include "GAS/MythicTags_GAS.h"
#include "Settings/MythicDeveloperSettings.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UI/ViewModels/MythicStatDisplay.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/Entity/MythicEntityPresentationTags.h"
#include "World/LivingWorld/LivingWorldSettings.h"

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

FActiveGameplayEffectHandle ApplyProvenanceEffect(UAbilitySystemComponent &AbilitySystem, const UGameplayEffect &Effect) {
    const FGameplayEffectSpec Spec(&Effect, AbilitySystem.MakeEffectContext(), 1.0f);
    return AbilitySystem.ApplyGameplayEffectSpecToSelf(Spec);
}

int32 CountProvenanceTerms(const FMythicAttributeBreakdown &Breakdown, const FActiveGameplayEffectHandle Handle,
                           const int32 ModifierIndex) {
    int32 Count = 0;
    for (const FMythicAttributeTerm &Term : Breakdown.Terms) {
        Count += Term.Handle == Handle && Term.ModifierIndex == ModifierIndex ? 1 : 0;
    }
    return Count;
}

const FMythicAttributeTerm *FindProvenanceTerm(const FMythicAttributeBreakdown &Breakdown,
                                               const FActiveGameplayEffectHandle Handle, const int32 ModifierIndex) {
    return Breakdown.Terms.FindByPredicate([Handle, ModifierIndex](const FMythicAttributeTerm &Term) {
        return Term.Handle == Handle && Term.ModifierIndex == ModifierIndex;
    });
}

bool ContainsProvenanceAttribute(const TArray<FMythicAttributeBreakdown> &Breakdowns, const FGameplayAttribute &Attribute) {
    return Breakdowns.ContainsByPredicate([&Attribute](const FMythicAttributeBreakdown &Breakdown) {
        return Breakdown.Attribute == Attribute;
    });
}

FMythicAttributeTerm &AddFormatTerm(FMythicAttributeBreakdown &Breakdown, const UGameplayEffect *Definition,
                                    const EGameplayModOp::Type Op, const uint8 Channel, const float Magnitude,
                                    const float TimeRemaining) {
    FMythicAttributeTerm &Term = Breakdown.Terms.AddDefaulted_GetRef();
    Term.Op = Op;
    Term.Channel = Channel;
    Term.Magnitude = Magnitude;
    Term.PerStackMagnitude = Magnitude;
    Term.StackCount = 1;
    Term.bCounts = true;
    Term.bQualified = true;
    Term.Definition = Definition;
    Term.ModifierIndex = 0;
    Term.TimeRemaining = TimeRemaining;
    return Term;
}

int32 FindProvenanceLine(const TArray<FString> &Lines, const FString &Needle) {
    return Lines.IndexOfByPredicate([&Needle](const FString &Line) { return Line.Contains(Needle); });
}

/** Every attribute stores what the reader evaluates, and every modifier of every active effect is exactly one term. */
void ExpectProvenanceReproduces(FAutomationTestBase &Test, UMythicAbilitySystemComponent &AbilitySystem,
                                const TCHAR *Stage) {
    TArray<FGameplayAttribute> Attributes;
    AbilitySystem.GetAllAttributes(Attributes);
    TArray<FMythicAttributeBreakdown> Reads;
    for (const FGameplayAttribute &Attribute : Attributes) {
        FMythicAttributeBreakdown &Read = Reads.AddDefaulted_GetRef();
        const FString What = FString::Printf(TEXT("%s: %s"), Stage, *Attribute.GetName());
        if (!Test.TestTrue(What + TEXT(" reads"), AbilitySystem.ReadAttribute(Attribute, Read))) {
            continue;
        }
        Test.TestTrue(What + TEXT(" stored is the live value bit for bit"),
                      ProvenanceBitEqual(Read.Stored, AbilitySystem.GetNumericAttribute(Attribute)));
        for (const FMythicAttributeTerm &Term : Read.Terms) {
            Test.TestTrue(What + TEXT(" lists only modifiers of active effects"),
                          Term.ModifierIndex != INDEX_NONE && AbilitySystem.GetActiveGameplayEffect(Term.Handle));
        }
    }

    for (const FActiveGameplayEffect &Effect : &AbilitySystem.GetActiveGameplayEffects()) {
        const UGameplayEffect *Definition = Effect.Spec.Def;
        // Periodic modifiers execute into the base, so no aggregator ever holds them.
        if (!Definition || Effect.Spec.GetPeriod() > UGameplayEffect::NO_PERIOD) {
            continue;
        }
        for (int32 ModifierIndex = 0; ModifierIndex < Definition->Modifiers.Num(); ++ModifierIndex) {
            if (!AbilitySystem.HasAttributeSetForAttribute(Definition->Modifiers[ModifierIndex].Attribute)) {
                continue;
            }
            int32 Count = 0;
            for (const FMythicAttributeBreakdown &Read : Reads) {
                Count += CountProvenanceTerms(Read, Effect.Handle, ModifierIndex);
            }
            Test.TestEqual(FString::Printf(TEXT("%s: %s modifier %d appears exactly once"), Stage,
                                           *GetNameSafe(Definition), ModifierIndex),
                           Count, 1);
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
    const UMythicLivingWorldSettings *LivingWorld = GetDefault<UMythicDeveloperSettings>()->LivingWorldSettings.LoadSynchronous();
    UClass *PawnClass = LivingWorld ? LivingWorld->EmbodiedNPCClass.LoadSynchronous() : nullptr;
    UClass *BuffClass = LoadClass<UGameplayEffect>(nullptr, ProvenanceCritBuffPath);
    if (!TestNotNull(TEXT("standalone world exists"), World)
        || !TestNotNull(TEXT("the shipped NPC body class loads"), PawnClass)
        || !TestNotNull(TEXT("the shipped crit buff loads"), BuffClass)) {
        return false;
    }

    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AMythicNPCCharacter *NPC = World->SpawnActor<AMythicNPCCharacter>(PawnClass, FTransform::Identity, Spawn);
    UMythicAbilitySystemComponent *AbilitySystem =
        NPC ? Cast<UMythicAbilitySystemComponent>(NPC->GetAbilitySystemComponent()) : nullptr;
    // This world skips map start, so GAS finds the pawn's attribute sets only once its component initializes.
    if (AbilitySystem && !AbilitySystem->HasBeenInitialized()) {
        AbilitySystem->InitializeComponent();
    }
    if (NPC && !NPC->HasActorBegunPlay()) {
        NPC->DispatchBeginPlay();
    }
    UMythicEntityPresentationComponent *Presentation =
        NPC ? NPC->GetEntityPresentationComponent_Implementation() : nullptr;
    if (!TestNotNull(TEXT("the dummy spawns with a Mythic ability system"), AbilitySystem)
        || !TestNotNull(TEXT("the dummy carries its presentation component"), Presentation)) {
        return false;
    }

    FMythicPublicIdentitySnapshot Identity;
    Identity.PublicKindTag = MythicEntityPresentationTags::EntityKindHumanoid;
    const FMythicEntityId EntityId = FMythicEntityId::FromAuthorityGuid(
        EMythicEntityDomain::Runtime, FGuid(0x20500001u, 0x20500002u, 0x20500003u, 0x20500004u));
    if (!TestTrue(TEXT("the authority prepares the dummy's embodiment"),
                  Presentation->AuthorityPrepareEmbodiment(EntityId, Identity))
        || !TestTrue(TEXT("the dummy commits its authored defaults, derivation and scaling"),
                     NPC->ActivatePreparedEmbodiment())) {
        return false;
    }
    ExpectProvenanceReproduces(*this, *AbilitySystem, TEXT("committed dummy"));

    // Two applications of the non-stacking buff are two effects, so each must read as its own timed term.
    FActiveGameplayEffectHandle Buffs[2];
    for (FActiveGameplayEffectHandle &Buff : Buffs) {
        const FGameplayEffectSpecHandle Spec =
            AbilitySystem->MakeOutgoingSpec(BuffClass, 1.0f, AbilitySystem->MakeEffectContext());
        Spec.Data->SetSetByCallerMagnitude(GAS_SETBYCALLER_GENERIC, 0.1f);
        Spec.Data->SetSetByCallerMagnitude(GAS_SETBYCALLER_DURATION, 5.0f);
        Buff = AbilitySystem->ApplyGameplayEffectSpecToSelf(*Spec.Data.Get());
        TestTrue(TEXT("the crit buff applies"), Buff.IsValid());
    }
    FMythicAttributeBreakdown CriticalRead;
    if (TestTrue(TEXT("CriticalHitChance reads"),
                 AbilitySystem->ReadAttribute(UMythicAttributeSet_Offense::GetCriticalHitChanceAttribute(),
                                              CriticalRead))) {
        for (const FActiveGameplayEffectHandle &Buff : Buffs) {
            const FMythicAttributeTerm *Term = CriticalRead.Terms.FindByPredicate(
                [&Buff](const FMythicAttributeTerm &Candidate) { return Candidate.Handle == Buff; });
            if (TestNotNull(TEXT("each buff reads as its own term"), Term)) {
                TestTrue(TEXT("a buff reads the time it has left"),
                         Term->TimeRemaining > 0.0f && Term->TimeRemaining <= 5.0f);
            }
        }
    }
    ExpectProvenanceReproduces(*this, *AbilitySystem, TEXT("buffed dummy"));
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
    UMythicAbilitySystemComponent *AbilitySystem = NewObject<UMythicAbilitySystemComponent>(Owner);
    AbilitySystem->RegisterComponent();
    AbilitySystem->InitAbilityActorInfo(Owner, Owner);
    AbilitySystem->AddAttributeSetSubobject(NewObject<UMythicAttributeSet_Defense>(Owner));
    AbilitySystem->AddAttributeSetSubobject(NewObject<UMythicAttributeSet_Utility>(Owner));

    const FGameplayAttribute Armor = UMythicAttributeSet_Defense::GetArmorAttribute();
    const FGameplayAttribute Dodge = UMythicAttributeSet_Defense::GetDodgeChanceAttribute();
    const FGameplayAttribute FallDamage = UMythicAttributeSet_Defense::GetFallDamageTakenAttribute();
    const FGameplayAttribute Incoming = UMythicAttributeSet_Defense::GetIncomingDamageMultiplierAttribute();
    const FGameplayAttribute Cooldown = UMythicAttributeSet_Utility::GetCooldownReductionAttribute();
    AbilitySystem->SetNumericAttributeBase(Armor, 10.0f);

    // Every op on one attribute. The last modifier requires a source tag the live evaluation never carries.
    UGameplayEffect *Ops = MakeProvenanceEffect();
    AddProvenanceModifier(*Ops, Armor, EGameplayModOp::AddBase, 5.0f);
    AddProvenanceModifier(*Ops, Armor, EGameplayModOp::MultiplyAdditive, 1.5f);
    AddProvenanceModifier(*Ops, Armor, EGameplayModOp::DivideAdditive, 2.0f);
    AddProvenanceModifier(*Ops, Armor, EGameplayModOp::MultiplyCompound, 1.25f);
    AddProvenanceModifier(*Ops, Armor, EGameplayModOp::AddFinal, 3.0f);
    AddProvenanceModifier(*Ops, Armor, EGameplayModOp::AddBase, 100.0f).SourceTags.RequireTags.AddTag(GAS_STATE_DEAD);
    constexpr int32 GatedOpsModifier = 5;

    UGameplayEffect *Stacked = MakeProvenanceEffect();
    PRAGMA_DISABLE_DEPRECATION_WARNINGS
    Stacked->StackingType = EGameplayEffectStackingType::AggregateByTarget;
    PRAGMA_ENABLE_DEPRECATION_WARNINGS
    Stacked->StackLimitCount = 5;
    Stacked->bFactorInStackCount = true;
    AddProvenanceModifier(*Stacked, Armor, EGameplayModOp::AddBase, 2.0f);
    // A multiplier folds its stacks around a bias of 1, so neither magnitude is the other times the stack count.
    AddProvenanceModifier(*Stacked, FallDamage, EGameplayModOp::MultiplyAdditive, 1.5f);
    constexpr int32 StackedMultiplierModifier = 1;

    UGameplayEffect *Inhibited = MakeProvenanceEffect();
    Inhibited->FindOrAddComponent<UTargetTagRequirementsGameplayEffectComponent>()
        .OngoingTagRequirements.RequireTags.AddTag(GAS_STATE_DEAD);
    AddProvenanceModifier(*Inhibited, Armor, EGameplayModOp::AddBase, 50.0f);

    const FActiveGameplayEffectHandle OpsHandle = ApplyProvenanceEffect(*AbilitySystem, *Ops);
    FActiveGameplayEffectHandle StackedHandle;
    for (int32 Application = 0; Application < 3; ++Application) {
        StackedHandle = ApplyProvenanceEffect(*AbilitySystem, *Stacked);
    }
    const FActiveGameplayEffectHandle InhibitedHandle = ApplyProvenanceEffect(*AbilitySystem, *Inhibited);

    const FActiveGameplayEffect *StackedEffect = AbilitySystem->GetActiveGameplayEffect(StackedHandle);
    const FActiveGameplayEffect *InhibitedEffect = AbilitySystem->GetActiveGameplayEffect(InhibitedHandle);
    if (!TestNotNull(TEXT("all-op effect is active"), AbilitySystem->GetActiveGameplayEffect(OpsHandle))
        || !TestNotNull(TEXT("stacked effect is active"), StackedEffect)
        || !TestNotNull(TEXT("inhibited effect is active"), InhibitedEffect)
        || !TestEqual(TEXT("stacked effect holds three stacks"), StackedEffect->Spec.GetStackCount(), 3)
        || !TestTrue(TEXT("tag-gated effect is inhibited"), InhibitedEffect->bIsInhibited)) {
        return false;
    }

    FMythicAttributeBreakdown ArmorRead;
    if (!TestTrue(TEXT("Armor reads"), AbilitySystem->ReadAttribute(Armor, ArmorRead))) {
        return false;
    }
    const float ArmorLive = AbilitySystem->GetNumericAttribute(Armor);
    TestEqual(TEXT("live Armor applies every counting op with stacks folded"), ArmorLive, 22.6875f);
    TestTrue(TEXT("stored Armor is the live value bit for bit"), ProvenanceBitEqual(ArmorRead.Stored, ArmorLive));
    TestEqual(TEXT("Armor base moved off the set default"), static_cast<int32>(ArmorRead.BaseOrigin),
              static_cast<int32>(EMythicAttributeBaseOrigin::Unexplained));

    for (int32 ModifierIndex = 0; ModifierIndex < Ops->Modifiers.Num(); ++ModifierIndex) {
        const FString What = FString::Printf(TEXT("all-op modifier %d"), ModifierIndex);
        TestEqual(What + TEXT(" appears exactly once"), CountProvenanceTerms(ArmorRead, OpsHandle, ModifierIndex), 1);
        if (const FMythicAttributeTerm *Term = FindProvenanceTerm(ArmorRead, OpsHandle, ModifierIndex)) {
            TestTrue(What + TEXT(" keeps its op"), Term->Op == Ops->Modifiers[ModifierIndex].ModifierOp);
            TestEqual(What + TEXT(" has one stack"), Term->StackCount, 1);
            TestTrue(What + TEXT(" counts unless tag-gated"), Term->bCounts == (ModifierIndex != GatedOpsModifier));
            TestEqual(What + TEXT(" reads as infinite"), Term->TimeRemaining, -1.0f);
        }
    }
    if (const FMythicAttributeTerm *GatedTerm = FindProvenanceTerm(ArmorRead, OpsHandle, GatedOpsModifier)) {
        TestFalse(TEXT("tag-gated modifier is unqualified"), GatedTerm->bQualified);
    }

    TestEqual(TEXT("stacked modifier appears exactly once"), CountProvenanceTerms(ArmorRead, StackedHandle, 0), 1);
    if (const FMythicAttributeTerm *Term = FindProvenanceTerm(ArmorRead, StackedHandle, 0)) {
        TestEqual(TEXT("stacked term reads its stack count from the effect"), Term->StackCount, 3);
        TestEqual(TEXT("stacked term reads one stack's magnitude from the effect"), Term->PerStackMagnitude, 2.0f);
        TestEqual(TEXT("stacked term carries the folded magnitude"), Term->Magnitude, 6.0f);
        TestTrue(TEXT("stacked term counts"), Term->bCounts);
    }

    FMythicAttributeBreakdown FallRead;
    if (TestTrue(TEXT("FallDamageTaken reads"), AbilitySystem->ReadAttribute(FallDamage, FallRead))) {
        TestEqual(TEXT("three 1.5 stacks fold into one 2.5 multiplier"), AbilitySystem->GetNumericAttribute(FallDamage),
                  2.5f);
        TestEqual(TEXT("stacked multiplier appears exactly once"),
                  CountProvenanceTerms(FallRead, StackedHandle, StackedMultiplierModifier), 1);
        if (const FMythicAttributeTerm *Term = FindProvenanceTerm(FallRead, StackedHandle, StackedMultiplierModifier)) {
            TestEqual(TEXT("stacked multiplier reads its stack count from the effect"), Term->StackCount, 3);
            TestEqual(TEXT("stacked multiplier reads one stack from the effect, not the folded value over stacks"),
                      Term->PerStackMagnitude, 1.5f);
            TestEqual(TEXT("stacked multiplier carries the aggregator's fold, not one stack times stacks"),
                      Term->Magnitude, 2.5f);
        }
    }

    TestEqual(TEXT("inhibited modifier appears exactly once"), CountProvenanceTerms(ArmorRead, InhibitedHandle, 0), 1);
    if (const FMythicAttributeTerm *Term = FindProvenanceTerm(ArmorRead, InhibitedHandle, 0)) {
        TestTrue(TEXT("inhibited term is marked inhibited"), Term->bInhibited);
        TestFalse(TEXT("inhibited term does not count"), Term->bCounts);
        TestEqual(TEXT("inhibited term shows what it would add"), Term->Magnitude, 50.0f);
    }
    TestEqual(TEXT("Armor lists no other term"), ArmorRead.Terms.Num(), Ops->Modifiers.Num() + 2);

    // The world never ticks here, so the duration timer cannot remove the effect once its time has passed.
    UGameplayEffect *Timed = MakeProvenanceEffect();
    Timed->DurationPolicy = EGameplayEffectDurationType::HasDuration;
    Timed->DurationMagnitude = FGameplayEffectModifierMagnitude(FScalableFloat(5.0f));
    AddProvenanceModifier(*Timed, Incoming, EGameplayModOp::AddBase, 0.5f);
    const FActiveGameplayEffectHandle TimedHandle = ApplyProvenanceEffect(*AbilitySystem, *Timed);
    FMythicAttributeBreakdown TimedRead;
    if (TestTrue(TEXT("IncomingDamageMultiplier reads"), AbilitySystem->ReadAttribute(Incoming, TimedRead))) {
        if (const FMythicAttributeTerm *Term = FindProvenanceTerm(TimedRead, TimedHandle, 0)) {
            TestEqual(TEXT("a fresh timed effect reads its whole duration"), Term->TimeRemaining, 5.0f);
        }
    }
    World->TimeSeconds += 7.0;
    if (TestTrue(TEXT("IncomingDamageMultiplier reads past the duration"),
                 AbilitySystem->ReadAttribute(Incoming, TimedRead))) {
        const FMythicAttributeTerm *Term = FindProvenanceTerm(TimedRead, TimedHandle, 0);
        if (TestNotNull(TEXT("an expired effect awaiting removal is still listed"), Term)) {
            TestEqual(TEXT("an expired effect reads no time left, not infinite"), Term->TimeRemaining, 0.0f);
        }
        TArray<FString> Lines;
        MythicStatDisplay::AppendBreakdownLines(TimedRead, AbilitySystem->GetNumericAttribute(Incoming), Lines);
        TestEqual(TEXT("an expired effect never prints as permanent"), FindProvenanceLine(Lines, TEXT("permanent")),
                  static_cast<int32>(INDEX_NONE));
    }
    World->TimeSeconds -= 7.0;
    AbilitySystem->RemoveActiveGameplayEffect(TimedHandle);

    // Applied first, the gated Override shows the winner is the first qualified Override, not the first listed.
    UGameplayEffect *GatedOverride = MakeProvenanceEffect();
    AddProvenanceModifier(*GatedOverride, Dodge, EGameplayModOp::Override, 0.9f)
        .SourceTags.RequireTags.AddTag(GAS_STATE_DEAD);
    UGameplayEffect *FirstOverride = MakeProvenanceEffect();
    AddProvenanceModifier(*FirstOverride, Dodge, EGameplayModOp::Override, 1.5f);
    UGameplayEffect *SecondOverride = MakeProvenanceEffect();
    AddProvenanceModifier(*SecondOverride, Dodge, EGameplayModOp::Override, 0.25f);
    UGameplayEffect *DodgeAdd = MakeProvenanceEffect();
    AddProvenanceModifier(*DodgeAdd, Dodge, EGameplayModOp::AddBase, 0.1f);
    const FActiveGameplayEffectHandle GatedHandle = ApplyProvenanceEffect(*AbilitySystem, *GatedOverride);
    const FActiveGameplayEffectHandle FirstHandle = ApplyProvenanceEffect(*AbilitySystem, *FirstOverride);
    const FActiveGameplayEffectHandle SecondHandle = ApplyProvenanceEffect(*AbilitySystem, *SecondOverride);
    const FActiveGameplayEffectHandle AddHandle = ApplyProvenanceEffect(*AbilitySystem, *DodgeAdd);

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

    const FMythicAttributeTerm *Gated = FindProvenanceTerm(DodgeRead, GatedHandle, 0);
    const FMythicAttributeTerm *First = FindProvenanceTerm(DodgeRead, FirstHandle, 0);
    const FMythicAttributeTerm *Second = FindProvenanceTerm(DodgeRead, SecondHandle, 0);
    const FMythicAttributeTerm *Add = FindProvenanceTerm(DodgeRead, AddHandle, 0);
    if (TestNotNull(TEXT("gated Override is listed"), Gated) && TestNotNull(TEXT("first Override is listed"), First)
        && TestNotNull(TEXT("second Override is listed"), Second) && TestNotNull(TEXT("flat add is listed"), Add)) {
        TestTrue(TEXT("the first qualified Override wins"), First->bOverrideWinner && First->bCounts);
        TestFalse(TEXT("the unqualified Override neither wins nor counts"), Gated->bOverrideWinner || Gated->bCounts);
        TestTrue(TEXT("the later Override qualifies"), Second->bQualified);
        TestFalse(TEXT("the later Override neither wins nor counts"), Second->bOverrideWinner || Second->bCounts);
        TestTrue(TEXT("the flat add qualifies"), Add->bQualified);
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
    const UGameplayEffect *Channeled = MakeNamedProvenanceEffect(TEXT("ProvenanceFormatChanneled"));
    const UGameplayEffect *Talent = MakeNamedProvenanceEffect(TEXT("ProvenanceFormatTalent"));
    const UGameplayEffect *Weapon = MakeNamedProvenanceEffect(TEXT("ProvenanceFormatWeapon"));

    FMythicAttributeBreakdown Breakdown;
    Breakdown.Attribute = UMythicAttributeSet_Offense::GetCriticalHitChanceAttribute();
    Breakdown.Base = 0.05f;
    Breakdown.BaseOrigin = EMythicAttributeBaseOrigin::SetDefault;
    Breakdown.Evaluated = 2.074f;
    Breakdown.Stored = 1.0f;
    Breakdown.ClampReason = FName(TEXT("probability"));

    // Listed against engine order and across channels, so the formatter has to sort the rows itself.
    AddFormatTerm(Breakdown, Gear, EGameplayModOp::MultiplyCompound, 0, 1.25f, -1.0f);
    AddFormatTerm(Breakdown, Channeled, EGameplayModOp::AddBase, 1, 0.5f, 0.0f);
    constexpr int32 TalentStacks = 20;
    for (int32 Stack = 0; Stack < TalentStacks; ++Stack) {
        AddFormatTerm(Breakdown, Talent, EGameplayModOp::AddBase, 0, 0.1f, Stack % 2 ? 4.6f : 4.1f);
    }
    AddFormatTerm(Breakdown, Weapon, EGameplayModOp::AddBase, 0, 0.024f, -1.0f);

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
    TestEqual(TEXT("header, base, two channel rows, one line per group, evaluated and clamp"), Lines.Num(), 10);
    const int32 FirstChannel = Lines.IndexOfByKey(FString(TEXT("  channel 0")));
    const int32 SecondChannel = Lines.IndexOfByKey(FString(TEXT("  channel 1")));
    const int32 TalentLine = FindProvenanceLine(Lines, MythicStatDisplay::DescribeEffectName(Talent));
    const int32 WeaponLine = FindProvenanceLine(Lines, MythicStatDisplay::DescribeEffectName(Weapon));
    const int32 GearLine = FindProvenanceLine(Lines, MythicStatDisplay::DescribeEffectName(Gear));
    const int32 ChanneledLine = FindProvenanceLine(Lines, MythicStatDisplay::DescribeEffectName(Channeled));
    if (!TestTrue(TEXT("every channel and group has a line"),
                  FirstChannel != INDEX_NONE && SecondChannel != INDEX_NONE && TalentLine != INDEX_NONE
                      && WeaponLine != INDEX_NONE && GearLine != INDEX_NONE && ChanneledLine != INDEX_NONE)) {
        return false;
    }
    TestTrue(TEXT("twenty talent stacks collapse into one counted line"), Lines[TalentLine].Contains(TEXT(" x20 ")));
    TestTrue(TEXT("the collapsed line spans its shortest to longest time left"),
             Lines[TalentLine].Contains(TEXT("4.1-4.6 s left")));
    TestTrue(TEXT("a permanent effect reads permanent"), Lines[WeaponLine].Contains(TEXT("permanent")));
    TestTrue(TEXT("an expired effect reads no time left"), Lines[ChanneledLine].Contains(TEXT("0.0 s left")));
    TestTrue(TEXT("the first channel opens before its terms"), FirstChannel < TalentLine && FirstChannel < WeaponLine);
    TestTrue(TEXT("flat adds come before the more multiplier"), TalentLine < GearLine && WeaponLine < GearLine);
    TestTrue(TEXT("the second channel follows every first-channel term"),
             GearLine < SecondChannel && SecondChannel < ChanneledLine);
    TestTrue(TEXT("the evaluated total follows the last channel"),
             Lines.Num() > 1 && Lines[Lines.Num() - 2].Contains(TEXT("evaluated")) && ChanneledLine < Lines.Num() - 2);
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
    const FGameplayAttribute Health = UMythicAttributeSet_Life::GetHealthAttribute();
    const FGameplayAttribute MaxHealth = UMythicAttributeSet_Life::GetMaxHealthAttribute();
    const FGameplayAttribute Armor = UMythicAttributeSet_Defense::GetArmorAttribute();
    const float HealthCap = Life->GetMaxHealth();

    const FProvenanceClampCase Cases[] = {
        {Offense, Critical, 1.7f, 1.0f, TEXT("probability")},
        {Offense, Critical, -0.2f, 0.0f, TEXT("probability")},
        {Offense, Critical, 0.3f, 0.3f, nullptr},
        {Life, Health, HealthCap + 50.0f, HealthCap, TEXT("max MaxHealth")},
        {Life, Health, -5.0f, 0.0f, TEXT("non-negative")},
        {Life, Health, std::numeric_limits<float>::quiet_NaN(), 0.0f, TEXT("not finite")},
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
