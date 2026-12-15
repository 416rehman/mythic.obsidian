#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "GameplayTagContainer.h"
#include "MythicIdentitySettings.generated.h"

class UMythicTitleRegistry;

USTRUCT()
struct MYTHIC_API FMythicNameCulture {
    GENERATED_BODY()

    /** Culture label for the editor. Renaming it keeps existing names. Reordering cultures changes generated NPC names. */
    UPROPERTY(EditAnywhere, Category = "Names")
    FName Label;

    /** Opening syllables for this culture, at least one. Repeating a syllable makes it more common in generated names. */
    UPROPERTY(EditAnywhere, Category = "Names")
    TArray<FString> Starts;

    /** Endings for this culture and middle syllables for the previous culture, at least one. Repeating an ending makes it more common. */
    UPROPERTY(EditAnywhere, Category = "Names")
    TArray<FString> Ends;
};

USTRUCT()
struct MYTHIC_API FMythicArrivalBand {
    GENERATED_BODY()

    /** Minimum horizontal distance in cm, above zero. Raise it to separate the player from the anchor. */
    UPROPERTY(EditAnywhere, Category = "Placement", meta = (ClampMin = "1", Units = "cm"))
    float Minimum = 0.f;

    /** Maximum horizontal distance in cm, above Minimum. Raise it to allow a longer walk back. */
    UPROPERTY(EditAnywhere, Category = "Placement", meta = (ClampMin = "1", Units = "cm"))
    float Maximum = 0.f;

    bool IsValid() const { return Minimum > 0.f && Maximum > Minimum && FMath::IsFinite(Maximum); }
};

USTRUCT()
struct MYTHIC_API FMythicPlayerPlacementPolicy {
    GENERATED_BODY()

    /** Distance from a living party member on a first visit. A shorter band brings friends together sooner. */
    UPROPERTY(EditAnywhere, Category = "Placement")
    FMythicArrivalBand Join;

    /** Distance from the death location. Raising the minimum takes the player farther from the fight and their gold. */
    UPROPERTY(EditAnywhere, Category = "Placement")
    FMythicArrivalBand Rise;

    /** Samples per search, 1 to 64. More samples improve the choice at the cost of extra navigation and visibility queries. */
    UPROPERTY(EditAnywhere, Category = "Placement", meta = (ClampMin = "1", ClampMax = "64"))
    int32 Samples = 0;

    /** Radius in cm around a hostile who has acquired the player or a party member. Increase to leave more space around a fight. */
    UPROPERTY(EditAnywhere, Category = "Placement", meta = (ClampMin = "1", Units = "cm"))
    float ThreatRadius = 0.f;

    /** Maximum offset in cm to a road or trail. Larger values draw arrivals from farther away onto paths. */
    UPROPERTY(EditAnywhere, Category = "Placement", meta = (ClampMin = "1", Units = "cm"))
    float RouteRadius = 0.f;

    /** ZoneGraph tags that count as walkable roads or trails. Missing lanes give no route bonus. */
    UPROPERTY(EditAnywhere, Category = "Placement")
    TArray<FName> RouteTags;

    /** Points lost per danger tier above Safe. Increase to prefer a safer part of the region. */
    UPROPERTY(EditAnywhere, Category = "Safety", meta = (ClampMin = "0"))
    float Danger = 0.f;

    /** Maximum points lost near a hidden threat. Raise to prefer more distance. A hostile with a clear view always rules a site out. */
    UPROPERTY(EditAnywhere, Category = "Safety", meta = (ClampMin = "0"))
    float Awareness = 0.f;

    /** Points lost on hostile land. Raise to favor neutral or friendly territory. */
    UPROPERTY(EditAnywhere, Category = "Safety", meta = (ClampMin = "0"))
    float HostileLand = 0.f;

    /** Points gained for solid cover toward the anchor. Raise to favor arrivals behind terrain or buildings. */
    UPROPERTY(EditAnywhere, Category = "Safety", meta = (ClampMin = "0"))
    float Cover = 0.f;

    /** Points gained for a nearby travel lane. Raise to favor access to a road over open ground. */
    UPROPERTY(EditAnywhere, Category = "Safety", meta = (ClampMin = "0"))
    float Route = 0.f;

    /** Points gained inside a friendly settlement. Raise to favor shelter. A safe party camp has first priority. */
    UPROPERTY(EditAnywhere, Category = "Safety", meta = (ClampMin = "0"))
    float Refuge = 0.f;

    /** Maximum points for proximity to a living ally. Raise to shorten the walk back to the party. */
    UPROPERTY(EditAnywhere, Category = "Safety", meta = (ClampMin = "0"))
    float Party = 0.f;

    bool IsValid() const;
};

UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Mythic Identity"))
class MYTHIC_API UMythicIdentitySettings : public UDeveloperSettings {
    GENERATED_BODY()

public:
    static const UMythicIdentitySettings &Get() { return *GetDefault<UMythicIdentitySettings>(); }

    /** Kind of players and NPCs created by role. Select one registered kind to change how all such arrivals are judged by other NPCs. */
    UPROPERTY(Config, EditAnywhere, Category = "Registry", meta = (Categories = "Npc.Kind"))
    FGameplayTag RoleKind;

    /** Attempts per new permanent id, at least one. Raise to retry more collisions or lower to reject a failed allocation sooner. Existing ids are never reused. */
    UPROPERTY(Config, EditAnywhere, Category = "Registry", meta = (ClampMin = "1"))
    int32 MaxGuidAllocationAttempts;

    /** At least one ordered culture. More rows vary generated names across factions. Removing or reordering rows changes names reconstructed from seeds. */
    UPROPERTY(Config, EditAnywhere, Category = "Names", meta = (TitleProperty = "Label"))
    TArray<FMythicNameCulture> NameCultures;

    /** Successful middle syllable rolls, from zero to the roll count. Raise for more three-part names or lower for shorter names. */
    UPROPERTY(Config, EditAnywhere, Category = "Names", meta = (ClampMin = "0"))
    int32 MiddleSyllableHits;

    /** Possible middle syllable rolls per name, at least one. Raise for fewer three-part names or lower for more at the same hit count. */
    UPROPERTY(Config, EditAnywhere, Category = "Names", meta = (ClampMin = "1"))
    int32 MiddleSyllableRolls;

    /** Middle syllable length limit in characters, at least one. Raise for longer generated names or lower for shorter ones. */
    UPROPERTY(Config, EditAnywhere, Category = "Names", meta = (ClampMin = "1"))
    int32 MiddleSyllableLength;

    /** Cumulative counts per age group, youngest first. Raise a boundary for more civilians in that group or lower it to favour the next. The last count is the roll range. */
    UPROPERTY(Config, EditAnywhere, Category = "Generation", meta = (ClampMin = "0"))
    TArray<int32> CivilianAgeBounds;

    /** Cumulative counts per age group for noncivilian roles. A zero first boundary excludes children. Raise another boundary to favour that age over the next. */
    UPROPERTY(Config, EditAnywhere, Category = "Generation", meta = (ClampMin = "0"))
    TArray<int32> ServiceAgeBounds;

    /** Appearance variants available per generated identity, one to 256. Raise for more variety or lower to restrict generated NPCs to fewer authored looks. */
    UPROPERTY(Config, EditAnywhere, Category = "Generation", meta = (ClampMin = "1", ClampMax = "256"))
    int32 VisualArchetypeCount;

    /** Scatter radius around a population cell in cm, zero or more. Raise to spread NPCs out or lower to keep them near the anchor. */
    UPROPERTY(Config, EditAnywhere, Category = "Placement", meta = (Units = "cm", ClampMin = "0"))
    float SpawnScatterRadius;

    /** Scatter radius around a local spawn in cm, zero or more. Raise to search a wider area or lower for tighter groups. */
    UPROPERTY(Config, EditAnywhere, Category = "Placement", meta = (Units = "cm", ClampMin = "0"))
    float LocalScatterRadius;

    /** Upper scatter bound in cells, zero or more. Raise to allow wider searches or lower to keep NPCs in the intended district. */
    UPROPERTY(Config, EditAnywhere, Category = "Placement", meta = (ClampMin = "0"))
    float MaxScatterCells;

    /** Candidates per placement, from one to 32. Raise to find space in crowded cells or lower to spend less time on navigation. */
    UPROPERTY(Config, EditAnywhere, Category = "Placement", meta = (ClampMin = "1", ClampMax = "32"))
    int32 SpawnRetryBudget;

    /** Seconds before the server retries a failed placement, from 0.1 to 30. Raise for less repeated work or lower for quicker admission. */
    UPROPERTY(Config, EditAnywhere, Category = "Placement", meta = (Units = "s", ClampMin = "0.1", ClampMax = "30"))
    float SpawnDeferCooldownSeconds;

    /** Positive search half extents in cm. Raise X and Y to accept more distant navigation or Z to reach higher terrain from a cell. Lower to stay near the anchor. */
    UPROPERTY(Config, EditAnywhere, Category = "Placement", meta = (Units = "cm"))
    FVector NavProjectionExtent;

    /** Require a navigable route between the anchor and each local scatter point. Disable to accept disconnected navigation islands. */
    UPROPERTY(Config, EditAnywhere, Category = "Placement")
    bool bRequireReachability;

    /** Capsule radius in cm before the NPC class supplies its own, above zero. Raise to require more free space or lower for narrower gaps. */
    UPROPERTY(Config, EditAnywhere, Category = "Placement", meta = (Units = "cm", ClampMin = "0"))
    float PlacementCapsuleRadius;

    /** Capsule half height in cm before the NPC class supplies its own, at least the radius. Raise for taller bodies or lower for tighter spaces. */
    UPROPERTY(Config, EditAnywhere, Category = "Placement", meta = (Units = "cm", ClampMin = "0"))
    float PlacementCapsuleHalfHeight;

    /** Vertical search half extent above zero in cm after resolving a floor. Raise to allow more vertical error or lower to avoid jumping floors. */
    UPROPERTY(Config, EditAnywhere, Category = "Placement", meta = (Units = "cm", ClampMin = "0"))
    float GroundNavExtentZ;

    /** Horizontal search half extent above zero in cm for a pen. Raise for uneven navigation or lower to stay closer to the pen anchor. */
    UPROPERTY(Config, EditAnywhere, Category = "Placement", meta = (Units = "cm", ClampMin = "0"))
    float LivestockNavExtent;

    /** Maximum horizontal error for fixed spawn points, above zero in cm. Raise to accept wider projections or lower to stay closer to the specified point. */
    UPROPERTY(Config, EditAnywhere, Category = "Placement", meta = (Units = "cm", ClampMin = "0"))
    float FixedAnchorHorizontalTolerance;

    /** Search half width above zero in cm for each horizontal axis. Raise to find more navigation or lower to stay closer. The diagonal must fit inside the fixed anchor tolerance. */
    UPROPERTY(Config, EditAnywhere, Category = "Placement", meta = (Units = "cm", ClampMin = "0"))
    float FixedAnchorNavExtent;

    /** Horizontal search half width above zero in cm when confirming a prepared body. Raise to tolerate more navigation drift or lower for stricter alignment. */
    UPROPERTY(Config, EditAnywhere, Category = "Placement", meta = (Units = "cm", ClampMin = "0"))
    float PreparedNavExtent;

    /** Maximum drift above zero in cm from a prepared foot position. Raise to accept more movement of navigation or lower to revalidate smaller changes. */
    UPROPERTY(Config, EditAnywhere, Category = "Placement", meta = (Units = "cm", ClampMin = "0"))
    float PreparedNavTolerance;

    /** Space around each player in cm, zero or more. Raise to prevent nearby NPC placement or lower to allow closer arrivals. */
    UPROPERTY(Config, EditAnywhere, Category = "Placement", meta = (Units = "cm", ClampMin = "0"))
    float MinimumPlayerClearance;

    /** Additional camera angle in degrees, zero or more. Raise to protect the edge of the view or lower to admit more concealed NPCs. */
    UPROPERTY(Config, EditAnywhere, Category = "Placement", meta = (Units = "deg", ClampMin = "0"))
    float ViewMarginDegrees;

    /** Ground gap in cm, zero or more. Raise to avoid floor overlaps or lower to place NPCs and deployed objects closer to surfaces. */
    UPROPERTY(Config, EditAnywhere, Category = "Placement", meta = (Units = "cm", ClampMin = "0"))
    float GroundClearance;

    /** Vertical roof probe in cm above the NPC, above zero. Raise to exclude higher roofs or lower to allow more overhead structures. */
    UPROPERTY(Config, EditAnywhere, Category = "Placement", meta = (Units = "cm", ClampMin = "0"))
    float OutdoorHeadroom;

    /** Collision profile used to detect water. Select the project water profile to block NPCs that cannot swim. */
    UPROPERTY(Config, EditAnywhere, Category = "Placement")
    FName WaterCollisionProfile;

    /** Server search limits and scores used for both a party arrival and a rise after death. */
    UPROPERTY(Config, EditAnywhere, Category = "Player Arrival")
    FMythicPlayerPlacementPolicy PlayerPlacement;

    /** Radius in cm of the streamed region around a joining player, above zero. Raise to wait for a wider area before testing the floor. */
    UPROPERTY(Config, EditAnywhere, Category = "Player Arrival", meta = (Units = "cm", ClampMin = "0"))
    float ArrivalStreamingRadius;

    /** Maximum floor search below the spawn in cm, above zero. Raise for elevated starts or lower to avoid deep drops. */
    UPROPERTY(Config, EditAnywhere, Category = "Player Arrival", meta = (Units = "cm", ClampMin = "0"))
    float ArrivalSearchDepth;

    /** Height in cm above the arrival capsule where a floor sweep starts, above zero. Raise to handle steeper terrain or lower to avoid low ceilings. */
    UPROPERTY(Config, EditAnywhere, Category = "Player Arrival", meta = (Units = "cm", ClampMin = "0"))
    float ArrivalSweepHeight;

    /** Maximum server and local floor disagreement in cm, above zero. Lower for stricter agreement or raise to allow collision quantization. */
    UPROPERTY(Config, EditAnywhere, Category = "Player Arrival", meta = (Units = "cm", ClampMin = "0"))
    float ArrivalFloorTolerance;

    /** Ground probes per obstructed player per retry, from 1 to 255. Raise to cover the nearby search faster or lower to spread collision work. */
    UPROPERTY(Config, EditAnywhere, Category = "Player Arrival", meta = (ClampMin = "1"))
    uint8 ArrivalProbeBudget;

    /** Real seconds between alternative searches and proof retries, above zero. Raise to reduce collision and connection work or lower to resolve obstructions sooner. */
    UPROPERTY(Config, EditAnywhere, Category = "Player Arrival", meta = (Units = "s", ClampMin = "0"))
    double ArrivalRetrySeconds;

    /** Real seconds before each slow arrival report, above zero. Raise to reduce logging or lower to surface stalled streaming or floor checks sooner. */
    UPROPERTY(Config, EditAnywhere, Category = "Player Arrival", meta = (Units = "s", ClampMin = "0"))
    double ArrivalWarningSeconds;

    /** Default title display registry mapping Title.* tags to localized nameplate strings in UMythicTitleRegistry. Preloaded at startup; unset displays the tag leaf text. */
    UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Titles")
    TSoftObjectPtr<UMythicTitleRegistry> DefaultTitleRegistry;

    void GetStartupAssetPaths(TArray<FSoftObjectPath> &OutPaths) const;

#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(FDataValidationContext &Context) const override;
#endif

    bool HasValidPlacement() const;
    bool HasValidGeneration() const;
};
