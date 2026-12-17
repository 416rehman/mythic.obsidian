#include "AI/NPCs/MythicNpcCombat.h"

#include "AI/MythicTags_AI.h"
#include "AI/MonsterAffixes/MonsterAffixPool.h"
#include "AI/MonsterAffixes/MonsterAffixTypes.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "AI/NPCs/MythicNpcHusk.h"
#include "AI/NPCs/MythicNPCData.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "GAS/Abilities/MythicGameplayAbility.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Survival.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Effects/MythicEnemyScaling.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GameModes/Attributes/WorldAttributes.h"
#include "GameModes/GameState/MythicGameState.h"
#include "Settings/MythicCombatSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Territory/MythicDanger.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

namespace {
constexpr uint32 HealthSalt = 0x48EA17u;
constexpr uint32 DamageSalt = 0xD4A6E3u;

float LevelFactor(const FMythicEntityId& Id, int32 CombatLevel, const FCurveTableRowHandle &Low, const FCurveTableRowHandle &High,
                  float Growth, uint32 Salt) {
    const float Level = FMath::Max(1, CombatLevel);
    const float A = MythicCombat::SampleOpenEnded(Low, Level, Growth);
    const float B = MythicCombat::SampleOpenEnded(High, Level, Growth);
    FRandomStream Stream(HashCombineFast(GetTypeHash(Id), Salt));
    return FMath::Lerp(FMath::Min(A, B), FMath::Max(A, B), Stream.FRand());
}

float PositiveMultiplier(float Value) {
    return FMath::IsFinite(Value) && Value > 0.f ? Value : 1.f;
}

bool ApplyBaseline(UAbilitySystemComponent &ASC, const FMythicNpcCombatSpec &Spec, bool bInstant) {
    for (const auto &Class : Spec.Effects) {
        const UGameplayEffect *Effect = Class.GetDefaultObject();
        if (!Effect) return false;
        if ((Effect->DurationPolicy == EGameplayEffectDurationType::Instant) != bInstant) continue;
        FGameplayEffectContextHandle Context = ASC.MakeEffectContext();
        Context.AddSourceObject(ASC.GetAvatarActor());
        const auto Outgoing = ASC.MakeOutgoingSpec(Class, 1.f, Context);
        if (!Outgoing.IsValid()) return false;
        const auto Applied = ASC.ApplyGameplayEffectSpecToSelf(*Outgoing.Data.Get());
        if (!bInstant && !Applied.IsValid()) return false;
    }
    return true;
}
}

TArray<FGameplayTag> FMythicNpcCombatSpec::SelectAffixes(const AActor &Avatar) const {
    const int32 Rank = GetAITierInt(Tier);
    if (Rank <= 1 || !Id.IsValid()) return {};
    uint8 Danger = static_cast<uint8>(EMythicDangerTier::Safe);
    const auto *Living = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(Avatar.GetWorld());
    if (const auto *Grid = Living ? Living->GetTerritoryGrid() : nullptr) {
        Danger = static_cast<uint8>(Grid->GetCellDangerTier(Grid->WorldToCell(Avatar.GetActorLocation())));
    }
    const int32 Budget = FMonsterAffixSelector::ComputeAffixBudget(Rank, Danger);
    if (Budget <= 0) return {};
    const auto &Pool = Affixes && !Affixes->Defs.IsEmpty() ? Affixes->Defs : UMonsterAffixPool::GetDefaultPool();
    FRandomStream Stream(static_cast<int32>(GetTypeHash(Id)));
    return FMonsterAffixSelector::Select(Rank, Danger, Budget, Pool, Stream);
}

UClass *FMythicNpcCombat::AttackClass(const UObject *Source) {
    if (const auto *Husk = Cast<AMythicNpcHusk>(Source)) return Husk->GetAttackClass();
    const auto *Npc = Cast<AMythicNPCCharacter>(Source);
    return Npc ? Npc->GetAttackAbility().Get() : nullptr;
}

const UAttackFragment *FMythicNpcCombat::AttackWeapon(const UObject *Source, const UClass *Ability) {
    if (!Ability || AttackClass(Source) != Ability) return nullptr;
    if (const auto *Husk = Cast<AMythicNpcHusk>(Source)) return Husk->GetResidentWeapon();
    return CastChecked<AMythicNPCCharacter>(Source)->GetResidentWeapon();
}

void FMythicNpcCombat::Prime(UAbilitySystemComponent &ASC, float Reward) {
    BaseXP = Reward;
    if (IsPrimed()) return;
    TArray<FGameplayAttribute> Attributes;
    ASC.GetAllAttributes(Attributes);
    Bases.Reserve(Attributes.Num());
    for (const auto &Attribute : Attributes) {
        if (!Attribute.IsValid() || !ASC.HasAttributeSetForAttribute(Attribute)) continue;
        const float Base = ASC.GetNumericAttributeBase(Attribute);
        if (FMath::IsFinite(Base)) Bases.Emplace(Attribute, Base);
    }
}

void FMythicNpcCombat::ResetGrants(UAbilitySystemComponent &ASC, TSubclassOf<UMythicGameplayAbility> Skill) {
    const auto &Specs = ASC.GetActivatableAbilities();
    FGameplayAbilitySpec *Grant = Attack.IsValid() ? ASC.FindAbilitySpecFromHandle(Attack) : nullptr;
    const auto *Instance = Grant ? Cast<UMythicGameplayAbility>(Grant->GetPrimaryInstance()) : nullptr;
    if (!Instance || Grant->Ability != Skill.GetDefaultObject() || Grant->SourceObject.Get() != ASC.GetAvatarActor()
        || Grant->IsActive() || Grant->PendingRemove || Grant->RemoveAfterActivation || Grant->bActivateOnce
        || Grant->Level != 1 || Grant->InputID != INDEX_NONE || !Grant->GetDynamicSpecSourceTags().IsEmpty()
        || !Grant->SetByCallerTagMagnitudes.IsEmpty() || !Instance->CanRemainGrantedWhilePooled()) {
        Attack = {};
        if (!Specs.IsEmpty()) ASC.ClearAllAbilities();
        return;
    }
    Grant->InputPressed = false;
    if (Specs.Num() > 1) {
        FScopedAbilityListLock Scope(ASC);
        for (const auto &Other : Specs) {
            if (Other.Handle != Attack) ASC.ClearAbility(Other.Handle);
        }
    }
}

bool FMythicNpcCombat::PrepareAttack(UAbilitySystemComponent &ASC, TSubclassOf<UMythicGameplayAbility> Skill) {
    if (Attack.IsValid()) {
        const auto *Existing = ASC.FindAbilitySpecFromHandle(Attack);
        if (Existing && Existing->Ability == Skill.GetDefaultObject()) return true;
        if (Existing) ASC.ClearAbility(Attack);
        Attack = {};
    }
    if (!Skill) return true;
    Attack = ASC.GiveAbility(FGameplayAbilitySpec(Skill.GetDefaultObject(), 1, INDEX_NONE, ASC.GetAvatarActor()));
    return Attack.IsValid();
}

void FMythicNpcCombat::Reset(UAbilitySystemComponent &ASC, TSubclassOf<UMythicGameplayAbility> Skill) {
    bReady = false;
    auto *Values = CastChecked<UMythicAbilitySystemComponent>(&ASC);
    Values->ClearAbilityInput();
    ASC.CancelAllAbilities();
    FMonsterAffixGranter::RemoveMonsterAffixes(&ASC, Grants);
    ASC.RemoveActiveEffects(FGameplayEffectQuery());
    ResetGrants(ASC, Skill);
    ASC.RemoveAllGameplayCues();
    FGameplayTagContainer Owned;
    ASC.GetOwnedGameplayTags(Owned);
    for (const auto &Tag : Owned) ASC.SetLooseGameplayTagCount(Tag, 0);
    Scaling.Invalidate();
    Values->ResetNpcBases(Bases);
}

bool FMythicNpcCombat::Initialize(UAbilitySystemComponent &ASC, UMythicLifeComponent &Life,
                                   UMythicAttributeSet_Life &Vitals, const FMythicNpcCombatSpec &Spec) {
    AActor *Avatar = ASC.GetAvatarActor();
    if (!Avatar || !Avatar->HasAuthority() || !IsPrimed() || !ASC.GetSet<UMythicAttributeSet_Life>()
        || !ASC.GetSet<UMythicAttributeSet_Defense>() || !ASC.GetSet<UMythicAttributeSet_Offense>()
        || !ASC.GetSet<UMythicAttributeSet_Survival>() || !ASC.GetSet<UMythicAttributeSet_Utility>()) return false;

    const auto* Job = Spec.Job;
    if (Spec.Data.Assignment.IsValid() && !Job) return false;
    // Derived effects must see the rolled proficiencies on top of the instant baseline.
    if (!ApplyBaseline(ASC, Spec, true)) return false;
    if (Job && !CastChecked<UMythicAbilitySystemComponent>(&ASC)->SeedNpcProficiencies(Job->Proficiencies)) return false;
    if (!ApplyBaseline(ASC, Spec, false)) return false;
    if (!PrepareAttack(ASC, Spec.Attack)) return false;
    Refresh(ASC, Life, Spec);
    if (!Scaling.IsValid()) return false;
    for (const FGameplayTag &Tag : {Spec.BodyTag, Spec.Kind, Spec.Tier, Spec.Bestiary}) {
        if (Tag.IsValid() && !ASC.HasMatchingGameplayTag(Tag)) ASC.AddLooseGameplayTag(Tag);
    }
    if (Job) ASC.AddLooseGameplayTags(Job->Traits);
    else if (const auto* Definition = MythicNpcSpawner::GetKinds().Find(Spec.Kind)) ASC.AddLooseGameplayTags(Definition->Traits);
    const auto Selected = Spec.SelectAffixes(*Avatar);
    if (!Selected.IsEmpty()) Grants = FMonsterAffixGranter::GrantMonsterAffixes(&ASC, Selected, Spec.Affixes);

    const float Maximum = Life.GetMaxHealth();
    if (!FMath::IsFinite(Maximum) || Maximum <= 0.f) return false;
    Vitals.ResetForRespawn();
    Life.RestoreAfterDeath();
    const float Health = Life.GetHealth();
    bReady = FMath::IsFinite(Health) && Health > 0.f && FMath::IsNearlyEqual(Health, Maximum);
    return bReady;
}

FMythicTierScaling FMythicNpcCombat::ResolveScaling(const UWorld& World, const FMythicEntityId& Id, int32 CombatLevel,
    FGameplayTag TierTag, float PartyHealth, float PartyDamage, bool bTrained) {
    const auto *Game = World.GetGameState<AMythicGameState>();
    const auto *TierValues = Game ? Game->WorldTierAttributes : nullptr;
    const FVector2D Party = FMythicEnemyScaling::ComputeStatMultiplier(Game ? Game->PlayerArray.Num() : 1,
        PartyHealth, PartyDamage, TierValues ? TierValues->GetEnemyHealthMultiplier() : 1.f,
        TierValues ? TierValues->GetEnemyDamageMultiplier() : 1.f);
    auto Tier = FMythicEnemyScaling::GetTierScaling(TierTag);
    float MaxScale = Party.X * Tier.HealthMult;
    float DamageScale = Party.Y * Tier.DamageMult;
    // A civilian's level determines trade and loot. Only trained attackers gain combat stats from it.
    if (Game && bTrained) {
        const auto *Settings = GetDefault<UMythicCombatSettings>();
        MaxScale *= LevelFactor(Id, CombatLevel, Game->HealthMinCurveRowHandle, Game->HealthMaxCurveRowHandle,
                                Settings->CombatantHealthTailGrowth, HealthSalt);
        DamageScale *= LevelFactor(Id, CombatLevel, Game->DamageMinCurveRowHandle, Game->DamageMaxCurveRowHandle,
                                   Settings->CombatantDamageTailGrowth, DamageSalt);
    }
    Tier.HealthMult = PositiveMultiplier(MaxScale);
    Tier.DamageMult = PositiveMultiplier(DamageScale);
    return Tier;
}

void FMythicNpcCombat::Refresh(UAbilitySystemComponent &ASC, UMythicLifeComponent &Life, const FMythicNpcCombatSpec &Spec) {
    const float Fraction = bReady ? Life.GetHealthNormalized() : 0.f;
    const auto Tier = ResolveScaling(*ASC.GetWorld(), Spec.Id, Spec.Data.CombatLevel, Spec.Tier,
        Spec.PartyHealth, Spec.PartyDamage, !!Spec.Attack);
    if (Scaling.IsValid()) {
        ASC.RemoveActiveGameplayEffect(Scaling);
        Scaling.Invalidate();
    }
    auto Context = ASC.MakeEffectContext();
    Context.AddSourceObject(ASC.GetAvatarActor());
    auto Effect = ASC.MakeOutgoingSpec(UMythicGE_CombatScaling::StaticClass(), 1.f, Context);
    if (!Effect.IsValid()) return;
    Effect.Data->SetSetByCallerMagnitude(GAS_SETBYCALLER_SCALING_HEALTH, Tier.HealthMult);
    Effect.Data->SetSetByCallerMagnitude(GAS_SETBYCALLER_SCALING_DAMAGE, Tier.DamageMult);
    Scaling = ASC.ApplyGameplayEffectSpecToSelf(*Effect.Data.Get());
    if (!Scaling.IsValid()) return;
    if (bReady && !Life.IsDead() && FMath::IsFinite(Fraction)) {
        CastChecked<UMythicAbilitySystemComponent>(&ASC)->PreserveNpcHealth(Life, Fraction);
    }
    Life.XPReward = BaseXP * Tier.XpMult;
}
