#include "World/Influence/MythicInfluenceSourceComponent.h"

#include "GameFramework/Actor.h"
#include "World/Influence/MythicInfluenceSubsystem.h"

#if WITH_EDITOR
#include "Misc/DataValidation.h"
#include "World/Props/MythicPropCellTransformer.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicInfluenceSourceComponent)

UMythicInfluenceSourceComponent::UMythicInfluenceSourceComponent() {
    PrimaryComponentTick.bCanEverTick = false;
    bAutoActivate = true;
}

uint8 UMythicInfluenceSourceComponent::GetDayMask() const {
    if (DayTimes.IsEmpty()) return MAX_uint8;
    uint8 Mask = 0;
    for (const EDayTime DayTime : DayTimes) Mask |= 1 << DayTime;
    return Mask;
}

void UMythicInfluenceSourceComponent::Activate(bool bReset) {
    Super::Activate(bReset);
    Refresh();
}

void UMythicInfluenceSourceComponent::Deactivate() {
    Super::Deactivate();
    Refresh();
}

void UMythicInfluenceSourceComponent::BeginPlay() {
    Super::BeginPlay();
    Refresh();
}

void UMythicInfluenceSourceComponent::EndPlay(const EEndPlayReason::Type Reason) {
    Super::EndPlay(Reason);
    Refresh();
}

void UMythicInfluenceSourceComponent::Refresh() {
    auto* World = UMythicInfluenceSubsystem::Find(GetWorld());
    const bool bWorks = HasBegunPlay() && IsActive();
    if (!World || bWorks == !Areas.IsEmpty()) return;
    if (bWorks) World->AddSource(*this, GetOwner()->GetActorLocation(), Areas);
    else World->Remove(Areas);
}

#if WITH_EDITOR
EDataValidationResult UMythicInfluenceSourceComponent::IsDataValid(FDataValidationContext& Context) const {
    TArray<FText> Problems;
    for (int32 Index = 0; Index < Influences.Num(); ++Index) {
        if (Influences[Index].IsValid()) continue;
        Problems.Add(FText::Format(NSLOCTEXT("MythicInfluence", "Entry", "Influences entry {0} needs a tag, a radius above zero and a strength above zero."), Index));
    }
    UMythicPropCellTransformer::FindProblems(*this, Problems);
    for (const auto& Problem : Problems) Context.AddError(Problem);
    return CombineDataValidationResults(Super::IsDataValid(Context),
        Problems.IsEmpty() ? EDataValidationResult::Valid : EDataValidationResult::Invalid);
}
#endif
