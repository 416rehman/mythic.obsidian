#include "MythicLivingWorldInspection.h"
#include "MythicDebugPopulation.h"

#if WITH_GAMEPLAY_DEBUGGER

#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "AI/Cognition/CognitiveBrainComponent.h"
#include "AI/NPCs/MythicNPCCharacter.h"
#include "AI/NPCs/MythicAIController.h"
#include "Character/Appearance/MythicAppearanceRenderer.h"
#include "CollisionQueryParams.h"
#include "Components/ActorComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicAttributeProvenance.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/InventoryProviderInterface.h"
#include "GameplayTagsManager.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/Tags/MythicMassTags.h"
#include "MassEntityView.h"
#include "Mass/EntityFragments.h"
#include "MassExecutionContext.h"
#include "UI/ViewModels/MythicStatDisplay.h"
#include "World/Death/MythicCorpse.h"
#include "World/Entity/MythicEntityPresentationComponent.h"
#include "Settings/MythicPopulationSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Social/SocialGraph.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

namespace {
struct FInspectionRange {
    double RadiusCm;
    const TCHAR* Label;
};

constexpr FInspectionRange InspectionRanges[] = {
    {2500., TEXT("25 m")}, {5000., TEXT("50 m")}, {10000., TEXT("100 m")}, {20000., TEXT("200 m")},
    {50000., TEXT("500 m")}, {100000., TEXT("1 km")}, {200000., TEXT("2 km")}, {500000., TEXT("5 km")},
    {1000000., TEXT("10 km")}, {0., TEXT("whole world")}
};

struct FInspectionTier {
    EMythicSignificanceTier Tier;
    const TCHAR* Label;
};

constexpr FInspectionTier Tiers[] = {
    {EMythicSignificanceTier::Tier0_Ambient, TEXT("T0 Ambient")},
    {EMythicSignificanceTier::Tier1_Reactive, TEXT("T1 Reactive")},
};
constexpr int32 UnchangedAttributesPerLine = 6;

const TCHAR* YesNo(bool bValue) { return bValue ? TEXT("yes") : TEXT("no"); }

FString SafeText(FString Text) {
    Text.ReplaceInline(TEXT("{"), TEXT("("));
    Text.ReplaceInline(TEXT("}"), TEXT(")"));
    Text.ReplaceInline(TEXT("\n"), TEXT(" "));
    Text.ReplaceInline(TEXT("\r"), TEXT(""));
    return Text;
}

FMythicEntityId ReadId(const AActor& Actor) {
    if (const auto* Corpse = Cast<AMythicCorpse>(&Actor)) {
        return Corpse->GetSourceEntityId();
    }
    if (const auto* Presentation = Actor.FindComponentByClass<UMythicEntityPresentationComponent>()) {
        if (Presentation->GetAuthorityEntityId().IsValid()) {
            return Presentation->GetAuthorityEntityId();
        }
    }
    if (const auto* NPC = Cast<AMythicNPCCharacter>(&Actor)) {
        return NPC->GetNPCDataRef().EntityId;
    }
    return {};
}

template<typename T>
const T* Fragment(const FMassEntityManager& Mass, FMassEntityHandle Handle) {
    return Mass.IsEntityValid(Handle) ? Mass.GetFragmentDataPtr<T>(Handle) : nullptr;
}

template<typename T>
FString EnumLabel(T Value) {
    return StaticEnum<T>()->GetDisplayNameTextByValue(static_cast<int64>(Value)).ToString();
}

void AddLine(FString& Text, FString Row) {
    Text += SafeText(MoveTemp(Row));
    Text += TEXT("\n");
}

void AppendAttributeBreakdowns(FString& Text, UAbilitySystemComponent& ASC) {
    auto* MythicASC = Cast<UMythicAbilitySystemComponent>(&ASC);
    if (!MythicASC) {
        AddLine(Text, TEXT("No Mythic ability system, so no breakdown."));
        return;
    }
    TArray<FMythicAttributeBreakdown> Modified;
    MythicASC->ReadModifiedAttributes(Modified);
    Modified.Sort([](const FMythicAttributeBreakdown& A, const FMythicAttributeBreakdown& B) {
        return A.Attribute.GetName() < B.Attribute.GetName();
    });
    AddLine(Text, FString::Printf(TEXT("Modified (%d)"), Modified.Num()));
    for (const FMythicAttributeBreakdown& Breakdown : Modified) {
        AddLine(Text, TEXT("  ") + MythicStatDisplay::DescribeBreakdownSummary(Breakdown, ASC.GetNumericAttribute(Breakdown.Attribute)));
    }

    TArray<FGameplayAttribute> Attributes;
    ASC.GetAllAttributes(Attributes);
    Attributes.Sort([](const FGameplayAttribute& A, const FGameplayAttribute& B) { return A.GetName() < B.GetName(); });
    TArray<FString> Unchanged;
    for (const FGameplayAttribute& Attribute : Attributes) {
        if (!Modified.ContainsByPredicate([&Attribute](const FMythicAttributeBreakdown& Breakdown) { return Breakdown.Attribute == Attribute; })) {
            Unchanged.Add(FString::Printf(TEXT("%s=%s"), *Attribute.GetName(), *FString::SanitizeFloat(ASC.GetNumericAttribute(Attribute))));
        }
    }
    AddLine(Text, FString::Printf(TEXT("Unchanged (%d)"), Unchanged.Num()));
    for (int32 First = 0; First < Unchanged.Num(); First += UnchangedAttributesPerLine) {
        const int32 Count = FMath::Min(UnchangedAttributesPerLine, Unchanged.Num() - First);
        AddLine(Text, TEXT("  ") + FString::Join(TArrayView<const FString>(Unchanged.GetData() + First, Count), TEXT(" ")));
    }

    TArray<FString> Lines;
    for (const FMythicAttributeBreakdown& Breakdown : Modified) {
        Lines.Reset();
        MythicStatDisplay::AppendBreakdownLines(Breakdown, ASC.GetNumericAttribute(Breakdown.Attribute), Lines);
        for (FString& Line : Lines) {
            AddLine(Text, MoveTemp(Line));
        }
    }
}

void AppendDecisions(FString& Text, const AActor* Actor, FMassEntityHandle Handle, const FMassEntityManager& Mass,
    const UMythicLivingWorldSubsystem& LW) {
    float Hunger, Thirst;
    const auto* Identity = Fragment<FMythicIdentityFragment>(Mass, Handle);
    if (Identity) {
        const auto Profile = FMythicDebugProfile::Read(*Identity, Fragment<FMythicNpcFightFragment>(Mass, Handle),
            Fragment<FMythicScheduleFragment>(Mass, Handle), Fragment<FMythicNpcAgentFragment>(Mass, Handle));
        AddLine(Text, FString::Printf(TEXT("%s | intent %s"), *Profile.Describe(), *Profile.Intent.GetTagLeafName().ToString()));
        AddLine(Text, TEXT("Traits | ") + Profile.Traits().ToStringSimple());
    }
    if (Identity && LW.ReadNpcNeeds(Handle, Identity->GetEntityId(), Hunger, Thirst)) {
        AddLine(Text, FString::Printf(TEXT("Needs | hunger %.2f | thirst %.2f"), Hunger, Thirst));
    }
    if (const auto* Habitat = Fragment<FMythicHabitatFragment>(Mass, Handle)) {
        AddLine(Text, FString::Printf(TEXT("Ecology | pack %llu | den (%d,%d) | territorial radius %u cells"),
            Habitat->PackId, Habitat->DenCell.X, Habitat->DenCell.Y, Habitat->TerritorialRadius));
        AddLine(Text, FString::Printf(TEXT("Aggression base %.2f current %.2f | ecology %.2f | herd threat %.2f | livestock %s"),
            Habitat->BaseAggression, Habitat->CurrentAggression, Habitat->EcologicalPressure, Habitat->HerdThreat,
            YesNo(Habitat->IsDomestic())));
    }
    if (const auto* Schedule = Fragment<FMythicScheduleFragment>(Mass, Handle)) {
        AddLine(Text, FString::Printf(TEXT("%s | home (%d,%d) | work (%d,%d)"), *EnumLabel(Schedule->Phase),
            Schedule->HomeCell.X, Schedule->HomeCell.Y, Schedule->WorkCell.X, Schedule->WorkCell.Y));
    }
    if (const auto* Psy = Fragment<FMythicPsychodynamicFragment>(Mass, Handle)) {
        AddLine(Text, FString::Printf(TEXT("Pressure | despaired %s | last event %.1fs | fight target %s"),
            YesNo(Psy->bDespaired), Psy->LastEventTime,
            Psy->FightTargetEntity.IsSet() ? *Psy->FightTargetEntity.DebugGetDescription() : TEXT("none")));
        for (int32 Channel = 0; Channel < PressureChannelCount; ++Channel) {
            AddLine(Text, FString::Printf(TEXT("  %s %.2f"), *EnumLabel(static_cast<EMythicPressureChannel>(Channel)), Psy->Pressure[Channel]));
        }
    }
    if (!Actor) return;
    if (const auto* Pawn = Cast<APawn>(Actor)) {
        const AController* Controller = Pawn->GetController();
        if (const auto* HumanoidAI = Cast<AMythicAIController>(Controller)) {
            FMythicAIDebugState Debug;
            HumanoidAI->CopyAIDebugState(Debug);
            constexpr const TCHAR* Responses[] = {TEXT("idle"), TEXT("commit"), TEXT("watch"), TEXT("retreat")};
            AddLine(Text, FString::Printf(TEXT("%s | target %s | ordered %s | assessment available %s"),
                Responses[static_cast<uint8>(Debug.EncounterResponse)], *GetNameSafe(HumanoidAI->GetCurrentHostileTarget()),
                YesNo(Debug.bEncounterOrdered), YesNo(Debug.bEncounterAssessed)));
            AddLine(Text, FString::Printf(TEXT("Risk %.2f | advantage %+.2f | readiness %.2f | patrol leg %d | leash %.0f cm"),
                Debug.EncounterRisk, Debug.EncounterAdvantage, Debug.EncounterReadiness, Debug.PatrolLegIndex, Debug.LeashRange));
        }
    }
    if (const auto* Brain = Actor->FindComponentByClass<UMythicCognitiveBrainComponent>(); Brain && Brain->GetSourceEntity().IsSet()) {
        const FMythicIntention& Intention = Brain->GetCurrentIntention();
        if (Intention.bValid) {
            AddLine(Text, FString::Printf(TEXT("Intention %s | score %.2f | target cell (%d,%d) | committed %.1fs | started %s"),
                *EnumLabel(Intention.Desire.Type), Intention.Desire.Utility, Intention.Desire.TargetCell.X, Intention.Desire.TargetCell.Y,
                Intention.CommitTime, YesNo(Intention.bStarted)));
        }
        for (const FMythicDesire& Desire : Brain->GetLastDesires()) {
            AddLine(Text, FString::Printf(TEXT("Candidate %s | utility %.2f | cell (%d,%d) | source event #%u"),
                *EnumLabel(Desire.Type), Desire.Utility, Desire.TargetCell.X, Desire.TargetCell.Y, Desire.SourceEventId));
        }
        for (const FMythicBelief& Belief : Brain->GetBeliefs()) {
            AddLine(Text, FString::Printf(TEXT("Belief %s | confidence %.2f | cell (%d,%d) | source event #%u"),
                *Belief.EventTag.ToString(), Belief.Confidence, Belief.Cell.X, Belief.Cell.Y, Belief.SourceEventId));
        }
    }
    AddLine(Text, FString::Printf(TEXT("Recent encounter strain %.2f"), LW.ReadRecentEncounterStrain(*Actor)));
}

void AppendInventory(FString& Text, const AActor* Actor, const FMythicResidentRecord* Resident) {
    const auto* Provider = Cast<IInventoryProviderInterface>(Actor);
    if (Provider) {
        for (const UMythicInventoryComponent* Inventory : Provider->GetInventoryView()) {
            if (!Inventory) {
                continue;
            }
            const auto& Slots = Inventory->GetAllSlots();
            AddLine(Text, FString::Printf(TEXT("%s | %d slots"), *Inventory->GetName(), Slots.Num()));
            for (const FMythicInventorySlotEntry& Slot : Slots) {
                if (const auto* Item = Slot.SlottedItemInstance.Get()) {
                    AddLine(Text, FString::Printf(TEXT("  [%d] %s | %s x%d | equipment effects %s"),
                        Slot.EntryIndex, *Slot.GroupTag.ToString(), *GetNameSafe(Item->GetItemDefinition()),
                        Item->GetStacks(), YesNo(Slot.AppliesEquipmentEffects())));
                }
            }
        }
    }
    if (Resident) {
        AddLine(Text, FString::Printf(TEXT("Resident inventory snapshot %d bytes | claimed from corpse %s"),
            Resident->InventorySnapshot.Num(), YesNo(Resident->bPossessionsClaimed)));
        for (const FMythicResidentPossession& Possession : Resident->Possessions) {
            AddLine(Text, FString::Printf(TEXT("  Possession %s x%d"), *Possession.Definition.GetAssetName(), Possession.Quantity));
        }
    }
    if (Text.IsEmpty()) {
        AddLine(Text, TEXT("This subject exposes no inventory."));
    }
}

FGameplayTag CurrentIntent(const FMythicNpcFightFragment* Fight, const FMythicScheduleFragment* Schedule,
    const FMythicNpcAgentFragment* Agent) {
    if (Fight) {
        switch (Fight->Reaction) {
        case EMythicEncounterMode::Roam: return TAG_NPC_INTENT_ROAM;
        case EMythicEncounterMode::Regroup: return TAG_NPC_INTENT_REGROUP;
        case EMythicEncounterMode::Flee: return TAG_NPC_INTENT_FLEE;
        case EMythicEncounterMode::Hunt: return TAG_NPC_INTENT_HUNT;
        case EMythicEncounterMode::Defend: return TAG_NPC_INTENT_DEFEND;
        case EMythicEncounterMode::Contest: return TAG_NPC_INTENT_CONTEST;
        case EMythicEncounterMode::Confined: return TAG_NPC_INTENT_CONFINED;
        case EMythicEncounterMode::Watch: return TAG_NPC_INTENT_WATCH;
        case EMythicEncounterMode::Avoid: return TAG_NPC_INTENT_AVOID;
        case EMythicEncounterMode::Idle: break;
        }
    }
    if (Agent && Agent->bTravel) return TAG_NPC_INTENT_TRAVEL;
    if (Schedule) {
        switch (Schedule->Phase) {
        case EMythicSchedulePhase::Work: return TAG_NPC_INTENT_WORK;
        case EMythicSchedulePhase::Rest: return TAG_NPC_INTENT_REST;
        case EMythicSchedulePhase::Social: return TAG_NPC_INTENT_SOCIAL;
        case EMythicSchedulePhase::Travel: return TAG_NPC_INTENT_TRAVEL;
        case EMythicSchedulePhase::Idle: return TAG_NPC_INTENT_IDLE;
        }
    }
    return Agent && Agent->RoamRadius > 0.f && !Agent->bHold ? TAG_NPC_INTENT_ROAM : TAG_NPC_INTENT_IDLE;
}

void AdvanceTag(FGameplayTag& Current, TConstArrayView<FGameplayTag> Choices) {
    const int32 Next = Choices.IndexOfByKey(Current) + 1;
    Current = Choices.IsValidIndex(Next) ? Choices[Next] : FGameplayTag{};
}

void CycleTag(FGameplayTag& Current, FGameplayTag Root) {
    TArray<FGameplayTag> Choices = UGameplayTagsManager::Get().RequestGameplayTagChildren(Root).GetGameplayTagArray();
    Choices.Sort([](FGameplayTag A, FGameplayTag B) { return A.GetTagName().LexicalLess(B.GetTagName()); });
    AdvanceTag(Current, Choices);
}
}

void FMythicInspectionRows::Configure(FMassEntityQuery& Query) {
    Query.AddRequirement<FMythicIdentityFragment>(EMassFragmentAccess::ReadOnly);
    Query.AddRequirement<FMythicSignificanceFragment>(EMassFragmentAccess::ReadOnly);
    Query.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    Query.AddRequirement<FMythicScheduleFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    Query.AddRequirement<FMythicNpcFightFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    Query.AddRequirement<FMythicNpcAgentFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
    Query.AddTagRequirement<FMythicNPCTag>(EMassFragmentPresence::All);
}

FMythicInspectionRows::FMythicInspectionRows(FMassExecutionContext& Chunk)
    : Identities(Chunk.GetFragmentView<FMythicIdentityFragment>()),
      Schedules(Chunk.GetFragmentView<FMythicScheduleFragment>()),
      Agents(Chunk.GetFragmentView<FMythicNpcAgentFragment>()),
      Fights(Chunk.GetFragmentView<FMythicNpcFightFragment>()) {}

FMythicDebugProfile FMythicInspectionRows::Profile(int32 Index) const {
    return FMythicDebugProfile::Read(Identities[Index], Fights.IsEmpty() ? nullptr : &Fights[Index],
        Schedules.IsEmpty() ? nullptr : &Schedules[Index], Agents.IsEmpty() ? nullptr : &Agents[Index]);
}

void FMythicDebugTierHistory::Observe(const FMythicEntityId& Id, const FMythicSignificanceFragment* Status,
    double WorldTime, double DistanceCm, bool bApproximate) {
    if (Subject != Id || (!Samples.IsEmpty() && Samples.Last().WorldTime > WorldTime)) {
        Subject = Id;
        Samples.Reset();
    }
    if (!Id.IsValid() || !Status || (!Samples.IsEmpty() && Samples.Last().Tier == Status->Tier)) {
        return;
    }
    if (Samples.Num() == Capacity) {
        Samples.RemoveAt(0, EAllowShrinking::No);
    }
    Samples.Add(FSample{WorldTime, DistanceCm, Status->Score, Status->Tier, bApproximate});
}

FMythicDebugProfile FMythicDebugProfile::Read(const FMythicIdentityFragment& Identity, const FMythicNpcFightFragment* Fight,
    const FMythicScheduleFragment* Schedule, const FMythicNpcAgentFragment* Agent) {
    return {Identity.GetKindTag(), Identity.GetRoleTag(), Identity.GetFaction(), CurrentIntent(Fight, Schedule, Agent), Identity.GetAssignment()};
}

const FGameplayTagContainer& FMythicDebugProfile::Traits() const {
    if (Assignment.IsValid()) {
        if (const auto* Job = MythicNpcSpawner::GetRoles().FindAssignment(Assignment)) return Job->Traits;
    }
    const auto* Definition = MythicNpcSpawner::GetKinds().Find(Kind);
    return Definition ? Definition->Traits : FGameplayTagContainer::EmptyContainer;
}

FString FMythicDebugProfile::Describe() const {
    const auto* Definition = MythicNpcSpawner::GetKinds().Find(Kind);
    FString Result = Definition ? Definition->Profile.DisplayName.ToString() : Kind.ToString();
    if (Role.IsValid()) Result += TEXT(" / ") + Role.GetTagLeafName().ToString();
    if (Assignment.IsValid()) Result += TEXT(" / ") + Assignment.GetTagLeafName().ToString();
    return Result;
}

void FMythicWorldMarkerFilter::CycleKind() {
    AdvanceTag(Kind, MythicNpcSpawner::GetKinds().KindRelations.GetTags());
}

void FMythicWorldMarkerFilter::CycleRole() { CycleTag(Role, TAG_NPC_ROLE); }
void FMythicWorldMarkerFilter::CycleTrait() { CycleTag(Trait, TAG_NPC_TRAIT); }
void FMythicWorldMarkerFilter::CycleIntent() { CycleTag(Intent, TAG_NPC_INTENT); }

void FMythicWorldMarkerFilter::CycleDensity() {
    const int32 Count = UMythicPopulationSettings::Get().Inspection.MarkerCounts.Num();
    DensityIndex = Count > 0 ? (DensityIndex + 1) % Count : 0;
}

void FMythicWorldMarkerFilter::CycleRange() {
    RangeIndex = (RangeIndex + 1) % UE_ARRAY_COUNT(InspectionRanges);
}

void FMythicWorldMarkerFilter::CycleTier() {
    if (++TierIndex == UE_ARRAY_COUNT(Tiers)) {
        TierIndex = INDEX_NONE;
    }
}

void FMythicWorldMarkerFilter::CycleBody() {
    Body = static_cast<EBody>((static_cast<int32>(Body) + 1) % static_cast<int32>(EBody::Count));
}

void FMythicWorldMarkerFilter::ClearPredicates() {
    Kind = {};
    Role = {};
    Trait = {};
    Intent = {};
    Query.Clear();
    TierIndex = INDEX_NONE;
    Body = EBody::Any;
    Faction = {};
    bOuterBand = false;
}

double FMythicWorldMarkerFilter::GetRange(double WholeWorldRadius) const {
    return InspectionRanges[RangeIndex].RadiusCm > 0. ? InspectionRanges[RangeIndex].RadiusCm : WholeWorldRadius;
}

FString FMythicWorldMarkerFilter::GetRangeLabel() const {
    if (!bOuterBand) {
        return InspectionRanges[RangeIndex].Label;
    }
    const TCHAR* Inner = RangeIndex > 0 ? InspectionRanges[RangeIndex - 1].Label : TEXT("0 m");
    return InspectionRanges[RangeIndex].RadiusCm > 0. ? FString::Printf(TEXT("%s - %s"), Inner, InspectionRanges[RangeIndex].Label)
                                           : FString::Printf(TEXT("beyond %s"), Inner);
}

int32 FMythicWorldMarkerFilter::GetBudget() const {
    const auto& Counts = UMythicPopulationSettings::Get().Inspection.MarkerCounts;
    return Counts.IsValidIndex(DensityIndex) ? FMath::Clamp(Counts[DensityIndex], 1, FMythicNpcInspectionSettings::MarkersPerPacket) : 1;
}

FString FMythicWorldMarkerFilter::DescribeEntityFilters(const FString& FactionName) const {
    FString Profile;
    for (const FGameplayTag Tag : {Kind, Role, Trait, Intent}) {
        if (!Tag.IsValid()) continue;
        if (!Profile.IsEmpty()) Profile += TEXT(" + ");
        Profile += Tag.ToString();
    }
    if (Profile.IsEmpty()) Profile = TEXT("all profiles");
    if (!Query.IsEmpty()) Profile += TEXT(" + ") + Query.GetDescription();
    FString FactionText = TEXT("all factions");
    if (Faction.IsValid()) {
        FactionText = FactionName.IsEmpty() ? FString::Printf(TEXT("faction #%d"), Faction.Index)
                                          : FString::Printf(TEXT("faction %s (#%d)"), *FactionName.Left(48), Faction.Index);
    }
    return FString::Printf(TEXT("[J] %s | %s | %s\n%s | %s"), GetTierName(), GetBodyName(),
        *GetRangeLabel(), *Profile, *FactionText);
}

bool FMythicWorldMarkerFilter::MatchesDistance(double DistanceSquared) const {
    return MatchesDistanceSpan(DistanceSquared, DistanceSquared);
}

bool FMythicWorldMarkerFilter::MatchesDistanceSpan(double NearestSquared, double FarthestSquared) const {
    const double Outer = InspectionRanges[RangeIndex].RadiusCm;
    return (Outer == 0. || NearestSquared <= FMath::Square(Outer))
        && (!bOuterBand || RangeIndex == 0 || FarthestSquared > FMath::Square(InspectionRanges[RangeIndex - 1].RadiusCm));
}

bool FMythicWorldMarkerFilter::MatchesPath(const FVector& Observer, TConstArrayView<FVector> Points) const {
    if (Points.IsEmpty()) {
        return false;
    }
    const FVector2D Origin(Observer);
    FVector2D Previous(Points[0]);
    double Nearest = FVector2D::DistSquared(Origin, Previous);
    double Farthest = Nearest;
    for (int32 Index = 1; Index < Points.Num(); ++Index) {
        const FVector2D End(Points[Index]);
        const FVector2D Closest = FMath::ClosestPointOnSegment2D(Origin, Previous, End);
        Nearest = FMath::Min(Nearest, FVector2D::DistSquared(Origin, Closest));
        Farthest = FMath::Max(Farthest, FVector2D::DistSquared(Origin, End));
        Previous = End;
    }
    return MatchesDistanceSpan(Nearest, Farthest);
}

bool FMythicWorldMarkerFilter::Matches(const FMythicDebugProfile& Profile, EMythicSignificanceTier Tier,
    bool bActiveBody, const UMythicFactionDatabase* Factions) const {
    if ((TierIndex != INDEX_NONE && Tiers[TierIndex].Tier != Tier)
        || (Body != EBody::Any && Body != (bActiveBody ? EBody::Active : EBody::NoActiveBody))
        || (Kind.IsValid() && !Profile.Kind.MatchesTag(Kind))
        || (Role.IsValid() && !Profile.Role.MatchesTag(Role))
        || (Intent.IsValid() && !Profile.Intent.MatchesTag(Intent))
        || (Faction.IsValid() && Profile.Faction != Faction)) return false;
    if (!Trait.IsValid() && Query.IsEmpty()) return true;

    const auto& Traits = Profile.Traits();
    if (Trait.IsValid() && !Traits.HasTag(Trait)) return false;
    if (Query.IsEmpty()) return true;

    FGameplayTagContainer Tags = Traits;
    Tags.AddTag(Profile.Kind);
    Tags.AddTag(Profile.Role);
    Tags.AddTag(Profile.Intent);
    Tags.AddTag(bActiveBody ? TAG_NPC_BODY_AGENT : TAG_NPC_BODY_RECORD);
    Tags.AddTag(Tier == EMythicSignificanceTier::Tier0_Ambient ? TAG_NPC_TIER_AMBIENT : TAG_NPC_TIER_REACTIVE);
    if (Factions && Profile.Faction.IsValid()) {
        const UMythicFactionDatabase::FReadScope View(*Factions);
        if (const auto* Row = View.Find(Profile.Faction)) Tags.AddTag(Row->FactionTag);
    }
    return Tags.MatchesQuery(Query);
}

const TCHAR* FMythicWorldMarkerFilter::GetTierName() const {
    return TierIndex == INDEX_NONE ? TEXT("all tiers") : Tiers[TierIndex].Label;
}

const TCHAR* FMythicWorldMarkerFilter::GetBodyName() const {
    constexpr const TCHAR* Names[] = {TEXT("any position"), TEXT("live agent"), TEXT("cell or anchor")};
    return Names[static_cast<int32>(Body)];
}

const TCHAR* MythicLivingWorldInspection::TopicName(EMythicInspectionTopic Topic) {
    constexpr const TCHAR* Names[] = {TEXT("Identity"), TEXT("Spawn and tier"), TEXT("AI decisions"), TEXT("Attributes"),
        TEXT("Abilities"), TEXT("Effects and tags"), TEXT("Inventory"), TEXT("Body and death"), TEXT("Law and history"), TEXT("Components")};
    static_assert(UE_ARRAY_COUNT(Names) == static_cast<int32>(EMythicInspectionTopic::Count));
    return Names[static_cast<int32>(Topic)];
}

FMythicDebugEntity MythicLivingWorldInspection::FromActor(AActor* Actor, const FMassEntityManager& Mass) {
    FMythicDebugEntity Result;
    if (!IsValid(Actor)) {
        return Result;
    }
    Result.Actor = Actor;
    Result.Id = ReadId(*Actor);
    if (const auto* NPC = Cast<AMythicNPCCharacter>(Actor)) Result.Mass = NPC->GetMassSource();
    const auto* Identity = Fragment<FMythicIdentityFragment>(Mass, Result.Mass);
    if (!Identity || !Result.Id.IsValid() || Identity->GetEntityId() != Result.Id) {
        Result.Mass.Reset();
    }
    return Result;
}

FMythicDebugEntity MythicLivingWorldInspection::Resolve(const FMythicDebugEntity& Target, const FMassEntityManager& Mass,
    const UMythicLivingWorldSubsystem& LW) {
    FMythicDebugEntity Result = Target;
    const auto* Identity = Fragment<FMythicIdentityFragment>(Mass, Target.Mass);
    if (Identity && Identity->GetEntityId() == Target.Id) {
        Result.Actor = LW.FindEmbodiedActor(Target.Mass);
    } else {
        Result.Mass.Reset();
        if (AActor* Actor = Target.Actor.Get(); Actor && ReadId(*Actor) != Target.Id) {
            Result.Actor.Reset();
        }
    }
    return Result;
}

int32 MythicLivingWorldInspection::FindAimedMarker(const FVector& Origin, const FVector& Forward,
    TConstArrayView<FMythicDebugPickMarker> Markers, double MaxDepth) {
    constexpr double Near = 1.0;
    if (MaxDepth < Near) return INDEX_NONE;
    double BestOffsetSq = FMath::Square(FMath::Tan(FMath::DegreesToRadians(1.0)));
    double BestDepth = TNumericLimits<double>::Max();
    int32 Selected = INDEX_NONE;
    const auto Consider = [&](int32 Index, double Depth, double OffsetSq) {
        if (Depth >= Near && Depth <= MaxDepth && (OffsetSq < BestOffsetSq || (OffsetSq == BestOffsetSq && Depth < BestDepth))) {
            BestOffsetSq = OffsetSq;
            BestDepth = Depth;
            Selected = Index;
        }
    };
    for (int32 Index = 0; Index < Markers.Num(); ++Index) {
        const auto& Marker = Markers[Index];
        const FVector Offset = Marker.Position - Origin;
        const double Depth = FVector::DotProduct(Offset, Forward);
        if (Depth >= Near) {
            Consider(Index, Depth, (Offset / Depth - Forward).SizeSquared());
        }
        for (int32 Point = 1; Point < Marker.Path.Num(); ++Point) {
            FVector A = Marker.Path[Point - 1] - Origin;
            FVector B = Marker.Path[Point] - Origin;
            double ZA = FVector::DotProduct(A, Forward);
            double ZB = FVector::DotProduct(B, Forward);
            if (ZA > ZB) {
                Swap(A, B);
                Swap(ZA, ZB);
            }
            if (ZB < Near || ZA > MaxDepth) {
                continue;
            }
            if (ZA < Near) {
                A = FMath::Lerp(A, B, (Near - ZA) / (ZB - ZA));
                ZA = Near;
            }
            if (ZB > MaxDepth) {
                B = FMath::Lerp(A, B, (MaxDepth - ZA) / (ZB - ZA));
                ZB = MaxDepth;
            }
            const FVector Start = A / ZA - Forward;
            const FVector Edge = B / ZB - Forward - Start;
            const double Alpha = Edge.SizeSquared() > UE_DOUBLE_SMALL_NUMBER
                ? FMath::Clamp(-FVector::DotProduct(Start, Edge) / Edge.SizeSquared(), 0.0, 1.0) : 0.0;
            Consider(Index, 1.0 / FMath::Lerp(1.0 / ZA, 1.0 / ZB, Alpha), (Start + Alpha * Edge).SizeSquared());
        }
    }
    return Selected;
}

FBox2D MythicLivingWorldInspection::PlaceWorldLabel(const FVector2D& Anchor, const FVector2D& Size, const FBox2D& View,
    TConstArrayView<FBox2D> Occupied) {
    if (!View.IsInsideOrOn(Anchor) || Size.X <= 0.0 || Size.Y <= 0.0) return FBox2D(ForceInit);

    constexpr double Gap = 5.0;
    const double Right = Anchor.X + Gap;
    const double Left = Anchor.X - Gap - Size.X;
    const double Middle = Anchor.Y - 0.5 * Size.Y;
    const double Above = Anchor.Y - Gap - Size.Y;
    const double Below = Anchor.Y + Gap;
    const FVector2D Positions[] = {{Right, Middle}, {Left, Middle}, {Right, Above}, {Left, Above}, {Right, Below}, {Left, Below},
        {Anchor.X - 0.5 * Size.X, Above}, {Anchor.X - 0.5 * Size.X, Below}};
    for (const FVector2D& Corner : Positions) {
        const FBox2D Bounds(Corner, Corner + Size);
        if (View.IsInsideOrOn(Bounds.Min) && View.IsInsideOrOn(Bounds.Max)
            && !Occupied.ContainsByPredicate([&](const FBox2D& Other) { return Bounds.Intersect(Other); })) {
            return Bounds;
        }
    }
    return FBox2D(ForceInit);
}

void MythicLivingWorldInspection::FindOverlappingEntities(const FMythicDebugPickMarker& Selected,
    TConstArrayView<FMythicDebugPickMarker> Markers, TArray<FMythicDebugEntity>& Results) {
    Results.Reset();
    const int32 Limit = UMythicPopulationSettings::Get().Inspection.LargestPage();
    if (Selected.Entity.IsSet()) Results.Add(Selected.Entity);
    for (const auto& Marker : Markers) {
        if (Results.Num() >= Limit) break;
        if (!Marker.Entity.Id.IsValid() || !Marker.Position.Equals(Selected.Position, .5)) continue;
        if (!Results.ContainsByPredicate([&](const FMythicDebugEntity& Found) { return Found.Id == Marker.Entity.Id; })) {
            Results.Add(Marker.Entity);
        }
    }
}

TArray<FMythicDebugEntity> MythicLivingWorldInspection::FindNearby(const FVector& Origin, const FMythicWorldMarkerFilter& Filter,
    FMassEntityManager& Mass, const UMythicLivingWorldSubsystem& LW) {
    const UMythicTerritoryGrid* Grid = LW.GetTerritoryGrid();
    if (!Grid) {
        return {};
    }
    TMythicDebugPopulationSample<FMythicDebugEntity> Nearby(UMythicPopulationSettings::Get().Inspection.BrowseRows);
    FMassEntityQuery Query(Mass.AsShared());
    FMythicInspectionRows::Configure(Query);
    const auto* Factions = LW.GetFactionDatabase();
    FMassExecutionContext Context(Mass);
    Query.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
        const auto Positions = Chunk.GetFragmentView<FTransformFragment>();
        const FMythicInspectionRows Rows(Chunk);
        const auto Significance = Chunk.GetFragmentView<FMythicSignificanceFragment>();
        for (int32 Index = 0; Index < Chunk.GetNumEntities(); ++Index) {
            const auto& Identity = Rows.Identities[Index];
            if (!Identity.GetEntityId().IsValid()) continue;
            const FMassEntityHandle Handle = Chunk.GetEntity(Index);
            const auto* Agent = Positions.IsEmpty() ? nullptr : &Positions[Index];
            const bool bActiveBody = Agent != nullptr;
            if (!Filter.Matches(Rows.Profile(Index), Significance[Index].Tier, bActiveBody, Factions)) continue;
            const double Distance = FVector::DistSquared2D(Origin, Identity.GetSimulatedPosition(*Grid, Agent));
            if (!Filter.MatchesDistance(Distance)) continue;
            Nearby.Add({Identity.GetEntityId(), Handle}, Distance, Handle.Index, Identity.GetKindTag(),
                static_cast<uint8>(Significance[Index].Tier), bActiveBody);
        }
    });
    TArray<FMythicDebugEntity> Result;
    Nearby.Finish(Result);
    return Result;
}

FString MythicLivingWorldInspection::Describe(const FMythicDebugEntity& Target, const FMassEntityManager& Mass,
    const UMythicLivingWorldSubsystem& LW) {
    const AActor* Actor = Target.Actor.Get();
    const auto* Identity = Fragment<FMythicIdentityFragment>(Mass, Target.Mass);
    FString Name;
    if (const auto* Registry = LW.GetPersistentNPCRegistry()) {
        if (const auto* Resident = Registry->FindResident(Target.Id)) {
            Name = Resident->Name;
        }
    }
    if (Name.IsEmpty() && Identity) {
        const FMythicDebugProfile Profile{Identity->GetKindTag(), Identity->GetRoleTag(), Identity->GetFaction(), {}, Identity->GetAssignment()};
        Name = Profile.Describe();
    }
    if (Name.IsEmpty()) Name = Actor ? Actor->GetName() : Target.Id.ToDebugString();
    const auto* Sig = Fragment<FMythicSignificanceFragment>(Mass, Target.Mass);
    if (Sig) {
        return SafeText(FString::Printf(TEXT("%s | T%d %s"), *Name, static_cast<int32>(Sig->Tier), *EnumLabel(Sig->Tier)));
    }
    return SafeText(Name);
}

FString MythicLivingWorldInspection::ReadTopic(EMythicInspectionTopic Topic, const FMythicDebugEntity& Target,
    const FMassEntityManager& Mass, const UMythicLivingWorldSubsystem& LW) {
    const AActor* Actor = Target.Actor.Get();
    const auto* Registry = LW.GetPersistentNPCRegistry();
    const auto* Resident = Registry ? Registry->FindResident(Target.Id) : nullptr;
    const auto* Identity = Fragment<FMythicIdentityFragment>(Mass, Target.Mass);
    const auto* Sig = Fragment<FMythicSignificanceFragment>(Mass, Target.Mass);
    FString Text;
    switch (Topic) {
    case EMythicInspectionTopic::Spawn: {
        if (!Identity || !Sig) {
            AddLine(Text, TEXT("No current Mass simulation state for this subject."));
            break;
        }
        const FMassEntityView View(Mass, Target.Mass);
        const auto& Policy = UMythicPopulationSettings::Get().Significance;
        AddLine(Text, FString::Printf(TEXT("Simulation T%d | hydrated %s | live agent %s"), static_cast<int32>(Sig->Tier),
            YesNo(View.HasTag<FMythicHydratedTag>()), YesNo(View.GetFragmentDataPtr<FTransformFragment>() != nullptr)));
        AddLine(Text, FString::Printf(TEXT("Score %.2f | hydrate >= %.2f | demote <= %.2f | hydrate near viewers %s"),
            Sig->Score, Policy.PromotionThreshold + Policy.SignificanceHysteresisMargin,
            Policy.DemotionThreshold - Policy.SignificanceHysteresisMargin, YesNo(Policy.bHydrateNearbyNpcs)));
        break;
    }
    case EMythicInspectionTopic::Identity: {
        AddLine(Text, FString::Printf(TEXT("Identity %s | actor %s | class %s"), *Target.Id.ToDebugString(),
            *GetNameSafe(Actor), *GetNameSafe(Actor ? Actor->GetClass() : nullptr)));
        if (const UPrimitiveComponent* Component = Target.HitComponent.Get(); Component && Component->GetOwner() == Actor) {
            AddLine(Text, FString::Printf(TEXT("Hit component %s | %s"), *Component->GetName(), *GetNameSafe(Component->GetClass())));
            if (Target.HitItem != INDEX_NONE) {
                AddLine(Text, FString::Printf(TEXT("Collision item at selection %d"), Target.HitItem));
            }
        }
        if (Actor) {
            AddLine(Text, FString::Printf(TEXT("Position %s | velocity %s | authority %s"), *Actor->GetActorLocation().ToCompactString(),
                *Actor->GetVelocity().ToCompactString(), YesNo(Actor->HasAuthority())));
        }
        if (Identity && Sig) {
            AddLine(Text, FString::Printf(TEXT("Mass %d/%d | cell (%d,%d) | role %s | faction %d | seed %u"),
                Target.Mass.Index, Target.Mass.SerialNumber, Identity->Cell.X, Identity->Cell.Y,
                *Identity->GetRoleTag().ToString(), Identity->GetFaction().Index, Identity->GetNameSeed()));
            AddLine(Text, FString::Printf(TEXT("T%d %s | significance %.2f | %u relevant events | refresh queued %s"),
                static_cast<int32>(Sig->Tier), *EnumLabel(Sig->Tier), Sig->Score, Sig->RelevantEventCount, YesNo(Sig->bDirty)));
            if (Identity->bHasSpawnOverride) {
                AddLine(Text, FString::Printf(TEXT("Anchor %s"), *Identity->SpawnOverridePos.ToCompactString()));
            }
        } else {
            AddLine(Text, TEXT("No current Mass record for this subject."));
        }
        if (Registry && Target.Id.IsValid()) {
            AddLine(Text, FString::Printf(TEXT("Registry | tracked %s | permanent death %s"),
                YesNo(Registry->ContainsEntityIdentity(Target.Id)), YesNo(Registry->IsPermaDead(Target.Id))));
        }
        if (Resident) {
            AddLine(Text, FString::Printf(TEXT("Resident | home (%d,%d) | work (%d,%d) | last (%d,%d)"),
                Resident->HomeCell.X, Resident->HomeCell.Y, Resident->WorkCell.X, Resident->WorkCell.Y,
                Resident->LastCell.X, Resident->LastCell.Y));
        }
        break;
    }
    case EMythicInspectionTopic::Decisions:
        AppendDecisions(Text, Actor, Target.Mass, Mass, LW);
        break;
    case EMythicInspectionTopic::Attributes:
    case EMythicInspectionTopic::Abilities:
    case EMythicInspectionTopic::Effects: {
        UAbilitySystemComponent* ASC = Actor ? UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Actor, true) : nullptr;
        if (!ASC) {
            AddLine(Text, TEXT("No live ability system for this subject."));
            break;
        }
        if (Topic == EMythicInspectionTopic::Attributes) {
            AppendAttributeBreakdowns(Text, *ASC);
        } else if (Topic == EMythicInspectionTopic::Abilities) {
            for (const FGameplayAbilitySpec& Spec : ASC->GetActivatableAbilities()) {
                AddLine(Text, FString::Printf(TEXT("%s | level %d | active %s | source %s"), *GetNameSafe(Spec.Ability),
                    Spec.Level, YesNo(Spec.IsActive()), *GetNameSafe(Spec.SourceObject.Get())));
            }
        } else {
            const float WorldTime = ASC->GetActiveGameplayEffects().GetWorldTime();
            for (const FActiveGameplayEffectHandle Handle : ASC->GetActiveEffects(FGameplayEffectQuery{})) {
                if (const FActiveGameplayEffect* Effect = ASC->GetActiveGameplayEffect(Handle)) {
                    const float Remaining = MythicAttributeProvenance::ReadTimeRemaining(*Effect, WorldTime);
                    const FString Source = MythicStatDisplay::DescribeEffectSource(Effect->Spec.GetContext());
                    AddLine(Text, FString::Printf(TEXT("Effect %s | stacks %d | %s%s%s%s"),
                        *MythicStatDisplay::DescribeEffectName(Effect->Spec.Def), Effect->Spec.GetStackCount(),
                        *MythicStatDisplay::DescribeTimeRemaining(Remaining, Remaining),
                        Source.IsEmpty() ? TEXT("") : TEXT(" | source "), *Source,
                        Effect->bIsInhibited ? TEXT(" | inhibited") : TEXT("")));
                }
            }
            FGameplayTagContainer Tags;
            ASC->GetOwnedGameplayTags(Tags);
            for (const FGameplayTag& Tag : Tags) {
                AddLine(Text, FString::Printf(TEXT("Tag %s x%d"), *Tag.ToString(), ASC->GetTagCount(Tag)));
            }
        }
        if (Text.IsEmpty()) {
            AddLine(Text, TEXT("No entries in this topic."));
        }
        break;
    }
    case EMythicInspectionTopic::Inventory:
        AppendInventory(Text, Actor, Resident);
        break;
    case EMythicInspectionTopic::Body: {
        if (const auto* NPC = Cast<AMythicNPCCharacter>(Actor)) {
            TArray<USkeletalMeshComponent*> Parts;
            NPC->GetBodyMeshes(Parts);
            for (const auto* Mesh : Parts) {
                if (Mesh) {
                    AddLine(Text, FString::Printf(TEXT("Mesh %s | visible %s | bones %d | materials %d"),
                        *GetNameSafe(Mesh->GetSkeletalMeshAsset()), YesNo(Mesh->IsVisible() && !Mesh->bHiddenInGame),
                        Mesh->GetNumBones(), Mesh->GetNumMaterials()));
                }
            }
            if (const auto* Appearance = NPC->FindComponentByClass<UMythicAppearanceRenderer>()) {
                const auto& State = Appearance->GetPublicState();
                AddLine(Text, FString::Printf(TEXT("Appearance frame %s | %d fitted parts"), *State.Frame.ToString(), State.Parts.Num()));
            }
        }
        if (const auto* Life = Actor ? UMythicLifeComponent::FindHealthComponent(Actor) : nullptr) {
            AddLine(Text, FString::Printf(TEXT("Health %.1f / %.1f | dead %s"),
                Life->GetHealth(), Life->GetMaxHealth(), YesNo(Life->IsDead())));
        }
        if (const auto* Corpse = Cast<AMythicCorpse>(Actor)) {
            AddLine(Text, FString::Printf(TEXT("Death %s | decay %d | loot available %s"),
                *Corpse->GetDeathIncidentId().ToString(EGuidFormats::Short), static_cast<int32>(Corpse->GetDecompStage()),
                YesNo(Corpse->HasSearchableLoot())));
            if (const auto* Motion = Corpse->GetDeathMotion()) {
                AddLine(Text, FString::Printf(TEXT("Impact %s | seed %u | contact (%d,%d) | weapon %.2f"),
                    *EnumLabel(Motion->Source), Motion->Seed, Motion->ContactSide, Motion->ContactHeight, Motion->GetWeaponImpactScale()));
                AddLine(Text, FString::Printf(TEXT("Impact velocity %s | carried %s"),
                    *Motion->ImpactVelocity.ToCompactString(), *Motion->CarriedVelocity.ToCompactString()));
            }
        }
        if (Actor) {
            AddLine(Text, FString::Printf(TEXT("Collision %s | hidden %s | replicated %s"),
                YesNo(Actor->GetActorEnableCollision()), YesNo(Actor->IsHidden()), YesNo(Actor->GetIsReplicated())));
        } else {
            AddLine(Text, TEXT("No body to inspect."));
        }
        break;
    }
    case EMythicInspectionTopic::Components: {
        if (!Actor) {
            AddLine(Text, TEXT("Mass-only subjects have no actor components."));
            break;
        }
        TInlineComponentArray<UActorComponent*> Components(Actor);
        for (const UActorComponent* Component : Components) {
            AddLine(Text, FString::Printf(TEXT("%s | %s | active %s | tick %s | replicated %s"),
                *Component->GetName(), *Component->GetClass()->GetName(), YesNo(Component->IsActive()),
                YesNo(Component->IsComponentTickEnabled()), YesNo(Component->GetIsReplicated())));
        }
        break;
    }
    case EMythicInspectionTopic::Law:
    default:
        break;
    }
    return Text;
}

FString MythicLivingWorldInspection::TextBlock(const FString& Text, int32& BlockIndex, int32& BlockCount, int32 MaxCharacters) {
    int32 SelectedStart = 0, SelectedLength = 0;
    BlockIndex = FMath::Max(0, BlockIndex);
    BlockCount = 0;
    for (int32 Start = 0; Start < Text.Len();) {
        int32 End = FMath::Min(Start + FMath::Max(1, MaxCharacters), Text.Len());
        if (End < Text.Len()) {
            int32 LineBreak = End;
            while (LineBreak > Start && Text[LineBreak - 1] != TEXT('\n')) {
                --LineBreak;
            }
            if (LineBreak > Start) {
                End = LineBreak;
            }
        }
        if (BlockCount <= BlockIndex) {
            SelectedStart = Start;
            SelectedLength = End - Start;
        }
        ++BlockCount;
        Start = End;
    }
    BlockCount = FMath::Max(1, BlockCount);
    BlockIndex = FMath::Clamp(BlockIndex, 0, BlockCount - 1);
    return Text.Mid(SelectedStart, SelectedLength);
}

MythicLivingWorldInspection::FPanelLayout MythicLivingWorldInspection::LayoutPanel(float Height, float LineHeight, int32 TitleRows) {
    FPanelLayout Layout;
    LineHeight = FMath::Max(1.f, LineHeight);
    Layout.Padding = FMath::Clamp(0.32f * LineHeight, 2.f, 8.f);
    Layout.SectionGap = FMath::Max(4.f, 0.65f * LineHeight);
    Layout.BodyTop = Layout.Padding + TitleRows * LineHeight + Layout.SectionGap;
    Layout.FooterHeight = Layout.SectionGap + LineHeight + Layout.Padding;
    Layout.BodyRows = FMath::Max(0, FMath::FloorToInt((Height - Layout.BodyTop - Layout.FooterHeight) / LineHeight));
    return Layout;
}

void MythicLivingWorldInspection::WrapPanelText(const FString& Text, float Width, TFunctionRef<float(TCHAR)> GlyphWidth, TArray<FString>& Rows) {
    Rows.Reset();
    TArray<FString> Lines;
    Text.ParseIntoArrayLines(Lines, false);
    FString CarryColor;
    for (const FString& Line : Lines) {
        if (Line.IsEmpty()) {
            Rows.Emplace();
        }
        for (int32 Start = 0; Start < Line.Len();) {
            int32 End = Start, LastSpace = INDEX_NONE;
            float Used = 0.f;
            while (End < Line.Len()) {
                if (Line[End] == TEXT('{')) {
                    const int32 Close = Line.Find(TEXT("}"), ESearchCase::CaseSensitive, ESearchDir::FromStart, End + 1);
                    if (Close != INDEX_NONE) {
                        End = Close + 1;
                        continue;
                    }
                }
                const float Advance = GlyphWidth(Line[End]);
                if (Used > 0.f && Used + Advance > Width) {
                    break;
                }
                if (Line[End] == TEXT(' ')) {
                    LastSpace = End;
                }
                Used += Advance;
                ++End;
            }
            if (End < Line.Len() && LastSpace > Start) {
                End = LastSpace;
            }
            FString Part = Line.Mid(Start, End - Start);
            Rows.Add(CarryColor + Part);
            int32 Open = INDEX_NONE, Close = INDEX_NONE;
            if (Part.FindLastChar(TEXT('{'), Open) && Part.FindLastChar(TEXT('}'), Close) && Open < Close) {
                CarryColor = Part.Mid(Open, Close - Open + 1);
            }
            Start = End;
            while (Start < Line.Len() && Line[Start] == TEXT(' ')) {
                ++Start;
            }
        }
    }
}

#endif
