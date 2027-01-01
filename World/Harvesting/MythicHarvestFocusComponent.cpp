#include "World/Harvesting/MythicHarvestFocusComponent.h"

#include "Engine/OverlapResult.h"

#include "Components/WidgetComponent.h"
#include "Mythic/Mythic.h"
#include "World/Harvesting/MythicHarvestPromptWidget.h"
#include "UI/Settings/MythicUserSettings.h"

#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Itemization/Inventory/Fragments/Actionable/MythicWeaponActionContract.h"
#include "Itemization/InventoryProviderInterface.h"
#include "Input/MythicControlsComponent.h"
#include "InputAction.h"
#include "Itemization/Inventory/Fragments/Passive/DurabilityFragment.h"
#include "Itemization/Inventory/Fragments/Passive/HarvestToolFragment.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Player/MythicAbilityIntentComponent.h"
#include "Player/MythicPlayerController.h"
#include "Resources/MythicResourceISM.h"
#include "TimerManager.h"
#include "World/Harvesting/MythicHarvestableDefinition.h"
#include "Itemization/MythicLootSettings.h"
#include "World/Harvesting/MythicHarvestToolTypeDefinition.h"
#include "World/Harvesting/MythicHarvestWorldSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicHarvestFocusComponent)

namespace {
constexpr double HarvestEquipTimeoutSeconds = 5.0;
constexpr double PrimaryHarvestAimDot = 0.966;

void GetHarvestAim(const AMythicPlayerController &Controller, FVector &Origin, FVector &Direction) {
    if (UMythicAbilityIntentComponent *Intent = Controller.AbilityIntentComponent.Get();
        Intent && Intent->TryGetAimRay(Origin, Direction)) {
        return;
    }
    FRotator CameraRotation;
    Controller.GetPlayerViewPoint(Origin, CameraRotation);
    Direction = CameraRotation.Vector();
}

bool HasFocusLineOfSight(const UWorld &World,
                                const UMythicLootSettings &Settings,
                                const FVector &ViewOrigin,
                                const FVector &ToAnchor, double ViewDistance,
                                const UMythicResourceISM &Resource,
                                const int32 InstanceIndex,
                                const FCollisionQueryParams &QueryParams) {
    const double SightLength =
        ViewDistance - Settings.FocusLineOfSightSlackCentimeters;
    if (SightLength <= KINDA_SMALL_NUMBER) {
        return true;
    }
    FHitResult SightHit;
    const FVector SightEnd = ViewOrigin + ToAnchor * (SightLength / ViewDistance);
    if (!World.LineTraceSingleByChannel(
            SightHit, ViewOrigin, SightEnd,
            Settings.LineOfSightTraceChannel.GetValue(), QueryParams)) {
        return true;
    }
    return SightHit.GetComponent() == &Resource && SightHit.Item == InstanceIndex;
}

double GetMinimumFocusViewDot(const UMythicLootSettings &Settings) {
    return FMath::Cos(FMath::DegreesToRadians(
        static_cast<double>(FMath::Clamp(Settings.FocusMaxViewAngleDegrees, 1.0f, 179.0f))));
}

struct FMythicHarvestFocusCandidate {
    TWeakObjectPtr<UMythicResourceISM> Resource;
    FPrimitiveInstanceId PrimitiveInstanceId;
    FMythicHarvestNodeId NodeId;
    FVector AnchorLocation = FVector::ZeroVector;
    double Score = TNumericLimits<double>::Max();
};

struct FMythicHarvestRuntimeToolCandidate {
    FMythicHarvestToolEligibilityProbe Probe;
    TWeakObjectPtr<UMythicInventoryComponent> Inventory;
    int32 SlotIndex = INDEX_NONE;
    TWeakObjectPtr<UMythicItemInstance> Item;
    TWeakObjectPtr<const UHarvestToolFragment> HarvestFragment;
    TWeakObjectPtr<const UDurabilityFragment> DurabilityFragment;
};

int32 FindToolEquipmentSlot(const UMythicInventoryComponent &Inventory,
                            UMythicItemInstance *Item) {
    const TArray<FMythicInventorySlotEntry> &Slots = Inventory.GetAllSlots();
    for (int32 SlotIndex = 0; SlotIndex < Slots.Num(); ++SlotIndex) {
        const FMythicInventorySlotEntry &Slot = Slots[SlotIndex];
        if (!Slot.SlottedItemInstance && Slot.AppliesEquipmentEffects()
            && Inventory.CanSlotAcceptItem(SlotIndex, Item, true)) {
            return SlotIndex;
        }
    }
    return INDEX_NONE;
}

bool IsFiniteVector(const FVector &Value) {
    return FMath::IsFinite(Value.X) && FMath::IsFinite(Value.Y)
        && FMath::IsFinite(Value.Z);
}

FText GetToolDisplayName(
    const UMythicHarvestToolTypeDefinition *ToolType) {
    return ToolType && !ToolType->DisplayName.IsEmpty()
        ? ToolType->DisplayName
        : NSLOCTEXT("MythicHarvestFocus", "GenericTool", "Tool");
}

FText FormatTier(const int32 Tier) {
    static const TCHAR *RomanTiers[] = {
        TEXT("0"), TEXT("I"), TEXT("II"), TEXT("III"), TEXT("IV"),
        TEXT("V"), TEXT("VI"), TEXT("VII"), TEXT("VIII"), TEXT("IX"),
        TEXT("X")};
    if (Tier >= 1 && Tier < UE_ARRAY_COUNT(RomanTiers)) {
        return FText::FromString(RomanTiers[Tier]);
    }
    return FText::AsNumber(Tier);
}

bool PresentationsEqual(const FMythicHarvestFocusPresentation &Left,
                        const FMythicHarvestFocusPresentation &Right) {
    return Left.bHasFocus == Right.bHasFocus
        && Left.Availability == Right.Availability
        && Left.PromptText.EqualTo(Right.PromptText)
        && Left.ContextAction == Right.ContextAction
        && Left.HarvestableDefinition == Right.HarvestableDefinition
        && Left.RequiredToolType == Right.RequiredToolType
        && Left.AnchorLocation.Equals(Right.AnchorLocation, 0.1)
        && Left.RequiredToolTier == Right.RequiredToolTier
        && Left.ResolvedToolTier == Right.ResolvedToolTier
        && Left.bCanHarvest == Right.bCanHarvest;
}
}

EMythicHarvestFocusAvailability FMythicHarvestFocusRules::EvaluateToolSelection(
    const UMythicHarvestToolTypeDefinition *RequiredToolType,
    const int32 RequiredToolTier,
    const TConstArrayView<FMythicHarvestToolEligibilityProbe> Candidates,
    int32 &OutSlottedToolIndex,
    int32 &OutEquipCandidateIndex) {
    OutSlottedToolIndex = INDEX_NONE;
    OutEquipCandidateIndex = INDEX_NONE;
    if (!RequiredToolType) {
        // Authority resolves the wear target by exact required family. A nullable
        // definition can never name one, so local prediction must not advertise a
        // harvestable node that authority will always reject.
        return EMythicHarvestFocusAvailability::InvalidSource;
    }

    auto GuidLess = [](const FGuid &Left, const FGuid &Right) {
        if (Left.A != Right.A) return Left.A < Right.A;
        if (Left.B != Right.B) return Left.B < Right.B;
        if (Left.C != Right.C) return Left.C < Right.C;
        return Left.D < Right.D;
    };
    auto PreferCandidate = [&Candidates, &GuidLess](
        const int32 CandidateIndex, const int32 ExistingIndex) {
        if (ExistingIndex == INDEX_NONE) {
            return true;
        }
        const FMythicHarvestToolEligibilityProbe &Candidate =
            Candidates[CandidateIndex];
        const FMythicHarvestToolEligibilityProbe &Existing =
            Candidates[ExistingIndex];
        if (Candidate.ToolTier != Existing.ToolTier) {
            return Candidate.ToolTier > Existing.ToolTier;
        }
        if (Candidate.ItemGuid.IsValid() != Existing.ItemGuid.IsValid()) {
            return Candidate.ItemGuid.IsValid();
        }
        return Candidate.ItemGuid.IsValid()
            ? GuidLess(Candidate.ItemGuid, Existing.ItemGuid)
            : CandidateIndex < ExistingIndex;
    };

    int32 SlottedMatch = INDEX_NONE;
    int32 SlottedMatchCount = 0;
    for (int32 CandidateIndex = 0; CandidateIndex < Candidates.Num();
         ++CandidateIndex) {
        const FMythicHarvestToolEligibilityProbe &Candidate =
            Candidates[CandidateIndex];
        if (Candidate.ToolType == RequiredToolType && Candidate.bInGearSlot) {
            ++SlottedMatchCount;
            if (PreferCandidate(CandidateIndex, SlottedMatch)) {
                SlottedMatch = CandidateIndex;
            }
        }
    }
    // Authority rejects two gear-slotted tools of one family as ambiguous, so
    // the prompt cannot promise a harvest the server would refuse.
    if (SlottedMatchCount > 1) {
        return EMythicHarvestFocusAvailability::InvalidSource;
    }
    if (SlottedMatch != INDEX_NONE) {
        OutSlottedToolIndex = SlottedMatch;
        const FMythicHarvestToolEligibilityProbe &Selected =
            Candidates[SlottedMatch];
        if (!Selected.bHasDurabilityFragment) {
            return EMythicHarvestFocusAvailability::InvalidSource;
        }
        if (Selected.ToolTier < RequiredToolTier) {
            return EMythicHarvestFocusAvailability::ToolTierTooLow;
        }
        if (Selected.bBroken) {
            return EMythicHarvestFocusAvailability::ToolBroken;
        }
        return EMythicHarvestFocusAvailability::Ready;
    }

    int32 BestCarried = INDEX_NONE;
    int32 BestBroken = INDEX_NONE;
    int32 BestLowTier = INDEX_NONE;
    int32 BestInvalid = INDEX_NONE;
    for (int32 CandidateIndex = 0; CandidateIndex < Candidates.Num();
         ++CandidateIndex) {
        const FMythicHarvestToolEligibilityProbe &Candidate =
            Candidates[CandidateIndex];
        if (Candidate.ToolType != RequiredToolType || Candidate.bInGearSlot) {
            continue;
        }
        int32 *Bucket = nullptr;
        if (!Candidate.bHasDurabilityFragment) {
            Bucket = &BestInvalid;
        }
        else if (Candidate.ToolTier < RequiredToolTier) {
            Bucket = &BestLowTier;
        }
        else if (Candidate.bBroken) {
            Bucket = &BestBroken;
        }
        else {
            Bucket = &BestCarried;
        }
        if (PreferCandidate(CandidateIndex, *Bucket)) {
            *Bucket = CandidateIndex;
        }
    }

    if (BestCarried != INDEX_NONE) {
        OutEquipCandidateIndex = BestCarried;
        return EMythicHarvestFocusAvailability::EquipRequired;
    }
    if (BestBroken != INDEX_NONE) {
        OutEquipCandidateIndex = BestBroken;
        return EMythicHarvestFocusAvailability::ToolBroken;
    }
    if (BestLowTier != INDEX_NONE) {
        OutEquipCandidateIndex = BestLowTier;
        return EMythicHarvestFocusAvailability::ToolTierTooLow;
    }
    if (BestInvalid != INDEX_NONE) {
        OutEquipCandidateIndex = BestInvalid;
        return EMythicHarvestFocusAvailability::InvalidSource;
    }
    return EMythicHarvestFocusAvailability::RequiresTool;
}

UMythicHarvestFocusComponent::UMythicHarvestFocusComponent() {
    PrimaryComponentTick.bCanEverTick = false;
    PrimaryComponentTick.bStartWithTickEnabled = false;
    SetIsReplicatedByDefault(false);
}

void UMythicHarvestFocusComponent::BeginPlay() {
    Super::BeginPlay();

    OwnerController = Cast<AMythicPlayerController>(GetOwner());
    if (!OwnerController.IsValid()
        || !OwnerController->IsLocalPlayerController() || !GetWorld()) {
        return;
    }

    const UMythicLootSettings *Settings =
        GetDefault<UMythicLootSettings>();
    if (!Settings || !FMath::IsFinite(Settings->FocusScanIntervalSeconds)
        || Settings->FocusScanIntervalSeconds <= 0.0f) {
        return;
    }

    GetWorld()->GetTimerManager().SetTimer(
        FocusScanTimerHandle, this,
        &UMythicHarvestFocusComponent::RefreshLocalFocus,
        Settings->FocusScanIntervalSeconds, true);
    RefreshLocalFocus();
}

void UMythicHarvestFocusComponent::EndPlay(
    const EEndPlayReason::Type EndPlayReason) {
    if (GetWorld()) {
        GetWorld()->GetTimerManager().ClearTimer(FocusScanTimerHandle);
    }
    ClearFocus();
    if (PromptWidgetComponent) {
        PromptWidgetComponent->SetWidget(nullptr);
        PromptWidgetComponent->DestroyComponent();
        PromptWidgetComponent = nullptr;
    }
    PromptWidget = nullptr;

    Super::EndPlay(EndPlayReason);
}

void UMythicHarvestFocusComponent::RefreshLocalFocus() {
    NearbyNodes.Reset();
    AMythicPlayerController *Controller = OwnerController.Get();
    UWorld *World = GetWorld();
    const UMythicLootSettings *Settings =
        GetDefault<UMythicLootSettings>();
    if (!Controller || !Controller->IsLocalPlayerController() || !World
        || !Controller->GetPawn() || !Settings
        || !FMath::IsFinite(Settings->FocusRangeCentimeters)
        || Settings->FocusRangeCentimeters <= 0.0f
        || !FMath::IsFinite(Settings->FocusRadiusCentimeters)
        || Settings->FocusRadiusCentimeters < 0.0f) {
        ClearFocus();
        return;
    }

    FVector ViewOrigin;
    FVector ViewDirection;
    GetHarvestAim(*Controller, ViewOrigin, ViewDirection);
    if (!IsFiniteVector(ViewOrigin) || !IsFiniteVector(ViewDirection)
        || ViewDirection.IsNearlyZero()) {
        ClearFocus();
        return;
    }

    APawn *ControlledPawn = Controller->GetPawn().Get();
    const FVector PawnLocation = ControlledPawn->GetActorLocation();
    if (!IsFiniteVector(PawnLocation)) {
        ClearFocus();
        return;
    }

    // Nearby prompts are ranked around the current reticle ray using reach measured from the pawn.
    const double FocusReach = static_cast<double>(Settings->FocusRangeCentimeters)
        + static_cast<double>(Settings->FocusRadiusCentimeters);
    FCollisionObjectQueryParams ObjectQuery;
    ObjectQuery.AddObjectTypesToQuery(ECC_Destructible);
    FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(MythicHarvestFocus),
                                      false, ControlledPawn);
    QueryParams.bTraceComplex = false;

    const UMythicUserSettings *Preferences = UMythicUserSettings::Get();
    const float DiscoveryRange = Preferences && Preferences->GetShowHarvestPrompts()
        ? Preferences->GetInteractionMarkerRangeCentimeters() : 0.0f;
    const float ScanRange = FMath::Max(static_cast<float>(FocusReach), DiscoveryRange);
    OverlapScratch.Reset();
    World->OverlapMultiByObjectType(OverlapScratch, PawnLocation, FQuat::Identity, ObjectQuery,
        FCollisionShape::MakeSphere(ScanRange), QueryParams);

    const double MinimumViewDot = GetMinimumFocusViewDot(*Settings);
    FMythicHarvestFocusCandidate BestCandidate;
    bool bHasBestCandidate = false;
    SeenNodes.Reset();
    SeenProviders.Reset();
    const auto ConsiderNode = [&](UMythicResourceISM *Resource, const int32 InstanceIndex) {
        FPrimitiveInstanceId PrimitiveInstanceId;
        FMythicHarvestNodeId NodeId;
        FTransform Transform;
        if (InstanceIndex < 0 || !Resource->ResolveAuthoritativeHitInstance(InstanceIndex, PrimitiveInstanceId, NodeId)
            || !PrimitiveInstanceId.IsValid() || !NodeId.IsValid() || SeenNodes.Contains(NodeId)
            || !Resource->GetInstanceTransform(InstanceIndex, Transform, true) || Transform.GetScale3D().IsNearlyZero()) {
            return;
        }
        const FVector Anchor = Transform.GetLocation();
        const double DistanceFromPawn = FVector::Dist(Anchor, PawnLocation);
        if (!FMath::IsFinite(DistanceFromPawn) || DistanceFromPawn > ScanRange) {
            return;
        }
        SeenNodes.Add(NodeId);
        if (DistanceFromPawn <= DiscoveryRange && DiscoveryRange > 0.0f) {
            NearbyNodes.Add(FNearbyNode{Resource, NodeId, Anchor, InstanceIndex});
        }
        if (DistanceFromPawn > FocusReach) {
            return;
        }

        const FVector ToAnchorFromView = Anchor - ViewOrigin;
        const double ViewDistance = ToAnchorFromView.Size();
        if (!FMath::IsFinite(ViewDistance)
            || ViewDistance <= KINDA_SMALL_NUMBER) {
            return;
        }
        const double ViewDot = FVector::DotProduct(
            ToAnchorFromView / ViewDistance, ViewDirection);
        if (!FMath::IsFinite(ViewDot) || ViewDot < MinimumViewDot) {
            return;
        }

        if (Settings->bRequireFocusLineOfSight
            && !HasFocusLineOfSight(*World, *Settings, ViewOrigin,
                                    ToAnchorFromView, ViewDistance,
                                    *Resource, InstanceIndex, QueryParams)) {
            return;
        }

        FHitResult Contact;
        if (!Resource->ResolveHarvestContact(*ControlledPawn, NodeId, Contact)
            || !Resource->IsInHarvestFacing(*ControlledPawn, Contact.ImpactPoint)) {
            return;
        }

        // Angle leads distance so the node being looked at wins over one that merely stands closer.
        double Score = (1.0 - ViewDot)
                * static_cast<double>(Settings->FocusAngleWeight)
            + (DistanceFromPawn / FMath::Max(1.0, FocusReach))
                * static_cast<double>(Settings->FocusDistanceWeight);
        const bool bIsCurrent = FocusedResource == Resource
            && FocusedNodeId == NodeId
            && FocusedPrimitiveInstanceId == PrimitiveInstanceId;
        if (bIsCurrent) {
            Score -= static_cast<double>(Settings->FocusStickinessBonus);
        }

        if (!bHasBestCandidate || Score < BestCandidate.Score
            || (Score == BestCandidate.Score && NodeId.GetGuid() < BestCandidate.NodeId.GetGuid())) {
            BestCandidate.Resource = Resource;
            BestCandidate.PrimitiveInstanceId = PrimitiveInstanceId;
            BestCandidate.NodeId = NodeId;
            BestCandidate.AnchorLocation = Anchor;
            BestCandidate.Score = Score;
            bHasBestCandidate = true;
        }
    };

    for (const FOverlapResult &Overlap : OverlapScratch) {
        auto *Resource = Cast<UMythicResourceISM>(Overlap.GetComponent());
        if (!IsValid(Resource) || !Resource->HarvestableDefinition || !Resource->IsVisible()
            || !IsValid(Resource->GetOwner()) || Resource->GetOwner()->IsHidden()) {
            continue;
        }
        if (const int32 Index = Overlap.GetItemIndex(); Index != INDEX_NONE) {
            ConsiderNode(Resource, Index);
        } else if (!SeenProviders.Contains(Resource)) {
            // Some physics shapes report only the component. Expand that provider once.
            SeenProviders.Add(Resource);
            for (const int32 Instance : Resource->GetInstancesOverlappingSphere(PawnLocation, ScanRange, true)) {
                ConsiderNode(Resource, Instance);
            }
        }
    }

    if (bHasBestCandidate && BestCandidate.Resource.IsValid()) {
        ApplyFocusedInstance(*BestCandidate.Resource.Get(),
                             BestCandidate.PrimitiveInstanceId,
                             BestCandidate.NodeId,
                             BestCandidate.AnchorLocation);
        return;
    }
    ClearFocus();
}

FMythicHarvestNodeId UMythicHarvestFocusComponent::GetReadyHarvestTarget(
    FGuid &OutToolItemGuid, bool bExplicitAim) const {
    OutToolItemGuid.Invalidate();
    if ((!bExplicitAim && bHarvestInteractionPromptSuppressed) || !CurrentFocus.bCanHarvest
        || !SelectedToolItemGuid.IsValid() || !IsFocusedTargetReachable()) {
        return {};
    }
    OutToolItemGuid = SelectedToolItemGuid;
    return FocusedNodeId;
}

bool UMythicHarvestFocusComponent::IsFocusedTargetReachable() const {
    const AMythicPlayerController *Controller = OwnerController.Get();
    const APawn *Pawn = Controller ? Controller->GetPawn().Get() : nullptr;
    const UMythicResourceISM *Resource = FocusedResource.Get();
    const UWorld *World = Pawn ? Pawn->GetWorld() : nullptr;
    const UMythicHarvestWorldSubsystem *HarvestWorld = UWorld::GetSubsystem<UMythicHarvestWorldSubsystem>(World);
    if (!Resource || !Pawn || !HarvestWorld || !HarvestWorld->IsNodeAvailableForLocalInput(FocusedNodeId)) {
        return false;
    }

    FHitResult Contact;
    if (!Resource->ResolveHarvestContact(*Pawn, FocusedNodeId, Contact)
        || !Resource->IsInHarvestFacing(*Pawn, Contact.ImpactPoint)) {
        return false;
    }

    FVector ViewOrigin;
    FVector AimDirection;
    GetHarvestAim(*Controller, ViewOrigin, AimDirection);
    const UMythicLootSettings *Settings = GetDefault<UMythicLootSettings>();
    const FVector ToAnchor = FocusedAnchorLocation - ViewOrigin;
    const double ViewDistance = ToAnchor.Size();
    if (!FMath::IsFinite(ViewDistance) || ViewDistance <= KINDA_SMALL_NUMBER
        || !(FVector::DotProduct(ToAnchor / ViewDistance, AimDirection)
            >= GetMinimumFocusViewDot(*Settings))) {
        return false;
    }
    if (Settings->bRequireFocusLineOfSight) {
        const FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(MythicHarvestFocus),
                                                false, Pawn);
        if (!HasFocusLineOfSight(*Pawn->GetWorld(), *Settings, ViewOrigin,
                                ToAnchor, ViewDistance, *Resource, Contact.Item,
                                QueryParams)) {
            return false;
        }
    }
    return true;
}

void UMythicHarvestFocusComponent::ApplyFocusedInstance(
    UMythicResourceISM &Resource,
    const FPrimitiveInstanceId PrimitiveInstanceId,
    const FMythicHarvestNodeId &NodeId,
    const FVector &AnchorLocation) {
    const bool bNodeChanged = FocusedNodeId != NodeId;
    if (PromptWidget && bNodeChanged) {
        PromptWidget->ResetUnavailableFeedback();
    }
    FocusedResource = &Resource;
    FocusedPrimitiveInstanceId = PrimitiveInstanceId;
    FocusedNodeId = NodeId;
    FocusedAnchorLocation = AnchorLocation;
    RefreshFocusedPresentation(bNodeChanged);
}

void UMythicHarvestFocusComponent::RefreshFocusedPresentation(const bool bNodeChanged) {
    UMythicResourceISM *Resource = FocusedResource.Get();
    const UMythicHarvestableDefinition *Definition =
        Resource ? Resource->HarvestableDefinition.Get() : nullptr;
    AMythicPlayerController *Controller = OwnerController.Get();
    if (!Resource || !Definition || !Controller) {
        ClearFocus();
        return;
    }

    TArray<FMythicHarvestRuntimeToolCandidate> RuntimeCandidates;
    TArray<FMythicHarvestToolEligibilityProbe> EligibilityProbes;
    for (UMythicInventoryComponent *Inventory :
         Controller->GetInventoryView()) {
        if (!Inventory) {
            continue;
        }
        const TArray<FMythicInventorySlotEntry> &Slots =
            Inventory->GetAllSlots();
        for (int32 SlotIndex = 0; SlotIndex < Slots.Num(); ++SlotIndex) {
            const FMythicInventorySlotEntry &Slot = Slots[SlotIndex];
            UMythicItemInstance *Item = Slot.SlottedItemInstance.Get();
            const UHarvestToolFragment *HarvestFragment =
                UHarvestToolFragment::FindOnItem(Item);
            if (!Item || !HarvestFragment) {
                continue;
            }

            FMythicHarvestRuntimeToolCandidate &Candidate =
                RuntimeCandidates.AddDefaulted_GetRef();
            Candidate.Inventory = Inventory;
            Candidate.SlotIndex = SlotIndex;
            Candidate.Item = Item;
            Candidate.HarvestFragment = HarvestFragment;
            Candidate.DurabilityFragment = Item->GetFragment<UDurabilityFragment>();
            Candidate.Probe.ToolType = HarvestFragment->ToolType;
            Candidate.Probe.ItemGuid = Item->GetItemInstanceGuid();
            Candidate.Probe.ToolTier = HarvestFragment->ToolTier;
            Candidate.Probe.bInGearSlot = Slot.AppliesEquipmentEffects();
            Candidate.Probe.bHasDurabilityFragment =
                Candidate.DurabilityFragment.IsValid();
            Candidate.Probe.bBroken = Candidate.DurabilityFragment.IsValid()
                && Candidate.DurabilityFragment->IsBroken();
            EligibilityProbes.Add(Candidate.Probe);
        }
    }

    int32 SelectedCandidateIndex = INDEX_NONE;
    int32 EquipCandidateIndex = INDEX_NONE;
    EMythicHarvestFocusAvailability Availability =
        FMythicHarvestFocusRules::EvaluateToolSelection(
            Definition->RequiredToolType, Definition->MinimumToolTier,
            EligibilityProbes, SelectedCandidateIndex, EquipCandidateIndex);
    if (Availability == EMythicHarvestFocusAvailability::EquipRequired) {
        const FMythicHarvestRuntimeToolCandidate &Candidate = RuntimeCandidates[EquipCandidateIndex];
        if (FindToolEquipmentSlot(*Candidate.Inventory.Get(), Candidate.Item.Get()) == INDEX_NONE) {
            Availability = EMythicHarvestFocusAvailability::InvalidSource;
        }
    }

    FMythicHarvestFocusPresentation NewPresentation;
    NewPresentation.bHasFocus = true;
    NewPresentation.Availability = Availability;
    if (Controller->ControlsComponent) {
        NewPresentation.ContextAction = const_cast<UInputAction *>(
            Controller->ControlsComponent->GetInputAction(EMythicControl::Primary));
    }
    NewPresentation.HarvestableDefinition =
        const_cast<UMythicHarvestableDefinition *>(Definition);
    NewPresentation.RequiredToolType = Definition->RequiredToolType;
    NewPresentation.AnchorLocation = FocusedAnchorLocation;
    NewPresentation.RequiredToolTier = Definition->MinimumToolTier;
    SelectedToolInventory.Reset();
    SelectedToolSlotIndex = INDEX_NONE;
    SelectedToolItemGuid = FGuid();
    const int32 PresentedCandidateIndex =
        SelectedCandidateIndex != INDEX_NONE ? SelectedCandidateIndex : EquipCandidateIndex;
    if (RuntimeCandidates.IsValidIndex(PresentedCandidateIndex)) {
        NewPresentation.ResolvedToolTier =
            RuntimeCandidates[PresentedCandidateIndex].Probe.ToolTier;
        SelectedToolInventory =
            RuntimeCandidates[PresentedCandidateIndex].Inventory;
        SelectedToolSlotIndex =
            RuntimeCandidates[PresentedCandidateIndex].SlotIndex;
        SelectedToolItemGuid =
            RuntimeCandidates[PresentedCandidateIndex].Probe.ItemGuid;
    }
    NewPresentation.bCanHarvest =
        Availability == EMythicHarvestFocusAvailability::Ready;

    const FText ToolName = GetToolDisplayName(Definition->RequiredToolType);
    switch (Availability) {
        case EMythicHarvestFocusAvailability::Ready:
        case EMythicHarvestFocusAvailability::EquipRequired:
            NewPresentation.PromptText = FText::Format(
                NSLOCTEXT("MythicHarvestFocus", "ReadyPrompt", "{0} {1}"),
                Definition->HarvestVerb, Definition->DisplayName);
            break;
        case EMythicHarvestFocusAvailability::ToolTierTooLow:
            NewPresentation.PromptText = FText::Format(
                NSLOCTEXT("MythicHarvestFocus", "TierPrompt",
                          "Requires Tier {0} {1}"),
                FormatTier(Definition->MinimumToolTier), ToolName);
            break;
        case EMythicHarvestFocusAvailability::ToolBroken:
            NewPresentation.PromptText = FText::Format(
                NSLOCTEXT("MythicHarvestFocus", "BrokenPrompt", "Repair {0}"),
                ToolName);
            break;
        case EMythicHarvestFocusAvailability::RequiresTool:
            NewPresentation.PromptText = FText::Format(
                NSLOCTEXT("MythicHarvestFocus", "RequiresPrompt", "Requires {0}"),
                ToolName);
            break;
        case EMythicHarvestFocusAvailability::InvalidSource:
        default:
            NewPresentation.PromptText = NSLOCTEXT(
                "MythicHarvestFocus", "UnavailablePrompt",
                "Harvest action unavailable");
            break;
    }

    const UMythicUserSettings *UserSettings = UMythicUserSettings::Get();
    const bool bPromptsAllowed = !UserSettings || UserSettings->GetShowHarvestPrompts();
    const bool bPromptPreferenceChanged = bPromptsAllowed != bHarvestPromptsAllowed;
    const bool bPromptOwnerChanged = PromptWidgetComponent
        && PromptWidgetComponent->GetOwner() != Controller->GetPawn().Get();
    bHarvestPromptsAllowed = bPromptsAllowed;

    const bool bPresentationChanged = !PresentationsEqual(CurrentFocus, NewPresentation);
    if (bPresentationChanged) {
        CurrentFocus = MoveTemp(NewPresentation);
    }
    // Startup streaming can finish while the player keeps aiming at the same node.
    const bool bPromptReady = !PromptWidgetComponent && bPromptsAllowed && !bHarvestInteractionPromptSuppressed
        && CurrentFocus.bHasFocus && GetDefault<UMythicLootSettings>()->PromptWidgetClass.IsValid();
    if (bPresentationChanged || bNodeChanged || bPromptPreferenceChanged || bPromptOwnerChanged || bPromptReady) {
        UpdatePromptPresentation();
    }
    if (bPresentationChanged) {
        OnFocusChanged.Broadcast(CurrentFocus);
    }
}

bool UMythicHarvestFocusComponent::FocusPrimaryHit(const FHitResult &Hit) {
    UMythicResourceISM *Resource = Cast<UMythicResourceISM>(Hit.GetComponent());
    const AMythicPlayerController *Controller = OwnerController.Get();
    const APawn *Pawn = Controller ? Controller->GetPawn().Get() : nullptr;
    FPrimitiveInstanceId Primitive;
    FMythicHarvestNodeId Node;
    FHitResult Contact;
    FTransform Transform;
    if (!Resource || !Resource->HarvestableDefinition || !Pawn
        || !Resource->ResolveAuthoritativeHitInstance(Hit.Item, Primitive, Node)
        || !Resource->ResolveHarvestContact(*Pawn, Node, Contact)
        || !Resource->IsInHarvestFacing(*Pawn, Contact.ImpactPoint)
        || !Resource->GetInstanceTransform(Hit.Item, Transform, true)) {
        return false;
    }
    ApplyFocusedInstance(*Resource, Primitive, Node, Transform.GetLocation());
    return true;
}

bool UMythicHarvestFocusComponent::IsFocusedResourceNearAim(const FVector &Origin, const FVector &Direction) const {
    return CurrentFocus.bHasFocus && FocusedNodeId.IsValid() && FocusedResource.IsValid()
        && FVector::DotProduct((FocusedAnchorLocation - Origin).GetSafeNormal(), Direction) >= PrimaryHarvestAimDot;
}

void UMythicHarvestFocusComponent::PlayUnavailablePrimaryFeedback() {
    if (CurrentFocus.IsUnavailable() && PromptWidget && GetDisplayedHarvestNode().IsValid()) {
        PromptWidget->TryPlayUnavailableFeedback();
    }
}

bool UMythicHarvestFocusComponent::TryAutoEquipForPrimaryPress(bool bExplicitAim) {
    if ((!bExplicitAim && bHarvestInteractionPromptSuppressed) || PendingHarvestEquip.IsSet()
        || CurrentFocus.Availability != EMythicHarvestFocusAvailability::EquipRequired
        || !IsFocusedTargetReachable()) {
        return false;
    }

    AMythicPlayerController *Controller = OwnerController.Get();
    UMythicInventoryComponent *SourceInventory = SelectedToolInventory.Get();
    UMythicItemInstance *Item = SourceInventory ? SourceInventory->GetItem(SelectedToolSlotIndex) : nullptr;
    if (!Controller || !Item || !SelectedToolItemGuid.IsValid()
        || Item->GetItemInstanceGuid() != SelectedToolItemGuid
        || !SourceInventory->CanPlayerTakeFromSlot(SelectedToolSlotIndex)) {
        return false;
    }
    const int32 EquipmentSlot = FindToolEquipmentSlot(*SourceInventory, Item);
    if (EquipmentSlot == INDEX_NONE) {
        return false;
    }

    FMythicPendingHarvestEquip &Pending = PendingHarvestEquip.Emplace();
    Pending.NodeId = FocusedNodeId;
    Pending.ToolItemGuid = SelectedToolItemGuid;
    Pending.ExpiryTime = GetWorld()->GetTimeSeconds() + HarvestEquipTimeoutSeconds;
    Pending.bExplicitAim = bExplicitAim;
    const int64 RequestId = Controller->SubmitInventoryMoveBySlots(
        SourceInventory, SelectedToolSlotIndex, SourceInventory, EquipmentSlot);
    if (RequestId <= 0) {
        CancelAutoEquipHarvest();
        return false;
    }
    else if (PendingHarvestEquip.IsSet()) {
        PendingHarvestEquip->InventoryRequestId = RequestId;
    }
    return true;
}

FGuid UMythicHarvestFocusComponent::TakeAutoEquippedHarvestTool() {
    if (!PendingHarvestEquip.IsSet()) {
        return {};
    }
    AMythicPlayerController *Controller = OwnerController.Get();
    FMythicPendingHarvestEquip &Pending = PendingHarvestEquip.GetValue();
    if (!Controller || Controller->IsGameplayAbilityInputBlocked()
        || GetWorld()->GetTimeSeconds() >= Pending.ExpiryTime
        || FocusedNodeId != Pending.NodeId || !IsFocusedTargetReachable()) {
        CancelAutoEquipHarvest();
        return {};
    }

    if (Pending.InventoryRequestId > 0) {
        FMythicInventoryActionReceipt Receipt;
        if (!Controller->ConsumeReceivedInventoryActionReceipt(Pending.InventoryRequestId, Receipt)) {
            return {};
        }
        if (!Receipt.WasSuccessful()) {
            CancelAutoEquipHarvest();
            return {};
        }
        Pending.InventoryRequestId = 0;
    }

    // The move receipt can arrive before the equipment slot.
    const FGuid Tool = Pending.ToolItemGuid;
    if (!CurrentFocus.bCanHarvest || SelectedToolItemGuid != Tool
        || !MythicWeaponAction::EquippedAttack(IInventoryProviderInterface::FindEquipment(Controller), false, Tool)) return {};
    CancelAutoEquipHarvest();
    return Tool;
}

void UMythicHarvestFocusComponent::CancelAutoEquipHarvest() {
    PendingHarvestEquip.Reset();
}

void UMythicHarvestFocusComponent::ClearFocus() {
    FocusedResource.Reset();
    FocusedPrimitiveInstanceId = FPrimitiveInstanceId();
    FocusedNodeId = FMythicHarvestNodeId();
    FocusedAnchorLocation = FVector::ZeroVector;
    SelectedToolInventory.Reset();
    SelectedToolSlotIndex = INDEX_NONE;
    SelectedToolItemGuid = FGuid();
    CancelAutoEquipHarvest();

    const FMythicHarvestFocusPresentation ClearedPresentation;
    if (!PresentationsEqual(CurrentFocus, ClearedPresentation)) {
        CurrentFocus = ClearedPresentation;
        UpdatePromptPresentation();
        OnFocusChanged.Broadcast(CurrentFocus);
    }
}

FMythicHarvestNodeId UMythicHarvestFocusComponent::GetDisplayedHarvestNode() const {
    return CurrentFocus.bHasFocus && PromptWidgetComponent && PromptWidgetComponent->IsVisible()
        && PromptWidget && PromptWidget->IsVisible() ? DisplayedPromptNodeId : FMythicHarvestNodeId();
}

bool UMythicHarvestFocusComponent::GetHarvestInteractionPromptCandidate(FVector &OutWorldAnchor) const {
    if (!bHarvestPromptsAllowed || !CurrentFocus.bHasFocus || CurrentFocus.PromptText.IsEmptyOrWhitespace()
        || !FocusedResource.IsValid() || !FocusedNodeId.IsValid()) {
        return false;
    }
    const UMythicLootSettings *Settings = GetDefault<UMythicLootSettings>();
    if (!Settings->PromptWidgetClass.IsValid()) {
        return false;
    }
    OutWorldAnchor = CurrentFocus.AnchorLocation + FVector(0.0, 0.0, Settings->PromptAnchorLiftCentimeters);
    return IsFiniteVector(OutWorldAnchor);
}

void UMythicHarvestFocusComponent::SetHarvestInteractionPromptSuppressed(const bool bSuppressed) {
    if (bHarvestInteractionPromptSuppressed == bSuppressed) {
        return;
    }
    bHarvestInteractionPromptSuppressed = bSuppressed;
    if (bSuppressed && PendingHarvestEquip.IsSet() && !PendingHarvestEquip->bExplicitAim) {
        CancelAutoEquipHarvest();
    }
    UpdatePromptPresentation();
}

void UMythicHarvestFocusComponent::UpdatePromptPresentation() {
    FVector WorldAnchor;
    if (bHarvestInteractionPromptSuppressed || !GetHarvestInteractionPromptCandidate(WorldAnchor)) {
        // Primary stops targeting this node immediately. Only the ink remains until the fade ends.
        DisplayedPromptNodeId = {};
        if (PromptWidget && PromptWidgetComponent) {
            UWidgetComponent *Layer = PromptWidgetComponent;
            PromptWidget->Retire(FSimpleDelegate::CreateWeakLambda(Layer, [Layer] { Layer->SetVisibility(false); }));
        }
        return;
    }

    AMythicPlayerController *Controller = OwnerController.Get();
    // UWidgetComponent refuses to join the screen layer while its owner IsHidden, and a PlayerController is hidden by
    // construction, so a prompt parented to the controller is built correctly and then never drawn.
    APawn *PromptOwner = Controller ? Controller->GetPawn() : nullptr;
    UWorld *World = PromptOwner ? PromptOwner->GetWorld() : nullptr;
    if (!World || !World->IsGameWorld()) {
        return;
    }

    if (PromptWidgetComponent && PromptWidgetComponent->GetOwner() != PromptOwner) {
        PromptWidgetComponent->DestroyComponent();
        PromptWidgetComponent = nullptr;
        PromptWidget = nullptr;
        DisplayedPromptNodeId = {};
    }

    const auto *Settings = GetDefault<UMythicLootSettings>();
    if (!PromptWidgetComponent) {
        UClass *WidgetClass = Settings->PromptWidgetClass.Get();
        if (!WidgetClass) return;
        PromptWidget = CreateWidget<UMythicHarvestPromptWidget>(Controller, WidgetClass);
        if (!PromptWidget) {
            return;
        }
        PromptWidget->SetRenderOpacity(0.f);
        PromptWidgetComponent = NewObject<UWidgetComponent>(PromptOwner);
        PromptWidgetComponent->SetWidgetSpace(EWidgetSpace::Screen);
        PromptWidgetComponent->SetOwnerPlayer(Controller->GetLocalPlayer());
        // Screen-space prompts take their size from the component, not the widget's own layout.
        PromptWidgetComponent->SetDrawAtDesiredSize(false);
        PromptWidgetComponent->SetDrawSize(Settings->PromptDrawSize);
        PromptWidgetComponent->SetUsingAbsoluteLocation(true);
        PromptWidgetComponent->SetUsingAbsoluteRotation(true);
        PromptWidgetComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        PromptWidgetComponent->SetWidget(PromptWidget);
        PromptWidgetComponent->SetupAttachment(PromptOwner->GetRootComponent());
        PromptWidgetComponent->RegisterComponentWithWorld(World);
    }

    PromptWidgetComponent->SetWorldLocation(WorldAnchor);
    PromptWidget->SetFocusPresentation(CurrentFocus);
    DisplayedPromptNodeId = FocusedNodeId;
    PromptWidgetComponent->SetVisibility(true);
}
