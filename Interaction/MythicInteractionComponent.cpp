

#include "MythicInteractionComponent.h"
#include "CommonPlayerController.h"
#include "IMythicInteractable.h"
#include "Mythic.h"
#include "MythicInteractionFocusRules.h"
#include "TimerManager.h"
#include "Blueprint/UserWidget.h"
#include "Components/SceneComponent.h"
#include "Components/WidgetComponent.h"
#include "Engine/LocalPlayer.h"
#include "Engine/OverlapResult.h"
#include "GameFramework/Pawn.h"
#include "Input/MythicControlsSettings.h"
#include "Misc/App.h"
#include "Interaction/Attention/MythicEntityAttentionSubsystem.h"
#include "Interaction/ContextActions/MythicContextActionProvider.h"
#include "World/Entity/MythicEntityPresentationComponent.h"


UMythicInteractionComponent::UMythicInteractionComponent() {
    PrimaryComponentTick.bCanEverTick = false;
}

bool UMythicInteractionComponent::IsWithinInteractionRange(const APawn &Pawn, const AActor &Actor) {
    return Pawn.GetWorld() == Actor.GetWorld() && IsWithinInteractionRange(Pawn, Actor.GetActorLocation());
}

bool UMythicInteractionComponent::IsWithinInteractionRange(const APawn &Pawn, const FVector &Place, float Extent) {
    const AController *Controller = Pawn.GetController();
    const UMythicInteractionComponent *Interaction = Controller
        ? Controller->FindComponentByClass<UMythicInteractionComponent>() : nullptr;
    const float Range = (Interaction ? Interaction : GetDefault<UMythicInteractionComponent>())->InteractionRange;
    return FMath::IsFinite(Range) && Range > 0.0f && FVector::DistSquared(Pawn.GetActorLocation(), Place) <= FMath::Square(Range + Extent);
}

FVector UMythicInteractionComponent::ResolveActorPromptAnchor(const AActor &Actor, const USceneComponent &Attachment) {
    const FVector Location = Attachment.GetComponentLocation();
    if (&Attachment != Actor.GetRootComponent()) {
        return Location;
    }

    FVector BoundsCenter;
    FVector BoundsExtent;
    Actor.GetActorBounds(true, BoundsCenter, BoundsExtent);
    const double Lift = FMath::Clamp(BoundsCenter.Z + BoundsExtent.Z * 0.35 - Location.Z, 36.0, 145.0);
    return Location + FVector(0.0, 0.0, Lift);
}

void UMythicInteractionComponent::BeginPlay() {
    Super::BeginPlay();

    this->OwningController = Cast<ACommonPlayerController>(GetOwner());
    if (!this->OwningController) {
        UE_LOG(Myth, Error, TEXT("InteractionComponent should only be attached to a CommonPlayerController"));
        return;
    }

    if (!this->OwningController->IsLocalController()) {
        return;
    }

    if (FApp::CanEverRender() && OwningController->GetLocalPlayer() && InteractionPromptWidgetClass) {
        PromptPool.SetWorld(GetWorld());
        PromptPool.SetDefaultPlayerController(OwningController);
        InteractionPromptWidget = PromptPool.GetOrCreateInstance(InteractionPromptWidgetClass);
    }
    OwningController->OnPossessedPawnChanged.AddDynamic(this, &ThisClass::HandlePawnChanged);
    SetPromptOwner(OwningController->GetPawn());
    PauseInteractions(false);
}

void UMythicInteractionComponent::EndPlay(
    const EEndPlayReason::Type EndPlayReason) {
    PauseInteractions(true);
    if (OwningController) {
        OwningController->OnPossessedPawnChanged.RemoveDynamic(this, &ThisClass::HandlePawnChanged);
    }
    SetPromptOwner(nullptr);
    InteractionPromptWidget = nullptr;
    PromptPool.ResetPool();
    Super::EndPlay(EndPlayReason);
}

void UMythicInteractionComponent::HandlePawnChanged(APawn *, APawn *NewPawn) {
    SetPromptOwner(NewPawn);
}

void UMythicInteractionComponent::SetPromptOwner(APawn *Pawn) {
    if (CurrentFocusedActor || IsCurrentActorReadyForInteraction) {
        EndInteraction(CurrentFocusedActor);
        CurrentFocusedActor = nullptr;
    }
    if (IsValid(ActiveInteractionWidgetComponent)) {
        ActiveInteractionWidgetComponent->SetWidget(nullptr);
        ActiveInteractionWidgetComponent->DestroyComponent();
    }
    ActiveInteractionWidgetComponent = nullptr;
    if (!IsValid(Pawn) || !InteractionPromptWidget) return;

    // Screen widgets inherit owner visibility. Controllers are hidden and the focused object can disappear.
    UWidgetComponent *Prompt = NewObject<UWidgetComponent>(Pawn);
    Prompt->SetWidgetSpace(EWidgetSpace::Screen);
    Prompt->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Prompt->SetDrawAtDesiredSize(false);
    Prompt->SetDrawSize(GetDefault<UMythicControlsSettings>()->InteractionPromptSize);
    Prompt->SetOwnerPlayer(OwningController->GetLocalPlayer());
    Prompt->SetWidget(InteractionPromptWidget);
    Prompt->SetVisibility(false);
    Prompt->RegisterComponent();
    ActiveInteractionWidgetComponent = Prompt;
}

int32 UMythicInteractionComponent::SelectFocusedInteractable(TConstArrayView<FMythicInteractCandidate> Candidates, float MinDot) {
    float BestDot = -1.0f;
    int32 Best = INDEX_NONE;
    for (int32 i = 0; i < Candidates.Num(); ++i) {
        const FMythicInteractCandidate &C = Candidates[i];
        if (C.Dot < MinDot) {
            continue;
        }
        if (C.bInRange) {
            if (C.Dot > BestDot) {
                BestDot = C.Dot;
                Best = i;
            }
        }
        else if (Best == INDEX_NONE || C.Distance < Candidates[Best].Distance) {
            Best = i;
        }
    }
    return Best;
}

AActor *UMythicInteractionComponent::GetFocusedInteractable() const {
    const APawn *Pawn = OwningController && OwningController->IsLocalController()
        ? OwningController->GetPawn().Get() : nullptr;
    AActor *Actor = CurrentFocusedActor;
    return Pawn && IsValid(Actor) && Actor->Implements<UMythicInteractable>()
        && !Actor->Implements<UMythicContextActionProvider>() && IsWithinInteractionRange(*Pawn, *Actor)
        ? Actor : nullptr;
}

AActor *UMythicInteractionComponent::GetActorPromptCandidate(FVector &OutWorldAnchor) const {
    AActor *Actor = GetFocusedInteractable();
    if (!Actor || !bActorActionOffered || !InteractionPromptWidget || !InteractionPromptWidget->IsDisplaying(Actor)
        || !IsValid(ActiveInteractionWidgetComponent)) {
        return nullptr;
    }
    OutWorldAnchor = ActiveInteractionWidgetComponent->GetComponentLocation();
    return Actor;
}

void UMythicInteractionComponent::SetWorldInteractionPromptSelection(bool bAllowActor, AActor *ContextTarget) {
    if (bAllowActorPrompt != bAllowActor) {
        bAllowActorPrompt = bAllowActor;
        if (!bAllowActor) {
            CancelFocusedInteract();
        }
        RefreshActorPromptVisibility(bAllowActor ? GetFocusedInteractable() : nullptr);
    }
    SetActivePromptActor(bAllowActor ? GetDisplayedInteractable() : ContextTarget);
}

AActor *UMythicInteractionComponent::GetDisplayedInteractable() const {
    if (!IsValid(ActiveInteractionWidgetComponent) || !ActiveInteractionWidgetComponent->IsVisible() || !InteractionPromptWidget) {
        return nullptr;
    }
    AActor *Actor = GetFocusedInteractable();
    return InteractionPromptWidget->IsDisplaying(Actor) ? Actor : nullptr;
}

bool UMythicInteractionComponent::StartFocusedInteract() {
    CancelFocusedInteract();
    if (!bAllowActorPrompt) {
        return false;
    }
    AActor *Actor = GetFocusedInteractable();
    FMythicInteractionData Data;
    if (!Actor) {
        return false;
    }
    const bool bOffersData = IMythicInteractable::Execute_GetInteractionData(Actor, OwningController, Data);
    if (Actor != GetFocusedInteractable()) {
        return false;
    }
    UpdateActorPrompt(*Actor, bOffersData ? &Data : nullptr);
    if (!bOffersData || !Data.PrimaryAction.IsOffered()) {
        return false;
    }

    FocusedInteraction = {Actor, Data.PrimaryAction, Data.SecondaryAction};
    return true;
}

float UMythicInteractionComponent::GetFocusedInteractHoldDuration() const {
    if (FocusedInteraction.PrimaryAction.HoldDurationSeconds > 0.0f) {
        return FocusedInteraction.PrimaryAction.HoldDurationSeconds;
    }
    return FocusedInteraction.SecondaryAction.IsOffered()
        ? FocusedInteraction.SecondaryAction.HoldDurationSeconds : 0.0f;
}

bool UMythicInteractionComponent::AdvanceFocusedInteract(const float HeldSeconds) {
    AActor *Actor = FocusedInteraction.Actor.Get();
    if (!Actor || Actor != GetFocusedInteractable()) {
        CancelFocusedInteract();
        return false;
    }
    const float Duration = GetFocusedInteractHoldDuration();
    const bool bSecondary = FocusedInteraction.PrimaryAction.HoldDurationSeconds == 0.0f;
    const FMythicInteractionAction &HoldAction = bSecondary
        ? FocusedInteraction.SecondaryAction : FocusedInteraction.PrimaryAction;
    if (InteractionPromptWidget && Duration > 0.0f && HoldAction.IsAvailable()) {
        InteractionPromptWidget->SetHoldProgress(bSecondary, HeldSeconds / Duration);
    }
    return true;
}

void UMythicInteractionComponent::TriggerFocusedInteractTap() {
    ExecuteFocusedInteract(false);
}

void UMythicInteractionComponent::TriggerFocusedInteractHold() {
    AdvanceFocusedInteract(GetFocusedInteractHoldDuration());
    ExecuteFocusedInteract(true);
}

void UMythicInteractionComponent::CancelFocusedInteract() {
    if (InteractionPromptWidget && GetFocusedInteractHoldDuration() > 0.0f) {
        InteractionPromptWidget->SetHoldProgress(
            FocusedInteraction.PrimaryAction.HoldDurationSeconds == 0.0f, 0.0f);
    }
    FocusedInteraction = {};
}

void UMythicInteractionComponent::ExecuteFocusedInteract(const bool bHeld) {
    const FFocusedInteraction CapturedInteraction = FocusedInteraction;
    const float HoldDuration = GetFocusedInteractHoldDuration();
    CancelFocusedInteract();
    AActor *Actor = CapturedInteraction.Actor.Get();
    const bool bPrimaryRequiresHold = CapturedInteraction.PrimaryAction.HoldDurationSeconds > 0.0f;
    if (!Actor || Actor != GetFocusedInteractable() || (bHeld && HoldDuration <= 0.0f)
        || (!bHeld && bPrimaryRequiresHold)) {
        return;
    }

    const bool bSecondary = bHeld && !bPrimaryRequiresHold;
    FMythicInteractionData Data;
    const bool bOffersData = IMythicInteractable::Execute_GetInteractionData(Actor, OwningController, Data);
    if (Actor != GetFocusedInteractable()) {
        return;
    }
    UpdateActorPrompt(*Actor, bOffersData ? &Data : nullptr);
    if (!bOffersData) {
        return;
    }
    const FMythicInteractionAction &CapturedAction = bSecondary
        ? CapturedInteraction.SecondaryAction : CapturedInteraction.PrimaryAction;
    const FMythicInteractionAction &CurrentAction = bSecondary ? Data.SecondaryAction : Data.PrimaryAction;
    if (!CapturedAction.Label.EqualTo(CurrentAction.Label)
        || CapturedAction.HoldDurationSeconds != CurrentAction.HoldDurationSeconds
        || !CurrentAction.IsOffered()) {
        return;
    }
    if (!CurrentAction.IsAvailable()) {
        if (InteractionPromptWidget) {
            InteractionPromptWidget->NudgeUnavailableAction(bSecondary);
        }
        return;
    }
    if (!CapturedAction.IsAvailable()) {
        return;
    }

    if (bSecondary) {
        IMythicInteractable::Execute_OnSecondaryInteract(Actor, OwningController);
    } else {
        IMythicInteractable::Execute_OnPrimaryInteract(Actor, OwningController);
    }
}

void UMythicInteractionComponent::ScanForInteractableActors() {
    APawn *Pawn = OwningController ? OwningController->GetPawn().Get() : nullptr;
    UWorld *World = GetWorld();
    if (!Pawn || !World || !FMath::IsFinite(InteractionRange) || InteractionRange <= 0.0f) {
        PublishContextInteractionCandidate(nullptr);
        return;
    }
    const FVector PawnLocation = Pawn->GetActorLocation();
    const FVector PawnForward = Pawn->GetActorForwardVector();
    FVector EyeLocation;
    FRotator EyeRotation;
    OwningController->GetPlayerViewPoint(EyeLocation, EyeRotation);
    const FVector EyeForward = EyeRotation.Vector();

    TArray<FOverlapResult> Overlaps;
    FCollisionQueryParams QueryParams;
    QueryParams.AddIgnoredActor(OwningController);
    QueryParams.AddIgnoredActor(Pawn);
    World->OverlapMultiByChannel(Overlaps, PawnLocation, FQuat::Identity, ECC_Visibility,
                                 FCollisionShape::MakeSphere(InteractionRange), QueryParams);

    const auto HasClearView = [&](const AActor *Actor, const FVector &Anchor) {
        FCollisionQueryParams SightParams = QueryParams;
        SightParams.AddIgnoredActor(Actor);
        return !World->LineTraceTestByChannel(EyeLocation, Anchor, ECC_Visibility, SightParams);
    };

    TSet<AActor *> ConsideredActors;
    AActor *BestInteractableActor = nullptr;
    float BestInteractableScore = -1.0f;
    FMythicInteractionData BestInteractableData;
    for (const FOverlapResult &Overlap : Overlaps) {
        AActor *Actor = Overlap.GetActor();
        if (!IsValid(Actor) || ConsideredActors.Contains(Actor)) {
            continue;
        }
        ConsideredActors.Add(Actor);
        if (Actor->Implements<UMythicContextActionProvider>() || !Actor->Implements<UMythicInteractable>()
            || FVector::DotProduct(PawnForward, (Actor->GetActorLocation() - PawnLocation).GetSafeNormal()) < InteractionConeMinDot
            || !IsWithinInteractionRange(*Pawn, *Actor)) {
            continue;
        }
        const USceneComponent *Attachment = IMythicInteractable::Execute_GetWidgetAttachmentComponent(Actor);
        if (!IsValid(Actor) || !IsValid(Attachment)) {
            continue;
        }
        const FVector Anchor = ResolveActorPromptAnchor(*Actor, *Attachment);
        const float Score = MythicInteractionFocusRules::Score(Anchor, PawnLocation, PawnForward, EyeLocation, EyeForward, InteractionRange);
        const float Rank = Score + (Actor == CurrentFocusedActor ? MythicInteractionFocusRules::IncumbentBonus : 0.0f);
        FMythicInteractionData Data;
        if (Score >= 0.0f && Rank > BestInteractableScore && HasClearView(Actor, Anchor)
            && IMythicInteractable::Execute_GetInteractionData(Actor, OwningController, Data)
            && IsValid(Actor) && Data.PrimaryAction.IsOffered()) {
            BestInteractableScore = Rank;
            BestInteractableActor = Actor;
            BestInteractableData = MoveTemp(Data);
        }
    }

    if (CurrentFocusedActor && !IsValid(CurrentFocusedActor)) {
        EndInteraction(CurrentFocusedActor);
        CurrentFocusedActor = nullptr;
    }
    else if (!CurrentFocusedActor && IsCurrentActorReadyForInteraction) {
        EndStaleInteraction();
    }

    if (BestInteractableActor != CurrentFocusedActor) {
        OnFocusedActorChanged(BestInteractableActor, CurrentFocusedActor);
        CurrentFocusedActor = BestInteractableActor;
    } else if (CurrentFocusedActor && !IsCurrentActorReadyForInteraction) {
        InitializeInteraction(CurrentFocusedActor);
    } else if (CurrentFocusedActor && CurrentFocusedActor == GetFocusedInteractable()) {
        UpdateActorPrompt(*CurrentFocusedActor, &BestInteractableData);
    }
}

void UMythicInteractionComponent::UpdateActorPrompt(AActor &Actor, const FMythicInteractionData *Data) {
    bActorActionOffered = Data && Data->PrimaryAction.IsOffered();
    if (!InteractionPromptWidget || !IsValid(ActiveInteractionWidgetComponent)) {
        return;
    }
    if (Data) {
        InteractionPromptWidget->SetInteractionData(*Data, &Actor);
    } else {
        InteractionPromptWidget->Clear();
    }
    RefreshActorPromptVisibility(Data ? &Actor : nullptr);
}

void UMythicInteractionComponent::RefreshActorPromptVisibility(AActor *Actor) {
    if (!InteractionPromptWidget || !IsValid(ActiveInteractionWidgetComponent)) {
        return;
    }
    const bool bShowPrompt = bAllowActorPrompt && Actor && InteractionPromptWidget->IsDisplaying(Actor);
    if (bShowPrompt && !ActiveInteractionWidgetComponent->IsVisible()) {
        InteractionPromptWidget->BeginReveal();
    }
    ActiveInteractionWidgetComponent->SetVisibility(bShowPrompt);
    if (bAllowActorPrompt) {
        SetActivePromptActor(bShowPrompt ? Actor : nullptr);
    }
}

void UMythicInteractionComponent::PauseInteractions(bool bPause) {
    if (bPause) {
        if (UWorld *World = GetWorld()) {
            World->GetTimerManager().ClearTimer(InteractionScanTimerHandle);
        } else {
            InteractionScanTimerHandle.Invalidate();
        }
        if (CurrentFocusedActor) {
            OnFocusedActorChanged_Implementation(nullptr, CurrentFocusedActor);
            CurrentFocusedActor = nullptr;
        } else if (IsCurrentActorReadyForInteraction) {
            EndStaleInteraction();
        }
        PublishContextInteractionCandidate(nullptr);
        SetActivePromptActor(nullptr);
        return;
    }

    if (!this->InteractionScanTimerHandle.IsValid()) {
        GetWorld()->GetTimerManager().SetTimer(this->InteractionScanTimerHandle, this, &UMythicInteractionComponent::ScanForInteractableActors,
                                               InteractionScanRate, true);
    }
}

void UMythicInteractionComponent::InitializeInteraction(AActor *NewFocusedActor) {
    if (!IsValid(NewFocusedActor)) {
        return;
    }

    if (NewFocusedActor->Implements<UMythicContextActionProvider>()) {
        PublishContextInteractionCandidate(NewFocusedActor);
        return;
    }

    const APawn *Pawn = OwningController ? OwningController->GetPawn().Get() : nullptr;
    if (!Pawn || !IsWithinInteractionRange(*Pawn, *NewFocusedActor)) {
        return;
    }

    if (auto RootComp = IMythicInteractable::Execute_GetWidgetAttachmentComponent(NewFocusedActor)) {
        FMythicInteractionData InteractionData;
        this->IsCurrentActorReadyForInteraction = IMythicInteractable::Execute_GetInteractionData(NewFocusedActor, this->OwningController, InteractionData);

        if (!this->IsCurrentActorReadyForInteraction) {
            UE_LOG(Myth, Error, TEXT("Interaction Error: Actor %s's is not ready for interaction"), *NewFocusedActor->GetName());
            return;
        }

        if (IsValid(ActiveInteractionWidgetComponent)) {
            ActiveInteractionWidgetComponent->AttachToComponent(RootComp, FAttachmentTransformRules::KeepRelativeTransform);
            ActiveInteractionWidgetComponent->SetWorldLocation(ResolveActorPromptAnchor(*NewFocusedActor, *RootComp));
        }
        UpdateActorPrompt(*NewFocusedActor, &InteractionData);
    }
    else {
        UE_LOG(Myth, Error, TEXT("Interaction Error: Actor %s's GetWidgetAttachmentComponent() returned nullptr"), *NewFocusedActor->GetName());
    }
}

void UMythicInteractionComponent::EndInteraction(AActor *OldFocusedActor) {
    CancelFocusedInteract();

    if (IsValid(ActiveInteractionWidgetComponent)) {
        ActiveInteractionWidgetComponent->SetVisibility(false);
        ActiveInteractionWidgetComponent->DetachFromComponent(FDetachmentTransformRules::KeepWorldTransform);
    }

    if (ActivePromptActor.Get() == OldFocusedActor) {
        SetActivePromptActor(nullptr);
    }

    this->IsCurrentActorReadyForInteraction = false;
    bActorActionOffered = false;

    if (this->InteractionPromptWidget) {
        this->InteractionPromptWidget->Clear();
    }
}

void UMythicInteractionComponent::EndStaleInteraction() {
    EndInteraction(nullptr);
    if (bAllowActorPrompt) {
        SetActivePromptActor(nullptr);
    }
}

void UMythicInteractionComponent::PublishContextInteractionCandidate(AActor *Actor) {
    ContextInteractionCandidate = Actor;
    if (OwningController && OwningController->IsLocalController()) {
        if (ULocalPlayer *LocalPlayer = OwningController->GetLocalPlayer()) {
            if (UMythicEntityAttentionSubsystem *Attention =
                    LocalPlayer->GetSubsystem<UMythicEntityAttentionSubsystem>()) {
                const UMythicEntityPresentationComponent *Presentation = Actor
                    ? Actor->FindComponentByClass<UMythicEntityPresentationComponent>() : nullptr;
                Attention->SetInteractionTarget(Presentation ? Presentation->GetPresentationInstance()
                                                             : FMythicEntityPresentationInstance());
            }
        }
    }
}

void UMythicInteractionComponent::SetActivePromptActor(AActor *Actor) {
    AActor *OldActor = ActivePromptActor.Get();
    if (OldActor == Actor) {
        return;
    }
    ActivePromptActor = Actor;
    if (OldActor && OldActor->Implements<UMythicInteractable>()) {
        IMythicInteractable::Execute_OnUnfocused(OldActor, OwningController);
    }
    if (IsValid(Actor) && Actor->Implements<UMythicInteractable>()) {
        IMythicInteractable::Execute_OnFocused(Actor, OwningController);
    }
}

void UMythicInteractionComponent::OnFocusedActorChanged_Implementation(AActor *NewFocusedActor, AActor *OldFocusedActor) {
    if (IsValid(OldFocusedActor) && OldFocusedActor->Implements<UMythicContextActionProvider>()) {
        if (ContextInteractionCandidate.Get() == OldFocusedActor) {
            PublishContextInteractionCandidate(nullptr);
        }
    } else if (OldFocusedActor) {
        EndInteraction(OldFocusedActor);
    }

    if (IsValid(NewFocusedActor) && (NewFocusedActor->Implements<UMythicInteractable>()
        || NewFocusedActor->Implements<UMythicContextActionProvider>())) {
        InitializeInteraction(NewFocusedActor);
    }
}
