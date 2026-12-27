#pragma once

#include "GameplayTagContainer.h"
#include "MythicInfluence.generated.h"

class UMythicEffect;

/** Something that reaches everybody around it, such as the warmth of a fire or the shelter of a tent. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicInfluence {
    GENERATED_BODY()

    /** What it is. Influences in Mythic World Simulation say what each tag does to people and to what others can see. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Influence", meta = (Categories = "Influence"))
    FGameplayTag Tag;

    /** How far it reaches in every direction, in centimeters above zero. Raise it to cover more people, plots or cells, or lower it to make them come closer. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Influence", meta = (ClampMin = "0", Units = "cm"))
    float Radius = 0.f;

    /** How strong it is in the middle, above zero. One is an ordinary fire, lamp or cloud. Raise it for a brighter light, thicker smoke or a faster disease. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Influence", meta = (ClampMin = "0"))
    float Strength = 1.f;

    bool IsValid() const { return Tag.IsValid() && Radius > 0.f && Strength > 0.f && FMath::IsFinite(Radius) && FMath::IsFinite(Strength); }
};

/** What it means to be inside an influence. A new kind of cloud or aura is one row here. */
USTRUCT(BlueprintType)
struct MYTHIC_API FMythicInfluenceRule {
    GENERATED_BODY()

    /** The influence that this row describes. A tag without a row still counts where a system asks for it, such as Irrigation on a farm. */
    UPROPERTY(EditAnywhere, Category = "Influence", meta = (Categories = "Influence"))
    FGameplayTag Tag;

    /** Turn on to let the strength fall evenly to nothing at the edge, as light does. Turn off to make it equally strong everywhere inside. */
    UPROPERTY(EditAnywhere, Category = "Influence")
    bool bFades = false;

    /** How brightly it lights people, zero or higher. One lets others see them at night as if by day. A light that fades keeps full daylight up to half of its radius at two. */
    UPROPERTY(EditAnywhere, Category = "Sight", meta = (ClampMin = "0"))
    float Light = 0.f;

    /** Share of sight lost per meter of it that lies between two people, from 0 to 1. At 0.1 nobody sees through 10 meters. Zero hides nothing. */
    UPROPERTY(EditAnywhere, Category = "Sight", meta = (ClampMin = "0", ClampMax = "1"))
    float Hides = 0.f;

    /** Turn on for a fire. The kinds that fear fire then keep away from somebody who stands in it, as they do from somebody who burns. */
    UPROPERTY(EditAnywhere, Category = "People")
    bool bScaresFireShy = false;

    /** A status that builds up in everybody inside, by the strength where they stand. Choose one with World Exposure on, or leave it empty for none. */
    UPROPERTY(EditAnywhere, Category = "People", meta = (Categories = "Status.Type"))
    FGameplayTag Status;

    /** World seconds for which the status goes on after somebody has left. It has to be longer than the Exposure cadence in Mythic Clock. */
    UPROPERTY(EditAnywhere, Category = "People", meta = (ClampMin = "0", Units = "s"))
    float StatusSeconds = 0.f;

    /** Tags that a player has while inside, such as Status.Warm. Other rules read them, for example to stop the cold from hurting. */
    UPROPERTY(EditAnywhere, Category = "Players")
    FGameplayTagContainer Grants;

    /** An effect that a player has while inside. Its own duration is ignored. Validate Assets names what cannot be held this way. Leave it empty for none. */
    UPROPERTY(EditAnywhere, Category = "Players")
    TSoftClassPtr<UMythicEffect> Effect;

    /** The most strength that counts for the effect, from 1. Raise it to reward standing among more fires, or among more friends. */
    UPROPERTY(EditAnywhere, Category = "Players", meta = (ClampMin = "1"))
    int32 MostStacks = 1;

    /** What the effect gets for each point of strength, in the unit of the stat it changes. Its modifiers read it as SetByCaller.Generic. Zero suits an effect with numbers of its own. */
    UPROPERTY(EditAnywhere, Category = "Players")
    float AmountPerStack = 0.f;

    bool TouchesPlayers() const { return !Grants.IsEmpty() || !Effect.IsNull(); }
};

/** Every influence in the world at one moment. Nothing changes it, so any thread can read it. */
class MYTHIC_API FMythicInfluenceField {
public:
    struct FArea {
        uint64 Id = 0;
        FVector Place = FVector::ZeroVector;
        float Radius = 0.f;
        float Strength = 0.f;
    };

    /** All influences with one tag. */
    class FLayer {
    public:
        FLayer(const FMythicInfluenceRule& Rule, TArray<FArea> InAreas);

        float Total(const FVector& Place, uint64 Except) const;
        float TotalOnMap(const FVector& Place) const;
        float Strongest(const FVector& Place) const;
        /** Strength times the meters of it that lie between two points. */
        double MeasureBetween(const FVector& From, const FVector& To) const;
        /** Strength of one area at this distance from its middle. */
        float ReadAt(const FArea& Area, double Distance) const;

        bool bFades = false;
        float Light = 0.f;
        float Hides = 0.f;
        bool bScaresFireShy = false;
        TArray<FArea> Areas;

    private:
        FIntPoint FindSector(const FVector& Place) const;
        void VisitAround(const FVector& Place, bool bOnMap, TFunctionRef<void(const FArea&, float)> Visit) const;

        double SectorWidth = 0.;
        /** An area is listed in every sector that it touches. */
        TMultiMap<FIntPoint, int32> Sectors;
    };

    /** Strength of every area that reaches this place. Except leaves one of them out. */
    float Total(FGameplayTag Tag, const FVector& Place, uint64 Except = 0) const;
    /** The same for a place on the map, whose height is unknown. */
    float TotalOnMap(FGameplayTag Tag, const FVector& Place) const;
    /** How bright fires and lamps make this place, from 0 to 1. */
    float FindLight(const FVector& Place) const;
    /** Share of sight that smoke and the like leave between two points, from 0 to 1. */
    float FindClarity(const FVector& From, const FVector& To) const;
    /** True where the kinds that fear fire do not want to go. */
    bool ScaresFireShy(const FVector& Place) const;
    const FLayer* Find(FGameplayTag Tag) const;

    TMap<FGameplayTag, TSharedRef<const FLayer>> Layers;
};
