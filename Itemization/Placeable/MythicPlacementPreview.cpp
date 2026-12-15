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

bool FMythicPlacementPreview::Begin(AMythicPlayerController& Player, UMythicInventoryComponent& From, int32 Slot) {
    APawn* Pawn = Player.GetPawn();
    auto* Item = From.GetItem(Slot);
    const auto* Definition = Item ? Item->GetItemDefinition() : nullptr;
    const auto* Kit = Item ? Item->GetFragment<UPlaceableFragment>() : nullptr;
    if (!Player.IsLocalController() || !Pawn || !Definition || Definition->WorldMesh.IsNull() || !Kit || !Kit->HasDeployment()
        || !Item->GetItemInstanceGuid().IsValid() || !From.CanPlayerTakeFromSlot(Slot)) return false;
    Cancel();
    Inventory = &From;
    Index = Slot;
    Source = Item->GetItemInstanceGuid();

    auto* Mesh = NewObject<UStaticMeshComponent>(Pawn, NAME_None, RF_Transient);
    Ghost = Mesh;
    Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->SetCanEverAffectNavigation(false);
    Mesh->SetCastShadow(false);
    Mesh->SetOnlyOwnerSee(true);
    Mesh->SetVisibility(false);
    Mesh->RegisterComponent();
    const auto Visual = Definition->WorldMesh;
    if (auto* Ready = Visual.Get()) Mesh->SetStaticMesh(Ready);
    else UAssetManager::GetStreamableManager().RequestAsyncLoad(Visual.ToSoftObjectPath(),
        FStreamableDelegate::CreateWeakLambda(Mesh, [Mesh, Visual] { Mesh->SetStaticMesh(Visual.Get()); }));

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

void FMythicPlacementPreview::Update(AMythicPlayerController& Player, bool bConfirm) {
    APawn* Pawn = Player.GetPawn();
    auto* Mesh = Ghost.Get();
    auto* From = Inventory.Get();
    auto* Item = From ? From->GetItem(Index) : nullptr;
    const auto* Kit = Item && Item->GetItemInstanceGuid() == Source ? Item->GetFragment<UPlaceableFragment>() : nullptr;
    if (!Pawn || !Mesh || Mesh->GetOwner() != Pawn || !Kit || Item->GetStacks() <= 0) {
        Cancel();
        return;
    }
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

    // A stationary reticle over a loaded mesh needs no repeated support or volume tests. Confirm always rechecks.
    if (!bConfirm && Mesh->IsVisible() && LastEye.Equals(Eye) && LastDirection.Equals(Direction)) return;
    LastEye = Eye;
    LastDirection = Direction;
    FTransform Pose;
    const auto Result = MythicPlacement::FindDeployablePlacement(*Kit, *Pawn, Eye, Direction, Pose);
    const bool bValid = Result == EPlaceablePlacementResult::Valid;
    if (Mesh->GetStaticMesh()) {
        const auto* Settings = GetDefault<UMythicLootSettings>();
        auto* Blocked = Settings->BlockedPlacementMaterial.Get();
        Mesh->SetWorldTransform(Pose);
        if (bValid && Mesh->HasOverrideMaterials()) Mesh->EmptyOverrideMaterials();
        if (!bValid && Blocked && !Mesh->HasOverrideMaterials()) {
            for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot) Mesh->SetMaterial(Slot, Blocked);
        }
        Mesh->SetVisibility(bValid || Blocked);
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
    if (auto* Mesh = Ghost.Get()) Mesh->DestroyComponent();
    *this = {};
}
