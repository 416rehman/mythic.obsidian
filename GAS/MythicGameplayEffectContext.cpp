#include "MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"

#include "Abilities/GameplayAbility.h"
#include "AbilitySystemComponent.h"
#include "GameplayEffectExecutionCalculation.h"
#include "AI/NPCs/MythicNpcCombat.h"
#include "AI/NPCs/MythicNpcHusk.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "Progression/Runes/MythicRuneDefinition.h"
#include "GAS/Abilities/MythicGA_Skill.h"
#include "Progression/Skills/MythicSkillDefinition.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "Itemization/Inventory/Fragments/Passive/TalentFragment.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "Engine/HitResult.h"
#include "Engine/NetSerialization.h"
#include "UObject/CoreNet.h"

#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicGameplayEffectContext)

FMythicTerminalKill FMythicTerminalKill::Capture(AActor *Source, AActor *Victim) {
    FMythicTerminalKill Kill;
    Kill.Source = Source;
    Kill.Victim = Victim;
    if (Victim) {
        Kill.Location = Victim->GetActorLocation();
        Kill.VictimId = UMythicCombatRelationshipLibrary::ResolveEntityId(Victim);
        if (const auto *Npc = Cast<AMythicNpcHusk>(Victim)) {
            Kill.Activation = Npc->GetActivation();
            Kill.NpcFaction = MythicCurrency::ResolveActorFactionTag(Npc);
            Kill.NpcRole = Npc->GetRoleTag();
        } else if (auto *Presentation = Victim->FindComponentByClass<UMythicEntityPresentationComponent>()) {
            Kill.Presentation = Presentation;
            Kill.Instance = Presentation->GetPresentationInstance();
        }
    }
    Kill.bHostile = UMythicCombatRelationshipLibrary::IsHostileForAbilityEffects(Source, Victim);
    return Kill;
}

bool FMythicTerminalKill::IsSameVictim(const AActor *Target) const {
    if (!IsValid(Target) || Victim.Get() != Target) {
        return false;
    }
    if (const auto *Npc = Cast<AMythicNpcHusk>(Target)) {
        return Activation && Activation == Npc->GetActivation();
    }
    const auto *Current = Target->FindComponentByClass<UMythicEntityPresentationComponent>();
    if (!Current) {
        return Presentation.IsExplicitlyNull();
    }
    if (Current != Presentation.Get()) {
        return false;
    }
    const FMythicEntityPresentationInstance CurrentInstance = Current->GetPublicIdentitySnapshot().Instance;
    return !CurrentInstance.IsValid() || CurrentInstance == Instance;
}

namespace {
// Wire format for the rune multiplier: signed, +-1024x, steps of about 1e-4. Clients only present it; the server has
// already dealt the exact damage.
constexpr int32 BonusDamageMultiplierNetMax = 1024;
constexpr uint32 BonusDamageMultiplierNetBits = 24;

// Writes bSet when saving and returns the bit read when loading, so one call gates both directions.
bool SerializeFlag(FArchive &Ar, const bool bSet) {
    uint8 Bit = bSet ? 1 : 0;
    Ar.SerializeBits(&Bit, 1);
    return Bit != 0;
}

bool CanReplicate(const UObject *Object) {
    return Object && Object->IsSupportedForNetworking();
}

// Goes through an untyped weak reference, the way the base fields travel, so a stream naming the wrong class loads
// null rather than a mistyped pointer. A load starts from null because a reference the package map cannot resolve
// leaves the pointer untouched, and a reused context would keep the last one it read.
template <typename T>
void SerializeReference(FArchive &Ar, TWeakObjectPtr<const T> &Reference) {
    TWeakObjectPtr<UObject> Object = Ar.IsLoading() ? nullptr : const_cast<T *>(Reference.Get());
    Ar << Object;
    if (Ar.IsLoading()) {
        Reference = Cast<T>(Object.Get());
    }
}
}

FMythicGameplayEffectContext *FMythicGameplayEffectContext::ExtractEffectContext(struct FGameplayEffectContextHandle Handle) {
    FGameplayEffectContext *BaseEffectContext = Handle.Get();
    if ((BaseEffectContext != nullptr) && BaseEffectContext->GetScriptStruct()->IsChildOf(StaticStruct())) {
        return static_cast<FMythicGameplayEffectContext *>(BaseEffectContext);
    }

    return nullptr;
}

const float *FMythicGameplayEffectContext::FindHitBase(const FGameplayEffectAttributeCaptureDefinition &Capture) const {
    return HitBases && Capture.AttributeSource == EGameplayEffectAttributeCaptureSource::Source
        ? HitBases->Find(Capture.AttributeToCapture) : nullptr;
}

bool FMythicGameplayEffectContext::Evaluate(const FGameplayEffectAttributeCaptureSpec &Capture,
        const FAggregatorEvaluateParameters &Evaluation, float &Value) const {
    if (const float *Base = FindHitBase(Capture.GetBackingDefinition())) {
        return Capture.AttemptCalculateAttributeMagnitudeWithBase(Evaluation, *Base, Value);
    }
    return Capture.AttemptCalculateAttributeMagnitude(Evaluation, Value);
}

bool FMythicGameplayEffectContext::Evaluate(const FGameplayEffectCustomExecutionParameters &Execution,
        const FGameplayEffectAttributeCaptureDefinition &Capture, const FAggregatorEvaluateParameters &Evaluation, float &Value) const {
    if (const float *Base = FindHitBase(Capture)) {
        return Execution.AttemptCalculateCapturedAttributeMagnitudeWithBase(Capture, Evaluation, *Base, Value);
    }
    return Execution.AttemptCalculateCapturedAttributeMagnitude(Capture, Evaluation, Value);
}

bool FMythicGameplayEffectContext::ReadSource(UAbilitySystemComponent &Source, const FGameplayAttribute &Attribute,
        const FAggregatorEvaluateParameters &Evaluation, float &Value) const {
    if (!Attribute.IsValid() || !Source.HasAttributeSetForAttribute(Attribute)) return false;
    const float *Base = HitBases ? HitBases->Find(Attribute) : nullptr;
    if (!Base) {
        Value = Source.GetNumericAttribute(Attribute);
        return true;
    }
    FGameplayEffectAttributeCaptureSpec Capture(FGameplayEffectAttributeCaptureDefinition(
        Attribute, EGameplayEffectAttributeCaptureSource::Source, false));
    Source.CaptureAttributeForGameplayEffect(Capture);
    return Capture.AttemptCalculateAttributeMagnitudeWithBase(Evaluation, *Base, Value);
}

void FMythicGameplayEffectContext::SetAbilitySource(const IMythicAbilitySourceInterface *InObject, float InSourceLevel) {
    AbilitySourceObject = MakeWeakObjectPtr(Cast<const UObject>(InObject));
}

const IMythicAbilitySourceInterface *FMythicGameplayEffectContext::GetAbilitySource() const {
    return Cast<IMythicAbilitySourceInterface>(AbilitySourceObject.Get());
}

const UPhysicalMaterial *FMythicGameplayEffectContext::GetPhysicalMaterial() const {
    if (const FHitResult *HitResultPtr = GetHitResult()) {
        return HitResultPtr->PhysMaterial.Get();
    }
    return nullptr;
}

bool FMythicGameplayEffectContext::IsSameSource(const FGameplayEffectContext &A, const FGameplayEffectContext &B) {
    const UObject *Source = A.GetSourceObject();
    return Source && Source == B.GetSourceObject() && A.GetAbility() == B.GetAbility();
}

void FMythicGameplayEffectContext::SetCause(const FGameplayEffectContext &Cause, const uint8 InTriggerClause) {
    bHasCause = true;
    CauseOrigin = Cause.GetScriptStruct()->IsChildOf(StaticStruct())
        ? static_cast<const FMythicGameplayEffectContext &>(Cause).DamageOrigin : FGameplayTag{};
    TriggerClause = InTriggerClause;
    if (!ensureMsgf(InTriggerClause <= MaxTriggerClause, TEXT("Trigger clause %d exceeds the context's limit of %d"),
                    static_cast<int32>(InTriggerClause), static_cast<int32>(MaxTriggerClause))) {
        TriggerClause = 0;
    }
    bCauseSameSource = IsSameSource(*this, Cause);
    if (bCauseSameSource) {
        CauseAbility.Reset();
        CauseSourceObject.Reset();
    }
    else {
        CauseAbility = Cause.GetAbility();
        CauseSourceObject = Cause.GetSourceObject();
    }
}

const UGameplayAbility *FMythicGameplayEffectContext::GetCauseAbility() const {
    if (!bHasCause) {
        return nullptr;
    }
    return bCauseSameSource ? GetAbility() : CauseAbility.Get();
}

const UObject *FMythicGameplayEffectContext::GetCauseSourceObject() const {
    if (!bHasCause) {
        return nullptr;
    }
    return bCauseSameSource ? GetSourceObject() : CauseSourceObject.Get();
}

const UMythicStatusEffectDefinition *FMythicGameplayEffectContext::GetStatusDefinition() const {
    return StatusDefinition.Get();
}

void FMythicGameplayEffectContext::SetStatusDefinition(const UMythicStatusEffectDefinition *InStatusDefinition) {
    StatusDefinition = InStatusDefinition;
}

FGameplayTag MythicEffectOrigin::Classify(const UGameplayAbility *Ability, const UObject *Source) {
    if ((Source && Source->IsA<UMythicSkillDefinition>()) || (Ability && Ability->IsA<UMythicGA_Skill>())) {
        return GAS_HIT_SKILL;
    }
    if (Source && Source->IsA<UMythicRuneDefinition>()) {
        return GAS_HIT_RUNE;
    }
    if (const UAttackFragment *Attack = Cast<UAttackFragment>(Source); Attack && Attack->GetOwningItemInstance()) {
        return GAS_HIT_DIRECTWEAPON;
    }
    if (Ability && FMythicNpcCombat::AttackClass(Source) == Ability->GetClass()) {
        return GAS_HIT_DIRECTWEAPON;
    }
    if (Source && Source->IsA<UTalentFragment>()) {
        return GAS_HIT_TALENT;
    }
    return FGameplayTag{};
}

bool FMythicGameplayEffectContext::NetSerialize(FArchive &Ar, UPackageMap *Map, bool &bOutSuccess) {
    if (Ar.IsLoading()) {
        HarmSequence = 0;
        StatusSource.Reset();
        MassParticipant = nullptr;
        MassSource = nullptr;
        MassTarget.Reset();
    }
    enum RepFlag {
        REP_Instigator,
        REP_EffectCauser,
        REP_AbilityCDO,
        REP_SourceObject,
        REP_Actors,
        REP_HitResult,
        REP_WorldOrigin,
        REP_HitIntents,
        REP_IsDodged,
        REP_ShieldAbsorbed,
        REP_RuneHit,
        REP_Origin,
        REP_Action,
        REP_Cause,
        REP_MAX
    };
    static_assert(REP_MAX <= 32, "FMythicGameplayEffectContext replication flags must fit in RepBits");

    bool bSuccess = true;
    bOutSuccess = false;
    uint32 RepBits = 0;
    if (Ar.IsSaving()) {
        if (ActionGroupId.IsValid()) RepBits |= 1 << REP_Action;
        if (DamageOrigin.IsValid() || SourceActivationId.IsValid() || ReactionGeneration>0
            || CanReplicate(StatusDefinition.Get())) RepBits |= 1 << REP_Origin;
        if (bHasCause) RepBits |= 1 << REP_Cause;
        if (bReplicateInstigator && Instigator.IsValid()) {
            RepBits |= 1 << REP_Instigator;
        }
        if (bReplicateEffectCauser && EffectCauser.IsValid()) {
            RepBits |= 1 << REP_EffectCauser;
        }
        if (AbilityCDO.IsValid()) {
            RepBits |= 1 << REP_AbilityCDO;
        }
        if (bReplicateSourceObject && SourceObject.IsValid()) {
            RepBits |= 1 << REP_SourceObject;
        }
        if (Actors.Num() > 0) {
            RepBits |= 1 << REP_Actors;
        }
        if (HitResult.IsValid()) {
            RepBits |= 1 << REP_HitResult;
        }
        if (bHasWorldOrigin) {
            RepBits |= 1 << REP_WorldOrigin;
        }
        if (!HitIntents.IsEmpty()) RepBits |= 1 << REP_HitIntents;
        if (bDodged) {
            RepBits |= 1 << REP_IsDodged;
        }
        if (ShieldAbsorbed > 0.0f) {
            RepBits |= 1 << REP_ShieldAbsorbed;
        }
        if (BonusDamageMultiplier != 1.0f || !HitTags.IsEmpty()) {
            RepBits |= 1 << REP_RuneHit;
        }
    }

    Ar.SerializeBits(&RepBits, REP_MAX);

    if (Ar.IsLoading()) {
        Instigator.Reset();
        EffectCauser.Reset();
        AbilityCDO.Reset();
        SourceObject.Reset();
        Actors.Reset();
        HitResult.Reset();
        WorldOrigin = FVector::ZeroVector;
        bHasWorldOrigin = false;
        HitIntents.Reset();
        IntentOverrides.Reset();
        bDodged = false;
        ShieldAbsorbed = 0.0f;
        BonusDamageMultiplier = 1.0f;
        HitTags.Reset();
        SourceRolls = {};
        HitRolls = {};
        RollBranch = 0;
    }

    if (RepBits & (1 << REP_Instigator)) {
        Ar << Instigator;
    }
    if (RepBits & (1 << REP_EffectCauser)) {
        Ar << EffectCauser;
    }
    if (RepBits & (1 << REP_AbilityCDO)) {
        Ar << AbilityCDO;
    }
    if (RepBits & (1 << REP_SourceObject)) {
        Ar << SourceObject;
    }
    if (RepBits & (1 << REP_Actors)) {
        SafeNetSerializeTArray_Default<31>(Ar, Actors);
    }
    if (RepBits & (1 << REP_HitResult)) {
        if (Ar.IsLoading()) {
            if (!HitResult.IsValid()) {
                HitResult = MakeShared<FHitResult>();
            }
        }
        bool bHitResultSuccess = true;
        HitResult->NetSerialize(Ar, Map, bHitResultSuccess);
        bSuccess &= bHitResultSuccess;
    }
    if (RepBits & (1 << REP_WorldOrigin)) {
        Ar << WorldOrigin;
        bHasWorldOrigin = true;
    }
    else {
        bHasWorldOrigin = false;
    }
    if (RepBits & (1 << REP_HitIntents)) {
        bool bIntentSuccess = true;
        HitIntents.NetSerialize(Ar, Map, bIntentSuccess);
        bSuccess &= bIntentSuccess;
    }
    if (RepBits & (1 << REP_IsDodged)) {
        Ar << bDodged;
    }
    if (RepBits & (1 << REP_ShieldAbsorbed)) {
        Ar << ShieldAbsorbed;
    }
    if (RepBits & (1 << REP_RuneHit)) {
        if (Ar.IsSaving()) {
            WriteFixedCompressedFloat<BonusDamageMultiplierNetMax, BonusDamageMultiplierNetBits>(BonusDamageMultiplier, Ar);
        }
        else {
            ReadFixedCompressedFloat<BonusDamageMultiplierNetMax, BonusDamageMultiplierNetBits>(BonusDamageMultiplier, Ar);
        }
        bool bHitTagsSuccess = true;
        HitTags.NetSerialize(Ar, Map, bHitTagsSuccess);
        bSuccess &= bHitTagsSuccess;
    }

    if (Ar.IsLoading()) Reactions = {};
    if (RepBits & (1 << REP_Origin)) {
        bool bOriginSuccess = true;
        DamageOrigin.NetSerialize(Ar, Map, bOriginSuccess);
        bSuccess &= bOriginSuccess;
        Ar.SerializeIntPacked(ReactionGeneration);
        if (SerializeFlag(Ar, SourceActivationId.IsValid())) {
            Ar << SourceActivationId;
        }
        else if (Ar.IsLoading()) {
            SourceActivationId.Invalidate();
        }
        if (SerializeFlag(Ar, CanReplicate(StatusDefinition.Get()))) {
            SerializeReference(Ar, StatusDefinition);
        }
        else if (Ar.IsLoading()) {
            StatusDefinition.Reset();
        }
    }
    else if (Ar.IsLoading()) {
        DamageOrigin = FGameplayTag{};
        SourceActivationId.Invalidate();
        ReactionGeneration = 0;
        StatusDefinition.Reset();
    }
    if (RepBits & (1 << REP_Action)) {
        bSuccess &= UPackageMap::StaticSerializeName(Ar,ActionId);
        Ar << ActionGroupId; Ar << ActionOccurrenceId;
        bool bTagsSuccess=true; ActionFacets.NetSerialize(Ar,Map,bTagsSuccess); bSuccess &= bTagsSuccess;
    } else if (Ar.IsLoading()) {
        ActionId=NAME_None; ActionGroupId.Invalidate(); ActionOccurrenceId.Invalidate(); ActionFacets.Reset();
    }
    if (RepBits & (1 << REP_Cause)) {
        bHasCause = true;
        // The same item can cause a periodic reaction. Source identity and origin equality are independent.
        if (SerializeFlag(Ar, CauseOrigin == DamageOrigin)) {
            if (Ar.IsLoading()) CauseOrigin = DamageOrigin;
        } else {
            bool bOriginSuccess = true;
            CauseOrigin.NetSerialize(Ar, Map, bOriginSuccess);
            bSuccess &= bOriginSuccess;
        }
        Ar.SerializeBits(&TriggerClause, TriggerClauseNetBits);
        bCauseSameSource = SerializeFlag(Ar, bCauseSameSource);
        if (!bCauseSameSource && SerializeFlag(Ar, CanReplicate(CauseAbility.Get()))) {
            SerializeReference(Ar, CauseAbility);
        }
        else if (Ar.IsLoading()) {
            CauseAbility.Reset();
        }
        if (!bCauseSameSource && SerializeFlag(Ar, CanReplicate(CauseSourceObject.Get()))) {
            SerializeReference(Ar, CauseSourceObject);
        }
        else if (Ar.IsLoading()) {
            CauseSourceObject.Reset();
        }
    }
    else if (Ar.IsLoading()) {
        bHasCause = false;
        CauseOrigin = FGameplayTag{};
        TriggerClause = 0;
        bCauseSameSource = false;
        CauseAbility.Reset();
        CauseSourceObject.Reset();
    }
    if (Ar.IsLoading()) {
        TerminalKill = nullptr;
        TerminalKillEvent = nullptr;
        bDamagePreDispatched = false;
        HitBases.Reset();
        ActionSnapshot.Reset(); ActionShare=1; ResolvedDamage={};
        OwnedShieldAbsorption.Reset(); ResolvedHealing={};
        PendingBuildups.Reset();
        AddInstigator(Instigator.Get(), EffectCauser.Get());
    }

    bOutSuccess = bSuccess && !Ar.IsError();
    return bOutSuccess;
}

void UMythicGameplayEffectContextLibrary::ResolveInstigator(AActor *Instigator, APawn *&OutPawn, AController *&OutController,
                                                            APlayerState *&OutPlayerState) {
    OutPawn = nullptr;
    OutController = nullptr;
    OutPlayerState = nullptr;

    if (!Instigator) {
        return;
    }

    if (APawn *AsPawn = Cast<APawn>(Instigator)) {
        OutPawn = AsPawn;
        OutController = AsPawn->GetController();
    }
    else if (AController *AsController = Cast<AController>(Instigator)) {
        OutController = AsController;
        OutPawn = AsController->GetPawn();
    }
    else if (APlayerState *AsPlayerState = Cast<APlayerState>(Instigator)) {
        OutPlayerState = AsPlayerState;
        OutController = AsPlayerState->GetOwningController();
        if (OutController) {
            OutPawn = OutController->GetPawn();
        }
        else {
            OutPawn = AsPlayerState->GetPawn();
        }
    }

    if (!OutPlayerState) {
        if (OutController) {
            OutPlayerState = OutController->PlayerState;
        }
        else if (OutPawn) {
            OutPlayerState = OutPawn->GetPlayerState();
        }
    }
}
