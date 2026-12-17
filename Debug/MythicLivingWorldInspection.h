#pragma once

#include "CoreMinimal.h"

#if WITH_GAMEPLAY_DEBUGGER
#include "GameplayTagContainer.h"
#include "Mass/EntityHandle.h"
#include "World/Entity/MythicEntityId.h"
#include "World/LivingWorld/LivingWorldTypes.h"

class AActor;
class UPrimitiveComponent;
class APlayerController;
struct FMassEntityQuery;
struct FMassExecutionContext;
struct FMassEntityManager;
class UMythicFactionDatabase;
struct FMythicIdentityFragment;
struct FMythicNpcAgentFragment;
struct FMythicNpcFightFragment;
struct FMythicScheduleFragment;
class UMythicLivingWorldSubsystem;
struct FMythicSignificanceFragment;

struct FMythicDebugTierHistory {
    static constexpr int32 Capacity = 8;
    struct FSample {
        double WorldTime;
        double DistanceCm;
        float Score;
        EMythicSignificanceTier Tier;
        bool bApproximate;
    };
    FMythicEntityId Subject;
    TArray<FSample, TInlineAllocator<Capacity>> Samples;

    void Observe(const FMythicEntityId& Id, const FMythicSignificanceFragment* Status,
        double WorldTime, double DistanceCm, bool bApproximate);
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
struct FMythicDebugProfile {
    FGameplayTag Kind;
    FGameplayTag Role;
    FMythicFactionId Faction;
    FGameplayTag Intent;
    FGameplayTag Assignment;

    const FGameplayTagContainer& Traits() const;
    static FMythicDebugProfile Read(const FMythicIdentityFragment& Identity, const FMythicNpcFightFragment* Fight,
        const FMythicScheduleFragment* Schedule, const FMythicNpcAgentFragment* Agent);
    FString Describe() const;
};

struct FMythicInspectionRows {
    static void Configure(FMassEntityQuery& Query);
    explicit FMythicInspectionRows(FMassExecutionContext& Chunk);
    FMythicDebugProfile Profile(int32 Index) const;

    TConstArrayView<FMythicIdentityFragment> Identities;
    TConstArrayView<FMythicScheduleFragment> Schedules;
    TConstArrayView<FMythicNpcAgentFragment> Agents;
    TConstArrayView<FMythicNpcFightFragment> Fights;
};

struct FMythicWorldMarkerFilter {
    enum class EBody : uint8 { Any, Active, NoActiveBody, Count };

    FGameplayTag Kind;
    FGameplayTag Role;
    FGameplayTag Trait;
    FGameplayTag Intent;
    FGameplayTagQuery Query;
    EBody Body = EBody::Any;
    int32 DensityIndex = 0;
    FMythicFactionId Faction;

    bool Matches(const FMythicDebugProfile& Profile, EMythicSignificanceTier Tier, bool bActiveBody,
        const UMythicFactionDatabase* Factions = nullptr) const;
    bool MatchesDistance(double DistanceSquared) const;
    bool MatchesDistanceSpan(double NearestSquared, double FarthestSquared) const;
    bool MatchesPath(const FVector& Observer, TConstArrayView<FVector> Points) const;
    double GetRange(double WholeWorldRadius) const;
    FString GetRangeLabel() const;
    FString DescribeEntityFilters(const FString& FactionName) const;
    void CycleKind();
    void CycleRole();
    void CycleTrait();
    void CycleIntent();
    void CycleDensity();
    void CycleRange();
    void CycleTier();
    void CycleBody();
    void ClearPredicates();
    void ToggleDistanceBand() { bOuterBand = !bOuterBand; }
    int32 GetBudget() const;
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
    const TCHAR* TopicName(EMythicInspectionTopic Topic);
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
