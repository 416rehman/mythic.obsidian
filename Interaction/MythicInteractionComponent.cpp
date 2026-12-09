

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
#include "Interaction/Attention/MythicEntityAttentionSubsystem.h"
#include "Interaction/ContextActions/MythicContextActionProvider.h"
#include "World/Entity/MythicEntityPresentationComponent.h"


UMythicInteractionComponent::UMythicInteractionComponent() {
    PrimaryComponentTick.bCanEverTick = false;
}

bool UMythicInteractionComponent::IsWithinInteractionRange(const APawn &Pawn, const AActor &Actor) {
    const AController *Controller = Pawn.GetController();
    const UMythicInteractionComponent *Interaction = Controller
        ? Controller->FindComponentByClass<UMythicInteractionComponent>() : nullptr;
    const float Range = (Interaction ? Interaction : GetDefault<UMythicInteractionComponent>())->InteractionRange;
    return Pawn.GetWorld() == Actor.GetWorld() && FMath::IsFinite(Range) && Range > 0.0f
        && FVector::DistSquared(Pawn.GetActorLocation(), Actor.GetActorLocation()) <= FMath::Square(Range);
}

FVector UMythicInteractionComponent::ResolveLegacyPromptAnchor(const AActor &Actor, const USceneComponent &Attachment) {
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

    if (InteractionPromptWidgetClass) {
        this->InteractionPromptWidget = CreateWidget<UMythicInteractionPromptWidget>(
            this->OwningController, InteractionPromptWidgetClass);
        if (!this->InteractionPromptWidget) {
            UE_LOG(Myth, Error, TEXT("Failed to create InteractionPromptWidget"));
        }
    }
    else {
        UE_LOG(LogTemp, Error, TEXT("InteractionPromptWidgetClass not set for %s"), *this->OwningController->GetName());
    }

    this->PauseInteractions(false);
}

void UMythicInteractionComponent::EndPlay(
    const EEndPlayReason::Type EndPlayReason) {
    PauseInteractions(true);
    Super::EndPlay(EndPlayReason);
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

AActor *UMythicInteractionComponent::GetFocusedLegacyActor() const {
    const APawn *Pawn = OwningController && OwningController->IsLocalController()
        ? OwningController->GetPawn().Get() : nullptr;
    AActor *Actor = CurrentFocusedActor;
    return Pawn && IsValid(Actor) && Actor->Implements<UMythicInteractable>()
        && !Actor->Implements<UMythicContextActionProvider>() && IsWithinInteractionRange(*Pawn, *Actor)
        ? Actor : nullptr;
}

AActor *UMythicInteractionComponent::GetLegacyInteractionPromptCandidate(FVector &OutWorldAnchor) const {
    AActor *Actor = GetFocusedLegacyActor();
    if (!Actor || !bLegacyActionOffered || !InteractionPromptWidget || !InteractionPromptWidget->IsDisplaying(Actor)
        || !ActiveInteractionWidgetComponent || ActiveInteractionWidgetComponent->GetOwner() != Actor) {
        return nullptr;
    }
    OutWorldAnchor = ActiveInteractionWidgetComponent->GetComponentLocation();
    return Actor;
}

void UMythicInteractionComponent::SetWorldInteractionPromptSelection(bool bAllowLegacy, AActor *ContextTarget) {
    if (bAllowLegacyPrompt != bAllowLegacy) {
        bAllowLegacyPrompt = bAllowLegacy;
        if (!bAllowLegacy) {
            CancelFocusedInteract();
        }
        RefreshLegacyPromptVisibility(bAllowLegacy ? GetFocusedLegacyActor() : nullptr);
    }
    SetActivePromptActor(bAllowLegacy ? GetDisplayedLegacyInteractable() : ContextTarget);
}

AActor *UMythicInteractionComponent::GetDisplayedLegacyInteractable() const {
    if (!ActiveInteractionWidgetComponent || !ActiveInteractionWidgetComponent->IsVisible() || !InteractionPromptWidget) {
        return nullptr;
    }
    AActor *Actor = ActiveInteractionWidgetComponent->GetOwner();
    return InteractionPromptWidget->IsDisplaying(Actor) ? Actor : nullptr;
}

bool UMythicInteractionComponent::StartFocusedInteract() {
    CancelFocusedInteract();
    if (!bAllowLegacyPrompt) {
        return false;
    }
    AActor *Actor = GetFocusedLegacyActor();
    FMythicInteractionData Data;
    if (!Actor) {
        return false;
    }
    const bool bOffersData = IMythicInteractable::Execute_GetInteractionData(Actor, OwningController, Data);
    if (Actor != GetFocusedLegacyActor()) {
        return false;
    }
    UpdateLegacyInteractionPrompt(*Actor, bOffersData ? &Data : nullptr);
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
    if (!Actor || Actor != GetFocusedLegacyActor()) {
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
    if (!Actor || Actor != GetFocusedLegacyActor() || (bHeld && HoldDuration <= 0.0f)
        || (!bHeld && bPrimaryRequiresHold)) {
        return;
    }

    const bool bSecondary = bHeld && !bPrimaryRequiresHold;
    FMythicInteractionData Data;
    const bool bOffersData = IMythicInteractable::Execute_GetInteractionData(Actor, OwningController, Data);
    if (Actor != GetFocusedLegacyActor()) {
        return;
    }
    UpdateLegacyInteractionPrompt(*Actor, bOffersData ? &Data : nullptr);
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
    AActor *BestLegacyActor = nullptr;
    float BestLegacyScore = -1.0f;
    FMythicInteractionData BestLegacyData;
    AActor *BestContextActor = nullptr;
    float BestContextScore = -1.0f;
    for (const FOverlapResult &Overlap : Overlaps) {
        AActor *Actor = Overlap.GetActor();
        if (!IsValid(Actor) || ConsideredActors.Contains(Actor)) {
            continue;
        }
        ConsideredActors.Add(Actor);
        const bool bContextProvider = Actor->Implements<UMythicContextActionProvider>();
        if ((!bContextProvider && !Actor->Implements<UMythicInteractable>())
            || FVector::DotProduct(PawnForward, (Actor->GetActorLocation() - PawnLocation).GetSafeNormal()) < InteractionConeMinDot) {
            continue;
        }

        if (bContextProvider) {
            const UMythicEntityPresentationComponent *Presentation = Actor->FindComponentByClass<UMythicEntityPresentationComponent>();
            if (!Presentation || !Presentation->GetPresentationInstance().IsValid()) {
                continue;
            }
            const FVector Anchor = Presentation->GetPresentationAnchorWorldLocation();
            const float Score = MythicInteractionFocusRules::Score(Anchor, PawnLocation, PawnForward, EyeLocation, EyeForward, InteractionRange);
            const float Rank = Score + (Actor == ContextInteractionCandidate.Get() ? MythicInteractionFocusRules::IncumbentBonus : 0.0f);
            if (Score >= 0.0f && Rank > BestContextScore && HasClearView(Actor, Anchor)) {
                BestContextScore = Rank;
                BestContextActor = Actor;
            }
            continue;
        }

        if (!IsWithinInteractionRange(*Pawn, *Actor)) {
            continue;
        }
        const USceneComponent *Attachment = IMythicInteractable::Execute_GetWidgetAttachmentComponent(Actor);
        if (!IsValid(Actor) || !IsValid(Attachment)) {
            continue;
        }
        const FVector Anchor = ResolveLegacyPromptAnchor(*Actor, *Attachment);
        const float Score = MythicInteractionFocusRules::Score(Anchor, PawnLocation, PawnForward, EyeLocation, EyeForward, InteractionRange);
        const float Rank = Score + (Actor == CurrentFocusedActor ? MythicInteractionFocusRules::IncumbentBonus : 0.0f);
        FMythicInteractionData Data;
        if (Score >= 0.0f && Rank > BestLegacyScore && HasClearView(Actor, Anchor)
            && IMythicInteractable::Execute_GetInteractionData(Actor, OwningController, Data)
            && IsValid(Actor) && Data.PrimaryAction.IsOffered()) {
            BestLegacyScore = Rank;
            BestLegacyActor = Actor;
            BestLegacyData = MoveTemp(Data);
        }
    }
    PublishContextInteractionCandidate(BestContextActor);

    if (CurrentFocusedActor && !IsValid(CurrentFocusedActor)) {
        EndInteraction(CurrentFocusedActor);
        CurrentFocusedActor = nullptr;
    }
    else if (!CurrentFocusedActor && IsCurrentActorReadyForInteraction) {
        EndStaleInteraction();
    }

    if (BestLegacyActor != CurrentFocusedActor) {
        OnFocusedActorChanged(BestLegacyActor, CurrentFocusedActor);
        CurrentFocusedActor = BestLegacyActor;
    } else if (CurrentFocusedActor && !IsCurrentActorReadyForInteraction) {
        InitializeInteraction(CurrentFocusedActor);
    } else if (CurrentFocusedActor && CurrentFocusedActor == GetFocusedLegacyActor()) {
        UpdateLegacyInteractionPrompt(*CurrentFocusedActor, &BestLegacyData);
    }
}

void UMythicInteractionComponent::UpdateLegacyInteractionPrompt(AActor &Actor, const FMythicInteractionData *Data) {
    if (!InteractionPromptWidget || !ActiveInteractionWidgetComponent) {
        return;
    }
    if (Data) {
        InteractionPromptWidget->SetInteractionData(*Data, &Actor);
    } else {
        InteractionPromptWidget->Clear();
    }
    bLegacyActionOffered = Data && Data->PrimaryAction.IsOffered();
    RefreshLegacyPromptVisibility(Data ? &Actor : nullptr);
}

void UMythicInteractionComponent::RefreshLegacyPromptVisibility(AActor *Actor) {
    if (!InteractionPromptWidget || !ActiveInteractionWidgetComponent) {
        return;
    }
    const bool bShowPrompt = bAllowLegacyPrompt && Actor
        && ActiveInteractionWidgetComponent->GetOwner() == Actor && InteractionPromptWidget->IsDisplaying(Actor);
    if (bShowPrompt && !ActiveInteractionWidgetComponent->IsVisible()) {
        InteractionPromptWidget->BeginReveal();
    }
    ActiveInteractionWidgetComponent->SetVisibility(bShowPrompt);
    if (bAllowLegacyPrompt) {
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
        UE_LOG(Myth, Warning, TEXT("Paused Interaction Scans"));
        return;
    }

    if (!this->InteractionScanTimerHandle.IsValid()) {
        UE_LOG(Myth, Log, TEXT("Started Interaction Scans"));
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

        if (!this->InteractionPromptWidget) {
            if (this->InteractionPromptWidgetClass) {
                this->InteractionPromptWidget =
                    CreateWidget<UMythicInteractionPromptWidget>(
                        this->OwningController,
                        InteractionPromptWidgetClass);
            }
            else {
                UE_LOG(Myth, Error, TEXT("Interaction Error: InteractionPromptWidget and InteractionPromptWidgetClass are nullptr"));
                return;
            }
        }

        this->InteractionPromptWidget->SetInteractionData(InteractionData, NewFocusedActor);

        if (ActiveInteractionWidgetComponent) {
            ActiveInteractionWidgetComponent->DestroyComponent();
            ActiveInteractionWidgetComponent = nullptr;
        }
        UWidgetComponent *newWidgetComponent = NewObject<UWidgetComponent>(
            NewFocusedActor, UWidgetComponent::StaticClass());
        // A compact pill, not a draw-at-desired-size widget: the prompt's desired width resolved to ~600px
        // and rendered as a grey bar across the top of the screen. A fixed screen-space draw size keeps it a
        // tidy "press E" callout; the plate and content fill it.
        newWidgetComponent->SetDrawAtDesiredSize(false);
        newWidgetComponent->SetDrawSize(FVector2D(240.0f, 60.0f));
        newWidgetComponent->SetWidget(this->InteractionPromptWidget);
        newWidgetComponent->SetOwnerPlayer(
            this->OwningController->GetLocalPlayer());
        newWidgetComponent->SetVisibility(false);
        newWidgetComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        newWidgetComponent->SetWidgetSpace(EWidgetSpace::Screen);
        newWidgetComponent->RegisterComponent();
        newWidgetComponent->AttachToComponent(RootComp, FAttachmentTransformRules::KeepRelativeTransform);
        newWidgetComponent->SetWorldLocation(ResolveLegacyPromptAnchor(*NewFocusedActor, *RootComp));
        newWidgetComponent->ComponentTags.Add(FName("InteractionWidget"));

        ActiveInteractionWidgetComponent = newWidgetComponent;
        bLegacyActionOffered = InteractionData.PrimaryAction.IsOffered();
        RefreshLegacyPromptVisibility(NewFocusedActor);
    }
    else {
        UE_LOG(Myth, Error, TEXT("Interaction Error: Actor %s's GetWidgetAttachmentComponent() returned nullptr"), *NewFocusedActor->GetName());
    }
}

void UMythicInteractionComponent::EndInteraction(AActor *OldFocusedActor) {
    CancelFocusedInteract();
    UE_LOG(Myth, Warning, TEXT("Ending Interaction with %s"),
           *GetNameSafe(OldFocusedActor));

    if (ActiveInteractionWidgetComponent) {
        ActiveInteractionWidgetComponent->DestroyComponent();
        ActiveInteractionWidgetComponent = nullptr;
    }

    if (ActivePromptActor.Get() == OldFocusedActor) {
        SetActivePromptActor(nullptr);
    }

    this->IsCurrentActorReadyForInteraction = false;
    bLegacyActionOffered = false;

    if (this->InteractionPromptWidget) {
        this->InteractionPromptWidget->Clear();
    }
}

void UMythicInteractionComponent::EndStaleInteraction() {
    CancelFocusedInteract();
    UE_LOG(Myth, Warning, TEXT("Ending stale interaction: focused actor was destroyed while focused"));

    this->IsCurrentActorReadyForInteraction = false;
    bLegacyActionOffered = false;
    if (bAllowLegacyPrompt) {
        SetActivePromptActor(nullptr);
    }

    if (ActiveInteractionWidgetComponent) {
        ActiveInteractionWidgetComponent->DestroyComponent();
        ActiveInteractionWidgetComponent = nullptr;
    }

    if (this->InteractionPromptWidget) {
        this->InteractionPromptWidget->Clear();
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
