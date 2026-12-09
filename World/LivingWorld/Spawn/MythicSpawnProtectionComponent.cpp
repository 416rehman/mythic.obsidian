#include "World/LivingWorld/Spawn/MythicSpawnProtectionComponent.h"

UMythicSpawnProtectionComponent::UMythicSpawnProtectionComponent() {
    InitBoxExtent(FVector(200.0f, 200.0f, 150.0f));
    BodyInstance.SetCollisionEnabled(ECollisionEnabled::QueryOnly, false);
    BodyInstance.SetObjectType(ECC_WorldDynamic);
    BodyInstance.SetResponseToAllChannels(ECR_Ignore);
    BodyInstance.SetResponseToChannel(ECC_Pawn, ECR_Overlap);
    SetGenerateOverlapEvents(false);
    SetCanEverAffectNavigation(false);
}
