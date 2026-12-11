#include "GameplayDebuggerCategory_MythicLivingWorld.h"

#if WITH_GAMEPLAY_DEBUGGER

#include "MythicLivingWorldDecisionHistory.h"

#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "GameplayDebuggerCategoryReplicator.h"
#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/World.h"
#include "Engine/HitResult.h"
#include "Engine/SkeletalMesh.h"
#include "CollisionQueryParams.h"
#include "Engine/GameInstance.h"
#include "EngineUtils.h"
#include "Components/SplineComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"

#include "MassEntitySubsystem.h"
#include "MassExecutionContext.h"

#include "Mass/EntityHandle.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicMassWildlife.h"
#include "Mass/MythicMassHumanoids.h"
#include "Mass/MythicMassHumanoidView.h"
#include "Mass/Tags/MythicMassTags.h"
#include "Mass/Processors/TerritoryPatrolSpawnerProcessor.h"

#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/LivingWorldSettings.h"
#include "World/LivingWorld/LivingWorldTypes.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/LivingWorld/Settlements/SettlementRegistry.h"
#include "World/LivingWorld/Settlements/MythicSettlement.h"
#include "World/LivingWorld/Territory/MythicBiome.h"
#include "World/LivingWorld/Creatures/CreatureSpeciesTypes.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/Social/SocialGraph.h"
#include "World/LivingWorld/Simulation/SchemeEngine.h"
#include "World/LivingWorld/Simulation/SchemeTypes.h"
#include "World/LivingWorld/Encounters/EncounterDirector.h"
#include "World/LivingWorld/Encounters/EncounterTemplate.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/Death/MythicCorpse.h"
#include "World/Death/MythicCorpseHazardSubsystem.h"

#include "World/EnvironmentController/MythicEnvironmentSubsystem.h"
#include "World/EnvironmentController/MythicEnvironmentController.h"
#include "World/EnvironmentController/EnvironmentTypes.h"

#include "AI/Party/PartySubsystem.h"
#include "AI/Party/MythicPartyTypes.h"
#include "AI/NPCs/MythicAIController.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "AI/NPCs/MythicNPCManager.h"
#include "AI/Creatures/MythicCreatureCharacter.h"
#include "Character/Appearance/MythicAppearanceRenderer.h"
#include "AI/NPCs/MythicSocialVerbs.h"
#include "World/LivingWorld/Activities/ActivityTypes.h"
#include "World/LivingWorld/Appearance/AppearanceTypes.h"
#include "World/LivingWorld/Factions/FactionColor.h"
#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/Cognition/CognitiveTypes.h"
#include "Player/MythicPlayerRegistrySubsystem.h"
#include "Player/MythicPlayerState.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicAbilityIntentComponent.h"
#include "Player/MythicFactionStandingComponent.h"
#include "Player/Proficiency/ProficiencyComponent.h"
#include "Objectives/ObjectiveTracker.h"
#include "World/EnvironmentController/MythicEnvironmentHazardComponent.h"
#include "World/GameDirector/MythicGameDirectorSubsystem.h"
#include "World/LivingWorld/Chronicle/MythicWorldChronicleSubsystem.h"
#include "World/Interactables/MythicToggleable.h"
#include "Itemization/Conversion/MythicConversionStation.h"
#include "Itemization/Conversion/ConversionStationComponent.h"
#include "Itemization/Storage/MythicStorageContainer.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Input/MythicControlsComponent.h"
#include "GameModes/Attributes/WorldAttributes.h"
#include "World/Harvesting/MythicHarvestWorldSubsystem.h"
#include "UI/MythicDamageNumberSubsystem.h"
#include "Engine/LocalPlayer.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include "World/LivingWorld/Events/ActionEventSubsystem.h"
#include "World/LivingWorld/Events/ActionEventTypes.h"
#include "World/LivingWorld/Crime/CrimeTypes.h"
#include "World/LivingWorld/Threats/MythicPublicThreatSubsystem.h"
#include "World/LivingWorld/LivingWorldReplication.h"
#include "GameModes/GameState/MythicGameState.h"
#include "GameModes/MythicGameMode.h"
#include "Subsystem/SaveSystem/MythicSaveGameSubsystem.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"

#include "World/LivingWorld/Spawn/MythicDesignerSpawner.h"
#include "World/LivingWorld/Spawn/DesignerSpawnerRegistry.h"
#include "World/LivingWorld/Spawn/DesignerSpawnerTypes.h"
#include "UI/WarMap/MythicWarMapSubsystem.h"
#include "UI/WarMap/MythicWarMapTypes.h"


namespace {
constexpr int32 GMaxShapes = 178;
constexpr int32 MaxScreenLabels = 48;
constexpr int32 MaxLabelCharacters = 96;
constexpr int32 MaxCreatureDetailRows = 10;
constexpr int32 MaxCrimeMarkers = 16;
constexpr double CrimeMarkerLifetime = 30.0;

constexpr const TCHAR* DetailNames[] = {TEXT("Factions"), TEXT("Diplomacy"), TEXT("Schemes"), TEXT("Social"),
    TEXT("Settlements"), TEXT("Party"), TEXT("Events"), TEXT("Environment"), TEXT("Cognition"), TEXT("History"),
    TEXT("World state"), TEXT("Chronicle"), TEXT("Population"), TEXT("Overview")};
constexpr const TCHAR* EventFilterNames[] = {TEXT("all"), TEXT("combat, death and crime"), TEXT("diplomacy and trade"), TEXT("magic and schemes"),
    TEXT("territory"), TEXT("social"), TEXT("environment"), TEXT("encounter")};
constexpr uint16 EventMasks[] = {0, EMythicEventCategory::Combat | EMythicEventCategory::Death | EMythicEventCategory::Crime,
    EMythicEventCategory::Diplomacy | EMythicEventCategory::Trade, EMythicEventCategory::Magic | EMythicEventCategory::Scheme,
    EMythicEventCategory::Territory, EMythicEventCategory::Social, EMythicEventCategory::Environment, EMythicEventCategory::Encounter};
static_assert(UE_ARRAY_COUNT(EventFilterNames) == UE_ARRAY_COUNT(EventMasks));
constexpr const TCHAR* CrimeFilterNames[] = {TEXT("all"), TEXT("assault"), TEXT("murder"), TEXT("theft"), TEXT("trespass"), TEXT("forbidden magic")};
constexpr EMythicCrimeKind CrimeKinds[] = {EMythicCrimeKind::None, EMythicCrimeKind::Assault, EMythicCrimeKind::Murder,
    EMythicCrimeKind::Theft, EMythicCrimeKind::Trespass, EMythicCrimeKind::ForbiddenMagic};
constexpr const TCHAR* ThreatFilterNames[] = {TEXT("all outcomes"), TEXT("active and awaiting witnesses"), TEXT("resolved")};

FString FormatObserverDistance(double DistanceCm) {
    return DistanceCm >= 100000.0 ? FString::Printf(TEXT("%.2f km"), DistanceCm / 100000.0)
                                  : FString::Printf(TEXT("%.0f m"), DistanceCm / 100.0);
}

const TCHAR *CrimeKindName(EMythicCrimeKind Kind) {
    switch (Kind) {
    case EMythicCrimeKind::None: return TEXT("No crime");
    case EMythicCrimeKind::Theft: return TEXT("Theft");
    case EMythicCrimeKind::Trespass: return TEXT("Trespass");
    case EMythicCrimeKind::ForbiddenMagic: return TEXT("Forbidden magic");
    case EMythicCrimeKind::Murder: return TEXT("Murder");
    case EMythicCrimeKind::Assault: return TEXT("Assault");
    default: return TEXT("Unclassified");
    }
}

const TCHAR *ViolenceDispositionName(EMythicViolenceDisposition Disposition) {
    switch (Disposition) {
    case EMythicViolenceDisposition::Unlawful: return TEXT("unlawful");
    case EMythicViolenceDisposition::SelfDefense: return TEXT("self-defense");
    case EMythicViolenceDisposition::ExemptTarget: return TEXT("exempt target");
    case EMythicViolenceDisposition::Unattributed: return TEXT("unattributed");
    case EMythicViolenceDisposition::DefenseOfOthers: return TEXT("defense of others");
    default: return TEXT("unclassified");
    }
}

const TCHAR *ViolenceReportOutcomeName(EMythicViolenceReportOutcome Outcome) {
    switch (Outcome) {
    case EMythicViolenceReportOutcome::NotReportable: return TEXT("no legal report");
    case EMythicViolenceReportOutcome::AwaitingWitness: return TEXT("checking witnesses");
    case EMythicViolenceReportOutcome::NoWitness: return TEXT("no witness report");
    case EMythicViolenceReportOutcome::Confirmed: return TEXT("confirmed");
    case EMythicViolenceReportOutcome::Upgraded: return TEXT("upgraded");
    case EMythicViolenceReportOutcome::Duplicate: return TEXT("already reported");
    case EMythicViolenceReportOutcome::Rejected: return TEXT("report rejected");
    default: return TEXT("unknown");
    }
}

FString DescribeViolence(const FMythicViolenceDecision &Decision) {
    return FString::Printf(TEXT("%s %s | %s | %s | attacker %s | faction %d | %u witnesses%s"),
        *Decision.IncidentId.ToString(EGuidFormats::Short), CrimeKindName(Decision.CrimeKind),
        ViolenceDispositionName(Decision.Disposition), ViolenceReportOutcomeName(Decision.ReportOutcome),
        *Decision.PerpetratorActorName.ToString(), Decision.Jurisdiction.Index, Decision.DirectWitnessCount,
        Decision.bVictimReported ? TEXT(" including victim") : TEXT(""));
}

const TCHAR *PublicDefenseOutcomeName(EMythicPublicDefenseOutcome Outcome) {
    switch (Outcome) {
    case EMythicPublicDefenseOutcome::Active: return TEXT("active threat");
    case EMythicPublicDefenseOutcome::AwaitingWitness: return TEXT("checking witnesses");
    case EMythicPublicDefenseOutcome::DefenderInitiated: return TEXT("defender started the fight");
    case EMythicPublicDefenseOutcome::ResponsiblePlayer: return TEXT("defender caused the danger");
    case EMythicPublicDefenseOutcome::OutsideJurisdiction: return TEXT("outside the affected settlement");
    case EMythicPublicDefenseOutcome::NoWitness: return TEXT("no witness report");
    case EMythicPublicDefenseOutcome::QueueExpired: return TEXT("witness check expired");
    case EMythicPublicDefenseOutcome::NoStandingAccount: return TEXT("player standing unavailable");
    case EMythicPublicDefenseOutcome::Confirmed: return TEXT("confirmed");
    case EMythicPublicDefenseOutcome::Cleared: return TEXT("threat cleared");
    default: return TEXT("unclassified");
    }
}

FString DescribePublicDefense(const FMythicPublicDefenseResolution &Resolution) {
    return FString::Printf(TEXT("%s %s | %s | witnesses %d | standing %+.1f"),
        *Resolution.IncidentId.ToString(EGuidFormats::Short), *Resolution.SettlementName.ToString(),
        PublicDefenseOutcomeName(Resolution.Outcome), Resolution.WitnessIds.Num(), Resolution.StandingGain);
}

FString DescribeFactionRuling(const FMythicFactionLawRuling &Ruling, EMythicViolenceReportOutcome Report,
                              uint16 WitnessCount, const UMythicFactionDatabase *Factions) {
    if (!Ruling.Faction.IsValid() || Ruling.Verdict == EMythicFactionLawVerdict::NotApplicable) {
        return TEXT("no applicable ruling");
    }

    FMythicFactionData Faction;
    const FString FactionName = Factions && Factions->GetFaction(Ruling.Faction, Faction)
        ? Faction.DisplayName.ToString() : FString::Printf(TEXT("Faction %d"), Ruling.Faction.Index);
    const TCHAR *Rule = Ruling.bMatchedAuthoredRule ? TEXT("authored rule") : TEXT("default law");
    static const FGameplayTag Night = FGameplayTag::RequestGameplayTag(TEXT("Law.Fact.Time.Night"), false);
    static const FGameplayTag Mission = FGameplayTag::RequestGameplayTag(TEXT("Law.Fact.MissionAuthorized"), false);
    FString Evidence;
    if (Ruling.Facts.HasTagExact(Night)) {
        Evidence += TEXT(" | night");
    }
    if (Ruling.Facts.HasTagExact(Mission)) {
        Evidence += TEXT(" | active mission authorization");
    }
    if (Ruling.Verdict == EMythicFactionLawVerdict::Allow) {
        return FString::Printf(TEXT("%s permits (%s)%s"), *FactionName, Rule, *Evidence);
    }
    return FString::Printf(TEXT("%s %s (%s), %s, %u witnesses%s"), *FactionName, CrimeKindName(Ruling.CrimeKind),
        Rule, ViolenceReportOutcomeName(Report), WitnessCount, *Evidence);
}

FString DescribeFactionLaw(const FMythicFactionLawReview &Review, const UMythicFactionDatabase *Factions) {
    const FMythicFactionLawDecision &Decision = Review.Decision;
    const TCHAR *Service = TEXT("");
    if (Decision.ServiceKind == EMythicFactionServiceKind::Enlisted) {
        Service = TEXT(" | enlisted");
    } else if (Decision.ServiceKind == EMythicFactionServiceKind::Attached) {
        Service = TEXT(" | attached");
    }
    return FString::Printf(TEXT("%s%s%s%s\n    Territory %s\n    Command %s"),
        *Review.IncidentId.ToString(EGuidFormats::Short), Service,
        Decision.bAuthorizedServiceCombatant ? TEXT(" | scoped combatant") : TEXT(""),
        Decision.bAuthorizedDesignatedTarget ? TEXT(" | named target") : TEXT(""),
        *DescribeFactionRuling(Decision.Territory, Review.TerritoryReport.Outcome, Review.TerritoryReport.DirectWitnessCount, Factions),
        *DescribeFactionRuling(Decision.Command, Review.CommandReport.Outcome, Review.CommandReport.DirectWitnessCount, Factions));
}

const TCHAR *AdmissionStageName(EMythicBodyAdmissionStage Stage) {
    switch (Stage) {
    case EMythicBodyAdmissionStage::Requested: return TEXT("requested");
    case EMythicBodyAdmissionStage::WaitingForNavigation: return TEXT("waiting for navigation");
    case EMythicBodyAdmissionStage::Occupied: return TEXT("occupied");
    case EMythicBodyAdmissionStage::Protected: return TEXT("protected room or shelter");
    case EMythicBodyAdmissionStage::Water: return TEXT("water");
    case EMythicBodyAdmissionStage::Observed: return TEXT("in view");
    case EMythicBodyAdmissionStage::Preparing: return TEXT("preparing body");
    case EMythicBodyAdmissionStage::InvalidBody: return TEXT("invalid body");
    case EMythicBodyAdmissionStage::NoSpeciesBody: return TEXT("Mass-only, no valid species body");
    case EMythicBodyAdmissionStage::Active: return TEXT("active");
    default: return TEXT("simulation only");
    }
}

FColor FactionColor(const FMythicFactionId Id) {
    if (!Id.IsValid()) {
        return FColor(60, 60, 60);
    }
    static const FColor Palette[] = {
        FColor::Red, FColor::Blue, FColor::Green, FColor::Orange,
        FColor::Purple, FColor::Cyan, FColor::Yellow, FColor(120, 180, 255)};
    return Palette[Id.Index % UE_ARRAY_COUNT(Palette)];
}

const TCHAR *DayTimeToString(EDayTime D) {
    switch (D) {
    case Morning:
        return TEXT("Morning");
    case Afternoon:
        return TEXT("Afternoon");
    case Evening:
        return TEXT("Evening");
    default:
        return TEXT("Night");
    }
}

const TCHAR *SeasonToString(ESeason S) {
    switch (S) {
    case Spring:
        return TEXT("Spring");
    case Summer:
        return TEXT("Summer");
    case Autumn:
        return TEXT("Autumn");
    default:
        return TEXT("Winter");
    }
}

const TCHAR *PhaseToString(EMythicSchedulePhase P) {
    switch (P) {
    case EMythicSchedulePhase::Work:
        return TEXT("Work");
    case EMythicSchedulePhase::Rest:
        return TEXT("Rest");
    case EMythicSchedulePhase::Social:
        return TEXT("Social");
    case EMythicSchedulePhase::Travel:
        return TEXT("Travel");
    default:
        return TEXT("Idle");
    }
}

const TCHAR *BiomeToString(EMythicBiome B) {
    switch (B) {
    case EMythicBiome::Plains:
        return TEXT("Plains");
    case EMythicBiome::Forest:
        return TEXT("Forest");
    case EMythicBiome::Mountain:
        return TEXT("Mountain");
    case EMythicBiome::Wetland:
        return TEXT("Wetland");
    case EMythicBiome::Wasteland:
        return TEXT("Wasteland");
    case EMythicBiome::Desert:
        return TEXT("Desert");
    default:
        return TEXT("?");
    }
}

FString SpeciesIdToName(const UMythicLivingWorldSubsystem &LivingWorld, uint8 SpeciesId) {
    if (const auto *Species = LivingWorld.FindCreatureSpecies(SpeciesId); Species && !Species->DisplayName.IsEmpty()) {
        return Species->DisplayName.ToString();
    }
    return FString::Printf(TEXT("sp%d"), SpeciesId);
}

const TCHAR *PressureChannelName(int32 Idx) {
    static const TCHAR *Names[] = {TEXT("Threat"), TEXT("Injustice"), TEXT("Grief"), TEXT("Shame"), TEXT("Desire"), TEXT("Wrath")};
    return (Idx >= 0 && Idx < PressureChannelCount) ? Names[Idx] : TEXT("?");
}

const TCHAR *VentChannelName(int32 Idx) {
    static const TCHAR *Names[] = {TEXT("Fight"), TEXT("Flee"), TEXT("Enforce"), TEXT("Report"),
                                   TEXT("Exploit"), TEXT("Tend"), TEXT("Rally"), TEXT("Submit")};
    return (Idx >= 0 && Idx < VentChannelCount) ? Names[Idx] : TEXT("?");
}

const TCHAR *DesireTypeName(EMythicDesireType T) {
    static const TCHAR *Names[] = {
        TEXT("Survive"), TEXT("Defend"), TEXT("Avenge"), TEXT("Patrol"), TEXT("Trade"), TEXT("Socialize"),
        TEXT("JoinPlayer"), TEXT("Flee"), TEXT("Rest"), TEXT("Exploit"), TEXT("Rally"), TEXT("Report"), TEXT("FollowSchedule")};
    const int32 i = static_cast<int32>(T);
    return (i >= 0 && i < DesireTypeCount) ? Names[i] : TEXT("?");
}

bool IsAcuteDesire(EMythicDesireType T) {
    return T == EMythicDesireType::Survive || T == EMythicDesireType::Flee ||
           T == EMythicDesireType::Defend || T == EMythicDesireType::Avenge;
}

FColor MoralSeverityColor(EMythicMoralSeverity S) {
    switch (S) {
    case EMythicMoralSeverity::Hostile:
        return FColor::Red;
    case EMythicMoralSeverity::Condemn:
        return FColor::Orange;
    case EMythicMoralSeverity::Disapprove:
        return FColor::Yellow;
    default:
        return FColor(150, 150, 150);
    }
}

const TCHAR *MoralSeverityTint(EMythicMoralSeverity S) {
    switch (S) {
    case EMythicMoralSeverity::Hostile:
        return TEXT("{red}");
    case EMythicMoralSeverity::Condemn:
        return TEXT("{orange}");
    case EMythicMoralSeverity::Disapprove:
        return TEXT("{yellow}");
    default:
        return TEXT("{grey}");
    }
}

const TCHAR *MoralSeverityName(EMythicMoralSeverity S) {
    switch (S) {
    case EMythicMoralSeverity::Hostile:
        return TEXT("Hostile");
    case EMythicMoralSeverity::Condemn:
        return TEXT("Condemn");
    case EMythicMoralSeverity::Disapprove:
        return TEXT("Disapprove");
    default:
        return TEXT("Ignore");
    }
}

const TCHAR *SocialVerbName(EMythicSocialVerb V) {
    switch (V) {
    case EMythicSocialVerb::Greet:
        return TEXT("Greet");
    case EMythicSocialVerb::Compliment:
        return TEXT("Compliment");
    case EMythicSocialVerb::Provoke:
        return TEXT("Provoke");
    case EMythicSocialVerb::Bully:
        return TEXT("Bully");
    case EMythicSocialVerb::Threaten:
        return TEXT("Threaten");
    default:
        return TEXT("?");
    }
}

const TCHAR *SocialReactionName(EMythicSocialReaction R) {
    switch (R) {
    case EMythicSocialReaction::Warm:
        return TEXT("Warm");
    case EMythicSocialReaction::Neutral:
        return TEXT("Neutral");
    case EMythicSocialReaction::Cold:
        return TEXT("Cold");
    case EMythicSocialReaction::Intimidated:
        return TEXT("Intimidated");
    case EMythicSocialReaction::Angered:
        return TEXT("Angered");
    case EMythicSocialReaction::CallGuards:
        return TEXT("CallGuards");
    default:
        return TEXT("?");
    }
}

const TCHAR *SocialReactionTint(EMythicSocialReaction R) {
    switch (R) {
    case EMythicSocialReaction::Warm:
        return TEXT("{green}");
    case EMythicSocialReaction::Cold:
        return TEXT("{grey}");
    case EMythicSocialReaction::Intimidated:
        return TEXT("{yellow}");
    case EMythicSocialReaction::Angered:
    case EMythicSocialReaction::CallGuards:
        return TEXT("{red}");
    default:
        return TEXT("{white}");
    }
}

FString TagNameLeaf(const FName &TagName) {
    FString Full = TagName.ToString();
    int32 DotIdx = INDEX_NONE;
    if (Full.FindLastChar(TEXT('.'), DotIdx)) {
        return Full.RightChop(DotIdx + 1);
    }
    return Full;
}
}


FGameplayDebuggerCategory_MythicLivingWorld::FGameplayDebuggerCategory_MythicLivingWorld() {
    SetDataPackReplication<FRepData>(&DataPack);
    SetDataPackReplication<FWorldLabels>(&WorldLabels, EGameplayDebuggerDataPack::Persistent);
    CollectDataInterval = .25f;

    const EGameplayDebuggerInputMode Rep = EGameplayDebuggerInputMode::Replicated;
    using FCategory = FGameplayDebuggerCategory_MythicLivingWorld;
    const auto Bind = [this, Rep](const TCHAR* Name, const TCHAR* Key, void(FCategory::*Handler)(),
        FGameplayDebuggerInputModifier Modifier = FGameplayDebuggerInputModifier::None) {
        BindKeyPress(FGameplayDebuggerInputHandlerConfig(Name, Key, Modifier), this, Handler, Rep);
    };
    const auto Shift = FGameplayDebuggerInputModifier::Shift;
    BindKeyPress(FGameplayDebuggerInputHandlerConfig(TEXT("Inspect"), TEXT("I")), this, &FCategory::OnToggleInspector);
    InspectViewInput = GetNumInputHandlers();
    BindKeyPress(TEXT("I"), Shift, this, &FCategory::OnInspectView, Rep);
    BindKeyPress(FGameplayDebuggerInputHandlerConfig(TEXT("Watch tier and spawn"), TEXT("I"), FGameplayDebuggerInputModifier::Ctrl),
        this, &FCategory::OnWatchSubject);
    WatchViewInput = GetNumInputHandlers();
    BindKeyPress(TEXT("I"), FGameplayDebuggerInputModifier::Ctrl + Shift, this, &FCategory::OnWatchView, Rep);
    Bind(TEXT("Return to overview"), TEXT("BackSpace"), &FCategory::OnReturnToWorld);
    Bind(TEXT("Pin"), TEXT("P"), &FCategory::OnTogglePin);
    Bind(TEXT("Find nearby"), TEXT("O"), &FCategory::OnRefreshNearby);
    Bind(TEXT("Previous subject"), TEXT("LeftBracket"), &FCategory::OnPreviousNearby);
    Bind(TEXT("Next subject"), TEXT("RightBracket"), &FCategory::OnNextNearby);
    Bind(TEXT("Browse next subject"), TEXT("Backslash"), &FCategory::OnNextNearby);
    Bind(TEXT("Browse previous subject"), TEXT("Backslash"), &FCategory::OnPreviousNearby, Shift);
    Bind(TEXT("Next topic"), TEXT("N"), &FCategory::OnNextTopic);
    Bind(TEXT("Previous topic"), TEXT("N"), &FCategory::OnPreviousTopic, Shift);
    BindKeyPress(FGameplayDebuggerInputHandlerConfig(TEXT("Previous page"), TEXT("PageUp")), this, &FCategory::OnPreviousPage);
    BindKeyPress(FGameplayDebuggerInputHandlerConfig(TEXT("Next page"), TEXT("PageDown")), this, &FCategory::OnNextPage);
    PreviousBlockHandler = GetNumInputHandlers();
    BindKeyPress(TEXT("PageUp"), Shift, this, &FCategory::OnPreviousBlock, Rep);
    NextBlockHandler = GetNumInputHandlers();
    BindKeyPress(TEXT("PageDown"), Shift, this, &FCategory::OnNextBlock, Rep);
    Bind(TEXT("Entities"), TEXT("J"), &FCategory::OnToggleEntities);
    Bind(TEXT("Labels"), TEXT("J"), &FCategory::OnToggleLabels, Shift);
    Bind(TEXT("Kind filter"), TEXT("U"), &FCategory::OnCycleKind);
    Bind(TEXT("Clear entity filters"), TEXT("U"), &FCategory::OnClearEntityFilters, FGameplayDebuggerInputModifier::Ctrl);
    Bind(TEXT("Match focused species or role"), TEXT("U"), &FCategory::OnMatchProfile, Shift);
    Bind(TEXT("Tier filter"), TEXT("Y"), &FCategory::OnCycleTier);
    Bind(TEXT("Body filter"), TEXT("Y"), &FCategory::OnCycleBody, FGameplayDebuggerInputModifier::Alt);
    Bind(TEXT("Match focused faction"), TEXT("Y"), &FCategory::OnMatchFaction, Shift);
    Bind(TEXT("Range"), TEXT("M"), &FCategory::OnCycleRange);
    Bind(TEXT("Outer distance band"), TEXT("M"), &FCategory::OnToggleDistanceBand, FGameplayDebuggerInputModifier::Ctrl);
    Bind(TEXT("Density"), TEXT("M"), &FCategory::OnCycleDensity, Shift);
    Bind(TEXT("Next entity marker page"), TEXT("M"), &FCategory::OnNextMarkerPage, FGameplayDebuggerInputModifier::Alt);
    Bind(TEXT("Previous entity marker page"), TEXT("M"), &FCategory::OnPreviousMarkerPage, FGameplayDebuggerInputModifier::Alt + Shift);
    Bind(TEXT("Territory"), TEXT("K"), &FCategory::OnToggleTerritory);
    Bind(TEXT("Settlements"), TEXT("L"), &FCategory::OnToggleSettlements);
    Bind(TEXT("Events"), TEXT("B"), &FCategory::OnToggleEvents);
    Bind(TEXT("Event filter"), TEXT("B"), &FCategory::OnCycleEventFilter, Shift);
    Bind(TEXT("Crime reports"), TEXT("C"), &FCategory::OnToggleCrime);
    Bind(TEXT("Crime filter"), TEXT("C"), &FCategory::OnCycleCrimeFilter, Shift);
    Bind(TEXT("Public threats"), TEXT("T"), &FCategory::OnToggleThreats);
    Bind(TEXT("Threat filter"), TEXT("T"), &FCategory::OnCycleThreatFilter, Shift);
    Bind(TEXT("NPC pressure"), TEXT("G"), &FCategory::OnTogglePressure);
    Bind(TEXT("Wildlife dens"), TEXT("D"), &FCategory::OnToggleDens);
    Bind(TEXT("Relationships"), TEXT("R"), &FCategory::OnToggleRelationships);
    Bind(TEXT("Help"), TEXT("H"), &FCategory::OnToggleHelp);
    Bind(TEXT("Solo LivingWorld"), TEXT("V"), &FCategory::OnManualSolo);
}

TSharedRef<FGameplayDebuggerCategory> FGameplayDebuggerCategory_MythicLivingWorld::MakeInstance() {
    return MakeShareable(new FGameplayDebuggerCategory_MythicLivingWorld());
}

void FGameplayDebuggerCategory_MythicLivingWorld::FRepData::Serialize(FArchive &Ar) {
    Ar << Title;
    Ar << Summary;
    Ar << CorpseIncident;
    Ar << bLocalInput;
    Ar << bLocalWildlife;
    Ar << bExpanded << bShowHelp << ViewRevision << Block << BlockCount;
}

void FGameplayDebuggerCategory_MythicLivingWorld::FWorldLabels::Serialize(FArchive& Ar) {
    static_assert(GMaxShapes <= MAX_uint8);
    uint8 Count = static_cast<uint8>(Entries.Num());
    Ar << Count;
    if (Count > GMaxShapes) {
        Ar.SetError();
        return;
    }
    if (Ar.IsLoading()) {
        Entries.SetNum(Count);
    }
    for (FWorldLabel& Label : Entries) {
        Ar << Label.Position << Label.Color << Label.Text << Label.bDrawMarker;
    }
}

void FGameplayDebuggerCategory_MythicLivingWorld::AddWorldShape(const FVector& LabelAnchor, FGameplayDebuggerShape Shape) {
    AddWorldLabel(LabelAnchor, Shape.Color, MoveTemp(Shape.Description));
    Shape.Description.Reset();
    AddShape(Shape);
}

void FGameplayDebuggerCategory_MythicLivingWorld::AddWorldLabel(const FVector& Position, const FColor& Color, FString Text, bool bDrawMarker) {
    if (!bShowEntityLabels) Text.Reset();
    if ((!bDrawMarker && Text.IsEmpty()) || WorldLabels.Entries.Num() >= GMaxShapes) return;
    Text.LeftInline(MaxLabelCharacters, EAllowShrinking::No);
    WorldLabels.Entries.Add({FVector3f(Position), Color, MoveTemp(Text), static_cast<uint8>(bDrawMarker)});
}

void FGameplayDebuggerCategory_MythicLivingWorld::SetInspectorVisible(bool bVisible) {
    if (bVisible && !bShowInspector && !bSoloCategory) {
        OnToggleSoloCategory();
        bInspectorAutoSolo = bSoloCategory;
    } else if (!bVisible && bInspectorAutoSolo) {
        if (bSoloCategory) {
            OnToggleSoloCategory();
        }
        bInspectorAutoSolo = false;
    }
    bShowInspector = bVisible;
}

void FGameplayDebuggerCategory_MythicLivingWorld::SetPanelText(const FString& Title, const FString& Text) {
    DataPack.Title = Title.Left(160);
    if (bShowEntities) {
        DataPack.Title += TEXT("\n{white}") + MarkerFilter.DescribeEntityFilters(ProfileLabel, FilterFactionName);
    }
    DataPack.Summary = MythicLivingWorldInspection::TextBlock(Text, PageIndex, DataPack.BlockCount,
        MythicLivingWorldInspection::PanelTextBudget - DataPack.Title.Len());
    DataPack.Block = PageIndex;
    DataPack.ViewRevision = PanelRevision;
    DataPack.bExpanded = bSoloCategory;
    DataPack.bShowHelp = bShowHelp;
}

void FGameplayDebuggerCategory_MythicLivingWorld::ChangeLocalPage(int32 Delta) {
    const int32 Next = LocalPage + Delta;
    if (Next >= 0 && Next < LocalPageCount) {
        LocalPage = Next;
    } else if (DataPack.Block + Delta >= 0 && DataPack.Block + Delta < DataPack.BlockCount) {
        if (AGameplayDebuggerCategoryReplicator* Replicator = GetReplicator()) {
            for (int32 Index = 0; Index < Replicator->GetNumCategories(); ++Index) {
                if (&Replicator->GetCategory(Index).Get() == this) {
                    Replicator->SendCategoryInputEvent(Index, Delta > 0 ? NextBlockHandler : PreviousBlockHandler);
                    break;
                }
            }
        }
    }
}

void FGameplayDebuggerCategory_MythicLivingWorld::OnToggleInspector() {
    SendReticleInput(InspectViewInput);
}

void FGameplayDebuggerCategory_MythicLivingWorld::OnWatchSubject() {
    SendReticleInput(WatchViewInput);
}

void FGameplayDebuggerCategory_MythicLivingWorld::SendReticleInput(int32 Handler) {
    AGameplayDebuggerCategoryReplicator* Rep = GetReplicator();
    APlayerController* PC = Rep ? Rep->GetReplicationOwner().Get() : nullptr;
    if (!PC) return;
    FVector Origin, Direction;
    const bool bOverrideView = Rep->GetViewPoint(Origin, Direction);
    if (!bOverrideView) {
        auto* Intent = PC->FindComponentByClass<UMythicAbilityIntentComponent>();
        if ((!Intent || !Intent->TryGetAimRay(Origin, Direction)) && !GetViewPoint(PC, Origin, Direction)) return;
    }
    for (int32 Index = 0; Index < Rep->GetNumCategories(); ++Index) {
        if (&Rep->GetCategory(Index).Get() == this) {
            // These are reliable RPCs on one actor channel, so the server handles the input under this viewpoint.
            if (!bOverrideView) Rep->SetViewPoint(Origin, Direction);
            Rep->SendCategoryInputEvent(Index, Handler);
            if (!bOverrideView) Rep->ResetViewPoint();
            break;
        }
    }
}

void FGameplayDebuggerCategory_MythicLivingWorld::OnWatchView() {
    if (!bShowInspector || !Pinned.Id.IsValid() || PinnedRecord.IsSet()) OnInspectView();
    if (!Pinned.Id.IsValid() || PinnedRecord.IsSet()) return;
    bShowHelp = false;
    SetInspectorVisible(true);
    InspectionTopic = EMythicInspectionTopic::Spawn;
    ResetPanelPage();
}

void FGameplayDebuggerCategory_MythicLivingWorld::OnGameplayDebuggerDeactivated() {
    DecisionHistory.Reset();
    FGameplayDebuggerCategory::OnGameplayDebuggerDeactivated();
}

void FGameplayDebuggerCategory_MythicLivingWorld::UpdateDecisionWatch(UWorld& World) {
    if (!Pinned.Id.IsValid() || !Pinned.Mass.IsSet()) {
        DecisionHistory.Reset();
    } else if (!DecisionHistory || !DecisionHistory->Matches(World, Pinned.Id)) {
        DecisionHistory = FMythicLivingWorldDecisionHistory::Watch(World, Pinned.Id);
    }
}

void FGameplayDebuggerCategory_MythicLivingWorld::OnInspectView() {
    auto* Rep = GetReplicator();
    APlayerController* PC = Rep ? Rep->GetReplicationOwner().Get() : nullptr;
    if (!Rep || !Rep->HasAuthority() || !Rep->IsEnabled() || !PC) return;
    UWorld* World = PC->GetWorld();
    auto* Sub = World ? World->GetSubsystem<UMassEntitySubsystem>() : nullptr;
    auto* LW = World && World->GetGameInstance() ? World->GetGameInstance()->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
    FVector Origin, Direction;
    if (!LW || !Sub || !GetViewPoint(PC, Origin, Direction) || Origin.ContainsNaN() || Direction.ContainsNaN() || !Direction.Normalize()) return;
    FMassEntityManager& Mass = Sub->GetMutableEntityManager();
    double Reach = 1000000.0;
    if (const auto* Grid = LW->GetTerritoryGrid()) {
        const double Span = Grid->GetCellSize() * FMath::Sqrt(FMath::Square(double(Grid->GetWidth())) + FMath::Square(double(Grid->GetHeight())));
        Reach = FMath::Max(Reach, FVector::Distance(Origin, Grid->CellToWorld({0, 0})) + Span);
    }
    FCollisionQueryParams Query(SCENE_QUERY_STAT(MythicLivingWorldInspect), true, PC->GetPawn());
    if (const APawn* Pawn = PC->GetPawn()) {
        TArray<AActor*> Attachments;
        Pawn->GetAttachedActors(Attachments, true, true);
        Query.AddIgnoredActors(Attachments);
    }
    FHitResult Hit;
    World->LineTraceSingleByChannel(Hit, Origin, Origin + Reach * Direction, ECC_Visibility, Query);
    FMythicDebugEntity Subject = MythicLivingWorldInspection::FromActor(Hit.GetActor(), Mass);
    Subject.HitComponent = Hit.GetComponent();
    Subject.HitItem = Hit.Item;
    const bool bForeground = Subject.Id.IsValid() || (Hit.GetComponent() && Hit.GetComponent()->GetCollisionObjectType() != ECC_WorldStatic);
    const double MaxDepth = bForeground ? Hit.Distance + 25.0 : TNumericLimits<double>::Max();
    const int32 Best = MythicLivingWorldInspection::FindAimedMarker(Origin, Direction, PickMarkers, MaxDepth);
    InvalidateNearbyResults();
    bReticleMatches = true;
    PinnedRecord.Reset();
    if (PickMarkers.IsValidIndex(Best)) {
        const auto& Marker = PickMarkers[Best];
        MythicLivingWorldInspection::FindOverlappingEntities(Marker, PickMarkers, Nearby);
        if (Marker.Entity.IsSet()) {
            NearbyIndex = 0;
            Subject = MythicLivingWorldInspection::Resolve(Marker.Entity, Mass, *LW);
        } else {
            Subject = {};
            PinnedRecord = Marker;
        }
    }
    Pinned = Subject;
    UpdateDecisionWatch(*World);
    LastTarget = Subject;
    LastBodyLocation.Reset();
    bRefreshNearby = false;
    bShowHelp = false;
    SetInspectorVisible(true);
    InspectionTopic = EMythicInspectionTopic::Identity;
    ResetPanelPage();
}

void FGameplayDebuggerCategory_MythicLivingWorld::OnReturnToWorld() {
    bShowHelp = false;
    SetInspectorVisible(false);
    ResetPanelPage();
}

void FGameplayDebuggerCategory_MythicLivingWorld::OnToggleSoloCategory() {
    AGameplayDebuggerCategoryReplicator* Replicator = GetReplicator();
    if (!Replicator || !Replicator->HasAuthority()) {
        return;
    }
    bSoloCategory = !bSoloCategory;
    for (int32 Index = 0; Index < Replicator->GetNumCategories(); ++Index) {
        const FName Name = Replicator->GetCategory(Index)->GetCategoryName();
        if (Name == GetCategoryName()) {
            continue;
        }
        if (bSoloCategory && Replicator->IsCategoryEnabled(Index)) {
            OtherCategoriesToRestore.Add(Name);
            Replicator->SetCategoryEnabled(Index, false);
        } else if (!bSoloCategory && OtherCategoriesToRestore.Contains(Name)) {
            Replicator->SetCategoryEnabled(Index, true);
        }
    }
    if (!bSoloCategory) {
        OtherCategoriesToRestore.Reset();
    }
}

void FGameplayDebuggerCategory_MythicLivingWorld::OnTogglePin() {
    if (Pinned.IsSet() || PinnedRecord.IsSet()) {
        DecisionHistory.Reset();
        Pinned = {};
        PinnedRecord.Reset();
        LastTarget = {};
        NearbyIndex = INDEX_NONE;
        LastBodyLocation.Reset();
    } else {
        Pinned = LastTarget;
    }
}

void FGameplayDebuggerCategory_MythicLivingWorld::ChangeTopic(int32 Delta) {
    ResetPanelPage();
    if (bShowInspector) {
        constexpr int32 Count = static_cast<int32>(EMythicInspectionTopic::Count);
        InspectionTopic = static_cast<EMythicInspectionTopic>((static_cast<int32>(InspectionTopic) + Count + Delta) % Count);
    } else {
        constexpr int32 Count = NumDetailPanes + 1;
        ActiveDetail = (ActiveDetail + Count + Delta) % Count;
    }
}

void FGameplayDebuggerCategory_MythicLivingWorld::ChangeNearby(int32 Delta) {
    if (Nearby.IsEmpty() && bReticleMatches) return;
    PinnedRecord.Reset();
    SetInspectorVisible(true);
    ResetPanelPage();
    if (Nearby.IsEmpty()) {
        bRefreshNearby = true;
        return;
    }
    NearbyIndex = NearbyIndex == INDEX_NONE ? (Delta < 0 ? Nearby.Num() - 1 : 0) : (NearbyIndex + Nearby.Num() + Delta) % Nearby.Num();
    Pinned = Nearby[NearbyIndex];
}

void FGameplayDebuggerCategory_MythicLivingWorld::OnPreviousNearby() { ChangeNearby(-1); }
void FGameplayDebuggerCategory_MythicLivingWorld::OnNextNearby() { ChangeNearby(1); }

void FGameplayDebuggerCategory_MythicLivingWorld::InvalidateNearbyResults() {
    bReticleMatches = false;
    Nearby.Reset();
    NearbyIndex = INDEX_NONE;
}

void FGameplayDebuggerCategory_MythicLivingWorld::OnClearEntityFilters() {
    MarkerFilter.ClearPredicates();
    MarkerPage = {};
    ProfileLabel.Reset();
    bMatchFocusedProfile = bMatchFocusedFaction = false;
    InvalidateNearbyResults();
}

void FGameplayDebuggerCategory_MythicLivingWorld::OnCycleKind() {
    MarkerPage = {};
    MarkerFilter.CycleKind();
    InvalidateNearbyResults();
}

void FGameplayDebuggerCategory_MythicLivingWorld::OnCycleTier() {
    MarkerPage = {};
    MarkerFilter.CycleTier();
    InvalidateNearbyResults();
}

void FGameplayDebuggerCategory_MythicLivingWorld::OnCycleBody() {
    MarkerPage = {};
    MarkerFilter.CycleBody();
    InvalidateNearbyResults();
}

void FGameplayDebuggerCategory_MythicLivingWorld::OnCycleRange() {
    MarkerPage = {};
    MarkerFilter.CycleRange();
    InvalidateNearbyResults();
}
void FGameplayDebuggerCategory_MythicLivingWorld::OnToggleDistanceBand() {
    MarkerPage = {};
    MarkerFilter.ToggleDistanceBand();
    InvalidateNearbyResults();
}
void FGameplayDebuggerCategory_MythicLivingWorld::OnCycleDensity() {
    MarkerPage = {};
    MarkerFilter.CycleDensity();
}
void FGameplayDebuggerCategory_MythicLivingWorld::OnCycleEventFilter() {
    bShowEvents = true;
    EventFilter = (EventFilter + 1) % UE_ARRAY_COUNT(EventFilterNames);
}
void FGameplayDebuggerCategory_MythicLivingWorld::OnCycleCrimeFilter() {
    bShowCrime = true;
    CrimeFilter = (CrimeFilter + 1) % UE_ARRAY_COUNT(CrimeFilterNames);
}
void FGameplayDebuggerCategory_MythicLivingWorld::OnCycleThreatFilter() {
    bShowThreats = true;
    ThreatFilter = (ThreatFilter + 1) % UE_ARRAY_COUNT(ThreatFilterNames);
}

bool FGameplayDebuggerCategory_MythicLivingWorld::IsWithinMarkerRange(const FVector& A, const FVector& B) const {
    return MarkerFilter.MatchesDistance(FVector::DistSquared2D(A, B));
}

void FGameplayDebuggerCategory_MythicLivingWorld::UpdateFocusFilters(const FMassEntityManager& Mass, const UMythicLivingWorldSubsystem& LW) {
    if (!bMatchFocusedProfile && !bMatchFocusedFaction) {
        return;
    }
    const auto* Identity = Mass.IsEntityValid(LastTarget.Mass) ? Mass.GetFragmentDataPtr<FMythicIdentityFragment>(LastTarget.Mass) : nullptr;
    const bool bMatchesFocus = Identity && Identity->EntityId == LastTarget.Id;
    if (bMatchFocusedProfile) {
        const bool bClear = MarkerFilter.Species != INDEX_NONE || !MarkerFilter.Role.IsNone();
        MarkerFilter.Species = INDEX_NONE;
        MarkerFilter.Role = NAME_None;
        ProfileLabel.Reset();
        if (!bClear && bMatchesFocus) {
            if (const auto* Creature = Mass.GetFragmentDataPtr<FMythicCreatureFragment>(LastTarget.Mass)) {
                MarkerFilter.Species = Creature->SpeciesId;
                ProfileLabel = SpeciesIdToName(LW, Creature->SpeciesId);
            } else {
                MarkerFilter.Role = Identity->RoleTag.GetTagName();
                ProfileLabel = TagNameLeaf(MarkerFilter.Role);
            }
        }
    }
    if (bMatchFocusedFaction) {
        MarkerFilter.Faction = !MarkerFilter.Faction.IsValid() && bMatchesFocus ? Identity->Faction : FMythicFactionId{};
        FilterFactionName.Reset();
        const auto* Factions = LW.GetFactionDatabase();
        FMythicFactionData Faction;
        if (MarkerFilter.Faction.IsValid() && Factions && Factions->GetFaction(MarkerFilter.Faction, Faction)) {
            FilterFactionName = Faction.DisplayName.ToString();
        }
    }
    bMatchFocusedProfile = bMatchFocusedFaction = false;
    MarkerPage = {};
    InvalidateNearbyResults();
}

FString FGameplayDebuggerCategory_MythicLivingWorld::ControlsSummary() const {
    if (bShowHelp) {
        return TEXT("{cyan}Watch an entity change\n")
            TEXT("{white}[J] Show entities. Aim at a dot and press [Ctrl+I] to watch it. From an inspector, [Ctrl+I] watches the current pin.\n")
            TEXT("Move toward or away from the entity. In co-op, try moving one player while another stays nearby.\n")
            TEXT("Read the live state and server decisions for that identity. Hydrated means extra simulation state is loaded. A visible body requires separate admission.\n")
            TEXT("\n{cyan}Inspection\n")
            TEXT("{white}[I] Inspect at reticle  [Backspace] Overview  [P] Release pin  [O] Find nearby\n")
            TEXT("[Backslash] Next match  [Shift+Backslash] Previous match  [Shift+I] Inspect from debugger camera\n")
            TEXT("After I, browse the entities sharing the aimed marker. O searches around your player.\n")
            TEXT("Pins follow the subject across filters. The distance history samples up to 4 Hz. The decision log records changes at their server source while watched.\n")
            TEXT("[N] Next topic  [Shift+N] Previous topic  [PageUp/Down] Read more  [V] Solo / restore other categories\n")
            TEXT("\n{cyan}Entities and distance\n")
            TEXT("{white}[J] Entities  [Shift+J] Labels  [U] Kind  [Shift+M] Density\n")
            TEXT("[Y] All tiers / T0 Ambient / T1 Reactive / T2 Cognitive / T3 Persistent\n")
            TEXT("T0 uses the background simulation. T1 is hydrated and can request a body. T2 runs embodied cognition.\n")
            TEXT("T3 is the reserved Persistent tier. Normal native promotion currently ends at T2.\n")
            TEXT("[Alt+Y] Any / active / no active body. Active means the registered actor is visible and collidable.\n")
            TEXT("[M] Range from 25 m to 10 km and whole world  [Ctrl+M] Outer band only (e.g. 1 km - 2 km)\n")
            TEXT("[Alt+M] Next entity page  [Shift+Alt+M] Previous. Past the last or first page, return to the sample.\n")
            TEXT("[Shift+U] Match focused role/species  [Shift+Y] Match focused faction  Press again to clear.\n")
            TEXT("[Ctrl+U] Clear entity filters and outer band. Keeps the range and marker limit.\n")
            TEXT("\n{cyan}World layers\n")
            TEXT("{white}[K] Local territory grid  [L] Settlements  [R] Relationships and schemes  [D] Wildlife dens\n")
            TEXT("[B] Causal events  [C] Crime reports  [T] Public threats  [G] NPC pressure\n")
            TEXT("These layers draw their own records. The J entity total counts individual residents and creatures.\n")
            TEXT("Hold Shift with B, C or T to enable that layer and cycle its filter.\n")
            TEXT("B searches the last 64 events. C shows reports from the last 30 seconds. T includes current threats and recently resolved incidents.\n")
            TEXT("\n{cyan}Reading the layers\n")
            TEXT("{white}Causal events are records other simulation systems can react to.\n")
            TEXT("Crime reports are witnessed incidents against a jurisdiction's rules. Law decisions include exemptions and failed reports.\n")
            TEXT("Public threats track danger to a settlement and the result of a defense or witness check.\n")
            TEXT("NPC pressure is simulated stress such as fear or grief. It is distinct from a public threat record.\n");
    }
    return FString::Printf(
        TEXT("\n{cyan}Entity overlay\n")
        TEXT("{white}[J] %s  [Shift+M] Limit %d  [Shift+J] Labels %s\n")
        TEXT("[U] Kind  [Y] Tier  [Alt+Y] Body  [M] Range\n")
        TEXT("[Ctrl+U] Clear filters  [Alt+M] Next entity page\n")
        TEXT("\n{cyan}World layers\n")
        TEXT("{white}[K] Grid %s | [L] Settlements %s | [D] Dens %s | [R] Relations %s\n")
        TEXT("[B] Events %s | [C] Crime %s | [T] Threats %s | [G] Pressure %s\n"),
        bShowEntities ? TEXT("On") : TEXT("Off"), MarkerFilter.GetBudget(), bShowEntityLabels ? TEXT("on") : TEXT("off"),
        bShowTerritory ? TEXT("on") : TEXT("off"), bShowSettlements ? TEXT("on") : TEXT("off"),
        bShowDens ? TEXT("on") : TEXT("off"), bShowRelationships ? TEXT("on") : TEXT("off"),
        bShowEvents ? EventFilterNames[EventFilter] : TEXT("off"),
        bShowCrime ? CrimeFilterNames[CrimeFilter] : TEXT("off"), bShowThreats ? ThreatFilterNames[ThreatFilter] : TEXT("off"),
        bShowPressure ? TEXT("on") : TEXT("off"));
}

void FGameplayDebuggerCategory_MythicLivingWorld::ObserveTier(const FMythicDebugEntity& Target, const APlayerController& Observer,
    const FMassEntityManager& Mass, const UMythicLivingWorldSubsystem& LW, FString* DistanceLabel) {
    const auto* Identity = Mass.IsEntityValid(Target.Mass) ? Mass.GetFragmentDataPtr<FMythicIdentityFragment>(Target.Mass) : nullptr;
    const bool bMassSubject = Identity && Identity->EntityId == Target.Id;
    const AActor* Body = Target.Actor.Get();
    const auto* Grid = LW.GetTerritoryGrid();
    const auto* Status = bMassSubject ? Mass.GetFragmentDataPtr<FMythicSignificanceFragment>(Target.Mass) : nullptr;
    double DistanceCm = 0.0;
    if (Body || (bMassSubject && Grid)) {
        bool bUsedAnchor = false;
        const FVector Position = Body ? Body->GetActorLocation()
            : MythicLivingWorldInspection::GetSimulatedPosition(*Identity, *Grid, &bUsedAnchor);
        const APawn* Pawn = Observer.GetPawn();
        DistanceCm = FVector::Dist2D(Pawn ? Pawn->GetActorLocation() : Observer.GetFocalLocation(), Position);
        if (DistanceLabel) {
            const TCHAR* Source = Body ? TEXT("body") : bUsedAnchor ? TEXT("Mass anchor") : TEXT("Mass cell center");
            *DistanceLabel = FString::Printf(TEXT(" | %s from you (%s, XY)"), *FormatObserverDistance(DistanceCm), Source);
            if (InspectionTopic == EMythicInspectionTopic::Spawn) {
                const APlayerController* Closest = nullptr;
                double NearestSq = TNumericLimits<double>::Max();
                int32 Observers = 0;
                for (auto It = Observer.GetWorld()->GetPlayerControllerIterator(); It; ++It) {
                    const APlayerController* Other = It->Get();
                    const APawn* OtherPawn = Other ? Other->GetPawn() : nullptr;
                    if (!OtherPawn) continue;
                    ++Observers;
                    const double RangeSq = FVector::DistSquared2D(OtherPawn->GetActorLocation(), Position);
                    if (RangeSq < NearestSq) {
                        Closest = Other;
                        NearestSq = RangeSq;
                    }
                }
                if (Closest && Observers > 1) {
                    const APlayerState* State = Closest->GetPlayerState<APlayerState>();
                    const FString NearestName = Closest == &Observer ? TEXT("you") : State
                        ? FString::Printf(TEXT("player %d"), State->GetPlayerId()) : TEXT("another player");
                    *DistanceLabel += FString::Printf(TEXT("\n{white}Nearest of %d players now | %s at %s"),
                        Observers, *NearestName, *FormatObserverDistance(FMath::Sqrt(NearestSq)));
                }
            }
        }
    }
    TierHistory.Observe(Target.Id, Status, Observer.GetWorld()->GetTimeSeconds(), DistanceCm, !Body);
}

void FGameplayDebuggerCategory_MythicLivingWorld::CollectInspector(APlayerController& OwnerPC, FMassEntityManager& Mass,
    const UMythicLivingWorldSubsystem& LW) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicLivingWorldDebug_Inspect);
    using namespace MythicLivingWorldInspection;
    if (bRefreshNearby) {
        bReticleMatches = false;
        PinnedRecord.Reset();
        const APawn* Pawn = OwnerPC.GetPawn();
        Nearby = FindNearby(Pawn ? Pawn->GetActorLocation() : OwnerPC.GetFocalLocation(), MarkerFilter, Mass, LW);
        NearbyIndex = Nearby.IsEmpty() ? INDEX_NONE : 0;
        Pinned = Nearby.IsEmpty() ? FMythicDebugEntity{} : Nearby[0];
        bRefreshNearby = false;
    }
    UpdateDecisionWatch(*OwnerPC.GetWorld());
    if (PinnedRecord.IsSet()) {
        const auto& Record = PinnedRecord.GetValue();
        FString Title = FString::Printf(TEXT("LivingWorld | Inspect | %s"), *Record.RecordLabel);
        FString Header = FString::Printf(TEXT("{white}Marker snapshot | %s\n"), *Record.Position.ToCompactString());
        if (!Nearby.IsEmpty()) Header += FString::Printf(TEXT("{white}[Backslash] Reticle matches (%d)\n"), Nearby.Num());
        SetPanelText(Title, Header + TEXT("\n") + Record.RecordDetail + TEXT("\n") + ControlsSummary());
        return;
    }

    const bool bPinned = Pinned.IsSet();
    FMythicDebugEntity Target;
    if (bPinned) {
        Target = Resolve(Pinned, Mass, LW);
        const auto* Registry = LW.GetPersistentNPCRegistry();
        if (!Target.Actor.IsValid() && LastBodyLocation.IsSet() && LastTarget.Id == Pinned.Id && Pinned.Id.IsValid()
            && Registry && Registry->IsPermaDead(Pinned.Id)) {
            if (const auto* Corpses = OwnerPC.GetWorld()->GetSubsystem<UMythicCorpseHazardSubsystem>()) {
                TArray<AMythicCorpse*> Candidates;
                Corpses->GetCorpsesNear(LastBodyLocation.GetValue(), 1500.f, Candidates);
                for (AMythicCorpse* Corpse : Candidates) {
                    if (IsValid(Corpse) && Corpse->GetSourceEntityId() == Pinned.Id) {
                        Pinned = FromActor(Corpse, Mass);
                        Target = Pinned;
                        break;
                    }
                }
            }
            LastBodyLocation.Reset();
        }
    }
    if (const AActor* Actor = Target.Actor.Get()) {
        LastBodyLocation = Actor->GetActorLocation();
    } else if (Target.Id != LastTarget.Id) {
        LastBodyLocation.Reset();
    }
    LastTarget = Target;
    FString DistanceLabel;
    ObserveTier(Target, OwnerPC, Mass, LW, &DistanceLabel);
    FString Title = InspectionTopic == EMythicInspectionTopic::Spawn ? TEXT("LivingWorld | Watch tier and spawn")
        : FString::Printf(TEXT("LivingWorld | Inspect | %s"), TopicName(InspectionTopic));
    FString Header;
    if (!Nearby.IsEmpty()) Header += FString::Printf(TEXT("{white}[Backslash] %s (%d/%d)\n"),
        bReticleMatches ? TEXT("Reticle matches") : TEXT("Radius matches"), NearbyIndex + 1, Nearby.Num());
    if (!Target.IsSet()) {
        SetPanelText(Title, Header + TEXT("{grey}No subject selected. Aim at a world object or a displayed marker and press I.\n") + ControlsSummary());
        return;
    }
    Header += FString::Printf(TEXT("{yellow}%s{white} %s%s\n"), bPinned ? TEXT("Pinned") : TEXT("Focus"), *Describe(Target, Mass, LW), *DistanceLabel);
    FString Detail = ReadTopic(InspectionTopic, Target, Mass, LW);
    if (InspectionTopic == EMythicInspectionTopic::Spawn && DecisionHistory) {
        const auto& Events = DecisionHistory->GetEvents();
        Header += TEXT("\n{cyan}Latest server decision\n");
        if (Events.IsEmpty()) Header += TEXT("{white}Watching for a change.\n");
        for (int32 Index = Events.Num() - 1; Index >= 0; --Index) {
            const auto& Event = Events[Index];
            if (Index == Events.Num() - 2) Detail += TEXT("\n{cyan}Earlier server decisions | newest first\n");
            FString& Section = Index == Events.Num() - 1 ? Header : Detail;
            Section += FString::Printf(TEXT("{white}#%u %.2fs  %s | %s\n"), Event.Sequence, Event.Time, *Event.Source, *Event.Description);
        }
    }
    if (InspectionTopic == EMythicInspectionTopic::Spawn && !TierHistory.Samples.IsEmpty()) {
        Detail += TEXT("\n{cyan}Observed tiers and distance | up to 4 Hz | newest first\n");
        for (int32 Index = TierHistory.Samples.Num() - 1; Index >= 0; --Index) {
            const auto& Sample = TierHistory.Samples[Index];
            Detail += FString::Printf(TEXT("{white}%.1fs  T%d  score %.2f  %s%s from you\n"), Sample.WorldTime,
                static_cast<int32>(Sample.Tier), Sample.Score, Sample.bMassPosition ? TEXT("~") : TEXT(""),
                *FormatObserverDistance(Sample.DistanceCm));
        }
    }
    if (InspectionTopic == EMythicInspectionTopic::Law && Target.Id.IsValid()) {
        if (const auto* Events = OwnerPC.GetWorld()->GetSubsystem<UMythicActionEventSubsystem>()) {
            const auto Decisions = Events->GetRecentFactionLawDecisions();
            for (int32 Index = Decisions.Num() - 1; Index >= 0; --Index) {
                if (Decisions[Index].SubjectEntityId == Target.Id) {
                    Detail += FString::Printf(TEXT("{white}Law %s | %s\n"), *Decisions[Index].ActionTag.ToString(),
                        *DescribeFactionLaw(Decisions[Index], LW.GetFactionDatabase()));
                }
            }
            const auto Incidents = Events->GetRecentViolenceDecisions();
            for (int32 Index = Incidents.Num() - 1; Index >= 0; --Index) {
                if (Incidents[Index].SubjectEntityId == Target.Id) {
                    Detail += FString::Printf(TEXT("{white}Violence | %s\n"), *DescribeViolence(Incidents[Index]));
                }
            }
        }
        if (const auto* Threats = OwnerPC.GetWorld()->GetSubsystem<UMythicPublicThreatSubsystem>()) {
            for (const auto& Resolution : Threats->GetRecentDefenseResolutions()) {
                if (Resolution.ThreatEntityId == Target.Id) {
                    Detail += FString::Printf(TEXT("{white}Public threat | %s | %s\n"),
                        Resolution.Source == EMythicPublicThreatSource::Scripted ? TEXT("authored") : TEXT("harm to resident"),
                        *DescribePublicDefense(Resolution));
                }
            }
        }
        if (const auto* Fabric = LW.GetCausalFabric()) {
            for (const auto& Event : Fabric->GetRecentEvents(64)) {
                if (Event.PerpEntityId == Target.Id || Event.VictimEntityId == Target.Id) {
                    Detail += FString::Printf(TEXT("{white}Event #%u (parent #%u) | %s | cell (%d,%d) | %.1fs\n"),
                        Event.EventId, Event.ParentEventId, *Event.EventTag.ToString(), Event.Cell.X, Event.Cell.Y, Event.WorldTime);
                }
            }
        }
    }
    if (Detail.IsEmpty()) {
        Detail = TEXT("{grey}No matching records in the recent server history.\n");
    }
    if (const AActor* Actor = Target.Actor.Get()) {
        AddShape(FGameplayDebuggerShape::MakeCircle(Actor->GetActorLocation() + FVector(0, 0, 15), FVector::UpVector, 45.f, FColor::Cyan));
        if (const auto* Corpse = Cast<AMythicCorpse>(Actor); Corpse && InspectionTopic == EMythicInspectionTopic::Body) {
            DataPack.CorpseIncident = Corpse->GetDeathIncidentId();
            if (const auto* Motion = Corpse->GetDeathMotion()) {
                const FVector Origin = Corpse->GetActorLocation() + FVector(0, 0, 45);
                AddWorldShape(Origin + FVector(Motion->FallDirection) * 57.5f, FGameplayDebuggerShape::MakeSegment(Origin, Origin + FVector(Motion->FallDirection) * 115.f,
                    3.f, FColor::Cyan, TEXT("fall direction")));
            }
        }
    }
    DataPack.bLocalInput = InspectionTopic == EMythicInspectionTopic::Abilities;
    SetPanelText(Title, Header + TEXT("\n") + Detail + ControlsSummary());
}

void FGameplayDebuggerCategory_MythicLivingWorld::CollectData(APlayerController *OwnerPC, AActor *DebugActor) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicLivingWorldDebug_Collect);
    WorldLabels.Entries.Reset();
    PickMarkers.Reset();
    DataPack.CorpseIncident.Invalidate();
    DataPack.bLocalInput = false;
    DataPack.bLocalWildlife = false;
    UWorld *World = OwnerPC ? OwnerPC->GetWorld() : nullptr;
    if (!World) {
        return;
    }

    UMassEntitySubsystem *MassSub = World->GetSubsystem<UMassEntitySubsystem>();
    UMythicLivingWorldSubsystem *LW =
        OwnerPC->GetGameInstance() ? OwnerPC->GetGameInstance()->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
    UMythicTerritoryGrid *Grid = LW ? LW->GetTerritoryGrid() : nullptr;
    if (!MassSub || !LW || !Grid) {
        SetPanelText(TEXT("LivingWorld"), TEXT("{red}LivingWorld and Mass require a running game or PIE world."));
        return;
    }
    FMassEntityManager &EM = MassSub->GetMutableEntityManager();
    if (!bShowInspector || bShowHelp) {
        UpdateDecisionWatch(*World);
        if (Pinned.IsSet()) {
            ObserveTier(MythicLivingWorldInspection::Resolve(Pinned, EM, *LW), *OwnerPC, EM, *LW);
        }
    }
    if (bShowHelp) {
        SetPanelText(TEXT("LivingWorld | Controls"), ControlsSummary());
        return;
    }

    UpdateFocusFilters(EM, *LW);
    if (bShowInspector && !(bShowEntities || bShowTerritory || bShowSettlements || bShowEvents || bShowCrime
        || bShowThreats || bShowPressure || bShowDens || bShowRelationships)) {
        CollectInspector(*OwnerPC, EM, *LW);
        return;
    }

    const UMythicFactionDatabase *FDB = LW->GetFactionDatabase();
    const UMythicLivingWorldSettings *Settings = LW->GetSettings();

    const float PromoteT0 = Settings ? Settings->PromotionThreshold : 0.7f;
    const float PromoteT2 = Settings ? Settings->Tier2PromotionThreshold : 0.9f;
    const float ProxW = Settings ? Settings->ProximityWeight : 0.4f;
    const float HystM = Settings ? Settings->SignificanceHysteresisMargin : 0.1f;

    const double WorldTime = World->GetTimeSeconds();
    const APawn* PlayerPawn = OwnerPC->GetPawn();
    const FVector ObserverLocation = PlayerPawn ? PlayerPawn->GetActorLocation() : OwnerPC->GetFocalLocation();

    FMythicCellCoord PlayerCell;
    bool bHasPlayerCell = false;
    if (const APawn *Pawn = OwnerPC->GetPawn()) {
        PlayerCell = Grid->WorldToCell(Pawn->GetActorLocation());
        bHasPlayerCell = true;
    }

    const float GroundTraceAnchorZ = (OwnerPC && OwnerPC->GetPawn()) ? OwnerPC->GetPawn()->GetActorLocation().Z : 0.0f;
    TMap<FMythicCellCoord, float> GroundZCache;
    auto GroundCell = [World, Grid, GroundTraceAnchorZ, &GroundZCache](const FMythicCellCoord &Cell) -> FVector {
        FVector P = Grid->CellToWorld(Cell);
        if (const float *Cached = GroundZCache.Find(Cell)) {
            P.Z = *Cached;
            return P;
        }
        float GroundZ = GroundTraceAnchorZ;
        if (World) {
            FHitResult Hit;
            const FVector Start(P.X, P.Y, GroundTraceAnchorZ + 50000.0f);
            const FVector End(P.X, P.Y, GroundTraceAnchorZ - 50000.0f);
            static const FName GroundTraceTag(TEXT("MythicLWDebugGround"));
            FCollisionQueryParams Q(GroundTraceTag, false);
            if (World->LineTraceSingleByChannel(Hit, Start, End, ECC_WorldStatic, Q)) {
                GroundZ = Hit.ImpactPoint.Z;
            }
        }
        GroundZCache.Add(Cell, GroundZ);
        P.Z = GroundZ;
        return P;
    };

    TSharedPtr<FMassEntityManager> EMPtr = TSharedPtr<FMassEntityManager>(&EM, [](FMassEntityManager *) {});

    int32 ShapesDrawn = 0;
    const auto RememberMarker = [&](const FVector& Position, FString Label, FString DetailText,
        TConstArrayView<FVector> Path = {}) {
        auto& Pick = PickMarkers.AddDefaulted_GetRef();
        Pick.Position = Position;
        Pick.RecordLabel = MoveTemp(Label);
        Pick.RecordDetail = MoveTemp(DetailText);
        Pick.Path.Append(Path.GetData(), Path.Num());
    };

    FString Header;
    FString Detail;

    Header += TEXT("{cyan}Simulation\n");
    const FMythicEntityId InspectedId = Pinned.IsSet() ? Pinned.Id
        : MythicLivingWorldInspection::FromActor(DebugActor, EM).Id;
    const UMythicActionEventSubsystem *ActionEvents = World->GetSubsystem<UMythicActionEventSubsystem>();
    const UMythicPublicThreatSubsystem *PublicThreats = World->GetSubsystem<UMythicPublicThreatSubsystem>();
    Header += FString::Printf(TEXT("{white}System: %s   "), LW->IsSystemActive() ? TEXT("{green}ACTIVE{white}") : TEXT("{red}inactive{white}"));
    if (const UMythicCausalFabric *Fabric = LW->GetCausalFabric()) {
        Header += FString::Printf(TEXT("Fabric cap: {yellow}%d{white}   "), Fabric->GetCapacity());
    }
    if (FDB) {
        Header += FString::Printf(TEXT("Factions: {yellow}%d{white}/{grey}%d{white}"), FDB->GetActiveFactionCount(), FDB->GetMaxFactions());
    }
    Header += TEXT("\n");

    if (UMythicEnvironmentSubsystem *Env = OwnerPC->GetGameInstance() ? OwnerPC->GetGameInstance()->GetSubsystem<UMythicEnvironmentSubsystem>() : nullptr) {
        if (AMythicEnvironmentController *Ctrl = Env->GetEnvironmentController()) {
            const FTimespan Ts = Ctrl->GetTimespan();
            const FGameplayTag WeatherTag = Env->GetWeather();
            Header += FString::Printf(TEXT("{white}Clock: {yellow}Y%d M%d (%s) D%d %02d:%02d{white}  %s  Weather: {yellow}%s{white}\n"),
                                      GetYear(Ts), GetMonthOfYear(Ts), SeasonToString(Env->GetSeason()), GetDayOfMonth(Ts),
                                      Ts.GetHours(), Ts.GetMinutes(), DayTimeToString(Env->GetDayTime()),
                                      WeatherTag.IsValid() ? *WeatherTag.ToString() : TEXT("(none)"));
        }
    }

    struct FRepresentationTotals {
        int32 Tiers[4] = {};
        int32 Count = 0;
        int32 Hydrated = 0;
        int32 Dirty = 0;
        int32 ActiveBodies = 0;
    };
    struct FMassRepresentation {
        FMassEntityHandle Entity;
        FMythicCellCoord Cell;
        FVector Location = FVector::ZeroVector;
        double DistanceSquared = 0.0;
        float Score = 0.0f;
        EMythicSignificanceTier Tier = EMythicSignificanceTier::Tier0_Ambient;
        EMythicBodyAdmissionStage Stage = EMythicBodyAdmissionStage::None;
        bool bHasRegisteredBody = false;
        bool bActiveBody = false;
        bool bUsesSpawnAnchor = false;
    };
    struct FMassEntityMarker {
        FMassRepresentation Representation;
        FName Role;
        uint8 SpeciesId = 0;
        uint16 PackId = 0;
        bool bCreature = false;
    };
    struct FNearbyCreature {
        FMythicCellCoord Cell;
        FMythicCreatureFragment Species;
        double DistanceSquared = 0.0;
        bool bEmbodied = false;
        EMythicBodyAdmissionStage Stage = EMythicBodyAdmissionStage::None;
    };
    struct FDenMarker {
        FMythicCellCoord Cell;
        double DistanceSquared;
        int32 Radius;
    };

    FRepresentationTotals HumanoidTotals;
    FRepresentationTotals CreatureTotals;
    int32 Phase[5] = {};
    int32 SpeciesCounts[256] = {};
    float MaxAmbient = 0.0f;
    int32 SpyCount = 0;
    int32 VisGroupCount = 0;
    uint32 SumRelevantEvents = 0;
    TMap<FName, int32> RoleCounts;
    TMap<FMassEntityHandle, FMythicCellCoord> EntityCellMap;
    TArray<FNearbyCreature, TInlineAllocator<MaxCreatureDetailRows>> NearbyCreatures;
    const auto CreatureIsFarther = [](const FNearbyCreature& A, const FNearbyCreature& B) {
        return A.bEmbodied != B.bEmbodied ? !A.bEmbodied : A.DistanceSquared > B.DistanceSquared;
    };
    const auto DenIsFarther = [](const FDenMarker& A, const FDenMarker& B) { return A.DistanceSquared > B.DistanceSquared; };
    TArray<FDenMarker> NearestDens;
    TSet<FMythicCellCoord> SelectedDens;
    int32 MatchingTiers[4] = {};
    int32 MatchingKinds[2] = {};
    const int32 MarkerBudget = bShowEntities
        ? FMath::Clamp(MarkerFilter.GetBudget(), 0, FMath::Max(0, GMaxShapes - ShapesDrawn)) : 0;
    TMythicDebugPopulationSample<FMassEntityMarker> PopulationSample(MarkerBudget, MarkerPage);

    const auto DescribeRepresentation = [](const FMassRepresentation &View) {
        const TCHAR *Body = View.bActiveBody ? TEXT("active body")
            : View.bHasRegisteredBody ? TEXT("inactive body") : TEXT("no body");
        return FString::Printf(TEXT("T%d %.2f | %s | %s"), static_cast<int32>(View.Tier), View.Score, Body,
            AdmissionStageName(View.Stage));
    };
    const auto IsInspectedEntity = [&](const FMythicIdentityFragment &Identity) {
        return InspectedId.IsValid() && Identity.EntityId == InspectedId;
    };
    const auto CollectRepresentation = [&](FRepresentationTotals &Totals, FMassEntityHandle Entity,
        const FMythicIdentityFragment &Identity, const FMythicSignificanceFragment &Sig, bool bHydrated) {
        ++Totals.Count;
        ++Totals.Tiers[FMath::Clamp(static_cast<int32>(Sig.Tier), 0, 3)];
        Totals.Hydrated += bHydrated;
        Totals.Dirty += Sig.bDirty;
        SumRelevantEvents += Sig.RelevantEventCount;
        if (Sig.Tier == EMythicSignificanceTier::Tier0_Ambient) {
            MaxAmbient = FMath::Max(MaxAmbient, Sig.Score);
        }

        const AMythicNPCCharacter *Body = bShowEntities || bShowDens || ActiveDetail == 8 || Sig.Tier >= EMythicSignificanceTier::Tier2_Cognitive
            || Sig.BodyAdmissionStage == EMythicBodyAdmissionStage::Active || IsInspectedEntity(Identity)
            ? LW->FindEmbodiedActor(Entity) : nullptr;
        const bool bActiveBody = Body && !Body->IsHidden() && Body->GetActorEnableCollision();
        Totals.ActiveBodies += bActiveBody;
        if (bShowRelationships) {
            EntityCellMap.Add(Entity, Identity.Cell);
        }
        bool bUsesAnchor = false;
        const FVector Location = Body ? Body->GetActorLocation()
            : MythicLivingWorldInspection::GetSimulatedPosition(Identity, *Grid, &bUsesAnchor);
        return FMassRepresentation{Entity, Identity.Cell, Location,
            FVector::DistSquaredXY(Location, ObserverLocation),
            Sig.Score, Sig.Tier, Sig.BodyAdmissionStage, Body != nullptr, bActiveBody, bUsesAnchor};
    };
    const auto AppendInspectedRepresentation = [&](const FMassRepresentation &View, const FString &Description) {
        Header += FString::Printf(TEXT("{white}  Mass %d:%d cell (%d,%d) %s | %s\n"),
            View.Entity.Index, View.Entity.SerialNumber, View.Cell.X, View.Cell.Y, *Description,
            *DescribeRepresentation(View));
    };
    const auto QueueEntityMarker = [&](FMassEntityMarker Marker) {
        const auto& View = Marker.Representation;
        if (!MarkerFilter.Matches(Marker.bCreature, View.Tier, View.DistanceSquared, View.bActiveBody)) {
            return;
        }
        ++MatchingTiers[FMath::Clamp(static_cast<int32>(View.Tier), 0, 3)];
        ++MatchingKinds[static_cast<int32>(Marker.bCreature)];
        PopulationSample.Add(Marker, View.DistanceSquared, View.Entity.Index, Marker.bCreature,
            static_cast<uint8>(View.Tier), View.bActiveBody);
    };

    int32 DebugPedCount = 0;
    int32 DebugPedRows = 0;
    FString DebugPedDetail;
    const auto RecordDebugPed = [&](const FMassRepresentation &View, const FVector &Anchor, const TCHAR *Kind) {
        ++DebugPedCount;
        if (bShowEntities && DebugPedRows < 6 && IsWithinMarkerRange(Anchor, ObserverLocation)) {
            DebugPedDetail += FString::Printf(TEXT("{cyan}  %s{white} at %s | %s\n"), Kind,
                *Anchor.ToCompactString(), *DescribeRepresentation(View));
            ++DebugPedRows;
        }
    };
    {
        FMassEntityQuery Q(EMPtr);
        Q.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
        Q.AddRequirement<FMythicSignificanceFragment>(EMassFragmentAccess::ReadOnly);
        Q.AddRequirement<FMythicScheduleFragment>(EMassFragmentAccess::ReadOnly);
        Q.AddTagRequirement<FMythicNPCTag>(EMassFragmentPresence::All);
        FMassExecutionContext Ctx(EM);
        Q.ForEachEntityChunk(Ctx, [&](FMassExecutionContext &C) {
            const bool bDebugPeds = C.DoesArchetypeHaveTag<FMythicDebugPedTag>();
            const bool bHydrated = C.DoesArchetypeHaveTag<FMythicHydratedTag>();
            const auto Identities = C.GetFragmentView<FMythicIdentityFragment>();
            const auto Significance = C.GetFragmentView<FMythicSignificanceFragment>();
            const auto Schedules = C.GetFragmentView<FMythicScheduleFragment>();
            for (int32 Index = 0; Index < C.GetNumEntities(); ++Index) {
                const FMythicIdentityFragment &Identity = Identities[Index];
                const FMassRepresentation View = CollectRepresentation(HumanoidTotals, C.GetEntity(Index), Identity,
                    Significance[Index], bHydrated);
                const EMythicSchedulePhase SchedulePhase = Schedules[Index].Phase;
                ++Phase[FMath::Clamp(static_cast<int32>(SchedulePhase), 0, 4)];
                if (bDebugPeds) {
                    RecordDebugPed(View, Identity.SpawnOverridePos, *Identity.RoleTag.ToString());
                }
                if (IsInspectedEntity(Identity)) {
                    AppendInspectedRepresentation(View, FString::Printf(TEXT("%s faction %d %s"),
                        *Identity.RoleTag.ToString(), Identity.Faction.Index, PhaseToString(SchedulePhase)));
                }
                SpyCount += Identity.IsSpy();
                VisGroupCount += Identity.VisibilityGroup != 0;
                if (Identity.RoleTag.IsValid()) {
                    ++RoleCounts.FindOrAdd(Identity.RoleTag.GetTagName());
                }
                if (MarkerBudget && MarkerFilter.MatchesProfile(Identity.RoleTag.GetTagName(), INDEX_NONE, Identity.Faction)) {
                    QueueEntityMarker({View, Identity.RoleTag.GetTagName()});
                }
            }
        });
    }
    {
        FMassEntityQuery Q(EMPtr);
        Q.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
        Q.AddRequirement<FMythicCreatureFragment>(EMassFragmentAccess::ReadOnly);
        Q.AddRequirement<FMythicSignificanceFragment>(EMassFragmentAccess::ReadOnly);
        Q.AddTagRequirement<FMythicCreatureTag>(EMassFragmentPresence::All);
        FMassExecutionContext Ctx(EM);
        Q.ForEachEntityChunk(Ctx, [&](FMassExecutionContext &C) {
            const bool bDebugPeds = C.DoesArchetypeHaveTag<FMythicDebugPedTag>();
            const bool bHydrated = C.DoesArchetypeHaveTag<FMythicHydratedTag>();
            const auto Identities = C.GetFragmentView<FMythicIdentityFragment>();
            const auto Creatures = C.GetFragmentView<FMythicCreatureFragment>();
            const auto Significance = C.GetFragmentView<FMythicSignificanceFragment>();
            for (int32 Index = 0; Index < C.GetNumEntities(); ++Index) {
                const FMythicIdentityFragment &Identity = Identities[Index];
                const FMythicCreatureFragment &Creature = Creatures[Index];
                const FMassRepresentation View = CollectRepresentation(CreatureTotals, C.GetEntity(Index), Identity,
                    Significance[Index], bHydrated);
                ++SpeciesCounts[Creature.SpeciesId];
                if (bDebugPeds) {
                    RecordDebugPed(View, Identity.SpawnOverridePos, *SpeciesIdToName(*LW, Creature.SpeciesId));
                }
                if (IsInspectedEntity(Identity)) {
                    AppendInspectedRepresentation(View, FString::Printf(TEXT("species %s pack %d | ecology %.2f herd %.2f"),
                        *SpeciesIdToName(*LW, Creature.SpeciesId), Creature.PackId, Creature.EcologicalPressure, Creature.HerdThreat));
                }
                const bool bCreatureMatches = MarkerFilter.MatchesKind(true) && MarkerFilter.MatchesTier(View.Tier)
                    && MarkerFilter.MatchesBody(View.bActiveBody) && MarkerFilter.MatchesProfile(NAME_None, Creature.SpeciesId, Identity.Faction);
                if (!bShowInspector && ActiveDetail == 8 && bCreatureMatches && MarkerFilter.MatchesDistance(View.DistanceSquared)) {
                    const FNearbyCreature Candidate{Identity.Cell, Creature, View.DistanceSquared, View.bActiveBody, View.Stage};
                    if (NearbyCreatures.Num() < MaxCreatureDetailRows) {
                        NearbyCreatures.HeapPush(Candidate, CreatureIsFarther);
                    } else if (CreatureIsFarther(NearbyCreatures.HeapTop(), Candidate)) {
                        NearbyCreatures.HeapPopDiscard(CreatureIsFarther, EAllowShrinking::No);
                        NearbyCreatures.HeapPush(Candidate, CreatureIsFarther);
                    }
                }
                if (bShowDens && bCreatureMatches && !Creature.IsDomestic() && !SelectedDens.Contains(Creature.DenCell)) {
                    const double DenDistance = FVector::DistSquaredXY(ObserverLocation, Grid->CellToWorld(Creature.DenCell));
                    if (MarkerFilter.MatchesDistance(DenDistance) && (NearestDens.Num() < MarkerFilter.GetBudget()
                        || DenDistance < NearestDens.HeapTop().DistanceSquared)) {
                        if (NearestDens.Num() == MarkerFilter.GetBudget()) {
                            SelectedDens.Remove(NearestDens.HeapTop().Cell);
                            NearestDens.HeapPopDiscard(DenIsFarther, EAllowShrinking::No);
                        }
                        NearestDens.HeapPush(FDenMarker{Creature.DenCell, DenDistance,
                            FMath::Max(1, static_cast<int32>(Creature.TerritorialRadius))}, DenIsFarther);
                        SelectedDens.Add(Creature.DenCell);
                    }
                }
                if (MarkerBudget && MarkerFilter.MatchesProfile(NAME_None, Creature.SpeciesId, Identity.Faction)) {
                    QueueEntityMarker({View, NAME_None, Creature.SpeciesId, Creature.PackId, true});
                }
            }
        });
    }

    NearbyCreatures.Sort([&](const FNearbyCreature& A, const FNearbyCreature& B) { return CreatureIsFarther(B, A); });
    TArray<FMassEntityMarker> EntityMarkers;
    PopulationSample.Finish(EntityMarkers, &MarkerPage);
    struct FMarkerGroup {
        const FMassEntityMarker* First = nullptr;
        int32 Count = 0;
        uint8 TierMask = 0;
        uint8 KindMask = 0;
        bool bSameProfile = true;
        bool bAnyBody = false;
    };
    TMap<FVector, FMarkerGroup> EntityGroups;
    EntityGroups.Reserve(EntityMarkers.Num());
    for (const FMassEntityMarker &Marker : EntityMarkers) {
        const FMassRepresentation &View = Marker.Representation;
        const FVector Position = View.bHasRegisteredBody || View.bUsesSpawnAnchor ? View.Location : GroundCell(View.Cell);
        const FVector MarkerPosition = Position + FVector(0.0f, 0.0f, View.bActiveBody ? 55.0 : 120.0);
        FMarkerGroup& Group = EntityGroups.FindOrAdd(MarkerPosition);
        if (!Group.First) Group.First = &Marker;
        Group.bSameProfile &= Group.First->bCreature == Marker.bCreature && Group.First->Role == Marker.Role
            && Group.First->SpeciesId == Marker.SpeciesId;
        Group.TierMask |= 1u << static_cast<uint8>(View.Tier);
        Group.KindMask |= Marker.bCreature ? 2 : 1;
        Group.bAnyBody |= View.bActiveBody;
        ++Group.Count;
        auto& Pick = PickMarkers.AddDefaulted_GetRef();
        Pick.Position = MarkerPosition;
        Pick.Entity.Id = EM.GetFragmentDataChecked<FMythicIdentityFragment>(View.Entity).EntityId;
        Pick.Entity.Mass = View.Entity;
    }
    for (const auto& Pair : EntityGroups) {
        const FMarkerGroup& Group = Pair.Value;
        FString Label;
        if (bShowEntityLabels) {
            if (Group.bSameProfile) {
                Label = Group.First->bCreature ? SpeciesIdToName(*LW, Group.First->SpeciesId) : TagNameLeaf(Group.First->Role);
                if (Group.Count > 1) Label += FString::Printf(TEXT(" (%d)"), Group.Count);
            } else {
                const TCHAR* Kind = Group.KindMask == 1 ? TEXT("humanoids") : Group.KindMask == 2 ? TEXT("creatures") : TEXT("entities");
                Label = FString::Printf(TEXT("%d %s"), Group.Count, Kind);
            }
            Label += TEXT(" |");
            for (uint8 Tier = 0; Tier < 4; ++Tier) {
                if (Group.TierMask & (1u << Tier)) Label += FString::Printf(TEXT(" T%d"), Tier);
            }
        }
        const FColor Color = Group.bAnyBody ? FColor::Green : Group.TierMask > 1 ? FColor::Yellow : FColor::Silver;
        AddWorldLabel(Pair.Key, Color, MoveTemp(Label), true);
        ++ShapesDrawn;
    }
    if (DebugPedCount > 0) {
        Header += FString::Printf(TEXT("{white}Factory peds {cyan}%d{white}\n%s"), DebugPedCount, *DebugPedDetail);
    }

    int32 SoldierCount = 0;
    int32 TravelerCount = 0;
    TMap<uint8, int32> SoldiersByFaction;
    {
        FMassEntityQuery Q(EMPtr);
        Q.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
        Q.AddTagRequirement<FMythicSoldierTag>(EMassFragmentPresence::All);
        FMassExecutionContext Ctx(EM);
        Q.ForEachEntityChunk(Ctx, [&](FMassExecutionContext &C) {
            const int32 N = C.GetNumEntities();
            const TConstArrayView<FMythicIdentityFragment> IdView = C.GetFragmentView<FMythicIdentityFragment>();
            for (int32 i = 0; i < N; ++i) {
                ++SoldierCount;
                if (IdView[i].Faction.IsValid()) {
                    ++SoldiersByFaction.FindOrAdd(IdView[i].Faction.Index);
                }
            }
        });
    }
    {
        FMassEntityQuery Q(EMPtr);
        Q.AddTagRequirement<FMythicTravelerTag>(EMassFragmentPresence::All);
        TravelerCount = Q.GetNumMatchingEntities();
    }

    int32 GroupMemberCount = 0;
    int32 GroupLeaderCount = 0;
    TSet<uint32> ActiveGroupIds;
    TMap<FName, int32> GroupMembersByActivity;
    {
        FMassEntityQuery Q(EMPtr);
        Q.AddRequirement<FMythicGroupFragment>(EMassFragmentAccess::ReadOnly);
        Q.AddTagRequirement<FMythicGroupMemberTag>(EMassFragmentPresence::All);
        FMassExecutionContext Ctx(EM);
        Q.ForEachEntityChunk(Ctx, [&](FMassExecutionContext &C) {
            const int32 N = C.GetNumEntities();
            const TConstArrayView<FMythicGroupFragment> GrView = C.GetFragmentView<FMythicGroupFragment>();
            for (int32 i = 0; i < N; ++i) {
                ++GroupMemberCount;
                if (GrView[i].bIsLeader) {
                    ++GroupLeaderCount;
                }
                if (GrView[i].GroupId != 0) {
                    ActiveGroupIds.Add(GrView[i].GroupId);
                }
                if (GrView[i].ActivityTag.IsValid()) {
                    ++GroupMembersByActivity.FindOrAdd(GrView[i].ActivityTag.GetTagName());
                }
            }
        });
    }
    const int32 ActiveGroupCount = ActiveGroupIds.Num();
    const int32 MaxActiveGroups = Settings ? Settings->MaxActiveGroups : 0;

    int32 CognitiveTagCount = 0;
    int32 EncOwnedTagCount = 0;
    int32 SpawnReqTagCount = 0;
    int32 DespawnReqTagCount = 0;
    {
        FMassEntityQuery Q(EMPtr);
        Q.AddTagRequirement<FMythicCognitiveTag>(EMassFragmentPresence::All);
        CognitiveTagCount = Q.GetNumMatchingEntities();
    }
    {
        FMassEntityQuery Q(EMPtr);
        Q.AddTagRequirement<FMythicEncounterEntityTag>(EMassFragmentPresence::All);
        EncOwnedTagCount = Q.GetNumMatchingEntities();
    }
    {
        FMassEntityQuery Q(EMPtr);
        Q.AddTagRequirement<FMythicActorSpawnRequestTag>(EMassFragmentPresence::All);
        SpawnReqTagCount = Q.GetNumMatchingEntities();
    }
    {
        FMassEntityQuery Q(EMPtr);
        Q.AddTagRequirement<FMythicActorDespawnRequestTag>(EMassFragmentPresence::All);
        DespawnReqTagCount = Q.GetNumMatchingEntities();
    }

    struct FNearbyHydrated {
        FMassEntityHandle Handle;
        FMythicCellCoord Cell;
        FVector Location = FVector::ZeroVector;
        double DistanceSquared = 0.;
        EMythicSignificanceTier Tier = EMythicSignificanceTier::Tier1_Reactive;
        float Score = 0.0f;
        FString Role;
        int32 DomChannel = 0;
        float DomValue = 0.0f;
        bool bDespaired = false;
        int32 DomVent = 0;
        float DomVentValue = 0.0f;
        int32 FragEdges = 0;
        bool bHasMetPlayer = false;
        int32 FightTarget = INDEX_NONE;
        double LastEventTime = 0.0;
    };
    TArray<FNearbyHydrated> NearbyHydrated;
    const auto HydratedIsFarther = [](const FNearbyHydrated& A, const FNearbyHydrated& B) {
        return A.DistanceSquared > B.DistanceSquared;
    };
    const bool bReadHydrated = bShowRelationships || (!bShowInspector && ActiveDetail == 3);
    int32 PressureMarkers = 0;
    int32 DespairedCount = 0;
    int32 MobOnPlayerCount = 0;
    {
        FMassEntityQuery Q(EMPtr);
        Q.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
        Q.AddRequirement<FMythicSignificanceFragment>(EMassFragmentAccess::ReadOnly);
        Q.AddRequirement<FMythicPsychodynamicFragment>(EMassFragmentAccess::ReadOnly);
        Q.AddRequirement<FMythicPersonalityFragment>(EMassFragmentAccess::ReadOnly);
        Q.AddRequirement<FMythicSocialFragment>(EMassFragmentAccess::ReadOnly);
        Q.AddTagRequirement<FMythicHydratedTag>(EMassFragmentPresence::All);
        FMassExecutionContext Ctx(EM);
        Q.ForEachEntityChunk(Ctx, [&](FMassExecutionContext &C) {
            const int32 N = C.GetNumEntities();
            const TConstArrayView<FMythicIdentityFragment> IdView = C.GetFragmentView<FMythicIdentityFragment>();
            const TConstArrayView<FMythicSignificanceFragment> SigView = C.GetFragmentView<FMythicSignificanceFragment>();
            const TConstArrayView<FMythicPsychodynamicFragment> PsyView = C.GetFragmentView<FMythicPsychodynamicFragment>();
            const TConstArrayView<FMythicPersonalityFragment> PerView = C.GetFragmentView<FMythicPersonalityFragment>();
            const TConstArrayView<FMythicSocialFragment> SocView = C.GetFragmentView<FMythicSocialFragment>();
            for (int32 i = 0; i < N; ++i) {
                float Sum = 0.0f;
                int32 Dom = 0;
                if (PsyView[i].bDespaired) {
                    ++DespairedCount;
                }
                if (PsyView[i].FightTargetEntity != INDEX_NONE) {
                    ++MobOnPlayerCount;
                }
                if (!bReadHydrated && !bShowPressure) {
                    continue;
                }
                for (int32 c = 0; c < PressureChannelCount; ++c) {
                    Sum += PsyView[i].Pressure[c];
                    if (PsyView[i].Pressure[c] > PsyView[i].Pressure[Dom]) {
                        Dom = c;
                    }
                }
                const bool bPressureCandidate = bShowPressure && ShapesDrawn < GMaxShapes && PressureMarkers < MarkerFilter.GetBudget() && Sum > .05f;
                if ((!bPressureCandidate && !bReadHydrated) || !MarkerFilter.MatchesKind(false)
                    || !MarkerFilter.MatchesTier(SigView[i].Tier)
                    || !MarkerFilter.MatchesProfile(IdView[i].RoleTag.GetTagName(), INDEX_NONE, IdView[i].Faction)) {
                    continue;
                }
                const AMythicNPCCharacter* Body = LW->FindEmbodiedActor(C.GetEntity(i));
                const bool bActive = Body && !Body->IsHidden() && Body->GetActorEnableCollision();
                bool bUsesAnchor = false;
                const FVector Location = Body ? Body->GetActorLocation()
                    : MythicLivingWorldInspection::GetSimulatedPosition(IdView[i], *Grid, &bUsesAnchor);
                const double DistanceSquared = FVector::DistSquared2D(ObserverLocation, Location);
                if (!MarkerFilter.MatchesBody(bActive) || !MarkerFilter.MatchesDistance(DistanceSquared)) {
                    continue;
                }
                if (bPressureCandidate) {
                    const FVector WorldLoc = (Body || bUsesAnchor ? Location : GroundCell(IdView[i].Cell)) + FVector(0., 0., 160.);
                    PickMarkers.Add({WorldLoc, {IdView[i].EntityId, C.GetEntity(i), nullptr}});
                    AddWorldLabel(WorldLoc, PsyView[i].bDespaired ? FColor::Red : FColor::Orange, bShowEntityLabels ? FString::Printf(TEXT("Pressure | %s %.2f"), PressureChannelName(Dom), PsyView[i].Pressure[Dom]) : FString(), true);
                    ++ShapesDrawn;
                    ++PressureMarkers;
                }

                if (bReadHydrated && (NearbyHydrated.Num() < 8 || DistanceSquared < NearbyHydrated.HeapTop().DistanceSquared)) {
                    FNearbyHydrated NH;
                    NH.Handle = C.GetEntity(i);
                    NH.Cell = IdView[i].Cell;
                    NH.Location = bShowRelationships && !Body && !bUsesAnchor ? GroundCell(NH.Cell) : Location;
                    NH.DistanceSquared = DistanceSquared;
                    NH.Tier = SigView[i].Tier;
                    NH.Score = SigView[i].Score;
                    NH.Role = IdView[i].RoleTag.GetTagName().ToString();
                    NH.DomChannel = Dom;
                    NH.DomValue = PsyView[i].Pressure[Dom];
                    NH.bDespaired = PsyView[i].bDespaired;
                    int32 DomV = 0;
                    for (int32 v = 1; v < VentChannelCount; ++v) {
                        if (PerView[i].VentWeights[v] > PerView[i].VentWeights[DomV]) {
                            DomV = v;
                        }
                    }
                    NH.DomVent = DomV;
                    NH.DomVentValue = PerView[i].VentWeights[DomV];
                    NH.FragEdges = SocView[i].EdgeCount;
                    NH.bHasMetPlayer = SocView[i].bHasMetPlayer;
                    NH.FightTarget = PsyView[i].FightTargetEntity;
                    NH.LastEventTime = PsyView[i].LastEventTime;
                    if (NearbyHydrated.Num() == 8) {
                        NearbyHydrated.HeapPopDiscard(HydratedIsFarther, EAllowShrinking::No);
                    }
                    NearbyHydrated.HeapPush(MoveTemp(NH), HydratedIsFarther);
                }
            }
        });
    }

    const int32 TotalNPC = HumanoidTotals.Count;
    const int32 CreatureCount = CreatureTotals.Count;

    int32 SocialEntities = 0;
    int32 SocialEdges = 0;
    if (const UMythicSocialGraph *G = LW->GetSocialGraph()) {
        SocialEntities = G->GetEntityCount();
        SocialEdges = G->GetTotalEdgeCount();
    }
    TArray<FMythicScheme> Schemes;
    if (UMythicSchemeEngine *SE = LW->GetSchemeEngine()) {
        Schemes = SE->GetActiveSchemes();
    }
    const int32 SettlementCount = LW->GetSettlementCountSafe();
    uint32 TotalEvents = 0;
    if (const UMythicCausalFabric *Fabric = LW->GetCausalFabric()) {
        TotalEvents = Fabric->GetTotalEventCount();
    }
    int32 EncounterCount = 0;
    int32 EncounterCap = 0;
    UMythicEncounterDirector *Director = World->GetSubsystem<UMythicEncounterDirector>();
    if (Director) {
        EncounterCount = Director->GetActiveEncounterCount();
        EncounterCap = Director->GetMaxActiveEncounters();
    }
    int32 DeathCount = 0;
    Header += TEXT("\n{cyan}Population\n");
    if (const UMythicPersistentNPCRegistry *Deaths = LW->GetPersistentNPCRegistry()) {
        DeathCount = Deaths->GetDeathCount();
        Header += FString::Printf(TEXT("{white}Persistent residents: %d\n"), Deaths->GetResidentCount());
        if (const FMythicResidentRecord *Resident = Deaths->FindResident(InspectedId)) {
            Header += FString::Printf(TEXT("{white}  Resident home (%d,%d) work (%d,%d) last (%d,%d) %s faction %d\n"),
                Resident->HomeCell.X, Resident->HomeCell.Y, Resident->WorkCell.X, Resident->WorkCell.Y,
                Resident->LastCell.X, Resident->LastCell.Y, *Resident->RoleTag.ToString(), Resident->Faction.Index);
        }
    }

    const auto AppendRepresentationTotals = [&](const TCHAR *Kind, const FRepresentationTotals &Totals) {
        Header += FString::Printf(TEXT("{white}%s Mass {yellow}%d{white} | T0 %d T1 %d T2 %d T3 %d")
            TEXT(" | active bodies {green}%d{white} | hydrated %d | dirty %d\n"),
            Kind, Totals.Count, Totals.Tiers[0], Totals.Tiers[1], Totals.Tiers[2], Totals.Tiers[3],
            Totals.ActiveBodies, Totals.Hydrated, Totals.Dirty);
    };
    AppendRepresentationTotals(TEXT("Humanoid"), HumanoidTotals);
    AppendRepresentationTotals(TEXT("Creature"), CreatureTotals);
    const auto Wildlife = World->GetSubsystem<UMythicMassWildlifeSubsystem>()->GetPresentationStats();
    const auto* WildlifeView = OwnerPC->FindComponentByClass<UMythicMassWildlifeView>();
    const FString WildlifeSummary = FString::Printf(TEXT("{white}Wildlife ground positions %d | owner-only rows %d (this viewer %d)\n"),
        Wildlife.Retained, Wildlife.OwnerOnlyRows, WildlifeView ? WildlifeView->GetVisible().Num() : 0);
    Header += WildlifeSummary;
    const auto* HumanoidInterest = World->GetSubsystem<UMythicMassHumanoidInterestSubsystem>();
    const auto* HumanoidView = OwnerPC->FindComponentByClass<UMythicMassHumanoidView>();
    if (HumanoidInterest) {
        Header += FString::Printf(TEXT("{white}Humanoid ground positions %d | owner-only rows %d (this viewer %d)\n"),
            HumanoidInterest->GetRetainedCount(), HumanoidInterest->GetOwnerOnlyRowCount(), HumanoidView ? HumanoidView->GetVisible().Num() : 0);
    }
    Header += FString::Printf(
        TEXT("{white}Humanoid schedules: Work %d Rest %d Social %d Travel %d Idle %d\n")
        TEXT("{white}Promotion T0->T1 %.2f (+%.2f) | body score %.2f | proximity admission %s\n")
        TEXT("{white}Proximity weight %.2f | highest ambient score %.2f\n")
        TEXT("\n{cyan}World activity\n")
        TEXT("{white}Social ent {yellow}%d{white} edges {yellow}%d{white}  Schemes {yellow}%d{white}  Settlements {yellow}%d{white}  Events ever {yellow}%u{white}\n")
        TEXT("{white}Encounters {yellow}%d{white}/{grey}%d{white}  Permadeaths {yellow}%d{white}\n"),
        Phase[0], Phase[1], Phase[2], Phase[3], Phase[4],
        PromoteT0, HystM, PromoteT2, Settings && Settings->bProximityForcesEmbodiment ? TEXT("on") : TEXT("off"),
        ProxW, MaxAmbient, SocialEntities, SocialEdges, Schemes.Num(), SettlementCount, TotalEvents,
        EncounterCount, EncounterCap, DeathCount);

    Header += FString::Printf(
        TEXT("{white}Tags: Cognitive {yellow}%d{white} EncOwned {yellow}%d{white} spawnReq {grey}%d{white} despawnReq {grey}%d{white}\n")
        TEXT("{white}Spies {yellow}%d{white} VisGroups {yellow}%d{white} Despaired {red}%d{white} mobbing {yellow}%d{white}  sumRelevantEvents {grey}%u{white}\n"),
        CognitiveTagCount, EncOwnedTagCount, SpawnReqTagCount, DespawnReqTagCount,
        SpyCount, VisGroupCount, DespairedCount, MobOnPlayerCount, SumRelevantEvents);

    if (bHasPlayerCell) {
        Header += FString::Printf(TEXT("\n{cyan}Local area\n{white}PlayerCell ({yellow}%d,%d{white}) Biome: {green}%s{white}\n"),
                                  PlayerCell.X, PlayerCell.Y, BiomeToString(Grid->GetBiomeAtCell(PlayerCell)));
    }
    {
        FString SoldierByFacStr;
        if (SoldiersByFaction.Num() > 0) {
            SoldierByFacStr = TEXT(" {grey}[");
            for (const TPair<uint8, int32> &Pair : SoldiersByFaction) {
                SoldierByFacStr += FString::Printf(TEXT(" F%d:%d"), Pair.Key, Pair.Value);
            }
            SoldierByFacStr += TEXT(" ]{white}");
        }
        Header += FString::Printf(TEXT("{white}Kinds: Soldiers {yellow}%d{white}%s  Travelers {yellow}%d{white}\n"),
                                  SoldierCount, *SoldierByFacStr, TravelerCount);
    }
    if (GroupMemberCount > 0 || ActiveGroupCount > 0) {
        FString GroupByActStr;
        if (GroupMembersByActivity.Num() > 0) {
            GroupByActStr = TEXT(" {grey}[");
            int32 ShownAct = 0;
            for (const TPair<FName, int32> &Pair : GroupMembersByActivity) {
                if (ShownAct >= 6) {
                    GroupByActStr += TEXT(" ...");
                    break;
                }
                ++ShownAct;
                GroupByActStr += FString::Printf(TEXT(" %s:%d"), *TagNameLeaf(Pair.Key), Pair.Value);
            }
            GroupByActStr += TEXT(" ]{white}");
        }
        const TCHAR *GroupCapTint = (MaxActiveGroups > 0 && ActiveGroupCount >= MaxActiveGroups) ? TEXT("{red}") : TEXT("{yellow}");
        Header += FString::Printf(TEXT("{white}Groups: active %s%d{white}/{grey}%d{white} members {yellow}%d{white} leaders {yellow}%d{white}%s\n"),
                                  GroupCapTint, ActiveGroupCount, MaxActiveGroups, GroupMemberCount, GroupLeaderCount, *GroupByActStr);
    }
    if (RoleCounts.Num() > 0) {
        FString RoleStr;
        int32 ShownRoles = 0;
        for (const TPair<FName, int32> &Pair : RoleCounts) {
            if (ShownRoles >= 10) {
                RoleStr += TEXT(" ...");
                break;
            }
            ++ShownRoles;
            FString Leaf = Pair.Key.ToString();
            int32 DotIdx = INDEX_NONE;
            if (Leaf.FindLastChar(TEXT('.'), DotIdx)) {
                Leaf = Leaf.RightChop(DotIdx + 1);
            }
            RoleStr += FString::Printf(TEXT(" {yellow}%s{white}:%d"), *Leaf, Pair.Value);
        }
        Header += FString::Printf(TEXT("{white}Roles:%s\n"), *RoleStr);
    } else if (TotalNPC > 0) {
        Header += TEXT("{white}Roles: {grey}(none stamped - RoleTag empty on all NPCs){white}\n");
    }
    if (CreatureCount > 0) {
        FString SpeciesStr;
        int32 ShownSpecies = 0;
        for (int32 s = 0; s < 256; ++s) {
            if (SpeciesCounts[s] <= 0) {
                continue;
            }
            if (ShownSpecies >= 12) {
                SpeciesStr += TEXT(" ...");
                break;
            }
            ++ShownSpecies;
            SpeciesStr += FString::Printf(TEXT(" {yellow}%s{white}:%d"), *SpeciesIdToName(*LW, static_cast<uint8>(s)), SpeciesCounts[s]);
        }
        Header += FString::Printf(TEXT("{white}Species:%s\n"), *SpeciesStr);
    }

    if (const UMythicNPCManager *NpcMgr = OwnerPC->GetGameInstance() ? OwnerPC->GetGameInstance()->GetSubsystem<UMythicNPCManager>() : nullptr) {
        Header += FString::Printf(
            TEXT("{white}NPCs(mgr): active {yellow}%d{white} cached {grey}%d{white} families {grey}%d{white}/{grey}%d{white} pooled {grey}%d{white}\n"),
            NpcMgr->GetActiveNPCCount(), NpcMgr->GetCachedNPCCount(),
            NpcMgr->GetActiveFamilyCount(), NpcMgr->GetCachedFamilyCount(), NpcMgr->GetPooledNPCCount());
    }
    if (const ULocalPlayer *LP = OwnerPC->GetLocalPlayer()) {
        if (const UMythicGameDirectorSubsystem *GD = LP->GetSubsystem<UMythicGameDirectorSubsystem>()) {
            Header += FString::Printf(TEXT("{white}World streaming: spawned {yellow}%d{white} levels cached {grey}%d{white}\n"),
                                      GD->SpawnedActors.Num(), GD->CachedLevelActorData.Num());
        }
    }
    if (const UMythicDamageNumberSubsystem *DN = World->GetSubsystem<UMythicDamageNumberSubsystem>()) {
        Header += FString::Printf(TEXT("{white}DmgNumbers active: {yellow}%d{white}\n"), DN->GetActiveDamageNumberCount());
    }


    const int32 BeforeTerritory = ShapesDrawn;
    if (bShowTerritory && bHasPlayerCell) {
        const float CellSize = Grid->GetCellSize();
        const int32 Half = FMath::Clamp(FMath::CeilToInt(FMath::Min(MarkerFilter.GetRange(5.0 * CellSize) / CellSize, 5.0)), 1, 5);
        const float HalfCell = 0.45f * CellSize;
        for (int32 dy = -Half; dy <= Half; ++dy) {
            for (int32 dx = -Half; dx <= Half; ++dx) {
                if (ShapesDrawn >= GMaxShapes) {
                    break;
                }
                const FMythicCellCoord Coord(PlayerCell.X + dx, PlayerCell.Y + dy);
                if (!Grid->IsValidCoord(Coord) || !IsWithinMarkerRange(ObserverLocation, Grid->CellToWorld(Coord))) {
                    continue;
                }
                const FMythicTerritoryCell Cell = Grid->GetCell(Coord);
                const FColor Base = FactionColor(Cell.DominantFaction);
                const float Bright = FMath::Clamp(0.25f + 0.75f * Cell.Influence, 0.0f, 1.0f);
                const FColor Shown = (FLinearColor(Base) * Bright).ToFColor(false);
                const FVector Ctr = GroundCell(Coord) + FVector(0.0f, 0.0f, 80.0f);
                TArray<FVector> Quad;
                Quad.Reserve(5);
                const FString CellDescription = FString::Printf(TEXT("Cell (%d, %d) | faction %d | influence %.2f | player owned %s"),
                    Coord.X, Coord.Y, Cell.DominantFaction.Index, Cell.Influence, Cell.bPlayerOwned ? TEXT("yes") : TEXT("no"));
                Quad.Add(Ctr + FVector(-HalfCell, -HalfCell, 0.0f));
                Quad.Add(Ctr + FVector(HalfCell, -HalfCell, 0.0f));
                Quad.Add(Ctr + FVector(HalfCell, HalfCell, 0.0f));
                Quad.Add(Ctr + FVector(-HalfCell, HalfCell, 0.0f));
                Quad.Add(Ctr + FVector(-HalfCell, -HalfCell, 0.0f));
                AddWorldShape(Ctr, FGameplayDebuggerShape::MakePolyline(
                    Quad, 3.0f, Shown, FString::Printf(TEXT("f%d i%.2f"), Cell.DominantFaction.Index, Cell.Influence)));
                RememberMarker(Ctr, TEXT("Territory"), CellDescription, Quad);
                ++ShapesDrawn;
                if (Cell.bPlayerOwned && ShapesDrawn < GMaxShapes) {
                    AddWorldLabel(Ctr, FColor::Cyan, TEXT("OWNED"), true);
                    ++ShapesDrawn;
                }
            }
        }
    }

    const int32 BeforeSettlements = ShapesDrawn;
    if (bShowSettlements) {
        {
            TArray<int32> Ids;
            LW->CopyAllSettlementIds(Ids);
            for (const int32 Id : Ids) {
                if (ShapesDrawn >= GMaxShapes) {
                    break;
                }
                FMythicSettlementData Data;
                if (!LW->CopySettlementById(Id, Data)) {
                    continue;
                }
                const FColor FacCol = FactionColor(Data.GoverningFaction);
                AMythicSettlement *Actor = LW->GetSettlementActorSafe(Id);
                const USplineComponent *Spline = IsValid(Actor) ? Actor->GetBoundarySpline() : nullptr;
                const int32 NumPts = IsValid(Spline) ? Spline->GetNumberOfSplinePoints() : 0;
                if (NumPts < 3) {
                    if (IsWithinMarkerRange(ObserverLocation, Grid->CellToWorld(Data.CenterCell))) {
                        const FVector Center = GroundCell(Data.CenterCell) + FVector(0., 0., 50.);
                        AddWorldLabel(Center, FacCol, Data.DisplayName.ToString(), true);
                        RememberMarker(Center, Data.DisplayName.ToString(),
                            FString::Printf(TEXT("Settlement %d | faction %d | saved center cell (%d, %d) | boundary unavailable"),
                                Id, Data.GoverningFaction.Index, Data.CenterCell.X, Data.CenterCell.Y));
                        ++ShapesDrawn;
                    }
                    continue;
                }
                TArray<FVector> Verts;
                const int32 SampleCount = FMath::Min(NumPts, 64);
                Verts.Reserve(SampleCount + 1);
                for (int32 p = 0; p < SampleCount; ++p) {
                    const int32 SplineIndex = static_cast<int32>(static_cast<int64>(p) * NumPts / SampleCount);
                    FVector P = Spline->GetLocationAtSplinePoint(SplineIndex, ESplineCoordinateSpace::World);
                    P.Z += 50.0f;
                    Verts.Add(P);
                }
                const FVector First = Verts[0];
                Verts.Add(First);
                if (!MarkerFilter.MatchesPath(ObserverLocation, Verts)) {
                    continue;
                }
                AddWorldShape(Actor->GetActorLocation(), FGameplayDebuggerShape::MakePolyline(Verts, 4.0f, FacCol, Data.DisplayName.ToString()));
                RememberMarker(Actor->GetActorLocation(), Data.DisplayName.ToString(),
                    FString::Printf(TEXT("Settlement %d | governing faction %d"), Id, Data.GoverningFaction.Index), Verts);
                ++ShapesDrawn;
            }
        }
    }

    const int32 BeforeEvents = ShapesDrawn;
    if (bShowEvents) {
        if (UMythicCausalFabric *Fabric = LW->GetCausalFabric()) {
            const TArray<FMythicWorldEvent> Recent = Fabric->GetRecentEvents(64);
            int32 Markers = 0;
            for (int32 Index = Recent.Num() - 1; Index >= 0; --Index) {
                if (ShapesDrawn >= GMaxShapes || Markers >= MarkerFilter.GetBudget()) {
                    break;
                }
                const FMythicWorldEvent& Ev = Recent[Index];
                if ((EventMasks[EventFilter] && !(Ev.CategoryFlags & EventMasks[EventFilter]))
                    || !IsWithinMarkerRange(ObserverLocation, Grid->CellToWorld(Ev.Cell))) {
                    continue;
                }
                const bool bHostile = (Ev.CategoryFlags & (EMythicEventCategory::Combat | EMythicEventCategory::Death | EMythicEventCategory::Crime)) != 0;
                const bool bDiplo = (Ev.CategoryFlags & (EMythicEventCategory::Diplomacy | EMythicEventCategory::Trade)) != 0;
                const bool bMagic = (Ev.CategoryFlags & (EMythicEventCategory::Magic | EMythicEventCategory::Scheme)) != 0;
                const FColor EvCol = bHostile ? FColor::Red : bDiplo ? FColor::Green : bMagic ? FColor::Magenta : FColor(160, 160, 160);
                const FVector EvPos = GroundCell(Ev.Cell) + FVector(0.0f, 0.0f, 200.0f);
                RememberMarker(EvPos, FString::Printf(TEXT("Event #%u | %s"), Ev.EventId, *Ev.EventTag.ToString()),
                    FString::Printf(TEXT("Parent #%u | cell (%d, %d) | server time %.1fs | significance %.2f"),
                        Ev.ParentEventId, Ev.Cell.X, Ev.Cell.Y, Ev.WorldTime, Ev.Significance));
                AddWorldLabel(EvPos, EvCol, bShowEntityLabels ? FString::Printf(TEXT("Event #%u | %s"), Ev.EventId, *TagNameLeaf(Ev.EventTag.GetTagName())) : FString(), true);
                ++ShapesDrawn;
                ++Markers;
            }
        }

    }

    const int32 BeforeRelationships = ShapesDrawn;
    if (bShowRelationships) {
        static const FColor SchemeShapeColor[] = {
            FColor::Red, FColor::Cyan, FColor::Yellow, FColor(160, 80, 200), FColor(160, 80, 200), FColor::Orange, FColor::Blue};
        for (const FMythicScheme &S : Schemes) {
            if (ShapesDrawn >= GMaxShapes) {
                break;
            }
            if ((S.TargetCell.X == 0 && S.TargetCell.Y == 0)
                || !IsWithinMarkerRange(ObserverLocation, Grid->CellToWorld(S.TargetCell))) {
                continue;
            }
            const int32 Ti = FMath::Clamp(static_cast<int32>(S.Type), 0, SchemeTypeCount - 1);
            const FVector TargetW = GroundCell(S.TargetCell) + FVector(0.0f, 0.0f, 150.0f);
            const FString SchemeName = FString::Printf(TEXT("Scheme #%u"), S.SchemeId);
            const FString SchemeDetail = FString::Printf(TEXT("Origin faction %d | target cell (%d, %d)"), S.OriginFaction.Index, S.TargetCell.X, S.TargetCell.Y);
            RememberMarker(TargetW, SchemeName, SchemeDetail);
            AddWorldLabel(TargetW, SchemeShapeColor[Ti], FString::Printf(TEXT("#%u"), S.SchemeId), true);
            ++ShapesDrawn;
            TArray<FMythicCellCoord> OriginCells;
            Grid->GetFactionCells(S.OriginFaction, 1, OriginCells);
            if (OriginCells.Num() > 0 && ShapesDrawn < GMaxShapes) {
                const FVector OriginW = GroundCell(OriginCells[0]) + FVector(0.0f, 0.0f, 150.0f);
                const FVector SchemePath[] = {OriginW, TargetW};
                RememberMarker((TargetW + OriginW) * 0.5, SchemeName, SchemeDetail, SchemePath);
                AddShape(FGameplayDebuggerShape::MakeSegment(OriginW, TargetW, 3.0f, SchemeShapeColor[Ti], TEXT("")));
                ++ShapesDrawn;
            }
        }

        if (const UMythicSocialGraph *G = LW->GetSocialGraph()) {
            static const FColor RelCol[] = {FColor::Green, FColor::Cyan, FColor::Red, FColor(255, 140, 0), FColor::Yellow, FColor::White};
            for (const FNearbyHydrated &Src : NearbyHydrated) {
                if (ShapesDrawn >= GMaxShapes) {
                    break;
                }
                TArray<FMythicSocialEdge> Edges;
                G->GetEdges(Src.Handle, WorldTime, Edges);
                const FVector SrcPos = Src.Location + FVector(0.0f, 0.0f, 140.0f);
                for (const FMythicSocialEdge &E : Edges) {
                    if (ShapesDrawn >= GMaxShapes) {
                        break;
                    }
                    if (const FMythicCellCoord *TCell = EntityCellMap.Find(E.TargetEntity)) {
                        const int32 R = FMath::Clamp(static_cast<int32>(E.Relation), 0, static_cast<int32>(EMythicSocialRelation::COUNT) - 1);
                        const AActor* TargetBody = LW->FindEmbodiedActor(E.TargetEntity);
                        const FVector TargetPos = (TargetBody ? TargetBody->GetActorLocation() : GroundCell(*TCell)) + FVector(0., 0., 140.);
                        const FVector Relationship[] = {SrcPos, TargetPos};
                        RememberMarker((SrcPos + TargetPos) * 0.5, TEXT("Social relationship"),
                            FString::Printf(TEXT("%s | strength %.2f | source %d | target %d"),
                                *UEnum::GetValueAsString(E.Relation), E.Strength, Src.Handle.Index, E.TargetEntity.Index), Relationship);
                        AddShape(FGameplayDebuggerShape::MakeSegment(SrcPos, TargetPos, 2.0f, RelCol[R], TEXT("")));
                        ++ShapesDrawn;
                    }
                }
            }
        }

        if (Director) {
            static const FColor EncStateColor[] = {
                FColor(160, 160, 160),
                FColor::Yellow,
                FColor::Red,
                FColor::Orange,
                FColor(80, 80, 80)};
            for (const FMythicActiveEncounter &Enc : Director->GetActiveEncounters()) {
                if (ShapesDrawn >= GMaxShapes) {
                    break;
                }
                if (!IsWithinMarkerRange(ObserverLocation, Grid->CellToWorld(Enc.Cell))) {
                    continue;
                }
                const int32 Si = FMath::Clamp(static_cast<int32>(Enc.State), 0, 4);
                const FVector EncPos = GroundCell(Enc.Cell) + FVector(0.0f, 0.0f, 220.0f);
                RememberMarker(EncPos, FString::Printf(TEXT("Encounter #%u | %s"), Enc.EncounterId, *Enc.TemplateTag.ToString()),
                    FString::Printf(TEXT("Cell (%d, %d) | %d participants | faction %d"), Enc.Cell.X, Enc.Cell.Y, Enc.EntityCount, Enc.OriginFaction.Index));
                AddWorldLabel(EncPos, EncStateColor[Si], FString::Printf(TEXT("ENC #%u %s x%d"), Enc.EncounterId, *Enc.TemplateTag.ToString(), Enc.EntityCount), true);
                ++ShapesDrawn;
            }
        }

        if (const UMythicPersistentNPCRegistry *Deaths = LW->GetPersistentNPCRegistry()) {
            const TArray<FMythicPersistentDeathRecord> &Records = Deaths->GetDeathRecords();
            int32 DeathMarkers = 0;
            const int32 Start = FMath::Max(0, Records.Num() - 64);
            for (int32 i = Records.Num() - 1; i >= Start && DeathMarkers < 12; --i) {
                if (ShapesDrawn >= GMaxShapes) {
                    break;
                }
                const FMythicPersistentDeathRecord &Rec = Records[i];
                if (!IsWithinMarkerRange(ObserverLocation, Grid->CellToWorld(Rec.DeathCell))) {
                    continue;
                }
                const FVector DeathPos = GroundCell(Rec.DeathCell) + FVector(0.0f, 0.0f, 180.0f);
                RememberMarker(DeathPos, TEXT("Persistent death record"), FString::Printf(TEXT("%s | faction %d | server time %.1fs | cell (%d, %d)"),
                    *Rec.RoleTag.ToString(), Rec.Faction.Index, Rec.DeathTime, Rec.DeathCell.X, Rec.DeathCell.Y));
                AddWorldLabel(DeathPos, FColor(110, 110, 110), FString::Printf(TEXT("DIED %s F%d"), *Rec.RoleTag.GetTagName().ToString(), Rec.Faction.Index), true);
                ++ShapesDrawn;
                ++DeathMarkers;
            }
        }

    }

    const int32 BeforeDens = ShapesDrawn;
    if (bShowDens) {
        NearestDens.Sort([&](const FDenMarker& A, const FDenMarker& B) { return DenIsFarther(B, A); });
        for (const FDenMarker& Den : NearestDens) {
            if (ShapesDrawn >= GMaxShapes) {
                break;
            }
            const float Radius = Den.Radius * Grid->GetCellSize();
            const FVector Center = GroundCell(Den.Cell) + FVector(0.0, 0.0, 90.0);
            const TArray<FVector> Ring = {
                Center + FVector(-Radius, -Radius, 0.0), Center + FVector(Radius, -Radius, 0.0),
                Center + FVector(Radius, Radius, 0.0), Center + FVector(-Radius, Radius, 0.0),
                Center + FVector(-Radius, -Radius, 0.0)};
            AddWorldShape(Center, FGameplayDebuggerShape::MakePolyline(Ring, 2.0f, FColor(120, 90, 60), TEXT("wildlife den")));
            RememberMarker(Center, TEXT("Wildlife den"), FString::Printf(TEXT("Cell (%d, %d) | territorial radius %d cells"),
                Den.Cell.X, Den.Cell.Y, Den.Radius), Ring);
            ++ShapesDrawn;
        }
    }

    const int32 BeforeCrime = ShapesDrawn;
    if (bShowCrime) {
        if (const UMythicActionEventSubsystem *AE = World->GetSubsystem<UMythicActionEventSubsystem>()) {
            const TConstArrayView<FMythicCrimeRecord> Reports = AE->GetRecentCrimeIncidents();
            int32 Markers = 0;
            const int32 Limit = FMath::Min(MaxCrimeMarkers, MarkerFilter.GetBudget());
            for (int32 Index = Reports.Num() - 1; Index >= 0 && Markers < Limit; --Index) {
                const FMythicCrimeRecord &Crime = Reports[Index];
                if (ShapesDrawn >= GMaxShapes) {
                    break;
                }
                if (WorldTime - Crime.WorldTime > CrimeMarkerLifetime || (CrimeFilter && Crime.Kind != CrimeKinds[CrimeFilter])
                    || !IsWithinMarkerRange(ObserverLocation, Grid->CellToWorld(Crime.Cell))) {
                    continue;
                }
                const FVector Pos = GroundCell(Crime.Cell) + FVector(0.0f, 0.0f, 210.0f);
                RememberMarker(Pos, FString::Printf(TEXT("Crime | %s"), CrimeKindName(Crime.Kind)),
                    FString::Printf(TEXT("Incident %s | faction %d | %u direct witnesses | server time %.1fs"),
                        *Crime.IncidentId.ToString(), Crime.ViolatedFaction.Index, Crime.DirectWitnessCount, Crime.WorldTime));
                AddWorldLabel(Pos, MoralSeverityColor(Crime.Severity), bShowEntityLabels
                    ? FString::Printf(TEXT("Crime | %s | faction %d | %u witnesses"), CrimeKindName(Crime.Kind),
                        Crime.ViolatedFaction.Index, Crime.DirectWitnessCount) : FString(), true);
                ++ShapesDrawn;
                ++Markers;
            }
        }
    }

    const int32 BeforeThreats = ShapesDrawn;
    if (bShowThreats && PublicThreats) {
        int32 Markers = 0;
        PublicThreats->VisitDefenseMarkers(WorldTime, ThreatFilter != 2, ThreatFilter != 1, [&](const auto& Resolution) {
            if (ShapesDrawn >= GMaxShapes || Markers >= MarkerFilter.GetBudget()) {
                return false;
            }
            const bool bOpen = Resolution.Outcome == EMythicPublicDefenseOutcome::Active
                || Resolution.Outcome == EMythicPublicDefenseOutcome::AwaitingWitness;
            if ((!bOpen && WorldTime - Resolution.WorldTime > CrimeMarkerLifetime)
                || !IsWithinMarkerRange(ObserverLocation, Resolution.Location)) {
                return true;
            }
            const FVector ThreatPosition = Resolution.Location + FVector(0, 0, 120);
            RememberMarker(ThreatPosition, FString::Printf(TEXT("Public threat | %s"), *Resolution.ThreatActorName.ToString()), DescribePublicDefense(Resolution));
            AddWorldLabel(ThreatPosition, bOpen ? FColor::Orange : FColor::Green, bShowEntityLabels
                    ? FString::Printf(TEXT("Public threat | %s | %s"), *Resolution.ThreatActorName.ToString(),
                        PublicDefenseOutcomeName(Resolution.Outcome)) : FString(), true);
            ++Markers;
            ++ShapesDrawn;
            return true;
        });
    }
    const int32 AfterThreats = ShapesDrawn;

    if (bShowInspector) {
        CollectInspector(*OwnerPC, EM, *LW);
        return;
    }

    switch (ActiveDetail) {
    case 0: {
        Detail += TEXT("{cyan}Faction economy{white}\n");
        if (!FDB) {
            Detail += TEXT("{red}Faction DB not available.\n");
            break;
        }
        FDB->ForEachAliveFaction([&Detail](FMythicFactionId Id, const FMythicFactionData &D) {
            FString Flags;
            if (D.bControlsTerritory) {
                Flags += TEXT("T");
            }
            if (D.bHasEconomy) {
                Flags += TEXT("E");
            }
            if (D.bHasCivilianPopulation) {
                Flags += TEXT("C");
            }
            if (D.bParticipatesInTrade) {
                Flags += TEXT("$");
            }
            if (D.bCanNegotiate) {
                Flags += TEXT("D");
            }
            const bool bDeficit = (D.Reserves.Food < 0.0f || D.Reserves.Materials < 0.0f || D.Reserves.Arms < 0.0f || D.Reserves.Wealth < 0.0f);
            Detail += FString::Printf(TEXT("{white}[%d] {green}%s {grey}(%s) {white}[%s]\n"),
                                      Id.Index, *D.DisplayName.ToString(), *D.FactionTag.ToString(), *Flags);
            Detail += FString::Printf(TEXT("  {white}Pop {yellow}%d{white} Cells {yellow}%d{white} Mil {yellow}%.2f{white} Leader {grey}%s (sig %.2f)\n"),
                                      D.Population, D.ControlledCellCount, D.MilitaryStrength,
                                      D.LeaderEntityId.IsValid() ? TEXT("assigned") : TEXT("none"),
                                      D.LeaderSignificanceScore);
            Detail += FString::Printf(TEXT("  Reserves %sF %.1f M %.1f A %.1f W %.1f{white}  Prices F %.2f M %.2f A %.2f W %.2f\n"),
                                      bDeficit ? TEXT("{red}") : TEXT("{green}"),
                                      D.Reserves.Food, D.Reserves.Materials, D.Reserves.Arms, D.Reserves.Wealth,
                                      D.Prices.Food, D.Prices.Materials, D.Prices.Arms, D.Prices.Wealth);
        });
        break;
    }
    case 1: {
        Detail += TEXT("{cyan}Diplomacy{white}\n");
        if (!FDB) {
            Detail += TEXT("{red}Faction DB not available.\n");
            break;
        }
        Detail += TEXT("{white}Legend: {green}A=Allied/F=Friendly {white}N=Neutral {yellow}u=Unfriendly {red}H=Hostile\n");
        struct FFac {
            FMythicFactionId Id;
            FString Name;
        };
        TArray<FFac> Facs;
        FDB->ForEachAliveFaction([&Facs](FMythicFactionId Id, const FMythicFactionData &D) { Facs.Add({Id, D.DisplayName.ToString()}); });
        static const TCHAR *RelGlyph[] = {TEXT("A"), TEXT("F"), TEXT("N"), TEXT("u"), TEXT("H")};
        static const TCHAR *RelColor[] = {TEXT("{green}"), TEXT("{green}"), TEXT("{white}"), TEXT("{yellow}"), TEXT("{red}")};
        for (int32 r = 0; r < Facs.Num(); ++r) {
            FString Row = FString::Printf(TEXT("{white}[%d] %s : "), Facs[r].Id.Index, *Facs[r].Name);
            int32 Allies = 0;
            int32 Wars = 0;
            for (int32 c = 0; c < Facs.Num(); ++c) {
                if (c == r) {
                    Row += TEXT("{white}-");
                    continue;
                }
                const EMythicFactionRelation Rel = FDB->GetRelationship(Facs[r].Id, Facs[c].Id);
                const int32 Ri = FMath::Clamp(static_cast<int32>(Rel), 0, 4);
                Row += FString::Printf(TEXT("%s%s"), RelColor[Ri], RelGlyph[Ri]);
                if (Rel == EMythicFactionRelation::Allied) {
                    ++Allies;
                }
                if (Rel == EMythicFactionRelation::Hostile) {
                    ++Wars;
                }
            }
            Detail += Row + FString::Printf(TEXT("{white}  allies {green}%d{white} wars {red}%d{white}\n"), Allies, Wars);
        }
        break;
    }
    case 2: {
        Detail += FString::Printf(TEXT("{cyan}Schemes ({yellow}%d{white}){white}\n"), Schemes.Num());
        static const TCHAR *TypeName[] = {TEXT("Assassination"), TEXT("TradeDisruption"), TEXT("TerritoryReclaim"),
                                          TEXT("SpyInfiltration"), TEXT("CompanionRecruitment"), TEXT("MilitaryRaid"), TEXT("DiplomaticPressure")};
        static const TCHAR *StateName[] = {TEXT("Planning"), TEXT("InProgress"), TEXT("Succeeded"), TEXT("Failed"), TEXT("Discovered")};
        auto FacName = [FDB](FMythicFactionId Id) -> FString {
            FMythicFactionData FD;
            if (FDB && FDB->GetFaction(Id, FD)) {
                return FD.DisplayName.ToString();
            }
            return FString::Printf(TEXT("F%d"), Id.Index);
        };
        int32 Shown = 0;
        for (const FMythicScheme &S : Schemes) {
            if (Shown >= 50) {
                break;
            }
            ++Shown;
            const int32 Ti = FMath::Clamp(static_cast<int32>(S.Type), 0, SchemeTypeCount - 1);
            const int32 Si = FMath::Clamp(static_cast<int32>(S.State), 0, 4);
            const TCHAR *StateColor = S.IsDiscovered() ? TEXT("{red}")
                                      : (S.State == EMythicSchemeState::Succeeded) ? TEXT("{green}")
                                      : (S.State == EMythicSchemeState::Failed)    ? TEXT("{grey}")
                                                                                   : TEXT("{green}");
            FString CellStr = (S.TargetCell.X != 0 || S.TargetCell.Y != 0) ? FString::Printf(TEXT(" cell (%d,%d)"), S.TargetCell.X, S.TargetCell.Y) : TEXT("");
            Detail += FString::Printf(TEXT("{white}[#%u] {yellow}%s{white} (%s%s{white}): %s{grey} -> {white}%s  prog {yellow}%.0f%%{white} risk {red}%.2f{white}%s\n"),
                                      S.SchemeId, TypeName[Ti], StateColor, StateName[Si],
                                      *FacName(S.OriginFaction), *FacName(S.TargetFaction), S.Progress * 100.0f, S.DetectionRisk, *CellStr);
        }
        if (Schemes.Num() == 0) {
            Detail += TEXT("{grey}(no active schemes)\n");
        }
        break;
    }
    case 3: {
        Detail += FString::Printf(TEXT("{cyan}Social graph (ent {yellow}%d{white} edges {yellow}%d{white}){white}\n"), SocialEntities, SocialEdges);
        if (const UMythicSocialGraph *G = LW->GetSocialGraph()) {
            static const TCHAR *RelName[] = {TEXT("Friend"), TEXT("Family"), TEXT("Rival"), TEXT("Debt"), TEXT("Associate"), TEXT("Subordinate")};
            int32 ShownNpcs = 0;
            for (const FNearbyHydrated &Src : NearbyHydrated) {
                if (ShownNpcs >= 8) {
                    break;
                }
                ++ShownNpcs;
                TArray<FMythicSocialEdge> Edges;
                const int32 NumE = G->GetEdges(Src.Handle, WorldTime, Edges);
                const double Agit = WorldTime - Src.LastEventTime;
                Detail += FString::Printf(TEXT("{white}NPC i:%d (%d,%d) T%d %.2f %s: {green}%d gEdges{white} {grey}frag %d met:%s{white} vent {yellow}%s %.2f{white}%s\n"),
                                          Src.Handle.Index, Src.Cell.X, Src.Cell.Y, static_cast<int32>(Src.Tier), Src.Score, *Src.Role, NumE,
                                          Src.FragEdges, Src.bHasMetPlayer ? TEXT("Y") : TEXT("N"), VentChannelName(Src.DomVent), Src.DomVentValue,
                                          Src.FightTarget != INDEX_NONE ? *FString::Printf(TEXT(" {red}mob->i:%d{white} agit %.0fs"), Src.FightTarget, Agit) : TEXT(""));
                for (const FMythicSocialEdge &E : Edges) {
                    const int32 R = FMath::Clamp(static_cast<int32>(E.Relation), 0, static_cast<int32>(EMythicSocialRelation::COUNT) - 1);
                    const double Age = WorldTime - E.LastInteractionTime;
                    Detail += FString::Printf(TEXT("  {white}%s->i:%d F%d str {yellow}%.2f{white} age {grey}%.0fs{white}\n"),
                                              RelName[R], E.TargetEntity.Index, E.TargetFaction.Index, E.Strength, Age);
                }
            }
            if (ShownNpcs == 0) {
                Detail += TEXT("{grey}(no nearby hydrated NPCs)\n");
            }
        } else {
            Detail += TEXT("{grey}Social graph not initialized.\n");
        }
        break;
    }
    case 4: {
        Detail += TEXT("{cyan}Settlements{white}\n");
        if (LW->GetSettlementRegistry()) {
            TArray<int32> Ids;
            LW->CopyAllSettlementIds(Ids);
            Detail += FString::Printf(TEXT("{white}Settlements: {yellow}%d{white}\n"), LW->GetSettlementCountSafe());
            int32 Shown = 0;
            for (const int32 Id : Ids) {
                if (Shown >= 40) {
                    break;
                }
                FMythicSettlementData Data;
                if (!LW->CopySettlementById(Id, Data)) {
                    continue;
                }
                ++Shown;
                FString FactionName = TEXT("<unresolved>");
                if (FDB && Data.GoverningFaction.IsValid()) {
                    FMythicFactionData FD;
                    if (FDB->GetFaction(Data.GoverningFaction, FD)) {
                        FactionName = FD.DisplayName.ToString();
                    }
                }
                Detail += FString::Printf(TEXT("  {white}[ID=%d] %s %s faction %s%s{white} (#%d) cells {yellow}%d{white} maxDens {yellow}%d{white} pop {yellow}%d{white}\n"),
                                          Id, *Data.DisplayName.ToString(),
                                          Data.bIsCapital ? TEXT("{yellow}(CAPITAL){white}") : TEXT(""),
                                          Data.GoverningFaction.IsValid() ? TEXT("{green}") : TEXT("{red}"),
                                          *FactionName, Data.GoverningFaction.Index,
                                          Data.RasterizedCells.Num(), Data.MaxPopulationDensity, Data.CurrentEntityCount);
            }
        } else {
            Detail += TEXT("{red}Settlement registry not available.\n");
        }
        break;
    }
    case 5: {
        Detail += TEXT("{cyan}Companions and players{white}\n");
        UMythicPartySubsystem *PartySys = World->GetSubsystem<UMythicPartySubsystem>();
        UMythicPlayerRegistrySubsystem *Reg = World->GetSubsystem<UMythicPlayerRegistrySubsystem>();
        AGameStateBase *GS = World->GetGameState();
        if (!PartySys || !GS) {
            Detail += TEXT("{red}Party subsystem / GameState not available (server-only, running world).\n");
            break;
        }
        Detail += FString::Printf(TEXT("{white}Registered players: {yellow}%d{white}  Registry: %s\n"),
                                  Reg ? Reg->GetRegisteredCount() : GS->PlayerArray.Num(), Reg ? TEXT("{green}OK{white}") : TEXT("{red}missing{white}"));
        for (APlayerState *PSBase : GS->PlayerArray) {
            AMythicPlayerState *PS = Cast<AMythicPlayerState>(PSBase);
            if (!PS) {
                continue;
            }
            const FString Key = PS->GetCanonicalPlayerKey();
            APawn *Leader = Reg ? Reg->GetPawnForKey(Key) : nullptr;
            if (!Leader && PS->GetPlayerController()) {
                Leader = PS->GetPlayerController()->GetPawn();
            }
            TArray<FMythicPartyMember> Members;
            const int32 N = PartySys->GetPartyMembers(Key, Members);
            const FString PersistId = PS->GetPersistentCharacterId();
            Detail += FString::Printf(TEXT("{white}Player {yellow}%s{white} | Party: {yellow}%d{white}/4 | id {grey}%s{white}\n"),
                                      *Key, N, PersistId.IsEmpty() ? TEXT("<unsaved>") : *PersistId);

            if (const UMythicFactionStandingComponent *Standing = PS->GetFactionStanding()) {
                const TArray<FMythicFactionStandingEntry> &Entries = Standing->GetStandings();
                FString StandLine;
                int32 ShownStand = 0;
                for (const FMythicFactionStandingEntry &E : Entries) {
                    if (FMath::IsNearlyZero(E.Value) || ShownStand >= 12) {
                        continue;
                    }
                    ++ShownStand;
                    const EMythicStandingTier StandTier = Standing->TierForStanding(E.Value);
                    const TCHAR *Tint = (StandTier == EMythicStandingTier::Hostile) ? TEXT("{red}")
                                        : (StandTier == EMythicStandingTier::Friendly) ? TEXT("{green}")
                                                                                       : TEXT("{white}");
                    const TCHAR *TierName = (StandTier == EMythicStandingTier::Hostile) ? TEXT("Hostile")
                                            : (StandTier == EMythicStandingTier::Friendly) ? TEXT("Friendly")
                                                                                           : TEXT("Neutral");
                    FString FacName = FString::Printf(TEXT("F%d"), E.Faction.Index);
                    if (FDB && E.Faction.IsValid()) {
                        FMythicFactionData FD;
                        if (FDB->GetFaction(E.Faction, FD)) {
                            FacName = FD.DisplayName.ToString();
                        }
                    }
                    StandLine += FString::Printf(TEXT(" %s%s %.0f [%s]{white}"), Tint, *FacName, E.Value, TierName);
                }
                if (ShownStand > 0) {
                    Detail += FString::Printf(TEXT("    {white}Standing:%s (host<=%.0f friend>=%.0f)\n"),
                                              *StandLine, Standing->GetHostileThreshold(), Standing->GetFriendlyThreshold());
                }
            }

            if (AMythicPlayerController *MPC = Cast<AMythicPlayerController>(PS->GetPlayerController())) {
                Detail += FString::Printf(TEXT("    {white}Lvl {yellow}%d{white} ({yellow}%.0f%%{white})\n"),
                                          MPC->GetPlayerLevel(), MPC->GetPlayerLevelProgress() * 100.0f);
                const TArray<FProficiencySummary> Profs = MPC->GetProficiencySummaries();
                int32 ShownProf = 0;
                for (const FProficiencySummary &P : Profs) {
                    if (ShownProf >= 8) {
                        break;
                    }
                    ++ShownProf;
                    Detail += FString::Printf(TEXT("      %s L{yellow}%d{white} {grey}%.0f/%.0f{white} ({yellow}%.0f%%{white})\n"),
                                              *P.Name.ToString(), P.Level, P.CurrentXP, P.LevelXPEnd, P.ProgressFraction * 100.0f);
                }
                if (const UObjectiveTracker *Obj = MPC->GetObjectiveTracker()) {
                    Detail += FString::Printf(TEXT("    {white}Objectives: {yellow}%d{white} active / {green}%d{white} done\n"),
                                              Obj->GetActiveCount(), Obj->GetCompletedCount());
                    const TArray<FObjectiveSummary> ObjSums = Obj->GetActiveObjectiveSummaries();
                    int32 ShownObj = 0;
                    for (const FObjectiveSummary &O : ObjSums) {
                        if (ShownObj >= 6) {
                            break;
                        }
                        ++ShownObj;
                        Detail += FString::Printf(TEXT("      %s %d/%d ({yellow}%.0f%%{white})%s\n"),
                                                  *O.DisplayText.ToString(), O.CurrentCount, O.RequiredCount,
                                                  O.ProgressFraction * 100.0f, O.bCompleted ? TEXT(" {green}DONE{white}") : TEXT(""));
                    }
                }
            }

            if (Leader) {
                if (UMythicLifeComponent *Life = UMythicLifeComponent::FindHealthComponent(Leader)) {
                    Detail += FString::Printf(TEXT("    {white}HP {yellow}%.0f{white}/{yellow}%.0f{white} %s\n"),
                                              Life->GetHealth(), Life->GetMaxHealth(),
                                              Life->IsDowned() ? TEXT("{red}DOWNED{white}") : TEXT(""));
                }
            }
            for (int32 i = 0; i < Members.Num(); ++i) {
                const FMythicPartyMember &M = Members[i];
                AMythicNPCCharacter *NPC = M.NPCActor.Get();
                const TCHAR *LoyalCol = (M.LoyaltyScore >= 0.6f) ? TEXT("{green}") : (M.LoyaltyScore >= 0.15f ? TEXT("{yellow}") : TEXT("{red}"));
                const TCHAR *BetrayCol = (M.BetrayalPressure >= 5.0f) ? TEXT("{red}") : (M.BetrayalPressure >= 3.0f ? TEXT("{yellow}") : TEXT("{grey}"));
                Detail += FString::Printf(TEXT("  [%d] %s{white} | Loyalty %s%.2f{white} | Betrayal %s%.2f{white}/5.0 | Beliefs {yellow}%d{white} | OrigFac {grey}%d{white} | %s\n"),
                                          i, NPC ? *M.CachedDisplayName.ToString() : TEXT("{grey}<rebuilding>"),
                                          LoyalCol, M.LoyaltyScore, BetrayCol, M.BetrayalPressure,
                                          M.SharedBeliefs.Num(), M.OriginalFaction.Index, *UEnum::GetValueAsString(M.RebuildState));

                if (NPC) {
                    const FVector Loc = NPC->GetActorLocation() + FVector(0.0f, 0.0f, 110.0f);
                    const bool bShowPartyMarker = bShowRelationships && IsWithinMarkerRange(ObserverLocation, Loc);
                    const FColor C = (M.BetrayalPressure >= 5.0f || M.LoyaltyScore < 0.15f) ? FColor::Red : (M.LoyaltyScore >= 0.6f ? FColor::Green : FColor::Yellow);
                    if (bShowPartyMarker && ShapesDrawn < GMaxShapes) {
                        AddWorldLabel(Loc, C, FString::Printf(TEXT("L%.2f B%.2f"), M.LoyaltyScore, M.BetrayalPressure), true);
                        PickMarkers.Add({Loc, MythicLivingWorldInspection::FromActor(NPC, EM)});
                        ++ShapesDrawn;
                    }
                    if (bShowPartyMarker && Leader && ShapesDrawn < GMaxShapes) {
                        const FVector LeaderPos = Leader->GetActorLocation() + FVector(0.0f, 0.0f, 90.0f);
                        const FVector FollowPath[] = {Loc, LeaderPos};
                        RememberMarker((Loc + LeaderPos) * .5, TEXT("Party follow"),
                            FString::Printf(TEXT("%s follows %s"), *GetNameSafe(NPC), *GetNameSafe(Leader)), FollowPath);
                        AddWorldShape((Loc + LeaderPos) * .5, FGameplayDebuggerShape::MakeSegment(Loc, LeaderPos, 2.0f, FColor::Cyan, TEXT("follows")));
                        ++ShapesDrawn;
                    }
                    if (AMythicAIController *AICon = Cast<AMythicAIController>(NPC->GetController())) {
                        if (AActor *Tgt = AICon->GetCurrentHostileTarget()) {
                            TArray<TPair<TWeakObjectPtr<AActor>, float>> Threats;
                            AICon->CopyThreatTable(Threats);
                            float TgtThreat = 0.0f;
                            for (const TPair<TWeakObjectPtr<AActor>, float> &Pair : Threats) {
                                if (Pair.Key.Get() == Tgt) {
                                    TgtThreat = Pair.Value;
                                }
                            }
                            Detail += FString::Printf(TEXT("      Target: {red}%s{white} (threat %.1f, %d attackers)\n"), *Tgt->GetName(), TgtThreat, Threats.Num());
                            if (bShowPartyMarker && ShapesDrawn < GMaxShapes) {
                                const FVector ThreatPath[] = {Loc, Tgt->GetActorLocation()};
                                RememberMarker((ThreatPath[0] + ThreatPath[1]) * .5, TEXT("Party target"),
                                    FString::Printf(TEXT("%s targets %s | threat %.1f"), *GetNameSafe(NPC), *GetNameSafe(Tgt), TgtThreat), ThreatPath);
                                AddWorldShape((ThreatPath[0] + ThreatPath[1]) * .5, FGameplayDebuggerShape::MakeSegment(ThreatPath[0], ThreatPath[1], 2.0f, FColor::Red, TEXT("aggro")));
                                ++ShapesDrawn;
                            }
                            FMythicAIDebugState Dbg;
                            AICon->CopyAIDebugState(Dbg);
                            if (bShowPartyMarker && Dbg.LeashRange > 0.0f && ShapesDrawn < GMaxShapes) {
                                const float R = Dbg.LeashRange;
                                TArray<FVector> Ring;
                                Ring.Reserve(5);
                                Ring.Add(Dbg.EngageAnchorLocation + FVector(-R, -R, 0.0f));
                                Ring.Add(Dbg.EngageAnchorLocation + FVector(R, -R, 0.0f));
                                Ring.Add(Dbg.EngageAnchorLocation + FVector(R, R, 0.0f));
                                Ring.Add(Dbg.EngageAnchorLocation + FVector(-R, R, 0.0f));
                                Ring.Add(Dbg.EngageAnchorLocation + FVector(-R, -R, 0.0f));
                                AddWorldShape(Dbg.EngageAnchorLocation, FGameplayDebuggerShape::MakePolyline(Ring, 2.0f, FColor(255, 140, 0), TEXT("leash")));
                                RememberMarker(Dbg.EngageAnchorLocation, TEXT("Engagement leash"),
                                    FString::Printf(TEXT("%s | radius %.0fm"), *GetNameSafe(NPC), R / 100.f), Ring);
                                ++ShapesDrawn;
                            }
                        } else {
                            FMythicAIDebugState Dbg;
                            AICon->CopyAIDebugState(Dbg);
                            const TCHAR *Mode = Dbg.bCompanionFollowActive ? TEXT("{cyan}follow") : (Dbg.bFleeingMove ? TEXT("{red}flee") : TEXT("{grey}idle"));
                            Detail += FString::Printf(TEXT("      %s{white} patrolLeg %d%s\n"),
                                                      Mode, Dbg.PatrolLegIndex,
                                                      Dbg.bCompanionFollowActive && !Dbg.CompanionLeaderKey.IsEmpty() ? *FString::Printf(TEXT(" -> %s"), *Dbg.CompanionLeaderKey) : TEXT(""));
                        }
                    }
                }
            }
            if (N == 0) {
                Detail += TEXT("  {grey}(no companions)\n");
            }
        }
        int32 NearbyEmbodied = 0;
        int32 NearbyWithTarget = 0;
        for (TActorIterator<AMythicAIController> It(World); It; ++It) {
            AMythicAIController *AICon = *It;
            if (!AICon || !AICon->GetPawn()) {
                continue;
            }
            ++NearbyEmbodied;
            if (AICon->GetCurrentHostileTarget()) {
                ++NearbyWithTarget;
            }
        }
        Detail += FString::Printf(TEXT("{white}Embodied AI controllers: {yellow}%d{white} | with a hostile target: {red}%d{white}\n"), NearbyEmbodied, NearbyWithTarget);
        break;
    }
    case 6: {
        Detail += TEXT("{cyan}Causal events{white}\n");
        if (UMythicCausalFabric *Fabric = LW->GetCausalFabric()) {
            const int32 MaxRecent = 14;
            const TArray<FMythicWorldEvent> Recent = Fabric->GetRecentEvents(MaxRecent);
            Detail += FString::Printf(TEXT("{white}Total ever: {yellow}%u{white}  capacity: {yellow}%d{white}  showing last {yellow}%d{white}\n"),
                                      Fabric->GetTotalEventCount(), Fabric->GetCapacity(), Recent.Num());
            for (int32 i = Recent.Num() - 1; i >= 0; --i) {
                const FMythicWorldEvent &Ev = Recent[i];
                const bool bHostile = (Ev.CategoryFlags & (EMythicEventCategory::Combat | EMythicEventCategory::Death | EMythicEventCategory::Crime)) != 0;
                const bool bDiplo = (Ev.CategoryFlags & (EMythicEventCategory::Diplomacy | EMythicEventCategory::Trade)) != 0;
                const bool bMagic = (Ev.CategoryFlags & (EMythicEventCategory::Magic | EMythicEventCategory::Scheme)) != 0;
                const TCHAR *Tint = bHostile ? TEXT("{red}") : bDiplo ? TEXT("{green}") : bMagic ? TEXT("{magenta}") : TEXT("{grey}");
                Detail += FString::Printf(TEXT("  #%u %s%s{white} @ (%d,%d) F%d->F%d sig {yellow}%.2f{white} t={grey}%.1fs{white}\n"),
                                          Ev.EventId, Tint, *Ev.EventTag.ToString(), Ev.Cell.X, Ev.Cell.Y,
                                          Ev.PrimaryFaction.Index, Ev.SecondaryFaction.Index, Ev.Significance, Ev.WorldTime);
            }
            if (Recent.Num() == 0) {
                Detail += TEXT("{grey}(causal fabric empty)\n");
            }
        } else {
            Detail += TEXT("{red}Causal fabric not available.\n");
        }

        Detail += FString::Printf(TEXT("\n{cyan}Encounters ({yellow}%d{white}/{grey}%d{white}){white}\n"), EncounterCount, EncounterCap);
        if (Director) {
            static const TCHAR *EncStateName[] = {TEXT("Pending"), TEXT("Spawning"), TEXT("Active"), TEXT("Completing"), TEXT("Completed")};
            const TArray<FMythicActiveEncounter> &Encs = Director->GetActiveEncounters();
            for (const FMythicActiveEncounter &Enc : Encs) {
                const int32 Si = FMath::Clamp(static_cast<int32>(Enc.State), 0, 4);
                const TCHAR *Tint = (Enc.State == EMythicEncounterState::Active) ? TEXT("{red}") : (Enc.State == EMythicEncounterState::Pending) ? TEXT("{grey}") : TEXT("{yellow}");
                Detail += FString::Printf(TEXT("  #%u %s%s{white} (%s) @ (%d,%d) F%d ent {yellow}%d{white}\n"),
                                          Enc.EncounterId, Tint, *Enc.TemplateTag.ToString(), EncStateName[Si],
                                          Enc.Cell.X, Enc.Cell.Y, Enc.OriginFaction.Index, Enc.EntityCount);
            }
            if (Encs.Num() == 0) {
                Detail += TEXT("{grey}(no active encounters)\n");
            }
        } else {
            Detail += TEXT("{grey}(encounter director not available)\n");
        }

        if (const UMythicPersistentNPCRegistry *Deaths = LW->GetPersistentNPCRegistry()) {
            const TArray<FMythicPersistentDeathRecord> &Records = Deaths->GetDeathRecords();
            Detail += FString::Printf(TEXT("\n{cyan}Permadeaths (T2-3, total {yellow}%d{white}){white}\n"), Deaths->GetDeathCount());
            const int32 Start = FMath::Max(0, Records.Num() - 10);
            for (int32 i = Records.Num() - 1; i >= Start; --i) {
                const FMythicPersistentDeathRecord &Rec = Records[i];
                const double Age = WorldTime - Rec.DeathTime;
                Detail += FString::Printf(TEXT("  {grey}[X]{white} %s F%d @ (%d,%d) {grey}%.0fs ago{white}\n"),
                                          *Rec.RoleTag.GetTagName().ToString(), Rec.Faction.Index, Rec.DeathCell.X, Rec.DeathCell.Y, Age);
            }
            if (Records.Num() == 0) {
                Detail += TEXT("{grey}(no permadeaths recorded)\n");
            }
        }
        break;
    }
    case 7: {
        Detail += TEXT("{cyan}Environment{white}\n");
        UMythicEnvironmentSubsystem *Env = OwnerPC->GetGameInstance() ? OwnerPC->GetGameInstance()->GetSubsystem<UMythicEnvironmentSubsystem>() : nullptr;
        AMythicEnvironmentController *Ctrl = Env ? Env->GetEnvironmentController() : nullptr;
        if (!Env || !Ctrl) {
            Detail += TEXT("{red}Environment controller not found (no clock/weather in this world).\n");
            break;
        }
        const FTimespan Ts = Ctrl->GetTimespan();
        const FGameplayTag WeatherTag = Env->GetWeather();
        const bool bPaused = Env->IsWeatherPaused();
        const float SunYaw = Ctrl->GetSunPositionForCurrentTime();
        Detail += FString::Printf(TEXT("{white}Clock: {yellow}Y%d M%d (%s) D%d %02d:%02d{white}  phase: {yellow}%s{white}\n"),
                                  GetYear(Ts), GetMonthOfYear(Ts), SeasonToString(Env->GetSeason()), GetDayOfMonth(Ts),
                                  Ts.GetHours(), Ts.GetMinutes(), DayTimeToString(Env->GetDayTime()));
        Detail += FString::Printf(TEXT("{white}Weather: {yellow}%s{white}  cycle: %s\n"),
                                  WeatherTag.IsValid() ? *WeatherTag.ToString() : TEXT("(none)"), bPaused ? TEXT("{red}PAUSED{white}") : TEXT("{green}running{white}"));
        Detail += FString::Printf(TEXT("{white}Sun yaw: {yellow}%.1f deg{grey} (0=18h 90=00h 180=06h 270=12h){white}\n"), SunYaw);
        const UWeatherType *CurWeather = Ctrl->GetCurrentWeather();
        const UWeatherType *GoalWeather = Ctrl->GetGuaranteedTargetWeather();
        Detail += FString::Printf(TEXT("{white}Current type: {yellow}%s{white}  guaranteed goal: %s\n"),
                                  CurWeather && CurWeather->Tag.IsValid() ? *CurWeather->Tag.ToString() : TEXT("(none)"),
                                  GoalWeather && GoalWeather->Tag.IsValid() ? *FString::Printf(TEXT("{yellow}%s{white}"), *GoalWeather->Tag.ToString()) : TEXT("{grey}(stable - no pending goal){white}"));
        FString PercStr = TEXT("{grey}n/a (client){white}");
        if (const UMythicActionEventSubsystem *AE = World->GetSubsystem<UMythicActionEventSubsystem>()) {
            PercStr = FString::Printf(TEXT("{yellow}x%.2f{white}"), AE->GetPerceptionMultiplier());
        }
        Detail += FString::Printf(TEXT("{white}Weather types registered: {yellow}%d{white}  perception mult: %s\n"),
                                  Ctrl->GetWeatherTypes().Num(), *PercStr);
        {
            bool bActive = false;
            FGameplayTag TgtTag;
            float Prog = 0.0f;
            double ElapsedMin = 0.0;
            float LenMin = 0.0f;
            Ctrl->GetWeatherTransitionInfo(bActive, TgtTag, Prog, ElapsedMin, LenMin);
            if (bActive) {
                Detail += FString::Printf(TEXT("{white}Transition: {yellow}-> %s{white} {yellow}%.0f%%{white} (%.1f/%.1f min)\n"),
                                          TgtTag.IsValid() ? *TgtTag.ToString() : TEXT("(loading)"), Prog * 100.0f, ElapsedMin, LenMin);
            } else {
                Detail += TEXT("{white}Transition: {grey}(stable - no transition in progress){white}\n");
            }
        }
        if (UMythicEnvironmentHazardComponent *Haz = OwnerPC->FindComponentByClass<UMythicEnvironmentHazardComponent>()) {
            TArray<int32> HazIdx;
            TArray<FString> HazNames;
            Haz->GetActiveHazards(HazIdx, HazNames);
            if (HazNames.Num() > 0) {
                Detail += FString::Printf(TEXT("{white}Active hazards: {red}%s{white}\n"), *FString::Join(HazNames, TEXT(", ")));
            } else {
                Detail += TEXT("{white}Active hazards: {grey}(none){white}\n");
            }
        } else {
            Detail += TEXT("{white}Active hazards: {grey}(no hazard component on this PC){white}\n");
        }
        break;
    }
    case 8: {
        Detail += TEXT("{cyan}Cognition{white}\n");
        int32 Shown = 0;
        for (TActorIterator<AMythicNPCCharacter> It(World); It && Shown < 12; ++It) {
            AMythicNPCCharacter *NPC = *It;
            UMythicCognitiveBrainComponent *B = NPC ? NPC->CognitiveBrain : nullptr;
            if (!B) {
                continue;
            }
            ++Shown;
            const FMythicIntention &Intent = B->GetCurrentIntention();
            const FMythicCellCoord Home = B->GetHomeCell();
            const FMythicCellCoord Work = B->GetCachedWorkCell();
            Detail += FString::Printf(TEXT("{white}%s F%d%s role %s phase %s home(%d,%d) work(%d,%d)\n"),
                                      *B->GetDisplayName().ToString(), B->GetFaction().Index,
                                      B->IsSpyBrain() ? *FString::Printf(TEXT(" {red}[SPY trueF%d]{white}"), B->GetTrueFaction().Index) : TEXT(""),
                                      *B->GetRole().GetTagName().ToString(), PhaseToString(B->GetCachedSchedulePhase()),
                                      Home.X, Home.Y, Work.X, Work.Y);
            if (Intent.bValid) {
                const TCHAR *DTint = IsAcuteDesire(Intent.Desire.Type) ? TEXT("{red}") : TEXT("{yellow}");
                Detail += FString::Printf(TEXT("  Intention: %s%s{white} u=%.2f age %.0fs%s\n"),
                                          DTint, DesireTypeName(Intent.Desire.Type), Intent.Desire.Utility,
                                          WorldTime - Intent.CommitTime, Intent.bStarted ? TEXT(" {green}started{white}") : TEXT(""));
            } else {
                Detail += TEXT("  Intention: {grey}(none committed)\n");
            }
            TArray<FMythicBelief> Beliefs = B->GetBeliefsCopy();
            Beliefs.Sort([](const FMythicBelief &A, const FMythicBelief &C) { return A.Confidence > C.Confidence; });
            const int32 NB = FMath::Min(Beliefs.Num(), 4);
            for (int32 b = 0; b < NB; ++b) {
                const FMythicBelief &Bel = Beliefs[b];
                Detail += FString::Printf(TEXT("    bel %s @(%d,%d) conf {yellow}%.2f{white} hops %d\n"),
                                          *Bel.EventTag.ToString(), Bel.Cell.X, Bel.Cell.Y, Bel.Confidence, Bel.PropagationHops);
            }
            TArray<FMythicDesire> Desires = B->GetLastDesiresCopy();
            Desires.Sort([](const FMythicDesire &A, const FMythicDesire &C) { return A.Utility > C.Utility; });
            const int32 ND = FMath::Min(Desires.Num(), 3);
            if (ND > 0) {
                FString DLine = TEXT("    D:");
                for (int32 d = 0; d < ND; ++d) {
                    DLine += FString::Printf(TEXT(" %s %.2f"), DesireTypeName(Desires[d].Type), Desires[d].Utility);
                }
                Detail += DLine + TEXT("\n");
            }

            const FGameplayTag ActivityTag = NPC->GetCurrentActivityTag();
            EMythicSocialVerb LastVerb = EMythicSocialVerb::Greet;
            EMythicSocialReaction LastReact = EMythicSocialReaction::Neutral;
            double LastReactTime = 0.0;
            const bool bHasReaction = NPC->GetLastSocialReaction(LastVerb, LastReact, LastReactTime);
            {
                FString ActStr = ActivityTag.IsValid()
                                     ? FString::Printf(TEXT("{yellow}%s{white}"), *TagNameLeaf(ActivityTag.GetTagName()))
                                     : TEXT("{grey}(none){white}");
                FString ReactStr = bHasReaction
                                       ? FString::Printf(TEXT("%s%s -> %s%s {grey}%.0fs ago{white}"), SocialVerbName(LastVerb),
                                                         TEXT("{white}"), SocialReactionTint(LastReact), SocialReactionName(LastReact),
                                                         WorldTime - LastReactTime)
                                       : TEXT("{grey}(none yet){white}");
                Detail += FString::Printf(TEXT("    activity %s  lastReact %s\n"), *ActStr, *ReactStr);
            }
            {
                const FMythicAppearance &App = NPC->Appearance;
                const FMythicFactionId Fac = B->GetFaction();
                FColor FacCol = MythicFactionColor::DeterministicColorForId(Fac.IsValid() ? Fac.Index : 0);
                if (FDB && Fac.IsValid()) {
                    FMythicFactionData FData;
                    if (FDB->GetFaction(Fac, FData)) {
                        FacCol = MythicFactionColor::GetFactionColor(FData, Fac.Index);
                    }
                }
                Detail += FString::Printf(
                    TEXT("    look outfit {yellow}%d{white} body %d age %d %s skin %d hair %d parts[H%d/T%d/L%d/F%d] facCol #%02X%02X%02X prim #%02X%02X%02X\n"),
                    App.OutfitSetId, App.BodyType, App.AgeBracket, App.bIsFemale ? TEXT("F") : TEXT("M"),
                    App.SkinTone, App.HairTone, App.HeadPart, App.TorsoPart, App.LegsPart, App.FeetPart,
                    FacCol.R, FacCol.G, FacCol.B, App.PrimaryColor.R, App.PrimaryColor.G, App.PrimaryColor.B);
            }
        }
        if (Shown == 0) {
            Detail += TEXT("{grey}(no embodied NPCs with a cognitive brain)\n");
        }
        break;
    }
    case 9: {
        Detail += TEXT("{cyan}World history (crime / witness){white}\n");
        if (UMythicActionEventSubsystem *AE = World->GetSubsystem<UMythicActionEventSubsystem>()) {
            FMythicCrimeReportQueue &Queue = AE->GetCrimeReportQueue();
            Detail += FString::Printf(TEXT("{white}Pipeline: pending {yellow}%d{white} witnessResults {yellow}%d{white} crimeReports {yellow}%d{white}/%d perc {yellow}x%.2f{white}\n"),
                                      AE->GetPendingEvents().Num(), AE->GetPendingWitnessResults().Num(),
                                      Queue.PendingReports.Num(), FMythicCrimeReportQueue::MaxQueuedReports, AE->GetPerceptionMultiplier());
            const int32 Start = FMath::Max(0, Queue.PendingReports.Num() - 16);
            for (int32 i = Queue.PendingReports.Num() - 1; i >= Start; --i) {
                const FMythicCrimeRecord &Cr = Queue.PendingReports[i];
                const double Age = WorldTime - Cr.WorldTime;
                Detail += FString::Printf(TEXT("  %s%s{white} F%d>F%d @(%d,%d) wit %d hops %d conf {yellow}%.2f{white} %s {grey}%.0fs ago{white}\n"),
                                          MoralSeverityTint(Cr.Severity), MoralSeverityName(Cr.Severity),
                                          Cr.PerpFaction.Index, Cr.ViolatedFaction.Index, Cr.Cell.X, Cr.Cell.Y,
                                          Cr.DirectWitnessCount, Cr.PropagationHops, Cr.Confidence,
                                          Cr.bPropagated ? TEXT("{green}propagated{white}") : TEXT("{grey}pending{white}"), Age);
            }
            if (Queue.PendingReports.Num() == 0) {
                Detail += TEXT("{grey}(no crimes in the report queue)\n");
            }
            const TConstArrayView<FMythicCrimeRecord> Recent = AE->GetRecentCrimeIncidents();
            for (int32 Index = Recent.Num() - 1; Index >= FMath::Max(Recent.Num() - 6, 0); --Index) {
                const FMythicCrimeRecord &Crime = Recent[Index];
                Detail += FString::Printf(TEXT("  %s %s subject %s faction %d witnesses %u\n"),
                    *Crime.IncidentId.ToString(EGuidFormats::Short), CrimeKindName(Crime.Kind),
                    *Crime.SubjectEntityId.ToDebugString(), Crime.ViolatedFaction.Index, Crime.DirectWitnessCount);
            }
            const TConstArrayView<FMythicViolenceDecision> Decisions = AE->GetRecentViolenceDecisions();
            if (!Decisions.IsEmpty()) {
                Detail += TEXT("\n{cyan}Recent violence{white}\n");
                for (int32 Index = Decisions.Num() - 1; Index >= FMath::Max(Decisions.Num() - 6, 0); --Index) {
                    const FMythicViolenceDecision &Decision = Decisions[Index];
                    Detail += FString::Printf(TEXT("  %s | %s [%s] at (%d,%d)\n"),
                        *DescribeViolence(Decision), *Decision.VictimActorName.ToString(), *Decision.SubjectEntityId.ToDebugString(),
                        Decision.Cell.X, Decision.Cell.Y);
                    if (!Decision.BystanderWitnessIds.IsEmpty()) {
                        Detail += TEXT("    Bystander IDs");
                        for (const FMythicEntityId &WitnessId : Decision.BystanderWitnessIds) {
                            Detail += FString::Printf(TEXT(" %s"), *WitnessId.ToDebugString());
                        }
                        Detail += TEXT("\n");
                    }
                }
            }
            const TConstArrayView<FMythicFactionLawReview> Reviews = AE->GetRecentFactionLawDecisions();
            if (!Reviews.IsEmpty()) {
                Detail += TEXT("\n{cyan}Faction law{white}\n");
                for (int32 Index = Reviews.Num() - 1; Index >= FMath::Max(Reviews.Num() - 4, 0); --Index) {
                    const FMythicFactionLawReview &Review = Reviews[Index];
                    Detail += FString::Printf(TEXT("  %s | %s at (%d,%d)\n"), *TagNameLeaf(Review.ActionTag.GetTagName()),
                        *Review.SubjectEntityId.ToDebugString(), Review.Cell.X, Review.Cell.Y);
                    Detail += FString::Printf(TEXT("    %s\n"), *DescribeFactionLaw(Review, FDB));
                }
            }
        } else {
            Detail += TEXT("{grey}(crime pipeline server-only / not present in this world)\n");
        }
        if (PublicThreats) {
            const TConstArrayView<FMythicPublicDefenseResolution> Resolutions = PublicThreats->GetRecentDefenseResolutions();
            if (!Resolutions.IsEmpty()) {
                Detail += TEXT("\n{cyan}Public defense{white}\n");
                for (int32 Index = Resolutions.Num() - 1; Index >= FMath::Max(Resolutions.Num() - 6, 0); --Index) {
                    const FMythicPublicDefenseResolution &Resolution = Resolutions[Index];
                    const TCHAR *Source = Resolution.Source == EMythicPublicThreatSource::HarmToResident
                        ? TEXT("harm to resident") : TEXT("scripted threat");
                    Detail += FString::Printf(TEXT("  %s | %s | threat %s | defender %s | cell (%d,%d)\n"),
                        *DescribePublicDefense(Resolution), Source, *Resolution.ThreatActorName.ToString(),
                        *Resolution.DefenderActorName.ToString(), Resolution.Cell.X, Resolution.Cell.Y);
                    if (!Resolution.WitnessIds.IsEmpty()) {
                        Detail += TEXT("    Witness IDs");
                        for (const FMythicEntityId &WitnessId : Resolution.WitnessIds) {
                            Detail += FString::Printf(TEXT(" %s"), *WitnessId.ToDebugString());
                        }
                        Detail += TEXT("\n");
                    }
                }
            }
        }
        break;
    }
    case 10: {
        Detail += TEXT("{cyan}World state{white}\n");
        if (const AMythicGameState *MGS = World->GetGameState<AMythicGameState>()) {
            Detail += FString::Printf(TEXT("{white}World Tier {yellow}%d{white}/{grey}%d{white}\n"), MGS->WorldTier, MGS->MaxWorldTier);
            if (const UWorldTierAttributes *WTA = MGS->WorldTierAttributes) {
                Detail += FString::Printf(
                    TEXT("  {white}Mult: gold {yellow}%.2f{white} xp {yellow}%.2f{white} legend {yellow}%.2f{white} mythic {yellow}%.2f{white} | enemyHP {yellow}%.2f{white} enemyDmg {yellow}%.2f{white}\n"),
                    WTA->GetGoldDropRateMultiplier(), WTA->GetExperienceGainMultiplier(),
                    WTA->GetLegendaryDropRateMultiplier(), WTA->GetMythicDropRateMultiplier(),
                    WTA->GetEnemyHealthMultiplier(), WTA->GetEnemyDamageMultiplier());
            }
            int32 Providers = 0;
            int32 Available = 0;
            int32 Unavailable = 0;
            if (const UMythicHarvestWorldSubsystem *Harvest =
                    World->GetSubsystem<UMythicHarvestWorldSubsystem>()) {
                Harvest->GetNodeCounts(Providers, Available, Unavailable);
            }
            Detail += FString::Printf(
                TEXT("{white}Harvest: providers {yellow}%d{white} available {yellow}%d{white} unavailable {yellow}%d{white}\n"),
                Providers, Available, Unavailable);
        } else {
            Detail += TEXT("{grey}(no AMythicGameState - wrong game mode?)\n");
        }
        {
            int32 ToggN = 0;
            int32 ToggOn = 0;
            for (TActorIterator<AMythicToggleable> It(World); It; ++It) {
                if (AMythicToggleable *T = *It) {
                    ++ToggN;
                    if (T->IsOn()) {
                        ++ToggOn;
                    }
                }
            }
            Detail += FString::Printf(TEXT("{white}Toggleables: {yellow}%d{white} (on {green}%d{white})\n"), ToggN, ToggOn);
        }
        {
            int32 ContN = 0;
            for (TActorIterator<AMythicStorageContainer> It(World); It; ++It) {
                if (*It) {
                    ++ContN;
                }
            }
            Detail += FString::Printf(TEXT("{white}Containers: {yellow}%d{white}\n"), ContN);
        }
        {
            int32 StationN = 0;
            int32 ShownStation = 0;
            for (TActorIterator<AMythicConversionStation> It(World); It; ++It) {
                AMythicConversionStation *St = *It;
                if (!St) {
                    continue;
                }
                ++StationN;
                if (ShownStation >= 4) {
                    continue;
                }
                if (const UConversionStationComponent *Comp = St->GetConversionComponent()) {
                    const FConversionFuelState &Fuel = Comp->GetFuelState();
                    const FString Tags = Comp->GetStationTags().ToStringSimple();
                    if (ShownStation == 0) {
                        Detail += TEXT("\n{cyan}Conversion stations{white}\n");
                    }
                    ++ShownStation;
                    Detail += FString::Printf(TEXT("  {white}%s jobs {yellow}%d{white} fuel %s{white} buf {yellow}%.1fs{white} {grey}[%s]{white}\n"),
                                              Tags.IsEmpty() ? TEXT("(station)") : *Tags, Comp->GetJobs().Num(),
                                              Fuel.bBurning ? TEXT("{green}burning") : TEXT("{grey}idle"),
                                              Fuel.BufferedBurnSeconds, *St->GetName());
                }
            }
            if (StationN > 0) {
                Detail += FString::Printf(TEXT("{white}Conversion stations: {yellow}%d{white}\n"), StationN);
            }
        }
        uint64 SimTick = 0;
        float SimInterval = 0.0f;
        bool bSimRunning = false;
        if (LW->CopySimDiagnostics(SimTick, SimInterval, bSimRunning)) {
            Detail += FString::Printf(TEXT("{white}Sim thread: running %s tick {yellow}%llu{white} interval {yellow}%.2fs{white}\n"),
                                      bSimRunning ? TEXT("{green}Y{white}") : TEXT("{red}N{white}"),
                                      static_cast<unsigned long long>(SimTick), SimInterval);
        } else {
            Detail += TEXT("{grey}(no background sim thread)\n");
        }
        if (const UMythicSaveGameSubsystem *SG = OwnerPC->GetGameInstance() ? OwnerPC->GetGameInstance()->GetSubsystem<UMythicSaveGameSubsystem>() : nullptr) {
            Detail += FString::Printf(TEXT("{white}Save: in-flight writes {yellow}%d{white}  pending loads {yellow}%d{white}\n"),
                                      SG->GetInFlightSaveCount(), SG->GetPendingLoadCount());
        }
        if (const AMythicGameMode *GM = World->GetAuthGameMode<AMythicGameMode>()) {
            const float Remain = GM->GetAutosaveTimeRemaining();
            if (Remain >= 0.0f) {
                Detail += FString::Printf(TEXT("{white}Autosave in {yellow}%.0fs{white}  pending respawns {yellow}%d{white}\n"), Remain, GM->GetPendingRespawnCount());
            } else {
                Detail += FString::Printf(TEXT("{white}Autosave {grey}(timer inactive){white}  pending respawns {yellow}%d{white}\n"), GM->GetPendingRespawnCount());
            }
        } else {
            Detail += TEXT("{grey}(autosave/respawn - client, N/A)\n");
        }
        Detail += FString::Printf(TEXT("{white}Replicated proxies: factions {yellow}%d{white} encounters {yellow}%d{white}\n"),
                                  LW->GetAllFactionProxies().Num(), LW->GetAllEncounterProxies().Num());
        Detail += TEXT("\n{cyan}Creatures (nearest){white}\n");
        for (const FNearbyCreature& Entry : NearbyCreatures) {
            const FMythicCreatureFragment &Species = Entry.Species;
            Detail += FString::Printf(TEXT("  {green}%s{white} pk%d aggr %.2f %s %.1fm sim (%d,%d) %s (%d,%d) | %s\n"),
                *SpeciesIdToName(*LW, Species.SpeciesId), Species.PackId, Species.CurrentAggression,
                Entry.bEmbodied ? TEXT("body") : TEXT("sim"), FMath::Sqrt(Entry.DistanceSquared) / 100.0,
                Entry.Cell.X, Entry.Cell.Y, Species.IsDomestic() ? TEXT("farm") : TEXT("den"), Species.DenCell.X,
                Species.DenCell.Y, AdmissionStageName(Entry.Stage));
        }
        if (NearbyCreatures.IsEmpty()) {
            Detail += TEXT("{grey}(no creatures near the player)\n");
        }

        {
            Detail += TEXT("\n{cyan}Designer spawners (server){white}\n");
            TSet<FName> ShownIds;
            int32 SpawnerN = 0;
            int32 ShownSpawner = 0;
            for (TActorIterator<AMythicDesignerSpawner> It(World); It; ++It) {
                AMythicDesignerSpawner *Sp = *It;
                if (!Sp) {
                    continue;
                }
                ++SpawnerN;
                ShownIds.Add(Sp->DesignerId);
                if (ShownSpawner >= 16) {
                    continue;
                }
                ++ShownSpawner;

                const int32 Live = Sp->GetLiveCount();
                const int32 Ever = Sp->GetSpawnsEver();
                const int32 Remaining = FMath::Max(0, Sp->MaxSpawnsEver - Ever);
                const bool bPerma = Sp->IsPermaDead();
                const bool bMet = Sp->AreConditionsMet();
                double CooldownLeft = 0.0;
                if (const UMythicDesignerSpawnerRegistry *Reg = LW->GetDesignerSpawnerRegistry()) {
                    if (const FMythicDesignerSpawnerState *St = Reg->Find(Sp->DesignerId)) {
                        CooldownLeft = FMath::Max(0.0, (St->LastDeathTime + Sp->RespawnCooldownSeconds) - WorldTime);
                    }
                }
                const bool bAtCap = Live >= Sp->MaxConcurrent;
                const TCHAR *StateWord =
                    bPerma                         ? TEXT("{red}PERMADEAD{white}")
                    : (Remaining == 0)             ? TEXT("{grey}EXHAUSTED{white}")
                    : (CooldownLeft > 0.0)         ? TEXT("{yellow}COOLDOWN{white}")
                    : bAtCap                       ? TEXT("{yellow}AT-CAP{white}")
                    : (Live > 0)                   ? TEXT("{green}LIVE{white}")
                    : (bMet ? TEXT("{green}READY{white}") : TEXT("{grey}WAITING{white}"));

                Detail += FString::Printf(
                    TEXT("  {white}%s %s live {yellow}%d{white}/{grey}%d{white} rem {yellow}%d{white}/{grey}%d{white} cd {yellow}%.0fs{white} cond %s\n"),
                    Sp->DesignerId.IsNone() ? TEXT("{red}(NONE-id){white}") : *Sp->DesignerId.ToString(),
                    StateWord, Live, Sp->MaxConcurrent, Remaining, Sp->MaxSpawnsEver, CooldownLeft,
                    bMet ? TEXT("{green}met{white}") : TEXT("{grey}no{white}"));
            }
            if (SpawnerN > ShownSpawner) {
                Detail += FString::Printf(TEXT("  {grey}... %d more loaded spawner(s){white}\n"), SpawnerN - ShownSpawner);
            }

            if (const UMythicDesignerSpawnerRegistry *Reg = LW->GetDesignerSpawnerRegistry()) {
                TArray<FName> RegIds;
                Reg->GetAllDesignerIds(RegIds);
                int32 ShownReg = 0;
                for (const FName &Id : RegIds) {
                    if (ShownIds.Contains(Id)) {
                        continue;
                    }
                    if (ShownReg >= 8) {
                        Detail += TEXT("  {grey}... (more persisted, no actor){white}\n");
                        break;
                    }
                    ++ShownReg;
                    const FMythicDesignerSpawnerState *St = Reg->Find(Id);
                    Detail += FString::Printf(TEXT("  {grey}[persisted] %s spawnsEver {yellow}%d{white} perma %s{white}\n"),
                                              *Id.ToString(), St ? St->SpawnsEver : 0,
                                              (St && St->bPermaDead) ? TEXT("{red}Y") : TEXT("{grey}N"));
                }
                Detail += FString::Printf(TEXT("  {white}Spawners loaded {yellow}%d{white}  registry entries {yellow}%d{white}\n"),
                                          SpawnerN, RegIds.Num());
            } else if (SpawnerN == 0) {
                Detail += TEXT("  {grey}(no designer spawners placed){white}\n");
            }
        }

        {
            Detail += TEXT("\n{cyan}War map (client){white}\n");
            const ULocalPlayer *LP = OwnerPC->GetLocalPlayer();
            const UMythicWarMapSubsystem *WarMap = LP ? LP->GetSubsystem<UMythicWarMapSubsystem>() : nullptr;
            if (WarMap) {
                Detail += FString::Printf(
                    TEXT("  {white}Grid {yellow}%dx%d{white}  claimed cells {yellow}%d{white}  markers settl {yellow}%d{white} enc {yellow}%d{white}  legend {yellow}%d{white}\n"),
                    WarMap->GetGridWidth(), WarMap->GetGridHeight(), WarMap->GetAccumulatedClaimedCellCount(),
                    WarMap->GetLastSettlementMarkerCount(), WarMap->GetLastEncounterMarkerCount(),
                    WarMap->GetLastLegendEntryCount());
                TArray<FMythicWarMapLegendEntry> Legend;
                WarMap->GetLegendEntries(Legend);
                if (Legend.Num() > 0) {
                    FString CellsStr;
                    int32 ShownLeg = 0;
                    for (const FMythicWarMapLegendEntry &E : Legend) {
                        if (ShownLeg >= 12) {
                            CellsStr += TEXT(" ...");
                            break;
                        }
                        ++ShownLeg;
                        CellsStr += FString::Printf(TEXT(" {yellow}%s{white}:%d"),
                                                    E.DisplayName.IsEmpty() ? *FString::Printf(TEXT("F%d"), E.FactionId.Index)
                                                                            : *E.DisplayName.ToString(),
                                                    E.ControlledCellCount);
                    }
                    Detail += FString::Printf(TEXT("  {white}Cells/faction:%s\n"), *CellsStr);
                } else {
                    Detail += TEXT("  {grey}(no faction controls a cell yet - deltas not arrived){white}\n");
                }
            } else {
                Detail += TEXT("  {grey}(no local-player war-map subsystem - dedicated-server instance?){white}\n");
            }
        }
        break;
    }
    case 11: {
        Detail += TEXT("{cyan}Chronicle{white}\n");
        if (const UMythicWorldChronicleSubsystem *Chron = OwnerPC->GetGameInstance() ? OwnerPC->GetGameInstance()->GetSubsystem<UMythicWorldChronicleSubsystem>() : nullptr) {
            const TArray<FMythicChronicleEntry> Recent = Chron->GetRecentChronicle(8);
            Detail += FString::Printf(TEXT("{white}Chronicle: {yellow}%d{white} recent entries\n"), Recent.Num());
            for (int32 i = Recent.Num() - 1; i >= 0; --i) {
                const FMythicChronicleEntry &E = Recent[i];
                const FString Readable = UMythicWorldChronicleSubsystem::EventTagToReadable(E.EventTag);
                const TCHAR *Tint = (E.Significance >= 0.85f) ? TEXT("{red}") : (E.Significance >= 0.65f) ? TEXT("{yellow}") : TEXT("{grey}");
                Detail += FString::Printf(TEXT("  {grey}t%.0f{white} %ssig%.2f{white} {yellow}%s{white}: %s\n"),
                                          E.WorldTime, Tint, E.Significance, *Readable, *E.Text.ToString());
            }
            if (Recent.Num() == 0) {
                Detail += TEXT("{grey}(no chronicle entries yet - nothing significant has happened)\n");
            }
        } else {
            Detail += TEXT("{grey}(world chronicle subsystem not available)\n");
        }
        break;
    }
    case PopulationPane: {
        Detail += TEXT("{cyan}Population (who spawns){white}\n");
        Detail += WildlifeSummary;

        {
            Detail += FString::Printf(TEXT("\n{cyan}Role mix ({yellow}%d{white} distinct over {yellow}%d{white} NPCs){white}\n"),
                                      RoleCounts.Num(), TotalNPC);
            if (RoleCounts.Num() > 0) {
                RoleCounts.ValueSort([](const int32 &A, const int32 &B) { return A > B; });
                FString RoleLine;
                int32 ShownRole = 0;
                for (const TPair<FName, int32> &Pair : RoleCounts) {
                    if (ShownRole >= 24) {
                        RoleLine += TEXT(" ...");
                        break;
                    }
                    ++ShownRole;
                    RoleLine += FString::Printf(TEXT(" {yellow}%s{white}:%d"), *TagNameLeaf(Pair.Key), Pair.Value);
                }
                Detail += RoleLine + TEXT("\n");
            } else {
                Detail += TEXT("{grey}(no RoleTag stamped on any NPC)\n");
            }
        }

        if (bHasPlayerCell && FDB) {
            static const FMythicCellCoord NeighborOffsets[4] = {
                FMythicCellCoord(1, 0), FMythicCellCoord(-1, 0), FMythicCellCoord(0, 1), FMythicCellCoord(0, -1)};
            const int32 Half = 3;
            int32 ContestedCells = 0;
            int32 ShownGarrison = 0;
            FString GarrisonLines;
            for (int32 dy = -Half; dy <= Half; ++dy) {
                for (int32 dx = -Half; dx <= Half; ++dx) {
                    const FMythicCellCoord Coord(PlayerCell.X + dx, PlayerCell.Y + dy);
                    const FMythicTerritoryCell TC = Grid->GetCell(Coord);
                    if (!TC.DominantFaction.IsValid() || TC.bPlayerOwned) {
                        continue;
                    }
                    FMythicSettlementData SettlementScratch;
                    if (LW->CopySettlementAtCell(Coord, SettlementScratch)) {
                        continue;
                    }
                    FMythicFactionData FacData;
                    if (!FDB->GetFaction(TC.DominantFaction, FacData) || !FacData.bAlive || FacData.Status != EMythicFactionStatus::Active) {
                        continue;
                    }
                    const EMythicBiome Biome = Grid->GetBiomeAtCell(Coord);
                    const float BiomeMod = UMythicTerritoryPatrolSpawnerProcessor::BiomeGarrisonModifier(Biome);
                    const int32 MaxSoldiers = Settings ? Settings->MaxSoldiersPerControlledCell : 4;
                    const int32 MaxPerCell = Settings ? Settings->MaxEntitiesPerCell : 20;
                    const int32 BaseTarget = UMythicTerritoryPatrolSpawnerProcessor::ComputeTerritoryPatrolDensity(
                        FacData.MilitaryStrength, TC.Influence, MaxSoldiers, MaxPerCell);
                    int32 SoldierTarget = FMath::CeilToInt(static_cast<float>(BaseTarget) * BiomeMod);
                    SoldierTarget = FMath::Clamp(SoldierTarget, 0, FMath::Min(MaxSoldiers, MaxPerCell));
                    bool bContested = false;
                    for (const FMythicCellCoord &Offset : NeighborOffsets) {
                        const FMythicCellCoord NCell(Coord.X + Offset.X, Coord.Y + Offset.Y);
                        const FMythicTerritoryCell NTC = Grid->GetCell(NCell);
                        if (!NTC.DominantFaction.IsValid() || NTC.DominantFaction == TC.DominantFaction) {
                            continue;
                        }
                        if (FDB->GetRelationship(TC.DominantFaction, NTC.DominantFaction) == EMythicFactionRelation::Hostile) {
                            bContested = true;
                            break;
                        }
                    }
                    const int32 BoostedTarget = UMythicTerritoryPatrolSpawnerProcessor::ApplyContestedBorderBoost(
                        SoldierTarget, bContested, Settings ? Settings->ContestedBorderSoldierMultiplier : 1.0f,
                        MaxSoldiers, MaxPerCell);
                    if (bContested) {
                        ++ContestedCells;
                    }
                    if (bContested && ShownGarrison < 12) {
                        ++ShownGarrison;
                        GarrisonLines += FString::Printf(TEXT("  {red}FRONT{white} (%d,%d) F%d {grey}%s{white} base {yellow}%d{white} -> boosted {red}%d{white}\n"),
                                                         Coord.X, Coord.Y, TC.DominantFaction.Index, BiomeToString(Biome), SoldierTarget, BoostedTarget);
                    }
                }
            }
            Detail += FString::Printf(TEXT("\n{cyan}Garrison (7x7, contested {red}%d{white}, mult {yellow}x%.1f{white}){white}\n"),
                                      ContestedCells, Settings ? Settings->ContestedBorderSoldierMultiplier : 1.0f);
            if (ShownGarrison > 0) {
                Detail += GarrisonLines;
            } else {
                Detail += TEXT("{grey}(no contested-border cells near the player)\n");
            }
        }

        {
            Detail += TEXT("\n{cyan}Settlement spawn points (by purpose){white}\n");
            TArray<int32> Ids;
            LW->CopyAllSettlementIds(Ids);
            int32 Shown = 0;
            int32 TotalPoints = 0;
            for (const int32 Id : Ids) {
                FMythicSettlementData Data;
                if (!LW->CopySettlementById(Id, Data)) {
                    continue;
                }
                int32 ByPurpose[static_cast<int32>(EMythicSpawnPointPurpose::COUNT)] = {};
                for (const FMythicSpawnPoint &SP : Data.SpawnPoints) {
                    const int32 Pi = FMath::Clamp(static_cast<int32>(SP.Purpose), 0, static_cast<int32>(EMythicSpawnPointPurpose::COUNT) - 1);
                    ++ByPurpose[Pi];
                }
                TotalPoints += Data.SpawnPoints.Num();
                if (Shown >= 24) {
                    continue;
                }
                ++Shown;
                Detail += FString::Printf(TEXT("  {white}[%d] %s %spts {yellow}%d{white} {grey}(Civ %d Guard %d Enemy %d Any %d){white}\n"),
                                          Id, *Data.DisplayName.ToString(),
                                          Data.bIsHostileCamp ? TEXT("{red}[HOSTILE] {white}") : TEXT(""),
                                          Data.SpawnPoints.Num(),
                                          ByPurpose[static_cast<int32>(EMythicSpawnPointPurpose::Civilian)],
                                          ByPurpose[static_cast<int32>(EMythicSpawnPointPurpose::Guard)],
                                          ByPurpose[static_cast<int32>(EMythicSpawnPointPurpose::Enemy)],
                                          ByPurpose[static_cast<int32>(EMythicSpawnPointPurpose::Any)]);
            }
            if (Ids.Num() == 0) {
                Detail += TEXT("{grey}(no settlements)\n");
            } else if (TotalPoints == 0) {
                Detail += TEXT("{grey}(no spawn points generated - navmesh not ready / cell-center fallback in use)\n");
            }
        }

        {
            const TCHAR *CapTint = (MaxActiveGroups > 0 && ActiveGroupCount >= MaxActiveGroups) ? TEXT("{red}") : TEXT("{yellow}");
            Detail += FString::Printf(TEXT("\n{cyan}Groups (active %s%d{white}/{grey}%d{white}, members {yellow}%d{white}, leaders {yellow}%d{white}){white}\n"),
                                      CapTint, ActiveGroupCount, MaxActiveGroups, GroupMemberCount, GroupLeaderCount);
            if (GroupMembersByActivity.Num() > 0) {
                for (const TPair<FName, int32> &Pair : GroupMembersByActivity) {
                    Detail += FString::Printf(TEXT("  {yellow}%s{white} members {yellow}%d{white}\n"), *TagNameLeaf(Pair.Key), Pair.Value);
                }
            } else {
                Detail += TEXT("{grey}(no active groups)\n");
            }
        }

        {
            Detail += TEXT("\n{cyan}Kill feedback (faction Pop / Arms / Mil){white}\n");
            if (FDB) {
                FDB->ForEachAliveFaction([&Detail](FMythicFactionId Id, const FMythicFactionData &D) {
                    const TCHAR *ArmsTint = (D.Reserves.Arms <= 0.0f) ? TEXT("{red}") : TEXT("{green}");
                    const TCHAR *MilTint = (D.MilitaryStrength < 0.25f) ? TEXT("{red}") : (D.MilitaryStrength < 0.6f ? TEXT("{yellow}") : TEXT("{green}"));
                    Detail += FString::Printf(TEXT("  {white}[%d] {green}%s{white}: Pop {yellow}%d{white}  Arms %s%.1f{white}  Mil %s%.2f{white}\n"),
                                              Id.Index, *D.DisplayName.ToString(), D.Population,
                                              ArmsTint, D.Reserves.Arms, MilTint, D.MilitaryStrength);
                });
            } else {
                Detail += TEXT("{red}Faction DB not available.\n");
            }
        }
        break;
    }
    default:
        break;
    }

    FString Title = FString::Printf(TEXT("LivingWorld | %s | Server | %d overlay shapes"), DetailNames[ActiveDetail], ShapesDrawn);
    FString Range;
    if (bShowEntities) {
        Range = FString::Printf(TEXT("{white}Matches %d   Humanoids %d   Creatures %d\nT0 %d   T1 %d   T2 %d   T3 %d\n"),
            PopulationSample.NumMatches(), MatchingKinds[0], MatchingKinds[1], MatchingTiers[0], MatchingTiers[1], MatchingTiers[2], MatchingTiers[3]);
        if (!PopulationSample.NumMatches()) {
            Range += TEXT("{grey}No matching entities. [Ctrl+U] Clear filters  [M] Change range\n\n");
        } else if (MarkerPage.Order == EMythicPopulationOrder::Representative) {
            Range += FString::Printf(TEXT("{grey}Sample %d of %d at %d locations  [Alt+M] Browse all\n\n"),
                EntityMarkers.Num(), PopulationSample.NumMatches(), EntityGroups.Num());
        } else if (EntityMarkers.Num()) {
            Range += FString::Printf(TEXT("{grey}Showing %d-%d of %d at %d locations  [Alt+M] Next\n\n"),
                MarkerPage.Before + 1, MarkerPage.Before + EntityMarkers.Num(), PopulationSample.NumMatches(), EntityGroups.Num());
        } else {
            Range += TEXT("{grey}Empty page  [Alt+M] Sample  [Ctrl+U] Clear entity filters\n\n");
        }
    }
    FString LayerCounts;
    const auto CountLayer = [&](bool bEnabled, const TCHAR* Name, int32 Count) {
        if (bEnabled) {
            LayerCounts += FString::Printf(TEXT("  %s %d"), Name, Count);
        }
    };
    CountLayer(bShowTerritory, TEXT("territory"), BeforeSettlements - BeforeTerritory);
    CountLayer(bShowSettlements, TEXT("settlements"), BeforeEvents - BeforeSettlements);
    CountLayer(bShowEvents, TEXT("events"), BeforeRelationships - BeforeEvents);
    CountLayer(bShowRelationships, TEXT("relations"), BeforeDens - BeforeRelationships + ShapesDrawn - AfterThreats);
    CountLayer(bShowDens, TEXT("dens"), BeforeCrime - BeforeDens);
    CountLayer(bShowCrime, TEXT("crime"), BeforeThreats - BeforeCrime);
    CountLayer(bShowThreats, TEXT("threats"), AfterThreats - BeforeThreats);
    CountLayer(bShowPressure, TEXT("pressure"), PressureMarkers);
    if (!LayerCounts.IsEmpty()) {
        Range += TEXT("{white}Visible layer markers") + LayerCounts + TEXT("\n\n");
    }
    DataPack.bLocalWildlife = ActiveDetail == OverviewPane || ActiveDetail == PopulationPane;
    SetPanelText(Title, Range + (ActiveDetail == OverviewPane ? Header : Detail) + ControlsSummary());
}

void FGameplayDebuggerCategory_MythicLivingWorld::DrawWorldLabels(FGameplayDebuggerCanvasContext& Context, const FBox2D& Panel) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicLivingWorldDebug_DrawWorldLabels);
    UCanvas* Canvas = Context.Canvas.Get();
    if (!Canvas || WorldLabels.Entries.IsEmpty()) return;

    const float LineHeight = Context.GetLineHeight();
    if (LabelFont != Context.Font || LabelLineHeight != LineHeight) {
        LabelFont = Context.Font;
        LabelLineHeight = LineHeight;
        MeasuredLabels.Reset();
    }
    MeasuredLabels.SetNum(WorldLabels.Entries.Num(), EAllowShrinking::No);
    const FBox2D View(FVector2D(2.0, Context.DefaultY + 3.0 * LineHeight),
        FVector2D(Canvas->ClipX - 2.0, Canvas->ClipY - 2.0));
    TArray<FBox2D, TInlineAllocator<2 * MaxScreenLabels + 1>> Occupied;
    if (Panel.bIsValid) Occupied.Add(Panel);
    struct FCaption {
        int32 Index;
        FVector2D Anchor;
    };
    TArray<FCaption, TInlineAllocator<GMaxShapes>> Captions;
    for (int32 Index = 0; Index < WorldLabels.Entries.Num(); ++Index) {
        const FWorldLabel& Label = WorldLabels.Entries[Index];
        const FVector Projected = Canvas->Project(FVector(Label.Position));
        const FVector2D Anchor(Projected.X, Projected.Y);
        if (Projected.Z <= 0.0 || !View.IsInsideOrOn(Anchor) || (Panel.bIsValid && Panel.IsInsideOrOn(Anchor))) continue;
        if (Label.bDrawMarker) {
            const FVector2D Size(6.0, 6.0);
            const FVector2D Corner = Anchor - Size * 0.5;
            FCanvasTileItem Border(Corner, Size, FLinearColor::Black);
            Canvas->DrawItem(Border);
            FCanvasTileItem Dot(Corner + FVector2D(1.0, 1.0), Size - FVector2D(2.0, 2.0), FLinearColor(Label.Color));
            Canvas->DrawItem(Dot);
            Occupied.Emplace(Corner, Corner + Size);
        }
        if (!Label.Text.IsEmpty()) Captions.Add({Index, Anchor});
    }

    int32 Drawn = 0;
    for (const FCaption& Caption : Captions) {
        const FWorldLabel& Label = WorldLabels.Entries[Caption.Index];
        FMeasuredLabel& Measured = MeasuredLabels[Caption.Index];
        if (Measured.Text != Label.Text) {
            Measured.Text = Label.Text;
            float TextHeight = 0.f;
            Context.MeasureString(Label.Text, Measured.Width, TextHeight);
        }
        const FBox2D Bounds = MythicLivingWorldInspection::PlaceWorldLabel(Caption.Anchor,
            FVector2D(Measured.Width + 8.f, LineHeight + 4.f), View, Occupied);
        if (!Bounds.bIsValid) continue;
        Occupied.Add(Bounds);
        FCanvasTileItem Backdrop(Bounds.Min, Bounds.GetSize(), FLinearColor(0.015f, 0.02f, 0.025f, 0.84f));
        Backdrop.BlendMode = SE_BLEND_Translucent;
        Canvas->DrawItem(Backdrop);
        Context.PrintAt(Bounds.Min.X + 4.0, Bounds.Min.Y + 2.0, FColor::White, Label.Text);
        if (++Drawn == MaxScreenLabels) break;
    }
}

void FGameplayDebuggerCategory_MythicLivingWorld::DrawData(APlayerController *OwnerPC, FGameplayDebuggerCanvasContext &CanvasContext) {
    const UCanvas* Canvas = CanvasContext.Canvas.Get();
    if (!Canvas) {
        return;
    }
    if (DataPack.Title.IsEmpty()) {
        DrawWorldLabels(CanvasContext, FBox2D(ForceInit));
        return;
    }
    FString LocalInfo;
    if (DataPack.bLocalWildlife && OwnerPC) {
        const auto Wildlife = OwnerPC->GetWorld()->GetSubsystem<UMythicMassWildlifeSubsystem>()->GetPresentationStats();
        LocalInfo += FString::Printf(TEXT("\n{white}Local wildlife instances submitted %d | skeletal meshes replaced %d"),
            Wildlife.Instances, Wildlife.ReplacedBodies);
        const auto People = OwnerPC->GetWorld()->GetSubsystem<UMythicMassHumanoidSubsystem>()->GetPresentationStats();
        LocalInfo += FString::Printf(TEXT("\n{white}Local humanoids %d | fitted tracks %d/%d | replaced %d | batches %d active / %d retained | moving %d | bracing %d"),
            People.Instances, People.ReadyPartTracks, People.PartInstances, People.ReplacedBodies, People.ActiveMaterialBatches,
            People.MaterialBatches, People.Moving, People.Bracing);
    }
    if (ObservedCorpse != DataPack.CorpseIncident) {
        ObservedCorpse = DataPack.CorpseIncident;
        LocalCorpse.Reset();
        if (ObservedCorpse.IsValid() && OwnerPC) {
            for (TActorIterator<AMythicCorpse> It(OwnerPC->GetWorld()); It; ++It) {
                if (It->GetDeathIncidentId() == ObservedCorpse) {
                    LocalCorpse = *It;
                    break;
                }
            }
        }
    }
    if (const auto* Corpse = LocalCorpse.Get()) {
        LocalInfo += FString::Printf(TEXT("\n{white}Local death motion {yellow}%s {white}(%s)"),
            *Corpse->GetLocalMotionState().ToString(), *Corpse->GetLocalMotionReason().ToString());
    }
    if (DataPack.bLocalInput) {
        const auto* Controls = OwnerPC ? OwnerPC->FindComponentByClass<UMythicControlsComponent>() : nullptr;
        if (const FName Route = Controls ? Controls->GetLastPrimaryInputRoute() : NAME_None; !Route.IsNone()) {
            LocalInfo += FString::Printf(TEXT("\n{white}Last local primary input {yellow}%s"), *FName::NameToDisplayString(Route.ToString(), false));
        }
    }
    const float Left = DataPack.bExpanded ? CanvasContext.DefaultX : CanvasContext.CursorX;
    const float Top = CanvasContext.CursorY + 2.f;
    const float LineHeight = FMath::Max(1.f, CanvasContext.GetLineHeight());
    const float Width = DataPack.bExpanded ? Canvas->ClipX * 0.48f - Left : FMath::Min(850.f, Canvas->ClipX - Left);
    const float AvailableHeight = Canvas->ClipY - Top - 4.f;
    constexpr float HorizontalPadding = 6.f;
    const float TextWidth = Width - 2.f * HorizontalPadding;
    if (TextWidth <= 0.f || AvailableHeight <= 0.f) {
        DrawWorldLabels(CanvasContext, FBox2D(ForceInit));
        return;
    }
    FString CombinedText;
    if (!LocalInfo.IsEmpty()) {
        CombinedText = DataPack.Summary + LocalInfo;
    }
    const FString& Text = LocalInfo.IsEmpty() ? DataPack.Summary : CombinedText;
    const bool bFontChanged = CachedFont != CanvasContext.Font || CachedLineHeight != LineHeight;
    const bool bReflow = bFontChanged || CachedWidth != Width;
    if (bFontChanged) {
        CachedFont = CanvasContext.Font;
        CachedLineHeight = LineHeight;
        GlyphAdvances.Reset();
    }
    CachedWidth = Width;
    const auto GlyphWidth = [&](TCHAR Character) {
        if (const float* Existing = GlyphAdvances.Find(Character)) {
            return *Existing;
        }
        float X = 0.f, Y = 0.f;
        CanvasContext.MeasureString(FString::Chr(Character), X, Y);
        GlyphAdvances.Add(Character, X);
        return X;
    };
    if (bReflow || CachedTitle != DataPack.Title) {
        CachedTitle = DataPack.Title;
        MythicLivingWorldInspection::WrapPanelText(TEXT("{cyan}") + CachedTitle, TextWidth, GlyphWidth, TitleRows);
    }
    if (bReflow || CachedText != Text) {
        CachedText = Text;
        MythicLivingWorldInspection::WrapPanelText(Text, TextWidth, GlyphWidth, WrappedRows);
    }
    const auto Layout = MythicLivingWorldInspection::LayoutPanel(AvailableHeight, LineHeight, TitleRows.Num());
    const int32 Capacity = Layout.BodyRows;
    if (Capacity == 0) {
        DrawWorldLabels(CanvasContext, FBox2D(ForceInit));
        return;
    }
    LocalPageCount = FMath::Max(1, FMath::DivideAndRoundUp(WrappedRows.Num(), Capacity));
    if (DrawnViewRevision != DataPack.ViewRevision || DrawnBlock != DataPack.Block) {
        LocalPage = DrawnViewRevision == DataPack.ViewRevision && DataPack.Block < DrawnBlock ? LocalPageCount - 1 : 0;
        DrawnViewRevision = DataPack.ViewRevision;
        DrawnBlock = DataPack.Block;
    }
    LocalPage = FMath::Clamp(LocalPage, 0, LocalPageCount - 1);
    const int32 First = LocalPage * Capacity;
    const int32 Visible = FMath::Min(Capacity, WrappedRows.Num() - First);
    const float Height = DataPack.bExpanded ? AvailableHeight : Layout.BodyTop + Visible * LineHeight + Layout.FooterHeight;
    const float BoxLeft = Left - 4.f;
    const float TextX = BoxLeft + HorizontalPadding;
    const float FooterY = Top + Height - Layout.Padding - LineHeight;
    DrawWorldLabels(CanvasContext, FBox2D(FVector2D(BoxLeft, Top), FVector2D(BoxLeft + Width, Top + Height)));
    const auto DrawBand = [&](float Y, float BandHeight, FLinearColor Color) {
        FCanvasTileItem Band(FVector2D::ZeroVector, FVector2D(Width, BandHeight), Color);
        Band.BlendMode = SE_BLEND_Translucent;
        CanvasContext.DrawItem(Band, BoxLeft, Y);
    };
    DrawBand(Top, Height, FLinearColor(0.02f, 0.03f, 0.04f, 0.8f));
    const FLinearColor Divider(0.22f, 0.45f, 0.50f, 0.9f);
    DrawBand(Top + Layout.BodyTop - Layout.SectionGap * 0.5f, 1.f, Divider);
    DrawBand(FooterY - Layout.SectionGap * 0.5f, 1.f, Divider);
    for (int32 Index = 0; Index < TitleRows.Num(); ++Index) {
        CanvasContext.PrintAt(TextX, Top + Layout.Padding + Index * LineHeight, TitleRows[Index]);
    }
    for (int32 Index = 0; Index < Visible; ++Index) {
        CanvasContext.PrintAt(TextX, Top + Layout.BodyTop + Index * LineHeight, WrappedRows[First + Index]);
    }
    FString Footer = DataPack.bShowHelp ? TEXT("[H] Return") : TEXT("[H] Controls");
    if (LocalPageCount > 1 || DataPack.BlockCount > 1) {
        Footer += FString::Printf(TEXT("   [PgUp/Dn] %d/%d"), LocalPage + 1, LocalPageCount);
    }
    if (DataPack.BlockCount > 1) {
        Footer += FString::Printf(TEXT("   Block %d/%d"), DataPack.Block + 1, DataPack.BlockCount);
    }
    const auto TextFits = [&](const FString& Label) {
        float Used = 0.f;
        for (TCHAR Character : Label) {
            Used += GlyphWidth(Character);
        }
        return Used <= TextWidth;
    };
    if (!DataPack.bShowHelp) {
        const FString WithActions = TEXT("[I] Inspect   [Ctrl+I] Watch   ") + Footer;
        if (TextFits(WithActions)) {
            Footer = WithActions;
        } else if (TextFits(TEXT("[Ctrl+I] Watch   ") + Footer)) {
            Footer = TEXT("[Ctrl+I] Watch   ") + Footer;
        }
    }
    if (!TextFits(Footer)) {
        Footer = FString::Printf(TEXT("[H]  [Pg] %d/%d"), LocalPage + 1, LocalPageCount);
    }
    if (TextFits(Footer)) {
        CanvasContext.PrintAt(TextX, FooterY, TEXT("{cyan}") + Footer);
    }
    CanvasContext.CursorY = Top + Height + 2.f;
}

#endif
