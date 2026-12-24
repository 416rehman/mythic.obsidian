#include "World/Props/MythicPropCell.h"

#include "Components/SceneComponent.h"
#include "Settings/MythicClockSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicPropCell)

bool FMythicPropSpot::Burns(const UMythicClockSettings& Clock, double WorldTime) const {
    return (DayTimes & (1 << Clock.GetDayPhase(Clock.GetGameHour(WorldTime - Delay)))) != 0;
}

#if WITH_EDITOR
namespace {
// Only what a designer can edit counts. Each light also carries an identifier of its own.
bool HasSameSettings(const UObject& A, const UObject& B) {
    if (A.GetClass() != B.GetClass()) return false;
    for (TFieldIterator<FProperty> It(A.GetClass()); It; ++It) {
        if (!It->HasAnyPropertyFlags(CPF_Edit)) continue;
        for (int32 Index = 0; Index < It->ArrayDim; ++Index) {
            if (!It->Identical_InContainer(&A, &B, Index)) return false;
        }
    }
    return true;
}
}

void UMythicPropCell::Take(USceneComponent& Part, const FMythicPropSpot& Spot) {
    Part.SetRelativeTransform(FTransform::Identity);
    Part.SetMobility(EComponentMobility::Movable);
    // Copies made from these settings belong to their actor only when they count as native.
    Part.CreationMethod = EComponentCreationMethod::Native;
    auto* Source = Sources.FindByPredicate([&Part](const FMythicPropSource& Row) { return HasSameSettings(*Row.Settings, Part); });
    if (!Source) {
        // Repeated cooks need the same name.
        const auto Name = FString::Printf(TEXT("Part_%d"), Sources.Num());
        Part.Rename(*Name, this, REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
        Source = &Sources.AddDefaulted_GetRef();
        Source->Settings = &Part;
    }
    Source->Spots.Add(Spot);
}
#endif
