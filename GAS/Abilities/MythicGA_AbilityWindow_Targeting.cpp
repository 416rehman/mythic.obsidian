#include "MythicGA_AbilityWindow.h"
#include "Engine/World.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/MythicCombatRelationshipLibrary.h"

namespace {
FMythicCombatQueryFilter AimFilter(const AActor &Avatar) {
    FMythicCombatQueryFilter Filter;
    Filter.SourceActor = &Avatar;
    Filter.SourceEntityId = UMythicCombatRelationshipLibrary::ResolveEntityId(&Avatar);
    Filter.ObjectQueryParams = FCollisionObjectQueryParams(ECC_Pawn);
    Filter.bIncludeMassEntities = true;
    Filter.bIncludeActors = true;
    Filter.bExcludeSource = true;
    Filter.bRequireAbilityTarget = true;
    Filter.bExcludeDead = true;
    Filter.bExcludeDowned = true;
    return Filter;
}
}

/** Remembers the body under the exact aim. Returns how far the aim gets before a body or a wall stops it. */
float UMythicGA_AbilityWindow::FindAimedTarget(float Range) {
    AActor *Avatar = WindowAvatar.Get();
    FVector Eye;
    FRotator Rotation;
    Avatar->GetActorEyesViewPoint(Eye, Rotation);
    const FVector Direction = GetAimDirection().GetSafeNormal();
    if (Eye.ContainsNaN() || Direction.ContainsNaN() || Direction.IsNearlyZero()) return 0.f;
    FMythicCombatQueryHit Hit;
    float Reach = Range;
    if (!FMythicCombatQueryResolver::QueryRay(*GetWorld(), Eye, Eye + Direction * Range, AimFilter(*Avatar), Hit, &Reach)) return Reach;
    AimedTarget = FMythicAbilityRecipient(Hit);
    return FVector::DotProduct(Hit.ImpactPoint - Eye, Direction);
}

bool UMythicGA_AbilityWindow::ResolveHostileIntent(float Range, float Reach) {
    AActor* Avatar=WindowAvatar.Get();
    UWorld* World = GetWorld();
    if (!World || !Avatar || !IsAuthority()) return false;
    FVector Eye; FRotator Rotation; Avatar->GetActorEyesViewPoint(Eye,Rotation);
    const FVector Direction=GetAimDirection().GetSafeNormal();
    if (Eye.ContainsNaN() || Direction.ContainsNaN() || Direction.IsNearlyZero()) return false;

    const auto Eligible = [&](const FMythicAbilityRecipient &Target, AActor *&Actor, FVector &Point) {
        return ResolveRecipient(Target, Actor, Point, false)
            && FVector::DistSquared(Avatar->GetActorLocation(), Point) <= FMath::Square(Range)
            && EligibleRecipient(Target, Actor, false);
    };
    AActor *Actor;
    FVector Point;
    if (Eligible(AimedTarget, Actor, Point) && ResolveRecipient(AimedTarget, Actor, Point)) {
        IntentTarget = AimedTarget;
        return true;
    }
    if (!FMath::IsFinite(HostileAimAssistDegrees) || HostileAimAssistDegrees<=0) return false;
    const double Cosine=FMath::Cos(FMath::DegreesToRadians(FMath::Clamp(HostileAimAssistDegrees,0.0f,12.0f)));

    const auto Filter = AimFilter(*Avatar);
    TArray<FMythicCombatQueryHit> Candidates;
    FMythicCombatQueryResolver::QuerySphere(*World, Avatar->GetActorLocation(), Range, Filter, Candidates);

    TOptional<FMythicAbilityRecipient> Best;
    double BestOffset = DBL_MAX, BestDepth = DBL_MAX;
    for (const auto &Candidate : Candidates) {
        const FMythicAbilityRecipient Target(Candidate);
        if ((Best && *Best == Target) || !Eligible(Target, Actor, Point)) continue;
        if (UMythicCombatRelationshipLibrary::IsPlayerEntity(World, Target.Id)
            || !UMythicCombatRelationshipLibrary::IsHostileForAbilityEffects(World, Filter.SourceEntityId, Target.Id)) continue;
        if (Actor) Point = Actor->GetTargetLocation(Avatar);
        if (Point.ContainsNaN()) continue;
        const FVector Delta=Point-Eye;
        const double Depth=FVector::DotProduct(Delta,Direction);
        if (Depth<=0 || Depth>Reach || FVector::DotProduct(Delta.GetSafeNormal(),Direction)<Cosine) continue;
        const double Offset=(Delta-Direction*Depth).SizeSquared();
        if (Offset>BestOffset || (Offset==BestOffset && (Depth>BestDepth
            || (Depth==BestDepth && Best && !Target.Precedes(*Best))))) continue;
        if (!FMythicCombatQueryResolver::HasLineOfSight(*World, Eye, Point, Avatar, Actor, false)) continue;
        Best=Target; BestOffset=Offset; BestDepth=Depth;
    }
    if (!Best || !ResolveRecipient(*Best, Actor, Point)) return false;
    IntentTarget = *Best;
    return true;
}
