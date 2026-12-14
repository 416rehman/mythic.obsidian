#include "MythicCharacter.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "Settings/MythicIdentitySettings.h"
#include "Mythic/Mythic.h"
#include "MythicPlayerState.h"
#include "MythicPlayerController.h"
#include "MythicAbilityIntentComponent.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "LoadingProcessTask.h"
#include "Net/UnrealNetwork.h"
#include "WorldPartition/WorldPartitionRuntimeCell.h"
#include "WorldPartition/WorldPartitionStreamingSource.h"
#include "WorldPartition/WorldPartitionSubsystem.h"
#include "Input/MythicInputComponent.h"
#include "Input/MythicInputConfig.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/Effects/MythicCrowdControl.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "GameplayEffect.h"

namespace {
const FName ModularBodyTag(TEXT("Mythic.Character.Body"));
const FName OwnerHeadTag(TEXT("Mythic.Character.OwnerHead"));
using EArrival = EMythicArrivalProbe;

bool RejectedFloor(EArrival Result) {
    return Result == EArrival::NoFloor || Result == EArrival::Penetrating || Result == EArrival::Unwalkable
        || Result == EArrival::Blocked || Result == EArrival::FloorMismatch;
}

// A pawn with no Defense set takes plain fall damage; reading the absent attribute would answer 0 and make it immune.
float ResolveFallDamageTaken(const UAbilitySystemComponent &ASC) {
    const FGameplayAttribute Attribute = UMythicAttributeSet_Defense::GetFallDamageTakenAttribute();
    return ASC.HasAttributeSetForAttribute(Attribute) ? FMath::Max(0.0f, ASC.GetNumericAttribute(Attribute)) : 1.0f;
}
}

AMythicCharacter::AMythicCharacter(const FObjectInitializer &ObjectInitializer) : Super(ObjectInitializer) {
    bReplicates = true;
}

void AMythicCharacter::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AMythicCharacter, bIsSneaking);
    DOREPLIFETIME_CONDITION(AMythicCharacter, SpawnGrounding, COND_OwnerOnly);
}

void AMythicCharacter::BeginSpawnGrounding() {
    if (!HasAuthority() || (SpawnGrounding.Revision && !SpawnGrounding.bPending && SpawnGrounding.bOffered)) return;
    auto *PC = Cast<APlayerController>(GetController());
    if (!PC || (Arrival && Arrival->Owner == PC)) return;
    WaitForSpawnGrounding();
    Arrival->Owner = PC;
    Arrival->Origin = GetActorLocation();
    PublishGroundingAnchor(false);
}

void AMythicCharacter::PublishGroundingAnchor(bool bOffered) {
    SpawnGrounding.Anchor = GetActorLocation();
    SpawnGrounding.bPending = true;
    SpawnGrounding.bOffered = bOffered;
    if (!++SpawnGrounding.Revision) ++SpawnGrounding.Revision;
    Arrival->OwnerReport = EArrival::NoReport;

    ForceNetUpdate();
}

bool AMythicCharacter::GetPendingSpawnGroundingAnchor(FVector &OutAnchor) const {
    if (!SpawnGrounding.bPending) {
        return false;
    }
    OutAnchor = SpawnGrounding.Anchor;
    return true;
}

void AMythicCharacter::Restart() {
    Super::Restart();
    if (SpawnGrounding.bPending) {
        GetCharacterMovement()->StopMovementImmediately();
        GetCharacterMovement()->DisableMovement();
    }
}

void AMythicCharacter::EndPlay(const EEndPlayReason::Type EndPlayReason) {
    StopWaitingForSpawnGrounding();
    Super::EndPlay(EndPlayReason);
}

void AMythicCharacter::OnRep_SpawnGrounding() {
    if (SpawnGrounding.bPending) {
        WaitForSpawnGrounding();
        Arrival->OwnerReport = EArrival::NoReport;
        Arrival->NextReply = 0.;
    } else {
        // Disabled autonomous movement does not send moves that would normally trigger a correction.
        if (Arrival && SpawnGrounding.bOffered && IsLocallyControlled()) {
            SetActorLocation(SpawnGrounding.Anchor, false, nullptr, ETeleportType::TeleportPhysics);
            GetCharacterMovement()->SetMovementMode(MOVE_Walking);
        }
        StopWaitingForSpawnGrounding();
    }
}

void AMythicCharacter::WaitForSpawnGrounding() {
    GetCharacterMovement()->StopMovementImmediately();
    GetCharacterMovement()->DisableMovement();
    if (!Arrival) {
        Arrival = MakeUnique<FMythicArrivalProgress>();
        Arrival->NextWarning = GetWorld()->GetRealTimeSeconds() + UMythicIdentitySettings::Get().ArrivalWarningSeconds;
        if (auto *Players = GetWorld()->GetSubsystem<UMythicPlayerRegistrySubsystem>()) Players->TrackGrounding(*this);
    }
}

void AMythicCharacter::StopWaitingForSpawnGrounding() {
    if (Arrival) {
        Arrival.Reset();
        if (UWorld *World = GetWorld()) {
            if (auto *Players = World->GetSubsystem<UMythicPlayerRegistrySubsystem>()) Players->StopGrounding(*this);
        }
    }
    if (SpawnGroundingLoadingTask) {
        SpawnGroundingLoadingTask->Unregister();
        SpawnGroundingLoadingTask = nullptr;
    }
}

bool AMythicCharacter::IsSpawnGroundStreamingReady(const FVector &Anchor) const {
    const UWorld *World = GetWorld();
    if (const UWorldPartitionSubsystem *Partition = World->GetSubsystem<UWorldPartitionSubsystem>();
        Partition && World->GetWorldPartition()) {
        FWorldPartitionStreamingQuerySource Source(Anchor);
        Source.bUseGridLoadingRange = false;
        Source.Radius = UMythicIdentitySettings::Get().ArrivalStreamingRadius;
        return Partition->IsStreamingCompleted(EWorldPartitionRuntimeCellState::Activated, {Source}, false);
    }
    return true;
}

EMythicArrivalProbe AMythicCharacter::ProbeGrounding(const FVector &Anchor, FVector &GroundLocation) const {
    if (!IsSpawnGroundStreamingReady(Anchor)) return EArrival::Streaming;
    const auto &Rules = UMythicIdentitySettings::Get();
    const UCapsuleComponent *Capsule = GetCapsuleComponent();
    const auto Channel = Capsule->GetCollisionObjectType();
    const FCollisionShape Shape = FCollisionShape::MakeCapsule(Capsule->GetScaledCapsuleRadius(), Capsule->GetScaledCapsuleHalfHeight());
    FCollisionQueryParams Query(SCENE_QUERY_STAT(MythicPlayerSpawnGround), false, this);
    FCollisionResponseParams Responses;
    Capsule->InitSweepCollisionParams(Query, Responses);

    // Object queries stop at static decoration that ignores players. Match movement's capsule and both collision responses.
    const FVector Start = Anchor + FVector::UpVector * Rules.ArrivalSweepHeight;
    const FVector End = Anchor - FVector::UpVector * Rules.ArrivalSearchDepth;
    const FQuat Rotation = Capsule->GetComponentQuat();
    FHitResult Hit;
    if (!GetWorld()->SweepSingleByChannel(Hit, Start, End, Rotation, Channel, Shape, Query, Responses)) return EArrival::NoFloor;
    if (Hit.bStartPenetrating) return EArrival::Penetrating;
    if (!Hit.Component.IsValid() || !GetCharacterMovement()->IsWalkable(Hit)) return EArrival::Unwalkable;
    if (Cast<APawn>(Hit.GetActor())) return EArrival::Blocked;
    GroundLocation = Hit.Location + FVector::UpVector * Rules.GroundClearance;
    if (GetWorld()->OverlapBlockingTestByChannel(GroundLocation, Rotation, Channel, Shape, Query, Responses)) return EArrival::Blocked;
    if (HasAuthority()) {
        const auto *Players = GetWorld()->GetSubsystem<UMythicPlayerRegistrySubsystem>();
        if (!Players || Players->IsArrivalOccupied(*this, GroundLocation, Shape.GetCapsuleRadius(), Shape.GetCapsuleHalfHeight())) {
            return EArrival::Blocked;
        }
    }
    return EArrival::Ready;
}

bool AMythicCharacter::OfferGroundingLocation(const FVector &Location) {
    const auto &Rules = UMythicIdentitySettings::Get();
    const double MaxRadius = FMath::Max(double(Rules.LocalScatterRadius), double(Rules.ArrivalStreamingRadius));
    const FVector Offset = Location - Arrival->Origin;
    if (Offset.SizeSquared2D() > FMath::Square(MaxRadius) + UE_KINDA_SMALL_NUMBER
        || Offset.Z < -Rules.ArrivalSearchDepth || Offset.Z > Rules.ArrivalSweepHeight + Rules.GroundClearance) return false;
    const uint32 Before = SpawnGrounding.Revision;
    SetActorLocation(Location, false, nullptr, ETeleportType::TeleportPhysics);
    if (!Arrival || Before != SpawnGrounding.Revision || !GetActorLocation().Equals(Location, Rules.ArrivalFloorTolerance)) return false;
    PublishGroundingAnchor(true);
    return true;
}

FIntPoint FMythicArrivalProgress::SearchColumn(int32 Column, int32 Rings, int32 Directions, int32 Budget, bool bStartOutside) {
    // Sample each angular sector once before narrowing the gap. Visit every radius before repeating a sector.
    const int32 Sectors = FMath::Min(Budget, Directions);
    const int32 Block = Column / (Rings * Sectors) * Sectors;
    const int32 Width = FMath::Min(Sectors, Directions - Block);
    const int32 InBlock = Column - Block * Rings;
    const int32 Step = InBlock / Width;
    const int32 Ring = bStartOutside ? Rings - Step : Step + 1;
    const int32 Ordinal = Block + InBlock % Width;

    // Uneven sectors have one extra direction immediately before their far edge.
    const int32 Remainder = Directions % Sectors;
    const int32 Whole = Directions - Remainder;
    if (Ordinal < Whole) {
        return FIntPoint(Ring, (Ordinal % Sectors) * Directions / Sectors + Ordinal / Sectors);
    }
    const int32 Edge = FMath::DivideAndRoundUp((Ordinal - Whole + 1) * Sectors, Remainder);
    return FIntPoint(Ring, Edge * Directions / Sectors - 1);
}

FVector2D FMythicArrivalProgress::EscapeOffset(int32 Step, double LocalRadius, double MaxRadius, int32 Budget, int32 &OutCount) {
    if (MaxRadius <= LocalRadius + UE_KINDA_SMALL_NUMBER) {
        OutCount = 0;
        return FVector2D::ZeroVector;
    }
    const double ShellStep = LocalRadius > UE_KINDA_SMALL_NUMBER ? LocalRadius : MaxRadius;
    const int32 Shells = FMath::Max(1, FMath::CeilToInt((MaxRadius - LocalRadius) / ShellStep));
    const int32 Sectors = FMath::Max(1, Budget);
    const int32 PassSize = Shells * Sectors;
    OutCount = PassSize * 2;
    if (Step < 0 || Step >= OutCount) return FVector2D::ZeroVector;
    const int32 Pass = Step / PassSize;
    const int32 Rem = Step % PassSize;
    const int32 Shell = Rem / Sectors;
    const int32 Sector = Rem % Sectors;
    const double Radius = FMath::Min(MaxRadius, LocalRadius + ShellStep * double(Shell + 1));
    const double Angle = UE_DOUBLE_TWO_PI * (double(Sector) + 0.5 * double(Pass)) / double(Sectors);
    double Sin, Cos;
    FMath::SinCos(&Sin, &Cos, Angle);
    return FVector2D(Cos * Radius, Sin * Radius);
}

void AMythicCharacter::TryAlternateSpawnGrounding(double Now, bool bPenetrating) {
    if (!HasAuthority() || !Arrival || Now < Arrival->NextAlternative) return;
    const auto &Rules = UMythicIdentitySettings::Get();
    Arrival->NextAlternative = Now + Rules.ArrivalRetrySeconds;

    // Advance a fixed search around the intended server spawn, even on a pass where every candidate fails.
    const double Spacing = GetCapsuleComponent()->GetScaledCapsuleRadius() * 2. + Rules.GroundClearance;
    const int32 Rings = FMath::FloorToInt(FMath::Clamp(Rules.LocalScatterRadius / Spacing, 1., double(Rules.ArrivalProbeBudget)));
    const int32 Directions = FMath::CeilToInt(UE_DOUBLE_TWO_PI * Rings);
    // The primary sweep already checked the origin. Keep its lower probe, then visit the surrounding columns.
    const int32 Count = 1 + Rings * Directions;
    const double HalfHeight = GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    const double MaxRadius = FMath::Max(double(Rules.LocalScatterRadius), double(Rules.ArrivalStreamingRadius));
    int32 EscapeCount = 0;
    FMythicArrivalProgress::EscapeOffset(0, Rules.LocalScatterRadius, MaxRadius, Rules.ArrivalProbeBudget, EscapeCount);
    for (int32 Check = 0; Check < Rules.ArrivalProbeBudget && Arrival; ++Check) {
        ++Arrival->AlternateProbes;
        FVector Ground;
        if (Arrival->PendingFloor.IsSet()) {
            // A low sweep can find a floor the ordinary owner sweep cannot reproduce.
            const FVector Floor = Arrival->PendingFloor.GetValue();
            Arrival->PendingFloor.Reset();
            if (ProbeGrounding(Floor, Ground) == EArrival::Ready && Ground.Equals(Floor, Rules.ArrivalFloorTolerance)
                && OfferGroundingLocation(Ground)) return;
            continue;
        }
        if (Arrival->bSearchingEscape) {
            const FVector2D Offset = FMythicArrivalProgress::EscapeOffset(
                Arrival->EscapeCandidate++, Rules.LocalScatterRadius, MaxRadius, Rules.ArrivalProbeBudget, EscapeCount);
            if (Arrival->EscapeCandidate >= EscapeCount) {
                Arrival->bSearchingEscape = false;
                Arrival->bEscapeDone = true;
                Arrival->EscapeCandidate = 0;
            }
            const FVector Candidate = Arrival->Origin + FVector(Offset.X, Offset.Y, 0.);
            if (ProbeGrounding(Candidate, Ground) == EArrival::Ready
                && !Ground.Equals(SpawnGrounding.Anchor, Rules.ArrivalFloorTolerance)
                && OfferGroundingLocation(Ground)) return;
            continue;
        }
        const bool bDescending = Arrival->ProbeDepth > 0.;
        const int32 Index = bDescending ? Arrival->LowerColumns.Last() : Arrival->Candidate;
        FVector Candidate = Arrival->Origin;
        if (!Index) {
            // Preserve this ordering across offers and client rejections until the entire search wraps.
            Arrival->bOuterFirst = bPenetrating;
            Arrival->bEscapeDone = false;
        } else {
            const FIntPoint Column = FMythicArrivalProgress::SearchColumn(Index - 1, Rings, Directions,
                Rules.ArrivalProbeBudget, Arrival->bOuterFirst);
            const double Radius = double(Rules.LocalScatterRadius) * Column.X / Rings;
            const double Angle = UE_DOUBLE_TWO_PI * Column.Y / Directions;
            double Sin, Cos;
            FMath::SinCos(&Sin, &Cos, Angle);
            Candidate += FVector(Cos * Radius, Sin * Radius, 0.);
        }
        const double Depth = Index == 0 ? HalfHeight : Arrival->ProbeDepth;
        Candidate.Z -= Depth;
        const EArrival Result = ProbeGrounding(Candidate, Ground);
        // Try the whole batch at the intended height before spending more sweeps under an obstruction.
        const bool bLower = Index && Result == EArrival::Penetrating && HalfHeight > 0.
            && Depth + HalfHeight <= Rules.ArrivalSearchDepth;
        if (bDescending) {
            if (bLower) {
                Arrival->ProbeDepth += HalfHeight;
            } else {
                Arrival->LowerColumns.Pop(EAllowShrinking::No);
                Arrival->ProbeDepth = Arrival->LowerColumns.IsEmpty() ? 0. : HalfHeight;
                if (Arrival->LowerColumns.IsEmpty() && Result != EArrival::Ready
                    && Arrival->bOuterFirst && !Arrival->bEscapeDone && EscapeCount > 0) {
                    Arrival->bSearchingEscape = true;
                    Arrival->EscapeCandidate = 0;
                }
            }
        } else {
            if (bLower) Arrival->LowerColumns.Add(Index);
            Arrival->Candidate = (Index + 1) % Count;
            if (!Arrival->LowerColumns.IsEmpty() && (!Arrival->Candidate || Index % Rules.ArrivalProbeBudget == 0)) {
                Arrival->ProbeDepth = HalfHeight;
            } else if (Arrival->LowerColumns.IsEmpty() && !Arrival->Candidate && !Arrival->bEscapeDone && EscapeCount > 0) {
                Arrival->bSearchingEscape = true;
                Arrival->EscapeCandidate = 0;
            }
        }
        if (Result != EArrival::Ready || Ground.Equals(SpawnGrounding.Anchor, Rules.ArrivalFloorTolerance)) continue;
        if (Depth > 0.) {
            Arrival->PendingFloor = Ground;
        } else if (OfferGroundingLocation(Ground)) return;
    }
}

void AMythicCharacter::TickSpawnGrounding(double Now) {
    if (!SpawnGrounding.bPending || !Arrival) return;
    const EArrival Stage = CheckGrounding(Now);
    if (!Arrival) return;
    const bool bSlow = Now >= Arrival->NextWarning;
    if (bSlow || Arrival->Stage != Stage) {
        const auto *Stages = StaticEnum<EMythicArrivalProbe>();
        UE_LOG(Myth, Log, TEXT("SpawnGrounding: %s %s %s revision=%u stage=%s owner=%s anchor=%s candidate=%d"),
            *GetNameSafe(this), HasAuthority() ? TEXT("authority") : TEXT("client"),
            bSlow ? TEXT("still waiting") : TEXT("progress"), SpawnGrounding.Revision,
            *Stages->GetNameStringByValue(int64(Stage)), *Stages->GetNameStringByValue(int64(Arrival->OwnerReport)),
            *SpawnGrounding.Anchor.ToCompactString(), Arrival->Candidate);
        if (bSlow) Arrival->NextWarning = Now + UMythicIdentitySettings::Get().ArrivalWarningSeconds;
    }
    Arrival->Stage = Stage;
}

EMythicArrivalProbe AMythicCharacter::CheckGrounding(double Now) {
    const auto *PC = Cast<APlayerController>(GetController());
    if (!PC || PC->GetPawn() != this || (HasAuthority() && Arrival->Owner != PC)) return EArrival::WaitingForController;
    auto *Movement = GetCharacterMovement();
    if (Movement->MovementMode != MOVE_None) {
        Movement->StopMovementImmediately();
        Movement->DisableMovement();
    }
    if (PC->IsLocalController() && !SpawnGroundingLoadingTask) {
        SpawnGroundingLoadingTask = ULoadingProcessTask::CreateLoadingScreenProcessTask(this, TEXT("Loading the player's spawn area"));
    }
    if (HasAuthority() && !GetActorLocation().Equals(SpawnGrounding.Anchor)) {
        // Only an external authority move, such as restoring a character, can reset the search origin.
        Arrival->Origin = GetActorLocation();
        Arrival->RestartSearch();
        Arrival->NextAlternative = 0.;
        PublishGroundingAnchor(false);
    }

    const auto &Rules = UMythicIdentitySettings::Get();
    if (!HasAuthority() && (!PC->IsLocalController() || !SpawnGrounding.bOffered)) return EArrival::WaitingForServer;
    FVector Ground;
    EArrival Probe = ProbeGrounding(SpawnGrounding.Anchor, Ground);
    if (!HasAuthority()) {
        if (Probe == EArrival::Ready && !Ground.Equals(SpawnGrounding.Anchor, Rules.ArrivalFloorTolerance)) Probe = EArrival::FloorMismatch;
        if (Probe != Arrival->OwnerReport || Now >= Arrival->NextReply) {
            Arrival->OwnerReport = Probe;
            Arrival->NextReply = Now + Rules.ArrivalRetrySeconds;
            ServerReportSpawnGrounding(SpawnGrounding.Revision, Probe);
        }
        return Probe;
    }

    if (Probe != EArrival::Ready) {
        if (SpawnGrounding.bOffered) PublishGroundingAnchor(false);
        // Probes spent before collision arrived tell us nothing about clearance below a new obstruction.
        if (Probe == EArrival::Penetrating && Arrival->Stage == EArrival::NoFloor) Arrival->RestartSearch();
        if (RejectedFloor(Probe)) TryAlternateSpawnGrounding(Now, Probe == EArrival::Penetrating);
        return Probe;
    }
    if (!SpawnGrounding.bOffered || !Ground.Equals(SpawnGrounding.Anchor, Rules.ArrivalFloorTolerance)) {
        if (OfferGroundingLocation(Ground)) return EArrival::WaitingForOwner;
        if (Arrival) TryAlternateSpawnGrounding(Now);
        return EArrival::FloorMismatch;
    }
    if (RejectedFloor(Arrival->OwnerReport)) {
        const EArrival Rejection = Arrival->OwnerReport;
        TryAlternateSpawnGrounding(Now);
        return Rejection;
    }
    if (Arrival->OwnerReport == EArrival::Streaming) return EArrival::Streaming;
    if (!PC->IsLocalController() && Arrival->OwnerReport != EArrival::Ready) return EArrival::WaitingForOwner;
    SpawnGrounding.bPending = false;
    const uint64 AlternateProbes = Arrival->AlternateProbes;
    StopWaitingForSpawnGrounding();
    Movement->SetMovementMode(MOVE_Walking);
    ForceNetUpdate();
    const auto *Capsule = GetCapsuleComponent();
    const auto *State = PC->GetPlayerState<APlayerState>();
    UE_LOG(Myth, Log, TEXT("SpawnGrounding: %s ready at %.6f,%.6f,%.6f revision=%u radius=%.6f half_height=%.6f player=%d alternate_probes=%llu"),
        *GetNameSafe(this), SpawnGrounding.Anchor.X, SpawnGrounding.Anchor.Y, SpawnGrounding.Anchor.Z,
        SpawnGrounding.Revision, Capsule->GetScaledCapsuleRadius(), Capsule->GetScaledCapsuleHalfHeight(),
        State ? State->GetPlayerId() : INDEX_NONE, static_cast<unsigned long long>(AlternateProbes));
    return EArrival::Ready;
}

void AMythicCharacter::ServerReportSpawnGrounding_Implementation(uint32 Revision, EMythicArrivalProbe Result) {
    auto *PC = Cast<APlayerController>(GetController());
    if (!HasAuthority() || !Arrival || !PC || Arrival->Owner != PC || GetOwner() != PC || PC->GetPawn() != this
        || !SpawnGrounding.bPending || !SpawnGrounding.bOffered || SpawnGrounding.Revision != Revision) return;
    if (Result == EArrival::Ready || Result == EArrival::Streaming || RejectedFloor(Result)) Arrival->OwnerReport = Result;
}

void AMythicCharacter::ServerSetSneaking_Implementation(bool bNewSneaking) {
    bIsSneaking = bNewSneaking;
}

float AMythicCharacter::ComputeFallDamage(float ImpactSpeed, float SafeSpeed, float DamagePerSpeed, float MaxDamage) {
    const float Excess = ImpactSpeed - SafeSpeed;
    if (Excess <= 0.0f || DamagePerSpeed <= 0.0f) {
        return 0.0f;
    }
    const float Damage = Excess * DamagePerSpeed;
    return MaxDamage > 0.0f ? FMath::Min(Damage, MaxDamage) : Damage;
}

void AMythicCharacter::Landed(const FHitResult &Hit) {
    Super::Landed(Hit);

    if (!HasAuthority()) {
        return;
    }
    UAbilitySystemComponent *ASC = GetAbilitySystemComponent();
    const UCharacterMovementComponent *Move = GetCharacterMovement();
    const float ImpactSpeed = Move ? FMath::Abs(Move->Velocity.Z) : 0.0f;

    float Damage = 0.0f;
    if (ASC && bEnableFallDamage && FallDamageEffect) {
        Damage = ComputeFallDamage(ImpactSpeed, SafeFallSpeed, FallDamagePerSpeed, MaxFallDamage) * ResolveFallDamageTaken(*ASC);
        if (Damage > 0.0f) {
            Damage = OnFallDamageComputed(ImpactSpeed, ModifyFallDamage(ImpactSpeed, Damage));
        }
    }
    const bool bPrevented = !ASC || ASC->HasMatchingGameplayTag(GAS_IMMUNE_FALLDAMAGE) || Damage <= 0.0f;
    OnFallDamageResolved.Broadcast(ImpactSpeed, Damage, bPrevented);
    if (bPrevented) {
        return;
    }

    FGameplayEffectContextHandle Ctx = ASC->MakeEffectContext();
    Ctx.AddInstigator(this, this);
    if (FMythicGameplayEffectContext *MythicCtx = FMythicGameplayEffectContext::ExtractEffectContext(Ctx)) {
        MythicCtx->DamageOrigin = GAS_HIT_FALL;
        MythicCtx->AddHitTag(GAS_HIT_FALL);
    }
    const FGameplayEffectSpecHandle Spec = ASC->MakeOutgoingSpec(FallDamageEffect, 1.0f, Ctx);
    if (Spec.IsValid()) {
        Spec.Data->SetSetByCallerMagnitude(GAS_SETBYCALLER_GENERIC, Damage);
        ASC->ApplyGameplayEffectSpecToSelf(*Spec.Data.Get());
    }
}

void AMythicCharacter::BeginPlay() {
    Super::BeginPlay();

    InitializeASC();
    InitializeModularBodyPresentation();
}

void AMythicCharacter::PossessedBy(AController *NewController) {
    Super::PossessedBy(NewController);

    if (Cast<APlayerController>(NewController) && GetWorld()->GetWorldPartition()) {
        BeginSpawnGrounding();
    }
    InitializeASC();
    RefreshModularBodyVisibility();
}

void AMythicCharacter::UnPossessed() {
    if (HasAuthority() && SpawnGrounding.Revision && !SpawnGrounding.bPending) {
        UE_LOG(Myth, Log, TEXT("SpawnGrounding: %s released revision=%u"), *GetNameSafe(this), SpawnGrounding.Revision);
    }
    if (Arrival) {
        if (HasAuthority()) {
            SpawnGrounding.bPending = false;
            SpawnGrounding.bOffered = false;
        }
        StopWaitingForSpawnGrounding();
    }
    Super::UnPossessed();
    RefreshModularBodyVisibility();
}

void AMythicCharacter::OnRep_Controller() {
    Super::OnRep_Controller();
    if (SpawnGrounding.bPending) {
        if (IsLocallyControlled()) WaitForSpawnGrounding();
        else StopWaitingForSpawnGrounding();
    }

    InitializeASC();
    RefreshModularBodyVisibility();
}

void AMythicCharacter::OnRep_PlayerState() {
    Super::OnRep_PlayerState();

    InitializeASC();
    RefreshModularBodyVisibility();
}

void AMythicCharacter::OnMovementModeChanged(EMovementMode PrevMovementMode, uint8 PreviousCustomMode) {
    Super::OnMovementModeChanged(PrevMovementMode, PreviousCustomMode);
    OnMythicMovementModeChange.Broadcast(PrevMovementMode, PreviousCustomMode);
}

void AMythicCharacter::SetupPlayerInputComponent(UInputComponent *PlayerInputComponent) {
    Super::SetupPlayerInputComponent(PlayerInputComponent);

    UMythicInputComponent *MythicIC = Cast<UMythicInputComponent>(PlayerInputComponent);
    if (!MythicIC) {
        UE_LOG(Myth, Error, TEXT("AMythicCharacter::SetupPlayerInputComponent: Input Component is not UMythicInputComponent. Check Project Settings."));
        return;
    }

    if (!InputConfig) {
        UE_LOG(Myth, Warning, TEXT("AMythicCharacter::SetupPlayerInputComponent: InputConfig is null."));
        return;
    }

    if (BoundAbilityInputComponent.IsValid()) BoundAbilityInputComponent->RemoveBinds(AbilityInputBindHandles);
    if (auto* ASC=Cast<UMythicAbilitySystemComponent>(GetAbilitySystemComponent())) ASC->ClearAbilityInput();
    BoundAbilityInputComponent=MythicIC;
    if (const auto* PC=Cast<AMythicPlayerController>(GetController()); !PC || !PC->ControlsComponent)
        MythicIC->BindAbilityActions(InputConfig, this, &ThisClass::Input_AbilityInputTagPressed, &ThisClass::Input_AbilityInputTagReleased, &ThisClass::Input_AbilityInputTagCanceled, AbilityInputBindHandles);

    UE_LOG(Myth, Log, TEXT("SetupPlayerInputComponent: Bound %d Ability Actions"), AbilityInputBindHandles.Num());
}

void AMythicCharacter::Input_AbilityInputTagCanceled(FGameplayTag InputTag) {
    if (auto* ASC=Cast<UMythicAbilitySystemComponent>(GetAbilitySystemComponent())) ASC->AbilityInputTagCanceled(InputTag);
}

void AMythicCharacter::Input_AbilityInputTagPressed(FGameplayTag InputTag) {
    UE_LOG(Myth, Log, TEXT("AMythicCharacter::Input_AbilityInputTagPressed: Tag=%s, Character=%s"),
           *InputTag.ToString(),
           *GetName());
    if (UMythicAbilitySystemComponent *MythicASC = Cast<UMythicAbilitySystemComponent>(GetAbilitySystemComponent())) {
        MythicASC->AbilityInputTagPressed(InputTag);
    }
    else {
        UE_LOG(Myth, Error, TEXT("  -> FAILED: No ASC found!"));
    }
}

void AMythicCharacter::Input_AbilityInputTagReleased(FGameplayTag InputTag) {
    if (UMythicAbilitySystemComponent *MythicASC = Cast<UMythicAbilitySystemComponent>(GetAbilitySystemComponent())) {
        MythicASC->AbilityInputTagReleased(InputTag);
    }
    else {
        UE_LOG(Myth, Error, TEXT("  -> FAILED: No ASC found!"));
    }
}

void AMythicCharacter::PostInitializeComponents() {
    Super::PostInitializeComponents();

    CachedInventory = FindComponentByClass<UMythicInventoryComponent>();
    CachedLife = FindComponentByClass<UMythicLifeComponent>();
}

UAbilitySystemComponent* AMythicCharacter::GetCachedASC() const {
    return GetAbilitySystemComponent();
}

UMythicInventoryComponent* AMythicCharacter::GetCachedInventory() const {
    return CachedInventory;
}

UMythicLifeComponent* AMythicCharacter::GetCachedLife() const {
    return CachedLife;
}

void AMythicCharacter::ApplyLocalEquipmentMesh(USkeletalMesh* EquipmentMesh, EInventorySlotType Slot) {
    if (!EquipmentMesh || !GetMesh()) {
        return;
    }

    RemoveLocalEquipmentMesh(Slot);

    USkeletalMeshComponent* NewMeshComp = NewObject<USkeletalMeshComponent>(this);
    if (!NewMeshComp) {
        return;
    }

    NewMeshComp->RegisterComponent();
    NewMeshComp->SetSkeletalMeshAsset(EquipmentMesh);

    if (Slot == EInventorySlotType::OffHand) {
        NewMeshComp->AttachToComponent(GetMesh(), FAttachmentTransformRules::SnapToTargetIncludingScale, FName("OffHandWeapon"));
    } else if (Slot == EInventorySlotType::MainHand) {
        NewMeshComp->AttachToComponent(GetMesh(), FAttachmentTransformRules::SnapToTargetIncludingScale, FName("Weapon"));
    } else {
        NewMeshComp->AttachToComponent(GetMesh(), FAttachmentTransformRules::KeepRelativeTransform);
        NewMeshComp->SetLeaderPoseComponent(GetMesh());
    }

    EquippedVisualMeshes.Add(Slot, NewMeshComp);
}

void AMythicCharacter::RemoveLocalEquipmentMesh(EInventorySlotType Slot) {
    TObjectPtr<USkeletalMeshComponent> FoundMeshComp;
    if (EquippedVisualMeshes.RemoveAndCopyValue(Slot, FoundMeshComp)) {
        if (FoundMeshComp) {
            FoundMeshComp->DetachFromComponent(FDetachmentTransformRules::KeepRelativeTransform);
            FoundMeshComp->UnregisterComponent();
            FoundMeshComp->DestroyComponent();
        }
    }
}

void AMythicCharacter::InitializeModularBodyPresentation() {
    if (!GetMesh()) return;
    TInlineComponentArray<USkeletalMeshComponent*> Parts(this);
    bool bHasBody=false;
    for (auto* Part:Parts) {
        if (Part==GetMesh() || !Part->ComponentHasTag(ModularBodyTag) || !Part->GetSkeletalMeshAsset()) continue;
        bHasBody=true;
        Part->bEnableUpdateRateOptimizations=false;
        // Retarget once on the body source, then copy that pose into its modular children.
        Part->AddTickPrerequisiteComponent(GetMesh());
        if (auto* PoseParent=Cast<USkeletalMeshComponent>(Part->GetAttachParent()))
            Part->AddTickPrerequisiteComponent(PoseParent);
        Part->SetTickGroup(TG_PostPhysics);
        Part->SetComponentTickEnabled(GetNetMode()!=NM_DedicatedServer);
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetGenerateOverlapEvents(false);
        Part->SetCanEverAffectNavigation(false);
    }
    if (bHasBody) {
        // Copy Pose can read the driver's cached URO pose before its interpolation.
        // Keep this player-only assembly on one evaluated pose, including observer clients.
        GetMesh()->bEnableUpdateRateOptimizations=false;
        GetMesh()->SetHiddenInGame(true,false);
        GetMesh()->SetVisibility(false,false);
        GetMesh()->SetCastShadow(false);
        GetMesh()->VisibilityBasedAnimTickOption=EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
        if (GetNetMode()==NM_DedicatedServer) GetMesh()->SetDisablePostProcessBlueprint(true);
    }
    RefreshModularBodyVisibility();
}

void AMythicCharacter::RefreshModularBodyVisibility() {
    const auto* PC=Cast<APlayerController>(GetController());
    const auto* Intent=PC && PC->IsLocalController() ? PC->FindComponentByClass<UMythicAbilityIntentComponent>() : nullptr;
    const bool bHideHead=Intent && Intent->GetSelectedCameraMode().bHideOwnerHead;
    TInlineComponentArray<USkeletalMeshComponent*> Parts(this);
    for (auto* Part:Parts) if (Part->ComponentHasTag(ModularBodyTag))
        Part->SetOwnerNoSee(bHideHead && Part->ComponentHasTag(OwnerHeadTag));
}

void AMythicCharacter::GatherAbilityPoseMeshes(TArray<USkeletalMeshComponent*>& Out) const {
    Out.Reset();
    if (GetMesh() && GetMesh()->IsVisible() && !GetMesh()->bHiddenInGame) Out.Add(GetMesh());
    TInlineComponentArray<USkeletalMeshComponent*> Parts(this);
    Parts.Sort([](const USkeletalMeshComponent& A,const USkeletalMeshComponent& B) { return A.GetFName().LexicalLess(B.GetFName()); });
    for (auto* Part:Parts) if (Part->ComponentHasTag(ModularBodyTag) && Part->IsVisible() && !Part->bHiddenInGame) Out.AddUnique(Part);
    for (const auto& Pair:EquippedVisualMeshes) if (IsValid(Pair.Value) && Pair.Value->IsVisible() && !Pair.Value->bHiddenInGame) Out.AddUnique(Pair.Value);
}
