#pragma once

#include "CoreMinimal.h"
#include "Mass/EntityHandle.h"
#include "World/LivingWorld/LivingWorldTypes.h"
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

struct FMythicSocialEdge {
    FMassEntityHandle TargetEntity;
    EMythicSocialRelation Relation = EMythicSocialRelation::Friend;
    FMythicFactionId TargetFaction;
    float Strength = 0.0f;
    double LastInteractionTime = 0.0;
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

/** The game thread owns every handle and link. Workers receive only captured strengths. */
UCLASS()
class MYTHIC_API UMythicSocialGraph : public UObject {
    GENERATED_BODY()

public:
    void Initialize(int32 InMaxEdgesPerEntity, float InPruneStrengthThreshold, float InEdgeDecayRate);

    TConstArrayView<FMythicSocialEdge> Outgoing(FMassEntityHandle Source) const;
    float StrengthAt(const FMythicSocialEdge &Edge, double WorldTime) const { return ApplyDecay(Edge, WorldTime, EdgeDecayRate); }
    FMythicSocialStrengths CaptureStrengths(FMassEntityHandle Source, double WorldTime) const;

    void AddOrStrengthenEdge(
        FMassEntityHandle Source,
        FMassEntityHandle Target,
        EMythicSocialRelation Relation,
        float InitStrength,
        double WorldTime,
        FMythicFactionId TargetFaction);

    bool RemoveEdge(FMassEntityHandle Source, FMassEntityHandle Target);

    void RemoveAllEdges(FMassEntityHandle Entity, TArray<FMassEntityHandle> &OutSeveredConnections);

    int32 GetEdges(FMassEntityHandle Source, double WorldTime, TArray<FMythicSocialEdge> &OutEdges) const;

    int32 GetEdgesByRelation(
        FMassEntityHandle Source,
        EMythicSocialRelation Relation,
        double WorldTime,
        TArray<FMythicSocialEdge> &OutEdges) const;

    bool HasEdge(FMassEntityHandle Source, FMassEntityHandle Target, double WorldTime, FMythicSocialEdge &OutEdge) const;

    int32 GetTotalEdgeCount() const;

    int32 GetEntityCount() const;

    /** Clears every Mass-handle edge during an in-place world restore before old entity handles are destroyed. */
    void ResetForLivingWorldRestore();

    void PruneDue(double WorldTime, const class UMythicKnowledgeSettings &Settings);
    int32 PruneStaleEdges(double WorldTime, int32 MaxEntitiesPerCall);
    static float ApplyDecay(const FMythicSocialEdge &Edge, double WorldTime, float DecayRate);

private:
    struct FSourceRow {
        FMassEntityHandle Source;
        int32 Count = 0;
    };

    struct FIncomingLink {
        int32 Previous = INDEX_NONE;
        int32 Next = INDEX_NONE;
    };

    int32 CopyEdges(FMassEntityHandle Source, TOptional<EMythicSocialRelation> Relation,
                    double WorldTime, TArray<FMythicSocialEdge> &OutEdges) const;
    void DetachIncoming(int32 Slot);
    void MoveSlot(int32 From, int32 To);
    void RemoveSlot(int32 Slot);

    // Fixed-width rows let a decision read all neighbours without chasing the reverse links.
    TMap<FMassEntityHandle, int32> RowBySource;
    TArray<FSourceRow> Sources;
    TArray<FMythicSocialEdge> Edges;
    TMap<FMassEntityHandle, int32> FirstIncoming;
    TArray<FIncomingLink> Incoming;

    int32 EdgeCount = 0;
    double NextPruneTime = 0;
    int32 PruneCursor = 0;
    int32 MaxEdgesPerEntity = 0;
    float PruneStrengthThreshold = 0.0f;
    float EdgeDecayRate = 0.0f;
};
