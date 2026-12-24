#include "World/Props/MythicPropScheduleComponent.h"

#include "World/Props/MythicPropCell.h"
#include "World/Props/MythicPropSubsystem.h"

#if WITH_EDITOR
#include "Misc/DataValidation.h"
#include "World/Props/MythicPropCellTransformer.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicPropScheduleComponent)

FMythicPropSpot UMythicPropScheduleComponent::MakeSpot(const FVector& Location) const {
    FMythicPropSpot Spot;
    if (!DayTimes.IsEmpty()) {
        Spot.DayTimes = 0;
        for (const EDayTime DayTime : DayTimes) Spot.DayTimes |= 1 << DayTime;
    }
    Spot.Delay = FRandomStream(GetTypeHash(FIntVector(Location))).FRandRange(DelaySeconds.X, DelaySeconds.Y);
    return Spot;
}

void UMythicPropScheduleComponent::BeginPlay() {
    Super::BeginPlay();
    if (auto* Props = GetWorld()->GetSubsystem<UMythicPropSubsystem>()) Props->AddActor(*this);
}

#if WITH_EDITOR
EDataValidationResult UMythicPropScheduleComponent::IsDataValid(FDataValidationContext& Context) const {
    TArray<FText> Problems;
    if (!(DelaySeconds.X >= 0. && DelaySeconds.Y >= DelaySeconds.X)) {
        Problems.Add(NSLOCTEXT("MythicProp", "Delay", "Delay Seconds needs a shortest wait of zero or more and a longest wait that is not below it."));
    }
    // A component inside a Blueprint has no owner. Its class default object stands in for one.
    const auto* Class = GetTypedOuter<UClass>();
    if (const auto* Prop = GetOwner() ? GetOwner() : Class ? Cast<AActor>(Class->GetDefaultObject()) : nullptr) {
        UMythicPropCellTransformer::FindProblems(*Prop, Problems);
    }
    for (const auto& Problem : Problems) Context.AddError(Problem);
    return CombineDataValidationResults(Super::IsDataValid(Context),
        Problems.IsEmpty() ? EDataValidationResult::Valid : EDataValidationResult::Invalid);
}
#endif
