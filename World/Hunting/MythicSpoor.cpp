#include "World/Hunting/MythicSpoor.h"

#include "GAS/MythicCombatComponent.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "MassCommonFragments.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "Player/MythicPlayerController.h"
#include "Settings/MythicDirectorSettings.h"
#include "Settings/MythicIdentitySettings.h"
#include "UI/HUD/MythicHudNotice.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "World/EnvironmentController/EnvironmentTags.h"
#include "World/EnvironmentController/MythicEnvironmentSubsystem.h"
#include "World/Hunting/MythicTags_Hunting.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "World/Sites/MythicWorldSites.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicSpoor)

void UMythicSpoor::Initialize(UMythicLivingWorldSubsystem& InLiving) {
    const auto& Rules = UMythicDirectorSettings::Get().Spoor;
    Living = &InLiving;
    Look = Rules.Tracks.LoadSynchronous();
    ReadAction = Rules.ReadAction.LoadSynchronous();
}

FMythicEntityId UMythicSpoor::Leave(const FVector& Hunter, FMassEntityHandle Quarry) {
    const auto Id = FMythicEntityId::FromAuthorityGuid(EMythicEntityDomain::Runtime, FGuid::NewGuid());
    FTrail Trail;
    Trail.Quarry = Quarry;
    const auto First = Look ? FindNext(Id, Trail, Hunter) : TOptional<FVector>();
    if (!First) return {};
    Show(Id, Trails.Add(Id, Trail), *First);
    return Id;
}

void UMythicSpoor::Forget(const FMythicEntityId& Trail) {
    if (!Trails.Remove(Trail)) return;
    Living->GetSites()->Remove(Trail);
    ScheduleFade();
}

const FVector* UMythicSpoor::Find(const FMythicEntityId& Trail) const {
    const auto* Row = Trails.Find(Trail);
    return Row ? &Row->Tracks : nullptr;
}

TOptional<FVector> UMythicSpoor::FindQuarry(const FTrail& Trail) const {
    const auto* Mass = GetWorld()->GetSubsystem<UMassEntitySubsystem>();
    if (!Mass || !Mass->GetEntityManager().IsEntityActive(Trail.Quarry)) return {};
    const auto* Pose = Mass->GetEntityManager().GetFragmentDataPtr<FTransformFragment>(Trail.Quarry);
    return Pose ? Pose->GetTransform().GetLocation() : TOptional<FVector>();
}

TOptional<FVector> UMythicSpoor::FindNext(const FMythicEntityId& Id, const FTrail& Trail, const FVector& From) const {
    const auto Quarry = FindQuarry(Trail);
    if (!Quarry) return {};
    const auto& Rules = UMythicDirectorSettings::Get().Spoor;
    // The place decides the bend, so a trail does not depend on who reads it.
    const uint32 Seed = HashCombineFast(GetTypeHash(Id), GetTypeHash(From));
    FMythicPlacementParams Search;
    Search.IdentitySeed = Seed;
    Search.CellCenterXY = FMythicSpoorRules::NextStep(From, *Quarry, Rules.StepDistance, Rules.StepJitter, FRandomStream(Seed).GetFraction());
    Search.bRequireReachability = false;
    Search.bRequireConcealment = false;
    Search.bRespectSpawnProtection = false;
    Search.bFindOutdoorGround = true;
    FTransform Body;
    if (!MythicPlacement::FindValidSpawn(GetWorld(), Search, Body)) return {};
    return Body.GetLocation() - FVector::UpVector * (Search.CapsuleHalfHeight + UMythicIdentitySettings::Get().GroundClearance);
}

void UMythicSpoor::Show(const FMythicEntityId& Id, FTrail& Trail, const FVector& Tracks) {
    const auto& Rules = UMythicDirectorSettings::Get().Spoor;
    const auto* Weather = GetWorld()->GetSubsystem<UMythicEnvironmentSubsystem>();
    const bool bRaining = Weather && Weather->MatchesWeather(Environment_Weather_Rain);
    Trail.Tracks = Tracks;
    Trail.FadesAt = UMythicClockSubsystem::Now(*GetWorld()) + Rules.Lifetime * (bRaining ? Rules.RainLifetimeMultiplier : 1.f);
    auto Site = FMythicWorldSite::MakeStone(*Look, Tracks, *this);
    if (const auto Quarry = FindQuarry(Trail)) Site.Pose.SetRotation(FRotator(0., (*Quarry - Tracks).Rotation().Yaw, 0.).Quaternion());
    Living->GetSites()->Add(Id, Site);
    ScheduleFade();
}

void UMythicSpoor::Fade() {
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    for (auto It = Trails.CreateIterator(); It; ++It) {
        if (It.Value().FadesAt > Now) continue;
        Living->GetSites()->Remove(It.Key());
        It.RemoveCurrent();
    }
    ScheduleFade();
}

void UMythicSpoor::ScheduleFade() {
    UMythicClockSubsystem::CancelHandle(GetWorld(), FadeHandle);
    if (Trails.IsEmpty()) return;
    double Next = TNumericLimits<double>::Max();
    for (const auto& [Id, Trail] : Trails) Next = FMath::Min(Next, Trail.FadesAt);
    FadeHandle = GetWorld()->GetSubsystem<UMythicClockSubsystem>()->ScheduleAt(Next, FSimpleDelegate::CreateUObject(this, &ThisClass::Fade));
}

void UMythicSpoor::GatherContextActions_Implementation(AController*, FMythicEntityPresentationInstance Subject,
    TArray<FMythicContextActionOffer>& Offers) const {
    FMythicEntityId Id;
    if (!ReadAction || !Living->GetSites()->Resolve(Subject, Id) || !Trails.Contains(Id)) return;
    auto& Offer = Offers.AddDefaulted_GetRef();
    Offer.Definition = ReadAction;
    Offer.Availability = EMythicContextActionAvailability::Available;
}

bool UMythicSpoor::CanExecuteContextAction_Implementation(AController*, FMythicEntityPresentationInstance Subject,
    FGameplayTag Action, int64, FGameplayTag& Failure) const {
    FMythicEntityId Id;
    const bool bCanRead = ReadAction && ReadAction->ActionTag == Action && Living->GetSites()->Resolve(Subject, Id) && Trails.Contains(Id);
    Failure = bCanRead ? FGameplayTag() : CONTEXT_ACTION_REASON_UNAVAILABLE;
    return bCanRead;
}

bool UMythicSpoor::ExecuteContextAction_Implementation(AController* Viewer, FMythicEntityPresentationInstance Subject,
    FGameplayTag Action, int64 Revision, FGameplayTag& Failure) {
    auto* Player = Cast<AMythicPlayerController>(Viewer);
    if (!Player || !CanExecuteContextAction_Implementation(Viewer, Subject, Action, Revision, Failure)) return false;
    FMythicEntityId Id;
    Living->GetSites()->Resolve(Subject, Id);
    auto& Trail = Trails.FindChecked(Id);
    const auto& Rules = UMythicDirectorSettings::Get().Spoor;
    const auto Quarry = FindQuarry(Trail);
    const bool bClose = Quarry && FVector::Dist2D(*Quarry, Trail.Tracks) <= Rules.StepDistance;
    FMythicHudNotice Notice;
    Notice.Kind = EMythicNoticeKind::Dialogue;
    FGameplayCueParameters Cue;
    Cue.Location = Trail.Tracks;
    FGameplayTag Sign;
    Living->GetSites()->Remove(Id);
    if (const auto Next = bClose ? TOptional<FVector>() : FindNext(Id, Trail, Trail.Tracks)) {
        Notice.Text = Rules.LeadsOn;
        Sign = TAG_GameplayCue_Hunting_Spoor_Revealed;
        Show(Id, Trail, *Next);
    } else {
        Notice.Text = bClose ? Rules.QuarryClose : Rules.GoneCold;
        Sign = bClose ? TAG_GameplayCue_Hunting_Spoor_TrailEnd : TAG_GameplayCue_Hunting_Spoor_Faded;
        Trails.Remove(Id);
        ScheduleFade();
    }
    Player->ClientRaiseHudNotice(Notice);
    if (auto* Combat = UMythicCombatComponent::Find(Player->GetPawn())) Combat->ExecuteGameplayCueMulticast(Sign, Cue);
    return true;
}

#if WITH_EDITOR
void FMythicSpoorConfig::FindProblems(TArray<FText>& Problems) const {
    const auto* Look = Tracks.LoadSynchronous();
    if (!Look || !Look->StationaryMesh) {
        Problems.Add(NSLOCTEXT("MythicSpoor", "NoTracks", "Spoor needs Tracks with a Stationary Mesh, or hunts leave no trail."));
    }
    if (!ReadAction.LoadSynchronous()) {
        Problems.Add(NSLOCTEXT("MythicSpoor", "NoReading", "Spoor needs a Read Action, or nobody can follow a trail."));
    }
    if (LeadsOn.IsEmpty() || QuarryClose.IsEmpty() || GoneCold.IsEmpty()) {
        Problems.Add(NSLOCTEXT("MythicSpoor", "NoWords", "Spoor needs Leads On, Quarry Close and Gone Cold, the words a hunter reads."));
    }
    if (Lifetime <= 0.f || RainLifetimeMultiplier <= 0.f || StepDistance <= 0.f) {
        Problems.Add(NSLOCTEXT("MythicSpoor", "NoTime", "Spoor needs a Lifetime, a Rain Lifetime Multiplier and a Step Distance above zero."));
    }
}
#endif
