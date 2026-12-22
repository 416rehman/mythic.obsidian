#include "MythicGA_AbilityWindow.h"
#include "GAS/Effects/MythicVitalEffect.h"
#include "AI/NPCs/MythicNpcHusk.h"
#include "Input/MythicCombatUtilityComponent.h"
#include "MythicAbilityIntentTargetData.h"
#include "AbilitySystemGlobals.h"
#include "MythicAbilityCost.h"
#include "Input/MythicTraversalComponent.h"
#include "AIController.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/Combat/MythicStrikeTarget.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GAS/Combat/MythicShieldGrants.h"
#include "GAS/Executions/MythicCombatIncident.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "MassEntitySubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "Itemization/Loot/MythicLootManagerSubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicAbilityIntentComponent.h"
#include "Components/Navigation/MythicNavigationComponent.h"
#include "Progression/Skills/MythicSkillComponent.h"
#include "Rewards/LootScaling.h"
#include "Settings/MythicCombatSettings.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "MythicSkillActions.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Misc/ScopeExit.h"
#include "Misc/MemStack.h"
#include "MassAbilityTargeting.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace {
UAbilitySystemComponent* AbilityASC(AActor* Actor) { return UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Actor); }
AMythicPlayerState* AbilityPlayer(AActor* Actor) {
    if (auto* PS=Cast<AMythicPlayerState>(Actor)) return PS;
    const auto* Pawn=Cast<APawn>(Actor);
    return Pawn ? Pawn->GetPlayerState<AMythicPlayerState>() : nullptr;
}
UMythicStatusRegistry* AbilityStatuses(const UObject* Context) {
    const auto* GI=Context && Context->GetWorld() ? Context->GetWorld()->GetGameInstance() : nullptr;
    return GI ? GI->GetSubsystem<UMythicStatusRegistry>() : nullptr;
}
FGameplayTag AbilityParameter(const TCHAR* Key) { return FGameplayTag::RequestGameplayTag(FName(Key),false); }
}

UWorld *UMythicGA_AbilityWindow::GetWorld() const {
    const auto *Skills = GetSkillComponent();
    return Skills ? Skills->GetWorld() : nullptr;
}

UMythicSkillComponent *UMythicGA_AbilityWindow::GetSkillComponent() const {
    return Cast<UMythicSkillComponent>(GetOuter());
}

APawn *UMythicGA_AbilityWindow::CurrentPawn() const {
    const auto *Skills = GetSkillComponent();
    const auto *Player = Skills ? Cast<AMythicPlayerState>(Skills->GetOwner()) : nullptr;
    return Player ? Player->GetPawn() : nullptr;
}

UAbilitySystemComponent *UMythicGA_AbilityWindow::SourceSystem() const {
    return AbilityASC(ActivePress ? WindowAvatar.Get() : CurrentPawn());
}

bool UMythicGA_AbilityWindow::IsAuthority() const {
    const auto *Skills = GetSkillComponent();
    return Skills && Skills->GetOwner() && Skills->GetOwner()->HasAuthority();
}

bool UMythicGA_AbilityWindow::IsEquipped() const {
    const auto *Skills = GetSkillComponent();
    return Skills && Skills->IsReady() && Skills->GetWindow(Slot) == this && Skills->GetSkillInSlot(Slot) == Skill
        && Skills->IsSlotUnlocked(Slot) && Skills->IsSkillUnlocked(Skill);
}

FGameplayEffectContextHandle UMythicGA_AbilityWindow::MakeEffectContext() const {
    auto *System = SourceSystem();
    if (!System) return {};
    auto Result = System->MakeEffectContext();
    if (auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Result)) {
        Context->AddSourceObject(Skill);
        Context->DamageOrigin = MythicEffectOrigin::Classify(nullptr, Skill);
        Context->SourceActivationId = ActivationId;
        Context->SetReactions(CurrentReactions);
    }
    return Result;
}

FGameplayEffectSpecHandle UMythicGA_AbilityWindow::MakeEffect(TSubclassOf<UGameplayEffect> Effect) const {
    auto *System = SourceSystem();
    if (!System || !Effect) return {};
    auto Spec = System->MakeOutgoingSpec(Effect, CastLevel, MakeEffectContext());
    if (Spec.IsValid()) Spec.Data->CapturedSourceTags.GetSpecTags().AppendTags(Classification);
    return Spec;
}

bool UMythicGA_AbilityWindow::AdjustOwnerStamina(float Delta) {
    auto *Life = IsWindowAuthority() ? UMythicLifeComponent::FindHealthComponent(WindowAvatar.Get()) : nullptr;
    return Life && Life->AdjustStamina(Delta);
}

bool UMythicGA_AbilityWindow::IsWindowAuthority() const {
    return bCommitted && !bCleaned && IsAuthority() && WindowAvatar.Get() == CurrentPawn() && CheckTargetIncarnation(WindowAvatar.Get());
}
bool UMythicGA_AbilityWindow::CheckTargetIncarnation(AActor* Actor,bool bRetain) const {
    if (!IsValid(Actor) || InvalidatedActors.Contains(Actor)) return false;
    const auto* Husk = Cast<AMythicNpcHusk>(Actor);
    if (const auto* Retained = RetainedActors.Find(Actor)) {
        if (Husk) return Retained->Activation != 0 && Retained->Activation == Husk->GetActivation();
        return Retained->Presentation.IsValid() && Retained->Presentation->RepresentsInstance(Retained->Instance);
    }
    if (Husk) {
        if (!Husk->GetActivation()) return false;
        if (!bRetain) return true;
        RetainedActors.Add(Actor).Activation = Husk->GetActivation();
        return true;
    }
    auto* Presentation=Actor->FindComponentByClass<UMythicEntityPresentationComponent>();
    if (!Presentation) return true;
    const auto Instance=Presentation->GetPresentationInstance(); if (!Instance.IsValid()) return false;
    if (!bRetain) return true;
    FRetainedActor Record; Record.Presentation=Presentation; Record.Instance=Instance;
    auto* Mutable=const_cast<UMythicGA_AbilityWindow*>(this);
    Record.Deactivated=Presentation->OnPresentationDeactivated.AddWeakLambda(Mutable,[Mutable,Target=TWeakObjectPtr<AActor>(Actor)](UMythicEntityPresentationComponent&,const FMythicEntityPresentationInstance&) {
        Mutable->InvalidatedActors.Add(Target);
        if (Target == Mutable->WindowAvatar) { Mutable->AbortCast(); return; }
        FMythicAbilitySignal Signal; Signal.Actor=Target.Get(); Signal.Target=Target.Get(); Mutable->DispatchSignal(TEXT("Target.Invalidated"),Signal);
    });
    RetainedActors.Add(Actor,Record); return true;
}
static float ResolveSkillNumber(const UMythicSkillDefinition &Definition, const FMythicAbilityNumber &Number, TConstArrayView<int32> Active) {
    double Value = Number.Value;
    for (int32 Index : Active) Value += Definition.Modifiers[Index].NumberDeltas.FindRef(Number.Key);
    return FMath::IsFinite(Value) ? FMath::Clamp(static_cast<float>(Value), Number.Minimum, Number.Maximum) : Number.Value;
}

void UMythicGA_AbilityWindow::ResolveSnapshot() {
    Numbers.Reset(); Parameters.Reset(); ActionProfiles.Reset(); ActionGroups.Reset(); ActionSources.Reset(); Flags.Reset(); Classification.Reset();
    const auto* Definition=GetSkillDefinition(); const auto* Skills=GetSkillComponent();
    if (!Definition || !Skills) return;
    Flags=Definition->BehaviorFlags;
    Classification=Skills->GetEffectiveClassification(Definition);
    // Gaining a mastery level on release must not change the damage of the cast that earned it.
    CastLevel = Skills->GetSkillLevel(Definition);
    const auto Active = Skills->GetActiveModifiers(Definition);
    for (const auto &N : Definition->Numbers) Numbers.Add(N.Key, ResolveSkillNumber(*Definition, N, Active));
    for (const auto& Parameter:Definition->Parameters) {
        double Value=Parameter.Value;
        for (int32 Index : Active) Value+=Definition->Modifiers[Index].ParameterDeltas.FindRef(Parameter.Name);
        Parameters.Add(Parameter.Name,FMath::IsFinite(Value) ? FMath::Clamp(static_cast<float>(Value),Parameter.Minimum,Parameter.Maximum) : Parameter.Value);
    }
    for (const auto& Action:Definition->Actions) ActionProfiles.Add(Action.ActionId,Action);
    TSet<FName> Overridden;
    for (int32 Index : Active) {
        const auto& Modifier=Definition->Modifiers[Index]; Flags.AppendTags(Modifier.BehaviorFlags);
        for (const auto& Action:Modifier.ActionOverrides) {
            // Conflicting action rewrites fail closed, independent of authored row order.
            if (Overridden.Contains(Action.ActionId)) ActionProfiles.Remove(Action.ActionId);
            else if (ActionProfiles.Contains(Action.ActionId)) ActionProfiles[Action.ActionId]=Action;
            Overridden.Add(Action.ActionId);
        }
    }
}
float UMythicGA_AbilityWindow::GetAbilityNumber(FGameplayTag Key,float Fallback) const {
    if (IsActive()) {
        if (const float *Number = Numbers.Find(Key)) return *Number;
    } else if (Skill) {
        // Cost previews can run before the first cast and after changing modifiers.
        for (const auto &Number : Skill->Numbers)
            if (Number.Key == Key) return ResolveSkillNumber(*Skill, Number, GetSkillComponent()->GetActiveModifiers(Skill));
    }
    return FMath::IsFinite(Fallback) ? Fallback : 0;
}
bool UMythicGA_AbilityWindow::HasAbilityFlag(FGameplayTag Tag) const { return Tag.IsValid() && Flags.HasTagExact(Tag); }
FVector UMythicGA_AbilityWindow::GetAimDirection() const {
    if (!ActivationAim.IsNearlyZero()) return ActivationAim;
    const auto* Pawn=Cast<APawn>(WindowAvatar.Get());
    return Pawn ? Pawn->GetBaseAimRotation().Vector().GetSafeNormal() : FVector::ForwardVector;
}
FVector UMythicGA_AbilityWindow::GetMovementIntentDirection(bool bBackwardWhenNeutral) const {
    return !ActivationMovement.IsNearlyZero() ? ActivationMovement : ActivationFacing*(bBackwardWhenNeutral ? -1.0 : 1.0);
}
float UMythicGA_AbilityWindow::GetWindowElapsed() const { return GetWorld() ? FMath::Max(0.0,GetWorld()->GetTimeSeconds()-StartTime) : 0; }
float UMythicGA_AbilityWindow::ResolveIntentRange() const {
    const float Fallback = GetAbilityNumber(AbilityParameter(TEXT("Ability.Parameter.Range")), IntentRange);
    return GetDefault<UMythicCombatSettings>()->AbilityQueries.ClampRadius(GetAbilityParameter(TEXT("Range"), Fallback));
}

bool UMythicGA_AbilityWindow::CheckWindupTarget() const {
    const auto *Avatar = WindowAvatar.Get();
    if (!Avatar) return false;
    if (WindupSeconds == 0.f || IntentTarget.Actor.Get() == Avatar) return true;
    // A new occupant of the same slot must not inherit this attack.
    if (ResolvedIntent == EMythicAbilityIntent::Hostile || ResolvedIntent == EMythicAbilityIntent::Party) {
        AActor *Body;
        FVector Point;
        return ValidateRecipient(IntentTarget, ResolvedIntent == EMythicAbilityIntent::Party, true, Body, Point)
            && FVector::DistSquared(Avatar->GetActorLocation(), Point) <= FMath::Square(ResolveIntentRange());
    }
    FVector Ground;
    return ValidateAbilityGroundPoint(Origin, Ground);
}

bool UMythicGA_AbilityWindow::ResolveIntent() {
    AActor* Avatar=WindowAvatar.Get(); if (!Avatar || !GetWorld()) return false;
    Origin=Avatar->GetActorLocation(); IntentTarget=FMythicAbilityRecipient(Avatar);
    const auto Intent = ResolvedIntent;
    const float Range = ResolveIntentRange();
    if (Intent==EMythicAbilityIntent::Self) return true;
    if (Intent==EMythicAbilityIntent::Hostile) return ResolveHostileIntent(Range);
    if (Intent==EMythicAbilityIntent::Party) {
        const auto &Bounds = GetDefault<UMythicCombatSettings>()->AbilityQueries;
        FMythicAbilityQuery Query;
        Query.Radius = Range;
        Query.MaxTargets = 1;
        Query.AngleDegrees = Bounds.PartyAngle;
        Query.bParty = true;
        for (const auto &Target : QueryAbilityRecipients(Query, Origin, GetAimDirection())) {
            if (Target.Actor.Get() != Avatar && FVector::DistSquared(Origin, GetRecipientLocation(Target)) <= FMath::Square(Range)) {
                IntentTarget = Target;
                break;
            }
        }
        return true;
    }
    FVector Eye; FRotator Rotation; Avatar->GetActorEyesViewPoint(Eye,Rotation);
    const FVector End=Eye+GetAimDirection()*Range;
    FCollisionQueryParams Params(SCENE_QUERY_STAT(AbilityIntent),false,Avatar); FHitResult Hit;
    const bool HitView=GetWorld()->LineTraceSingleByChannel(Hit,Eye,End,ECC_Visibility,Params);
    const FVector Point=HitView ? Hit.ImpactPoint : End;
    if (!GetWorld()->LineTraceSingleByChannel(Hit,Point+FVector(0,0,150),Point-FVector(0,0,1500),ECC_WorldStatic,Params)) return false;
    if (FVector::DistSquared(Avatar->GetActorLocation(),Hit.ImpactPoint)>FMath::Square(Range+200)) return false;
    Origin=Hit.ImpactPoint; IntentTarget = {}; return true;
}
bool UMythicGA_AbilityWindow::ValidateAbilityIntent_Implementation() { return true; }
bool UMythicGA_AbilityWindow::ValidateAbilityGroundPoint(FVector Point,FVector& GroundPoint) const {
    GroundPoint=FVector::ZeroVector;
    AActor* Avatar=WindowAvatar.Get();
    if (!Avatar || !GetWorld() || Point.ContainsNaN()) return false;
    const float Range = ResolveIntentRange();
    if (FVector::DistSquared(Avatar->GetActorLocation(),Point)>FMath::Square(Range+200)) return false;
    FHitResult Ground; FCollisionQueryParams Params(SCENE_QUERY_STAT(AbilityGroundValidation),false,Avatar);
    if (!GetWorld()->LineTraceSingleByChannel(Ground,Point+FVector(0,0,150),Point-FVector(0,0,350),ECC_WorldStatic,Params) || Ground.ImpactNormal.Z<0.5f) return false;
    // The aim ray may clear a ridge that blocks a lower ray from the centre of the capsule.
    FVector Eye;
    FRotator Facing;
    Avatar->GetActorEyesViewPoint(Eye, Facing);
    FHitResult Obstacle;
    GroundPoint = Ground.ImpactPoint;
    return !GetWorld()->LineTraceSingleByChannel(Obstacle, Eye, Ground.ImpactPoint + FVector(0,0,20), ECC_Visibility, Params)
        || FVector::DistSquared(Obstacle.ImpactPoint,Ground.ImpactPoint)<FMath::Square(50.0f);
}
void UMythicGA_AbilityWindow::ResolveActivationTags(const UAbilitySystemComponent &System, const FGameplayTagContainer &Tags,
        FGameplayTagContainer &Required, FGameplayTagContainer &Blocked) const {
    Required = ActivationRequiredTags;
    Blocked = ActivationBlockedTags;
    const auto *Source = Cast<UMythicAbilitySystemComponent>(&System);
    if (Source && Source->AbilityTagRelationshipMapping)
        Source->AbilityTagRelationshipMapping->GetRequiredAndBlockedActivationTags(Tags, &Required, &Blocked);
}

bool UMythicGA_AbilityWindow::MeetsRequirements(const UAbilitySystemComponent &System) const {
    const auto *Avatar = CurrentPawn();
    const auto *Life = UMythicLifeComponent::FindHealthComponent(Avatar);
    if (!Life || Life->IsDead() || Life->IsDowned() || System.GetAvatarActor() != Avatar
        || System.HasMatchingGameplayTag(GAS_INPUT_BLOCKED) || System.HasMatchingGameplayTag(GAS_DEBUFF_STUNNED)
        || System.HasMatchingGameplayTag(GAS_DEBUFF_FROZEN)) return false;
    const auto &Tags = IsActive() ? Classification : GetSkillComponent()->GetEffectiveClassification(Skill);
    if (System.AreAbilityTagsBlocked(Tags)) return false;
    FGameplayTagContainer Required, Blocked;
    ResolveActivationTags(System, Tags, Required, Blocked);
    return System.HasAllMatchingGameplayTags(Required) && !System.HasAnyMatchingGameplayTags(Blocked);
}

bool UMythicGA_AbilityWindow::QuoteCosts(FMythicAbilityPayment &Price, FGameplayTagContainer *Failure) const {
    auto *Pawn = CurrentPawn();
    if (!Pawn) return false;
    Price.Life = UMythicLifeComponent::FindHealthComponent(Pawn);
    Price.Owner = Pawn->GetController();
    Price.Ability = this;
    Price.Source = Skill;
    Price.Level = IsActive() ? CastLevel : GetSkillComponent()->GetSkillLevel(Skill);
    return Price.Collect(AdditionalCosts, true, Failure);
}

bool UMythicGA_AbilityWindow::CanStart(double *SecondsUntilCostChanges, FGameplayTagContainer *Failure) const {
    if (SecondsUntilCostChanges) *SecondsUntilCostChanges = 0.;
    if (IsActive() || UtilityCallbackDepth || !IsEquipped() || GetSkillComponent()->GetCooldownRemaining(Skill) > 0.f) return false;
    const auto *System = AbilityASC(CurrentPawn());
    if (!System || !MeetsRequirements(*System)) return false;
    FMythicAbilityPayment Price;
    if (!QuoteCosts(Price, Failure)) return false;
    if (SecondsUntilCostChanges) *SecondsUntilCostChanges = Price.SecondsUntilChange();
    return Price.CanPay(Failure);
}

float UMythicGA_AbilityWindow::ResolveCooldownSeconds(float BaseSeconds,const UAbilitySystemComponent* ASC) const {
    const float Delta=GetAbilityNumber(AbilityParameter(TEXT("Ability.Parameter.CooldownDelta")),0);
    const float Adjusted=BaseSeconds+Delta;
    return FMath::Max(0.f,FMath::IsFinite(Adjusted) ? Adjusted : BaseSeconds) * (1.f - UMythicLifeComponent::EffectiveCooldownReduction(ASC));
}
bool UMythicGA_AbilityWindow::CaptureIntent(FMythicAbilityIntentTargetData &Intent) const {
    auto *Pawn = CurrentPawn();
    if (!Pawn) return false;
    auto *Controller = Pawn->GetController();
    // Input is sampled after the movement callbacks. Last frame's direction can still point forward after release.
    FVector Movement = Pawn->GetPendingMovementInputVector().GetSafeNormal2D();
    if (Movement.IsNearlyZero() && Controller) {
        if (const auto *Navigation = Controller->FindComponentByClass<UMythicNavigationComponent>())
            Navigation->TryGetCurrentCommandDirection(Pawn, Movement);
    }
    Intent.MovementDirection = Movement;
    FVector Aim = Pawn->GetBaseAimRotation().Vector().GetSafeNormal();
    if (auto *PC = Cast<AMythicPlayerController>(Controller); bRequiresCameraAim && PC && PC->GetLocalPlayer()) {
        const float Range = ResolveIntentRange();
        if (!PC->AbilityIntentComponent || !PC->AbilityIntentComponent->TryCaptureAimDirection(Range, Aim)) return false;
        if (ResolvedIntent == EMythicAbilityIntent::Hostile) {
            if (auto *Utility = PC->FindComponentByClass<UMythicCombatUtilityComponent>()) {
                FVector LockedAim;
                if (Utility->TryGetLockedAimDirection(Range, LockedAim)) Aim = LockedAim;
            }
        }
    }
    Intent.AimDirection = Aim;
    return Intent.HasValidDirections();
}

bool UMythicGA_AbilityWindow::StartCast(uint32 Press, const FMythicAbilityIntentTargetData *RemoteIntent) {
    if (!CanStart()) return false;
    auto *Clock = UWorld::GetSubsystem<UMythicClockSubsystem>(GetWorld());
    if (!Clock) return false;
    ResolveSnapshot();
    ResolvedIntent = InitialIntent;
    for (const auto &Override : IntentOverrides) if (HasAbilityFlag(Override.Key)) { ResolvedIntent = Override.Value; break; }
    FMythicAbilityIntentTargetData Intent;
    if (RemoteIntent) {
        if (!RemoteIntent->HasValidDirections()) return false;
        Intent = *RemoteIntent;
    } else if (!CaptureIntent(Intent)) return false;

    WindowAvatar = CurrentPawn();
    if (!CheckTargetIncarnation(WindowAvatar.Get())) return false;
    bCleaned = bEnding = bCommitted = bSequenceStarted = bLifecycleEnded = false;
    ActivePress = Press;
    StaminaPaid = 0.f;
    ActivationId = FGuid::NewGuid();
    ActivationAim = FVector(Intent.AimDirection).GetSafeNormal();
    ActivationMovement = FVector(Intent.MovementDirection).GetSafeNormal2D();
    ActivationFacing = WindowAvatar->GetActorForwardVector().GetSafeNormal2D();
    Origin = WindowAvatar->GetActorLocation();
    IntentTarget = {};
    StartTime = GetWorld()->GetTimeSeconds();
    Visited.Reset();
    LootReceipts.Reset();
    CurrentReactions = {};
    bHasReactionLineage = true;
    MovementLineage = {};
    RemainingBudgets = Budgets;

    const auto Timeline = Clock->SkillActions();
    Schedule = Timeline;
    const bool bServer = IsAuthority();
    if (!bServer) GetSkillComponent()->ServerPressSkill(Slot, Binding, Press, 0, Intent);
    if ((bServer && !ResolveIntent()) || !Timeline->Start(*this)) {
        if (ActivePress == Press) InterruptInput();
    } else if (IsActive() && ActivePress == Press) {
        GetSkillComponent()->OnSkillsChanged.Broadcast();
    }
    return true;
}

void UMythicGA_AbilityWindow::InterruptInput() {
    if (!IsActive() || bEnding) return;
    if (!IsAuthority()) GetSkillComponent()->ServerCancelSkill(Slot, Binding, ActivePress);
    AbortCast();
}

void UMythicGA_AbilityWindow::AbortCast() {
    if (!bCleaned && !bEnding) FinishCast(true);
}

void UMythicGA_AbilityWindow::BeginPredictedSequence() {
    if (bCleaned || bEnding || IsAuthority() || !CurrentPawn() || !CurrentPawn()->IsLocallyControlled()) return;
    StartTime = GetWorld()->GetTimeSeconds();
    TGuardValue<bool> Prediction(bPredictingMotion, true);
    OnPredictedWindowStarted();
}

void UMythicGA_AbilityWindow::BeginAuthorityWindow() {
    const FGuid Releasing = ActivationId;
    TGuardValue<int32> NativeCallbacks(UtilityCallbackDepth, UtilityCallbackDepth + 1);
    auto *Skills = GetSkillComponent();
    auto *Definition = GetSkillDefinition();
    if (!IsEquipped() || !CheckWindupTarget() || !CaptureActionSource()
        || !ValidateAbilityIntent() || !ValidatePreparedUtilityEscapes()) {
        if (Releasing == ActivationId) AbortCast();
        return;
    }
    // Blueprint validation can cancel, unequip or replace the avatar.
    if (!IsAwaitingCommit() || Releasing != ActivationId) return;
    auto *System = SourceSystem();
    FMythicAbilityPayment Price;
    if (!System || !IsAuthority() || WindowAvatar.Get() != CurrentPawn() || !CheckTargetIncarnation(WindowAvatar.Get())
        || !IsEquipped() || !MeetsRequirements(*System) || !QuoteCosts(Price) || !Price.Life) {
        AbortCast();
        return;
    }

    const float Seconds = ResolveCooldownSeconds(Definition->CooldownSeconds, System);
    {
        UMythicLifeComponent::FScopedSkillPayment Payment(*Price.Life);
        if (!Skills->TryReleaseSkill(Definition, Seconds, [&] { return Price.Pay(StaminaPaid); })) {
            AbortCast();
            return;
        }
    }
    if (!IsAwaitingCommit() || Releasing != ActivationId) return;
    bCommitted = true;
    if (!IsWindowAuthority()) { AbortCast(); return; }
    Skills->RecordSkillUse(Definition);
    PublishLifecycleEvent(GAS_EVENT_SKILL_BEGIN);
    if (bCleaned || bEnding) return;
    if (bListenForLootCredits) if (auto* Loot=UWorld::GetSubsystem<UMythicLootManagerSubsystem>(GetWorld()))
        LootListener=Loot->OnAbilityLootCredit.AddUObject(this,&ThisClass::HandleLootCredit);
    if (CastCue.IsValid()) PlayAbilityCue(CastCue,Origin,false,nullptr);
    BeginSequence();
}
void UMythicGA_AbilityWindow::BeginSequence() { if (IsWindowAuthority() && !bEnding && !bSequenceStarted) { bSequenceStarted=true; StartTime=GetWorld()->GetTimeSeconds(); OnWindowStarted(); } }
void UMythicGA_AbilityWindow::PublishLifecycleEvent(FGameplayTag EventTag) {
    if (!IsWindowAuthority()) return;
    auto *ASC = SourceSystem();
    if (!ASC || !UMythicAbilitySystemComponent::ObservesEvent(*ASC, EventTag)) return;
    FMythicAbilityQuery Query=LifecycleTargetQuery; Query.bParty=false; Query.MaxTargets=1;
    const FVector CasterLocation=WindowAvatar->GetActorLocation();
    FMythicAbilityRecipient Focus = IntentTarget;
    if (!FMath::IsFinite(Query.Radius) || Query.Radius <= 0 || !FMath::IsFinite(Query.AngleDegrees)) Focus = {};
    else if (!IsValidRecipient(Focus, false, Query.bRequireLOS)
        || FVector::DistSquared(CasterLocation, GetRecipientLocation(Focus)) > FMath::Square(GetDefault<UMythicCombatSettings>()->AbilityQueries.ClampRadius(Query.Radius))) {
        const auto Targets = QueryAbilityRecipients(Query, CasterLocation, GetAimDirection());
        Focus = Targets.IsEmpty() ? FMythicAbilityRecipient{} : Targets[0];
    }
    FGameplayEventData Event;
    Event.EventTag = EventTag;
    Event.Instigator = WindowAvatar.Get();
    Event.ContextHandle = MakeEffectContext();
    Event.InstigatorTags = Classification;
    Event.InstigatorTags.AddTag(GAS_ABILITY_TYPE_SKILL);
    AActor *Body;
    FVector Point;
    if (ResolveRecipient(Focus, Body, Point)) {
        Event.Target = Body;
        if (Body) {
            if (auto *TargetASC = AbilityASC(Body)) TargetASC->GetOwnedGameplayTags(Event.TargetTags);
        } else if (auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Event.ContextHandle)) {
            Context->MassTarget = Focus.Id;
            FHitResult Hit;
            Hit.ImpactPoint = Hit.Location = Point;
            Context->AddHitResult(Hit, true);
            const FMythicStrikeTarget Target(Focus.Entity, Focus.Id);
            MythicCombat::DispatchCombatEvent(*ASC, Event, &Target);
            return;
        }
    }
    ASC->HandleGameplayEvent(EventTag, &Event);
}
bool UMythicGA_AbilityWindow::ScheduleSignal(FName Name, float Delay) {
    const auto Timeline = Schedule.Pin();
    if (!Timeline || !IsWindowAuthority() || bEnding || Name.IsNone()) return false;
    const int32 SignalIndex = DeferredSignals.Add(FDeferredSignal{Name, CaptureSignalLineage()});
    if (Timeline->Notify(*this, Delay, SignalIndex + 1)) return true;
    DeferredSignals.RemoveAt(SignalIndex);
    return false;
}

bool UMythicGA_AbilityWindow::StartMotion(FVector End, float Seconds) {
    auto *Character = Cast<ACharacter>(WindowAvatar.Get());
    auto *Move = Character ? Character->GetCharacterMovement() : nullptr;
    if (!Move || MotionId || bCleaned || bEnding || !(MovementSampleSeconds > 0.f) || !FMath::IsFinite(MovementSampleSeconds)) return false;
    const bool bEscape = PendingUtilityMovement.IsSet();
    const FGuid CastId = ActivationId;
    const auto Id = UMythicTraversalComponent::MoveTo(*Move, bEscape ? TEXT("UtilityEscape") : TEXT("AbilityPath"),
        Character->GetActorLocation(), End, Seconds, bEscape ? EMythicTraversalMotion::GroundEscape : EMythicTraversalMotion::SkillPath);
    if (!Id) return false;
    if (CastId != ActivationId || bCleaned || bEnding || !ScheduleMovementSample(Seconds)) {
        Move->RemoveRootMotionSourceByID(Id);
        return false;
    }
    MotionOwner = Move;
    MotionId = Id;
    return true;
}

void UMythicGA_AbilityWindow::StopMotion() {
    auto *Move = MotionOwner.Get();
    const uint16 Id = MotionId;
    MotionOwner.Reset();
    MotionId = 0;
    if (Move && Id) Move->RemoveRootMotionSourceByID(Id);
}

bool UMythicGA_AbilityWindow::ScheduleMovementSample(float Remaining) {
    const auto Timeline = Schedule.Pin();
    const float Delay = IsWindowAuthority() ? FMath::Min(MovementSampleSeconds, Remaining) : Remaining;
    return Timeline && Timeline->Notify(*this, Delay, 0);
}

void UMythicGA_AbilityWindow::AdvanceMotion() {
    if (!MotionId || bEnding) return;
    auto *Move = MotionOwner.Get();
    const float Remaining = Move ? UMythicTraversalComponent::RemainingMotion(*Move, MotionId) : 0.f;
    const auto CastId = ActivationId;
    SampleMovement();
    if (CastId != ActivationId || bEnding || !MotionId) return;
    if (Remaining > 0.f) {
        if (!ScheduleMovementSample(Remaining)) AbortCast();
        return;
    }
    if (!IsWindowAuthority()) {
        StopMotion();
        return;
    }
    WindowAvatar->ForceNetUpdate();
    if (PendingUtilityMovement.IsSet()) {
        const bool bReached = Move && WindowAvatar->GetActorLocation().Equals(PendingUtilityMovement->AdmittedEnd, EscapeArrivalTolerance);
        FinishUtilityMovement(bReached ? EMythicAbilityMovementOutcome::Reached : EMythicAbilityMovementOutcome::Blocked);
    } else {
        HandleMovementFinished();
    }
}

void UMythicGA_AbilityWindow::DeliverStep(int32 Token) {
    const int32 SignalIndex = Token - 1;
    if (!DeferredSignals.IsValidIndex(SignalIndex)) return;
    auto Deferred = MoveTemp(DeferredSignals[SignalIndex]);
    DeferredSignals.RemoveAt(SignalIndex);
    DispatchSignal(Deferred.Name, MoveTemp(Deferred.Context));
}

FMythicAbilitySignal UMythicGA_AbilityWindow::CaptureSignalLineage() const {
    FMythicAbilitySignal Signal;
    Signal.Reactions = CurrentReactions;
    Signal.Generation = CurrentReactions.Num();
    Signal.bHasReactionLineage = bHasReactionLineage;
    return Signal;
}

void UMythicGA_AbilityWindow::DispatchReaction(FName Name, FMythicAbilitySignal &Signal,
        const FMythicGameplayEffectContext *Context, FName Event, const FMythicTerminalKill *TerminalKill) {
    const auto Owner = UMythicCombatRelationshipLibrary::ResolveEntityId(Signal.Actor);
    auto Other = Signal.TargetId;
    if (!Other.IsValid() || Other == Owner) {
        Other = Signal.Source ? UMythicCombatRelationshipLibrary::ResolveEntityId(Signal.Source)
            : Context ? Context->StatusSource : FMythicEntityId{};
    }
    Signal.bHasReactionLineage = Context != nullptr;
    Signal.Reactions = Context ? Context->GetReactions() : CurrentReactions;
    ExtendReaction(Name, Signal, Owner, Other, Event, TerminalKill);
}

void UMythicGA_AbilityWindow::ExtendReaction(FName Name, FMythicAbilitySignal &Signal, const FMythicEntityId &Owner,
        const FMythicEntityId &Other, FName Event, const FMythicTerminalKill *TerminalKill) {
    Signal.Generation = Signal.Reactions.Num();
    if (!Signal.Reactions.TryAppend({Owner, Other, {ActivationId, Name}, Event})) return;
    DispatchSignal(Name, MoveTemp(Signal), TerminalKill);
}

void UMythicGA_AbilityWindow::DispatchSignal(FName Name, FMythicAbilitySignal Signal, const FMythicTerminalKill *TerminalKill) {
    if (!IsWindowAuthority() || !bSequenceStarted || bEnding) return;
    Signal.Name = Name;
    const FGuid Serial = ActivationId;
    const auto Previous = CurrentReactions;
    const bool bPreviousLineage = bHasReactionLineage;
    CurrentReactions = Signal.Reactions;
    bHasReactionLineage = Signal.bHasReactionLineage;
    ON_SCOPE_EXIT {
        if (Serial == ActivationId && !bCleaned) {
            CurrentReactions = Previous;
            bHasReactionLineage = bPreviousLineage;
        }
    };
    TGuardValue<const FMythicTerminalKill *> Scope(CurrentTerminalKill, TerminalKill);
    OnWindowSignal(Name, Signal);
}
bool UMythicGA_AbilityWindow::TrySpendAbilityBudget(FName Key,int32 Count) {
    if (!IsWindowAuthority() || Count<=0) return false;
    int32* Remaining=RemainingBudgets.Find(Key);
    if (!Remaining || *Remaining<Count) return false;
    *Remaining-=Count; return true;
}
bool UMythicGA_AbilityWindow::TryVisitAbilityTarget(FName Key,AActor* Target,int32 Maximum) {
    if (!IsWindowAuthority() || Key.IsNone() || Maximum < 0) return false;
    const bool bTerminalVisit = CurrentTerminalKill && CurrentTerminalKill->IsSameVictim(Target);
    if (!bTerminalVisit && !CheckTargetIncarnation(Target)) return false;
    const FRetainedActor* Retained = RetainedActors.Find(Target);
    const FVisitedTarget Visit{Target, bTerminalVisit ? CurrentTerminalKill->Instance
        : Retained ? Retained->Instance : FMythicEntityPresentationInstance(),
        bTerminalVisit ? CurrentTerminalKill->Activation : Retained ? Retained->Activation : 0};
    auto& Set=Visited.FindOrAdd(Key);
    if ((Maximum > 0 && Set.Num() >= Maximum) || Set.Contains(Visit)) return false;
    Set.Add(Visit); return true;
}
void UMythicGA_AbilityWindow::ClearAbilityVisitedSet(FName Key) { if (IsWindowAuthority()) Visited.Remove(Key); }
float UMythicGA_AbilityWindow::GetAbilityMaxHealth(AActor* Target) const { const auto* ASC=CheckTargetIncarnation(Target) ? AbilityASC(Target) : nullptr; const auto* Life=ASC ? ASC->GetSet<UMythicAttributeSet_Life>() : nullptr; return Life ? Life->GetMaxHealth() : 0; }
float UMythicGA_AbilityWindow::GetAbilityHealthFraction(AActor* Target) const { const auto* ASC=CheckTargetIncarnation(Target) ? AbilityASC(Target) : nullptr; const auto* Life=ASC ? ASC->GetSet<UMythicAttributeSet_Life>() : nullptr; return Life && Life->GetMaxHealth()>0 ? FMath::Clamp(Life->GetHealth()/Life->GetMaxHealth(),0.0f,1.0f) : 1; }
bool UMythicGA_AbilityWindow::IsValidAbilityTarget(AActor* Target,bool bParty,bool bRequireLOS) const {
    return IsValidRecipient(FMythicAbilityRecipient(Target), bParty, bRequireLOS);
}

bool UMythicGA_AbilityWindow::EligibleActor(AActor *Target, bool bParty, float *OutHealthFraction) const {
    AActor *Avatar = WindowAvatar.Get();
    const auto *ASC = AbilityASC(Target);
    if (!ASC || ASC->GetAvatarActor() != Target) return false;
    const auto *Life = UMythicLifeComponent::FindHealthComponent(Target);
    if (!Life || Life->IsDead() || Life->IsDowned()) return false;
    const auto *Vitals = ASC->GetSet<UMythicAttributeSet_Life>();
    const float Health = Vitals ? Vitals->GetHealth() : 0.f;
    if (!(Health > 0.f)) return false;
    if (!(bParty ? UMythicCombatRelationshipLibrary::IsAbilityPartyMember(Avatar, Target)
                 : UMythicCombatRelationshipLibrary::IsHostileForAbilityEffects(Avatar, Target))) return false;
    if (OutHealthFraction) {
        const float Max = Vitals->GetMaxHealth();
        *OutHealthFraction = Max > 0.f ? Health / Max : 1.f;
    }
    return true;
}

FMythicAbilityRecipient::FMythicAbilityRecipient(AActor *Target)
    : Actor(Target), Id(UMythicCombatRelationshipLibrary::ResolveEntityId(Target)) {}

FMythicAbilityRecipient::FMythicAbilityRecipient(const FMythicCombatQueryHit &Hit)
    : Actor(Hit.Actor), Id(Hit.EntityId) {
    if (Hit.MassEntity.IsSet() && (!Actor.IsValid() || Actor->IsA<AMythicNpcHusk>())) {
        Entity = Hit.MassEntity;
        Actor.Reset();
    }
}

bool FMythicAbilityRecipient::Precedes(const FMythicAbilityRecipient &Other) const {
    const FName Name = Actor.IsValid() ? Actor->GetFName() : NAME_None;
    const FName OtherName = Other.Actor.IsValid() ? Other.Actor->GetFName() : NAME_None;
    if (Name != OtherName) return Name.LexicalLess(OtherName);
    if (Id.GetAuthorityGuid() != Other.Id.GetAuthorityGuid()) return Id.GetAuthorityGuid() < Other.Id.GetAuthorityGuid();
    return Id.GetDomain() < Other.Id.GetDomain();
}

bool UMythicGA_AbilityWindow::ResolveRecipient(const FMythicAbilityRecipient &Target, AActor *&Actor, FVector &Point, bool bRetain) const {
    auto *World = GetWorld();
    if (!World) return false;
    Actor = Target.Actor.Get();
    if (Target.IsMass()) {
        auto *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
        FMythicCombatCapsule Capsule;
        if (!Living || !FMythicStrikeTarget(Target.Entity, Target.Id).Resolve(*World, Capsule)) return false;
        // Only read a body that already owns the state. Looking at an NPC never requests one.
        Actor = Living->FindHusk(Target.Entity);
        if (!Actor) {
            Point = Capsule.Center;
            return true;
        }
    }
    if (!CheckTargetIncarnation(Actor, bRetain) || Actor->GetWorld() != World || Actor->IsActorBeingDestroyed()
        || (Target.Id.IsValid() && UMythicCombatRelationshipLibrary::ResolveEntityId(Actor) != Target.Id)) return false;
    Point = Actor->GetActorLocation();
    return !Point.ContainsNaN();
}

AActor *UMythicGA_AbilityWindow::GetWindowTarget() const {
    AActor *Actor;
    FVector Point;
    return ResolveRecipient(IntentTarget, Actor, Point) ? Actor : nullptr;
}

FVector UMythicGA_AbilityWindow::GetRecipientLocation(const FMythicAbilityRecipient &Recipient) const {
    AActor *Actor;
    FVector Point;
    return ResolveRecipient(Recipient, Actor, Point) ? Point : FVector::ZeroVector;
}

bool UMythicGA_AbilityWindow::HasRecipientStatus(const FMythicAbilityRecipient &Recipient, FGameplayTag Status) const {
    AActor *Actor;
    FVector Point;
    if (!ResolveRecipient(Recipient, Actor, Point)) return false;
    if (Actor) return HasAbilityStatus(Actor, Status);
    const auto *Registry = AbilityStatuses(this);
    const auto *Definition = Registry ? Registry->FindStatus(Status) : nullptr;
    FGameplayTagContainer States;
    const auto *Living = GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    return Living && Living->ReadBodyStates(Recipient.Entity, Recipient.Id, States)
        && States.HasTag(Definition ? Definition->GrantedStateTag : Status);
}

bool UMythicGA_AbilityWindow::EligibleRecipient(const FMythicAbilityRecipient &Target, AActor *Actor, bool bParty, float *Health) const {
    if (!WindowAvatar.IsValid()) return false;
    if (Actor) return EligibleActor(Actor, bParty, Health);
    const auto *World = GetWorld();
    const auto *Mass = World->GetSubsystem<UMassEntitySubsystem>();
    if (!Mass) return false;
    const auto *Row = Mass->GetEntityManager().GetFragmentDataPtr<FMythicConditionFragment>(Target.Entity);
    if (!Row || !Row->Values.Life.IsAlive()) return false;
    const auto &State = Row->Values;
    if (State.Subject.IsValid() && (State.Subject != Target.Id || !State.IsSet())) return false;
    if (Health) *Health = State.MaxHealth > 0.f ? State.Health.Value / State.MaxHealth : 1.f;
    const auto Source = UMythicCombatRelationshipLibrary::ResolveEntityId(WindowAvatar.Get());
    return bParty ? UMythicCombatRelationshipLibrary::IsAbilityPartyMember(World, Source, Target.Id)
                  : UMythicCombatRelationshipLibrary::IsHostileForAbilityEffects(World, Source, Target.Id);
}

bool UMythicGA_AbilityWindow::ValidateRecipient(const FMythicAbilityRecipient &Target, bool bParty, bool bRequireLOS,
        AActor *&Actor, FVector &Point) const {
    if (!ResolveRecipient(Target, Actor, Point) || !EligibleRecipient(Target, Actor, bParty)) return false;
    return !bRequireLOS || FMythicCombatQueryResolver::HasLineOfSight(*GetWorld(), WindowAvatar->GetActorLocation(),
        Point, WindowAvatar.Get(), Actor, true);
}

bool UMythicGA_AbilityWindow::IsValidRecipient(const FMythicAbilityRecipient &Recipient, bool bParty, bool bRequireLOS) const {
    AActor *Actor;
    FVector Point;
    return ValidateRecipient(Recipient, bParty, bRequireLOS, Actor, Point);
}

TArray<FMythicAbilityRecipient> UMythicGA_AbilityWindow::QueryAbilityRecipients(FMythicAbilityQuery Query, FVector QueryOrigin, FVector Direction) const {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCombat_QueryAbilityTargets);
    TArray<FMythicAbilityRecipient> Result;
    AActor *Avatar = WindowAvatar.Get();
    if (!IsAuthority() || !Avatar || QueryOrigin.ContainsNaN() || Direction.ContainsNaN()
        || !FMath::IsFinite(Query.Radius) || Query.Radius <= 0 || !FMath::IsFinite(Query.AngleDegrees) || Query.MaxTargets < 0) return Result;
    const auto &Bounds = GetDefault<UMythicCombatSettings>()->AbilityQueries;
    if (!Bounds.InReach(Origin, QueryOrigin)) return Result;
    const float Radius = Bounds.ClampRadius(Query.Radius);
    UWorld *World = GetWorld();
    if (!World) return Result;

    const float RadiusSquared = FMath::Square(Radius);
    Direction = Direction.GetSafeNormal();
    if (Query.bHorizontalArc) Direction = FVector(Direction.X, Direction.Y, 0).GetSafeNormal();
    const bool bCone = Query.AngleDegrees < 360.f && !Direction.IsNearlyZero();
    const float Cosine = bCone ? FMath::Cos(FMath::DegreesToRadians(FMath::Max(Query.AngleDegrees, 0.f) * 0.5f)) : 0.f;

    FMythicCombatQueryFilter Filter;
    Filter.SourceActor = Avatar;
    Filter.SourceEntityId = UMythicCombatRelationshipLibrary::ResolveEntityId(Avatar);
    Filter.ObjectQueryParams = FCollisionObjectQueryParams(ECC_Pawn);
    Filter.bIncludeMassEntities = true;
    Filter.bIncludeActors = true;
    Filter.bRequireAbilityTarget = true;
    Filter.bCallerRanksSphere = true;
    Filter.bExcludeSource = !Query.bPrioritizeSelf;
    Filter.bExcludeDead = true;
    Filter.bExcludeDowned = true;
    Filter.bFilterByHarm = false;
    Filter.bRequireLineOfSight = false;
    Filter.bUseCone = bCone;
    Filter.bHorizontalCone = Query.bHorizontalArc;
    Filter.ConeDirection = Direction;
    Filter.ConeCosine = Cosine;

    TArray<FMythicCombatQueryHit> Found;
    FMythicCombatQueryResolver::QuerySphere(*World, QueryOrigin, Radius, Filter, Found);
    if (Found.IsEmpty()) return Result;

    struct FCandidate {
        FMythicAbilityRecipient Target;
        double DistanceSquared;
        float HealthFraction;
        bool bSelf;

        bool operator<(const FCandidate &Other) const {
            if (bSelf != Other.bSelf) return bSelf;
            if (HealthFraction != Other.HealthFraction) return HealthFraction < Other.HealthFraction;
            if (DistanceSquared != Other.DistanceSquared) return DistanceSquared < Other.DistanceSquared;
            return Target.Precedes(Other.Target);
        }
    };

    FMemMark Mark(FMemStack::Get());
    TArray<FCandidate, TMemStackAllocator<>> Ranked;
    Ranked.Reserve(Found.Num());
    for (const auto &Hit : Found) {
        FMythicAbilityRecipient Target(Hit);
        AActor *Actor;
        FVector Point;
        if (!ResolveRecipient(Target, Actor, Point, false)) continue;
        const FVector Delta = Point - QueryOrigin;
        FCandidate Candidate{Target, Delta.SizeSquared(), 1.f, Query.bPrioritizeSelf && Actor == Avatar};
        if (Candidate.DistanceSquared > RadiusSquared) continue;
        if (bCone) {
            const FVector Arc = Query.bHorizontalArc ? FVector(Delta.X, Delta.Y, 0) : Delta;
            if (!Arc.IsNearlyZero() && FVector::DotProduct(Arc.GetSafeNormal(), Direction) < Cosine) continue;
        }
        if (Query.bLowestHealthFirst && !EligibleRecipient(Target, Actor, Query.bParty, &Candidate.HealthFraction)) continue;
        Ranked.Add(Candidate);
    }

    const int32 Capacity = Query.MaxTargets > 0 ? FMath::Min(Query.MaxTargets, Ranked.Num()) : Ranked.Num();
    Result.Reserve(Capacity);
    TSet<FMythicAbilityRecipient> Chosen;
    Chosen.Reserve(Capacity);
    UE::MassAbilities::VisitRankedTargets(Ranked, Query.MaxTargets, TLess<FCandidate>(), [&](const FCandidate &Entry) {
        const auto &Target = Entry.Target;
        AActor *Actor;
        FVector Point;
        if (Chosen.Contains(Target) || !ResolveRecipient(Target, Actor, Point, false)) return false;
        if (!Query.bLowestHealthFirst && !EligibleRecipient(Target, Actor, Query.bParty)) return false;
        if (Query.bRequireLOS && !FMythicCombatQueryResolver::HasLineOfSight(*World, QueryOrigin, Point, Avatar, Actor, true)) return false;
        if (Actor && !CheckTargetIncarnation(Actor, true)) return false;
        Chosen.Add(Target);
        Result.Add(Target);
        return true;
    });
    return Result;
}

TArray<AActor*> UMythicGA_AbilityWindow::QueryAbilityTargets(FMythicAbilityQuery Query, FVector QueryOrigin, FVector Direction) const {
    TArray<AActor *> Result;
    for (const auto &Target : QueryAbilityRecipients(Query, QueryOrigin, Direction)) {
        AActor *Actor;
        FVector Point;
        if (ResolveRecipient(Target, Actor, Point) && Actor) Result.Add(Actor);
    }
    return Result;
}
FMythicAbilityHealResult UMythicGA_AbilityWindow::ApplyAbilityHeal(AActor* Target,float Amount) {
    if (!IsWindowAuthority() || !HealingEffect || !IsValidAbilityTarget(Target, true, false)
        || !FMath::IsFinite(Amount) || Amount <= 0.f) return {};
    auto *TargetASC = AbilityASC(Target);
    const auto Serial = ActivationId;
    auto Spec = MakeEffect(HealingEffect);
    if (!IsValid(TargetASC) || !Spec.IsValid() || !IsWindowAuthority() || ActivationId != Serial
        || !IsValid(Target) || AbilityASC(Target) != TargetASC || !IsValidAbilityTarget(Target, true, false)) return {};
    Spec.Data->SetSetByCallerMagnitude(GAS_SETBYCALLER_GENERIC, Amount);
    if (!FMythicVitalEffect::TryApplySkill(*TargetASC, *Spec.Data).IsSet()) TargetASC->ApplyGameplayEffectSpecToSelf(*Spec.Data);
    const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Spec.Data->GetContext());
    return Context ? Context->ResolvedHealing : FMythicAbilityHealResult();
}
FGuid UMythicGA_AbilityWindow::GrantOwnedShield(AActor *Target, FName Key, float Amount, float ShieldDuration) {
    return GrantShieldToRecipient(FMythicAbilityRecipient(Target), Key, Amount, ShieldDuration);
}

FGuid UMythicGA_AbilityWindow::GrantShieldToRecipient(const FMythicAbilityRecipient &Recipient, FName Key, float Amount,
                                                    float ShieldDuration) {
    AActor *Actor;
    FVector Point;
    if (!IsWindowAuthority() || !ValidateRecipient(Recipient, true, false, Actor, Point)) return {};
    auto &World = *GetWorld();
    auto *Clock = World.GetSubsystem<UMythicClockSubsystem>();
    if (!Clock) return {};
    const auto Serial = ActivationId;
    const auto Owner = Actor ? MythicMassCombat::Participant(Actor) : MythicMassCombat::Participant(Recipient.Entity);
    if (!Owner.IsValid()) return {};
    FGuid Handle;
    if (Actor) {
        auto *ASC = Cast<UMythicAbilitySystemComponent>(AbilityASC(Actor));
        if (!ASC) return {};
        Handle = ASC->GrantOwnedShield(GetWindowAvatar(), Serial, Key, Amount, ShieldDuration);
        if (Handle.IsValid() && IsWindowAuthority() && Serial == ActivationId && !ShieldListeners.Contains(ASC)) {
            ShieldListeners.Add(ASC, ASC->OnOwnedShieldAbsorbed.AddUObject(this, &ThisClass::HandleShieldAbsorption));
        }
    } else {
        auto *Living = World.GetSubsystem<UMythicLivingWorldSubsystem>();
        auto *Mass = World.GetSubsystem<UMassEntitySubsystem>();
        if (!Living || !Mass) return {};
        auto Notify = MythicMassCombat::FShieldPayment::CreateWeakLambda(this, [this](FGuid Id, float Paid, const auto &Attack) {
            CreditShield(Id, Paid, Attack.Id, Attack.Origin, Attack.Reactions);
        });
        Handle = Living->MassCombat().GrantShield(Mass->GetMutableEntityManager(), {Recipient.Entity, Recipient.Id},
            MythicMassCombat::Participant(GetWindowAvatar()), Serial, Key, Amount, ShieldDuration, MoveTemp(Notify));
    }
    if (!Handle.IsValid()) return {};
    const auto Pool = Clock->SkillActions()->ActiveShields();
    if (!Pool) return {};
    if (!IsWindowAuthority() || ActivationId != Serial) {
        Pool->Remove(Owner, Handle);
        return {};
    }
    ShieldPool = Pool;
    Shields.Add(Handle, FShield{Owner, Recipient});
    return Handle;
}

float UMythicGA_AbilityWindow::GetOwnedShieldRemaining(FGuid Handle) const {
    const auto *Grant = Shields.Find(Handle);
    const auto Pool = ShieldPool.Pin();
    return Pool && Grant ? Pool->Remaining(Grant->Owner, Handle) : 0.f;
}

void UMythicGA_AbilityWindow::RemoveOwnedShield(FGuid Handle) {
    if (!IsWindowAuthority()) return;
    FShield Grant;
    if (!Shields.RemoveAndCopyValue(Handle, Grant)) return;
    if (const auto Pool = ShieldPool.Pin()) Pool->Remove(Grant.Owner, Handle);
}

bool UMythicGA_AbilityWindow::HasAbilityStatus(AActor* Target,FGameplayTag Status) const {
    if (!CheckTargetIncarnation(Target)) return false;
    const auto* Registry=AbilityStatuses(this); const auto* Definition=Registry ? Registry->FindStatus(Status) : nullptr;
    const auto* ASC=AbilityASC(Target); return ASC && ASC->HasMatchingGameplayTag(Definition ? Definition->GrantedStateTag : Status);
}
int32 UMythicGA_AbilityWindow::GetAbilityConditionMask(AActor* Target) const {
    return (HasAbilityStatus(Target,AbilityParameter(TEXT("Status.Type.Burn"))) ? 1:0)
        | (HasAbilityStatus(Target,AbilityParameter(TEXT("Status.Type.Bleed"))) ? 2:0)
        | (HasAbilityStatus(Target,AbilityParameter(TEXT("Status.Type.Poison"))) ? 4:0);
}
int32 UMythicGA_AbilityWindow::CountAbilityConditions(AActor* Target) const { const int32 Mask=GetAbilityConditionMask(Target); return (Mask&1)+((Mask>>1)&1)+((Mask>>2)&1); }
void UMythicGA_AbilityWindow::CleanseAbilityStatuses(AActor* Target,FGameplayTagContainer Allowlist) {
    if (!IsWindowAuthority() || !IsValidAbilityTarget(Target,true,false)) return;
    auto* Registry=AbilityStatuses(this); auto* ASC=AbilityASC(Target); if (!Registry || !ASC) return;
    TSet<TSubclassOf<UGameplayEffect>> Classes;
    for (const auto& Tag:Allowlist) if (const auto* Definition=Registry->FindStatus(Tag))
        if (Definition->EffectToApply && (Tag==AbilityParameter(TEXT("Status.Type.Burn")) || Tag==AbilityParameter(TEXT("Status.Type.Bleed")) || Tag==AbilityParameter(TEXT("Status.Type.Poison")))) Classes.Add(Definition->EffectToApply);
    UMythicStatusRegistry::RemoveMatching(*ASC, [&](const FGameplayEffectSpec &Spec) {
        return Classes.Contains(Spec.Def->GetClass());
    });
}
bool UMythicGA_AbilityWindow::ListenToActor(AActor* Actor,FGameplayTag Event,FName Name) {
    if (!CheckTargetIncarnation(Actor)) return false;
    auto* ASC=AbilityASC(Actor);
    if (!IsWindowAuthority() || !ASC || !Event.IsValid() || Name.IsNone()) return false;
    for (const auto& Existing:Listeners) if (!Existing.bStatus && Existing.ASC==ASC && Existing.Tag==Event) return false;
    const FDelegateHandle Handle=ASC->GenericGameplayEventCallbacks.FindOrAdd(Event).AddUObject(this,&ThisClass::HandleActorEvent,TWeakObjectPtr<AActor>(Actor),Name);
    Listeners.Add({ASC,Event,Handle,false,Name}); return true;
}
bool UMythicGA_AbilityWindow::ListenToStatus(AActor* Actor,FGameplayTag Status,FName Name) {
    if (!CheckTargetIncarnation(Actor)) return false;
    auto* ASC=AbilityASC(Actor); auto* Registry=AbilityStatuses(this); const auto* Definition=Registry ? Registry->FindStatus(Status) : nullptr;
    const FGameplayTag Tag=Definition ? Definition->GrantedStateTag : Status;
    if (!IsWindowAuthority() || !ASC || !Tag.IsValid() || Name.IsNone()) return false;
    for (const auto &Entry : Listeners) if (Entry.bStatus && Entry.ASC == ASC && Entry.Tag == Tag && Entry.Name == Name) return false;
    const FGuid Serial=ActivationId;
    const FDelegateHandle Handle=ASC->RegisterGameplayTagEvent(Tag,EGameplayTagEventType::NewOrRemoved).AddWeakLambda(this,[this,Name,Actor=TWeakObjectPtr<AActor>(Actor),Serial](const FGameplayTag Changed,int32 Count) {
        if (Serial!=ActivationId || !CheckTargetIncarnation(Actor.Get())) return;
        // A raw tag observation has no incoming effect context. Use Event.ApplyStatus for offensive reactions.
        FMythicAbilitySignal Signal;
        Signal.Actor = Actor.Get();
        Signal.Target = Actor.Get();
        Signal.Magnitude = Count;
        Signal.Location = Actor->GetActorLocation();
        DispatchReaction(Name, Signal, nullptr, Changed.GetTagName());
    });
    Listeners.Add({ASC,Tag,Handle,true,Name}); return true;
}
void UMythicGA_AbilityWindow::HandleActorEvent(const FGameplayEventData* Event,TWeakObjectPtr<AActor> Actor,FName Name) {
    if (!Event || !CheckTargetIncarnation(Actor.Get()) || !IsWindowAuthority()) return;
    FMythicAbilitySignal Signal;
    Signal.Actor = Actor.Get();
    const auto* Context=FMythicGameplayEffectContext::ExtractEffectContext(Event->ContextHandle);
    auto* SourceASC=Event->ContextHandle.GetOriginalInstigatorAbilitySystemComponent();
    Signal.Source = SourceASC ? SourceASC->GetAvatarActor() : const_cast<AActor *>(Event->Instigator.Get());
    Signal.Target = const_cast<AActor *>(Event->Target.Get());
    Signal.Magnitude = Event->EventMagnitude;
    const bool bKill = Event->EventTag == GAS_EVENT_KILL;
    const FMythicTerminalKill *Kill = bKill && Context ? Context->GetTerminalKill(*Event) : nullptr;
    if (Signal.Target) Signal.TargetId = UMythicCombatRelationshipLibrary::ResolveEntityId(Signal.Target);
    else if (Context) Signal.TargetId = Context->MassTarget;
    if (bKill) {
        if (!Kill || !Kill->bHostile || Signal.Source != WindowAvatar.Get() || Kill->Source.Get() != Signal.Source) return;
        if (Signal.Target) {
            const FRetainedActor *Retained = RetainedActors.Find(Signal.Target.Get());
            if (!Kill->IsSameVictim(Signal.Target) || (Kill->Presentation.IsValid() && !Kill->Instance.IsValid())
                || (Retained && (Retained->Instance != Kill->Instance || Retained->Activation != Kill->Activation))) return;
        } else if (!Signal.TargetId.IsValid() || Kill->VictimId != Signal.TargetId || !Kill->Victim.IsExplicitlyNull()) {
            return;
        }
    } else if ((Signal.Source && !CheckTargetIncarnation(Signal.Source)) || (Signal.Target && !CheckTargetIncarnation(Signal.Target))) return;
    if (Event->EventTag == GAS_EVENT_DMG_RECEIVED || Event->EventTag == GAS_EVENT_DEATH) {
        Signal.Target = Actor.Get();
        Signal.TargetId = UMythicCombatRelationshipLibrary::ResolveEntityId(Signal.Target);
    }
    if (Context) {
        Signal.Origin = Context->DamageOrigin;
        Signal.ActivationId = Context->SourceActivationId;
        Signal.Generation = Context->GetReactions().Num();
        Signal.bCritical = Context->IsCriticalHit();
    }
    if (Signal.Origin == GAS_HIT_DIRECTWEAPON && Signal.Generation == 0 && Signal.Source == Actor.Get()) {
        Signal.bDirectWeapon = Kill || (Signal.Target
            ? UMythicCombatRelationshipLibrary::IsHostileForAbilityEffects(Signal.Source, Signal.Target)
            : UMythicCombatRelationshipLibrary::IsHostileForAbilityEffects(GetWorld(),
                UMythicCombatRelationshipLibrary::ResolveEntityId(Signal.Source), Signal.TargetId));
    }
    const auto *Hit = Context ? Context->GetHitResult() : nullptr;
    Signal.Location = Kill ? Kill->Location : Signal.Target ? Signal.Target->GetActorLocation()
        : Hit ? FVector(Hit->ImpactPoint) : Actor->GetActorLocation();
    TGuardValue<FGameplayEffectContextHandle> Scoped(CurrentOutgoingContext,
        Event->EventTag == GAS_EVENT_DMG_PRE ? Event->ContextHandle : FGameplayEffectContextHandle());
    DispatchReaction(Name, Signal, Context, Event->EventTag.GetTagName(), Kill);
}
void UMythicGA_AbilityWindow::HandleShieldAbsorption(FGuid Handle, float Amount, const FGameplayEffectContextHandle &Context) {
    const auto *Hit = FMythicGameplayEffectContext::ExtractEffectContext(Context);
    if (!Hit) return;
    const auto *System = Context.GetOriginalInstigatorAbilitySystemComponent();
    const auto Source = Hit->StatusSource.IsValid() ? Hit->StatusSource
        : UMythicCombatRelationshipLibrary::ResolveEntityId(System ? System->GetAvatarActor() : nullptr);
    CreditShield(Handle, Amount, Source, Hit->DamageOrigin, Hit->GetReactions());
}

void UMythicGA_AbilityWindow::CreditShield(FGuid Handle, float Amount, const FMythicEntityId &Source, FGameplayTag OriginTag,
                                          const FMythicReactionPath &Reactions) {
    const auto *Grant = Shields.Find(Handle);
    if (!Grant || OriginTag == GAS_HIT_PERIODIC || !IsWindowAuthority()
        || !UMythicCombatRelationshipLibrary::IsHostileForAbilityEffects(GetWorld(), Source, Grant->Recipient.Id)) return;
    FMythicAbilitySignal Signal;
    Signal.ShieldRecipient = Grant->Recipient;
    Signal.Actor = Signal.Target = Grant->Recipient.Actor.Get();
    Signal.TargetId = Grant->Recipient.Id;
    Signal.Source = MythicCombat::FIncidents::ResolveSource(*GetWorld(), Source);
    Signal.ShieldHandle = Handle;
    Signal.Magnitude = Amount;
    Signal.Origin = OriginTag;
    Signal.bDirectWeapon = OriginTag == GAS_HIT_DIRECTWEAPON && Reactions.Num() == 0;
    Signal.Reactions = Reactions;
    const FName Name = GAS_SIGNAL_SHIELD_ABSORBED.GetTag().GetTagName();
    ExtendReaction(Name, Signal, Signal.TargetId, Source, Name);
}

bool UMythicGA_AbilityWindow::ModifyAbilityOutgoingHit(float Multiplier) {
    auto* Context=FMythicGameplayEffectContext::ExtractEffectContext(CurrentOutgoingContext);
    if (!IsWindowAuthority() || !Context || Context->DamageOrigin!=GAS_HIT_DIRECTWEAPON || Context->ReactionGeneration>0 || !FMath::IsFinite(Multiplier)) return false;
    Context->SetBonusDamageMultiplier(Context->GetBonusDamageMultiplier()*FMath::Clamp(Multiplier,0.0f,2.0f)); return true;
}
void UMythicGA_AbilityWindow::HandleLootCredit(const FMythicLootCreditContext &Credit, FLootTierBonus &Bonus) {
    const auto *PS = AbilityPlayer(WindowAvatar.Get());
    if (!IsWindowAuthority() || !PS || !Credit.CreditedTo.IsValid() || Credit.CreditedTo.Get() != PS->GetPlayerController()
        || !Credit.IsGenuineEnemyDeath() || !Credit.WasHostile() || !Credit.VictimId.IsValid()) return;
    TGuardValue<const FMythicLootCreditContext *> ScopedCredit(CurrentLootCredit, &Credit);
    TGuardValue<FLootTierBonus *> ScopedBonus(CurrentLootBonus, &Bonus);
    FMythicAbilitySignal Signal;
    Signal.Receipt = Credit.Receipt;
    Signal.TargetId = Credit.VictimId;
    Signal.Location = Credit.Location;
    Signal.Source = WindowAvatar.Get();
    if (auto *Body = Credit.Victim.Get(); Body && UMythicCombatRelationshipLibrary::ResolveEntityId(Body) == Credit.VictimId
        && CheckTargetIncarnation(Body)) {
        Signal.Target = Body;
        Signal.Actor = Body;
    }
    const FName Name = GAS_SIGNAL_LOOT_CREDIT.GetTag().GetTagName();
    DispatchReaction(Name, Signal, nullptr, Name);
}
bool UMythicGA_AbilityWindow::TryModifyAbilityLootCredit(FGuid Receipt,float Scale,FName Budget) {
    if (!IsWindowAuthority() || !CurrentLootCredit || !CurrentLootBonus || Receipt!=CurrentLootCredit->Receipt || LootReceipts.Contains(Receipt)
        || !FMath::IsFinite(Scale) || Scale<1 || !TrySpendAbilityBudget(Budget,1)) return false;
    LootReceipts.Add(Receipt); CurrentLootBonus->AbilityDropScale=FMath::Clamp(CurrentLootBonus->AbilityDropScale*Scale,1.0f,1.25f); return true;
}
FActiveGameplayEffectHandle UMythicGA_AbilityWindow::ApplyTrackedAbilityEffect(AActor* Target,TSubclassOf<UGameplayEffect> Effect,float EffectDuration,FName RemovedSignal) {
    if (!IsWindowAuthority() || !Effect || !FMath::IsFinite(EffectDuration) || EffectDuration <= 0.f
        || !(IsValidAbilityTarget(Target, true, false) || IsValidAbilityTarget(Target, false, false))) return {};
    auto* ASC=AbilityASC(Target); auto Spec=MakeEffect(Effect); if (!Spec.IsValid()) return {};
    Spec.Data->SetDuration(EffectDuration,true); const auto Handle=ASC->ApplyGameplayEffectSpecToSelf(*Spec.Data.Get());
    if (Handle.IsValid()) {
        Effects.Add({ASC,Handle}); const FGuid Serial=ActivationId; const auto Lineage=CaptureSignalLineage();
        if (!RemovedSignal.IsNone()) if (auto* Removed=ASC->OnGameplayEffectRemoved_InfoDelegate(Handle)) Removed->AddWeakLambda(this,[this,Target=TWeakObjectPtr<AActor>(Target),RemovedSignal,Serial,Lineage](const FGameplayEffectRemovalInfo&) {
            if (Serial==ActivationId && Target.IsValid()) { auto Signal=Lineage; Signal.Actor=Target.Get(); Signal.Target=Target.Get(); DispatchSignal(RemovedSignal,Signal); }
        });
    }
    return Handle;
}
void UMythicGA_AbilityWindow::PlayAbilityCue(FGameplayTag Tag,FVector Location,bool bPersistent,AActor* Target) {
    if (!IsWindowAuthority() || !Tag.IsValid() || Location.ContainsNaN()) return;
    auto* ASC=Cast<UMythicAbilitySystemComponent>(Target ? AbilityASC(Target) : SourceSystem()); if (!ASC) return;
    FGameplayCueParameters Params; Params.Location=Location; Params.Normal=GetAimDirection(); Params.Instigator=WindowAvatar.Get(); Params.EffectCauser=Target ? Target : WindowAvatar.Get(); Params.SourceObject=GetSkillDefinition();
    Params.EffectContext=MakeEffectContext();
    if (bPersistent) {
        if (Cues.ContainsByPredicate([ASC,Tag](const auto& Cue){ return Cue.ASC==ASC && Cue.Tag==Tag; })) return;
        const int32 Id=ASC->AddAbilityGameplayCue(Tag,Params);
        if (Id!=INDEX_NONE) Cues.Add({ASC,Tag,Id});
    } else ASC->ExecuteGameplayCueMulticast(Tag,Params);
}
bool UMythicGA_AbilityWindow::StartAbilityMovement(FVector Destination,float Seconds,FName Signal) { return StartAbilityPathMovement(TArray<FVector>{Destination},Seconds,Signal); }
bool UMythicGA_AbilityWindow::StartAbilityPathMovement(const TArray<FVector> &Points, float Seconds, FName Signal) {
    if (!(IsWindowAuthority() || bPredictingMotion) || bEnding || MotionId || Points.IsEmpty() || !WindowAvatar.IsValid()
        || !FMath::IsFinite(Seconds) || Seconds <= 0.f || Seconds > Duration || !FMath::IsFinite(MaxPathLength)) return false;
    const FVector Start = WindowAvatar->GetActorLocation();
    FVector Previous = Start;
    double Length = 0.;
    for (const FVector &Point : Points) {
        if (Point.ContainsNaN()) return false;
        Length += FVector::Dist(Previous, Point);
        Previous = Point;
    }
    if (!(Length > UE_KINDA_SMALL_NUMBER && Length <= MaxPathLength)) return false;
    TGuardValue<int32> Callbacks(UtilityCallbackDepth, UtilityCallbackDepth + 1);
    MovementPath = Points;
    MovementPoint = 0;
    PathSpeed = Length / Seconds;
    MovementSignal = Signal;
    PreviousMovementLocation = Start;
    MovementLineage = CaptureSignalLineage();
    if (!StartNextMovementSegment()) return false;
    if (IsWindowAuthority()) {
        if (auto *ASC = Cast<UMythicAbilitySystemComponent>(SourceSystem())) {
            ASC->OnAbilityMovementStarted.Broadcast({this, Start, GetStaminaPaid()});
        }
    }
    return MotionId != 0;
}

bool UMythicGA_AbilityWindow::StartNextMovementSegment() {
    const FVector Start = WindowAvatar->GetActorLocation();
    while (MovementPath.IsValidIndex(MovementPoint)) {
        const FVector End = MovementPath[MovementPoint];
        const double Distance = FVector::Dist(Start, End);
        if (Distance > UE_KINDA_SMALL_NUMBER) return StartMotion(End, Distance / PathSpeed);
        ++MovementPoint;
    }
    return false;
}

void UMythicGA_AbilityWindow::SampleMovement() {
    if (!IsWindowAuthority() || !MotionId) return;
    auto Signal = MovementLineage;
    Signal.Actor = WindowAvatar.Get();
    Signal.Location = WindowAvatar->GetActorLocation();
    Signal.PreviousLocation = PreviousMovementLocation;
    if (PendingUtilityMovement.IsSet()) PendingUtilityMovement->ActualEnd = Signal.Location;
    PreviousMovementLocation = Signal.Location;
    DispatchSignal(TEXT("Movement.Sample"), Signal);
}

void UMythicGA_AbilityWindow::HandleMovementFinished() {
    TGuardValue<int32> Callbacks(UtilityCallbackDepth, UtilityCallbackDepth + 1);
    StopMotion();
    const FVector End = WindowAvatar->GetActorLocation();
    const bool bReached = FVector::DistSquared(End, MovementPath[MovementPoint]) <= FMath::Square(WaypointTolerance);
    if (bReached && ++MovementPoint < MovementPath.Num() && StartNextMovementSegment()) return;
    auto Signal = MovementLineage;
    Signal.Actor = WindowAvatar.Get();
    Signal.Location = End;
    const FName Finished = MovementSignal;
    if (auto *ASC = Cast<UMythicAbilitySystemComponent>(SourceSystem())) {
        ASC->OnAbilityMovementEnded.Broadcast(this, End);
    }
    if (IsWindowAuthority() && !bEnding) DispatchSignal(Finished, Signal);
}
void UMythicGA_AbilityWindow::EndAbilityWindow(EMythicAbilityWindowEnd Reason) {
    if (!IsWindowAuthority() || bEnding) return;
    bEnding=true; OnWindowEnding(Reason);
    FinishCast(Reason==EMythicAbilityWindowEnd::Cancelled || Reason==EMythicAbilityWindowEnd::AvatarLost || Reason==EMythicAbilityWindowEnd::Invalidated);
}
void UMythicGA_AbilityWindow::RemoveAbilityCue(FGameplayTag Tag,AActor* Target) {
    if (!IsWindowAuthority() || !Tag.IsValid()) return;
    auto* ASC=Target ? AbilityASC(Target) : SourceSystem();
    const int32 Index=Cues.IndexOfByPredicate([ASC,Tag](const FCue& Cue) { return Cue.ASC==ASC && Cue.Tag==Tag; });
    if (Index==INDEX_NONE) return;
    const FCue Removed=Cues[Index]; Cues.RemoveAt(Index);
    if (Removed.ASC.IsValid()) Removed.ASC->RemoveAbilityGameplayCue(Removed.ReplicationId);
}
void UMythicGA_AbilityWindow::CleanupWindow() {
    if (bCleaned) return; bCleaned=true;
    if (const auto Timeline = Schedule.Pin()) Timeline->Stop(*this);
    Schedule.Reset();
    DeferredSignals.Reset();
    if (PendingUtilityMovement.IsSet()) FinishUtilityMovement(WindowAvatar.IsValid() && WindowAvatar.Get()==CurrentPawn()
        && CheckTargetIncarnation(WindowAvatar.Get()) ? EMythicAbilityMovementOutcome::Cancelled : EMythicAbilityMovementOutcome::AvatarLost);
    UAbilitySystemComponent* OwnerASC=SourceSystem();
    ActionGroups.Reset(); ActionSources.Reset();
    StatusReservations.Reset();
    PreparedUtilityEscapes.Reset();
    SuccessfulUtilityRemovals.Reset(); ActivePoseRemnants.Reset();
    if (GetWorld()) {
        if (auto* Loot=GetWorld()->GetSubsystem<UMythicLootManagerSubsystem>()) Loot->OnAbilityLootCredit.Remove(LootListener);
    }
    for (const auto& Listener:Listeners) if (auto* ASC=Listener.ASC.Get()) {
        if (Listener.bStatus) ASC->RegisterGameplayTagEvent(Listener.Tag,EGameplayTagEventType::NewOrRemoved).Remove(Listener.Handle);
        else if (auto* Delegate=ASC->GenericGameplayEventCallbacks.Find(Listener.Tag)) Delegate->Remove(Listener.Handle);
    }
    for (const auto& Listener:ShieldListeners) if (auto* ASC=Listener.Key.Get()) ASC->OnOwnedShieldAbsorbed.Remove(Listener.Value);
    if (const auto Pool = ShieldPool.Pin()) {
        for (const auto &Pair : Shields) Pool->Remove(Pair.Value.Owner, Pair.Key);
    }
    ShieldPool.Reset();
    for (const auto& Effect:Effects) if (auto* ASC=Effect.ASC.Get()) ASC->RemoveActiveGameplayEffect(Effect.Handle);
    for (const auto& Cue:Cues) if (auto* ASC=Cue.ASC.Get()) ASC->RemoveAbilityGameplayCue(Cue.ReplicationId);
    for (const auto& Pair:RetainedActors) if (auto* Presentation=Pair.Value.Presentation.Get()) Presentation->OnPresentationDeactivated.Remove(Pair.Value.Deactivated);
    RetainedActors.Reset(); InvalidatedActors.Reset();
    if (MotionId) {
        StopMotion();
        if (WindowAvatar.IsValid() && WindowAvatar->HasAuthority()) {
            if (auto *ASC = Cast<UMythicAbilitySystemComponent>(OwnerASC)) ASC->OnAbilityMovementEnded.Broadcast(this, WindowAvatar->GetActorLocation());
        }
    }
    Listeners.Reset(); Shields.Reset(); ShieldListeners.Reset(); Effects.Reset(); Cues.Reset();
    CurrentReactions = {};
    MovementLineage = {};
    CurrentOutgoingContext={}; CurrentLootCredit=nullptr; CurrentLootBonus=nullptr;
}
void UMythicGA_AbilityWindow::FinishCast(bool Cancelled) {
    if (bCleaned) return;
    if (!bEnding) { bEnding=true; if (IsWindowAuthority()) OnWindowEnding(Cancelled ? EMythicAbilityWindowEnd::Cancelled : EMythicAbilityWindowEnd::Completed); }
    if (bCleaned) return;
    if (!Cancelled && IsWindowAuthority() && !bLifecycleEnded) {
        bLifecycleEnded=true; PublishLifecycleEvent(GAS_EVENT_SKILL_END);
        if (bCleaned) return;
    }
    if (Cancelled || PendingUtilityMovement.IsSet()) {
        if (auto* ASC=Cast<UMythicAbilitySystemComponent>(SourceSystem()))
            for (const auto& Remnant:ActivePoseRemnants) ASC->PublishAbilityPoseRemnant(Remnant,true);
    }
    auto *Skills = GetSkillComponent();
    const auto Press = ActivePress;
    TGuardValue<int32> Callback(UtilityCallbackDepth, UtilityCallbackDepth + 1);
    CleanupWindow();
    ActivePress = 0;
    WindowAvatar.Reset();
    if (Skills && Skills->GetOwner()) {
        if (Skills->GetOwner()->HasAuthority() && Skills->GetOwner()->GetNetConnection()) {
            Skills->ClientFinishSkill(Slot, Binding, Press, Cancelled);
        }
        Skills->OnSkillsChanged.Broadcast();
    }
}
