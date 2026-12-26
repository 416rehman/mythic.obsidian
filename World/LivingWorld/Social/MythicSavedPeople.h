#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Utility/MythicArchive.h"
#include "World/Entity/MythicEntityId.h"

/** Saves each person once at the start of a section, and a short number wherever they come up after that. */
class FMythicSavedPeople {
public:
    /** Call it for everybody before writing the section. */
    void Add(const FMythicEntityId& Id) {
        if (!Id.IsValid() || Numbers.Contains(Id)) return;
        People.Add(Id);
        Numbers.Add(Id, People.Num());
    }

    void VisitAll(FArchive& Ar) {
        MythicArchive::VisitRows(Ar, People, sizeof(uint8) + sizeof(FGuid), [&Ar](FMythicEntityId& Id) {
            Id.SerializeAuthority(Ar);
            if (!Id.IsValid()) Ar.SetError();
        });
    }

    /** Zero stands for nobody. */
    void Visit(FArchive& Ar, FMythicEntityId& Id) const {
        uint32 Number = Ar.IsSaving() ? Numbers.FindRef(Id) : 0;
        Ar.SerializeIntPacked(Number);
        if (Ar.IsSaving()) return;
        if (Number > static_cast<uint32>(People.Num())) Ar.SetError();
        Id = Number && !Ar.IsError() ? People[Number - 1] : FMythicEntityId();
    }

private:
    TArray<FMythicEntityId> People;
    TMap<FMythicEntityId, uint32> Numbers;
};
