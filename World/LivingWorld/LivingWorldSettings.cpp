#include "World/LivingWorld/LivingWorldSettings.h"
#include "Settings/MythicPopulationSettings.h"

#if WITH_EDITOR
#include "Settings/MythicIdentitySettings.h"
#include "Misc/DataValidation.h"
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
    if (!UMythicPopulationSettings::Get().HasValidAdmission()) {
        Context.AddError(LOCTEXT("AdmissionLimits", "Check Population per-player allowances, Clock admission cadence and body ceilings against CrowdManager MaxAgents."));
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
