#include "MythicGA_AbilityWindow.h"
#include "Engine/World.h"
#include "GAS/Combat/MythicCombatQueryResolver.h"
#include "GAS/MythicCombatRelationshipLibrary.h"

bool UMythicGA_AbilityWindow::ResolveHostileIntent(float Range) {
    AActor* Avatar=WindowAvatar.Get();
    UWorld* World = GetWorld();
    if (!World || !Avatar || !CurrentActorInfo || !CurrentActorInfo->IsNetAuthority()) return false;
    FVector Eye; FRotator Rotation; Avatar->GetActorEyesViewPoint(Eye,Rotation);
    const FVector Direction=GetAimDirection().GetSafeNormal();
    if (Eye.ContainsNaN() || Direction.ContainsNaN() || Direction.IsNearlyZero()) return false;

    FMythicCombatQueryFilter RayFilter;
    RayFilter.SourceActor = Avatar;
    RayFilter.SourceEntityId = UMythicCombatRelationshipLibrary::ResolveEntityId(Avatar);
    RayFilter.ObjectQueryParams = FCollisionObjectQueryParams(ECC_Pawn);
    RayFilter.bIncludeMassEntities = true;
    RayFilter.bIncludeActors = true;
    RayFilter.bExcludeSource = true;
    RayFilter.bExcludeDead = true;
    RayFilter.bExcludeDowned = true;

    FMythicCombatQueryHit RayHit;
    float BlockingDistance = Range;
    const bool bHit = FMythicCombatQueryResolver::QueryRay(*World, Eye, Eye + Direction * Range, RayFilter, RayHit, &BlockingDistance);
    const auto Eligible=[&](AActor* Target) {
        return IsEligibleAbilityTarget(Target,false,false,false)
            && FVector::DistSquared(Avatar->GetActorLocation(),Target->GetActorLocation())<=FMath::Square(Range);
    };
    if (bHit && Eligible(RayHit.ClaimTarget(*World)) && CheckTargetIncarnation(RayHit.Actor.Get())) {
        IntentTarget=RayHit.Actor.Get(); return true;
    }
    if (!FMath::IsFinite(HostileAimAssistDegrees) || HostileAimAssistDegrees<=0) return false;
    const double MaxDepth = bHit ? FVector::DotProduct(RayHit.ImpactPoint - Eye, Direction) : static_cast<double>(BlockingDistance);
    const double Cosine=FMath::Cos(FMath::DegreesToRadians(FMath::Clamp(HostileAimAssistDegrees,0.0f,12.0f)));

    FMythicCombatQueryFilter AssistFilter = RayFilter;
    AssistFilter.bUseCone = false;
    TArray<FMythicCombatQueryHit> Candidates;
    FMythicCombatQueryResolver::QuerySphere(*World, Avatar->GetActorLocation(), Range, AssistFilter, Candidates);

    AActor* Best=nullptr; double BestOffset=DBL_MAX,BestDepth=DBL_MAX;
    for (auto& Candidate : Candidates) {
        auto* Target = Candidate.ClaimTarget(*World);
        if (Target==Best || !Eligible(Target)) continue;
        const FVector Point=Target->GetTargetLocation(Avatar);
        if (Point.ContainsNaN()) continue;
        const FVector Delta=Point-Eye;
        const double Depth=FVector::DotProduct(Delta,Direction);
        if (Depth<=0 || Depth>MaxDepth || FVector::DotProduct(Delta.GetSafeNormal(),Direction)<Cosine) continue;
        const double Offset=(Delta-Direction*Depth).SizeSquared();
        if (Offset>BestOffset || (Offset==BestOffset && (Depth>BestDepth
            || (Depth==BestDepth && Best && !Target->GetFName().LexicalLess(Best->GetFName()))))) continue;
        if (!FMythicCombatQueryResolver::HasLineOfSight(*World, Eye, Point, Avatar, Target, false)) continue;
        Best=Target; BestOffset=Offset; BestDepth=Depth;
    }
    if (!Best || !CheckTargetIncarnation(Best)) return false;
    IntentTarget=Best; return true;
}
