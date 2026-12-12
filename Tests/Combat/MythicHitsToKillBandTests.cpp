// Copyright Stellar Games. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/MythicTags_AI.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/GameModeBase.h"
#include "GameModes/Attributes/WorldAttributes.h"
#include "GameModes/GameState/MythicGameState.h"
#include "GameplayEffect.h"
#include "GAS/Abilities/MythicGameplayAbility.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Proficiencies.h"
#include "GAS/Combat/MythicWeaponOffenseProjection.h"
#include "GAS/Effects/MythicEnemyScaling.h"
#include "GAS/Executions/MythicCombatRoll.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicStatDiminishing.h"
#include "Itemization/Affixes/MythicAffixCompiler.h"
#include "Itemization/Affixes/MythicAffixDefinition.h"
#include "Itemization/Affixes/MythicAffixProfile.h"
#include "Itemization/Inventory/Fragments/Passive/AffixesFragment.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/MythicTags_Inventory.h"
#include "Misc/ScopeExit.h"
#include "Player/MythicPlayerState.h"
#include "Player/Proficiency/ProficiencyDefinition.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicDeveloperSettings.h"
#include "Stats/MythicStatDefinition.h"
#include "UObject/UnrealType.h"

namespace MythicHitsToKillBand {
const TCHAR *const GameModePath = TEXT("/Game/Mythic/Gameplay/GameModes/BP_MythicGameMode.BP_MythicGameMode_C");
const TCHAR *const ImplicitDamagePath =
    TEXT("/Game/Mythic/Itemization/Affixes/Definitions/DA_Affix_DamagePerHit.DA_Affix_DamagePerHit");
const FName RollMagnitudeName(TEXT("HitsToKillBand.ImplicitRoll"));

struct FWeaponFamily {
    const TCHAR *Name;
    FGameplayTag Tag;
};

TArray<FWeaponFamily> FamiliesFastestFirst() {
    return {
        {TEXT("Hammer"), ITEMIZATION_TYPE_EQUIPMENT_WEAPON_HAMMER},
        {TEXT("Axe"), ITEMIZATION_TYPE_EQUIPMENT_WEAPON_AXE},
        {TEXT("Spear"), ITEMIZATION_TYPE_EQUIPMENT_WEAPON_SPEAR},
        {TEXT("Sword"), ITEMIZATION_TYPE_EQUIPMENT_WEAPON_SWORD},
        {TEXT("Sickle"), ITEMIZATION_TYPE_EQUIPMENT_WEAPON_SICKLE},
        {TEXT("Daggers"), ITEMIZATION_TYPE_EQUIPMENT_WEAPON_DAGGERS},
    };
}

struct FLadderTier {
    int32 MinItemLevel = 1;
    float Weight = 0.0f;
    FCompiledAffixMagnitudeBand Band;
};

struct FFamilyLadder {
    FWeaponFamily Family;
    TArray<FLadderTier> Tiers;
};

/** One unlocked tier's lowest, highest and middle roll, as damage per hit before the target's defences. */
struct FTierHit {
    float Lowest = 0.0f;
    float Highest = 0.0f;
    float Middle = 0.0f;
    float Weight = 0.0f;
};

struct FCombatant {
    FString Name;
    FGameplayTag Tier;
    UAbilitySystemComponent *AbilitySystem = nullptr;
};

struct FBandReading {
    float Hits = 0.0f;
    FString Where;
};

struct FFamilyReadings {
    FBandReading FirstTierFastest{TNumericLimits<float>::Max()};
    FBandReading FirstTierSlowest{0.0f};
    FBandReading TypicalDropFastest{TNumericLimits<float>::Max()};
    FBandReading TypicalDropSlowest{0.0f};
};

TArray<TSubclassOf<UGameplayEffect>> ReadEffectClasses(const UObject *Owner, const FName PropertyName) {
    TArray<TSubclassOf<UGameplayEffect>> Effects;
    const FProperty *Property = Owner ? Owner->GetClass()->FindPropertyByName(PropertyName) : nullptr;
    if (const FArrayProperty *List = CastField<FArrayProperty>(Property)) {
        if (const FClassProperty *Entry = CastField<FClassProperty>(List->Inner)) {
            FScriptArrayHelper_InContainer Array(List, Owner);
            for (int32 Index = 0; Index < Array.Num(); ++Index) {
                Effects.Add(Cast<UClass>(Entry->GetObjectPropertyValue(Array.GetRawPtr(Index))));
            }
        }
    }
    else if (const FClassProperty *Single = CastField<FClassProperty>(Property)) {
        Effects.Add(Cast<UClass>(Single->GetObjectPropertyValue_InContainer(Owner)));
    }
    return Effects;
}

bool IsInstant(const TSubclassOf<UGameplayEffect> &Effect) {
    const UGameplayEffect *Definition = Effect.GetDefaultObject();
    return Definition && Definition->DurationPolicy == EGameplayEffectDurationType::Instant;
}

/** A bare actor whose ability system holds the attribute sets OwnerClass builds, so its shipped effects land as in game. */
UAbilitySystemComponent *MakeAbilitySystemLike(UWorld &World, const UClass &OwnerClass) {
    AActor *Actor = World.SpawnActor<AActor>();
    if (!Actor) {
        return nullptr;
    }
    UMythicAbilitySystemComponent *AbilitySystem = NewObject<UMythicAbilitySystemComponent>(Actor);
    AbilitySystem->RegisterComponent();
    TArray<UObject *> Subobjects;
    OwnerClass.GetDefaultObject()->GetDefaultSubobjects(Subobjects);
    for (UObject *Subobject : Subobjects) {
        if (Subobject->IsA<UAttributeSet>()) {
            AbilitySystem->AddAttributeSetSubobject(
                NewObject<UAttributeSet>(Actor, Subobject->GetClass(), NAME_None, RF_NoFlags, Subobject));
        }
    }
    AbilitySystem->InitAbilityActorInfo(Actor, Actor);
    return AbilitySystem;
}

/** Applies an owner's default effects in the given order at level 1, as every owner of default effects does. */
bool ApplyDefaultEffects(FAutomationTestBase &Test, const FString &Owner, UAbilitySystemComponent &AbilitySystem,
                         TConstArrayView<TSubclassOf<UGameplayEffect>> Effects) {
    for (const TSubclassOf<UGameplayEffect> &Effect : Effects) {
        const UGameplayEffect *Definition = Effect.GetDefaultObject();
        if (!Definition) {
            Test.AddError(FString::Printf(TEXT("%s lists a default effect that does not load"), *Owner));
            return false;
        }
        const FGameplayEffectSpecHandle Spec =
            AbilitySystem.MakeOutgoingSpec(Effect, 1.0f, AbilitySystem.MakeEffectContext());
        const FActiveGameplayEffectHandle Applied =
            Spec.IsValid() ? AbilitySystem.ApplyGameplayEffectSpecToSelf(*Spec.Data.Get()) : FActiveGameplayEffectHandle();
        if (!Spec.IsValid()
            || (Definition->DurationPolicy != EGameplayEffectDurationType::Instant && !Applied.IsValid())) {
            Test.AddError(FString::Printf(TEXT("%s could not apply its default effect %s"), *Owner, *Effect->GetName()));
            return false;
        }
    }
    return true;
}

/**
 * A family's implicit ladder is one weapon getting better: the first tier is open to every drop, and each tier above
 * unlocks no earlier, is no more common, rolls at least what the tier below rolls, picks up where it leaves off, and
 * grows with item level in step with the first tier.
 */
void CheckLadder(FAutomationTestBase &Test, const FFamilyLadder &Ladder, const int32 TopItemLevel) {
    const TCHAR *Family = Ladder.Family.Name;
    const FLadderTier &First = Ladder.Tiers[0];
    Test.TestEqual(*FString::Printf(TEXT("%s weapons can roll their first tier from item level 1"), Family),
                   First.MinItemLevel, 1);
    Test.TestTrue(*FString::Printf(TEXT("%s weapons can roll their first tier at all (weight %.3f)"), Family,
                                   First.Weight),
                  First.Weight > 0.0f);

    float FirstStartMin = 0.0f;
    float FirstStartMax = 0.0f;
    if (!Test.TestTrue(*FString::Printf(TEXT("%s first tier resolves at item level 1"), Family),
                       First.Band.Resolve(1, FirstStartMin, FirstStartMax))) {
        return;
    }
    const auto InStep = [](const float Value, const float Start, const float FirstValue, const float FirstStart) {
        const float Expected = FirstValue * Start;
        return FMath::IsNearlyEqual(Value * FirstStart, Expected, 1.0e-3f * FMath::Max(1.0f, FMath::Abs(Expected)));
    };

    for (int32 Index = 1; Index < Ladder.Tiers.Num(); ++Index) {
        const FLadderTier &Lower = Ladder.Tiers[Index - 1];
        const FLadderTier &Upper = Ladder.Tiers[Index];
        const int32 UpperNumber = Index + 1;
        Test.TestTrue(*FString::Printf(TEXT("%s tier %d unlocks no earlier than tier %d (%d < %d)"), Family,
                                       UpperNumber, Index, Upper.MinItemLevel, Lower.MinItemLevel),
                      Upper.MinItemLevel >= Lower.MinItemLevel);
        Test.TestTrue(*FString::Printf(TEXT("%s tier %d is no more common than tier %d (%.3f > %.3f)"), Family,
                                       UpperNumber, Index, Upper.Weight, Lower.Weight),
                      Upper.Weight <= Lower.Weight);

        float UpperStartMin = 0.0f;
        float UpperStartMax = 0.0f;
        if (!Test.TestTrue(*FString::Printf(TEXT("%s tier %d resolves at item level 1"), Family, UpperNumber),
                           Upper.Band.Resolve(1, UpperStartMin, UpperStartMax))) {
            continue;
        }
        for (int32 ItemLevel = 1; ItemLevel <= TopItemLevel; ++ItemLevel) {
            float FirstMin = 0.0f;
            float FirstMax = 0.0f;
            float LowerMin = 0.0f;
            float LowerMax = 0.0f;
            float UpperMin = 0.0f;
            float UpperMax = 0.0f;
            if (!Test.TestTrue(*FString::Printf(TEXT("%s tiers 1, %d and %d resolve at item level %d"), Family, Index,
                                                UpperNumber, ItemLevel),
                               First.Band.Resolve(ItemLevel, FirstMin, FirstMax)
                                   && Lower.Band.Resolve(ItemLevel, LowerMin, LowerMax)
                                   && Upper.Band.Resolve(ItemLevel, UpperMin, UpperMax))) {
                break;
            }
            const bool bAtLeastLower = Test.TestTrue(
                *FString::Printf(TEXT("%s tier %d rolls at least tier %d at item level %d (%.1f-%.1f against %.1f-%.1f)"),
                                 Family, UpperNumber, Index, ItemLevel, UpperMin, UpperMax, LowerMin, LowerMax),
                UpperMin >= LowerMin && UpperMax >= LowerMax);
            const bool bContiguous = Test.TestTrue(
                *FString::Printf(TEXT("%s tier %d starts within tier %d's reach at item level %d (%.1f above %.1f)"),
                                 Family, UpperNumber, Index, ItemLevel, UpperMin, LowerMax),
                UpperMin <= LowerMax);
            const bool bInStep = Test.TestTrue(
                *FString::Printf(TEXT("%s tier %d grows with item level in step with tier 1 at item level %d"),
                                 Family, UpperNumber, ItemLevel),
                InStep(UpperMin, UpperStartMin, FirstMin, FirstStartMin)
                    && InStep(UpperMax, UpperStartMax, FirstMax, FirstStartMax));
            if (!bAtLeastLower || !bContiguous || !bInStep) {
                break;
            }
        }
    }
}

void Track(FBandReading &Reading, const float Hits, const bool bHigher, const FString &Where) {
    if (bHigher ? Hits > Reading.Hits : Hits < Reading.Hits) {
        Reading.Hits = Hits;
        Reading.Where = Where;
    }
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicHitsToKillBandTest,
    "Mythic.Combat.WeaponDamage.HitsToKillBand",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

/**
 * Solo, world tier 1, no gear but the weapon: every normal-tier combatant at every level a world-tier-1 fight can
 * happen at, against a player of the same combat level holding a fresh weapon of the fight's item level. The shipped
 * effects run through a real ability system, so every authored magnitude, curve and calculation is the game's own.
 */
bool FMythicHitsToKillBandTest::RunTest(const FString &Parameters) {
    using namespace MythicHitsToKillBand;
    if (!TestNotNull(TEXT("engine is available"), GEngine)) {
        return false;
    }
    const UMythicCombatSettings *Settings = GetDefault<UMythicCombatSettings>();
    const FFloatInterval HitsToKill = Settings->HitsToKillTarget;

    IAssetRegistry &Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    // A fresh -Cmd run may still be scanning, and the class, item and proficiency lookups below need all of it.
    Registry.SearchAllAssets(true);

    const UClass *GameModeClass = LoadClass<AGameModeBase>(nullptr, GameModePath);
    const AGameModeBase *GameMode = GameModeClass ? GameModeClass->GetDefaultObject<AGameModeBase>() : nullptr;
    const UClass *GameStateClass = GameMode ? GameMode->GameStateClass.Get() : nullptr;
    const UClass *PlayerStateClass = GameMode ? GameMode->PlayerStateClass.Get() : nullptr;
    const AMythicGameState *GameState =
        GameStateClass ? Cast<AMythicGameState>(GameStateClass->GetDefaultObject()) : nullptr;
    const AMythicPlayerState *PlayerState =
        PlayerStateClass ? Cast<AMythicPlayerState>(PlayerStateClass->GetDefaultObject()) : nullptr;
    const UMythicAffixDefinition *Implicit = LoadObject<UMythicAffixDefinition>(nullptr, ImplicitDamagePath);
    const UMythicStatDefinition *ImplicitStat = Implicit ? Implicit->TargetStat.Asset.LoadSynchronous() : nullptr;
    const FGameplayAttribute DamagePerHit = UMythicAttributeSet_Offense::GetDamagePerHitAttribute();
    const FGameplayAttribute CombatXp = UMythicAttributeSet_Proficiencies::GetCombatProficiencyAttribute();
    const UProficiencyDefinition *CombatTrack = UProficiencyDefinition::FindByProgressAttribute(CombatXp);
    if (!TestNotNull(TEXT("the gameplay game mode names a Mythic game state"), GameState)
        || !TestNotNull(TEXT("the gameplay game mode names a Mythic player state"), PlayerState)
        || !TestNotNull(TEXT("the weapon damage implicit loads"), Implicit)
        || !TestTrue(TEXT("the weapon damage implicit raises DamagePerHit"),
                     ImplicitStat && ImplicitStat->Attribute == DamagePerHit)
        || !TestNotNull(TEXT("a proficiency track fills combat XP, so the player has a combat level"), CombatTrack)) {
        return false;
    }

    // A fresh weapon's affix context is its item type alone: rarity is not in it and fresh items carry no tags.
    TArray<FFamilyLadder> Ladders;
    TSet<const FMythicAffixTierProgressionDefinition *> ClaimedProgressions;
    const TArray<FWeaponFamily> Families = FamiliesFastestFirst();
    for (const FWeaponFamily &Family : Families) {
        const FMythicAffixTierProgressionDefinition *Progression =
            Implicit->ResolveTierProgression(FGameplayTagContainer(Family.Tag));
        if (!TestNotNull(*FString::Printf(TEXT("%s weapons resolve one damage progression"), Family.Name),
                         Progression)
            || !TestFalse(*FString::Printf(TEXT("%s weapons have tiers to roll"), Family.Name),
                          Progression->Tiers.IsEmpty())) {
            continue;
        }
        TestFalse(*FString::Printf(TEXT("%s weapons roll their own band, not the shared fallback"), Family.Name),
                  Progression->ApplicabilityQuery.IsEmpty());
        TestFalse(*FString::Printf(TEXT("%s weapons do not share another family's band"), Family.Name),
                  ClaimedProgressions.Contains(Progression));
        ClaimedProgressions.Add(Progression);

        FFamilyLadder Ladder{Family, {}};
        for (int32 Index = 0; Index < Progression->Tiers.Num(); ++Index) {
            const FMythicAffixTierDefinition &Tier = Progression->Tiers[Index];
            FLadderTier &Compiled = Ladder.Tiers.AddDefaulted_GetRef();
            Compiled.MinItemLevel = Tier.MinItemLevel;
            Compiled.Weight = Tier.TierWeight;
            TArray<FText> Errors;
            if (!TestTrue(*FString::Printf(TEXT("%s tier %d compiles"), Family.Name, Index + 1),
                          FMythicAffixCompiler::CompileMagnitudeBand(Tier.Magnitude, Compiled.Band, Errors))) {
                Ladder.Tiers.Reset();
                break;
            }
        }
        if (!Ladder.Tiers.IsEmpty()) {
            CheckLadder(*this, Ladder, GetDefault<UMythicDeveloperSettings>()->MaxLevel);
            Ladders.Add(MoveTemp(Ladder));
        }
    }
    if (Ladders.Num() != Families.Num()) {
        return false;
    }

    TArray<const UClass *> CombatantClasses;
    TSet<FTopLevelAssetPath> CombatantClassPaths;
    Registry.GetDerivedClassNames({AMythicNPCCharacter::StaticClass()->GetClassPathName()}, {}, CombatantClassPaths);
    TArray<FTopLevelAssetPath> SortedClassPaths = CombatantClassPaths.Array();
    SortedClassPaths.Sort([](const FTopLevelAssetPath &Left, const FTopLevelAssetPath &Right) {
        return Left.ToString() < Right.ToString();
    });
    for (const FTopLevelAssetPath &ClassPath : SortedClassPaths) {
        const UClass *EnemyClass = LoadClass<AMythicNPCCharacter>(nullptr, *ClassPath.ToString());
        if (!EnemyClass || EnemyClass->IsNative()
            || EnemyClass->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists)
            || EnemyClass->GetName().StartsWith(TEXT("SKEL_")) || EnemyClass->GetName().StartsWith(TEXT("REINST_"))) {
            continue;
        }
        const AMythicNPCCharacter *Enemy = EnemyClass->GetDefaultObject<AMythicNPCCharacter>();
        // An attack ability is what makes a body combat-trained and level-scaled; the band is for the normal tier.
        if (Enemy->GetAttackAbility().Get() && GetAITierInt(Enemy->GetEnemyTier()) == GetAITierInt(AI_TIER_NORMAL)) {
            CombatantClasses.Add(EnemyClass);
        }
    }
    if (!TestFalse(TEXT("the project ships normal-tier combatants to measure"), CombatantClasses.IsEmpty())) {
        return false;
    }

    UGameInstance *GameInstance = NewObject<UGameInstance>(GEngine);
    GameInstance->InitializeStandalone();
    ON_SCOPE_EXIT {
        GameInstance->Shutdown();
    };
    UWorld *World = GameInstance->GetWorld();
    if (!TestNotNull(TEXT("standalone world exists"), World)) {
        return false;
    }

    const TArray<TSubclassOf<UGameplayEffect>> WorldEffects =
        ReadEffectClasses(GameState, TEXT("WorldTierAttributesInitializationEffect"));
    const TArray<TSubclassOf<UGameplayEffect>> PlayerEffects =
        ReadEffectClasses(PlayerState, TEXT("DefaultGameplayEffects"));
    UAbilitySystemComponent *WorldTier = MakeAbilitySystemLike(*World, *GameStateClass);
    UAbilitySystemComponent *Player = MakeAbilitySystemLike(*World, *PlayerStateClass);
    if (!TestFalse(TEXT("the game state names its world-tier effect"), WorldEffects.IsEmpty())
        || !TestFalse(TEXT("the player state lists its default effects"), PlayerEffects.IsEmpty())
        || !TestNotNull(TEXT("the world-tier ability system exists"), WorldTier)
        || !TestNotNull(TEXT("the player ability system exists"), Player)
        || !ApplyDefaultEffects(*this, TEXT("World tier 1"), *WorldTier, WorldEffects)
        || !ApplyDefaultEffects(*this, TEXT("The player"), *Player, PlayerEffects)) {
        return false;
    }
    const float WorldItemLevelBase = WorldTier->GetNumericAttribute(UWorldTierAttributes::GetItemLevelBaseAttribute());
    const float SoloWorldHealth = static_cast<float>(FMythicEnemyScaling::ComputeStatMultiplier(
        1, 0.0f, 0.0f,
        WorldTier->GetNumericAttribute(UWorldTierAttributes::GetEnemyHealthMultiplierAttribute()),
        WorldTier->GetNumericAttribute(UWorldTierAttributes::GetEnemyDamageMultiplierAttribute())).X);

    // UProficiencyComponent seeds the track's capacity when it binds; combat XP is what levels the player.
    Player->SetNumericAttributeBase(
        UMythicAttributeSet_Proficiencies::GetCombatProficiencyMaxAttribute(),
        FMath::CeilToFloat(UProficiencyDefinition::CalcCumulativeXPForLevel(CombatTrack->MaxLevel, CombatTrack)));

    // ResolveCombatLevelAt: the danger tier's level, raised by the world tier's item-level floor.
    int32 TopDangerLevel = 1;
    for (const auto &Row : Settings->CombatantLevelByDangerTier) {
        TopDangerLevel = FMath::Max(TopDangerLevel, Row.Value);
    }
    const int32 TopLevel = TopDangerLevel + FMath::Max(0, FMath::RoundToInt(WorldItemLevelBase) - 1);

    TArray<FCombatant> Combatants;
    for (const UClass *EnemyClass : CombatantClasses) {
        const AMythicNPCCharacter *Enemy = EnemyClass->GetDefaultObject<AMythicNPCCharacter>();
        FCombatant &Combatant = Combatants.AddDefaulted_GetRef();
        Combatant.Name = EnemyClass->GetName();
        Combatant.Name.RemoveFromEnd(TEXT("_C"));
        Combatant.Tier = Enemy->GetEnemyTier();
        Combatant.AbilitySystem = MakeAbilitySystemLike(*World, *EnemyClass);
        // AMythicNPCCharacter commits its instant baselines before its lasting layers.
        TArray<TSubclassOf<UGameplayEffect>> EnemyEffects = Enemy->GetDefaultGameplayEffects();
        EnemyEffects.StableSort([](const TSubclassOf<UGameplayEffect> &Left, const TSubclassOf<UGameplayEffect> &Right) {
            return IsInstant(Left) && !IsInstant(Right);
        });
        if (!TestNotNull(*FString::Printf(TEXT("%s ability system exists"), *Combatant.Name), Combatant.AbilitySystem)
            || !ApplyDefaultEffects(*this, Combatant.Name, *Combatant.AbilitySystem, EnemyEffects)) {
            return false;
        }
    }
    FString CombatantNames;
    for (const FCombatant &Combatant : Combatants) {
        CombatantNames += (CombatantNames.IsEmpty() ? TEXT("") : TEXT(", ")) + Combatant.Name;
    }
    AddInfo(FString::Printf(
        TEXT("Measured %d normal-tier combatants (%s) at levels 1-%d with %d weapon families; the player's combat level stops at %d."),
        Combatants.Num(), *CombatantNames, TopLevel, Ladders.Num(), CombatTrack->MaxLevel));

    // Equipping a weapon lands its implicit roll on the target stat as one lasting modifier.
    UGameplayEffect *RollEffect = NewObject<UGameplayEffect>(GetTransientPackage());
    RollEffect->DurationPolicy = EGameplayEffectDurationType::Infinite;
    FGameplayModifierInfo RollModifier;
    RollModifier.Attribute = ImplicitStat->Attribute;
    RollModifier.ModifierOp = Implicit->ModifierOp;
    FSetByCallerFloat RollMagnitude;
    RollMagnitude.DataName = RollMagnitudeName;
    RollModifier.ModifierMagnitude = FGameplayEffectModifierMagnitude(RollMagnitude);
    RollEffect->Modifiers.Add(RollModifier);

    const auto ReadPlayer = [Player](const FGameplayAttribute &Attribute) -> float {
        return Attribute.IsValid() && Player->HasAttributeSetForAttribute(Attribute)
            ? Player->GetNumericAttribute(Attribute)
            : 0.0f;
    };
    const auto ScaledMaxHealth = [](UAbilitySystemComponent &Foe, const float HealthMultiplier) {
        const FGameplayEffectSpecHandle Spec =
            Foe.MakeOutgoingSpec(UMythicGE_CombatScaling::StaticClass(), 1.0f, Foe.MakeEffectContext());
        if (!Spec.IsValid()) {
            return 0.0f;
        }
        Spec.Data->SetSetByCallerMagnitude(GAS_SETBYCALLER_SCALING_HEALTH, HealthMultiplier);
        Spec.Data->SetSetByCallerMagnitude(GAS_SETBYCALLER_SCALING_DAMAGE, 1.0f);
        const FActiveGameplayEffectHandle Scaled = Foe.ApplyGameplayEffectSpecToSelf(*Spec.Data.Get());
        const float MaxHealth = Foe.GetNumericAttribute(UMythicAttributeSet_Life::GetMaxHealthAttribute());
        Foe.RemoveActiveGameplayEffect(Scaled);
        return Scaled.IsValid() ? MaxHealth : 0.0f;
    };

    TArray<FFamilyReadings> Readings;
    Readings.SetNum(Ladders.Num());
    for (int32 Level = 1; Level <= TopLevel; ++Level) {
        const int32 PlayerLevel = FMath::Min(Level, CombatTrack->MaxLevel);
        // XP writes are scaled as gains, so write from zero and read the level back.
        Player->SetNumericAttributeBase(CombatXp, 0.0f);
        Player->SetNumericAttributeBase(CombatXp, UProficiencyDefinition::CalcCumulativeXPForLevel(PlayerLevel, CombatTrack));
        if (!TestEqual(*FString::Printf(TEXT("combat XP brings the player to combat level %d"), PlayerLevel),
                       UProficiencyDefinition::CalcLevelAtXP(Player->GetNumericAttribute(CombatXp), CombatTrack),
                       PlayerLevel)) {
            return false;
        }

        const FGameplayAttribute CriticalDamage = UMythicAttributeSet_Offense::GetCriticalHitDamageAttribute();
        const float CriticalMultiplier = FMath::Max(1.0f, FMythicStatDiminishingRules::ApplyToBonus(
                                                              Settings->StatDiminishing, CriticalDamage,
                                                              ReadPlayer(CriticalDamage)));
        // The expected value of the crit roll, weighed as ComputeEffectivePressure weighs it.
        const float CriticalScale = 1.0f
            + MythicCombat::DiminishProbability(
                  ReadPlayer(UMythicAttributeSet_Offense::GetCriticalHitChanceAttribute()), Settings->ProbabilitySoftCap)
            * (CriticalMultiplier - 1.0f);
        const float Outgoing =
            FMath::Max(0.0f, ReadPlayer(UMythicAttributeSet_Offense::GetOutgoingDamageMultiplierAttribute()));

        const auto HitWith = [&](const FWeaponFamily &Family, const float Roll, float &OutDamage) {
            FGameplayEffectSpec Spec(RollEffect, Player->MakeEffectContext(), 1.0f);
            Spec.SetSetByCallerMagnitude(RollMagnitudeName, Roll);
            const FActiveGameplayEffectHandle Equipped = Player->ApplyGameplayEffectSpecToSelf(Spec);
            FMythicWeaponDamageProjection Projection;
            const bool bProjected = Equipped.IsValid()
                && MythicCombat::ResolveWeaponDamageProjection(
                    Player->GetNumericAttribute(DamagePerHit), FGameplayTagContainer(Family.Tag), ReadPlayer, Projection);
            Player->RemoveActiveGameplayEffect(Equipped);
            OutDamage = Projection.EffectiveAverageDamage * Outgoing * CriticalScale;
            return TestTrue(*FString::Printf(TEXT("level %d: a %s roll of %.0f projects a hit that does damage"),
                                             Level, Family.Name, Roll),
                            bProjected && OutDamage > 0.0f);
        };

        // The kill's own level floors the drop, as UMythicLifeComponent does, so the weapon matches the fight.
        const int32 ItemLevel =
            FMath::Max(FMythicEnemyScaling::ComputeDropItemLevel(WorldItemLevelBase, AI_TIER_NORMAL), Level);
        TArray<TArray<FTierHit>> FamilyHits;
        for (const FFamilyLadder &Ladder : Ladders) {
            TArray<FTierHit> &Hits = FamilyHits.AddDefaulted_GetRef();
            for (const FLadderTier &Tier : Ladder.Tiers) {
                if (Tier.MinItemLevel > ItemLevel) {
                    continue;
                }
                float RollMinimum = 0.0f;
                float RollMaximum = 0.0f;
                if (!TestTrue(*FString::Printf(TEXT("%s tiers resolve at item level %d"), Ladder.Family.Name, ItemLevel),
                              Tier.Band.Resolve(ItemLevel, RollMinimum, RollMaximum))) {
                    return false;
                }
                const float LowestRoll = Implicit->Quantization.Apply(RollMinimum);
                const float HighestRoll = Implicit->Quantization.Apply(RollMaximum);
                FTierHit &Hit = Hits.AddDefaulted_GetRef();
                Hit.Weight = Tier.Weight;
                if (!HitWith(Ladder.Family, LowestRoll, Hit.Lowest) || !HitWith(Ladder.Family, HighestRoll, Hit.Highest)
                    || !HitWith(Ladder.Family, 0.5f * (LowestRoll + HighestRoll), Hit.Middle)) {
                    return false;
                }
            }
            if (!TestFalse(*FString::Printf(TEXT("%s weapons have a tier at item level %d"), Ladder.Family.Name,
                                            ItemLevel),
                           Hits.IsEmpty())) {
                return false;
            }
        }

        const float LevelLow = MythicCombat::SampleOpenEnded(GameState->HealthMinCurveRowHandle,
                                                             static_cast<float>(Level),
                                                             Settings->CombatantHealthTailGrowth);
        const float LevelHigh = MythicCombat::SampleOpenEnded(GameState->HealthMaxCurveRowHandle,
                                                              static_cast<float>(Level),
                                                              Settings->CombatantHealthTailGrowth);
        for (const FCombatant &Combatant : Combatants) {
            UAbilitySystemComponent &Foe = *Combatant.AbilitySystem;
            // ApplyCombatScaling places each entity at a stable percentile between the two level curves.
            const float Scaling = SoloWorldHealth * FMythicEnemyScaling::GetTierScaling(Combatant.Tier).HealthMult;
            const float WeakestHealth = ScaledMaxHealth(Foe, Scaling * FMath::Min(LevelLow, LevelHigh));
            const float MedianHealth = ScaledMaxHealth(Foe, Scaling * FMath::Lerp(LevelLow, LevelHigh, 0.5f));
            const float ToughestHealth = ScaledMaxHealth(Foe, Scaling * FMath::Max(LevelLow, LevelHigh));
            const float Armor = FMath::Max(0.0f, Foe.GetNumericAttribute(UMythicAttributeSet_Defense::GetArmorAttribute()));
            const float Landed =
                FMath::Max(0.0f, Foe.GetNumericAttribute(UMythicAttributeSet_Defense::GetIncomingDamageMultiplierAttribute()))
                * (1.0f - GameState->GetArmorMitigation(Armor));
            if (!TestTrue(*FString::Printf(TEXT("level %d %s has health and takes damage"), Level, *Combatant.Name),
                          WeakestHealth > 0.0f && Landed > 0.0f)) {
                return false;
            }

            float PreviousTypical = 0.0f;
            const TCHAR *PreviousFamily = nullptr;
            for (int32 FamilyIndex = 0; FamilyIndex < Ladders.Num(); ++FamilyIndex) {
                const TCHAR *Family = Ladders[FamilyIndex].Family.Name;
                const TArray<FTierHit> &Hits = FamilyHits[FamilyIndex];
                const FTierHit &FirstTier = Hits[0];
                const float Slowest = ToughestHealth / (FirstTier.Lowest * Landed);
                const float Fastest = WeakestHealth / (FirstTier.Highest * Landed);
                const float Typical = MedianHealth / (FirstTier.Middle * Landed);

                // A typical drop: the tier picked by weight among those the item level unlocks, rolling its middle.
                float WeightedHit = 0.0f;
                float TotalWeight = 0.0f;
                for (const FTierHit &Hit : Hits) {
                    WeightedHit += Hit.Weight * Hit.Middle;
                    TotalWeight += Hit.Weight;
                }
                const float TypicalDrop = MedianHealth * TotalWeight / (WeightedHit * Landed);

                const FString Where = FString::Printf(TEXT("%s level %d"), *Combatant.Name, Level);
                FFamilyReadings &Reading = Readings[FamilyIndex];
                Track(Reading.FirstTierFastest, Fastest, false, Where);
                Track(Reading.FirstTierSlowest, Slowest, true, Where);
                Track(Reading.TypicalDropFastest, TypicalDrop, false, Where);
                Track(Reading.TypicalDropSlowest, TypicalDrop, true, Where);

                TestTrue(*FString::Printf(
                             TEXT("%s: the lowest first-tier %s roll kills the toughest one in at most %.0f hits (%.1f)"),
                             *Where, Family, HitsToKill.Max, Slowest),
                         Slowest <= HitsToKill.Max);
                TestTrue(*FString::Printf(
                             TEXT("%s: the highest first-tier %s roll kills the weakest one in at least %.0f hits (%.1f)"),
                             *Where, Family, HitsToKill.Min, Fastest),
                         Fastest >= HitsToKill.Min);
                TestTrue(*FString::Printf(
                             TEXT("%s: a typical %s drop kills a typical one in %.0f-%.0f hits (%.1f)"),
                             *Where, Family, HitsToKill.Min, HitsToKill.Max, TypicalDrop),
                         TypicalDrop >= HitsToKill.Min && TypicalDrop <= HitsToKill.Max);
                if (PreviousFamily) {
                    TestTrue(*FString::Printf(TEXT("%s: a typical first-tier %s kill (%.1f hits) is faster than a %s kill (%.1f)"),
                                              *Where, PreviousFamily, PreviousTypical, Family, Typical),
                             PreviousTypical < Typical);
                }
                PreviousTypical = Typical;
                PreviousFamily = Family;
            }
        }
    }

    for (int32 FamilyIndex = 0; FamilyIndex < Ladders.Num(); ++FamilyIndex) {
        const FFamilyReadings &Reading = Readings[FamilyIndex];
        AddInfo(FString::Printf(
            TEXT("%s: first tier %.2f hits at fastest (%s), %.2f at slowest (%s); a typical drop %.2f (%s) to %.2f (%s)."),
            Ladders[FamilyIndex].Family.Name, Reading.FirstTierFastest.Hits, *Reading.FirstTierFastest.Where,
            Reading.FirstTierSlowest.Hits, *Reading.FirstTierSlowest.Where, Reading.TypicalDropFastest.Hits,
            *Reading.TypicalDropFastest.Where, Reading.TypicalDropSlowest.Hits, *Reading.TypicalDropSlowest.Where));
    }

    // Every shipped weapon must roll this implicit and belong to a family measured above, so a new weapon class
    // or a profile that drops the implicit cannot slip past the band.
    FARFilter Filter;
    Filter.PackagePaths.Add(TEXT("/Game"));
    Filter.ClassPaths.Add(UItemDefinition::StaticClass()->GetClassPathName());
    Filter.bRecursivePaths = true;
    Filter.bRecursiveClasses = true;
    TArray<FAssetData> ItemAssets;
    Registry.GetAssets(Filter, ItemAssets);

    const FSoftObjectPath ImplicitPath(Implicit);
    TArray<int32> WeaponsPerFamily;
    WeaponsPerFamily.SetNumZeroed(Families.Num());
    for (const FAssetData &Asset : ItemAssets) {
        UItemDefinition *Item = Cast<UItemDefinition>(Asset.GetAsset());
        if (!Item || !Item->ItemType.MatchesTag(ITEMIZATION_TYPE_EQUIPMENT_WEAPON)) {
            continue;
        }
        const FString ItemName = Asset.AssetName.ToString();
        const int32 FamilyIndex = Families.IndexOfByPredicate([Item](const FWeaponFamily &Family) {
            return Family.Tag == Item->ItemType;
        });
        if (TestTrue(*FString::Printf(TEXT("%s is one of the measured weapon families"), *ItemName),
                     FamilyIndex != INDEX_NONE)) {
            ++WeaponsPerFamily[FamilyIndex];
        }

        const UAffixesFragment *Affixes = UItemDefinition::GetFragment<UAffixesFragment>(Item);
        const UMythicAffixProfile *Profile =
            Affixes ? Affixes->AffixesConfig.AffixProfile.Asset.LoadSynchronous() : nullptr;
        const FMythicAffixGrantSpec *Grant = Profile
            ? Profile->GuaranteedGrants.FindByPredicate([&ImplicitPath](const FMythicAffixGrantSpec &Spec) {
                  return Spec.AffixDefinition.Asset.ToSoftObjectPath() == ImplicitPath;
              })
            : nullptr;
        if (TestNotNull(*FString::Printf(TEXT("%s is guaranteed the weapon damage implicit"), *ItemName), Grant)) {
            TestEqual(*FString::Printf(TEXT("%s rolls the implicit tier by item level, so it can land on the first tier"),
                                       *ItemName),
                      Grant->TierMode, EMythicAffixGrantTierMode::WeightedEligible);
        }
    }
    for (int32 FamilyIndex = 0; FamilyIndex < Families.Num(); ++FamilyIndex) {
        TestTrue(*FString::Printf(TEXT("the project ships at least one %s weapon"), Families[FamilyIndex].Name),
                 WeaponsPerFamily[FamilyIndex] > 0);
    }
    return true;
}

#endif
