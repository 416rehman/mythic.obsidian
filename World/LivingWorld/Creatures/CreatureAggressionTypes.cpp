#include "World/LivingWorld/Creatures/CreatureAggressionTypes.h"

#include "World/LivingWorld/Creatures/CreatureSpeciesTypes.h"

void FMythicCreatureAggressionMatrix::Build(const UDataTable *AggressionTable,
    TConstArrayView<const FMythicCreatureSpeciesRow *> Species, TConstArrayView<FMythicCreatureInteractionRule> Rules) {
    Entries.Reset();
    Hunters.Reset();
    if (AggressionTable && AggressionTable->GetRowStruct() == FMythicCreatureAggressionRow::StaticStruct()) {
        AggressionTable->ForeachRow<FMythicCreatureAggressionRow>(TEXT("Creature aggression"),
            [this](const FName &, const FMythicCreatureAggressionRow &Row) {
                if (Row.AttackerSpeciesId != 0 && Row.TargetSpeciesId != 0 && Row.AttackerSpeciesId != Row.TargetSpeciesId) {
                    const float Aggression = FMath::Clamp(Row.Aggression, 0.0f, 1.0f);
                    Entries.FindOrAdd(PackKey(Row.AttackerSpeciesId, Row.TargetSpeciesId)).Competition = Aggression;
                    FMythicCreatureInteraction &Reverse = Entries.FindOrAdd(PackKey(Row.TargetSpeciesId, Row.AttackerSpeciesId));
                    Reverse.Threat = FMath::Max(Reverse.Threat, Aggression);
                }
            });
    }

    for (const FMythicCreatureInteractionRule &Rule : Rules) {
        const FMythicCreatureInteraction Interaction = {
            FMath::Clamp(Rule.Interaction.Predation, 0.0f, 1.0f),
            FMath::Clamp(Rule.Interaction.Threat, 0.0f, 1.0f),
            FMath::Clamp(Rule.Interaction.Competition, 0.0f, 1.0f)};
        for (const FMythicCreatureSpeciesRow *Observer : Species) {
            if (!Observer->SpeciesTag.MatchesAny(Rule.Observers)) {
                continue;
            }
            if (Rule.bHumanoidTarget) {
                Entries.Add(PackKey(Observer->SpeciesId, HumanoidTarget), Interaction);
            }
            for (const FMythicCreatureSpeciesRow *Target : Species) {
                if (Target->SpeciesTag.MatchesAny(Rule.Targets)) {
                    Entries.Add(PackKey(Observer->SpeciesId, Target->SpeciesId), Interaction);
                }
            }
        }
    }

    for (const auto &Entry : Entries) {
        if (Entry.Value.Predation > 0.0f) {
            Hunters.Add(static_cast<uint8>(Entry.Key >> 8));
        }
    }
}
