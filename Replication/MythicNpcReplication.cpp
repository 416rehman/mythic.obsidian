#include "Replication/MythicNpcReplication.h"

#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "AI/NPCs/MythicNpcHusk.h"
#include "Components/SkeletalMeshComponent.h"
#include "Itemization/Inventory/MythicNpcEquipment.h"
#include "Mass/MythicMassHumanoidView.h"
#include "Mass/MythicMassWildlife.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/MythicNpcTemplates.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCommonFragments.h"
#include "MassEntitySubsystem.h"
#include "MassEntityView.h"
#include "MassExecutionContext.h"
#include "MassMovementFragments.h"
#include "MassSpawnerSubsystem.h"
#include "Net/UnrealNetwork.h"
#include "Settings/MythicPopulationSettings.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"
#include "World/LivingWorld/Creatures/CreatureVariationTypes.h"
#include "AI/NPCs/NPCDefinition.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

namespace {
const FMythicMassRowEventTuning& EventTuning(const FMythicNpcFrame& Frame) {
    const auto& Settings = UMythicPopulationSettings::Get();
    return Frame.IsCreature() ? Settings.SpeciesRowEvents : Settings.RowEvents;
}

uint16 CentimetersPerSecond(double Speed) {
    return static_cast<uint16>(FMath::Clamp(FMath::RoundToInt(Speed), 0, static_cast<int32>(MAX_uint16)));
}

bool ResolveOutfit(const AMythicNpcHusk* Body, const FMassEntityManager& Manager, FMassEntityHandle Entity,
    FMythicAppearancePublicState& Outfit) {
    const auto& Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
    if (Body) return Body->GetEquipment().ResolveOutfit(Identity, Body->GetAttackClass() != nullptr, Outfit);
    const bool bArmed = Manager.GetFragmentDataChecked<FMythicNpcFightFragment>(Entity).Reach > 0.f;
    return FMythicNpcEquipment{}.ResolveOutfit(Identity, bArmed, Outfit);
}

void ReadMotion(FMythicNpcView& View, const FMassEntityManager& Manager, FMassEntityHandle Entity, bool bEngaged) {
    const FTransform Mesh = View.MeshOffset * Manager.GetFragmentDataChecked<FTransformFragment>(Entity).GetTransform();
    auto& Motion = View.Frame.Motion;
    Motion.Location = Mesh.GetLocation().GridSnap(0.1);
    Motion.Yaw = FRotator::CompressAxisToShort(Mesh.Rotator().Yaw);
    Motion.Speed = CentimetersPerSecond(Manager.GetFragmentDataChecked<FMassVelocityFragment>(Entity).Value.Size2D());
    Motion.bEngaged = bEngaged;
}
}

FPrimaryAssetId FMythicNpcFrame::Cover() const {
    return PublicIdentity.IsNone() ? FPrimaryAssetId{} :
        FPrimaryAssetId(UMythicEntityIdentityDefinition::PrimaryAssetType, PublicIdentity);
}

FTransform FMythicNpcFrame::Pose() const {
    return FTransform(FRotator(0., FRotator::DecompressAxisFromShort(Motion.Yaw), 0.), Motion.Location, FVector(Scale));
}

FTransform FMythicNpcView::Sample(double Now) const {
    const FTransform Target = Frame.Pose();
    if (Interval <= 0. || Now >= ReceivedAt + Interval) return Target;
    FTransform Blend;
    Blend.Blend(Previous, Target, static_cast<float>(FMath::Clamp((Now - ReceivedAt) / Interval, 0., 1.)));
    return Blend;
}

FMythicNpcBubbleSerializer::FMythicNpcBubbleSerializer() {
    SetDeltaSerializationEnabled(true);
    Handler.Initialize(Items, *this);
}

AMythicNpcBubble::AMythicNpcBubble(const FObjectInitializer& Initializer) : Super(Initializer) {
    Serializers.Add(&Rows);
}

void AMythicNpcBubble::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    FDoRepLifetimeParams Params;
    Params.bIsPushBased = true;
    DOREPLIFETIME_WITH_PARAMS_FAST(AMythicNpcBubble, Rows, Params);
}

#if UE_REPLICATION_COMPILE_CLIENT_CODE
void FMythicNpcBubbleHandler::PostReplicatedAdd(TArrayView<int32> Indices, int32 FinalSize) {
    // Iris can restore the same row after a partial removal. Mass expects a newer ID on reentry.
    if (!AgentsRemoveDataMap.IsEmpty()) {
        auto* Replication = Serializer->GetReplicationSubsystem();
        for (const int32 Index : Indices) {
            const auto& Item = (*Agents)[Index];
            const auto Id = Item.Agent.GetNetID();
            if (!AgentsRemoveDataMap.Contains(Id)) continue;
            const auto* Previous = Replication->FindMassEntityInfo(Id);
            if (Previous && !Previous->Entity.IsSet() && Previous->ReplicationID == Item.ReplicationID) {
                AgentsRemoveDataMap.Remove(Id);
                Replication->RemoveFromEntityInfoMap(Id);
            }
        }
    }
    auto* Views = GetWorld()->GetSubsystem<UMythicNpcReplicationSubsystem>();
    const auto Receive = [Views](const FMassEntityView& Entity, const FMythicNpcNetAgent& Agent) {
        if (Views) Views->Receive(Entity.GetEntity(), Agent.Frame);
    };
    PostReplicatedAddHelper(Indices, [](FMassEntityQuery&) {}, [](FMassExecutionContext&) {},
        [Receive](const FMassEntityView& Entity, const FMythicNpcNetAgent& Agent, int32) { Receive(Entity, Agent); }, Receive);
}

void FMythicNpcBubbleHandler::PostReplicatedChange(TArrayView<int32> Indices, int32 FinalSize) {
    auto* Views = GetWorld()->GetSubsystem<UMythicNpcReplicationSubsystem>();
    PostReplicatedChangeHelper(Indices, [Views](const FMassEntityView& Entity, const FMythicNpcNetAgent& Agent) {
        if (Views) Views->Receive(Entity.GetEntity(), Agent.Frame);
    });
}
#endif

void UMythicNpcReplicator::AddRequirements(FMassEntityQuery& Query) {
    Query.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
}

void UMythicNpcReplicator::ProcessClientReplication(FMassExecutionContext& Context, FMassReplicationContext& Replication) {
#if UE_REPLICATION_COMPILE_SERVER_CODE
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcReplication);
    const auto* Views = Replication.World.GetSubsystem<UMythicNpcReplicationSubsystem>();
    const auto& Params = Context.GetConstSharedFragment<FMassReplicationParameters>();
    auto& Shared = Context.GetMutableSharedFragment<FMassReplicationSharedFragment>();
    auto& Bubble = Shared.GetTypedClientBubbleInfoChecked<AMythicNpcBubble>(Shared.CurrentClientHandle);
    auto& Handler = Bubble.Handler();
    auto Agents = Context.GetMutableFragmentView<FMassReplicatedAgentFragment>();
    auto Levels = Context.GetMutableFragmentView<FMassReplicationLODFragment>();
    bool bDirty = false;
    const auto Filter = [&](FMassExecutionContext& Chunk) {
        for (int32 i = 0; i < Chunk.GetNumEntities(); ++i) {
            if (Levels[i].LOD < EMassLOD::Off && (!Views || !Views->Find(Chunk.GetEntity(i)))) Levels[i].LOD = EMassLOD::Off;
        }
    };
    const auto Add = [&](FMassExecutionContext& Chunk, int32 Index, FMythicNpcNetAgent& Agent, FMassClientHandle) {
        const auto Entity = Chunk.GetEntity(Index);
        Agent.Frame = Views->Find(Entity)->Frame;
        bDirty = true;
        return Handler.AddAgent(Entity, Agent);
    };
    const auto Modify = [&](FMassExecutionContext& Chunk, int32 Index, EMassLOD::Type LOD, double Time,
                            FMassReplicatedAgentHandle Handle, FMassClientHandle) {
        auto& Last = Agents[Index].AgentData.LastUpdateTime;
        auto& Item = Handler.GetAgentItem(Handle);
        auto& Prior = Item.Agent.Frame;
        const auto& Frame = Views->Find(Chunk.GetEntity(Index))->Frame;
        const bool bNewInstance = Prior.Instance != Frame.Instance;
        if (!bNewInstance && Frame.IsSite()) return;
        const bool bEvents = Frame.Events.LatestSequence() != Prior.Events.LatestSequence();
        const bool bOutfit = Prior.Outfit.Revision != Frame.Outfit.Revision;
        const bool bChangedVitality = Prior.Vitality != Frame.Vitality;
        if (!bNewInstance && !bEvents && !bOutfit && !bChangedVitality && Prior.Motion.bHasSlot == Frame.Motion.bHasSlot
            && Time >= Last && Time - Last < Params.UpdateInterval[LOD]) return;
        Last = Time;
        if (bNewInstance) {
            Prior = Frame;
        } else {
            if (!bEvents && !bOutfit && !bChangedVitality && Prior.Motion == Frame.Motion
                && Prior.Events.Events.Num() == Frame.Events.Events.Num()) return;
            Prior.Vitality = Frame.Vitality;
            if (bOutfit) Prior.Outfit = Frame.Outfit;
            Prior.Motion = Frame.Motion;
            if (bEvents || Prior.Events.Events.Num() != Frame.Events.Events.Num()) Prior.Events = Frame.Events;
        }
        Handler.MarkItemDirty(Item);
        bDirty = true;
    };
    const auto Remove = [&](FMassExecutionContext&, FMassReplicatedAgentHandle Handle, FMassClientHandle) {
        Handler.RemoveAgentChecked(Handle);
        bDirty = true;
    };
    CalculateClientReplication<FMythicNpcNetItem>(Context, Replication, Filter, Add, Modify, Remove);
    if (bDirty) Bubble.ForceNetUpdate();
#endif
}

bool UMythicNpcReplicationSubsystem::DoesSupportWorldType(EWorldType::Type Type) const {
    return Type == EWorldType::Game || Type == EWorldType::PIE;
}

void UMythicNpcReplicationSubsystem::Initialize(FSubsystemCollectionBase& Collection) {
    Super::Initialize(Collection);
    auto* Replication = Collection.InitializeDependency<UMassReplicationSubsystem>();
    if (!Replication) return;
    Replication->RegisterBubbleInfoClass(AMythicNpcBubble::StaticClass());
#if UE_REPLICATION_COMPILE_CLIENT_CODE
    UWorld& World = *GetWorld();
    if (World.GetNetMode() == NM_Client) {
        Replication->GetOnRemovingMassAgent().AddWeakLambda(this, [this](FMassNetworkID, FMassEntityHandle Entity) {
            Withdraw(Entity);
        });
        if (Collection.InitializeDependency<UMassSpawnerSubsystem>()) MythicPedFactory::PrepareTemplates(World);
    }
#endif
}

void UMythicNpcReplicationSubsystem::Deinitialize() {
#if UE_REPLICATION_COMPILE_CLIENT_CODE
    if (auto* Replication = GetWorld()->GetSubsystem<UMassReplicationSubsystem>()) Replication->GetOnRemovingMassAgent().RemoveAll(this);
#endif
    Views.Reset();
    Instances.Reset();
    ByInstance.Reset();
    Corpses.Reset();
    Expired.Reset();
    Super::Deinitialize();
}

FMassEntityHandle UMythicNpcReplicationSubsystem::Resolve(FMythicEntityPresentationInstance Instance) const {
    const auto* Handle = ByInstance.Find(Instance);
    if (!Handle || HasCorpse(Instance)) return {};
    const auto* View = Views.Find(*Handle);
    return View && !View->Frame.Events.HasKind(EMythicMassRowEventKind::Death) ? *Handle : FMassEntityHandle{};
}

void UMythicNpcReplicationSubsystem::Index(FMassEntityHandle Entity, FMythicNpcView& View) {
    View.Slot = Instances.Add(View.Frame.Instance);
    ByInstance.Add(View.Frame.Instance, Entity);
}

void UMythicNpcReplicationSubsystem::Withdraw(FMassEntityHandle Entity) {
    auto* View = Views.Find(Entity);
    if (!View) return;
    const int32 Slot = View->Slot;
    ByInstance.Remove(View->Frame.Instance);
    Instances.RemoveAtSwap(Slot, 1, EAllowShrinking::No);
    if (Instances.IsValidIndex(Slot)) Views.FindChecked(ByInstance.FindChecked(Instances[Slot])).Slot = Slot;
    Views.Remove(Entity);
}

void UMythicNpcReplicationSubsystem::SetVitality(FMassEntityHandle Entity, float Fraction) {
    auto* View = Views.Find(Entity);
    if (!View || !FMath::IsFinite(Fraction)) return;
    const uint8 Value = UMythicEntityPresentationComponent::QuantizePublicHealthFraction(Fraction);
    if (View->Frame.Vitality != Value) {
        View->Frame.Vitality = Value;
        ++View->VitalityRevision;
    }
}

void UMythicNpcReplicationSubsystem::Receive(FMassEntityHandle Entity, const FMythicNpcFrame& Frame) {
    if (!Frame.Instance.IsValid() || !Entity.IsSet()) return;
    auto* Current = Views.Find(Entity);
    if (!Current || Current->Frame.Instance != Frame.Instance) {
        if (Current) Withdraw(Entity);
        // A fresh bubble may arrive before the old agent is removed.
        if (const auto* Old = ByInstance.Find(Frame.Instance)) Withdraw(*Old);
        Current = &Views.Add(Entity);
    }
    auto& View = *Current;
    const double Now = GetWorld()->GetTimeSeconds();
    const auto& Tuning = UMythicPopulationSettings::Get().ModularPresentation;
    const bool bContinuous = View.Frame.Instance == Frame.Instance
        && FVector::DistSquared(View.Frame.Motion.Location, Frame.Motion.Location) < FMath::Square(Tuning.TeleportDistanceCm);
    View.Previous = bContinuous ? View.Sample(Now) : Frame.Pose();
    View.Interval = bContinuous ? FMath::Clamp(Now - View.ReceivedAt, 0., static_cast<double>(Tuning.StridePredictionSeconds)) : 0.;
    View.ReceivedAt = Now;
    if (View.Frame.Vitality != Frame.Vitality) ++View.VitalityRevision;
    View.Frame = Frame;
    if (View.Slot == INDEX_NONE) Index(Entity, View);
}

bool UMythicNpcReplicationSubsystem::PublishSite(FMassEntityHandle Entity, FMythicEntityPresentationInstance Instance,
    const FTransform& Gate, const FPrimaryAssetId& Identity, uint16 AnchorHeight) {
    if (!Instance.IsValid() || !Identity.IsValid() || !Entity.IsSet() || Views.Contains(Entity)) return false;
    FMythicNpcView View;
    auto& Frame = View.Frame;
    Frame.Instance = Instance;
    Frame.Presentation = EMythicMassPresentation::Site;
    Frame.PublicIdentity = Identity.PrimaryAssetName;
    Frame.Motion.Location = Gate.GetLocation().GridSnap(0.1);
    Frame.Motion.Yaw = FRotator::CompressAxisToShort(Gate.Rotator().Yaw);
    Frame.AnchorHeight = AnchorHeight;
    Index(Entity, Views.Add(Entity, MoveTemp(View)));
    return true;
}

void UMythicNpcReplicationSubsystem::Publish(FMassEntityManager& Manager, UMythicLivingWorldSubsystem& Living, FMassEntityHandle Entity) {
    if (!Manager.IsEntityActive(Entity)) return;
    const auto* Body = Living.FindHusk(Entity);
    if (auto* Active = Views.Find(Entity)) {
        // A visible NPC may acquire its first inventory lease after it reaches a player.
        if (Body && Body->GetEquipmentInventory()) {
            auto& Current = Active->Frame.Outfit;
            FMythicAppearancePublicState Equipped;
            if (ResolveOutfit(Body, Manager, Entity, Equipped) && !Current.SameLook(Equipped)) {
                Equipped.Incarnation = Current.Incarnation;
                Equipped.Revision = Current.Revision + 1;
                Current = MoveTemp(Equipped);
            }
        }
        return;
    }
    const auto* Agent = Manager.GetFragmentDataPtr<FMythicNpcAgentFragment>(Entity);
    if (!Agent || Living.FindEmbodiedActor(Entity)) return;
    const auto& Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity);
    const auto& Animation = Manager.GetFragmentDataChecked<FMythicNpcAnimationFragment>(Entity);
    const auto& Shape = Manager.GetFragmentDataChecked<FMythicCombatCapsuleFragment>(Entity);
    const auto* Kind = Manager.GetFragmentDataPtr<FMythicCreatureFragment>(Entity);
    auto* Registry = GetWorld()->GetSubsystem<UMythicEntityPresentationRegistry>();
    const auto* Class = Kind ? Living.FindCreatureEmbodimentClass(Kind->SpeciesId) : Living.GetRoleBodyClass();
    const auto* Defaults = Class ? Class->GetDefaultObject<AMythicNPCCharacter>() : nullptr;
    if (!Registry || !Defaults || !Defaults->GetMesh()) return;

    FMythicNpcView View;
    auto& Frame = View.Frame;
    const auto* Post = Manager.GetFragmentDataPtr<FMythicPlacementFragment>(Entity);
    const auto* Named = Post && Post->NamedType.IsValid() ? Living.GetRoleCatalog().FindNamed(Post->NamedType) : nullptr;
    const auto* Definition = Living.FindKind(Identity.GetKindTag());
    if (Named || Definition) {
        const auto& Cover = Named ? Named->PublicIdentityDefinition : Definition->Profile.PublicIdentityDefinition;
        Frame.PublicIdentity = UMythicEntityIdentityDefinition::ResolvePrimaryAssetId(Cover).PrimaryAssetName;
    }
    if (Named && Named->bPracticeTarget) Frame.Presentation = EMythicMassPresentation::Target;
    View.MeshOffset = Defaults->GetMesh()->GetRelativeTransform();
    Frame.Phase = static_cast<uint8>(Animation.Seed);
    if (Kind) {
        const auto* Look = Living.FindCreaturePresentation(Kind->SpeciesId);
        if (!Look) return;
        View.MeshOffset = FMythicCreatureVariationProfile::MeshOffset(View.MeshOffset, Look->MeshForwardYaw, Animation.Scale);
        Frame.KindIndex = Kind->SpeciesId;
        Frame.Coat = Animation.Coat;
    } else if (Frame.IsStationary()) {
        View.MeshOffset = FTransform::Identity;
    } else if (!ResolveOutfit(Body, Manager, Entity, Frame.Outfit)) {
        return;
    }
    if (!Frame.IsStationary()) View.MeshOffset.AddToTranslation(FVector::UpVector * Shape.CenterHeightOffset);
    Frame.AnchorHeight = static_cast<uint16>(FMath::Clamp(FMath::RoundToInt(
        Shape.CenterHeightOffset + Shape.HalfHeight - View.MeshOffset.GetLocation().Z), 0, int32(MAX_uint16)));
    Frame.Scale = FVector3f(View.MeshOffset.GetScale3D());
    Frame.Walk = CentimetersPerSecond(Agent->Speed);
    Frame.Run = CentimetersPerSecond(Agent->RunSpeed);
    Frame.Instance = Registry->AllocateAuthorityInstance(Identity.GetEntityId());
    if (!Frame.Instance.IsValid()) return;
    if (auto* Rows = GetWorld()->GetSubsystem<UMythicMassWildlifeSubsystem>()) Rows->Forget(Entity);
    if (auto* Rows = GetWorld()->GetSubsystem<UMythicMassHumanoidInterestSubsystem>()) Rows->Forget(Entity);
    ReadMotion(View, Manager, Entity, Agent->bEngaged);
    Index(Entity, Views.Add(Entity, MoveTemp(View)));
    if (Body) {
        SetVitality(Entity, Body->Health().GetHealthNormalized());
    } else if (const auto* Row = Manager.GetFragmentDataPtr<FMythicConditionFragment>(Entity);
        Row && Row->Values.MaxHealth > UE_SMALL_NUMBER && Row->Values.Subject == Identity.GetEntityId()) {
        const auto& Values = Row->Values;
        const double Elapsed = UMythicClockSubsystem::Now(*GetWorld()) - Values.WrittenAt;
        SetVitality(Entity, Values.Health.Read(Elapsed, Values.MaxHealth) / Values.MaxHealth);
    }
}

void UMythicNpcReplicationSubsystem::Update(FMassEntityManager& Manager, UMythicLivingWorldSubsystem& Living) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcPublicFrames);
    const double Now = GetWorld()->GetTimeSeconds();
    const auto* Brain = GetWorld()->GetSubsystem<UMythicCognitiveBrainSubsystem>();
    Expired.Reset();
    for (auto& Pair : Views) {
        const auto Entity = Pair.Key;
        auto& View = Pair.Value;
        auto& Frame = View.Frame;
        if (Frame.IsSite()) continue;
        const auto* Agent = Manager.IsEntityActive(Entity) ? Manager.GetFragmentDataPtr<FMythicNpcAgentFragment>(Entity) : nullptr;
        if (!Agent || Living.FindEmbodiedActor(Entity)) {
            Expired.Add(Entity);
            continue;
        }
        if (Manager.DoesEntityHaveElement<FMythicDeadTag>(Entity)) {
            if (Now >= View.DeathExpires) Expired.Add(Entity);
            continue;
        }
        ReadMotion(View, Manager, Entity, Agent->bEngaged);
        Frame.Motion.bHasSlot = Agent->bEngaged && Brain
            && Brain->GetEngagements().Holds(Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Entity).GetEntityId());
        const auto& Tuning = EventTuning(Frame);
        Frame.Events.PruneExpired(static_cast<float>(Now), Tuning.EventRetentionSeconds, Tuning.DeathLingerSeconds);
    }
    Forget(Expired);
}

bool UMythicNpcReplicationSubsystem::Record(FMassEntityHandle Entity, EMythicMassRowEventKind Kind, uint8 Variant, float Duration) {
    auto* View = Views.Find(Entity);
    if (!View || View->Frame.Events.HasKind(EMythicMassRowEventKind::Death)) return false;
    const auto& Tuning = EventTuning(View->Frame);
    const double Now = GetWorld()->GetTimeSeconds();
    if (!View->Frame.Events.Push({NextSequence++, static_cast<float>(Now), FMath::Max(0.f, Duration), Kind, Variant}, Tuning.MaxEventsPerRow)) return false;
    if (Kind == EMythicMassRowEventKind::Death) {
        View->Frame.Motion.Speed = 0;
        View->Frame.Motion.bHasSlot = false;
        View->DeathExpires = Now + Tuning.DeathLingerSeconds;
    }
    return true;
}

bool UMythicNpcReplicationSubsystem::Lingers(FMassEntityHandle Entity) const {
    const auto* View = Views.Find(Entity);
    return View && View->Frame.Events.HasKind(EMythicMassRowEventKind::Death) && View->DeathExpires > GetWorld()->GetTimeSeconds();
}

void UMythicNpcReplicationSubsystem::Forget(TConstArrayView<FMassEntityHandle> Entities) {
    if (Entities.IsEmpty()) return;
    auto* Registry = GetWorld()->GetSubsystem<UMythicEntityPresentationRegistry>();
    for (const auto Entity : Entities) {
        if (auto* View = Views.Find(Entity)) {
            const auto Instance = View->Frame.Instance;
            Withdraw(Entity);
            if (Registry) Registry->ReleaseAuthorityInstance(Instance);
        }
    }
#if UE_REPLICATION_COMPILE_SERVER_CODE
    // The destroy observer cannot see a living NPC shed its agent fragments.
    auto* Replication = GetWorld()->GetSubsystem<UMassReplicationSubsystem>();
    if (!Replication || GetWorld()->IsNetMode(NM_Standalone) || GetWorld()->IsNetMode(NM_Client)) return;
    const auto Class = Replication->GetBubbleInfoClassHandle(AMythicNpcBubble::StaticClass());
    Retired.Reset();
    Retired.Reserve(Entities.Num());
    for (const auto Entity : Entities) Retired.Add(Entity);
    for (const auto Client : Replication->GetClientReplicationHandles()) {
        auto* Info = Replication->GetMutableClientReplicationInfo(Client);
        if (!Info) continue;
        auto* Bubble = Replication->GetTypedClientBubble<AMythicNpcBubble>(Class, Client);
        bool bDirty = false;
        for (const auto Entity : Entities) {
            FMassReplicatedAgentData Data;
            if (Info->AgentsData.RemoveAndCopyValue(Entity, Data) && Data.Handle.IsValid() && Bubble) {
                Bubble->Handler().RemoveAgentChecked(Data.Handle);
                bDirty = true;
            }
        }
        Info->HandledEntities.RemoveAllSwap([this](FMassEntityHandle Entity) { return Retired.Contains(Entity); }, EAllowShrinking::No);
        if (bDirty) Bubble->ForceNetUpdate();
    }
#endif
}
