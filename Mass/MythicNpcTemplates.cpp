#include "Mass/MythicNpcTemplates.h"

#include "Engine/World.h"
#include "Mass/EntityFragments.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Fragments/MythicTravelerFragment.h"
#include "Mass/MythicMassHumanoids.h"
#include "Mass/MythicMassWildlife.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassCharacterTrajectoryFragments.h"
#include "MassEntityConfigAsset.h"
#include "MassMovementFragments.h"
#include "MassSpawnerSubsystem.h"
#include "MassSpringMovementFragments.h"
#include "Settings/MythicPopulationSettings.h"

namespace {
using EPurpose = EMythicNpcTemplate;

bool SupportsPurpose(const FMassArchetypeCompositionDescriptor& Row, EPurpose Purpose) {
    const bool bModular = Purpose == EPurpose::ModularVisual;
    const bool bSingle = Purpose == EPurpose::SingleVisual;
    if (Row.Contains<FMythicMassHumanoidVisual>() != bModular || Row.Contains<FMythicMassAnimalVisual>() != bSingle) return false;
    const bool bRecord = !bModular && !bSingle;
    if (Row.Contains<FMythicIdentityFragment>() != bRecord || Row.Contains<FMythicConditionFragment>() != bRecord) return false;
    if (!bRecord) {
        return bSingle || (Row.Contains<FMythicMassPresentationMotion>() && Row.Contains<FTransformFragment>()
            && Row.Contains<FMassDesiredMovementFragment>() && Row.Contains<FSpringMovementRuntime>()
            && Row.Contains<FCharacterTrajectoryFragment>() && Row.Contains<FSpringMovementSettings>()
            && Row.Contains<FCharacterTrajectoryParameters>());
    }

    const bool bActive = Purpose != EPurpose::BodyLink;
    const bool bEcology = Purpose == EPurpose::Ecology || Purpose == EPurpose::DebugEcology || Purpose == EPurpose::EncounterEcology;
    const bool bScheduled = bActive && !bEcology;
    return Row.Contains<FMythicSignificanceFragment>() == bActive
        && Row.Contains<FMythicNPCTag>() == bScheduled && Row.Contains<FMythicScheduleFragment>() == bScheduled
        && Row.Contains<FMythicCreatureTag>() == bEcology && Row.Contains<FMythicCreatureFragment>() == bEcology
        && Row.Contains<FMythicDebugPedTag>() == (Purpose == EPurpose::DebugScheduled || Purpose == EPurpose::DebugEcology)
        && Row.Contains<FMythicEncounterEntityTag>() == (Purpose == EPurpose::EncounterScheduled || Purpose == EPurpose::EncounterEcology)
        && Row.Contains<FMythicGroupMemberTag>() == (Purpose == EPurpose::Group)
        && Row.Contains<FMythicGroupFragment>() == (Purpose == EPurpose::Group)
        && Row.Contains<FMythicSoldierTag>() == (Purpose == EPurpose::Patrol)
        && Row.Contains<FMythicTravelerTag>() == (Purpose == EPurpose::Passerby || Purpose == EPurpose::Traveler)
        && Row.Contains<FMythicTravelerFragment>() == (Purpose == EPurpose::Traveler);
}
}

bool MythicPedFactory::PrepareTemplates(UWorld& World) {
    if (!World.GetSubsystem<UMassSpawnerSubsystem>()) return false;
    const auto& Templates = UMythicPopulationSettings::Get().NpcTemplates;
    TSet<FGuid> Seen;
    for (uint8 Index = 0; Index < static_cast<uint8>(EPurpose::Count); ++Index) {
        const auto Purpose = static_cast<EPurpose>(Index);
        const auto* Path = Templates.Find(Purpose);
        const auto* Config = Path ? Path->LoadSynchronous() : nullptr;
        if (!Config || !Config->GetConfig().GetGuid().IsValid() || Seen.Contains(Config->GetConfig().GetGuid())
            || !SupportsPurpose(Config->GetOrCreateEntityTemplate(World).GetCompositionDescriptor(), Purpose)) {
            UE_LOG(LogMass, Error, TEXT("Invalid or duplicate NPC template for %s in Mythic Population: %s"),
                *UEnum::GetValueAsString(Purpose), *GetPathNameSafe(Config));
            return false;
        }
        Seen.Add(Config->GetConfig().GetGuid());
    }
    return true;
}

TArray<FMassEntityHandle> MythicPedFactory::CreateEntities(FMassEntityManager& Manager, EMythicNpcTemplate Template, int32 Count,
    TFunctionRef<void(TConstArrayView<FMassEntityHandle>)> Initialize) {
    if (Count <= 0 || Manager.RequiresDeferredCommands()) return {};
    UWorld* World = Manager.GetWorld();
    auto* Spawner = UWorld::GetSubsystem<UMassSpawnerSubsystem>(World);
    if (!Spawner || &Spawner->GetEntityManagerChecked() != &Manager) return {};
    const auto* Path = UMythicPopulationSettings::Get().NpcTemplates.Find(Template);
    const auto* Config = Path ? Path->Get() : nullptr;
    if (!Config) return {};
    const auto& Definition = Config->GetOrCreateEntityTemplate(*World);
    if (!SupportsPurpose(Definition.GetCompositionDescriptor(), Template)) return {};

    TArray<FMassEntityHandle> Entities;
    const auto Creation = Spawner->SpawnEntities(Definition, Count, Entities);
    if (!Creation || Entities.Num() != Count) return {};
    Initialize(Entities);
    return Entities;
}

FMassEntityHandle MythicPedFactory::CreateBodyLink(FMassEntityManager& Manager, const FMythicIdentityFragment& Identity) {
    const auto Entities = CreateEntities(Manager, EPurpose::BodyLink, 1, [&](TConstArrayView<FMassEntityHandle> Batch) {
        Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Batch[0]) = Identity;
    });
    return Entities.IsEmpty() ? FMassEntityHandle{} : Entities[0];
}
