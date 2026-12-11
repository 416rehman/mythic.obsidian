#include "MythicGameplayEffectContext.h"

#include "GAS/MythicCombatRelationshipLibrary.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "Engine/HitResult.h"
#include "Engine/NetSerialization.h"
#include "UObject/CoreNet.h"

#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"

#if UE_WITH_IRIS
#include "Iris/ReplicationState/PropertyNetSerializerInfoRegistry.h"
#include "Serialization/GameplayEffectContextNetSerializer.h"
#endif

#if UE_WITH_IRIS
namespace UE::Net {
    // FGameplayEffectContextNetSerializer only quantizes the engine base fields. Forward this derived context through
    // its legacy NetSerialize implementation so Iris also carries Mythic hit metadata.
    UE_NET_IMPLEMENT_NAMED_STRUCT_LASTRESORT_NETSERIALIZER_AND_REGISTRY_DELEGATES(MythicGameplayEffectContext);
}
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicGameplayEffectContext)

FMythicTerminalKill FMythicTerminalKill::Capture(AActor *Source, AActor *Victim) {
    FMythicTerminalKill Kill;
    Kill.Source = Source;
    Kill.Victim = Victim;
    if (Victim) {
        Kill.Location = Victim->GetActorLocation();
        if (auto *Presentation = Victim->FindComponentByClass<UMythicEntityPresentationComponent>()) {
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
}

FMythicGameplayEffectContext *FMythicGameplayEffectContext::ExtractEffectContext(struct FGameplayEffectContextHandle Handle) {
    FGameplayEffectContext *BaseEffectContext = Handle.Get();
    if ((BaseEffectContext != nullptr) && BaseEffectContext->GetScriptStruct()->IsChildOf(StaticStruct())) {
        return static_cast<FMythicGameplayEffectContext *>(BaseEffectContext);
    }

    return nullptr;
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

bool FMythicGameplayEffectContext::NetSerialize(FArchive &Ar, UPackageMap *Map, bool &bOutSuccess) {
    enum RepFlag {
        REP_Instigator,
        REP_EffectCauser,
        REP_AbilityCDO,
        REP_SourceObject,
        REP_Actors,
        REP_HitResult,
        REP_WorldOrigin,
        REP_IsCriticalHit,
        REP_IsBleed,
        REP_IsBurn,
        REP_IsPoison,
        REP_IsStun,
        REP_IsSlow,
        REP_IsWeaken,
        REP_IsFreeze,
        REP_IsTerrify,
        REP_IsDodged,
        REP_ApplierPlayerKey,
        REP_ShieldAbsorbed,
        REP_RuneHit,
        REP_Origin,
        REP_Action,
        REP_MAX
    };
    static_assert(REP_MAX <= 32, "FMythicGameplayEffectContext replication flags must fit in RepBits");

    bool bSuccess = true;
    bOutSuccess = false;
    uint32 RepBits = 0;
    if (Ar.IsSaving()) {
        if (ActionGroupId.IsValid()) RepBits |= 1 << REP_Action;
        if (DamageOrigin != EMythicDamageOrigin::Other || SourceActivationId.IsValid() || ReactionGeneration>0) RepBits |= 1 << REP_Origin;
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
        if (bCriticalHit) {
            RepBits |= 1 << REP_IsCriticalHit;
        }
        if (bBleed) {
            RepBits |= 1 << REP_IsBleed;
        }
        if (bBurn) {
            RepBits |= 1 << REP_IsBurn;
        }
        if (bPoison) {
            RepBits |= 1 << REP_IsPoison;
        }
        if (bStun) {
            RepBits |= 1 << REP_IsStun;
        }
        if (bSlow) {
            RepBits |= 1 << REP_IsSlow;
        }
        if (bWeaken) {
            RepBits |= 1 << REP_IsWeaken;
        }
        if (bFreeze) {
            RepBits |= 1 << REP_IsFreeze;
        }
        if (bTerrify) {
            RepBits |= 1 << REP_IsTerrify;
        }
        if (bDodged) {
            RepBits |= 1 << REP_IsDodged;
        }
        if (!ApplierPlayerKey.IsEmpty()) {
            RepBits |= 1 << REP_ApplierPlayerKey;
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
        bCriticalHit = false;
        bBleed = false;
        bBurn = false;
        bPoison = false;
        bStun = false;
        bSlow = false;
        bWeaken = false;
        bFreeze = false;
        bTerrify = false;
        bDodged = false;
        ApplierPlayerKey.Reset();
        ShieldAbsorbed = 0.0f;
        BonusDamageMultiplier = 1.0f;
        HitTags.Reset();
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
    if (RepBits & (1 << REP_IsCriticalHit)) {
        Ar << bCriticalHit;
    }
    if (RepBits & (1 << REP_IsBleed)) {
        Ar << bBleed;
    }
    if (RepBits & (1 << REP_IsBurn)) {
        Ar << bBurn;
    }
    if (RepBits & (1 << REP_IsPoison)) {
        Ar << bPoison;
    }
    if (RepBits & (1 << REP_IsStun)) {
        Ar << bStun;
    }
    if (RepBits & (1 << REP_IsSlow)) {
        Ar << bSlow;
    }
    if (RepBits & (1 << REP_IsWeaken)) {
        Ar << bWeaken;
    }
    if (RepBits & (1 << REP_IsFreeze)) {
        Ar << bFreeze;
    }
    if (RepBits & (1 << REP_IsTerrify)) {
        Ar << bTerrify;
    }
    if (RepBits & (1 << REP_IsDodged)) {
        Ar << bDodged;
    }
    if (RepBits & (1 << REP_ApplierPlayerKey)) {
        Ar << ApplierPlayerKey;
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

    if (RepBits & (1 << REP_Origin)) {
        uint8 Origin = static_cast<uint8>(DamageOrigin);
        Ar.SerializeBits(&Origin,3);
        Ar << SourceActivationId;
        Ar.SerializeBits(&ReactionGeneration,3);
        if (Ar.IsLoading()) { DamageOrigin=Origin<=static_cast<uint8>(EMythicDamageOrigin::NaturalAttack) ? static_cast<EMythicDamageOrigin>(Origin) : EMythicDamageOrigin::Other; ReactionGeneration=FMath::Min<uint8>(ReactionGeneration,4); }
    } else if (Ar.IsLoading()) { DamageOrigin=EMythicDamageOrigin::Other; SourceActivationId.Invalidate(); ReactionGeneration=0; }
    if (RepBits & (1 << REP_Action)) {
        bSuccess &= UPackageMap::StaticSerializeName(Ar,ActionId);
        Ar << ActionGroupId; Ar << ActionOccurrenceId;
        bool bTagsSuccess=true; ActionFacets.NetSerialize(Ar,Map,bTagsSuccess); bSuccess &= bTagsSuccess;
    } else if (Ar.IsLoading()) {
        ActionId=NAME_None; ActionGroupId.Invalidate(); ActionOccurrenceId.Invalidate(); ActionFacets.Reset();
    }
    if (Ar.IsLoading()) {
        TerminalKill = nullptr;
        TerminalKillEvent = nullptr;
        bDamagePreDispatched = false;
        ActionSnapshot.Reset(); ActionShare=1; ResolvedDamage={}; IntentOverrideMask=0;
        OwnedShieldAbsorption.Reset(); ResolvedHealing={};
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
