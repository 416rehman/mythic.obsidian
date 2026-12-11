#include "MythicAppearanceRenderer.h"
#include "MythicAppearanceCatalog.h"
#include "MythicAppearanceComponent.h"
#include "MythicAppearanceMeshComponent.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "Mass/MythicMassHumanoids.h"
#include "Player/MythicCharacter.h"
#include "Player/MythicPlayerState.h"
#include "Components/SkeletalMeshComponent.h"
#include "Animation/AnimInstance.h"
#include "Engine/AssetManager.h"
#include "Engine/SkeletalMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Net/UnrealNetwork.h"
#include "TimerManager.h"
#include "World/Death/MythicCorpse.h"

namespace {
const FName BodyTag(TEXT("Mythic.Character.Body")), HeadTag(TEXT("Mythic.Character.OwnerHead"));
const FName HeadRegion(TEXT("Head"));
}

UMythicAppearanceRenderer::UMythicAppearanceRenderer() {
    SetIsReplicatedByDefault(true);
    PrimaryComponentTick.bCanEverTick=true;
    PrimaryComponentTick.bStartWithTickEnabled=false;
    PrimaryComponentTick.TickGroup=TG_PostUpdateWork;
}
void UMythicAppearanceRenderer::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UMythicAppearanceRenderer,PublicState);
}
void UMythicAppearanceRenderer::BeginPlay() {
    Super::BeginPlay();
    Catalog=UMythicAppearanceCatalog::Get();
    if (bPreparedAmbientBody && GetNetMode() != NM_DedicatedServer) {
        AMythicCorpse::PreloadLocalRagdollRigs();
    }
    if (auto* Character=Cast<AMythicCharacter>(GetOwner())) {
        TInlineComponentArray<USkeletalMeshComponent*> Components(Character);
        for (auto* Part:Components) if (Part!=Character->GetMesh() && Part->ComponentHasTag(BodyTag)) AuthoredBaseline.Add(Part);
    }
    RefreshBinding(); OnRep_PublicState();
}
void UMythicAppearanceRenderer::RefreshBinding() {
    if (auto* Character=Cast<AMythicCharacter>(GetOwner()); Character && Character->HasAuthority()) {
        if (auto* State=Character->GetPlayerState<AMythicPlayerState>()) {
            if (auto* Appearance=State->FindComponentByClass<UMythicAppearanceComponent>()) Appearance->MarkEquipmentDirty();
        }
    }
}
void UMythicAppearanceRenderer::Publish(const FMythicAppearancePublicState& State) {
    if (!GetOwner()->HasAuthority() || !State.Incarnation.IsValid()) return;
    if (PublicState.Incarnation==State.Incarnation && PublicState.SameLook(State)) return;
    PublicState=State; GetOwner()->ForceNetUpdate(); OnRep_PublicState();
}
void UMythicAppearanceRenderer::OnRep_PublicState() {
    if (!HasBegunPlay()) return;
    if (PublicState.Parts.IsEmpty()) {
        if (bPreparedAmbientBody) ClearPreparedAmbientBody();
        return;
    }
    if (bPreparedAmbientBody) HideAmbientDriver();
    QueueGameplayAnimation(PublicState.Frame);
    if (GetNetMode()==NM_DedicatedServer && !bPreparedAmbientBody) return;
    Apply(PublicState);
    if (bPreparedAmbientBody) OnPreparedAmbientBodyChanged.Broadcast();
}

bool UMythicAppearanceRenderer::IsPreparedAmbientBodyReady() const {
    return bPreparedAmbientAssetsReady && !bLoading && !bPreparedAmbientBodyFailed
        && (GetNetMode() == NM_DedicatedServer || !CurrentParts.IsEmpty());
}

void UMythicAppearanceRenderer::HideAmbientDriver() {
    USkeletalMeshComponent* Mesh = Driver();
    if (!Mesh || bAmbientDriverHidden) {
        return;
    }
    bAmbientDriverHidden = true;
    bSavedDriverHidden = Mesh->bHiddenInGame;
    AmbientDriverAnimation = Mesh->GetAnimClass();
    AmbientDriverTickOption = Mesh->VisibilityBasedAnimTickOption;
    bSavedDriverPostProcessDisabled = Mesh->GetDisablePostProcessBlueprint();
    Mesh->SetHiddenInGame(true, false);
    Mesh->VisibilityBasedAnimTickOption = GetHiddenDriverTickOption(GetNetMode(), false);
    if (GetNetMode() == NM_DedicatedServer) {
        Mesh->SetDisablePostProcessBlueprint(true);
    }
}

EVisibilityBasedAnimTickOption UMythicAppearanceRenderer::GetHiddenDriverTickOption(ENetMode NetMode, bool bMassPartsReplaced) {
    // Gameplay reads montage root motion and notifies, plus bones on the authority.
    // Locomotion only matters to the parts that copy this pose.
    if (NetMode == NM_Client) {
        return bMassPartsReplaced ? EVisibilityBasedAnimTickOption::OnlyTickMontagesWhenNotRendered
            : EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
    }
    return NetMode == NM_DedicatedServer || bMassPartsReplaced
        ? EVisibilityBasedAnimTickOption::OnlyTickMontagesAndRefreshBonesWhenPlayingMontages
        : EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
}

void UMythicAppearanceRenderer::ResetAmbientDriver() {
    if (USkeletalMeshComponent* Mesh = Driver(); Mesh && bAmbientDriverHidden) {
        Mesh->SetHiddenInGame(bSavedDriverHidden, false);
        Mesh->VisibilityBasedAnimTickOption = AmbientDriverTickOption;
        Mesh->SetDisablePostProcessBlueprint(bSavedDriverPostProcessDisabled);
        Mesh->SetAnimInstanceClass(AmbientDriverAnimation);
    }
    AmbientDriverAnimation = nullptr;
    bAmbientDriverHidden = false;
}

void UMythicAppearanceRenderer::ClearPreparedAmbientBody() {
    SetMassPartsReplaced(false);
    ++Generation;
    if (Load) {
        Load->CancelHandle();
        Load.Reset();
    }
    if (GameplayLoad) {
        GameplayLoad->CancelHandle();
        GameplayLoad.Reset();
    }
    if (UAnimInstance* Animation = WaitingAnimation.Get()) {
        Animation->OnMontageEnded.RemoveDynamic(this, &ThisClass::OnGameplayMontageEnded);
    }
    WaitingAnimation.Reset();
    PendingGameplayFrame = NAME_None;
    if (UWorld* World = GetWorld()) {
        World->GetTimerManager().ClearTimer(LoadDeadline);
        World->GetTimerManager().ClearTimer(GameplayRetry);
    }
    DestroyParts(CandidateParts);
    DestroyParts(CurrentParts);
    CandidatePoseRevisions.Reset();
    CandidateState = {};
    RenderedState = {};
    RequestedState = {};
    PublicState = {};
    bLoading = false;
    bPreparedAmbientBodyFailed = false;
    bPreparedAmbientAssetsReady = false;
    SetComponentTickEnabled(false);
    ResetAmbientDriver();
    OnPreparedAmbientBodyChanged.Broadcast();
}
void UMythicAppearanceRenderer::QueueGameplayAnimation(FName Frame) {
    if (PreviewDriver || !Catalog || !Driver()) return;
    PendingGameplayFrame=Frame;
    if (GameplayLoad) { GameplayLoad->CancelHandle(); GameplayLoad.Reset(); }
    const auto* Definition=Catalog->FindFrame(Frame);
    if (!Definition || Definition->GameplayAnimation.IsNull()) return;
    if (Definition->GameplayAnimation.Get()) { TryGameplayAnimation(); return; }
    GameplayLoad=UAssetManager::GetStreamableManager().RequestAsyncLoad(Definition->GameplayAnimation.ToSoftObjectPath(),
        FStreamableDelegate::CreateWeakLambda(this,[this,Frame](){ if (PendingGameplayFrame==Frame) TryGameplayAnimation(); }));
}
void UMythicAppearanceRenderer::TryGameplayAnimation() {
    if (PreviewDriver || !Catalog || !Driver()) return;
    const auto* Frame=Catalog->FindFrame(PendingGameplayFrame);
    if (!Frame || !Frame->GameplayAnimation.Get()) return;
    if (auto* Animation=Driver()->GetAnimInstance(); Animation && Animation->Montage_IsActive(nullptr)) {
        if (WaitingAnimation.Get()!=Animation) {
            if (WaitingAnimation.IsValid()) WaitingAnimation->OnMontageEnded.RemoveDynamic(this,&ThisClass::OnGameplayMontageEnded);
            WaitingAnimation=Animation;
            Animation->OnMontageEnded.AddUniqueDynamic(this,&ThisClass::OnGameplayMontageEnded);
        }
        return;
    }
    if (WaitingAnimation.IsValid()) WaitingAnimation->OnMontageEnded.RemoveDynamic(this,&ThisClass::OnGameplayMontageEnded);
    WaitingAnimation.Reset();
    if (Driver()->GetAnimClass()!=Frame->GameplayAnimation.Get()) Driver()->SetAnimInstanceClass(Frame->GameplayAnimation.Get());
    GameplayLoad.Reset();
}
void UMythicAppearanceRenderer::OnGameplayMontageEnded(UAnimMontage* Montage,bool bInterrupted) {
    // Never replace an AnimInstance while it is dispatching GAS montage delegates.
    if (GetWorld()) GameplayRetry=GetWorld()->GetTimerManager().SetTimerForNextTick(this,&ThisClass::TryGameplayAnimation);
}
USkeletalMeshComponent* UMythicAppearanceRenderer::Driver() const {
    if (PreviewDriver) return PreviewDriver;
    const auto* Character=Cast<AMythicCharacter>(GetOwner()); return Character?Character->GetMesh():nullptr;
}
void UMythicAppearanceRenderer::ApplyPreview(const FMythicAppearancePublicState& State,USkeletalMeshComponent* InDriver) {
    PreviewDriver=InDriver; Catalog=UMythicAppearanceCatalog::Get(); Apply(State);
}
void UMythicAppearanceRenderer::DestroyParts(TMap<FName,TObjectPtr<USkeletalMeshComponent>>& Parts) {
    for (auto& Pair:Parts) if (IsValid(Pair.Value)) Pair.Value->DestroyComponent();
    Parts.Reset();
}
void UMythicAppearanceRenderer::Apply(const FMythicAppearancePublicState& State,bool bAsFallback) {
    SetMassPartsReplaced(false);
    if (!Catalog) Catalog=UMythicAppearanceCatalog::Get();
    if (!Catalog || !Driver() || State.Parts.Num()>MythicAppearanceLimits::Parts) {
        if (bPreparedAmbientBody) ShowFallback();
        return;
    }
    ++Generation;
    if (!bAsFallback) RequestedState=State;
    if (Load) { Load->CancelHandle(); Load.Reset(); }
    GetWorld()->GetTimerManager().ClearTimer(LoadDeadline);
    DestroyParts(CandidateParts); CandidatePoseRevisions.Reset(); SetComponentTickEnabled(false);
    bFallback=bAsFallback;
    bPreparedAmbientBodyFailed=false;
    bool bSameParts=RenderedState.Frame==State.Frame && CurrentParts.Num()==State.Parts.Num();
    for (const auto& Part:State.Parts) bSameParts &= CurrentParts.Contains(Part.Part);
    if (bSameParts) { ApplyColors(State,CurrentParts); RenderedState=State; bLoading=false; return; }
    const auto* Frame=Catalog->FindFrame(State.Frame);
    if (!Frame) {
        if (bPreparedAmbientBody) ShowFallback();
        return;
    }
    TArray<FSoftObjectPath> Dependencies;
    Dependencies.AddUnique(Frame->BodyAnimation.ToSoftObjectPath());
    Dependencies.AddUnique(Frame->GameplayAnimation.ToSoftObjectPath());
    Dependencies.AddUnique(Catalog->CopyPoseAnimation.ToSoftObjectPath());
    for (const auto& Row:State.Parts) {
        const auto* Part=Catalog->FindPart(Row.Part);
        if (!Part || (!Part->Frame.IsNone() && Part->Frame!=Frame->Id) || Row.Colors.Num()>MythicAppearanceLimits::Channels) {
            if (bPreparedAmbientBody) ShowFallback();
            return;
        }
        Dependencies.AddUnique(Part->Mesh.ToSoftObjectPath());
        for (const auto& M:Part->Materials) if (!M.Material.IsNull()) Dependencies.AddUnique(M.Material.ToSoftObjectPath());
    }
    Dependencies.RemoveAll([](const auto& P){return P.IsNull();});
    bLoading=true;
    bPreparedAmbientAssetsReady=false;
    const uint32 Expected=Generation;
    const TWeakObjectPtr<UMythicAppearanceRenderer> Weak(this);
    GetWorld()->GetTimerManager().SetTimer(LoadDeadline,this,&ThisClass::ShowFallback,5.0f,false);
    Load=UAssetManager::GetStreamableManager().RequestAsyncLoad(Dependencies,FStreamableDelegate::CreateLambda([Weak,Expected,State]() {
        if (auto* Self=Weak.Get(); Self && Self->Generation==Expected && IsValid(Self->GetOwner())) Self->BuildCandidate(Expected,State);
    }));
}

void UMythicAppearanceRenderer::BuildCandidate(uint32 Expected,FMythicAppearancePublicState State) {
    if (Expected!=Generation || !Catalog || !Driver()) return;
    const auto* Frame=Catalog->FindFrame(State.Frame);
    if (!Frame || !Frame->BodyAnimation.Get() || !Frame->GameplayAnimation.Get() || !Catalog->CopyPoseAnimation.Get()) { ShowFallback(); return; }
    int32 Bones=0, Materials=0;
    const FMythicAppearancePart* HeadDefinition=nullptr;
    for (const auto& Row:State.Parts) {
        const auto* Part=Catalog->FindPart(Row.Part); auto* Mesh=Part?Part->Mesh.Get():nullptr;
        if (!Mesh) { ShowFallback(); return; }
        Bones+=Mesh->GetRefSkeleton().GetNum(); Materials+=Mesh->GetMaterials().Num();
        if (Mesh->GetMaterials().Num()>MythicAppearanceLimits::MaterialSlots) { ShowFallback(); return; }
        if (Part->Region==HeadRegion) HeadDefinition=Part;
    }
    if (!HeadDefinition || Bones>MythicAppearanceLimits::Bones || Materials>MythicAppearanceLimits::Materials) { ShowFallback(); return; }
    if (bPreparedAmbientBody) {
        for (const auto& Row : State.Parts) {
            const auto* Part = Catalog->FindPart(Row.Part);
            if (Part->Materials.ContainsByPredicate([](const auto& Binding) {
                    return !Binding.Material.IsNull() && !Binding.Material.Get();
                })) {
                ShowFallback();
                return;
            }
        }
        TryGameplayAnimation();
        bPreparedAmbientAssetsReady = true;
        if (GetNetMode() == NM_DedicatedServer) {
            GetWorld()->GetTimerManager().ClearTimer(LoadDeadline);
            bLoading = false;
            // Keep the dependency handle for a possible corpse projection from the authored parts.
            OnPreparedAmbientBodyChanged.Broadcast();
            return;
        }
    }
    bool bHasPoseFollowers = false;
    auto Make=[&](const FMythicAppearancePart& Part,USkeletalMeshComponent* Parent,UClass* Animation) {
        auto* Component=NewObject<UMythicAppearanceMeshComponent>(GetOwner(),NAME_None,RF_Transient);
        GetOwner()->AddInstanceComponent(Component);
        Component->SetSkeletalMesh(Part.Mesh.Get());
        Component->SetupAttachment(Parent,Part.Socket);
        Component->SetRelativeTransform(FTransform::Identity);
        Component->ComponentTags.Add(BodyTag);
        if (Part.bHideOwnerHead) Component->ComponentTags.Add(HeadTag);
        Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Component->SetGenerateOverlapEvents(false); Component->SetCanEverAffectNavigation(false);
        Component->bEnableUpdateRateOptimizations=false;
        Component->VisibilityBasedAnimTickOption=EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
        Component->SetHiddenInGame(true,false);
        Component->SetTickGroup(TG_PostPhysics);
        Component->RegisterComponent();
        const bool bSharesPose = bPreparedAmbientBody && !PreviewDriver && Parent != Driver() && Part.Socket.IsNone()
            && Component->ShareAmbientPoseWith(*Parent);
        if (bSharesPose) {
            bHasPoseFollowers = true;
        } else {
            if (Animation) Component->SetAnimInstanceClass(Animation);
            Component->AddTickPrerequisiteComponent(Driver());
            if (Parent!=Driver()) Component->AddTickPrerequisiteComponent(Parent);
        }
        CandidateParts.Add(Part.Id,Component);
        if (Animation && !bSharesPose) CandidatePoseRevisions.Add(Part.Id,Component->GetBoneTransformRevisionNumber());
        return Component;
    };
    auto* Pose=Make(*HeadDefinition,Driver(),Frame->BodyAnimation.Get()); Pose->SetForcedLOD(1);
    for (const auto& Row:State.Parts) {
        const auto* Part=Catalog->FindPart(Row.Part);
        if (Part==HeadDefinition) continue;
        Make(*Part,Part->Socket.IsNone()?Pose:Driver(),Part->Socket.IsNone()?Catalog->CopyPoseAnimation.Get():nullptr);
    }
    if (bHasPoseFollowers) {
        Pose->RecalcRequiredBones(Pose->GetPredictedLODLevel());
        CandidatePoseRevisions.FindChecked(HeadDefinition->Id) = Pose->GetBoneTransformRevisionNumber();
    }
    ApplyColors(State,CandidateParts);
    CandidateState=MoveTemp(State);
    // Promotion after the dependency-ordered animation group prevents a reference-pose flash.
    SetComponentTickEnabled(true);
}

void UMythicAppearanceRenderer::ApplyColors(const FMythicAppearancePublicState& State,const TMap<FName,TObjectPtr<USkeletalMeshComponent>>& Parts) {
    for (const auto& Row:State.Parts) {
        const auto* Found=Parts.Find(Row.Part); const auto* Definition=Catalog->FindPart(Row.Part);
        if (!Found || !Definition || !IsValid(Found->Get())) continue;
        auto* Component=Cast<UMythicAppearanceMeshComponent>(Found->Get());
        if (!Component) continue;
        TMap<int32,UMaterialInstanceDynamic*> MIDs;
        for (const auto& Binding:Definition->Materials) {
            const int32 Slot=Component->GetMaterialIndex(Binding.Slot);
            if (Slot==INDEX_NONE) continue;
            UMaterialInstanceDynamic* MID=MIDs.FindRef(Slot);
            if (!MID) {
                UMaterialInterface* Base=Binding.Material.IsNull()?Component->GetSkeletalMeshAsset()->GetMaterials()[Slot].MaterialInterface.Get():Binding.Material.Get();
                if (!Base) continue;
                MID=Component->GetPaletteMaterial(Slot,Base);
                if (!MID) continue;
                MID->ClearParameterValues(); MIDs.Add(Slot,MID);
            }
            const auto* Color=Row.Colors.FindByPredicate([&](const auto& C){return C.Channel==Binding.Channel;});
            const auto* Palette=Color?Catalog->FindPalette(Color->Palette,Binding.PaletteDomain):nullptr;
            if (!Palette) continue;
            for (const auto& P:Palette->Scalars) MID->SetScalarParameterValue(P.Parameter,P.Value);
            for (const auto& P:Palette->Vectors) MID->SetVectorParameterValue(P.Parameter,P.Value);
        }
    }
}

void UMythicAppearanceRenderer::TickComponent(float Delta,ELevelTick Type,FActorComponentTickFunction* Function) {
    Super::TickComponent(Delta,Type,Function);
    if (CandidateParts.IsEmpty()) { SetComponentTickEnabled(false); return; }
    for (const auto& Pair:CandidatePoseRevisions) {
        const auto* Part=CandidateParts.Find(Pair.Key);
        if (!Part || (*Part)->GetBoneTransformRevisionNumber()==Pair.Value) return;
    }
    CandidatePoseRevisions.Reset();
    GetWorld()->GetTimerManager().ClearTimer(LoadDeadline);
    for (const auto& Part:AuthoredBaseline) if (IsValid(Part)) { Part->SetHiddenInGame(true,false); Part->SetVisibility(false,false); Part->SetComponentTickEnabled(false); }
    DestroyParts(CurrentParts);
    CurrentParts=MoveTemp(CandidateParts); RenderedState=MoveTemp(CandidateState);
    for (auto& Pair:CurrentParts) { Pair.Value->SetHiddenInGame(false,false); Pair.Value->SetVisibility(true,false); }
    if (auto* Character=Cast<AMythicCharacter>(GetOwner())) Character->RefreshModularBodyVisibility();
    bLoading=false; Load.Reset(); SetComponentTickEnabled(false);
    if (bPreparedAmbientBody && GetNetMode() != NM_DedicatedServer) {
        if (auto* NPC = Cast<AMythicNPCCharacter>(GetOwner())) {
            if (auto* Population = GetWorld()->GetSubsystem<UMythicMassHumanoidSubsystem>()) Population->OnBodyAppearanceReady(*NPC, *this);
        }
    }
    if (bPreparedAmbientBody) OnPreparedAmbientBodyChanged.Broadcast();
}

void UMythicAppearanceRenderer::ShowFallback() {
    GetWorld()->GetTimerManager().ClearTimer(LoadDeadline);
    if (bPreparedAmbientBody) {
        ++Generation;
        if (Load) {
            Load->CancelHandle();
            Load.Reset();
        }
        DestroyParts(CandidateParts);
        CandidatePoseRevisions.Reset();
        bPreparedAmbientBodyFailed = true;
        bPreparedAmbientAssetsReady = false;
        bLoading = false;
        SetComponentTickEnabled(false);
        OnPreparedAmbientBodyChanged.Broadcast();
        return;
    }
    if (bFallback) {
        ++Generation; if (Load) { Load->CancelHandle(); Load.Reset(); }
        DestroyParts(CandidateParts); DestroyParts(CurrentParts);
        for (const auto& Part:AuthoredBaseline) if (IsValid(Part)) { Part->SetHiddenInGame(false,false); Part->SetVisibility(true,false); Part->SetComponentTickEnabled(true); }
        if (auto* Character=Cast<AMythicCharacter>(GetOwner())) Character->RefreshModularBodyVisibility();
        bLoading=false; SetComponentTickEnabled(false); return;
    }
    FMythicAppearanceRecipe Recipe=Catalog->DefaultRecipe;
    if (Catalog->FindFrame(RequestedState.Frame)) Recipe.Frame=RequestedState.Frame;
    FMythicAppearancePublicState Bare;
    if (Catalog->ResolveOutfit(Recipe,{},Bare)) {
        Bare.Incarnation=RequestedState.Incarnation; Bare.Revision=RequestedState.Revision;
        Apply(Bare,true);
    }
}
void UMythicAppearanceRenderer::GetWorldParts(TArray<USkeletalMeshComponent*>& Out) const {
    for (const auto& Row:RenderedState.Parts) if (const auto* Component=CurrentParts.Find(Row.Part); Component && IsValid(Component->Get())) Out.AddUnique(Component->Get());
}
bool UMythicAppearanceRenderer::SetMassPartsReplaced(bool bReplace) {
    if (bMassPartsReplaced == bReplace) return true;
    USkeletalMeshComponent* Gameplay = Driver();
    if (bReplace) {
        if (!Gameplay || !IsVisualReady() || IsUsingFallback() || !bPreparedAmbientBody || PreviewDriver) return false;
        for (const auto& Pair : CurrentParts) {
            const auto* Part = Pair.Value.Get();
            if (!IsValid(Part) || !Part->IsVisible() || Part->bHiddenInGame || Part->bPauseAnims) return false;
        }
        if (Gameplay->bHiddenInGame && GetNetMode() != NM_DedicatedServer) {
            DriverTickBeforeMass = Gameplay->VisibilityBasedAnimTickOption;
            Gameplay->VisibilityBasedAnimTickOption = GetHiddenDriverTickOption(GetNetMode(), true);
        }
    } else if (DriverTickBeforeMass.IsSet()) {
        if (Gameplay) Gameplay->VisibilityBasedAnimTickOption = DriverTickBeforeMass.GetValue();
        DriverTickBeforeMass.Reset();
    }
    for (const auto& Pair : CurrentParts) {
        if (auto* Part = Pair.Value.Get(); IsValid(Part)) {
            Part->bPauseAnims = bReplace;
            Part->SetHiddenInGame(bReplace, false);
        }
    }
    bMassPartsReplaced = bReplace;
    return true;
}
void UMythicAppearanceRenderer::WakeMassParts() {
    if (!bMassPartsReplaced) return;
    if (DriverTickBeforeMass.IsSet() && Driver()) Driver()->VisibilityBasedAnimTickOption = DriverTickBeforeMass.GetValue();
    for (const auto& Pair : CurrentParts) {
        if (auto* Part = Pair.Value.Get()) Part->bPauseAnims = false;
    }
}
USkeletalMeshComponent* UMythicAppearanceRenderer::GetWorldPoseDriver() const {
    if (Catalog) {
        for (const auto& Part : RenderedState.Parts) {
            const auto* Definition = Catalog->FindPart(Part.Part);
            if (Definition && Definition->Region == HeadRegion) return CurrentParts.FindRef(Definition->Id).Get();
        }
    }
    return nullptr;
}
void UMythicAppearanceRenderer::EndPlay(const EEndPlayReason::Type Reason) {
    SetMassPartsReplaced(false);
    ++Generation; if (Load) { Load->CancelHandle(); Load.Reset(); }
    if (GameplayLoad) { GameplayLoad->CancelHandle(); GameplayLoad.Reset(); }
    if (WaitingAnimation.IsValid()) WaitingAnimation->OnMontageEnded.RemoveDynamic(this,&ThisClass::OnGameplayMontageEnded);
    WaitingAnimation.Reset();
    if (GetWorld()) { GetWorld()->GetTimerManager().ClearTimer(LoadDeadline); GetWorld()->GetTimerManager().ClearTimer(GameplayRetry); }
    DestroyParts(CandidateParts); DestroyParts(CurrentParts); AuthoredBaseline.Reset();
    Super::EndPlay(Reason);
}
