#pragma once

#include "CoreMinimal.h"
#include "World/LivingWorld/Changes/MythicWorldChange.h"

class UItemDefinition;
struct FMythicOwner;
class UMythicLivingWorldSubsystem;

/**
 * The goods and coins of a faction, counted in pieces. Shelves, chests, fields and coffers of its towns are all part of one set of
 * stores, so everything that somebody from outside brings or takes goes through here.
 */
namespace MythicStores {
    using FTaken = TPair<const UItemDefinition *, int32>;

    /** True when the faction has stores that this person does not share. Its own people make and use its goods anyway. */
    MYTHIC_API bool IsOutsider(const UMythicLivingWorldSubsystem &Living, FMythicFactionId Side, const FMythicEntityId &Who);

    /** Pieces of these goods that the faction can still hand out. Unset for goods and factions without stores. */
    MYTHIC_API TOptional<int32> CountGoods(const UMythicLivingWorldSubsystem &Living, FMythicFactionId Side, const UItemDefinition &Goods);
    /** Coins that the faction can still pay. Zero for a faction without stores. */
    MYTHIC_API int32 CountCoins(const UMythicLivingWorldSubsystem &Living, FMythicFactionId Side);
    /** Coins that a shop or officer of the faction can pay this person. Its own people settle among themselves. */
    MYTHIC_API int32 FindPurse(const UMythicLivingWorldSubsystem &Living, FMythicFactionId Side, const FMythicEntityId &Who);

    /** SERVER: pieces that reach the stores, or leave them when below zero. Ask IsOutsider first. */
    MYTHIC_API void MoveGoods(UMythicLivingWorldSubsystem &Living, FMythicFactionId Side, const UItemDefinition &Goods, int32 Pieces,
        FMythicWorldCause Cause);
    MYTHIC_API void MoveCoins(UMythicLivingWorldSubsystem &Living, FMythicFactionId Side, int32 Coins, FMythicWorldCause Cause);

    /** SERVER: pieces that somebody put into a container, or took from it when below zero. Only the property of a faction counts. */
    MYTHIC_API void MoveProperty(UMythicLivingWorldSubsystem &Living, const FMythicOwner &Owner, const FMythicEntityId &Who, const FVector &Place,
        const UItemDefinition &Goods, int32 Pieces);

    /** The faction that somebody takes from when they gather here. Nobody on free land and on the land of their own faction. */
    MYTHIC_API FMythicOwner FindLandOwner(const UMythicLivingWorldSubsystem &Living, const FVector &Place, const FMythicEntityId &Who);
    /** SERVER: goods that grew or lived on land leave the stores of whoever holds it, and its law hears of it. */
    MYTHIC_API void TakeFromLand(UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Who, const FVector &Place, TConstArrayView<FTaken> Goods);
}
