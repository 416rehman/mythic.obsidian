#pragma once

#include "CoreMinimal.h"
#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "Containers/Set.h"
#include "World/Digging/MythicDigSite.h"
#include "MythicDiggingSubsystem.generated.h"

UCLASS()
class MYTHIC_API UMythicDiggingSubsystem : public UMythicAuthorityWorldSubsystem {
    GENERATED_BODY()

public:
    bool ServerResolveAndConsumeAt(const FVector &DigLoc, FMythicDigSiteEntry &OutEntry);

    bool IsConsumed(int32 SiteId) const { return ConsumedSiteIds.Contains(SiteId); }

    const UMythicDigSiteRegistry *GetRegistry() const;

    void GetConsumedSiteIds(TArray<int32> &Out) const { Out = ConsumedSiteIds.Array(); }

    void LoadConsumedSiteIds(const TArray<int32> &In) { ConsumedSiteIds.Append(In); }

private:
    TSet<int32> ConsumedSiteIds;
};
