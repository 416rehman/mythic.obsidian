#pragma once

#include "CoreMinimal.h"
#include "World/Entity/MythicEntityId.h"
#include "SocialGraph.generated.h"

UENUM(BlueprintType)
enum class EMythicSocialRelation : uint8 {
    Friend UMETA(DisplayName = "Friend"),

    Family UMETA(DisplayName = "Family"),

    Rival UMETA(DisplayName = "Rival"),

    Debt UMETA(DisplayName = "Debt"),

    Associate UMETA(DisplayName = "Associate"),

    Subordinate UMETA(DisplayName = "Subordinate"),

    COUNT UMETA(Hidden)
};

/** What one person is to another, as the first one sees it. */
struct FMythicSocialEdge {
    FMythicEntityId Target;
    double LastInteractionTime = 0.0;
    float Strength = 0.0f;
    EMythicSocialRelation Relation = EMythicSocialRelation::Friend;
    /** True for a tie that never fades, such as kinship. */
    bool bLasting = false;
};

struct FMythicSocialStrengths {
    float Get(EMythicSocialRelation Relation) const {
        return Relation < EMythicSocialRelation::COUNT ? Peak[static_cast<uint8>(Relation)] : 0.f;
    }

    bool Has(EMythicSocialRelation Relation) const {
        return Relation < EMythicSocialRelation::COUNT && (Present & (1u << static_cast<uint8>(Relation))) != 0;
    }

private:
    friend class UMythicSocialGraph;
    float Peak[static_cast<uint8>(EMythicSocialRelation::COUNT)] = {};
    static_assert(static_cast<uint8>(EMythicSocialRelation::COUNT) <= sizeof(uint32) * 8);
    uint32 Present = 0;
};

/**
 * Who knows whom. Ties belong to permanent people, so they hold while somebody is far away or the server restarts.
 * Only the game thread changes them. Other threads may read them while it waits.
 */
UCLASS()
class MYTHIC_API UMythicSocialGraph : public UObject {
    GENERATED_BODY()

public:
    static constexpr int32 SaveVersion = 1;

    struct FCheckpoint {
        /** Each person with the number of their ties, which follow one another in Edges. */
        TArray<TPair<FMythicEntityId, int32>> Sources;
        TArray<FMythicSocialEdge> Edges;
    };

    void Initialize(int32 InMaxEdgesPerEntity, float InPruneStrengthThreshold, float InEdgeDecayRate);

    TConstArrayView<FMythicSocialEdge> Outgoing(const FMythicEntityId& Source) const;
    /** Calls Visit for everybody who has a tie to Target, with that tie. */
    void VisitIncoming(const FMythicEntityId& Target,
        TFunctionRef<void(const FMythicEntityId&, const FMythicSocialEdge&)> Visit) const;
    float StrengthAt(const FMythicSocialEdge& Edge, double WorldTime) const { return ApplyDecay(Edge, WorldTime, EdgeDecayRate); }
    FMythicSocialStrengths CaptureStrengths(const FMythicEntityId& Source, double WorldTime) const;

    /** A lasting tie stays lasting. When Source knows as many people as it can, the weakest passing tie makes room. */
    void AddOrStrengthenEdge(const FMythicEntityId& Source, const FMythicEntityId& Target, EMythicSocialRelation Relation,
        float InitStrength, double WorldTime, bool bLasting = false);
    bool RemoveEdge(const FMythicEntityId& Source, const FMythicEntityId& Target);
    /** For somebody who is gone for good, with nobody left to miss them. */
    void RemoveAllEdges(const FMythicEntityId& Person);
    /** For somebody who died. The ties to them stay for a while, and fade from now on. */
    void PartWith(const FMythicEntityId& Person, double WorldTime);

    const FMythicSocialEdge* FindEdge(const FMythicEntityId& Source, const FMythicEntityId& Target) const;
    int32 GetTotalEdgeCount() const;
    int32 GetEntityCount() const;
    void Reset();

    void PruneDue(double WorldTime, const class UMythicKnowledgeSettings& Settings);
    int32 PruneStaleEdges(double WorldTime, int32 MaxEntitiesPerCall);
    static float ApplyDecay(const FMythicSocialEdge& Edge, double WorldTime, float DecayRate);

    bool CaptureCheckpoint(FCheckpoint& Pending) const;
    static void SerializeCheckpoint(FArchive& Ar, FCheckpoint& Pending);
    void InstallCheckpoint(FCheckpoint&& Pending);

private:
    struct FSourceRow {
        FMythicEntityId Source;
        int32 Count = 0;
    };

    struct FIncomingLink {
        int32 Previous = INDEX_NONE;
        int32 Next = INDEX_NONE;
    };

    void RemoveOutgoing(const FMythicEntityId& Person);
    void DetachIncoming(int32 Slot);
    void MoveSlot(int32 From, int32 To);
    void RemoveSlot(int32 Slot);

    // Fixed-width rows let a decision read all neighbours without chasing the reverse links.
    TMap<FMythicEntityId, int32> RowBySource;
    TArray<FSourceRow> Sources;
    TArray<FMythicSocialEdge> Edges;
    TMap<FMythicEntityId, int32> FirstIncoming;
    TArray<FIncomingLink> Incoming;

    int32 EdgeCount = 0;
    double NextPruneTime = 0;
    int32 PruneCursor = 0;
    int32 MaxEdgesPerEntity = 0;
    float PruneStrengthThreshold = 0.0f;
    float EdgeDecayRate = 0.0f;
};
