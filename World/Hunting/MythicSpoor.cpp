#include "World/Hunting/MythicSpoor.h"

#include "GAS/Cues/MythicCue.h"
#include "GAS/MythicEffectContext.h"
#include "Interaction/WorldActions/MythicParticipant.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "MassCommonFragments.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "Settings/MythicDirectorSettings.h"
#include "Settings/MythicIdentitySettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicEntityIdentityDefinition.h"
#include "World/EnvironmentController/EnvironmentTags.h"
#include "World/EnvironmentController/MythicEnvironmentSubsystem.h"
#include "World/Hunting/MythicTags_Hunting.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/Sites/MythicWorldSites.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicSpoor)

void UMythicSpoor::Initialize(UMythicLivingWorldSubsystem& InLiving) {
    const auto& Rules = UMythicDirectorSettings::Get().Spoor;
    Living = &InLiving;
    Look = Rules.Tracks.LoadSynchronous();
    ReadAction = Rules.ReadAction.LoadSynchronous();
    Living->GetWeatherView().OnWeatherChanged.AddUObject(this, &ThisClass::HandleWeather);
}

float UMythicSpoor::FindWear() const {
    const auto* Weather = GetWorld()->GetSubsystem<UMythicEnvironmentSubsystem>();
    const bool bRaining = Weather && Weather->MatchesWeather(Environment_Weather_Rain);
    return bRaining ? UMythicDirectorSettings::Get().Spoor.RainLifetimeMultiplier : 1.f;
}

void UMythicSpoor::HandleWeather() {
    const float Next = FindWear();
    if (Next == Wear) return;
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    for (auto& [Id, Trail] : Trails) Trail.FadesAt = Now + FMath::Max(0., Trail.FadesAt - Now) * Next / Wear;
    Wear = Next;
    ScheduleFade();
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

FMythicBelief UMythicSpoor::FindLesson(const FTrail& Trail) const {
    FMythicBelief Lesson;
    Lesson.EventTag = TAG_LIVINGWORLD_EVENT_TRACKS;
    Lesson.Cell = Living->GetTerritoryGrid()->WorldToCell(Trail.Tracks);
    const auto* Mass = GetWorld()->GetSubsystem<UMassEntitySubsystem>();
    const auto* Identity = Mass && Mass->GetEntityManager().IsEntityActive(Trail.Quarry)
        ? Mass->GetEntityManager().GetFragmentDataPtr<FMythicIdentityFragment>(Trail.Quarry) : nullptr;
    if (!Identity) return Lesson;
    Lesson.Subject = Identity->GetEntityId();
    Lesson.InvolvedFaction = Identity->GetFaction();
    return Lesson;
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
    HandleWeather();
    Trail.Tracks = Tracks;
    Trail.FadesAt = UMythicClockSubsystem::Now(*GetWorld()) + Rules.Lifetime * Wear;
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

void UMythicSpoor::GatherActions(const FMythicParticipant&, const FMythicEntityId& Subject, TArray<FMythicWorldActionOffer>& Offers) const {
    const auto* Trail = ReadAction ? Trails.Find(Subject) : nullptr;
    if (Trail) Offers.Emplace(*ReadAction, FMythicActionEffect::Teaches(FindLesson(*Trail)));
}

bool UMythicSpoor::Perform(FMythicParticipant& User, const FMythicEntityId& Subject, const FMythicWorldActionOffer& Offer, FGameplayTag&) {
    auto& Trail = Trails.FindChecked(Subject);
    const auto& Rules = UMythicDirectorSettings::Get().Spoor;
    const auto Quarry = FindQuarry(Trail);
    const bool bClose = Quarry && FVector::Dist2D(*Quarry, Trail.Tracks) <= Rules.StepDistance;
    FMythicCueParameters Cue;
    Cue.Location = Trail.Tracks;
    Living->GetSites()->Remove(Subject);
    if (const auto Next = bClose ? TOptional<FVector>() : FindNext(Subject, Trail, Trail.Tracks)) {
        Show(Subject, Trail, *Next);
        User.Read(Rules.LeadsOn, FindLesson(Trail));
        User.Show(TAG_GameplayCue_Hunting_Spoor_Revealed, Cue);
    } else {
        Trails.Remove(Subject);
        ScheduleFade();
        User.Read(bClose ? Rules.QuarryClose : Rules.GoneCold, Offer.Effect.Lesson);
        User.Show(bClose ? TAG_GameplayCue_Hunting_Spoor_TrailEnd : TAG_GameplayCue_Hunting_Spoor_Faded, Cue);
    }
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
