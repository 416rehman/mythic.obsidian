#pragma once

#include "World/Areas/MythicAreaComponent.h"
#include "World/Secrets/MythicSecretTypes.h"
#include "MythicSecretComponent.generated.h"

/** A hidden find. A player who walks into it gets its rewards once. */
UCLASS(ClassGroup = "Mythic", meta = (BlueprintSpawnableComponent, DisplayName = "Mythic Secret"))
class MYTHIC_API UMythicSecretComponent final : public UMythicAreaComponent {
    GENERATED_BODY()

public:
    /** What players find here, who may find it, and what they get. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secret", meta = (ShowOnlyInnerProperties))
    FMythicSecretDef Secret;

    /** On gives the find to whoever comes first, and this world remembers that it is gone. Off lets every character find it once, which needs a Found Tag. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Secret")
    bool bFirstFinderOnly = false;

    virtual bool Visit(AMythicPlayerController& Visitor, const FMythicEntityId& Id, const FSphere& Place, UMythicAreas& Areas) const override;

protected:
#if WITH_EDITOR
    virtual void FindProblems(TArray<FText>& Problems) const override;
#endif
};
