#include "World/LivingWorld/LivingWorldSettings.h"

#if WITH_EDITOR
#include "Settings/MythicIdentitySettings.h"
#include "Misc/DataValidation.h"
#include "Navigation/CrowdManager.h"
#include "Settings/MythicDeveloperSettings.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"

#define LOCTEXT_NAMESPACE "MythicLivingWorldSettings"

EDataValidationResult UMythicLivingWorldSettings::IsDataValid(FDataValidationContext& Context) const {
    EDataValidationResult Result = Super::IsDataValid(Context);
    const auto Catalog = MythicPedFactory::CompileSpawnCatalog(CreatureSpeciesTable.LoadSynchronous(),
        GetDefault<UMythicDeveloperSettings>()->CreaturePresentationTable.LoadSynchronous(), MythicPedFactory::EAudit::LoadAssets);
    Context.AddMessage(EMessageSeverity::Info, FText::FromString(Catalog.Report()));
    for (const auto& Error : Catalog.Errors) Context.AddError(FText::FromString(Error));
    if (!Catalog.Errors.IsEmpty()) Result = EDataValidationResult::Invalid;
    const auto Roles = MythicPedFactory::LoadRoles(FactionSettings.LoadSynchronous(), MythicPedFactory::EAudit::LoadAssets);
    Context.AddMessage(EMessageSeverity::Info, FText::FromString(Roles.Report()));
    for (const auto& Error : Roles.Errors) Context.AddError(FText::FromString(Error));
    if (!Roles.Errors.IsEmpty()) Result = EDataValidationResult::Invalid;
    // Bodies past the crowd limit get no avoidance, and Detour logs a failure for each one.
    const FIntProperty* MaxAgentsProperty = FindFProperty<FIntProperty>(UCrowdManager::StaticClass(), TEXT("MaxAgents"));
    if (!MaxAgentsProperty) {
        Context.AddError(LOCTEXT("CrowdLimitUnreadable", "UCrowdManager has no MaxAgents property, so the crowd limit cannot be checked."));
        return EDataValidationResult::Invalid;
    }
    const int32 MaxCrowdAgents = MaxAgentsProperty->GetPropertyValue_InContainer(GetDefault<UCrowdManager>());
    const int32 MaxBodies = MaxEmbodiedActors + MaxCreatureActors;
    if (MaxBodies > MaxCrowdAgents) {
        Context.AddError(FText::Format(
            LOCTEXT("CrowdTooSmall", "MaxEmbodiedActors + MaxCreatureActors is {0}, above the {1} agents [/Script/AIModule.CrowdManager] MaxAgents allows in DefaultEngine.ini."),
            MaxBodies, MaxCrowdAgents));
        Result = EDataValidationResult::Invalid;
    }
    const auto &Identity = UMythicIdentitySettings::Get();
    if (!Identity.HasValidGeneration()) {
        Context.AddError(LOCTEXT("IdentityGeneration", "Check Mythic Identity name syllables, age distributions, variant count and id attempts."));
        Result = EDataValidationResult::Invalid;
    }
    if (!Identity.HasValidPlacement()) {
        Context.AddError(LOCTEXT("IdentityPlacement", "Check Mythic Identity placement bounds, capsule dimensions, fixed anchor tolerance and water profile."));
        Result = EDataValidationResult::Invalid;
    }
    return Result == EDataValidationResult::Invalid ? Result : EDataValidationResult::Valid;
}

#undef LOCTEXT_NAMESPACE
#endif
