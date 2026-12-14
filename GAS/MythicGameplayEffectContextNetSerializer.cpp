#include "GAS/MythicGameplayEffectContextNetSerializer.h"
#include "UObject/CoreNet.h"

namespace {
bool CanReplicateObject(const UObject *Object) {
    return Object && Object->IsSupportedForNetworking();
}
}

void FMythicGameplayEffectContextIrisWire::CaptureFrom(
    const FMythicGameplayEffectContext &Source, FMythicGameplayEffectContextIrisWire &OutWire) {
    OutWire = FMythicGameplayEffectContextIrisWire{};
    OutWire.HitIntents = Source.HitIntents;
    OutWire.bDodged = Source.IsDodged();
    const float Shield = Source.GetShieldAbsorbed();
    OutWire.ShieldAbsorbed = FMath::IsFinite(Shield) ? Shield : 0.0f;
    const float Bonus = Source.GetBonusDamageMultiplier();
    OutWire.BonusDamageMultiplier = FMath::IsFinite(Bonus) ? Bonus : 1.0f;
    OutWire.HitTags = Source.GetHitTags();

    const UMythicStatusEffectDefinition *Status = Source.GetStatusDefinition();
    const bool bHasOrigin = Source.DamageOrigin.IsValid() || Source.SourceActivationId.IsValid()
        || Source.ReactionGeneration > 0 || CanReplicateObject(Status);
    if (bHasOrigin) {
        OutWire.DamageOrigin = Source.DamageOrigin;
        OutWire.ReactionGeneration = FMath::Min<uint8>(Source.ReactionGeneration, 4);
        if (Source.SourceActivationId.IsValid()) {
            OutWire.SourceActivationId = Source.SourceActivationId;
        }
        if (CanReplicateObject(Status)) {
            OutWire.StatusDefinition = const_cast<UMythicStatusEffectDefinition *>(Status);
        }
    }

    if (Source.ActionGroupId.IsValid()) {
        OutWire.ActionId = Source.ActionId;
        OutWire.ActionGroupId = Source.ActionGroupId;
        OutWire.ActionOccurrenceId = Source.ActionOccurrenceId;
        OutWire.ActionFacets = Source.ActionFacets;
    }

    if (Source.HasCause()) {
        OutWire.bHasCause = true;
        OutWire.CauseOrigin = Source.GetCauseOrigin();
        OutWire.TriggerClause = FMath::Min<uint8>(Source.GetTriggerClause(), FMythicGameplayEffectContext::MaxTriggerClause);
        OutWire.bCauseSameSource = Source.IsCauseSameSource();
        if (!OutWire.bCauseSameSource) {
            const UGameplayAbility *Ability = Source.GetCauseAbility();
            if (CanReplicateObject(Ability)) {
                OutWire.CauseAbility = const_cast<UGameplayAbility *>(Ability);
            }
            const UObject *SourceObject = Source.GetCauseSourceObject();
            if (CanReplicateObject(SourceObject)) {
                OutWire.CauseSourceObject = const_cast<UObject *>(SourceObject);
            }
        }
    }
}

void FMythicGameplayEffectContextIrisWire::ApplyTo(
    const FMythicGameplayEffectContextIrisWire &Wire, FMythicGameplayEffectContext &OutTarget) {
    OutTarget.HitIntents = Wire.HitIntents;
    OutTarget.IntentOverrides.Reset();
    OutTarget.SetDodged(Wire.bDodged);
    OutTarget.SetShieldAbsorbed(FMath::IsFinite(Wire.ShieldAbsorbed) ? Wire.ShieldAbsorbed : 0.0f);
    OutTarget.SetBonusDamageMultiplier(FMath::IsFinite(Wire.BonusDamageMultiplier) ? Wire.BonusDamageMultiplier : 1.0f);
    OutTarget.HitTags = Wire.HitTags;

    OutTarget.DamageOrigin = Wire.DamageOrigin;
    OutTarget.ReactionGeneration = FMath::Min<uint8>(Wire.ReactionGeneration, 4);
    if (Wire.SourceActivationId.IsValid()) {
        OutTarget.SourceActivationId = Wire.SourceActivationId;
    } else {
        OutTarget.SourceActivationId.Invalidate();
    }
    OutTarget.StatusDefinition = Wire.StatusDefinition.Get();

    if (Wire.ActionGroupId.IsValid()) {
        OutTarget.ActionId = Wire.ActionId;
        OutTarget.ActionGroupId = Wire.ActionGroupId;
        OutTarget.ActionOccurrenceId = Wire.ActionOccurrenceId;
        OutTarget.ActionFacets = Wire.ActionFacets;
    } else {
        OutTarget.ActionId = NAME_None;
        OutTarget.ActionGroupId.Invalidate();
        OutTarget.ActionOccurrenceId.Invalidate();
        OutTarget.ActionFacets.Reset();
    }

    if (Wire.bHasCause) {
        OutTarget.bHasCause = true;
        OutTarget.CauseOrigin = Wire.CauseOrigin;
        OutTarget.TriggerClause = FMath::Min<uint8>(Wire.TriggerClause, FMythicGameplayEffectContext::MaxTriggerClause);
        OutTarget.bCauseSameSource = Wire.bCauseSameSource;
        if (!Wire.bCauseSameSource) {
            OutTarget.CauseAbility = Wire.CauseAbility.Get();
            OutTarget.CauseSourceObject = Wire.CauseSourceObject.Get();
        } else {
            OutTarget.CauseAbility.Reset();
            OutTarget.CauseSourceObject.Reset();
        }
    } else {
        OutTarget.bHasCause = false;
        OutTarget.CauseOrigin = FGameplayTag{};
        OutTarget.TriggerClause = 0;
        OutTarget.bCauseSameSource = false;
        OutTarget.CauseAbility.Reset();
        OutTarget.CauseSourceObject.Reset();
    }

    // Clear authority-only state on receive so reused contexts never retain stale combat receipts.
    OutTarget.StatusSource.Reset();
    OutTarget.SourceRolls = {};
    OutTarget.HitRolls = {};
    OutTarget.RollBranch = 0;
    OutTarget.ActionSnapshot.Reset();
    OutTarget.ActionShare = 1.0f;
    OutTarget.ResolvedDamage = {};
    OutTarget.ResolvedHealing = {};
    OutTarget.OwnedShieldAbsorption.Reset();
    OutTarget.bDamagePreDispatched = false;
    OutTarget.HarmSequence = 0;
    OutTarget.TerminalKill = nullptr;
    OutTarget.TerminalKillEvent = nullptr;
}

#if UE_WITH_IRIS
#include "Iris/ReplicationState/PropertyNetSerializerInfoRegistry.h"
#include "Iris/ReplicationState/ReplicationStateDescriptorBuilder.h"
#include "Iris/Serialization/NetSerializationContext.h"
#include "Iris/Serialization/NetSerializerDelegates.h"
#include "Iris/Serialization/NetSerializers.h"
#include "Serialization/GameplayEffectContextNetSerializer.h"
#include <type_traits>

namespace UE::Net {

struct FMythicGameplayEffectContextNetSerializer {
    static const uint32 Version = 0;
    static constexpr bool bIsForwardingSerializer = std::true_type::value;
    static constexpr bool bHasCustomNetReference = std::true_type::value;
    static constexpr bool bHasDynamicState = std::true_type::value;

    using SourceType = FMythicGameplayEffectContext;
    struct FQuantizedType {
        alignas(16) uint8 BaseContext[GetGameplayEffectContextNetSerializerSafeQuantizedSize()];
        alignas(16) uint8 MythicWire[768];
    };
    using QuantizedType = FQuantizedType;
    using ConfigType = FMythicGameplayEffectContextNetSerializerConfig;
    static const ConfigType DefaultConfig;

    static void Serialize(FNetSerializationContext &, const FNetSerializeArgs &);
    static void Deserialize(FNetSerializationContext &, const FNetDeserializeArgs &);
    static void SerializeDelta(FNetSerializationContext &, const FNetSerializeDeltaArgs &);
    static void DeserializeDelta(FNetSerializationContext &, const FNetDeserializeDeltaArgs &);
    static void Quantize(FNetSerializationContext &, const FNetQuantizeArgs &);
    static void Dequantize(FNetSerializationContext &, const FNetDequantizeArgs &);
    static bool IsEqual(FNetSerializationContext &, const FNetIsEqualArgs &);
    static bool Validate(FNetSerializationContext &, const FNetValidateArgs &);
    static void CloneDynamicState(FNetSerializationContext &, const FNetCloneDynamicStateArgs &);
    static void FreeDynamicState(FNetSerializationContext &, const FNetFreeDynamicStateArgs &);
    static void CollectNetReferences(FNetSerializationContext &, const FNetCollectReferencesArgs &);

private:
    class FNetSerializerHook final : private FNetSerializerRegistryDelegates {
    public:
        virtual ~FNetSerializerHook();

    private:
        virtual void OnPreFreezeNetSerializerRegistry() override;
        virtual void OnPostFreezeNetSerializerRegistry() override;
    };

    static FNetSerializerHook Hook;
    static FStructNetSerializerConfig WireConfig;
    static EReplicationStateTraits WireTraits;
    static const FNetSerializer *BaseSerializer;
    static const FNetSerializer *WireSerializer;
};

UE_NET_IMPLEMENT_SERIALIZER(FMythicGameplayEffectContextNetSerializer);

const FMythicGameplayEffectContextNetSerializer::ConfigType FMythicGameplayEffectContextNetSerializer::DefaultConfig;
FMythicGameplayEffectContextNetSerializer::FNetSerializerHook FMythicGameplayEffectContextNetSerializer::Hook;
FStructNetSerializerConfig FMythicGameplayEffectContextNetSerializer::WireConfig;
EReplicationStateTraits FMythicGameplayEffectContextNetSerializer::WireTraits = EReplicationStateTraits::None;
const FNetSerializer *FMythicGameplayEffectContextNetSerializer::BaseSerializer =
    &UE_NET_GET_SERIALIZER(FGameplayEffectContextNetSerializer);
const FNetSerializer *FMythicGameplayEffectContextNetSerializer::WireSerializer =
    &UE_NET_GET_SERIALIZER(FStructNetSerializer);

void FMythicGameplayEffectContextNetSerializer::Serialize(
    FNetSerializationContext &Context, const FNetSerializeArgs &Args) {
    const QuantizedType &Value = *reinterpret_cast<const QuantizedType *>(Args.Source);

    FNetSerializeArgs BaseArgs = Args;
    BaseArgs.NetSerializerConfig = BaseSerializer->DefaultConfig;
    BaseArgs.Source = NetSerializerValuePointer(&Value.BaseContext);
    BaseSerializer->Serialize(Context, BaseArgs);

    FNetSerializeArgs WireArgs = Args;
    WireArgs.NetSerializerConfig = &WireConfig;
    WireArgs.Source = NetSerializerValuePointer(&Value.MythicWire);
    WireSerializer->Serialize(Context, WireArgs);
}

void FMythicGameplayEffectContextNetSerializer::Deserialize(
    FNetSerializationContext &Context, const FNetDeserializeArgs &Args) {
    QuantizedType &Target = *reinterpret_cast<QuantizedType *>(Args.Target);

    FNetDeserializeArgs BaseArgs = Args;
    BaseArgs.NetSerializerConfig = BaseSerializer->DefaultConfig;
    BaseArgs.Target = NetSerializerValuePointer(&Target.BaseContext);
    BaseSerializer->Deserialize(Context, BaseArgs);

    FNetDeserializeArgs WireArgs = Args;
    WireArgs.NetSerializerConfig = &WireConfig;
    WireArgs.Target = NetSerializerValuePointer(&Target.MythicWire);
    WireSerializer->Deserialize(Context, WireArgs);
}

void FMythicGameplayEffectContextNetSerializer::SerializeDelta(
    FNetSerializationContext &Context, const FNetSerializeDeltaArgs &Args) {
    const QuantizedType &Value = *reinterpret_cast<const QuantizedType *>(Args.Source);
    const QuantizedType &Prev = *reinterpret_cast<const QuantizedType *>(Args.Prev);

    FNetSerializeDeltaArgs BaseArgs = Args;
    BaseArgs.NetSerializerConfig = BaseSerializer->DefaultConfig;
    BaseArgs.Source = NetSerializerValuePointer(&Value.BaseContext);
    BaseArgs.Prev = NetSerializerValuePointer(&Prev.BaseContext);
    BaseSerializer->SerializeDelta(Context, BaseArgs);

    FNetSerializeDeltaArgs WireArgs = Args;
    WireArgs.NetSerializerConfig = &WireConfig;
    WireArgs.Source = NetSerializerValuePointer(&Value.MythicWire);
    WireArgs.Prev = NetSerializerValuePointer(&Prev.MythicWire);
    WireSerializer->SerializeDelta(Context, WireArgs);
}

void FMythicGameplayEffectContextNetSerializer::DeserializeDelta(
    FNetSerializationContext &Context, const FNetDeserializeDeltaArgs &Args) {
    QuantizedType &Target = *reinterpret_cast<QuantizedType *>(Args.Target);
    const QuantizedType &Prev = *reinterpret_cast<const QuantizedType *>(Args.Prev);

    FNetDeserializeDeltaArgs BaseArgs = Args;
    BaseArgs.NetSerializerConfig = BaseSerializer->DefaultConfig;
    BaseArgs.Target = NetSerializerValuePointer(&Target.BaseContext);
    BaseArgs.Prev = NetSerializerValuePointer(&Prev.BaseContext);
    BaseSerializer->DeserializeDelta(Context, BaseArgs);

    FNetDeserializeDeltaArgs WireArgs = Args;
    WireArgs.NetSerializerConfig = &WireConfig;
    WireArgs.Target = NetSerializerValuePointer(&Target.MythicWire);
    WireArgs.Prev = NetSerializerValuePointer(&Prev.MythicWire);
    WireSerializer->DeserializeDelta(Context, WireArgs);
}

void FMythicGameplayEffectContextNetSerializer::Quantize(
    FNetSerializationContext &Context, const FNetQuantizeArgs &Args) {
    const SourceType &Source = *reinterpret_cast<const SourceType *>(Args.Source);
    QuantizedType &Target = *reinterpret_cast<QuantizedType *>(Args.Target);
    FMemory::Memzero(&Target, sizeof(FQuantizedType));

    FNetQuantizeArgs BaseArgs = Args;
    BaseArgs.NetSerializerConfig = BaseSerializer->DefaultConfig;
    BaseArgs.Source = NetSerializerValuePointer(static_cast<const FGameplayEffectContext *>(&Source));
    BaseArgs.Target = NetSerializerValuePointer(&Target.BaseContext);
    BaseSerializer->Quantize(Context, BaseArgs);

    FMythicGameplayEffectContextIrisWire Wire;
    FMythicGameplayEffectContextIrisWire::CaptureFrom(Source, Wire);
    FNetQuantizeArgs WireArgs = Args;
    WireArgs.NetSerializerConfig = &WireConfig;
    WireArgs.Source = NetSerializerValuePointer(&Wire);
    WireArgs.Target = NetSerializerValuePointer(&Target.MythicWire);
    WireSerializer->Quantize(Context, WireArgs);
}

void FMythicGameplayEffectContextNetSerializer::Dequantize(
    FNetSerializationContext &Context, const FNetDequantizeArgs &Args) {
    const QuantizedType &Source = *reinterpret_cast<const QuantizedType *>(Args.Source);
    SourceType &Target = *reinterpret_cast<SourceType *>(Args.Target);

    FNetDequantizeArgs BaseArgs = Args;
    BaseArgs.NetSerializerConfig = BaseSerializer->DefaultConfig;
    BaseArgs.Source = NetSerializerValuePointer(&Source.BaseContext);
    BaseArgs.Target = NetSerializerValuePointer(static_cast<FGameplayEffectContext *>(&Target));
    BaseSerializer->Dequantize(Context, BaseArgs);

    FMythicGameplayEffectContextIrisWire Wire;
    FNetDequantizeArgs WireArgs = Args;
    WireArgs.NetSerializerConfig = &WireConfig;
    WireArgs.Source = NetSerializerValuePointer(&Source.MythicWire);
    WireArgs.Target = NetSerializerValuePointer(&Wire);
    WireSerializer->Dequantize(Context, WireArgs);
    if (!Context.HasError()) {
        FMythicGameplayEffectContextIrisWire::ApplyTo(Wire, Target);
    }
}

bool FMythicGameplayEffectContextNetSerializer::IsEqual(
    FNetSerializationContext &Context, const FNetIsEqualArgs &Args) {
    if (Args.bStateIsQuantized) {
        const QuantizedType &Value0 = *reinterpret_cast<const QuantizedType *>(Args.Source0);
        const QuantizedType &Value1 = *reinterpret_cast<const QuantizedType *>(Args.Source1);

        FNetIsEqualArgs BaseArgs = Args;
        BaseArgs.NetSerializerConfig = BaseSerializer->DefaultConfig;
        BaseArgs.Source0 = NetSerializerValuePointer(&Value0.BaseContext);
        BaseArgs.Source1 = NetSerializerValuePointer(&Value1.BaseContext);
        if (!BaseSerializer->IsEqual(Context, BaseArgs)) {
            return false;
        }

        FNetIsEqualArgs WireArgs = Args;
        WireArgs.NetSerializerConfig = &WireConfig;
        WireArgs.Source0 = NetSerializerValuePointer(&Value0.MythicWire);
        WireArgs.Source1 = NetSerializerValuePointer(&Value1.MythicWire);
        return WireSerializer->IsEqual(Context, WireArgs);
    }

    const SourceType &Source0 = *reinterpret_cast<const SourceType *>(Args.Source0);
    const SourceType &Source1 = *reinterpret_cast<const SourceType *>(Args.Source1);

    FNetIsEqualArgs BaseArgs = Args;
    BaseArgs.NetSerializerConfig = BaseSerializer->DefaultConfig;
    BaseArgs.Source0 = NetSerializerValuePointer(static_cast<const FGameplayEffectContext *>(&Source0));
    BaseArgs.Source1 = NetSerializerValuePointer(static_cast<const FGameplayEffectContext *>(&Source1));
    if (!BaseSerializer->IsEqual(Context, BaseArgs)) {
        return false;
    }

    FMythicGameplayEffectContextIrisWire Wire0;
    FMythicGameplayEffectContextIrisWire Wire1;
    FMythicGameplayEffectContextIrisWire::CaptureFrom(Source0, Wire0);
    FMythicGameplayEffectContextIrisWire::CaptureFrom(Source1, Wire1);

    FNetIsEqualArgs WireArgs = Args;
    WireArgs.NetSerializerConfig = &WireConfig;
    WireArgs.Source0 = NetSerializerValuePointer(&Wire0);
    WireArgs.Source1 = NetSerializerValuePointer(&Wire1);
    return WireSerializer->IsEqual(Context, WireArgs);
}

bool FMythicGameplayEffectContextNetSerializer::Validate(
    FNetSerializationContext &Context, const FNetValidateArgs &Args) {
    const SourceType &Source = *reinterpret_cast<const SourceType *>(Args.Source);

    FNetValidateArgs BaseArgs = Args;
    BaseArgs.NetSerializerConfig = BaseSerializer->DefaultConfig;
    BaseArgs.Source = NetSerializerValuePointer(static_cast<const FGameplayEffectContext *>(&Source));
    if (!BaseSerializer->Validate(Context, BaseArgs)) {
        return false;
    }

    FMythicGameplayEffectContextIrisWire Wire;
    FMythicGameplayEffectContextIrisWire::CaptureFrom(Source, Wire);

    FNetValidateArgs WireArgs = Args;
    WireArgs.NetSerializerConfig = &WireConfig;
    WireArgs.Source = NetSerializerValuePointer(&Wire);
    return WireSerializer->Validate(Context, WireArgs);
}

void FMythicGameplayEffectContextNetSerializer::CloneDynamicState(
    FNetSerializationContext &Context, const FNetCloneDynamicStateArgs &Args) {
    const QuantizedType &Source = *reinterpret_cast<const QuantizedType *>(Args.Source);
    QuantizedType &Target = *reinterpret_cast<QuantizedType *>(Args.Target);

    FNetCloneDynamicStateArgs BaseArgs = Args;
    BaseArgs.NetSerializerConfig = BaseSerializer->DefaultConfig;
    BaseArgs.Source = NetSerializerValuePointer(&Source.BaseContext);
    BaseArgs.Target = NetSerializerValuePointer(&Target.BaseContext);
    BaseSerializer->CloneDynamicState(Context, BaseArgs);

    if (EnumHasAnyFlags(WireTraits, EReplicationStateTraits::HasDynamicState)) {
        FNetCloneDynamicStateArgs WireArgs = Args;
        WireArgs.NetSerializerConfig = &WireConfig;
        WireArgs.Source = NetSerializerValuePointer(&Source.MythicWire);
        WireArgs.Target = NetSerializerValuePointer(&Target.MythicWire);
        WireSerializer->CloneDynamicState(Context, WireArgs);
    }
}

void FMythicGameplayEffectContextNetSerializer::FreeDynamicState(
    FNetSerializationContext &Context, const FNetFreeDynamicStateArgs &Args) {
    const QuantizedType &Source = *reinterpret_cast<const QuantizedType *>(Args.Source);

    FNetFreeDynamicStateArgs BaseArgs = Args;
    BaseArgs.NetSerializerConfig = BaseSerializer->DefaultConfig;
    BaseArgs.Source = NetSerializerValuePointer(&Source.BaseContext);
    BaseSerializer->FreeDynamicState(Context, BaseArgs);

    if (EnumHasAnyFlags(WireTraits, EReplicationStateTraits::HasDynamicState)) {
        FNetFreeDynamicStateArgs WireArgs = Args;
        WireArgs.NetSerializerConfig = &WireConfig;
        WireArgs.Source = NetSerializerValuePointer(&Source.MythicWire);
        WireSerializer->FreeDynamicState(Context, WireArgs);
    }
}

void FMythicGameplayEffectContextNetSerializer::CollectNetReferences(
    FNetSerializationContext &Context, const FNetCollectReferencesArgs &Args) {
    const QuantizedType &Value = *reinterpret_cast<const QuantizedType *>(Args.Source);

    FNetCollectReferencesArgs BaseArgs = Args;
    BaseArgs.NetSerializerConfig = BaseSerializer->DefaultConfig;
    BaseArgs.Source = NetSerializerValuePointer(&Value.BaseContext);
    BaseSerializer->CollectNetReferences(Context, BaseArgs);

    FNetCollectReferencesArgs WireArgs = Args;
    WireArgs.NetSerializerConfig = &WireConfig;
    WireArgs.Source = NetSerializerValuePointer(&Value.MythicWire);
    WireSerializer->CollectNetReferences(Context, WireArgs);
}

static const FName MythicGameplayEffectContextStructName(UE_STRINGIZE(MythicGameplayEffectContext));
UE_NET_IMPLEMENT_NAMED_STRUCT_NETSERIALIZER_INFO(
    MythicGameplayEffectContextStructName, FMythicGameplayEffectContextNetSerializer);

FMythicGameplayEffectContextNetSerializer::FNetSerializerHook::~FNetSerializerHook() {
    UE_NET_UNREGISTER_NETSERIALIZER_INFO(MythicGameplayEffectContextStructName);
}

void FMythicGameplayEffectContextNetSerializer::FNetSerializerHook::OnPreFreezeNetSerializerRegistry() {
    UE_NET_REGISTER_NETSERIALIZER_INFO(MythicGameplayEffectContextStructName);
}

void FMythicGameplayEffectContextNetSerializer::FNetSerializerHook::OnPostFreezeNetSerializerRegistry() {
    WireConfig.StateDescriptor =
        FReplicationStateDescriptorBuilder::CreateDescriptorForStruct(FMythicGameplayEffectContextIrisWire::StaticStruct());
    const FReplicationStateDescriptor *Descriptor = WireConfig.StateDescriptor.GetReference();
    check(Descriptor);
    WireTraits = Descriptor->Traits;
    ValidateForwardingNetSerializerTraits(
        &UE_NET_GET_SERIALIZER(FMythicGameplayEffectContextNetSerializer), WireTraits);
    if (sizeof(QuantizedType::MythicWire) < Descriptor->InternalSize
        || alignof(QuantizedType) < Descriptor->InternalAlignment) {
        LowLevelFatalError(
            TEXT("MythicGameplayEffectContext wire storage %u/%u requires %u/%u"),
            uint32(sizeof(QuantizedType::MythicWire)),
            uint32(alignof(QuantizedType)),
            uint32(Descriptor->InternalSize),
            uint32(Descriptor->InternalAlignment));
    }
}

}
#endif
