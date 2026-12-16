#pragma once

#include "CoreMinimal.h"

#if WITH_GAMEPLAY_DEBUGGER

#include "GameplayDebuggerCategory.h"
#include "MythicDebugPopulation.h"
#include "MythicLivingWorldInspection.h"

class AMythicCorpse;
class FMythicLivingWorldDecisionHistory;

class FGameplayDebuggerCategory_MythicLivingWorld : public FGameplayDebuggerCategory {
public:
    FGameplayDebuggerCategory_MythicLivingWorld();

    virtual void CollectData(APlayerController *OwnerPC, AActor *DebugActor) override;
    virtual void DrawData(APlayerController *OwnerPC, FGameplayDebuggerCanvasContext &CanvasContext) override;
    virtual void OnGameplayDebuggerDeactivated() override;

    static TSharedRef<FGameplayDebuggerCategory> MakeInstance();

private:
    struct FRepData {
        FString Title;
        FString Summary;
        FGuid CorpseIncident;
        bool bLocalInput = false;
        bool bLocalPopulation = false;
        bool bExpanded = false;
        bool bShowHelp = false;
        uint32 ViewRevision = 0;
        int32 Block = 0;
        int32 BlockCount = 1;
        void Serialize(FArchive &Ar);
    };
    FRepData DataPack;
    struct FWorldLabel {
        FVector3f Position;
        FColor Color;
        FString Text;
        uint8 bDrawMarker = 0;
    };
    struct FWorldLabels {
        TArray<FWorldLabel> Entries;
        void Serialize(FArchive& Ar);
    } WorldLabels;
    struct FMeasuredLabel {
        FString Text;
        float Width = 0.f;
    };
    TArray<FMeasuredLabel> MeasuredLabels;
    TWeakObjectPtr<UFont> LabelFont;
    float LabelLineHeight = 0.f;

    enum EDetailPane : uint8 {
        FactionsPane, DiplomacyPane, SchemesPane, SocialPane, SettlementsPane, PartyPane, EventsPane,
        EnvironmentPane, CognitionPane, HistoryPane, WorldStatePane, ChroniclePane, PopulationPane, OverviewPane, PaneCount
    };

    bool bShowEntities = false;
    bool bShowTerritory = false;
    bool bShowSettlements = false;
    bool bShowEvents = false;
    bool bShowCrime = false;
    bool bShowThreats = false;
    bool bShowPressure = false;
    bool bShowHomes = false;
    bool bShowRelationships = false;
    bool bShowHelp = false;
    bool bSoloCategory = false;
    bool bInspectorAutoSolo = false;
    bool bShowEntityLabels = true;
    bool bShowInspector = false;
    bool bRefreshNearby = false;
    bool bReticleMatches = false;
    bool bMatchFocusedProfile = false;
    bool bMatchFocusedFaction = false;
    uint8 ActiveDetail = OverviewPane;
    uint8 EventFilter = 0;
    uint8 CrimeFilter = 0;
    uint8 ThreatFilter = 0;
    int32 PageIndex = 0;
    uint32 PanelRevision = 0;
    int32 PreviousBlockHandler = INDEX_NONE;
    int32 NextBlockHandler = INDEX_NONE;
    int32 LocalPage = 0;
    int32 LocalPageCount = 1;
    int32 DrawnBlock = 0;
    uint32 DrawnViewRevision = 0;
    float CachedWidth = -1.f;
    float CachedLineHeight = 0.f;
    TWeakObjectPtr<UFont> CachedFont;
    TMap<TCHAR, float> GlyphAdvances;
    FString CachedText;
    FString CachedTitle;
    TArray<FString> TitleRows;
    TArray<FString> WrappedRows;
    int32 NearbyIndex = INDEX_NONE;
    EMythicInspectionTopic InspectionTopic = EMythicInspectionTopic::Identity;
    FMythicWorldMarkerFilter MarkerFilter;
    FMythicPopulationPage MarkerPage;
    FString FilterFactionName;
    FMythicDebugEntity LastTarget;
    FMythicDebugEntity Pinned;
    FMythicDebugTierHistory TierHistory;
    TSharedPtr<FMythicLivingWorldDecisionHistory> DecisionHistory;
    TArray<FMythicDebugEntity> Nearby;
    TArray<FMythicDebugPickMarker> PickMarkers;
    TOptional<FMythicDebugPickMarker> PinnedRecord;
    int32 InspectViewInput = INDEX_NONE;
    int32 WatchViewInput = INDEX_NONE;
    TSet<FName> OtherCategoriesToRestore;
    TOptional<FVector> LastBodyLocation;
    FGuid ObservedCorpse;
    TWeakObjectPtr<AMythicCorpse> LocalCorpse;

    void OnToggleEntities() { bShowEntities = !bShowEntities; }
    void OnToggleLabels() { bShowEntityLabels = !bShowEntityLabels; }
    void OnToggleTerritory() { bShowTerritory = !bShowTerritory; }
    void OnToggleSettlements() { bShowSettlements = !bShowSettlements; }
    void OnToggleEvents() { bShowEvents = !bShowEvents; }
    void OnToggleCrime() { bShowCrime = !bShowCrime; }
    void OnToggleThreats() { bShowThreats = !bShowThreats; }
    void OnTogglePressure() { bShowPressure = !bShowPressure; }
    void OnToggleHomes() { bShowHomes = !bShowHomes; }
    void OnToggleRelationships() { bShowRelationships = !bShowRelationships; }
    void OnToggleHelp() { bShowHelp = !bShowHelp; ResetPanelPage(); }
    void OnManualSolo() { bInspectorAutoSolo = false; OnToggleSoloCategory(); }
    void OnToggleSoloCategory();
    void SetInspectorVisible(bool bVisible);
    void OnToggleInspector();
    void OnWatchSubject();
    void SendReticleInput(int32 Handler);
    void OnWatchView();
    void OnInspectView();
    void OnReturnToWorld();
    void OnTogglePin();
    void OnRefreshNearby() { bRefreshNearby = true; SetInspectorVisible(true); ResetPanelPage(); }
    void OnPreviousNearby();
    void OnNextNearby();
    void OnPreviousPage() { ChangeLocalPage(-1); }
    void OnNextPage() { ChangeLocalPage(1); }
    void OnPreviousBlock() { PageIndex = FMath::Max(0, PageIndex - 1); }
    void OnNextBlock() { PageIndex = FMath::Min(PageIndex + 1, DataPack.BlockCount - 1); }
    void ChangeLocalPage(int32 Delta);
    void ResetPanelPage() { PageIndex = 0; ++PanelRevision; }
    void SetPanelText(const FString& Title, const FString& Text);
    void OnPreviousTopic() { ChangeTopic(-1); }
    void OnNextTopic() { ChangeTopic(1); }
    void OnCycleKind();
    void OnCycleRole();
    void OnCycleTrait();
    void OnCycleIntent();
    void OnToggleProjectQuery();
    void FiltersChanged();
    void OnClearEntityFilters();
    void OnCycleTier();
    void OnCycleBody();
    void OnMatchProfile() { bMatchFocusedProfile = true; }
    void OnMatchFaction() { bMatchFocusedFaction = true; }
    void OnCycleRange();
    void OnToggleDistanceBand();
    void OnCycleDensity();
    void OnNextMarkerPage() { MarkerPage.Advance(true); bShowEntities = true; }
    void OnPreviousMarkerPage() { MarkerPage.Advance(false); bShowEntities = true; }
    void OnCycleEventFilter();
    void OnCycleCrimeFilter();
    void OnCycleThreatFilter();

    void ChangeTopic(int32 Delta);
    void ChangeNearby(int32 Delta);
    void InvalidateNearbyResults();
    void UpdateDecisionWatch(UWorld& World);
    void ObserveTier(const FMythicDebugEntity& Target, const APlayerController& Observer,
        const FMassEntityManager& Mass, const UMythicLivingWorldSubsystem& LW, FString* DistanceLabel = nullptr);
    void UpdateFocusFilters(const FMassEntityManager& Mass, const UMythicLivingWorldSubsystem& LW);
    void AddWorldLabel(const FVector& Position, const FColor& Color, FString Text, bool bDrawMarker = false);
    void AddWorldShape(const FVector& LabelAnchor, FGameplayDebuggerShape Shape);
    void DrawWorldLabels(FGameplayDebuggerCanvasContext& Context, const FBox2D& Panel);
    bool IsWithinMarkerRange(const FVector& A, const FVector& B) const;
    FString ControlsSummary() const;
    void CollectInspector(APlayerController& OwnerPC, FMassEntityManager& Mass, const UMythicLivingWorldSubsystem& LW);
};

#endif
