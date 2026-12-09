
#include "MythicCorpse.h"

#include "MythicCorpseConfig.h"
#include "MythicCorpseHazardSubsystem.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "Character/Appearance/MythicAppearanceCatalog.h"
#include "Character/Appearance/MythicAppearanceRenderer.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "Engine/SkeletalMesh.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Itemization/Inventory/Fragments/Passive/YieldQualityFragment.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Player/MythicPlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GAS/MythicTags_GAS.h"
#include "Player/Proficiency/ProficiencyDefinition.h"
#include "Settings/MythicDeveloperSettings.h"
#include "Subsystem/SaveSystem/Character/SavedInventory.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "TimerManager.h"
#include "Net/UnrealNetwork.h"
#include "UObject/ConstructorHelpers.h"

namespace {
constexpr float CollapseDuration = .3f;
constexpr float OccupiedDecayRetry = 2.f;
constexpr uint32 CorpseAgeMarker = 0x43525053;
constexpr int32 MaxHarvestYields = 8;
constexpr int32 MaxHarvestQuantity = 32;

FTransform BodyTilt(float Alpha) {
    return FTransform(FQuat(FVector::RightVector, FMath::DegreesToRadians(85.f) * Alpha));
}
}

AMythicCorpse::AMythicCorpse() {
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false;
    bReplicates = true;
    bReplicateUsingRegisteredSubObjectList = true;
    SetNetCullDistanceSquared(FMath::Square(6000.f));

    NetDormancy = DORM_DormantAll;

    SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
    SetRootComponent(SceneRoot);

    InteractionBounds = CreateDefaultSubobject<USphereComponent>(TEXT("InteractionBounds"));
    InteractionBounds->SetupAttachment(SceneRoot);
    InteractionBounds->InitSphereRadius(60.0f);
    InteractionBounds->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    InteractionBounds->SetCollisionObjectType(ECC_WorldDynamic);
    InteractionBounds->SetCollisionResponseToAllChannels(ECR_Ignore);
    InteractionBounds->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);

    CorpseMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("CorpseMesh"));
    CorpseMesh->SetupAttachment(SceneRoot);
    CorpseMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);

    ContainerInventory = CreateDefaultSubobject<UMythicInventoryComponent>(TEXT("ContainerInventory"));
    ContainerInventory->SetIsReplicated(false);
    static const ConstructorHelpers::FObjectFinder<UInventoryProfile> Profile(
        TEXT("/Game/Mythic/Itemization/Profiles/Storage/IP_Storage.IP_Storage"));
    ContainerInventory->InventoryProfile = Profile.Object;
}

void AMythicCorpse::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AMythicCorpse, DecompStage);
    DOREPLIFETIME(AMythicCorpse, DeathTime);
    DOREPLIFETIME(AMythicCorpse, SourceNameHash);
    DOREPLIFETIME(AMythicCorpse, Faction);
    DOREPLIFETIME(AMythicCorpse, RoleTag);
    DOREPLIFETIME(AMythicCorpse, SourceTier);
    DOREPLIFETIME(AMythicCorpse, bRaisable);
    DOREPLIFETIME(AMythicCorpse, bAlreadyRaised);
    DOREPLIFETIME(AMythicCorpse, SourceKind);
    DOREPLIFETIME(AMythicCorpse, bSkinnable);
    DOREPLIFETIME(AMythicCorpse, bSkinned);
    DOREPLIFETIME(AMythicCorpse, KillContext);
    DOREPLIFETIME(AMythicCorpse, BodyParts);
    DOREPLIFETIME(AMythicCorpse, bHasSearchableLoot);
    DOREPLIFETIME(AMythicCorpse, bHarvestReady);
}

void AMythicCorpse::BeginPlay() {
    Super::BeginPlay();
    RegisterCorpseHazard();
}

void AMythicCorpse::EndPlay(const EEndPlayReason::Type EndPlayReason) {
    if (UWorld *W = GetWorld()) {
        W->GetTimerManager().ClearTimer(DecayTimerHandle);
        W->GetTimerManager().ClearTimer(OpenerSweepHandle);
    }
    UnregisterCorpseHazard();
    Openers.Empty();
    Super::EndPlay(EndPlayReason);
}


void AMythicCorpse::RegisterCorpseHazard() {
    if (bHazardRegistered || !HasAuthority()) {
        return;
    }
    if (const UWorld *W = GetWorld()) {
        if (UMythicCorpseHazardSubsystem *Hazard = W->GetSubsystem<UMythicCorpseHazardSubsystem>()) {
            Hazard->RegisterCorpse(this);
            bHazardRegistered = true;
        }
    }
}

void AMythicCorpse::UnregisterCorpseHazard() {
    if (!bHazardRegistered) {
        return;
    }
    if (const UWorld *W = GetWorld()) {
        if (UMythicCorpseHazardSubsystem *Hazard = W->GetSubsystem<UMythicCorpseHazardSubsystem>()) {
            Hazard->UnregisterCorpse(this);
        }
    }
    bHazardRegistered = false;
}

void AMythicCorpse::MuteHazardSignals() {
    bHazardSignalsMuted = true;
}

AController *AMythicCorpse::ResolveController(AActor *Interactor) {
    if (AController *C = Cast<AController>(Interactor)) {
        return C;
    }
    if (const APawn *P = Cast<APawn>(Interactor)) {
        return P->GetController();
    }
    return nullptr;
}


void AMythicCorpse::ResolveEffectiveConfig() {
    const float BaseLifetime = Config ? Config->DecayLifetime : 300.0f;
    const float PerTier = Config ? Config->DecayLifetimePerTier : 120.0f;
    EffectiveThresholds = Config ? Config->StageThresholds : TArray<float>({60.0f, 150.0f, 240.0f});
    EffectiveMaxRaisableStage = Config ? Config->MaxRaisableStage : EMythicDecompStage::Decayed;
    bRaisable = Config ? Config->bRaisable : true;
    EffectiveDecayLifetime = FMythicCorpseRules::DecayLifetimeForTier(SourceTier, BaseLifetime, PerTier);
}

float AMythicCorpse::GetAgeSeconds() const {
    const UWorld *W = GetWorld();
    const float Now = W ? W->GetTimeSeconds() : 0.0f;
    return FMath::Max(0.0f, Now - DeathTime);
}

void AMythicCorpse::ServerInitializeFromDeath(const FMythicCorpseIdentity &Identity, int32 Tier, const FTransform &DeathTransform,
                                              UMythicInventoryComponent *ContentsToAbsorb) {
    if (!HasAuthority()) {
        return;
    }
    SetActorTransform(DeathTransform);

    SourceNameHash = Identity.SourceNameHash;
    SourceEntityId = Identity.SourceEntityId;
    DeathIncidentId = Identity.DeathIncidentId;
    Faction = Identity.Faction;
    RoleTag = Identity.RoleTag;
    SourceKind = Identity.SourceKind;
    SourceTier = (Tier != 0) ? Tier : Identity.SourceTier;
    KillContext = Identity.KillContext;

    ResolveEffectiveConfig();

    bSkinnable = SourceKind.MatchesTag(AI_KIND_CREATURE);
    bSkinned = false;

    bAlreadyRaised = false;
    SetDecompStage(EMythicDecompStage::Fresh);
    if (const UWorld *W = GetWorld()) {
        DeathTime = W->GetTimeSeconds();
    }

    if (ContentsToAbsorb && ContainerInventory) {
        ContentsToAbsorb->TransferAllTakeableItemsToInventory(
            ContainerInventory, FGameplayTag());
    }

    bDecayStarted = false;
    AdvanceDecay();
    bDecayStarted = true;

    RegisterCorpseHazard();

    FlushNetDormancy();
}

bool AMythicCorpse::ServerCaptureBody(const AMythicNPCCharacter &Source) {
    if (!HasAuthority() || !GetWorld() || !Source.GetMesh()) {
        return false;
    }

    const UMythicAppearanceRenderer *Renderer = Source.FindComponentByClass<UMythicAppearanceRenderer>();
    const UMythicAppearanceCatalog *Catalog = Renderer ? UMythicAppearanceCatalog::Get() : nullptr;
    TArray<FMythicCorpseBodyPart> Captured;
    if (Catalog && !Renderer->GetPublicState().Parts.IsEmpty()) {
        const FMythicAppearancePublicState &Appearance = Renderer->GetPublicState();
        for (const FMythicAppearancePartState &Part : Appearance.Parts) {
            const FMythicAppearancePart *Definition = Catalog->FindPart(Part.Part);
            USkeletalMesh *Mesh = Definition ? Definition->Mesh.Get() : nullptr;
            if (!Mesh) {
                return false;
            }
            FMythicCorpseBodyPart &Row = Captured.AddDefaulted_GetRef();
            Row.Mesh = Mesh;
            Row.AppearancePart = Part.Part;
            Row.Colors = Part.Colors;
            const FTransform MeshWorld = Definition->Socket.IsNone() ? Source.GetMesh()->GetComponentTransform()
                : Source.GetMesh()->GetSocketTransform(Definition->Socket);
            Row.RelativeTransform = MeshWorld.GetRelativeTransform(GetActorTransform());
        }
    } else {
        TArray<USkeletalMeshComponent *> Meshes;
        Source.GetBodyMeshes(Meshes);
        for (const USkeletalMeshComponent *Mesh : Meshes) {
            if (Mesh && Mesh->GetSkeletalMeshAsset()) {
                FMythicCorpseBodyPart &Row = Captured.AddDefaulted_GetRef();
                Row.Mesh = Mesh->GetSkeletalMeshAsset();
                Row.RelativeTransform = Mesh->GetComponentTransform().GetRelativeTransform(GetActorTransform());
            }
        }
    }
    if (Captured.IsEmpty() || Captured.Num() > MythicAppearanceLimits::Parts) {
        return false;
    }

    FHitResult Floor;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(MythicCorpseGround), false, &Source);
    Query.AddIgnoredActor(this);
    const FVector Origin = GetActorLocation();
    if (GetWorld()->LineTraceSingleByObjectType(Floor, Origin + FVector::UpVector * 40.f,
            Origin - FVector::UpVector * 500.f, FCollisionObjectQueryParams(ECC_WorldStatic), Query)) {
        FBox Bounds(ForceInit);
        for (const FMythicCorpseBodyPart &Part : Captured) {
            Bounds += Part.Mesh->GetBounds().GetBox().TransformBy(Part.RelativeTransform * BodyTilt(1.f));
        }
        AddActorWorldOffset(FVector::UpVector * (Floor.ImpactPoint.Z + 4.f - (Origin.Z + Bounds.Min.Z)));
    }

    BodyParts = MoveTemp(Captured);
    OnRep_BodyParts();
    FlushNetDormancy();
    ForceNetUpdate();
    return true;
}

void AMythicCorpse::OnRep_BodyParts() {
    if (GetNetMode() == NM_DedicatedServer || !GetWorld()
        || BodyParts.ContainsByPredicate([](const FMythicCorpseBodyPart &Part) { return !IsValid(Part.Mesh); })) {
        return;
    }
    for (USkeletalMeshComponent *Mesh : BodyMeshes) {
        Mesh->DestroyComponent();
    }
    BodyMeshes.Reset();
    const UMythicAppearanceCatalog *Catalog = UMythicAppearanceCatalog::Get();
    for (const FMythicCorpseBodyPart &Part : BodyParts) {
        USkeletalMeshComponent *Mesh = NewObject<USkeletalMeshComponent>(this);
        Mesh->SetupAttachment(SceneRoot);
        Mesh->SetSkeletalMeshAsset(Part.Mesh);
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetGenerateOverlapEvents(false);
        Mesh->SetCanEverAffectNavigation(false);
        Mesh->RegisterComponent();
        Mesh->SetComponentTickEnabled(false);
        if (const FMythicAppearancePart *Definition = Catalog ? Catalog->FindPart(Part.AppearancePart) : nullptr) {
            for (const FMythicAppearanceMaterial &Material : Definition->Materials) {
                const int32 Slot = Mesh->GetMaterialIndex(Material.Slot);
                if (Slot == INDEX_NONE) {
                    continue;
                }
                if (UMaterialInterface *Base = Material.Material.Get()) {
                    Mesh->SetMaterial(Slot, Base);
                }
                const FMythicAppearanceColor *Color = Part.Colors.FindByPredicate([&Material](const FMythicAppearanceColor &Entry) {
                    return Entry.Channel == Material.Channel;
                });
                const FMythicAppearancePalette *Palette = Color ? Catalog->FindPalette(Color->Palette, Material.PaletteDomain) : nullptr;
                if (UMaterialInstanceDynamic *MID = Palette ? Mesh->CreateDynamicMaterialInstance(Slot) : nullptr) {
                    for (const FMythicAppearanceScalar &Param : Palette->Scalars) {
                        MID->SetScalarParameterValue(Param.Parameter, Param.Value);
                    }
                    for (const FMythicAppearanceVector &Param : Palette->Vectors) {
                        MID->SetVectorParameterValue(Param.Parameter, Param.Value);
                    }
                }
            }
        }
        BodyMeshes.Add(Mesh);
    }

    const AGameStateBase *GameState = GetWorld()->GetGameState();
    const float ServerTime = GameState ? GameState->GetServerWorldTimeSeconds() : GetWorld()->GetTimeSeconds();
    CollapseElapsed = FMath::Max(0.f, ServerTime - DeathTime);
    SetActorTickEnabled(!BodyMeshes.IsEmpty() && CollapseElapsed < CollapseDuration);
    Tick(0.f);
}

void AMythicCorpse::Tick(float DeltaSeconds) {
    Super::Tick(DeltaSeconds);
    CollapseElapsed += DeltaSeconds;
    const FTransform Tilt = BodyTilt(FMath::Clamp(CollapseElapsed / CollapseDuration, 0.f, 1.f));
    for (int32 Index = 0; Index < BodyMeshes.Num(); ++Index) {
        BodyMeshes[Index]->SetRelativeTransform(BodyParts[Index].RelativeTransform * Tilt);
    }
    if (CollapseElapsed >= CollapseDuration) {
        SetActorTickEnabled(false);
    }
}

void AMythicCorpse::AdvanceDecay() {
    if (!HasAuthority()) {
        return;
    }
    UWorld *W = GetWorld();
    if (!W) {
        return;
    }

    const float Age = GetAgeSeconds();
    if (Age >= EffectiveDecayLifetime) {
        if (Server_HasOpeners() || Server_IsChannelLocked()) {
            W->GetTimerManager().SetTimer(DecayTimerHandle, this, &AMythicCorpse::AdvanceDecay, OccupiedDecayRetry, false);
            return;
        }
        Destroy();
        return;
    }

    const EMythicDecompStage AgeStage = FMythicCorpseRules::StageForAge(Age, EffectiveThresholds);
    if (static_cast<uint8>(AgeStage) > static_cast<uint8>(DecompStage)) {
        SetDecompStage(AgeStage);
    }

    float NextEventTime = EffectiveDecayLifetime;
    for (const float T : EffectiveThresholds) {
        if (T > Age) {
            NextEventTime = FMath::Min(NextEventTime, T);
            break;
        }
    }
    const float Delay = FMath::Max(0.05f, NextEventTime - Age);
    W->GetTimerManager().SetTimer(DecayTimerHandle, this, &AMythicCorpse::AdvanceDecay, Delay,false);
}

void AMythicCorpse::SetDecompStage(EMythicDecompStage NewStage) {
    if (DecompStage == NewStage) {
        return;
    }
    DecompStage = NewStage;
    OnDecompStageChanged(DecompStage);
    FlushNetDormancy();
}

void AMythicCorpse::OnRep_DecompStage() {
    OnDecompStageChanged(DecompStage);
}

bool AMythicCorpse::CanBeRaised() const {
    const EMythicDecompStage MaxStage = Config ? Config->MaxRaisableStage : EMythicDecompStage::Decayed;
    const bool bConfigAllows = Config ? Config->bRaisable : true;
    return bConfigAllows && bRaisable && FMythicCorpseRules::IsRaisable(DecompStage, MaxStage, bAlreadyRaised);
}

void AMythicCorpse::ServerMarkRaised() {
    if (!HasAuthority()) {
        return;
    }
    bAlreadyRaised = true;
    MuteHazardSignals();
    FlushNetDormancy();
}

void AMythicCorpse::ServerBurnCorpse() {
    if (!HasAuthority()) {
        return;
    }
    UnregisterCorpseHazard();
    Destroy();
}

void AMythicCorpse::ServerNotifyLooted() {
    if (!HasAuthority()) {
        return;
    }
    MuteHazardSignals();
    FlushNetDormancy();
}

void AMythicCorpse::ServerMarkSkinned() {
    if (!HasAuthority()) {
        return;
    }
    bSkinned = true;
    bHarvestReady = false;
    FlushNetDormancy();
}


TArray<UMythicInventoryComponent *> AMythicCorpse::GetAllInventoryComponents() const {
    return {ContainerInventory};
}

UAbilitySystemComponent *AMythicCorpse::GetSchematicsASC() const {
    return nullptr;
}


void AMythicCorpse::OnPrimaryInteract_Implementation(AActor *Interactor) {
    AMythicPlayerController *PC = Cast<AMythicPlayerController>(ResolveController(Interactor));
    if (!PC || (!bHasSearchableLoot && !bHarvestReady) || !IsActorInRange(PC->GetPawn())) {
        return;
    }

    if (HasAuthority()) {
        if (!PC->LineOfSightTo(this)) {
            return;
        }
        if (!bHasSearchableLoot && !ServerHarvest(*PC)) {
            return;
        }
        Server_AddOpener(PC);
        ServerSendLoot(*PC, true);
    } else {
        PC->ServerInteractPrimary(this);
    }
}

void AMythicCorpse::OnSecondaryInteract_Implementation(AActor *Interactor) {
}

USceneComponent *AMythicCorpse::GetWidgetAttachmentComponent_Implementation() const {
    return SceneRoot;
}

bool AMythicCorpse::GetInteractionData_Implementation(AActor *Interactor, FMythicInteractionData &OutInteractionData) const {
    const AController *Controller = ResolveController(Interactor);
    const bool bBodyVisible = (HasAuthority() ? !BodyParts.IsEmpty() : !BodyMeshes.IsEmpty())
        || IsValid(CorpseMesh->GetStaticMesh());
    if ((!bHasSearchableLoot && !bHarvestReady) || !bBodyVisible || !Controller || !IsActorInRange(Controller->GetPawn())) {
        return false;
    }
    OutInteractionData.PrimaryAction = bHasSearchableLoot ? InteractionAction : SkinAction;
    return true;
}

void AMythicCorpse::ServerInitializeHarvest(TConstArrayView<FMythicCreatureHarvestYield> Yields) {
    if (!HasAuthority() || Yields.IsEmpty() || Yields.Num() > MaxHarvestYields) {
        return;
    }
    HarvestYields = TArray<FMythicCreatureHarvestYield>(Yields);
    PrepareHarvestDefinitions();
}

void AMythicCorpse::PrepareHarvestDefinitions() {
    if (!HasAuthority() || !bSkinnable || bSkinned || bHarvestReady || PendingHarvestDefinitions > 0
        || HarvestYields.IsEmpty() || HarvestYields.Num() > MaxHarvestYields
        || (Config && !Config->bLootable)) {
        return;
    }
    UGameInstance *GameInstance = GetGameInstance();
    UMythicItemFactorySubsystem *Factory = GameInstance ? GameInstance->GetSubsystem<UMythicItemFactorySubsystem>() : nullptr;
    if (!Factory) {
        return;
    }
    TSet<UItemDefinition *> Definitions;
    for (const FMythicCreatureHarvestYield &Yield : HarvestYields) {
        if (!Yield.Item || !Yield.Item->ItemType.IsValid() || Yield.Quantity <= 0 || Yield.Quantity > MaxHarvestQuantity
            || !UItemDefinition::GetFragment<UYieldQualityFragment>(Yield.Item)) {
            UE_LOG(Myth, Warning, TEXT("Corpse harvest definition needs a valid item, quantity, and yield quality fragment"));
            return;
        }
        Definitions.Add(Yield.Item);
    }
    PendingHarvestDefinitions = Definitions.Num();
    bHarvestDefinitionFailed = false;
    for (UItemDefinition *Definition : Definitions) {
        Factory->RequestItemDefinitionReadyAsync(Definition, FOnMythicItemDefinitionReady::CreateWeakLambda(this,
            [this](bool bReady) {
                bHarvestDefinitionFailed |= !bReady;
                if (--PendingHarvestDefinitions == 0 && !bHarvestDefinitionFailed && !bSkinned) {
                    bHarvestReady = true;
                    FlushNetDormancy();
                    ForceNetUpdate();
                }
            }));
    }
}

bool AMythicCorpse::ServerHarvest(AMythicPlayerController &Player) {
    if (!HasAuthority() || !bHarvestReady || bSkinned || !IsActorInRange(Player.GetPawn()) || !Player.LineOfSightTo(this)) {
        return false;
    }
    UGameInstance *GameInstance = GetGameInstance();
    UMythicItemFactorySubsystem *Factory = GameInstance ? GameInstance->GetSubsystem<UMythicItemFactorySubsystem>() : nullptr;
    const UMythicDeveloperSettings *Settings = GetDefault<UMythicDeveloperSettings>();
    AGameStateBase *ItemOwner = GetWorld() ? GetWorld()->GetGameState() : nullptr;
    if (!Factory || !Settings || !ItemOwner) {
        return false;
    }

    int32 HuntingLevel = 0;
    if (const UProficiencyComponent *Proficiency = Player.GetProficiencyComponent()) {
        const FGameplayTag Hunting = FGameplayTag::RequestGameplayTag(TEXT("Proficiency.Hunting"), false);
        for (const FProficiency &Track : Proficiency->Proficiencies) {
            if (Track.Definition && Track.Definition->TrackTag == Hunting) {
                Proficiency->TryGetLevelForDefinition(Track.Definition, HuntingLevel);
                break;
            }
        }
    }

    FRandomStream Stream(static_cast<int32>(GetTypeHash(DeathIncidentId)));
    const EMythicYieldQuality Quality = FMythicSkinningRules::ResolveQuality(KillContext, GetDecompStage(), HuntingLevel,
        Settings->YieldQuality, Settings->PeltQuality, Stream.FRand());
    TArray<UMythicItemInstance *> Staged;
    bool bFailed = false;
    for (const FMythicCreatureHarvestYield &Yield : HarvestYields) {
        int32 Remaining = FMath::Clamp(FMythicSkinningRules::ComputeYieldCount(Yield.Quantity, HuntingLevel, SourceTier), 1, MaxHarvestQuantity);
        while (Remaining > 0 && Staged.Num() < ContainerInventory->GetNumSlots()) {
            FMythicCreateItemRequest Request;
            Request.ItemDefinition = Yield.Item;
            Request.Quantity = FMath::Min(Remaining, FMath::Max(1, Yield.Item->StackSizeMax));
            Request.OwningActor = ItemOwner;
            Request.YieldQualityOverride = Quality;
            const FMythicCreateItemResult Result = Factory->CreateItemReady(Request);
            if (!Result.IsSuccess()) {
                break;
            }
            Remaining -= Result.Item->GetStacks();
            Staged.Add(Result.Item);
        }
        if (Remaining > 0) {
            bFailed = true;
            break;
        }
    }
    if (bFailed || !ContainerInventory->TryInsertItemsIntoEmptyCarriedSlots(Staged)) {
        for (UMythicItemInstance *Item : Staged) {
            Item->Destroy();
        }
        return false;
    }

    ServerMarkSkinned();
    ServerPublishLoot();
    return true;
}

void AMythicCorpse::ServerPublishLoot() {
    if (!HasAuthority()) {
        return;
    }
    bHasSearchableLoot = (!Config || Config->bLootable) && (!BodyParts.IsEmpty() || CorpseMesh->GetStaticMesh())
        && ContainerInventory->GetAllSlots().ContainsByPredicate([](const FMythicInventorySlotEntry &Slot) {
            return Slot.bCanPlayerTake && IsValid(Slot.SlottedItemInstance);
        });
    FlushNetDormancy();
    ForceNetUpdate();
}

void AMythicCorpse::ServerSendLoot(AMythicPlayerController &Player, bool bOpen, const FText &Status) const {
    if (!HasAuthority() || !Server_IsOpener(&Player) || !IsActorInRange(Player.GetPawn())) {
        return;
    }
    TArray<FMythicCorpseLootItem> Items;
    for (const FMythicInventorySlotEntry &Slot : ContainerInventory->GetAllSlots()) {
        const UMythicItemInstance *Item = Slot.SlottedItemInstance;
        const UItemDefinition *Definition = Item ? Item->GetItemDefinition() : nullptr;
        if (Slot.bCanPlayerTake && Definition) {
            FMythicCorpseLootItem &Row = Items.AddDefaulted_GetRef();
            Row.ItemId = Item->GetItemInstanceGuid();
            Row.Name = Definition->Name;
            Row.Slot = Item->GetSlot();
            Row.Quantity = Item->GetStacks();
        }
    }
    Player.ClientUpdateCorpseLoot(const_cast<AMythicCorpse *>(this), Items, Status, bOpen);
}

void AMythicCorpse::ServerRefreshLoot() {
    ServerPublishLoot();
    if (!bHasSearchableLoot) {
        ServerNotifyLooted();
    }
    for (const TWeakObjectPtr<AMythicPlayerController> &Opener : Openers) {
        if (AMythicPlayerController *Player = Opener.Get()) {
            ServerSendLoot(*Player, false);
        }
    }
}

void AMythicCorpse::OnFocused_Implementation(AActor *Interactor) {
}

void AMythicCorpse::OnUnfocused_Implementation(AActor *Interactor) {
}

bool AMythicCorpse::IsActorInRange(const AActor *Actor) const {
    if (ServerUseRangeSq <= 0.0f) {
        return true;
    }
    if (!Actor) {
        return false;
    }
    return FVector::DistSquared(Actor->GetActorLocation(), GetActorLocation()) <= ServerUseRangeSq;
}

void AMythicCorpse::Server_AddOpener(AMythicPlayerController *PC) {
    if (PC && HasAuthority()) {
        Openers.Add(PC);
        SetNetDormancy(DORM_Awake);
        if (UWorld *W = GetWorld()) {
            if (!W->GetTimerManager().IsTimerActive(OpenerSweepHandle)) {
                W->GetTimerManager().SetTimer(OpenerSweepHandle, this, &AMythicCorpse::Server_SweepOpeners,
                                              5.0f,true);
            }
        }
    }
}

bool AMythicCorpse::Server_IsOpener(const AMythicPlayerController *PC) const {
    return PC && Openers.Contains(const_cast<AMythicPlayerController *>(PC));
}

void AMythicCorpse::Server_BeginChannelLock() {
    if (!HasAuthority()) {
        return;
    }
    ++ActiveChannelRefs;
}

void AMythicCorpse::Server_EndChannelLock() {
    if (!HasAuthority()) {
        return;
    }
    ActiveChannelRefs = FMath::Max(0, ActiveChannelRefs - 1);
}

void AMythicCorpse::Server_RemoveOpener(AMythicPlayerController *PC) {
    if (PC) {
        Openers.Remove(PC);
    }
    for (auto It = Openers.CreateIterator(); It; ++It) {
        if (!It->IsValid()) {
            It.RemoveCurrent();
        }
    }
    if (HasAuthority() && Openers.Num() == 0) {
        if (UWorld *W = GetWorld()) {
            W->GetTimerManager().ClearTimer(OpenerSweepHandle);
        }
        if (NetDormancy != DORM_DormantAll) {
            SetNetDormancy(DORM_DormantAll);
            FlushNetDormancy();
        }
    }
}

void AMythicCorpse::Server_SweepOpeners() {
    if (!HasAuthority()) {
        return;
    }
    for (auto It = Openers.CreateIterator(); It; ++It) {
        const AMythicPlayerController *PC = It->Get();
        if (!PC || !IsActorInRange(PC->GetPawn())) {
            It.RemoveCurrent();
        }
    }
    if (Openers.Num() == 0) {
        if (UWorld *W = GetWorld()) {
            W->GetTimerManager().ClearTimer(OpenerSweepHandle);
        }
        if (NetDormancy != DORM_DormantAll) {
            SetNetDormancy(DORM_DormantAll);
            FlushNetDormancy();
        }
    }
}


void AMythicCorpse::SerializeCustomData(TArray<uint8> &OutCustomData) {
    if (!ContainerInventory) {
        return;
    }
    FSerializedInventoryData Data;
    if (!FSerializedInventoryData::Serialize(ContainerInventory, Data)) {
        UE_LOG(MythSaveLoad, Error, TEXT("Corpse inventory serialization failed"));
        OutCustomData.Reset();
        return;
    }

    FMemoryWriter MemWriter(OutCustomData);
    FObjectAndNameAsStringProxyArchive Ar(MemWriter, false);
    FSerializedInventoryData::StaticStruct()->SerializeItem(Ar, &Data, nullptr);
    uint32 Marker = CorpseAgeMarker;
    float Age = GetAgeSeconds();
    Ar << Marker;
    Ar << Age;
}

void AMythicCorpse::DeserializeCustomData(const TArray<uint8> &InCustomData) {
    TOptional<float> SavedAge;
    if (ContainerInventory && InCustomData.Num() > 0) {
        FMemoryReader MemReader(InCustomData);
        FObjectAndNameAsStringProxyArchive Ar(MemReader, false);

        FSerializedInventoryData Data;
        FSerializedInventoryData::StaticStruct()->SerializeItem(Ar, &Data, nullptr);

        if (Ar.IsError() || !FSerializedInventoryData::Deserialize(ContainerInventory, Data)) {
            UE_LOG(MythSaveLoad, Error, TEXT("Corpse inventory restore failed closed"));
        }
        if (!Ar.IsError() && MemReader.TotalSize() - MemReader.Tell() == sizeof(uint32) + sizeof(float)) {
            uint32 Marker = 0;
            float Age = 0.f;
            Ar << Marker;
            Ar << Age;
            if (Marker == CorpseAgeMarker && FMath::IsFinite(Age) && Age >= 0.f) {
                SavedAge = Age;
            }
        }
    }

    if (HasAuthority() && !bDecayStarted) {
        ResolveEffectiveConfig();
        if (const UWorld *W = GetWorld()) {
            const float Now = W->GetTimeSeconds();
            if (SavedAge.IsSet()) {
                DeathTime = Now - SavedAge.GetValue();
            } else if (DeathTime <= 0.0f || DeathTime > Now) {
                DeathTime = Now;
            }
        }
        AdvanceDecay();
        bDecayStarted = true;
    }
    OnRep_BodyParts();
    ServerPublishLoot();
    PrepareHarvestDefinitions();
    RegisterCorpseHazard();
}
