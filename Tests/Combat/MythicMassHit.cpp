#include "Tests/Combat/MythicMassHit.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "GAS/MythicCombatComponent.h"
#include "GAS/Abilities/MythicAbilityActionTypes.h"
#include "GAS/Abilities/MythicDamageContainer.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicWeaponDamageEffects.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/MythicTags_Inventory.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "MassEntitySubsystem.h"
#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

namespace MythicMassHit {
namespace {
FMassEntityManager &Entities(const UMythicLivingWorldSubsystem &Living) {
    return Living.GetWorld()->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
}

template <typename TUse>
auto WithHit(const FMythicStrikeTarget &Attacker, float Damage, FGameplayTag Origin, TUse Use) {
    const auto &None = FGameplayTagContainer::EmptyContainer;
    const auto Read = [Damage](const FGameplayAttribute &Stat, const FGameplayTagContainer &) {
        if (Stat == UMythicAttributeSet_Offense::GetDamagePerHitAttribute()) return Damage;
        return Stat == UMythicAttributeSet_Offense::GetOutgoingDamageMultiplierAttribute() ? 1.f : 0.f;
    };
    return Use(MythicMassCombat::FAttack{Attacker.Id, FVector::ZeroVector, None, None, None,
        Origin.IsValid() ? Origin : FGameplayTag(GAS_HIT_DIRECTWEAPON), Read});
}

template <typename TUse>
auto WithStatus(const FMythicStrikeTarget &Attacker, TUse Use) {
    const auto &None = FGameplayTagContainer::EmptyContainer;
    // Damage, power and duration stats all scale a status.
    const auto Read = [](const FGameplayAttribute &, const FGameplayTagContainer &) { return 1.f; };
    MythicMassCombat::FAttack Attack{Attacker.Id, FVector::ZeroVector, None, None, None, GAS_HIT_TALENT, Read};
    return Use(Attack);
}
}

FMythicStrikeTarget Subject(const UMythicLivingWorldSubsystem &Living, FMassEntityHandle Entity) {
    return {Entity, Entities(Living).GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId()};
}

MythicMassCombat::FReceipt NpcHitsNpc(UMythicLivingWorldSubsystem &Living, FMassEntityHandle Attacker, FMassEntityHandle Victim,
        float Damage, FGameplayTag Origin) {
    MythicMassCombat::FReceipt Receipt;
    WithHit(Subject(Living, Attacker), Damage, Origin, [&](const MythicMassCombat::FAttack &Attack) {
        Living.MassCombat().Receive(Entities(Living), Attack, {Subject(Living, Victim)}, {}, Receipt);
    });
    return Receipt;
}

MythicMassCombat::FReceipt NpcHitsPlayer(UMythicLivingWorldSubsystem &Living, FMassEntityHandle Attacker, AActor &Player,
        float Damage, FGameplayTag Origin) {
    MythicMassCombat::FReceipt From, Receipt;
    const auto Source = Subject(Living, Attacker);
    if (!Living.MassCombat().Describe(Entities(Living), Source, From)) return Receipt;
    auto &Incidents = Living.GetWorld()->GetSubsystem<UMythicActionEventSubsystem>()->GetCombatIncidents();
    From.Key = Incidents.Reserve(nullptr, Player, Source.Id);
    WithHit(Source, Damage, Origin, [&](const MythicMassCombat::FAttack &Attack) {
        UMythicDamageApplication::ApplyFromMass(Player, Attack, FHitResult(), From, Receipt);
    });
    return Receipt;
}

FMythicAbilityDamageResult PlayerHitsNpc(UMythicLivingWorldSubsystem &Living, UMythicCombatComponent &Attacker,
        FMassEntityHandle Victim, float Damage, bool bCritical, const UAttackFragment *Weapon, const FHitResult &Contact) {
    Attacker.SetNumericAttributeBase(UMythicAttributeSet_Offense::GetDamagePerHitAttribute(), Damage);
    auto Context = Attacker.MakeEffectContext();
    Context.AddSourceObject(Weapon);
    FMythicGameplayEffectContext::ExtractEffectContext(Context)->DamageOrigin = GAS_HIT_DIRECTWEAPON;
    if (bCritical) UMythicGameplayEffectContextLibrary::SetCriticalHit(Context, true);
    FMythicAbilityDamageResult Outcome;
    FMythicMassDamageSource Source;
    FGameplayTagContainer WeaponTags;
    if (Weapon) Weapon->GetOwningItemInstance()->AppendTypeTags(WeaponTags, ITEMIZATION_TYPE_EQUIPMENT_WEAPON);
    if (!Source.Capture(MythicWeaponDamage::GetApplicationEffectClass().GetDefaultObject(), Attacker, WeaponTags)) return Outcome;
    MythicCombat::ApplyMassContact(Living.MassCombat(), Entities(Living), {Subject(Living, Victim), Contact},
        UMythicCombatRelationshipLibrary::ResolveEntityId(Attacker.GetAvatarActor()), {}, Attacker, Context, Source, &Outcome);
    return Outcome;
}

FGameplayEffectContextHandle MakeWeaponContext(const UMythicCombatComponent &Attacker) {
    auto Handle = Attacker.MakeEffectContext();
    FMythicGameplayEffectContext::ExtractEffectContext(Handle)->DamageOrigin = GAS_HIT_DIRECTWEAPON;
    return Handle;
}

bool ActorHitsActor(UMythicCombatComponent &Attacker, AActor &Target, FGameplayEffectContextHandle Handle) {
    if (!Handle.IsValid()) Handle = MakeWeaponContext(Attacker);
    if (!Handle.GetHitResult()) {
        FHitResult Contact;
        Contact.HitObjectHandle = FActorInstanceHandle(&Target);
        Contact.ImpactPoint = Contact.Location = Target.GetActorLocation();
        Handle.AddHitResult(Contact);
    }
    // A real cast reserves its rolls before the contact.
    if (auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Handle); Context->ActionSnapshot && !Context->SourceRolls.IsValid()) {
        Context->SourceRolls = MythicCombat::ReserveHit(Attacker.GetAvatarActor(), &Target);
    }
    FMythicMassDamageSource Damage;
    return Damage.Capture(MythicWeaponDamage::GetApplicationEffectClass().GetDefaultObject(), Attacker, {})
        && MythicCombat::ApplyActorContact(Attacker, Target, Handle, Damage);
}

bool NpcGivesNpcStatus(UMythicLivingWorldSubsystem &Living, FMassEntityHandle Attacker, FMassEntityHandle Victim,
        FGameplayTag Status, float Seconds) {
    const auto Source = Subject(Living, Attacker);
    const auto Target = Subject(Living, Victim);
    auto &Combat = Living.MassCombat();
    auto &Manager = Entities(Living);
    return WithStatus(Source, [&](const MythicMassCombat::FAttack &Attack) {
        return Combat.ApplyStatus(Manager, Attack, Target, Status, Seconds, Combat.Reserve(Manager, Source.Id, Target), 0.f);
    });
}

bool NpcGivesPlayerStatus(UMythicLivingWorldSubsystem &Living, FMassEntityHandle Attacker, AActor &Player,
        FGameplayTag Status, float Seconds, const FMythicReactionPath &Reactions) {
    const auto Source = Subject(Living, Attacker);
    auto &Incidents = Living.GetWorld()->GetSubsystem<UMythicActionEventSubsystem>()->GetCombatIncidents();
    const auto Key = Incidents.Reserve(nullptr, Player, Source.Id);
    return WithStatus(Source, [&](MythicMassCombat::FAttack &Attack) {
        Attack.Reactions = Reactions;
        return UMythicStatusRegistry::ApplyFromMass(Player, Attack, Status, Seconds, Key, 0.f);
    });
}
}
#endif
