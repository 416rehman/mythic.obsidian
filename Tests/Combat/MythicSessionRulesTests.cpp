#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AbilitySystemComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameplayEffect.h"
#include "GameplayTagsManager.h"
#include "Misc/ScopeExit.h"
#include "ScalableFloat.h"
#include "TimerManager.h"
#include "UObject/UnrealType.h"

#include "GAS/Abilities/MythicAnimNotify_SphereOverlap.h"
#include "GAS/Abilities/MythicGameplayAbility.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Proficiencies.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicCombatRelationship.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "Settings/MythicCombatSettings.h"
#include "GAS/MythicTags_GAS.h"
#include "GameModes/MythicGameMode.h"
#include "GameModes/MythicTags_Session.h"
#include "Knowledge/MythicBestiaryEntry.h"
#include "Knowledge/MythicCodexRegistry.h"
#include "Knowledge/MythicCodexComponent.h"
#include "Knowledge/MythicCodexTypes.h"
#include "Knowledge/MythicTags_Knowledge.h"
#include "Player/MythicCharacter_Player.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "Player/Proficiency/ProficiencyComponent.h"
#include "Player/Proficiency/ProficiencyDefinition.h"
#include "Settings/MythicSessionSettings.h"
#include "Stats/MythicStatDefinition.h"
#include "Subsystem/SaveSystem/World/WorldData.h"
#include "Tests/Combat/MythicSessionRulesTestGameState.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UI/Settings/MythicSettingDefinition.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Harvesting/MythicHarvestClaimMembershipSubsystem.h"

namespace {
using ERel = EMythicCombatRelation;
using FRules = FMythicCombatRelationshipRules;

const TCHAR *RelationName(ERel Relation) {
    switch (Relation) {
        case ERel::Self: return TEXT("Self");
        case ERel::SameParty: return TEXT("SameParty");
        case ERel::OwnedCompanion: return TEXT("OwnedCompanion");
        case ERel::OtherPlayer: return TEXT("OtherPlayer");
        case ERel::NPC: return TEXT("NPC");
    }
    return TEXT("Unknown");
}

/** A standalone world with the concrete GameState installed, torn down the way every ability fixture is. */
struct FSessionRulesWorld {
    UGameInstance *Game = nullptr;
    UWorld *World = nullptr;
    AMythicGameState *GameState = nullptr;

    ~FSessionRulesWorld() {
        if (Game) {
            DestroyOwnedAbilityTestWorld(Game);
        }
    }

    bool Build(FAutomationTestBase &Test) {
        Game = NewObject<UGameInstance>(GEngine);
        Game->InitializeStandalone();
        World = Game->GetWorld();
        GameState = MythicSessionFixture::Install(World);
        return Test.TestNotNull(TEXT("standalone world exists"), World)
            && Test.TestNotNull(TEXT("the session-rules GameState installs"), GameState);
    }
};

/** A production player: real PlayerState, real possessed avatar, attributes pinned so a hit is deterministic. */
struct FSessionRulesPlayer {
    AMythicPlayerState *State = nullptr;
    AMythicCharacter_Player *Avatar = nullptr;
    UMythicAbilitySystemComponent *ASC = nullptr;
    FString Key;

    bool IsReady() const { return State && Avatar && ASC && !Key.IsEmpty(); }
};

constexpr float FullHealth = 1000.0f;

FSessionRulesPlayer SpawnProductionPlayer(UWorld *World) {
    FSessionRulesPlayer Out;
    Out.State = World->SpawnActor<AMythicPlayerState>();
    if (!Out.State) {
        return Out;
    }
    InitializeAbilityTestPlayer(Out.State);
    Out.Avatar = InitializeAbilityTestAvatar(Out.State);
    Out.ASC = Out.State->GetMythicAbilitySystemComponent();
    Out.Key = Out.State->GetCanonicalPlayerKey();
    if (Out.ASC) {
        Out.ASC->SetNumericAttributeBase(UMythicAttributeSet_Life::GetMaxHealthAttribute(), FullHealth);
        UMythicAttributeSet_Life::SeedHealth(*Out.ASC, FullHealth);
        UMythicAttributeSet_Defense::SeedShield(*Out.ASC, 0.0f);
        Out.ASC->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetDodgeChanceAttribute(), 0.0f);
        Out.ASC->SetNumericAttributeBase(UMythicAttributeSet_Defense::GetIncomingDamageMultiplierAttribute(), 1.0f);
        Out.ASC->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetOutgoingDamageMultiplierAttribute(), 1.0f);
        Out.ASC->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetPowerAttribute(), 1.0f);
        Out.ASC->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetDamagePerHitAttribute(), 10.0f);
    }
    return Out;
}

float HealthOf(const UAbilitySystemComponent *ASC) {
    return ASC->GetSet<UMythicAttributeSet_Life>()->GetHealth();
}

/** A lethal hit downs a player-controlled pawn while the co-op down state is on and kills anything else. */
bool IsDownedOrDead(const UAbilitySystemComponent *ASC) {
    return ASC->HasMatchingGameplayTag(GAS_STATE_DEAD) || ASC->HasMatchingGameplayTag(GAS_STATE_DOWNED);
}

/** Moves the fixture world one frame: the timer manager refuses a second tick inside one engine frame. */
void AdvanceWorld(UWorld *World, float Seconds) {
    ++GFrameCounter;
    World->GetTimerManager().Tick(Seconds);
}

void AdvanceClock(UWorld *World, float Seconds) {
    if (UMythicClockSubsystem *Clock = World->GetSubsystem<UMythicClockSubsystem>()) {
        if (Seconds > 0.0f) {
            Clock->Restore(Clock->GetWorldTime() + static_cast<double>(Seconds), false);
        }
    }
    World->Tick(LEVELTICK_All, 0.0f);
}

void RefillHealth(UAbilitySystemComponent *ASC) {
    UMythicAttributeSet_Life::SeedHealth(*ASC, FullHealth);
}

UGameplayEffect *MakeInstantModifier(const FGameplayAttribute &Attribute, float Magnitude) {
    UGameplayEffect *Effect = NewObject<UGameplayEffect>(GetTransientPackage());
    Effect->DurationPolicy = EGameplayEffectDurationType::Instant;
    FGameplayModifierInfo Mod;
    Mod.Attribute = Attribute;
    Mod.ModifierOp = EGameplayModOp::Additive;
    Mod.ModifierMagnitude = FGameplayEffectModifierMagnitude(FScalableFloat(Magnitude));
    Effect->Modifiers.Add(Mod);
    return Effect;
}

void ApplyInstantModifier(UAbilitySystemComponent *Source, UAbilitySystemComponent *Target,
                          const FGameplayAttribute &Attribute, float Magnitude) {
    Source->ApplyGameplayEffectToTarget(MakeInstantModifier(Attribute, Magnitude), Target, 1.0f,
                                        Source->MakeEffectContext());
}

/** Applies a class through the source's own context, the way a weapon or a Blueprint damage container does. */
void ApplyEffectClass(UAbilitySystemComponent *Source, UAbilitySystemComponent *Target,
                      TSubclassOf<UGameplayEffect> Class) {
    const FGameplayEffectSpecHandle Spec = Source->MakeOutgoingSpec(Class, 1.0f, Source->MakeEffectContext());
    if (Spec.IsValid()) {
        Source->ApplyGameplayEffectSpecToTarget(*Spec.Data, Target);
    }
}

bool HealthDropped(UAbilitySystemComponent *Target, TFunctionRef<void()> Hit) {
    RefillHealth(Target);
    Hit();
    const bool bDropped = HealthOf(Target) < FullHealth - KINDA_SMALL_NUMBER;
    RefillHealth(Target);
    return bDropped;
}

bool JoinSameParty(UWorld *World, const FString &KeyA, const FString &KeyB) {
    UMythicHarvestClaimMembershipSubsystem *Membership = World->GetSubsystem<UMythicHarvestClaimMembershipSubsystem>();
    if (!Membership) {
        return false;
    }
    const TArray<FString> Keys = {KeyA, KeyB};
    FGuid PartyA, PartyB;
    return Membership->ReplacePartyMembers(FGuid::NewGuid(), Membership->GetLatestRosterRevision() + 1, Keys)
        && Membership->TryResolveParty(KeyA, PartyA) && Membership->TryResolveParty(KeyB, PartyB) && PartyA == PartyB;
}

/** A roster entry pointing at the real combat attribute, so a granted kill reward lands somewhere readable. */
UProficiencyDefinition *MakeCombatProficiencyDefinition() {
    UMythicStatDefinition *Stat = NewObject<UMythicStatDefinition>();
    Stat->StatTag = FGameplayTag::RequestGameplayTag(FName(TEXT("Stat.Attribute.CombatProficiency")));
    Stat->Attribute = UMythicAttributeSet_Proficiencies::GetCombatProficiencyAttribute();
    UProficiencyDefinition *Definition = NewObject<UProficiencyDefinition>();
    Definition->TrackTag = FGameplayTag::RequestGameplayTag(FName(TEXT("Proficiency.Combat")));
    Definition->ProgressStat.SetAsset(Stat);
    return Definition;
}

const UMythicSettingsCatalog *LoadSettingsCatalog() {
    return LoadObject<UMythicSettingsCatalog>(nullptr, TEXT("/Game/Mythic/UI/Settings/DA_SettingsCatalog.DA_SettingsCatalog"));
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSessionRulesHarmMatrixTest,
    "Mythic.Combat.SessionRules.HarmMatrix",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSessionRulesHarmMatrixTest::RunTest(const FString &Parameters) {
    struct FHarmCase {
        ERel Relation;
        bool bFriendlyFire;
        bool bPvP;
        bool bExpected;
    };
    // Self and NPC always; party and companion follow friendly fire; another player follows PvP.
    const FHarmCase HarmCases[] = {
        {ERel::Self, false, false, true}, {ERel::Self, true, false, true},
        {ERel::Self, false, true, true}, {ERel::Self, true, true, true},
        {ERel::NPC, false, false, true}, {ERel::NPC, true, false, true},
        {ERel::NPC, false, true, true}, {ERel::NPC, true, true, true},
        {ERel::SameParty, false, false, false}, {ERel::SameParty, true, false, true},
        {ERel::SameParty, false, true, false}, {ERel::SameParty, true, true, true},
        {ERel::OwnedCompanion, false, false, false}, {ERel::OwnedCompanion, true, false, true},
        {ERel::OwnedCompanion, false, true, false}, {ERel::OwnedCompanion, true, true, true},
        {ERel::OtherPlayer, false, false, false}, {ERel::OtherPlayer, true, false, false},
        {ERel::OtherPlayer, false, true, true}, {ERel::OtherPlayer, true, true, true},
    };
    int32 HarmChecked = 0;
    for (const FHarmCase &Case : HarmCases) {
        TestEqual(FString::Printf(TEXT("%s FF=%d PvP=%d -> harm %s"), RelationName(Case.Relation), Case.bFriendlyFire,
                                  Case.bPvP, Case.bExpected ? TEXT("allowed") : TEXT("refused")),
                  FRules::IsHarmAllowed(Case.Relation, Case.bFriendlyFire, Case.bPvP), Case.bExpected);
        ++HarmChecked;
    }

    struct FHostileCase {
        ERel Relation;
        bool bPvP;
        bool bExpected;
    };
    // Friendly fire is spill, never enmity: only another player under PvP is a target. NPC hostility is the AI's call.
    const FHostileCase HostileCases[] = {
        {ERel::Self, false, false}, {ERel::Self, true, false},
        {ERel::SameParty, false, false}, {ERel::SameParty, true, false},
        {ERel::OwnedCompanion, false, false}, {ERel::OwnedCompanion, true, false},
        {ERel::OtherPlayer, false, false}, {ERel::OtherPlayer, true, true},
        {ERel::NPC, false, false}, {ERel::NPC, true, false},
    };
    int32 HostileChecked = 0;
    for (const FHostileCase &Case : HostileCases) {
        TestEqual(FString::Printf(TEXT("%s PvP=%d -> %s"), RelationName(Case.Relation), Case.bPvP,
                                  Case.bExpected ? TEXT("hostile") : TEXT("not hostile")),
                  FRules::IsTargetHostile(Case.Relation, Case.bPvP), Case.bExpected);
        ++HostileChecked;
    }

    struct FKeyCase {
        const TCHAR *Name;
        bool bSameActor;
        const TCHAR *SourceKey;
        const TCHAR *TargetKey;
        bool bSourceIsPlayerPawn;
        bool bTargetIsPlayerPawn;
        bool bSameParty;
        ERel Expected;
    };
    // Equal keys are Self only between two player pawns; every other pairing under one key is friendly-fire spill.
    const FKeyCase KeyCases[] = {
        {TEXT("same actor is Self before any key is read"), true, TEXT(""), TEXT(""), false, false, false, ERel::Self},
        {TEXT("unowned source is NPC"), false, TEXT(""), TEXT("b"), false, true, true, ERel::NPC},
        {TEXT("unowned target is NPC"), false, TEXT("a"), TEXT(""), true, false, true, ERel::NPC},
        {TEXT("equal keys on two player pawns are Self"), false, TEXT("a"), TEXT("a"), true, true, false, ERel::Self},
        {TEXT("a player hitting its own companion is an owned companion"), false, TEXT("a"), TEXT("a"), true, false, false, ERel::OwnedCompanion},
        {TEXT("a companion hitting its own leader is an owned companion"), false, TEXT("a"), TEXT("a"), false, true, false, ERel::OwnedCompanion},
        {TEXT("a companion hitting its leader's other companion is an owned companion"), false, TEXT("a"), TEXT("a"), false, false, false, ERel::OwnedCompanion},
        {TEXT("different keys in one party are SameParty"), false, TEXT("a"), TEXT("b"), true, true, true, ERel::SameParty},
        {TEXT("different keys in no party are OtherPlayer"), false, TEXT("a"), TEXT("b"), true, true, false, ERel::OtherPlayer},
        {TEXT("another player's companion is OtherPlayer"), false, TEXT("a"), TEXT("b"), true, false, false, ERel::OtherPlayer},
        {TEXT("a companion hitting another player is OtherPlayer"), false, TEXT("a"), TEXT("b"), false, true, false, ERel::OtherPlayer},
    };
    int32 KeysChecked = 0;
    for (const FKeyCase &Case : KeyCases) {
        const ERel Actual = FRules::RelationFromKeys(Case.bSameActor, Case.SourceKey, Case.TargetKey,
                                                     Case.bSourceIsPlayerPawn, Case.bTargetIsPlayerPawn, Case.bSameParty);
        TestTrue(FString::Printf(TEXT("%s (got %s)"), Case.Name, RelationName(Actual)), Actual == Case.Expected);
        ++KeysChecked;
    }

    AddInfo(FString::Printf(TEXT("%d harm cases, %d hostility cases, %d relation cases checked"), HarmChecked,
                            HostileChecked, KeysChecked));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSessionRulesContractTest,
    "Mythic.Combat.SessionRules.Contract",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSessionRulesContractTest::RunTest(const FString &Parameters) {
    const UMythicSessionSettings &Settings = *GetDefault<UMythicSessionSettings>();

    struct FAuthoredRule {
        FGameplayTag Id;
        const TCHAR *Name;
        float Default;
    };
    const FAuthoredRule Expected[] = {
        {SESSION_RULE_FRIENDLYFIRE, TEXT("FriendlyFire"), 0.0f},
        {SESSION_RULE_PVP, TEXT("PvP"), 0.0f},
        {SESSION_RULE_SHAREDPARTY, TEXT("SharedParty"), 1.0f},
    };
    TestEqual(TEXT("the authored table holds exactly the three shipped rules"), Settings.Rules.Rules.Num(),
              static_cast<int32>(UE_ARRAY_COUNT(Expected)));
    int32 RulesChecked = 0;
    for (const FAuthoredRule &Row : Expected) {
        const FMythicSessionRuleDefinition *Def = FMythicSessionRules::FindDefinition(Settings.Rules, Row.Id);
        if (!TestNotNull(FString::Printf(TEXT("%s is authored"), Row.Name), Def)) {
            continue;
        }
        ++RulesChecked;
        // Zero tolerance: a drifted default is a silent rebalance of every session that ever starts.
        TestEqual(FString::Printf(TEXT("%s keeps its exact authored default"), Row.Name), Def->DefaultValue, Row.Default, 0.0f);
        TestTrue(FString::Printf(TEXT("%s is a toggle"), Row.Name), Def->Kind == EMythicSessionRuleKind::Toggle);
        TestEqual(FString::Printf(TEXT("%s floors at 0"), Row.Name), Def->MinValue, 0.0f, 0.0f);
        TestEqual(FString::Printf(TEXT("%s caps at 1"), Row.Name), Def->MaxValue, 1.0f, 0.0f);
        TestTrue(FString::Printf(TEXT("%s persists with the world"), Row.Name), Def->bPersistsWithWorld);
        TestFalse(FString::Printf(TEXT("%s has a label"), Row.Name), Def->Label.IsEmpty());
        TestTrue(FString::Printf(TEXT("%s lives under Session.Rule"), Row.Name), Def->Id.MatchesTag(SESSION_RULE));
        // IsValid() on a native tag says nothing about registration; ask the manager.
        TestTrue(FString::Printf(TEXT("%s is registered with the tag manager"), Row.Name),
                 UGameplayTagsManager::Get().RequestGameplayTag(Def->Id.GetTagName(), false).IsValid());
    }
    TSet<FGameplayTag> Seen;
    for (const FMythicSessionRuleDefinition &Def : Settings.Rules.Rules) {
        TestFalse(FString::Printf(TEXT("%s is authored once"), *Def.Id.ToString()), Seen.Contains(Def.Id));
        Seen.Add(Def.Id);
    }
    TestTrue(TEXT("the listen host is the admin by default"), Settings.bListenHostIsAdmin);
    TestEqual(TEXT("the rule-write budget ships at eight per second"), Settings.MaxRuleWritesPerSecond, 8);
    TestTrue(TEXT("no admin net id ships in the default config"), Settings.DedicatedServerAdminNetIds.IsEmpty());

    for (const TCHAR *IniTag : {TEXT("Settings.Category.Session"), TEXT("Settings.Requires.SessionAdmin")}) {
        TestTrue(FString::Printf(TEXT("%s is registered"), IniTag),
                 UGameplayTagsManager::Get().RequestGameplayTag(FName(IniTag), false).IsValid());
    }

    const FProperty *RulesProperty = FindFProperty<FProperty>(UMythicSessionSettings::StaticClass(), TEXT("Rules"));
    if (TestNotNull(TEXT("Rules is reflected on the settings class"), RulesProperty)) {
        TestTrue(TEXT("Rules is config-backed and designer-editable"), RulesProperty->HasAllPropertyFlags(CPF_Config | CPF_Edit));
    }

    const FProperty *LiveTable = FindFProperty<FProperty>(AMythicGameState::StaticClass(), TEXT("SessionRules"));
    if (TestNotNull(TEXT("the GameState carries the live table"), LiveTable)) {
        TestTrue(TEXT("the live table replicates"), LiveTable->HasAnyPropertyFlags(CPF_Net));
        TestFalse(TEXT("the live table is not itself a save field"), LiveTable->HasAnyPropertyFlags(CPF_SaveGame));
    }
    const FProperty *SaveField = FindFProperty<FProperty>(FSerializedWorldData::StaticStruct(), TEXT("SessionRules"));
    if (TestNotNull(TEXT("the world save carries a rules field"), SaveField)) {
        TestTrue(TEXT("the world save rules field is SaveGame"), SaveField->HasAnyPropertyFlags(CPF_SaveGame));
    }
    const FProperty *AdminBit = FindFProperty<FProperty>(AMythicPlayerState::StaticClass(), TEXT("bSessionAdmin"));
    if (TestNotNull(TEXT("the PlayerState carries the admin bit"), AdminBit)) {
        TestTrue(TEXT("the admin bit replicates"), AdminBit->HasAnyPropertyFlags(CPF_Net));
    }

    // The authority setters are C++ only. A Blueprint-callable setter would be a client-callable free write.
    TestNull(TEXT("AuthoritySetSessionRule is not a UFUNCTION"),
             AMythicGameState::StaticClass()->FindFunctionByName(TEXT("AuthoritySetSessionRule")));
    TestNull(TEXT("AuthorityRestoreSessionRules is not a UFUNCTION"),
             AMythicGameState::StaticClass()->FindFunctionByName(TEXT("AuthorityRestoreSessionRules")));
    TestNull(TEXT("AuthoritySetSessionAdmin is not a UFUNCTION"),
             AMythicPlayerState::StaticClass()->FindFunctionByName(TEXT("AuthoritySetSessionAdmin")));
    const UFunction *Reader = AMythicGameState::StaticClass()->FindFunctionByName(TEXT("GetSessionRule"));
    if (TestNotNull(TEXT("the same lookup finds the pure reader"), Reader)) {
        TestTrue(TEXT("GetSessionRule is Blueprint pure"), Reader->HasAllFunctionFlags(FUNC_BlueprintPure));
    }
    const UFunction *Rpc = AMythicPlayerController::StaticClass()->FindFunctionByName(TEXT("ServerSetSessionRule"));
    if (TestNotNull(TEXT("the controller exposes the rule RPC"), Rpc)) {
        TestTrue(TEXT("the rule RPC is a validated server RPC"),
                 Rpc->HasAllFunctionFlags(FUNC_Net | FUNC_NetServer | FUNC_NetValidate));
        TestFalse(TEXT("the rule RPC is not Blueprint callable"), Rpc->HasAnyFunctionFlags(FUNC_BlueprintCallable));
    }

    TestNull(TEXT("UMythicDeveloperSettings is retired"),
             FindObject<UClass>(FTopLevelAssetPath(TEXT("/Script/Mythic.MythicDeveloperSettings"))));
    TestNull(TEXT("AMythicGameMode no longer declares bSessionPlayersFormCoopParty"),
             FindFProperty<FProperty>(AMythicGameMode::StaticClass(), TEXT("bSessionPlayersFormCoopParty")));
    // Without this control a renamed class would report both absences as satisfied.
    TestNotNull(TEXT("the same lookup still finds bCoopDownStateEnabled on MythicCombatSettings"),
                FindFProperty<FProperty>(UMythicCombatSettings::StaticClass(), TEXT("bCoopDownStateEnabled")));

    AddInfo(FString::Printf(TEXT("%d authored rules checked against %d expected; 2 retired flags absent with 1 control found"),
                            RulesChecked, static_cast<int32>(UE_ARRAY_COUNT(Expected))));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCombatRollReplayTest,
    "Mythic.Combat.Rolls.Reproducible",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCombatRollReplayTest::RunTest(const FString &) {
    using namespace MythicCombat;
    FSessionRulesWorld Fixture;
    if (!Fixture.Build(*this)) {
        return false;
    }
    const auto Source = SpawnProductionPlayer(Fixture.World);
    const auto First = SpawnProductionPlayer(Fixture.World);
    const auto Second = SpawnProductionPlayer(Fixture.World);
    if (!TestTrue(TEXT("three players enter an authority PvP session"), Source.IsReady() && First.IsReady() && Second.IsReady()
        && MythicSessionFixture::SetRule(Fixture.World, SESSION_RULE_PVP, 1.0f))) {
        return false;
    }
    const auto Handle = Source.ASC->GiveAbility(FGameplayAbilitySpec(UMythicGameplayAbility::StaticClass(), 1, INDEX_NONE, Source.State));
    const auto *Granted = Source.ASC->FindAbilitySpecFromHandle(Handle);
    auto *Ability = Granted ? Cast<UMythicGameplayAbility>(Granted->GetPrimaryInstance()) : nullptr;
    if (!TestNotNull(TEXT("weapon ability granted"), Ability)) {
        return false;
    }

    const auto *Settings = GetDefault<UMythicCombatSettings>();
    const float Chance = Settings->ProbabilitySoftCap;
    if (!TestTrue(TEXT("the authored chance band admits either result"), Chance > 0.0f && Chance < 1.0f)) {
        return false;
    }
    Source.ASC->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetCriticalHitChanceAttribute(), Chance);
    const auto Weapon = MythicWeaponDamage::MakeDamageContainer();
    auto Swing = Ability->MakeDamageContainerSpec(Weapon);
    Ability->AddTargetsToDamageContainerSpec(Swing, {}, {First.Avatar, Second.Avatar, First.Avatar});
    TArray<FHitRollKey> Receipts;
    auto &Callbacks = Source.ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_DELIVERED);
    const auto Listener = Callbacks.AddLambda([&](const FGameplayEventData *Event) {
        const auto *Hit = FMythicGameplayEffectContext::ExtractEffectContext(Event->ContextHandle);
        if (Hit) {
            TestTrue(TEXT("the entire sweep shares one source roll"), Receipts.IsEmpty() || Receipts[0] == Hit->SourceRolls);
            TestTrue(TEXT("only one occurrence consumes a target reservation"), Hit->HitRolls.IsValid() && !Receipts.Contains(Hit->HitRolls));
            Receipts.Add(Hit->HitRolls);
        }
    });
    Ability->ApplyDamageContainerSpec(Swing);
    Source.ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_DELIVERED).Remove(Listener);
    const auto *Owner = FMythicGameplayEffectContext::ExtractEffectContext(Swing.EffectContextHandle);
    if (!TestEqual(TEXT("GAS applies all three actor occurrences"), Receipts.Num(), 3)
        || !TestTrue(TEXT("owner calculation used the first admitted target"), Owner && Owner->SourceRolls == Receipts[0]
            && Owner->SourceRolls.IsValid() && !Owner->HitRolls.IsValid())) {
        return false;
    }
    const FHitRolls SourceRolls(Owner->SourceRolls);
    const bool bCritical = RollSucceeds(Chance, SourceRolls.Roll(ERollLane::CriticalHit));
    TestEqual(TEXT("the owner GE uses the recorded critical lane"), Owner->IsCriticalHit(), bCritical);

    Source.ASC->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetApplyBurnOnHitChanceAttribute(), Chance);
    Source.ASC->SetNumericAttributeBase(UMythicAttributeSet_Offense::GetApplyBleedOnHitChanceAttribute(), Chance);
    const auto Procs = UMythicStatusRegistry::OnHitFor(Source.ASC);
    const auto *Burn = Procs.FindByPredicate([](const auto &Row) {
        return Row.Meter == EMythicStatusMeter::Burn;
    });
    const auto *Bleed = Procs.FindByPredicate([](const auto &Row) {
        return Row.Meter == EMythicStatusMeter::Bleed;
    });
    if (!TestTrue(TEXT("both status roll keys resolve"), Burn && Bleed)) return false;
    const auto Replay = [&](bool bForceBurn) {
        RefillHealth(Second.ASC);
        auto Context = Source.ASC->MakeEffectContext();
        auto *Hit = FMythicGameplayEffectContext::ExtractEffectContext(Context);
        if (!Hit) {
            AddError(TEXT("the authority ASC requires a Mythic context"));
            return 0.0f;
        }
        Hit->SourceRolls = Owner->SourceRolls;
        Hit->HitRolls = Receipts[1];
        if (bForceBurn) {
            Hit->SetIntent(Burn->Type, true);
        }
        const auto Calculation = Source.ASC->MakeOutgoingSpec(Weapon.DamageCalculationEffect, 1.0f, Context);
        const auto Application = Source.ASC->MakeOutgoingSpec(Weapon.DamageApplicationEffect, 1.0f, Context);
        if (!Calculation.IsValid() || !Application.IsValid()) {
            AddError(TEXT("both native weapon effects are required"));
            return 0.0f;
        }
        Source.ASC->ApplyGameplayEffectSpecToSelf(*Calculation.Data);
        TestEqual(TEXT("replay restores the source critical"), Hit->IsCriticalHit(), bCritical);
        TestEqual(TEXT("burn follows its lane or a guaranteed proc"), Hit->HasIntent(Burn->Type),
                  bForceBurn || RollSucceeds(Chance, SourceRolls.Branch(Burn->RollId).Roll(ERollLane::StatusProc)));
        TestEqual(TEXT("forcing burn leaves bleed unchanged"), Hit->HasIntent(Bleed->Type),
                  RollSucceeds(Chance, SourceRolls.Branch(Bleed->RollId).Roll(ERollLane::StatusProc)));
        // Isolate damage replay from persistent buildup on the same target.
        Hit->SetIntent(Burn->Type, false);
        Hit->SetIntent(Bleed->Type, false);
        Source.ASC->ApplyGameplayEffectSpecToTarget(*Application.Data, Second.ASC);
        return FullHealth - HealthOf(Second.ASC);
    };
    const float Damage = Replay(false);
    TestTrue(TEXT("replay reaches the target's real Health"), Damage > 0.0f);
    TestEqual(TEXT("an unrelated forced proc cannot move the damage roll"), Replay(true), Damage);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicHarmScopeTest,
    "Mythic.Combat.SessionRules.HarmScope",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicHarmScopeTest::RunTest(const FString &Parameters) {
    FSessionRulesWorld Fixture;
    if (!Fixture.Build(*this)) {
        return false;
    }
    UWorld *World = Fixture.World;
    const auto A = SpawnProductionPlayer(World);
    const auto B = SpawnProductionPlayer(World);
    if (!TestTrue(TEXT("two players enter combat"), A.IsReady() && B.IsReady()
        && MythicSessionFixture::SetRule(World, SESSION_RULE_PVP, 1.0f))) {
        return false;
    }
    const auto Handle = A.ASC->GiveAbility(FGameplayAbilitySpec(UMythicGameplayAbility::StaticClass(), 1, INDEX_NONE, A.State));
    const auto *Granted = A.ASC->FindAbilitySpecFromHandle(Handle);
    auto *Ability = Granted ? Cast<UMythicGameplayAbility>(Granted->GetPrimaryInstance()) : nullptr;
    if (!TestNotNull(TEXT("the weapon uses an instanced ability"), Ability)) {
        return false;
    }

    const auto Weapon = MythicWeaponDamage::MakeDamageContainer();
    FHitResult Hit;
    Hit.HitObjectHandle = FActorInstanceHandle(B.Avatar);
    auto SkillHit = A.ASC->MakeEffectContext();
    {
        FMythicHarmScope Skill(*A.State, A.Avatar);
        TestTrue(TEXT("a hit without a gameplay ability is admitted"), FMythicHarmScope::Admit(*A.State, A.Avatar, B.Avatar));
        FMythicHarmScope::Bind(*A.State, SkillHit);
        TestTrue(TEXT("the matching context reuses admission"), FMythicHarmScope::Allows(SkillHit, A.Avatar, B.Avatar));
        TestEqual(TEXT("one live check for a skill without a grant"), Skill.ReuseCount, 1);
    }
    FGameplayEffectContextHandle Earlier;
    {
        FMythicHarmScope Dispatch(*Ability, A.Avatar);
        TestTrue(TEXT("a later hit checks the relationship again"), FMythicHarmScope::Allows(SkillHit, A.Avatar, B.Avatar));
        TestEqual(TEXT("a finished skill cannot borrow the next weapon check"), Dispatch.ResolutionCount, 0);
        TestTrue(TEXT("the sweep accepts the target"), FMythicHarmScope::Admit(*Ability, A.Avatar, B.Avatar));
        auto Spec = Ability->MakeDamageContainerSpec(Weapon);
        Ability->AddTargetsToDamageContainerSpec(Spec, {Hit}, {});
        TestTrue(TEXT("the allowed hit reaches Health"), HealthDropped(B.ASC, [&] { Ability->ApplyDamageContainerSpec(Spec); }));
        TestEqual(TEXT("one relation for the complete hit"), Dispatch.ResolutionCount, 1);
        TestTrue(TEXT("target admission, execution and Life consume the same verdict"), Dispatch.ReuseCount >= 3);
        Earlier = Spec.EffectContextHandle.Duplicate();
        {
            FMythicHarmScope Nested(*Ability, A.Avatar);
            TestTrue(TEXT("a nested hit resolves independently"), FMythicHarmScope::Admit(*Ability, A.Avatar, B.Avatar));
            TestEqual(TEXT("the nested hit has a new verdict"), Nested.ResolutionCount, 1);
        }
        TestTrue(TEXT("the previous dispatch resumes"), FMythicHarmScope::Find(*Ability) == &Dispatch);
        TestTrue(TEXT("PvP turns off"), MythicSessionFixture::SetRule(World, SESSION_RULE_PVP, 0.0f));
        TestFalse(TEXT("the same hit sees new session rules"), FMythicHarmScope::Allows(Earlier, A.State, B.Avatar));
        TestEqual(TEXT("a rule flip does not change the relation"), Dispatch.ResolutionCount, 1);
    }
    TestTrue(TEXT("the completed call retains no verdict"), FMythicHarmScope::Find(*Ability) == nullptr);
    TestTrue(TEXT("PvP turns on again"), MythicSessionFixture::SetRule(World, SESSION_RULE_PVP, 1.0f));
    auto Delayed = Ability->MakeDamageContainerSpec(Weapon);
    Ability->AddTargetsToDamageContainerSpec(Delayed, {}, {B.Avatar});
    bool bJoined = false;
    int32 PreEvents = 0;
    auto &Callbacks = A.ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_PRE);
    const auto Listener = Callbacks.AddLambda([&](const FGameplayEventData *Event) {
        if (Event && Event->Target == B.Avatar) {
            ++PreEvents;
            bJoined = JoinSameParty(World, A.Key, B.Key);
        }
    });
    {
        FMythicHarmScope Dispatch(*Ability, A.Avatar);
        TestTrue(TEXT("an old context still obeys live rules"), FMythicHarmScope::Allows(Earlier, A.State, B.Avatar));
        TestEqual(TEXT("an old context cannot borrow the new dispatch"), Dispatch.ResolutionCount, 0);
        const bool bDropped = HealthDropped(B.ASC, [&] { Ability->ApplyDamageContainer(Weapon, {Hit}, {}); });
        TestTrue(TEXT("the roster changes in the pre-hit event"), bJoined);
        TestFalse(TEXT("the hit cannot land on a new party member"), bDropped);
        TestEqual(TEXT("the roster replacement forces a fresh relation"), Dispatch.ResolutionCount, 2);
    }
    TestFalse(TEXT("the delayed hit also observes the roster"), HealthDropped(B.ASC, [&] { Ability->ApplyDamageContainerSpec(Delayed); }));
    A.ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_PRE).Remove(Listener);
    TestEqual(TEXT("a delayed spec cannot name the refused target in another pre-hit event"), PreEvents, 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSessionRulesPvPOffBlocksEveryPathTest,
    "Mythic.Combat.SessionRules.PvPOffBlocksEveryPath",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSessionRulesPvPOffBlocksEveryPathTest::RunTest(const FString &Parameters) {
    FSessionRulesWorld Fixture;
    if (!Fixture.Build(*this)) {
        return false;
    }
    UWorld *World = Fixture.World;
    const FSessionRulesPlayer A = SpawnProductionPlayer(World);
    const FSessionRulesPlayer B = SpawnProductionPlayer(World);
    if (!TestTrue(TEXT("two production players initialize"), A.IsReady() && B.IsReady())) {
        return false;
    }
    TestNotEqual(TEXT("the two players carry distinct canonical keys"), A.Key, B.Key);
    TestFalse(TEXT("PvP starts off"), Fixture.GameState->GetSessionRuleBool(SESSION_RULE_PVP));
    TestFalse(TEXT("friendly fire starts off"), Fixture.GameState->GetSessionRuleBool(SESSION_RULE_FRIENDLYFIRE));

    UClass *BlueprintDamage = LoadClass<UGameplayEffect>(nullptr, TEXT("/Game/Mythic/GAS/Damage/GE_ApplyDamage.GE_ApplyDamage_C"));
    if (!TestNotNull(TEXT("GE_ApplyDamage loads"), BlueprintDamage)) {
        return false;
    }
    const FGameplayTag Stun = FGameplayTag::RequestGameplayTag(FName(TEXT("Status.Type.Stun")));

    // A granted ability, so the container funnel every Blueprint skill calls runs with real actor info.
    const FGameplayAbilitySpecHandle AbilityHandle =
        A.ASC->GiveAbility(FGameplayAbilitySpec(UMythicGameplayAbility::StaticClass(), 1, INDEX_NONE, A.State));
    const FGameplayAbilitySpec *Granted = A.ASC->FindAbilitySpecFromHandle(AbilityHandle);
    UMythicGameplayAbility *Ability = Granted ? Cast<UMythicGameplayAbility>(Granted->GetPrimaryInstance()) : nullptr;
    if (!TestNotNull(TEXT("the container ability is granted and instanced"), Ability)) {
        return false;
    }
    const FMythicDamageContainer WeaponContainer = MythicWeaponDamage::MakeDamageContainer();

    struct FPath {
        const TCHAR *Name;
        TFunction<bool()> Lands;
    };
    TArray<FPath> Paths;
    Paths.Add({TEXT("native weapon GE"), [&] {
        return HealthDropped(B.ASC, [&] { ApplyEffectClass(A.ASC, B.ASC, UMythicGE_WeaponDamageApplication::StaticClass()); });
    }});
    Paths.Add({TEXT("GE_ApplyDamage"), [&] {
        return HealthDropped(B.ASC, [&] { ApplyEffectClass(A.ASC, B.ASC, BlueprintDamage); });
    }});
    Paths.Add({TEXT("direct Damage modifier"), [&] {
        return HealthDropped(B.ASC, [&] { ApplyInstantModifier(A.ASC, B.ASC, UMythicAttributeSet_Life::GetDamageAttribute(), 10.0f); });
    }});
    Paths.Add({TEXT("negative Health modifier"), [&] {
        return HealthDropped(B.ASC, [&] { ApplyInstantModifier(A.ASC, B.ASC, UMythicAttributeSet_Life::GetHealthChangeAttribute(), -10.0f); });
    }});
    Paths.Add({TEXT("ApplyStatusToActor"), [&] {
        const bool bApplied = UMythicStatusRegistry::ApplyStatusToActor(B.Avatar, Stun, A.Avatar);
        B.ASC->RemoveActiveEffects(FGameplayEffectQuery());
        return bApplied;
    }});
    Paths.Add({TEXT("RemoveRefusedTargets"), [&] {
        TArray<FHitResult> Hits;
        FHitResult Hit;
        Hit.HitObjectHandle = FActorInstanceHandle(B.Avatar);
        Hits.Add(Hit);
        UMythicAnimNotify_SphereOverlap::RemoveRefusedTargets(Hits, A.Avatar);
        return Hits.Num() == 1;
    }});
    Paths.Add({TEXT("CanHarm"), [&] { return UMythicCombatRelationshipLibrary::CanHarm(A.Avatar, B.Avatar); }});
    // Dmg.Pre fires before the execution's gate, so an unfiltered hit must never name a refused player in the event.
    Paths.Add({TEXT("ApplyDamageContainer Dmg.Pre"), [&] {
        int32 EventsNamingB = 0;
        const FDelegateHandle Listener = A.ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_PRE).AddLambda(
            [&](const FGameplayEventData *Payload) {
                if (Payload && Payload->Target == B.Avatar) {
                    ++EventsNamingB;
                }
            });
        FHitResult Hit;
        Hit.HitObjectHandle = FActorInstanceHandle(B.Avatar);
        const bool bDropped = HealthDropped(B.ASC, [&] {
            Ability->ApplyDamageContainer(WeaponContainer, TArray<FHitResult>{Hit}, TArray<AActor *>());
        });
        A.ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_PRE).Remove(Listener);
        TestEqual(TEXT("ApplyDamageContainer: the hit lands exactly when Dmg.Pre named the target"), bDropped, EventsNamingB > 0);
        return EventsNamingB > 0;
    }});

    auto Run = [&](const TCHAR *Phase, bool bExpectLanding) {
        int32 Blocked = 0;
        int32 Allowed = 0;
        for (const FPath &Path : Paths) {
            const bool bLanded = Path.Lands();
            (bLanded ? Allowed : Blocked)++;
            TestEqual(FString::Printf(TEXT("%s: %s %s"), Phase, Path.Name, bExpectLanding ? TEXT("lands") : TEXT("is refused")),
                      bLanded, bExpectLanding);
        }
        AddInfo(FString::Printf(TEXT("%s: %d paths blocked, %d allowed"), Phase, Blocked, Allowed));
    };

    Run(TEXT("party-less, PvP off"), false);
    // The control: the same Health modifier lands on yourself, so a refusal above is the rule and not a dead pipeline.
    TestTrue(TEXT("control: a self Health effect lands with PvP off"), HealthDropped(A.ASC, [&] {
        A.ASC->ApplyGameplayEffectToSelf(MakeInstantModifier(UMythicAttributeSet_Life::GetHealthChangeAttribute(), -10.0f), 1.0f,
                                         A.ASC->MakeEffectContext());
    }));

    TestTrue(TEXT("PvP turns on"), MythicSessionFixture::SetRule(World, SESSION_RULE_PVP, 1.0f));
    Run(TEXT("party-less, PvP on"), true);

    // Party mates answer to friendly fire, not PvP: PvP stays on and every path must still refuse.
    TestTrue(TEXT("the two players join one party"), JoinSameParty(World, A.Key, B.Key));
    Run(TEXT("same party, PvP on, friendly fire off"), false);

    TestTrue(TEXT("friendly fire turns on"), MythicSessionFixture::SetRule(World, SESSION_RULE_FRIENDLYFIRE, 1.0f));
    Run(TEXT("same party, friendly fire on"), true);

    // An Override hides a kill behind a non-negative magnitude. A third, party-less player takes it so the dead
    // avatar never feeds a later phase.
    const FSessionRulesPlayer C = SpawnProductionPlayer(World);
    int32 OverridesChecked = 0;
    if (TestTrue(TEXT("a third, party-less player initializes"), C.IsReady())) {
        auto OverrideHealthToZero = [&] {
            UGameplayEffect *Effect = MakeInstantModifier(UMythicAttributeSet_Life::GetHealthChangeAttribute(), 0.0f);
            Effect->Modifiers[0].ModifierOp = EGameplayModOp::Override;
            A.ASC->ApplyGameplayEffectToTarget(Effect, C.ASC, 1.0f, A.ASC->MakeEffectContext());
        };
        TestTrue(TEXT("PvP turns off for the override"), MythicSessionFixture::SetRule(World, SESSION_RULE_PVP, 0.0f));
        OverrideHealthToZero();
        TestEqual(TEXT("PvP off: a Health Override to 0 from another player is refused"), HealthOf(C.ASC), FullHealth, KINDA_SMALL_NUMBER);
        TestFalse(TEXT("PvP off: the refused override downs or kills nobody"), IsDownedOrDead(C.ASC));
        ++OverridesChecked;

        TestTrue(TEXT("PvP turns back on"), MythicSessionFixture::SetRule(World, SESSION_RULE_PVP, 1.0f));
        OverrideHealthToZero();
        TestEqual(TEXT("PvP on: the same override lands"), HealthOf(C.ASC), 0.0f, KINDA_SMALL_NUMBER);
        TestTrue(TEXT("PvP on: the override is lethal"), IsDownedOrDead(C.ASC));
        ++OverridesChecked;
    }

    AddInfo(FString::Printf(TEXT("%d paths gated across 4 phases; %d Health overrides gated on a third player"), Paths.Num(),
                            OverridesChecked));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSessionRulesUnpossessedAvatarTest,
    "Mythic.Combat.SessionRules.UnpossessedAvatarStaysPlayer",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSessionRulesUnpossessedAvatarTest::RunTest(const FString &Parameters) {
    using FLib = UMythicCombatRelationshipLibrary;
    FSessionRulesWorld Fixture;
    if (!Fixture.Build(*this)) {
        return false;
    }
    UWorld *World = Fixture.World;
    const FSessionRulesPlayer A = SpawnProductionPlayer(World);
    const FSessionRulesPlayer B = SpawnProductionPlayer(World);
    if (!TestTrue(TEXT("two production players initialize"), A.IsReady() && B.IsReady())) {
        return false;
    }
    TestTrue(TEXT("control: the possessed avatar is another player to B"), FLib::Resolve(A.Avatar, B.Avatar) == ERel::OtherPlayer);

    // Mounting unpossesses the rider's character while it stays the ASC avatar, and APawn::UnPossessed clears its PlayerState.
    AController *Controller = A.Avatar->GetController();
    if (!TestNotNull(TEXT("the avatar is possessed"), Controller)) {
        return false;
    }
    Controller->UnPossess();
    if (!TestNull(TEXT("unpossessing clears the pawn's PlayerState"), A.Avatar->GetPlayerState())) {
        return false;
    }
    TestTrue(TEXT("the ability system still names the avatar"), A.ASC->GetAvatarActor() == A.Avatar);

    TestEqual(TEXT("the unpossessed avatar keeps its owner key"), FLib::ResolveOwnerKey(A.Avatar), A.Key);
    TestTrue(TEXT("the unpossessed avatar is still a player pawn"), FLib::IsPlayerPawn(A.Avatar));
    int32 Relations = 0;
    struct FRelationCase {
        const TCHAR *Name;
        const AActor *Source;
        const AActor *Target;
        ERel Expected;
    };
    const FRelationCase Cases[] = {
        {TEXT("the unpossessed avatar vs a second player is OtherPlayer"), A.Avatar, B.Avatar, ERel::OtherPlayer},
        {TEXT("a second player vs the unpossessed avatar is OtherPlayer"), B.Avatar, A.Avatar, ERel::OtherPlayer},
        {TEXT("the second player's PlayerState vs the unpossessed avatar is OtherPlayer"), B.State, A.Avatar, ERel::OtherPlayer},
        {TEXT("the unpossessed avatar vs its own PlayerState is Self"), A.Avatar, A.State, ERel::Self},
        {TEXT("its PlayerState vs the unpossessed avatar is Self"), A.State, A.Avatar, ERel::Self},
        {TEXT("the unpossessed avatar vs itself is Self"), A.Avatar, A.Avatar, ERel::Self},
    };
    for (const FRelationCase &Case : Cases) {
        const ERel Actual = FLib::Resolve(Case.Source, Case.Target);
        TestTrue(FString::Printf(TEXT("%s (got %s)"), Case.Name, RelationName(Actual)), Actual == Case.Expected);
        ++Relations;
    }

    auto HitA = [&] { ApplyInstantModifier(B.ASC, A.ASC, UMythicAttributeSet_Life::GetHealthChangeAttribute(), -10.0f); };
    TestFalse(TEXT("PvP off: the unpossessed avatar may not harm another player"), FLib::CanHarm(A.Avatar, B.Avatar));
    TestFalse(TEXT("PvP off: another player may not harm the unpossessed avatar"), FLib::CanHarm(B.Avatar, A.Avatar));
    TestFalse(TEXT("PvP off: a hit on the unpossessed avatar is refused in the pipeline"), HealthDropped(A.ASC, HitA));
    TestTrue(TEXT("the unpossessed avatar may always harm itself"), FLib::CanHarm(A.Avatar, A.State));
    TestTrue(TEXT("PvP turns on"), MythicSessionFixture::SetRule(World, SESSION_RULE_PVP, 1.0f));
    TestTrue(TEXT("PvP on: the unpossessed avatar may harm another player"), FLib::CanHarm(A.Avatar, B.Avatar));
    TestTrue(TEXT("PvP on: another player may harm the unpossessed avatar"), FLib::CanHarm(B.Avatar, A.Avatar));
    TestTrue(TEXT("PvP on: a hit on the unpossessed avatar lands in the pipeline"), HealthDropped(A.ASC, HitA));

    AddInfo(FString::Printf(TEXT("1 avatar unpossessed: %d relations, 5 harm answers and 2 pipeline hits checked"), Relations));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSessionRulesMidSessionToggleTest,
    "Mythic.Combat.SessionRules.MidSessionToggle",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSessionRulesMidSessionToggleTest::RunTest(const FString &Parameters) {
    FSessionRulesWorld Fixture;
    if (!Fixture.Build(*this)) {
        return false;
    }
    UWorld *World = Fixture.World;
    const FSessionRulesPlayer A = SpawnProductionPlayer(World);
    const FSessionRulesPlayer B = SpawnProductionPlayer(World);
    if (!TestTrue(TEXT("two production players initialize"), A.IsReady() && B.IsReady())) {
        return false;
    }
    TestTrue(TEXT("PvP turns on"), MythicSessionFixture::SetRule(World, SESSION_RULE_PVP, 1.0f));

    UGameplayEffect *Periodic = NewObject<UGameplayEffect>(GetTransientPackage());
    Periodic->DurationPolicy = EGameplayEffectDurationType::HasDuration;
    Periodic->DurationMagnitude = FGameplayEffectModifierMagnitude(FScalableFloat(600.0f));
    Periodic->Period = FScalableFloat(0.5f);
    Periodic->bExecutePeriodicEffectOnApplication = true;
    FGameplayModifierInfo Mod;
    Mod.Attribute = UMythicAttributeSet_Life::GetDamageAttribute();
    Mod.ModifierOp = EGameplayModOp::Additive;
    Mod.ModifierMagnitude = FGameplayEffectModifierMagnitude(FScalableFloat(5.0f));
    Periodic->Modifiers.Add(Mod);

    const FActiveGameplayEffectHandle Handle =
        A.ASC->ApplyGameplayEffectToTarget(Periodic, B.ASC, 1.0f, A.ASC->MakeEffectContext());
    if (!TestTrue(TEXT("the periodic damage effect applies under PvP"), Handle.IsValid())) {
        return false;
    }
    // GAS schedules the on-application execution for the next tick and the period timer for the tick after.
    TestEqual(TEXT("nothing executes inline on application"), HealthOf(B.ASC), FullHealth, KINDA_SMALL_NUMBER);
    auto Advance = [World]() { AdvanceWorld(World, 0.51f); };
    Advance();
    TestEqual(TEXT("the application tick lands"), HealthOf(B.ASC), FullHealth - 5.0f, KINDA_SMALL_NUMBER);
    Advance();
    TestEqual(TEXT("the first timer tick lands"), HealthOf(B.ASC), FullHealth - 10.0f, KINDA_SMALL_NUMBER);

    TestTrue(TEXT("PvP flips off mid-effect"), MythicSessionFixture::SetRule(World, SESSION_RULE_PVP, 0.0f));
    Advance();
    TestEqual(TEXT("the next tick is vetoed"), HealthOf(B.ASC), FullHealth - 10.0f, KINDA_SMALL_NUMBER);
    Advance();
    TestEqual(TEXT("every tick under PvP off is vetoed"), HealthOf(B.ASC), FullHealth - 10.0f, KINDA_SMALL_NUMBER);
    TestNotNull(TEXT("the effect is still active, not removed"), B.ASC->GetActiveGameplayEffect(Handle));

    TestTrue(TEXT("PvP flips back on"), MythicSessionFixture::SetRule(World, SESSION_RULE_PVP, 1.0f));
    Advance();
    TestEqual(TEXT("ticks resume without reapplying"), HealthOf(B.ASC), FullHealth - 15.0f, KINDA_SMALL_NUMBER);

    AddInfo(TEXT("5 ticks driven across 5 frames: 2 landed before the flip, 2 vetoed while off, 1 landed after"));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSessionRulesStatusGateSparesAlliesTest,
    "Mythic.Combat.SessionRules.StatusGateSparesAllies",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSessionRulesStatusGateSparesAlliesTest::RunTest(const FString &Parameters) {
    FSessionRulesWorld Fixture;
    if (!Fixture.Build(*this)) {
        return false;
    }
    UWorld *World = Fixture.World;
    const FSessionRulesPlayer A = SpawnProductionPlayer(World);
    const FSessionRulesPlayer B = SpawnProductionPlayer(World);
    if (!TestTrue(TEXT("two production players initialize"), A.IsReady() && B.IsReady())) {
        return false;
    }
    if (!TestTrue(TEXT("the two players join one party"), JoinSameParty(World, A.Key, B.Key))) {
        return false;
    }
    TestFalse(TEXT("friendly fire starts off"), Fixture.GameState->GetSessionRuleBool(SESSION_RULE_FRIENDLYFIRE));
    TestFalse(TEXT("PvP stays off throughout"), Fixture.GameState->GetSessionRuleBool(SESSION_RULE_PVP));

    struct FStatus {
        const TCHAR *TagName;
        FGameplayTag GrantedTag;
    };
    const FStatus Statuses[] = {
        {TEXT("Status.Type.Stun"), GAS_DEBUFF_STUNNED},
        {TEXT("Status.Type.Bleed"), GAS_DEBUFF_BLEEDING},
    };

    int32 Refused = 0;
    int32 Allowed = 0;
    auto Apply = [&](const FStatus &Status) {
        const bool bApplied = UMythicStatusRegistry::ApplyStatusToActor(
            B.Avatar, FGameplayTag::RequestGameplayTag(FName(Status.TagName)), A.Avatar);
        const bool bGranted = B.ASC->HasMatchingGameplayTag(Status.GrantedTag);
        B.ASC->RemoveActiveEffects(FGameplayEffectQuery());
        (bApplied ? Allowed : Refused)++;
        return bApplied && bGranted;
    };

    for (const FStatus &Status : Statuses) {
        TestFalse(FString::Printf(TEXT("%s is refused on a party mate with friendly fire off"), Status.TagName), Apply(Status));
    }
    TestTrue(TEXT("friendly fire turns on"), MythicSessionFixture::SetRule(World, SESSION_RULE_FRIENDLYFIRE, 1.0f));
    for (const FStatus &Status : Statuses) {
        TestTrue(FString::Printf(TEXT("%s lands on a party mate with friendly fire on"), Status.TagName), Apply(Status));
    }

    AddInfo(FString::Printf(TEXT("%d status applications refused, %d allowed"), Refused, Allowed));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSessionRulesPvPKillPaysNothingTest,
    "Mythic.Combat.SessionRules.PvPKillPaysNothing",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSessionRulesPvPKillPaysNothingTest::RunTest(const FString &Parameters) {
    FSessionRulesWorld Fixture;
    if (!Fixture.Build(*this)) {
        return false;
    }
    UWorld *World = Fixture.World;
    TestTrue(TEXT("PvP turns on"), MythicSessionFixture::SetRule(World, SESSION_RULE_PVP, 1.0f));

    // The killer is a Mythic controller with its own PlayerState: the one shape the kill-reward path pays.
    AMythicPlayerController *KillerPC = World->SpawnActor<AMythicPlayerController>();
    AMythicPlayerState *KillerPS = World->SpawnActor<AMythicPlayerState>();
    if (!TestNotNull(TEXT("the killer controller spawns"), KillerPC) || !TestNotNull(TEXT("the killer state spawns"), KillerPS)) {
        return false;
    }
    KillerPC->PlayerState = KillerPS;
    KillerPS->SetOwner(KillerPC);
    InitializeAbilityTestPlayer(KillerPS);
    UMythicAbilitySystemComponent *KillerASC = KillerPS->GetMythicAbilitySystemComponent();
    UProficiencyComponent *Proficiency = KillerPC->GetProficiencyComponent();
    UMythicCodexComponent *Codex = KillerPS->GetCodexComponent();
    if (!TestNotNull(TEXT("the killer owns an ability system"), KillerASC)
        || !TestNotNull(TEXT("the killer owns a proficiency component"), Proficiency)
        || !TestNotNull(TEXT("the killer owns a codex"), Codex)) {
        return false;
    }
    Proficiency->ASC = KillerASC;
    FProficiency Combat;
    Combat.Definition = MakeCombatProficiencyDefinition();
    Proficiency->Proficiencies.Add(Combat);
    const FGameplayAttribute CombatXP = UMythicAttributeSet_Proficiencies::GetCombatProficiencyAttribute();
    // The cap clamps every XP write; production seeds it from the registry, which this fixture does not run.
    KillerASC->SetNumericAttributeBase(UMythicAttributeSet_Proficiencies::GetCombatProficiencyMaxAttribute(), 1000.0f);
    KillerASC->SetNumericAttributeBase(CombatXP, 0.0f);

    const FGameplayTag BestiaryTag = FGameplayTag::RequestGameplayTag(TEXT("Codex.Bestiary.Npc.Wolf"));
    FGameplayTagContainer KeySource;
    KeySource.AddTag(BestiaryTag);
    const FGameplayTag BestiaryKey = FMythicBestiaryRules::MakeBestiaryKeyFromOwnedTags(KeySource);
    if (!TestTrue(TEXT("the bestiary tag resolves to a codex key"), BestiaryKey.IsValid())) {
        return false;
    }

    auto Kill = [&](UAbilitySystemComponent *VictimASC) {
        ApplyInstantModifier(KillerASC, VictimASC, UMythicAttributeSet_Life::GetDamageAttribute(), 1.0e6f);
    };

    // The claim: a player victim, even one carrying a bestiary tag, pays neither XP nor a codex entry.
    const FSessionRulesPlayer Victim = SpawnProductionPlayer(World);
    UMythicLifeComponent *VictimLife = Victim.IsReady() ? UMythicLifeComponent::FindHealthComponent(Victim.Avatar) : nullptr;
    if (!TestTrue(TEXT("the player victim initializes"), Victim.IsReady())
        || !TestNotNull(TEXT("the player victim owns a life component"), VictimLife)) {
        return false;
    }
    VictimLife->XPReward = 50.0f;
    Victim.ASC->AddLooseGameplayTag(BestiaryTag);
    Kill(Victim.ASC);
    TestEqual(TEXT("the PvP hit lands"), HealthOf(Victim.ASC), 0.0f, KINDA_SMALL_NUMBER);
    if (!TestTrue(TEXT("the PvP hit is lethal"), IsDownedOrDead(Victim.ASC))) {
        return false;
    }
    if (VictimLife->IsDowned()) {
        // The shipped co-op down state downs a player first; bleeding out is the death that credits the killer.
        const float BleedOut = GetDefault<UMythicCombatSettings>()->DownedBleedOutSeconds + 1.0f;
        AdvanceClock(World, BleedOut);
        AdvanceClock(World, BleedOut);
    }
    TestTrue(TEXT("the downed player bleeds out to a real death"), Victim.ASC->HasMatchingGameplayTag(GAS_STATE_DEAD));
    const float PlayerVictimXP = KillerASC->GetNumericAttributeBase(CombatXP);
    const int32 PlayerVictimKills = Codex->GetKillCount(BestiaryKey);
    TestEqual(TEXT("a PvP kill pays no combat XP"), PlayerVictimXP, 0.0f, 0.0f);
    TestEqual(TEXT("a PvP kill registers no bestiary kill"), PlayerVictimKills, 0);

    // The control: the same killer, reward and tag on a creature must pay, or the two zeros above prove nothing.
    ACharacter *ControlNpc = World->SpawnActor<ACharacter>();
    if (!TestNotNull(TEXT("the control NPC spawns"), ControlNpc)) {
        return false;
    }
    UMythicAbilitySystemComponent *ControlASC = NewObject<UMythicAbilitySystemComponent>(ControlNpc);
    ControlASC->RegisterComponent();
    ControlASC->InitAbilityActorInfo(ControlNpc, ControlNpc);
    ControlASC->AddAttributeSetSubobject(NewObject<UMythicAttributeSet_Life>(ControlNpc));
    ControlASC->AddAttributeSetSubobject(NewObject<UMythicAttributeSet_Defense>(ControlNpc));
    ControlASC->SetNumericAttributeBase(UMythicAttributeSet_Life::GetMaxHealthAttribute(), 100.0f);
    UMythicAttributeSet_Life::SeedHealth(*ControlASC, 100.0f);
    UMythicLifeComponent *ControlLife = NewObject<UMythicLifeComponent>(ControlNpc);
    ControlLife->RegisterComponent();
    ControlLife->InitializeWithAbilitySystem(ControlASC);
    ControlLife->XPReward = 50.0f;
    ControlASC->AddLooseGameplayTag(BestiaryTag);
    Kill(ControlASC);
    TestTrue(TEXT("the control hit is lethal"), ControlASC->HasMatchingGameplayTag(GAS_STATE_DEAD));
    TestEqual(TEXT("an NPC kill pays the authored combat XP"), KillerASC->GetNumericAttributeBase(CombatXP), 50.0f, KINDA_SMALL_NUMBER);
    TestEqual(TEXT("an NPC kill registers one bestiary kill"), Codex->GetKillCount(BestiaryKey), 1);

    AddInfo(FString::Printf(TEXT("2 lethal hits: player victim paid %.0f XP and %d kills, NPC control paid %.0f XP and %d kills"),
                            PlayerVictimXP, PlayerVictimKills, KillerASC->GetNumericAttributeBase(CombatXP),
                            Codex->GetKillCount(BestiaryKey)));
    const auto *Library = Fixture.Game->GetSubsystem<UMythicCodexRegistry>();
    const auto Key = FGameplayTag::RequestGameplayTag(TEXT("Codex.Bestiary.Npc.Bandit"));
    const auto *Page = Library ? Library->FindBestiaryEntry(Key) : nullptr;
    if (!TestNotNull(TEXT("The public assignment has an authored page"), Page)) return false;
    Codex->ServerRegisterEncounter(Key);
    Codex->ServerRegisterEncounter(Key);
    TestEqual(TEXT("Repeated sightings give no kill credit"), Codex->GetKillCount(Key), 0);
    TestTrue(TEXT("Seeing the NPC discovers the page"), Codex->GetBestiaryTier(Key) == EMythicCodexTier::Sighted);
    const auto Seen = Codex->GetAllBestiaryRecords();
    for (int32 i = 1; i < Page->KillThresholdFull; ++i) {
        Codex->ServerRegisterBestiaryKill(Key);
        const auto Expected = i < Page->KillThresholdBasic ? EMythicCodexTier::Sighted : EMythicCodexTier::Basic;
        TestTrue(TEXT("The authored thresholds apply to each kill"), Codex->GetBestiaryTier(Key) == Expected);
    }
    const auto Mastery = Page->MasteryTag();
    TestFalse(TEXT("A partial page grants no mastery"), KillerASC->HasMatchingGameplayTag(Mastery));
    Codex->ServerRegisterBestiaryKill(Key);
    TestTrue(TEXT("Mastery unlocks at the page's full threshold"), Codex->HasFullBestiaryTier(Key)
        && KillerASC->HasMatchingGameplayTag(Mastery));
    const auto Full = Codex->GetAllBestiaryRecords();
    Codex->RestoreCodex(Seen, {});
    TestFalse(TEXT("Loading an earlier save removes mastery"), KillerASC->HasMatchingGameplayTag(Mastery));
    Codex->RestoreCodex(Full, {});
    TestTrue(TEXT("Loading the mastered page restores its GAS tag"), KillerASC->HasMatchingGameplayTag(Mastery));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSessionRulesCatalogTest,
    "Mythic.Combat.SessionRules.Catalog",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSessionRulesCatalogTest::RunTest(const FString &Parameters) {
    const UMythicSettingsCatalog *Catalog = LoadSettingsCatalog();
    if (!TestNotNull(TEXT("DA_SettingsCatalog loads"), Catalog)) {
        return false;
    }
    const FMythicSessionRulesConfig &Config = GetDefault<UMythicSessionSettings>()->Rules;
    const FGameplayTag SessionCategory = FGameplayTag::RequestGameplayTag(FName(TEXT("Settings.Category.Session")), false);
    const FGameplayTag AdminRequirement = FGameplayTag::RequestGameplayTag(FName(TEXT("Settings.Requires.SessionAdmin")), false);

    TestTrue(TEXT("the Session category exists in the catalog"), Catalog->Categories.ContainsByPredicate(
        [&](const FMythicSettingCategory &Category) { return Category.Id == SessionCategory; }));

    // Two-way audit: every authored rule owns exactly one row, and every session row names an authored rule.
    TMap<FGameplayTag, int32> ClaimsByRule;
    int32 SessionRows = 0;
    int32 Unclaimed = 0;
    for (const FMythicSettingDefinition &Row : Catalog->Settings) {
        if (Row.Source != EMythicSettingSource::SessionRule) {
            continue;
        }
        ++SessionRows;
        const FGameplayTag Rule = FGameplayTag::RequestGameplayTag(Row.SourceName, false);
        const FMythicSessionRuleDefinition *Def = FMythicSessionRules::FindDefinition(Config, Rule);
        if (!Def) {
            ++Unclaimed;
            AddError(FString::Printf(TEXT("row '%s' names '%s', which is not an authored session rule"),
                                     *Row.Label.ToString(), *Row.SourceName.ToString()));
            continue;
        }
        ClaimsByRule.FindOrAdd(Rule)++;
        const FString Label = Row.Label.ToString();
        TestTrue(FString::Printf(TEXT("%s sits on the Session tab"), *Label), Row.Category == SessionCategory);
        TestTrue(FString::Printf(TEXT("%s requires the session admin"), *Label), Row.Requires == AdminRequirement);
        TestEqual(FString::Printf(TEXT("%s defaults to the authored default"), *Label), Row.DefaultValue, Def->DefaultValue, 0.0f);
        TestFalse(FString::Printf(TEXT("%s describes itself"), *Label), Row.Description.IsEmpty());
        if (Def->Kind == EMythicSessionRuleKind::Toggle) {
            TestTrue(FString::Printf(TEXT("%s draws as a toggle"), *Label), Row.Control == EMythicSettingControl::Toggle);
            TestEqual(FString::Printf(TEXT("%s offers Off and On"), *Label), Row.Options.Num(), 2);
            if (Row.Options.Num() == 2) {
                TestEqual(FString::Printf(TEXT("%s Off writes 0"), *Label), Row.Options[0].Value, 0.0f, 0.0f);
                TestEqual(FString::Printf(TEXT("%s On writes 1"), *Label), Row.Options[1].Value, 1.0f, 0.0f);
            }
        }
        else {
            TestTrue(FString::Printf(TEXT("%s draws as a slider"), *Label), Row.Control == EMythicSettingControl::Slider);
        }
    }
    int32 RulesClaimed = 0;
    for (const FMythicSessionRuleDefinition &Def : Config.Rules) {
        const int32 *Claims = ClaimsByRule.Find(Def.Id);
        TestEqual(FString::Printf(TEXT("%s is claimed by exactly one catalog row"), *Def.Id.ToString()), Claims ? *Claims : 0, 1);
        if (Claims && *Claims == 1) {
            ++RulesClaimed;
        }
    }

    AddInfo(FString::Printf(TEXT("%d rules claiming %d rows; %d unclaimed"), RulesClaimed, SessionRows, Unclaimed));
    TestTrue(TEXT("the audit saw at least one row on each side"), RulesClaimed > 0 && SessionRows > 0);
    return true;
}

#endif
