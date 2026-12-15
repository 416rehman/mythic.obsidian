#include "GameModes/MythicCheatManager.h"

#include "Engine/StreamableManager.h"
#include "GameFramework/Pawn.h"
#include "Itemization/Inventory/Fragments/Passive/PlaceableFragment.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Mythic.h"
#include "Player/MythicPlayerController.h"
#include "System/MythicAssetManager.h"
#include "UObject/StrongObjectPtr.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"

void UMythicCheatManager::MythSpawnStructure(const FString &ItemId) {
    const FString Name = ItemId.TrimStartAndEnd();
    if (Name.IsEmpty() || Name.Equals(TEXT("help"), ESearchCase::IgnoreCase)) {
        UE_LOG(Myth, Display, TEXT(">>> MythSpawnStructure <ItemId>. Aim at a valid surface within reach."));
        return;
    }

    auto *Controller = Cast<AMythicPlayerController>(GetOuterAPlayerController());
    APawn *Pawn = Controller ? Controller->GetPawn() : nullptr;
    if (!Controller || !Controller->HasAuthority() || !IsValid(Pawn)) {
        UE_LOG(Myth, Warning, TEXT(">>> MythSpawnStructure needs a possessed player on the host or in standalone"));
        return;
    }

    UMythicAssetManager &Assets = UMythicAssetManager::Get();
    const FSoftObjectPath DefinitionPath = Assets.GetPrimaryAssetPath(FPrimaryAssetId(UMythicAssetManager::ItemDefinitionType, FName(*Name)));
    if (DefinitionPath.IsNull()) {
        UE_LOG(Myth, Warning, TEXT(">>> No registered item named '%s'. Use MythListItems."), *Name);
        return;
    }

    FVector AimOrigin;
    FRotator AimRotation;
    Pawn->GetActorEyesViewPoint(AimOrigin, AimRotation);
    auto OnDefinitionReady = [ControllerRef = TWeakObjectPtr<AMythicPlayerController>(Controller), PawnRef = TWeakObjectPtr<APawn>(Pawn),
                              DefinitionPath, AimOrigin, AimDirection = AimRotation.Vector(), Name]() {
        if (!ControllerRef.IsValid() || !ControllerRef->HasAuthority() || !PawnRef.IsValid()
            || ControllerRef->GetPawn() != PawnRef.Get()) {
            return;
        }

        auto *Definition = Cast<UItemDefinition>(DefinitionPath.ResolveObject());
        const auto *Placeable = Definition ? UItemDefinition::GetFragment<UPlaceableFragment>(Definition) : nullptr;
        if (!Placeable || !Placeable->HasDeployment()) {
            UE_LOG(Myth, Warning, TEXT(">>> Item '%s' does not define a placeable structure"), *Name);
            return;
        }

        const FSoftObjectPath ClassPath = Placeable->DeployedActorClass.ToSoftObjectPath();
        auto Spawn = [ControllerRef, PawnRef, AimOrigin, AimDirection, Name, ClassPath,
                      DefinitionRef = TStrongObjectPtr<UItemDefinition>(Definition)]() {
            AMythicPlayerController *Owner = ControllerRef.Get();
            APawn *Placer = PawnRef.Get();
            if (!Owner || !Owner->HasAuthority() || !Placer || Owner->GetPawn() != Placer) {
                return;
            }

            auto *DeployedClass = Cast<UClass>(ClassPath.ResolveObject());
            if (!DeployedClass && !ClassPath.IsNull()) {
                UE_LOG(Myth, Warning, TEXT(">>> Could not load the deployed actor for '%s'"), *Name);
                return;
            }

            const auto *Fragment = UItemDefinition::GetFragment<UPlaceableFragment>(DefinitionRef.Get());
            if (!Fragment) {
                return;
            }
            FTransform Transform;
            const EPlaceablePlacementResult Result = MythicPlacement::FindDeployablePlacement(
                *Fragment, *Placer, AimOrigin, AimDirection, Transform);
            if (Result != EPlaceablePlacementResult::Valid) {
                UE_LOG(Myth, Warning, TEXT(">>> Could not place '%s': %s"), *Name,
                    *UPlaceableFragment::DescribePlacement(Result).Reason.ToString());
                return;
            }

            if (Fragment->bLivestockPen) {
                if (Owner->DeployPen(Transform)) UE_LOG(Myth, Display, TEXT(">>> Placed %s at %s"), *Name, *Transform.GetLocation().ToCompactString());
                return;
            }
            if (const AActor *Deployed = Owner->SpawnDeployedPlaceable(DeployedClass, Transform)) {
                UE_LOG(Myth, Warning, TEXT(">>> Deployed %s at %s"), *Name, *Deployed->GetActorLocation().ToCompactString());
            }
        };

        if (Placeable->bLivestockPen || Placeable->DeployedActorClass.IsValid()) {
            Spawn();
        } else {
            UAssetManager::GetStreamableManager().RequestAsyncLoad(ClassPath, FStreamableDelegate::CreateLambda(MoveTemp(Spawn)));
        }
    };

    if (DefinitionPath.ResolveObject()) {
        OnDefinitionReady();
    } else {
        UAssetManager::GetStreamableManager().RequestAsyncLoad(DefinitionPath, FStreamableDelegate::CreateLambda(MoveTemp(OnDefinitionReady)));
    }
}
