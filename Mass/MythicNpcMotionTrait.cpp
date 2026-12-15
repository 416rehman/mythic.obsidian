#include "Mass/MythicNpcMotionTrait.h"

#include "Mass/EntityFragments.h"
#include "Mass/MythicMassHumanoids.h"
#include "MassCharacterTrajectoryFragments.h"
#include "MassEntityManager.h"
#include "MassEntityTemplateRegistry.h"
#include "MassEntityUtils.h"
#include "MassMovementFragments.h"
#include "MassSpringMovementFragments.h"
#include "Settings/MythicPopulationSettings.h"

void UMythicNpcMotionTrait::BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const {
    BuildContext.AddFragment<FMythicMassHumanoidVisual>();
    BuildContext.AddFragment<FMythicMassPresentationMotion>();
    BuildContext.AddFragment<FTransformFragment>();
    BuildContext.AddFragment<FMassDesiredMovementFragment>();
    BuildContext.AddFragment<FSpringMovementRuntime>();
    BuildContext.AddFragment<FCharacterTrajectoryFragment>();

    // Stride speed uses the last two samples, so the trajectory must end one sample ahead.
    FCharacterTrajectoryParameters Prediction;
    Prediction.NumHistorySamples = 2;
    Prediction.NumPredictionSamples = 1;
    Prediction.PredictionSamplingInterval = UMythicPopulationSettings::Get().ModularPresentation.StridePredictionSeconds;
    auto& Manager = UE::Mass::Utils::GetEntityManagerChecked(World);
    BuildContext.AddConstSharedFragment(Manager.GetOrCreateConstSharedFragment<FSpringMovementSettings>());
    BuildContext.AddConstSharedFragment(Manager.GetOrCreateConstSharedFragment(Prediction));
}
