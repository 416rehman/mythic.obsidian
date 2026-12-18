#include "AI/NPCs/MythicNpcHusk.h"

#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/Death/MythicCorpse.h"
#include "Components/SceneComponent.h"
#include "GAS/Abilities/MythicGameplayAbility.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Survival.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Utility.h"
#include "GAS/AttributeSets/Shared/MythicCondition.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "Mass/MythicNpcAgent.h"
#include "MassEntitySubsystem.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicCombatSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"

AMythicNpcHusk::AMythicNpcHusk() {
    PrimaryActorTick.bCanEverTick = false;
    bReplicates = false;
    SetActorHiddenInGame(true);
    SetActorEnableCollision(false);
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
    ASC = CreateDefaultSubobject<UMythicAbilitySystemComponent>(TEXT("AbilitySystemComponent"));
    ASC->SetIsReplicated(false);
    Vitals = CreateDefaultSubobject<UMythicAttributeSet_Life>(TEXT("LifeAttributes"));
    Defense = CreateDefaultSubobject<UMythicAttributeSet_Defense>(TEXT("DefenseAttributes"));
    CreateDefaultSubobject<UMythicAttributeSet_Offense>(TEXT("OffenseAttributes"));
    CreateDefaultSubobject<UMythicAttributeSet_Utility>(TEXT("UtilityAttributes"));
    CreateDefaultSubobject<UMythicAttributeSet_Survival>(TEXT("SurvivalAttributes"));
    Life = CreateDefaultSubobject<UMythicLifeComponent>(TEXT("LifeComponent"));
    Life->SetIsReplicated(false);
}

UAbilitySystemComponent *AMythicNpcHusk::GetAbilitySystemComponent() const {
    return ASC;
}

void AMythicNpcHusk::Prepare(const UMythicNpcKindDefinition &Defaults, bool bUnarmed) {
    check(!Source.IsSet() && !IsNetMode(NM_Client));
    if (!Profile) {
        ASC->InitAbilityActorInfo(this, this);
        const auto UpdateVitality = [this](const FOnAttributeChangeData&) {
            if (!Source.IsSet() || Vitals->GetMaxHealth() <= UE_SMALL_NUMBER) return;
            if (auto* Views = GetWorld()->GetSubsystem<UMythicNpcReplicationSubsystem>()) {
                Views->SetVitality(Source, Vitals->GetHealth() / Vitals->GetMaxHealth());
            }
        };
        ASC->GetGameplayAttributeValueChangeDelegate(Vitals->GetHealthAttribute()).AddWeakLambda(this, UpdateVitality);
        ASC->GetGameplayAttributeValueChangeDelegate(Vitals->GetMaxHealthAttribute()).AddWeakLambda(this, UpdateVitality);
        ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_RECEIVED).AddWeakLambda(this, [this](const FGameplayEventData *Event) {
            if (!Event || !Source.IsSet() || Life->IsDead() || Life->IsPracticeTarget()) return;
            const auto *Hit = FMythicGameplayEffectContext::ExtractEffectContext(Event->ContextHandle);
            if (!Hit || !Hit->ResolvedDamage.bAccepted || Hit->ResolvedDamage.bDodged) return;
            const auto& Damage = Hit->ResolvedDamage;
            const auto* Rules = GetDefault<UMythicCombatSettings>()->DamageOrigins.Find(Damage.Origin);
            if (!Rules || Rules->DamageSenseWeight <= 0.f || Rules->ThreatWeight <= 0.f) return;
            auto* Mass = GetWorld()->GetSubsystem<UMassEntitySubsystem>();
            if (!Mass || !Mass->GetEntityManager().IsEntityActive(Source)) return;
            auto* Fight = Mass->GetMutableEntityManager().GetFragmentDataPtr<FMythicNpcFightFragment>(Source);
            if (!Fight) return;
            const auto Attacker = Damage.bPeriodic && Hit->StatusSource.IsValid()
                ? Hit->StatusSource : MythicCurrency::ResolveEntityId(Event->Instigator.Get());
            if (Attacker == Data.EntityId) return;
            Fight->RememberHit(Attacker, UMythicClockSubsystem::Now(*GetWorld()), Damage.HealthLost * Rules->ThreatWeight,
                MythicEncounter::GetTuning().Assessment.StruckMemorySeconds * Rules->DamageSenseWeight);
        });
        ASC->OnAbilityEnded.AddWeakLambda(this, [this](const FAbilityEndedData &Event) {
            if (Event.AbilitySpecHandle == Combat.Attack) ReleaseStrike();
        });
    }
    Profile = &Defaults;
    bCivilian = bUnarmed;
    const auto &Body = Defaults.Body;
    Life->XPReward = Body.Reward;
    Life->SharedKillCreditRange = Body.CreditRange;
    Life->LootDrop = Body.Loot;
    Life->CorpseClass = Body.Corpse;
    Combat.Prime(*ASC, Life->XPReward);
    Combat.PrepareAttack(*ASC, GetAttackClass());
}

bool AMythicNpcHusk::Bind(FMassEntityHandle Entity, const FMythicIdentityFragment &Identity, int32 Level,
                           const FTransform &Transform, const FMythicCondition &Condition, bool bEquip) {
    if (!Profile || !Condition.Subject.IsValid() || Source.IsSet() || !Entity.IsSet() || !Transform.IsValid()) return false;
    SetActorTransform(Transform);
    Source = Entity;
    Kind = Identity.GetKindTag();
    Data.EntityId = Condition.Subject;
    Data.Role = Identity.GetRoleTag();
    Data.Assignment = Identity.GetAssignment();
    Data.CombatLevel = Level;
    ++Activation;
    const auto Spec = Profile->MakeCombatSpec(Data, bCivilian);
    Life->BindEntityIdentity(Data.EntityId, Entity, Condition.Life.bRevivable, Spec.Job && Spec.Job->bPracticeTarget);
    Life->InitializeWithAbilitySystem(ASC);
    if (!Life->IsInitialized() || !Combat.Initialize(*ASC, *Life, *Vitals, Spec)) return false;
    if (bEquip) {
        auto *Living = GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
        const auto *Registry = Living ? Living->GetPersistentNPCRegistry() : nullptr;
        const auto *Resident = Registry ? Registry->FindNpcInventory(Data.EntityId) : nullptr;
        if (Resident && !Resident->bPossessionsClaimed && (!Resident->Possessions.IsEmpty() || !Resident->InventorySnapshot.IsEmpty())
            && !Equipment.Prepare(*this, Data.EntityId, *Resident)) return false;
    }
    return Condition.Restore(*ASC);
}

void AMythicNpcHusk::RefreshCombatScaling() {
    if (Combat.bReady) Combat.Refresh(*ASC, *Life, Profile->MakeCombatSpec(Data, bCivilian));
}

bool AMythicNpcHusk::HasStrikeSlot(const AActor *Victim) const {
    return Target.Matches(Victim) && HasStrikeSlot(Target.Id);
}

bool AMythicNpcHusk::HasStrikeSlot(const FMythicEntityId& Victim) const {
    if (!Combat.bReady || Target.Id != Victim || !Target.IsSet() || Life->IsDead() || Life->IsDowned()) return false;
    const auto* Brain = GetWorld()->GetSubsystem<UMythicCognitiveBrainSubsystem>();
    return Brain && Brain->GetEngagements().Holds(Data.EntityId, Victim);
}

bool AMythicNpcHusk::AllowsAbility(FGameplayAbilitySpecHandle Handle) const {
    return Handle != Combat.Attack || HasStrikeSlot(Target.Id);
}

bool AMythicNpcHusk::TryStrike(const FMythicStrikeTarget& Victim) {
    if (!Combat.Attack.IsValid() || !Victim.IsSet() || Target.IsSet()) return false;
    Target = Victim;
    if (HasStrikeSlot(Victim.Id) && ASC->TryActivateAbility(Combat.Attack)) return true;
    ReleaseStrike();
    return false;
}

void AMythicNpcHusk::ReleaseStrike() {
    if (auto *Brain = GetWorld()->GetSubsystem<UMythicCognitiveBrainSubsystem>()) Brain->ReleaseStrike(Data.EntityId);
    Target = {};
}

UClass *AMythicNpcHusk::GetAttackClass() const {
    return !bCivilian && Profile ? Profile->Body.Attack.Get() : nullptr;
}

bool AMythicNpcHusk::CanRelease() const {
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
    if (StudyActivation && StudyActivation == Activation) return false;
#endif
    if (!Combat.bReady || ASC->IsConditionTransitionActive() || Life->IsDowned()) return false;
    const auto *Brain = GetWorld()->GetSubsystem<UMythicCognitiveBrainSubsystem>();
    if (Brain && Brain->GetEngagements().Holds(Data.EntityId)) return false;
    return !ASC->GetActivatableAbilities().ContainsByPredicate([](const FGameplayAbilitySpec &Ability) { return Ability.IsActive(); });
}

void AMythicNpcHusk::SetEmotions(uint8 Desired) {
    const uint8 Changed = Desired ^ ActiveEmotions;
    if (!Changed) return;
    // Tag callbacks can return this host before all changes are published.
    const auto Apply = [this, Desired, Changed, Expected = Activation](uint8 Bit, FGameplayTag Tag) {
        if (!(Changed & Bit) || Activation != Expected) return;
        ActiveEmotions ^= Bit;
        if (Desired & Bit) ASC->AddLooseGameplayTag(Tag);
        else ASC->RemoveLooseGameplayTag(Tag);
    };
    Apply(MythicBrain::Despair, TAG_LIVINGWORLD_EMOTION_DESPAIR);
    Apply(MythicBrain::Fear, TAG_LIVINGWORLD_EMOTION_FEAR);
    Apply(MythicBrain::Grief, TAG_LIVINGWORLD_EMOTION_GRIEF);
    Apply(MythicBrain::Joy, TAG_LIVINGWORLD_EMOTION_JOY);
}

void AMythicNpcHusk::Park() {
    SetEmotions(0);
    ReleaseStrike();
    Source.Reset();
    Equipment.Release(false);
    Life->UninitializeFromAbilitySystem();
    Defense->ClearBuildupDeadlines();
    Combat.Reset(*ASC, GetAttackClass());
    Life->ClearEntityBinding();
    Data = {};
    Kind = {};
}
