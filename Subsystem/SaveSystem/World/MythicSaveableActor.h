#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "World/Entity/MythicEntityId.h"
#include "MythicSaveableActor.generated.h"

UINTERFACE(MinimalAPI, Blueprintable)
class UMythicSaveableActor : public UInterface {
    GENERATED_BODY()
};

class MYTHIC_API IMythicSaveableActor {
    GENERATED_BODY()

public:
    /** A transient presentation can opt out when its durable owner already captures the same goods. */
    virtual bool ShouldCaptureWorldActor() const { return true; }

    /** Placed actors use their cooked level instance identity. Runtime actors keep the authority's first issued key. */
    FMythicEntityId GetSaveableActorId() const;

    virtual void SerializeCustomData(TArray<uint8> &OutCustomData) {
    }

    virtual void DeserializeCustomData(const TArray<uint8> &InCustomData) {
    }
private:
    friend struct FSerializedWorldActorHelper;
    mutable FGuid RuntimeSaveGuid;
};
