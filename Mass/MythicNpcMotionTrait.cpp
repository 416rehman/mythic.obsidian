#include "Mass/MythicNpcMotionTrait.h"

#include "Mass/MythicNpcPresentation.h"
#include "MassEntityTemplateRegistry.h"

void UMythicNpcMotionTrait::BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const {
    BuildContext.AddFragment<FMythicNpcVisual>();
    BuildContext.AddFragment<FMythicMassPresentationMotion>();
}
