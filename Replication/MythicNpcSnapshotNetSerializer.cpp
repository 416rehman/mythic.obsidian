#include "Replication/MythicNpcReplication.h"

#if UE_WITH_IRIS
#include "Iris/ReplicationState/PropertyNetSerializerInfoRegistry.h"
#include "Iris/ReplicationState/ReplicationStateDescriptorBuilder.h"
#include "Iris/Serialization/NetSerializationContext.h"
#include "Iris/Serialization/NetSerializerDelegates.h"
#include "Iris/Serialization/NetSerializers.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include <atomic>
#endif

namespace UE::Net {
namespace {

#if WITH_DEV_AUTOMATION_TESTS
struct FSnapshotTrial {
    enum class EMode { Normal, Reference, Verify, Measure };
    EMode Mode = EMode::Normal;
    std::atomic<uint64> Calls{0};
    std::atomic<uint64> Matches{0};
    std::atomic<uint64> Different{0};
    std::atomic<uint64> Unstamped{0};

    void Configure(const TCHAR* Option) {
        FString Setting;
        if (!FParse::Value(FCommandLine::Get(), Option, Setting)) return;
        if (Setting == TEXT("reference")) Mode = EMode::Reference;
        else if (Setting == TEXT("verify")) Mode = EMode::Verify;
        else if (Setting == TEXT("reuse")) Mode = EMode::Measure;
    }

    FString Stats() const {
        if (Mode == EMode::Normal) return {};
        return FString::Printf(TEXT("calls=%llu matches=%llu different=%llu unstamped=%llu"),
            Calls.load(), Matches.load(), Different.load(), Unstamped.load());
    }
};

FSnapshotTrial Trial;
FSnapshotTrial Comparison;
#endif

struct FSnapshotPropertyInfo final : FNamedStructPropertyNetSerializerInfo {
    using FNamedStructPropertyNetSerializerInfo::FNamedStructPropertyNetSerializerInfo;
    TRefCountPtr<const FReplicationStateDescriptor> Layout;

    // Iris destroys each property's config when its world closes. Only the layout can be shared.
    bool CanUseDefaultConfig(const FProperty*) const override { return false; }

    FNetSerializerConfig* BuildNetSerializerConfig(void* Buffer, const FProperty*) const override {
        auto* Config = new (Buffer) FStructNetSerializerConfig;
        Config->StateDescriptor = Layout;
        return Config;
    }
};

class FSnapshotSerializer final : private FNetSerializerRegistryDelegates {
    FNetSerializer Serializer{};
    FSnapshotPropertyInfo Info{FName(TEXT("MythicNpcSnapshot")), Serializer};
    static inline uint32 SerialOffset = 0;

    static uint64& Stamp(NetSerializerValuePointer Buffer) {
        return *reinterpret_cast<uint64*>(Buffer + SerialOffset);
    }

#if WITH_DEV_AUTOMATION_TESTS
    static bool CompareSnapshots(FNetSerializationContext& Context, const FNetIsEqualArgs& Args) {
        const auto& Native = UE_NET_GET_SERIALIZER(FStructNetSerializer);
        if (!Args.bStateIsQuantized || Context.HasError()) return Native.IsEqual(Context, Args);

        Comparison.Calls.fetch_add(1, std::memory_order_relaxed);
        const uint64 Current = Stamp(Args.Source0);
        const uint64 Baseline = Stamp(Args.Source1);
        if (!Current || !Baseline) Comparison.Unstamped.fetch_add(1, std::memory_order_relaxed);
        if (!Current || Current != Baseline) return Native.IsEqual(Context, Args);

        Comparison.Matches.fetch_add(1, std::memory_order_relaxed);
        if (Comparison.Mode == FSnapshotTrial::EMode::Measure) return true;
        const bool bEqual = Native.IsEqual(Context, Args);
        if (!bEqual || Context.HasError()) Comparison.Different.fetch_add(1, std::memory_order_relaxed);
        return bEqual;
    }

    static bool MatchesFreshState(FNetSerializationContext& Context, const FNetQuantizeArgs& Args) {
        const auto& Native = UE_NET_GET_SERIALIZER(FStructNetSerializer);
        const auto* Descriptor = static_cast<const FStructNetSerializerConfig*>(Args.NetSerializerConfig)->StateDescriptor.GetReference();
        auto* Fresh = Align(static_cast<uint8*>(FMemory_Alloca(Descriptor->InternalSize + Descriptor->InternalAlignment)),
            Descriptor->InternalAlignment);
        FMemory::Memzero(Fresh, Descriptor->InternalSize);
        auto Copy = Args;
        Copy.Target = NetSerializerValuePointer(Fresh);
        Native.Quantize(Context, Copy);
        FNetIsEqualArgs Compare{};
        Compare.NetSerializerConfig = Args.NetSerializerConfig;
        Compare.Source0 = Args.Target;
        Compare.Source1 = Copy.Target;
        Compare.bStateIsQuantized = true;
        const bool bSame = !Context.HasError() && Native.IsEqual(Context, Compare);
        FNetFreeDynamicStateArgs Free{};
        Free.NetSerializerConfig = Args.NetSerializerConfig;
        Free.Source = Copy.Target;
        Native.FreeDynamicState(Context, Free);
        return bSame;
    }
#endif

    static void Quantize(FNetSerializationContext& Context, const FNetQuantizeArgs& Args) {
        const auto& Source = *reinterpret_cast<const FMythicNpcSnapshot*>(Args.Source);
        auto& Serial = Stamp(Args.Target);
        bool bReuse = Serial && Serial == Source.Publication();
#if WITH_DEV_AUTOMATION_TESTS
        if (Trial.Mode != FSnapshotTrial::EMode::Normal) {
            Trial.Calls.fetch_add(1, std::memory_order_relaxed);
            if (!Source.Publication()) Trial.Unstamped.fetch_add(1, std::memory_order_relaxed);
            if (bReuse) {
                Trial.Matches.fetch_add(1, std::memory_order_relaxed);
                if (Trial.Mode == FSnapshotTrial::EMode::Reference) bReuse = false;
                else if (Trial.Mode == FSnapshotTrial::EMode::Verify && !MatchesFreshState(Context, Args)) {
                    Trial.Different.fetch_add(1, std::memory_order_relaxed);
                    bReuse = false;
                }
            }
        }
#endif
        if (bReuse) return;
        UE_NET_GET_SERIALIZER(FStructNetSerializer).Quantize(Context, Args);
        Serial = Context.HasError() ? 0 : Source.Publication();
    }

    void OnPreFreezeNetSerializerRegistry() override {
#if WITH_DEV_AUTOMATION_TESTS
        Trial.Configure(TEXT("MythicNpcQuantization="));
        Comparison.Configure(TEXT("MythicNpcComparison="));
#endif
        Serializer = UE_NET_GET_SERIALIZER(FStructNetSerializer);
        Serializer.Name = TEXT("MythicNpcSnapshot");
        Serializer.Quantize = &Quantize;
#if WITH_DEV_AUTOMATION_TESTS
        if (Comparison.Mode != FSnapshotTrial::EMode::Normal) Serializer.IsEqual = &CompareSnapshots;
#endif
        // Deserialization and recycling can replace the state without publishing a local row.
        Serializer.Deserialize = [](FNetSerializationContext& Context, const FNetDeserializeArgs& Args) {
            Stamp(Args.Target) = 0;
            UE_NET_GET_SERIALIZER(FStructNetSerializer).Deserialize(Context, Args);
        };
        Serializer.DeserializeDelta = [](FNetSerializationContext& Context, const FNetDeserializeDeltaArgs& Args) {
            Stamp(Args.Target) = 0;
            UE_NET_GET_SERIALIZER(FStructNetSerializer).DeserializeDelta(Context, Args);
        };
        Serializer.FreeDynamicState = [](FNetSerializationContext& Context, const FNetFreeDynamicStateArgs& Args) {
            Stamp(Args.Source) = 0;
            UE_NET_GET_SERIALIZER(FStructNetSerializer).FreeDynamicState(Context, Args);
        };
        Serializer.CloneDynamicState = [](FNetSerializationContext& Context, const FNetCloneDynamicStateArgs& Args) {
            Stamp(Args.Target) = 0;
            UE_NET_GET_SERIALIZER(FStructNetSerializer).CloneDynamicState(Context, Args);
#if WITH_DEV_AUTOMATION_TESTS
            if (Comparison.Mode != FSnapshotTrial::EMode::Normal && !Context.HasError())
                Stamp(Args.Target) = Stamp(Args.Source);
#endif
        };
        FPropertyNetSerializerInfoRegistry::Register(&Info);
    }

    void OnPostFreezeNetSerializerRegistry() override {
        FReplicationStateDescriptorBuilder::FParameters Parameters;
        Parameters.SkipCheckForCustomNetSerializerForStruct = true;
        Info.Layout = FReplicationStateDescriptorBuilder::CreateDescriptorForStruct(
            FMythicNpcSnapshot::StaticStruct(), Parameters);
        const auto& Layout = *Info.Layout;
        SerialOffset = Align(Layout.InternalSize, alignof(uint64));
        const uint32 Alignment = FMath::Max(uint32(alignof(uint64)), uint32(Layout.InternalAlignment));
        const uint32 Size = Align(SerialOffset + sizeof(uint64), Alignment);
        if (Size > MAX_uint16 || EnumHasAnyFlags(Layout.Traits, EReplicationStateTraits::HasConnectionSpecificSerialization))
            LowLevelFatalError(TEXT("NPC snapshots require a shared Iris layout that fits in a serializer."));
        Serializer.QuantizedTypeSize = uint16(Size);
        Serializer.QuantizedTypeAlignment = uint16(Alignment);
        Serializer.Traits |= ENetSerializerTraits::HasDynamicState;
        if (Layout.HasObjectReference()) Serializer.Traits |= ENetSerializerTraits::HasCustomNetReference;
        ValidateForwardingNetSerializerTraits(&Serializer, Layout.Traits);
    }

public:
    ~FSnapshotSerializer() override {
        FPropertyNetSerializerInfoRegistry::Unregister(&Info);
    }
};

FSnapshotSerializer SnapshotSerializer;
}
}

#if WITH_DEV_AUTOMATION_TESTS
FString FMythicNpcSnapshot::QuantizationStats() {
    return UE::Net::Trial.Stats();
}

FString FMythicNpcSnapshot::ComparisonStats() {
    return UE::Net::Comparison.Stats();
}
#endif
#endif
