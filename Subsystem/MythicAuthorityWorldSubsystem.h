#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "MythicAuthorityWorldSubsystem.generated.h"

/** Mutable world state lives only on the authority for the current play world. */
UCLASS(Abstract)
class MYTHIC_API UMythicAuthorityWorldSubsystem : public UWorldSubsystem {
    GENERATED_BODY()

public:
    static bool IsPlayMap(const UWorld &World);
    virtual bool ShouldCreateSubsystem(UObject *Outer) const override final;

protected:
    virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override final;
    virtual bool ShouldCreateAuthoritySubsystem(const UWorld &World) const { return true; }
};
