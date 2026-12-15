#pragma once

#include "CoreMinimal.h"

#if WITH_GAMEPLAY_DEBUGGER
#include "Mass/EntityHandle.h"
#include "World/Entity/MythicEntityId.h"
#include "World/LivingWorld/LivingWorldTypes.h"

class AActor;
class UPrimitiveComponent;
class APlayerController;
struct FMassEntityManager;
struct FTransformFragment;
class UMythicLivingWorldSubsystem;
class UMythicTerritoryGrid;
struct FMythicIdentityFragment;
struct FMythicSignificanceFragment;
enum class EMythicBodyAdmissionBlocker : uint8;

struct FMythicDebugTierHistory {
    static constexpr int32 Capacity = 8;
    struct FSample {
        double WorldTime;
        double DistanceCm;
        float Score;
        EMythicSignificanceTier Tier;
        bool bMassPosition;
    };
    FMythicEntityId Subject;
    TArray<FSample, TInlineAllocator<Capacity>> Samples;

    void Observe(const FMythicEntityId& Id, const FMythicSignificanceFragment* Status,
        double WorldTime, double DistanceCm, bool bMassPosition);
};

enum class EMythicInspectionTopic : uint8 {
    Identity,
    Spawn,
    Decisions,
    Attributes,
    Abilities,
    Effects,
    Inventory,
    Body,
    Law,
    Components,
    Count
};

struct FMythicDebugEntity {
    FMythicEntityId Id;
    FMassEntityHandle Mass;
    TWeakObjectPtr<AActor> Actor;
    TWeakObjectPtr<UPrimitiveComponent> HitComponent;
    int32 HitItem = INDEX_NONE;

    bool IsSet() const { return Id.IsValid() || Actor.IsValid(); }
};

struct FMythicDebugPickMarker {
    FVector Position;
    FMythicDebugEntity Entity;
    FString RecordLabel;
    FString RecordDetail;
    TArray<FVector, TInlineAllocator<5>> Path;
};

struct FMythicWorldMarkerFilter {
    enum class EKind : uint8 { All, Humanoid, Creature, Count };
    enum class EBody : uint8 { Any, Active, NoActiveBody, Count };

    EKind Kind = EKind::All;
    EBody Body = EBody::Any;
    int32 DensityIndex = 0;
    FName Role;
    int32 Species = INDEX_NONE;
    FMythicFactionId Faction;

    bool Matches(bool bCreature, EMythicSignificanceTier CandidateTier, double DistanceSquared, bool bActiveBody) const;
    bool MatchesDistance(double DistanceSquared) const;
    bool MatchesDistanceSpan(double NearestSquared, double FarthestSquared) const;
    bool MatchesPath(const FVector& Observer, TConstArrayView<FVector> Points) const;
    bool MatchesKind(bool bCreature) const;
    bool MatchesTier(EMythicSignificanceTier CandidateTier) const;
    bool MatchesBody(bool bActiveBody) const;
    bool MatchesProfile(FName CandidateRole, int32 CandidateSpecies, FMythicFactionId CandidateFaction) const;
    double GetRange(double WholeWorldRadius) const;
    FString GetRangeLabel() const;
    FString DescribeEntityFilters(const FString& ProfileName, const FString& FactionName) const;
    void CycleKind();
    void CycleDensity();
    void CycleRange();
    void CycleTier();
    void CycleBody();
    void ClearPredicates();
    void ToggleDistanceBand() { bOuterBand = !bOuterBand; }
    int32 GetBudget() const;
    const TCHAR* GetKindName() const;
    const TCHAR* GetTierName() const;
    const TCHAR* GetBodyName() const;

private:
    int32 RangeIndex = 0;
    int32 TierIndex = INDEX_NONE;
    bool bOuterBand = false;
};

namespace MythicLivingWorldInspection {
    FBox2D PlaceWorldLabel(const FVector2D& Anchor, const FVector2D& Size, const FBox2D& View,
        TConstArrayView<FBox2D> Occupied);
    FVector GetSimulatedPosition(const FMythicIdentityFragment& Identity, const UMythicTerritoryGrid& Grid,
        const FTransformFragment* Agent = nullptr, bool* bExact = nullptr);
    const TCHAR* TopicName(EMythicInspectionTopic Topic);
    const TCHAR* AdmissionName(uint8 Stage);
    const TCHAR* BodyBlockerName(EMythicBodyAdmissionBlocker Blocker);
    FMythicDebugEntity FromActor(AActor* Actor, const FMassEntityManager& Mass);
    FMythicDebugEntity Resolve(const FMythicDebugEntity& Target, const FMassEntityManager& Mass, const UMythicLivingWorldSubsystem& LW);
    int32 FindAimedMarker(const FVector& Origin, const FVector& Forward, TConstArrayView<FMythicDebugPickMarker> Markers,
        double MaxDepth);
    void FindOverlappingEntities(const FMythicDebugPickMarker& Selected, TConstArrayView<FMythicDebugPickMarker> Markers,
        TArray<FMythicDebugEntity>& Results);
    TArray<FMythicDebugEntity> FindNearby(const FVector& Origin, const FMythicWorldMarkerFilter& Filter,
        FMassEntityManager& Mass, const UMythicLivingWorldSubsystem& LW);
    FString Describe(const FMythicDebugEntity& Target, const FMassEntityManager& Mass, const UMythicLivingWorldSubsystem& LW);
    FString ReadTopic(EMythicInspectionTopic Topic, const FMythicDebugEntity& Target,
        const FMassEntityManager& Mass, const UMythicLivingWorldSubsystem& LW);
    constexpr int32 PanelTextBudget = 4096;
    FString TextBlock(const FString& Text, int32& BlockIndex, int32& BlockCount, int32 MaxCharacters = PanelTextBudget);
    void WrapPanelText(const FString& Text, float Width, TFunctionRef<float(TCHAR)> GlyphWidth, TArray<FString>& Rows);
    struct FPanelLayout {
        float Padding = 0.f;
        float SectionGap = 0.f;
        float BodyTop = 0.f;
        float FooterHeight = 0.f;
        int32 BodyRows = 0;
    };
    FPanelLayout LayoutPanel(float Height, float LineHeight, int32 TitleRows);
}
#endif
