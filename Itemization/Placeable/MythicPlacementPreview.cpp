#include "Itemization/Placeable/MythicPlacementPreview.h"

#include "CommonInputSubsystem.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Pawn.h"
#include "Input/MythicControlsComponent.h"
#include "Itemization/Inventory/Fragments/Passive/PlaceableFragment.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Player/MythicAbilityIntentComponent.h"
#include "Itemization/MythicLootSettings.h"
#include "Materials/MaterialInterface.h"
#include "Player/MythicPlayerController.h"
#include "UI/HUD/MythicHudNotice.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "World/Props/MythicPropLayout.h"
#include "World/Props/MythicPropSubsystem.h"

bool FMythicPlacementPreview::Begin(AMythicPlayerController& Player, UMythicInventoryComponent& From, int32 Slot) {
    APawn* Pawn = Player.GetPawn();
    auto* Item = From.GetItem(Slot);
    const auto* Definition = Item ? Item->GetItemDefinition() : nullptr;
    const auto* Kit = UPlaceableFragment::Find(Item);
    if (!Player.IsLocalController() || !Pawn || !Definition || !Kit || !Kit->HasDeployment()
        || !Item->GetItemInstanceGuid().IsValid() || !From.CanPlayerTakeFromSlot(Slot)) return false;
    Cancel();
    Inventory = &From;
    Index = Slot;
    Source = Item->GetItemInstanceGuid();
    Holder = Pawn;
    if (!Kit->bLivestockPen) {
        Pawn->GetWorld()->GetSubsystemChecked<UMythicPropSubsystem>()->Load(Definition->GetPrimaryAssetId().PrimaryAssetName, {});
    } else if (!Definition->WorldMesh.Get()) {
        MeshLoad = UAssetManager::GetStreamableManager().RequestAsyncLoad(Definition->WorldMesh.ToSoftObjectPath());
    }

    const auto* Input = UCommonInputSubsystem::Get(Player.GetLocalPlayer());
    const bool bGamepad = Input && Input->GetCurrentInputType() == ECommonInputType::Gamepad;
    FMythicHudNotice Hint;
    Hint.Kind = EMythicNoticeKind::Status;
    Hint.Text = Definition->Name;
    Hint.Detail = FText::Format(NSLOCTEXT("Placeable", "AimKit", "{0}  Place      {1}  Cancel"),
        Player.ControlsComponent->GetBindingLabel(EMythicControl::Primary, bGamepad),
        Player.ControlsComponent->GetBindingLabel(EMythicControl::Secondary, bGamepad));
    Player.RaiseHudNotice(Hint);
    Update(Player);
    return true;
}

void FMythicPlacementPreview::AddGhosts(APawn& Pawn, const UItemDefinition& Definition, const UPlaceableFragment& Kit) {
    const auto Add = [this, &Pawn](const UStaticMeshComponent* Look, const FTransform& Pose) {
        auto* Mesh = NewObject<UStaticMeshComponent>(&Pawn, UStaticMeshComponent::StaticClass(), NAME_None, RF_Transient,
            const_cast<UStaticMeshComponent*>(Look));
        Mesh->SetMobility(EComponentMobility::Movable);
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetCanEverAffectNavigation(false);
        Mesh->SetCastShadow(false);
        Mesh->SetOnlyOwnerSee(true);
        Mesh->SetVisibility(false);
        Mesh->RegisterComponent();
        Ghosts.Add({Mesh, Pose});
        return Mesh;
    };
    if (Kit.bLivestockPen) {
        if (auto* Fence = Definition.WorldMesh.Get()) Add(nullptr, FTransform::Identity)->SetStaticMesh(Fence);
        return;
    }
    const auto* Layout = Pawn.GetWorld()->GetSubsystemChecked<UMythicPropSubsystem>()->FindLayout(Definition.GetPrimaryAssetId().PrimaryAssetName);
    if (!Layout) return;
    for (const auto& Part : Layout->Meshes) Add(Part.Settings, Part.Pose);
}

void FMythicPlacementPreview::Update(AMythicPlayerController& Player, bool bConfirm) {
    APawn* Pawn = Player.GetPawn();
    auto* From = Inventory.Get();
    auto* Item = From ? From->GetItem(Index) : nullptr;
    const auto* Kit = Item && Item->GetItemInstanceGuid() == Source ? UPlaceableFragment::Find(Item) : nullptr;
    if (!Pawn || Pawn != Holder.Get() || !Kit || Item->GetStacks() <= 0) {
        Cancel();
        return;
    }
    if (Ghosts.IsEmpty()) AddGhosts(*Pawn, *Item->GetItemDefinition(), *Kit);
    FVector Eye;
    FRotator Aim;
    Pawn->GetActorEyesViewPoint(Eye, Aim);
    FVector Direction = Aim.Vector();
    FVector View, Ray;
    // Use the same reticle as abilities, but trace from the body so the camera cannot build through a wall.
    if (FApp::CanEverRender() && Player.AbilityIntentComponent && Player.AbilityIntentComponent->TryGetAimRay(View, Ray)) {
        const FVector End = View + Ray * (FVector::Distance(Eye, View) + Kit->MaxPlacementReach);
        FHitResult Hit;
        FCollisionQueryParams Query(SCENE_QUERY_STAT(MythicKitAim), false, Pawn);
        const bool bHit = Pawn->GetWorld()->LineTraceSingleByChannel(Hit, View, End, ECC_Visibility, Query);
        Direction = ((bHit ? Hit.ImpactPoint : End) - Eye).GetSafeNormal(UE_SMALL_NUMBER, Direction);
    }

    // A stationary reticle over a visible ghost needs no repeated support or volume tests. Confirm always rechecks.
    if (!bConfirm && bVisible && LastEye.Equals(Eye) && LastDirection.Equals(Direction)) return;
    LastEye = Eye;
    LastDirection = Direction;
    FTransform Pose;
    const auto Result = MythicPlacement::FindDeployablePlacement(*Kit, *Pawn, Eye, Direction, Pose);
    const bool bValid = Result == EPlaceablePlacementResult::Valid;
    auto* Blocked = GetDefault<UMythicLootSettings>()->BlockedPlacementMaterial.Get();
    bVisible = !Ghosts.IsEmpty() && (bValid || Blocked);
    for (const auto& Ghost : Ghosts) {
        auto* Mesh = Ghost.Mesh.Get();
        if (!Mesh) continue;
        Mesh->SetWorldTransform(Ghost.Pose * Pose);
        Mesh->SetOverlayMaterial(bValid ? nullptr : Blocked);
        Mesh->SetVisibility(bVisible);
    }
    if (bConfirm && bValid) {
        Player.ServerDeployPlaceable(From, Index, Source, Direction);
        Cancel();
    } else if (bConfirm) {
        FMythicHudNotice Notice;
        Notice.Kind = EMythicNoticeKind::Warning;
        Notice.Text = UPlaceableFragment::DescribePlacement(Result).Reason;
        Player.RaiseHudNotice(Notice);
    }
}

void FMythicPlacementPreview::Cancel() {
    for (const auto& Ghost : Ghosts) {
        if (auto* Mesh = Ghost.Mesh.Get()) Mesh->DestroyComponent();
    }
    *this = {};
}
