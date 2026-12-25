#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "Interaction/WorldActions/MythicParticipant.h"
#include "Interaction/WorldActions/MythicWorldActions.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

/** One player or NPC that looks at subjects and uses them, by its identity alone. */
struct FMythicActionStudy {
    FMythicActionStudy(UMythicLivingWorldSubsystem& InLiving, const FMythicEntityId& InUser)
        : Actions(*InLiving.GetWorldActions()), User(InUser) {}
    explicit FMythicActionStudy(const AMythicPlayerController& Player)
        : FMythicActionStudy(*Player.GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>(),
            Player.GetPlayerState<AMythicPlayerState>()->GetPersistentEntityId()) {}

    /** The user as an action sees it, for one call. */
    TUniquePtr<FMythicParticipant> Act() const { return FMythicParticipant::Find(*Actions.GetWorld(), User); }

    TArray<FMythicWorldActionOffer> Gather(const FMythicEntityId& Subject) const {
        TArray<FMythicWorldActionOffer> Offers;
        Actions.Gather(User, Subject, Offers);
        return Offers;
    }

    TOptional<FMythicWorldActionOffer> Find(const FMythicEntityId& Subject, FGameplayTag Action) const {
        const auto Offers = Gather(Subject);
        const auto* Offer = Offers.FindByPredicate([Action](const auto& Row) { return Row.Definition->ActionTag == Action; });
        return Offer ? TOptional<FMythicWorldActionOffer>(*Offer) : TOptional<FMythicWorldActionOffer>();
    }

    bool Offers(const FMythicEntityId& Subject, const UMythicContextActionDefinition* Action) const {
        const auto Offer = Action ? Find(Subject, Action->ActionTag) : TOptional<FMythicWorldActionOffer>();
        return Offer && Offer->IsAvailable();
    }

    /** Does what is offered now. */
    bool Do(const FMythicEntityId& Subject, FGameplayTag Action, const FMythicActionChoice& Choice = {}) {
        const auto Offer = Find(Subject, Action);
        return Actions.Perform(User, Subject, Action, Offer ? Offer->Revision : 0, Failure, Choice);
    }

    /** Does the only thing that is offered. */
    bool DoOnly(const FMythicEntityId& Subject) {
        const auto Offers = Gather(Subject);
        return Offers.Num() == 1 && Do(Subject, Offers[0].Definition->ActionTag);
    }

    UMythicWorldActions& Actions;
    FMythicEntityId User;
    /** Why the last action was refused. */
    FGameplayTag Failure;
};
#endif
