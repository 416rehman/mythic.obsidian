#include "World/LivingWorld/MythicWorldStateSubsystem.h"

#include "Engine/World.h"
#include "Mythic.h"
#include "Settings/MythicDirectorSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicWorldStateSubsystem)

void UMythicWorldStateSubsystem::Initialize(FSubsystemCollectionBase &Collection) {
    Super::Initialize(Collection);
    Living = Collection.InitializeDependency<UMythicLivingWorldSubsystem>();
    if (Living) Living->OnWorldSimCommitted.AddUObject(this, &ThisClass::ReadRecord);
}

void UMythicWorldStateSubsystem::Deinitialize() {
    if (Living) Living->OnWorldSimCommitted.RemoveAll(this);
    Super::Deinitialize();
}

void UMythicWorldStateSubsystem::ServerSetFlag(FGameplayTag Flag, FMythicFactionId Faction) {
    if (!Flag.IsValid()) return;
    Raised.AddUnique({Flag, Faction});
    Refresh();
}

void UMythicWorldStateSubsystem::ServerClearFlag(FGameplayTag Flag) {
    Raised.RemoveAll([&Flag](const auto &Row) { return Row.Flag == Flag; });
    Refresh();
}

void UMythicWorldStateSubsystem::Restore(const TArray<FMythicRaisedWorldFlag> &Saved) {
    Raised = Saved;
    // A flag whose tag no longer exists cannot be cleared by anything.
    Raised.RemoveAll([](const auto &Row) { return !Row.Flag.IsValid(); });
    Refresh();
}

void UMythicWorldStateSubsystem::ReadRecord() {
    if (!Living->IsSystemActive()) return;
    Living->GetCausalFabric()->ReadSince(EMythicRecordReader::WorldFlags, Fresh, Missed);
    // The newest event decides, so older ones come first.
    Missed.Sort([](const auto &A, const auto &B) { return A.LastEventId < B.LastEventId; });
    for (const auto &Event : Missed) Answer(Event.EventTag, Event.Faction);
    for (const auto &Event : Fresh) Answer(Event.EventTag, Event.PrimaryFaction);
    Refresh();
}

void UMythicWorldStateSubsystem::Answer(const FGameplayTag &Event, FMythicFactionId Faction) {
    for (const auto &Rule : UMythicDirectorSettings::Get().WorldFlags) {
        const FMythicRaisedWorldFlag Row{Rule.Flag, Faction};
        if (Event.MatchesAny(Rule.RaisedBy)) Raised.AddUnique(Row);
        else if (Event.MatchesAny(Rule.ClearedBy)) Raised.Remove(Row);
    }
}

void UMythicWorldStateSubsystem::Refresh() {
    FGameplayTagContainer Flags;
    for (const auto &Row : Raised) Flags.AddTag(Row.Flag);
    if (Flags == WorldFlags) return;
    WorldFlags = MoveTemp(Flags);
    UE_LOG(Myth, Log, TEXT("World flags: %s"), WorldFlags.IsEmpty() ? TEXT("none") : *WorldFlags.ToStringSimple());
}
