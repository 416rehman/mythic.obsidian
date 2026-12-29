#include "World/Entity/MythicEntityPresentationView.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"

#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Mass/MythicNpcPresentation.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Replication/MythicNpcReplication.h"
#include "World/Entity/MythicEntityPresentationTags.h"
#include "World/Entity/MythicEntityPresentationComponent.h"

FMythicEntityPresentationView::FMythicEntityPresentationView(UWorld* InWorld, FMythicEntityPresentationInstance Instance,
    UMythicEntityPresentationComponent* KnownComponent) : World(InWorld) {
    if (!World || !Instance.IsValid()) return;
    if (KnownComponent) {
        if (::IsValid(KnownComponent) && KnownComponent->RepresentsInstance(Instance)) Component = KnownComponent;
        return;
    }
    if (const auto* Registry = World->GetSubsystem<UMythicEntityPresentationRegistry>()) {
        Component = Registry->ResolvePresentationComponent(Instance);
        if (Component) return;
    }
    const auto* Views = World->GetSubsystem<UMythicNpcReplicationSubsystem>();
    if (!Views) return;
    Npc = Views->Find(Views->Resolve(Instance));
    if (IsNpcFighting()) {
        auto& Fact = Behavior.Emplace();
        Fact.Subject = Instance.Handle;
        Fact.EmbodimentGeneration = Instance.EmbodimentGeneration;
        Fact.FactSlotTag = MythicEntityPresentationTags::ObservableSlotBehavior;
        Fact.ValueTag = MythicEntityPresentationTags::ObservableBehaviorFighting;
        Fact.Revision = 1;
    }
}

bool FMythicEntityPresentationView::IsVisible() const {
    if (Component) return ::IsValid(Component->GetOwner()) && !Component->GetOwner()->IsHidden();
    if (!Npc) return false;
    // The prop a site belongs to can bring its own mesh, so there may be nothing here to draw.
    if (Npc->Frame.IsSite()) return World->GetSubsystem<UMythicNpcReplicationSubsystem>()->IsForLocalPlayers(*Npc);
    const auto* Presentation = World->GetSubsystem<UMythicNpcPresentationSubsystem>();
    return Presentation && Presentation->IsDrawn(Npc->Frame.Instance);
}

bool FMythicEntityPresentationView::IsNpcFighting() const {
    return Npc && Npc->Frame.Motion.bEngaged;
}

bool FMythicEntityPresentationView::IsBody() const {
    return Npc && Npc->Frame.IsBody();
}

bool FMythicEntityPresentationView::IsEmptyBody() const {
    return IsBody() && Npc->Frame.bEmpty;
}

bool FMythicEntityPresentationView::IsSite() const {
    return Npc && Npc->Frame.IsSite();
}

const UItemDefinition* FMythicEntityPresentationView::GetLooseItem() const {
    return Npc && Npc->Frame.IsLooseItem() ? UItemDefinition::FindLoaded(Npc->Frame.Item) : nullptr;
}

AActor* FMythicEntityPresentationView::GetOwner() const {
    return Component ? Component->GetOwner() : nullptr;
}

FMythicEntityPresentationInstance FMythicEntityPresentationView::GetPresentationInstance() const {
    if (Component) return Component->GetPresentationInstance();
    return Npc ? Npc->Frame.Instance : FMythicEntityPresentationInstance{};
}

FVector FMythicEntityPresentationView::GetPresentationAnchorWorldLocation() const {
    if (Component) return Component->GetPresentationAnchorWorldLocation();
    return Npc ? Npc->Sample(UMythicClockSubsystem::Now(*World)).GetLocation() + FVector::UpVector * Npc->Frame.AnchorHeight : FVector::ZeroVector;
}

FVector FMythicEntityPresentationView::GetInteractionWorldLocation() const {
    if (Npc) return Npc->ContactAt(UMythicClockSubsystem::Now(*World)).Center;
    // A label above the head must not shorten the reach of a rescue.
    if (const auto *Pawn = Cast<APawn>(GetOwner())) return Pawn->GetActorLocation();
    return GetPresentationAnchorWorldLocation();
}

FVector FMythicEntityPresentationView::LookPoint(const AActor* Body, const FVector& Contact, const FVector& Eye, const FVector& Forward) {
    const auto* Pawn = Cast<APawn>(Body);
    if (!Pawn) return Contact;

    // In first person the face can fill the view while the waist is off screen.
    const double Depth = FMath::Max(0., FVector::DotProduct(Contact - Eye, Forward));
    const FVector Crown = Contact + FVector::UpVector * Pawn->GetSimpleCollisionCylinderExtent().Z;
    return FMath::ClosestPointOnSegment(Eye + Forward * Depth, Contact, Crown);
}

float FMythicEntityPresentationView::GetContactRadius() const {
    return Npc ? Npc->Frame.ContactRadius : 0.f;
}

FGameplayTag FMythicEntityPresentationView::GetBestiaryPage() const {
    return Npc ? Npc->BestiaryPage : FGameplayTag{};
}

FMythicPublicIdentitySnapshot FMythicEntityPresentationView::GetPublicIdentitySnapshot() const {
    if (Component) return Component->GetPublicIdentitySnapshot();
    FMythicPublicIdentitySnapshot Identity;
    if (Npc) {
        using namespace MythicEntityPresentationTags;
        Identity.Instance = Npc->Frame.Instance;
        Identity.bActive = true;
        Identity.PublicIdentityDefinitionId = Npc->Frame.Cover();
        Identity.PublicKindTag = Npc->Frame.IsLooseItem() ? EntityKindWorldObject
            : Npc->Frame.IsStationary() ? EntityKindConstruct : EntityKindNpc;
    }
    return Identity;
}

FMythicPublicVitalitySnapshot FMythicEntityPresentationView::GetPublicVitalitySnapshot() const {
    if (Component) return Component->GetPublicVitalitySnapshot();
    FMythicPublicVitalitySnapshot State;
    if (Npc && !Npc->Frame.IsSite()) {
        State.Instance = Npc->Frame.Instance;
        State.Revision = Npc->VitalityRevision;
        State.HealthFractionQuantized = Npc->Frame.Vitality;
        State.bValid = true;
    }
    return State;
}

float FMythicEntityPresentationView::GetPublicHealthFraction() const {
    if (Component) return Component->GetPublicHealthFraction();
    return Npc && !Npc->Frame.IsSite() ? UMythicEntityPresentationComponent::DequantizePublicHealthFraction(Npc->Frame.Vitality) : 0.f;
}

TConstArrayView<FMythicObservableFactItem> FMythicEntityPresentationView::GetObservableFactsView() const {
    if (Component) return Component->GetObservableFactsView();
    if (Behavior) return MakeArrayView(&Behavior.GetValue(), 1);
    return {};
}

TConstArrayView<FMythicPublicStatusPresentationItem> FMythicEntityPresentationView::GetPublicStatusesView() const {
    if (Component) return Component->GetPublicStatusesView();
    return {};
}
