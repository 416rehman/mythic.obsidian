

#include "ProficiencyComponent.h"
#include "GAS/MythicCombatComponent.h"
#include "Mythic.h"
#include "ProficiencyDefinition.h"
#include "Net/UnrealNetwork.h"
#include "Rewards/AttributeReward.h"
#include "Rewards/ItemReward.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Player/MythicPlayerController.h"
#include "Player/MythicPlayerState.h"
#include "GAS/MythicStatComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "GameModes/GameState/MythicGameState.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Itemization/Affixes/MythicAffixApplicationComponent.h"
#include "Itemization/Affixes/MythicAffixRng.h"
#include "Itemization/Affixes/MythicItemizationDataRegistrySubsystem.h"
#include "Stats/MythicStatDefinition.h"
#include "UObject/UObjectGlobals.h"
#include "GAS/MythicEventComponent.h"
#include "Player/Proficiency/MythicProficiencyLevels.h"
#include "Stats/MythicTags_Stats.h"

namespace {
enum class EProficiencyRewardSourceKind : uint8 {
    AuthoredMilestone = 1,
    GeneratedAttributeGoal = 2
};

FGuid MakeProficiencyRewardSourceGuid(const UProficiencyDefinition &Definition,
                                      const EProficiencyRewardSourceKind SourceKind,
                                      const int32 PlacementIndex,
                                      const int32 RewardSlot) {
    const FPrimaryAssetId DefinitionId = Definition.GetPrimaryAssetId();
    if (!DefinitionId.IsValid() || PlacementIndex < 0 || RewardSlot < 0) {
        return FGuid();
    }

    // A source is the typed authored placement, not its current balance payload or derived final reward-array index.
    // Designers can retune a reward or move a key milestone through MaxLevel balancing without orphaning the prior
    // permanent-ledger source. The explicit kind prevents authored and generated placement coordinates from aliasing.
    FMythicAffixCanonicalWriter Writer("MYTHIC_PROFICIENCY_REWARD_SOURCE_PAYLOAD_V3");
    Writer.AddPrimaryAssetId(DefinitionId);
    Writer.AddUInt8(static_cast<uint8>(SourceKind));
    Writer.AddInt32(PlacementIndex);
    Writer.AddInt32(RewardSlot);
    return Writer.IsValid()
        ? FMythicAffixRngFactory::GuidFromCanonicalBytes(
              "MYTHIC_PROFICIENCY_REWARD_SOURCE_V3", Writer.GetBytes())
        : FGuid();
}

URewardBase *MaterializeProficiencyReward(const UProficiencyDefinition &Definition,
                                          const int32 AuthoredMilestoneIndex,
                                          const int32 RewardSlot,
                                          const URewardBase &AuthoredReward) {
    UObject *RuntimeOuter = GetTransientPackageAsObject();
    const FName RuntimeName = MakeUniqueObjectName(
        RuntimeOuter, AuthoredReward.GetClass(), FName(TEXT("ProficiencyReward")));
    URewardBase *RuntimeReward = DuplicateObject<URewardBase>(
        &AuthoredReward, RuntimeOuter, RuntimeName);
    if (!RuntimeReward) {
        return nullptr;
    }

    RuntimeReward->SetFlags(RF_Transient);
    RuntimeReward->ClearFlags(RF_Public | RF_Standalone);
    if (UAttributeReward *AttributeReward = Cast<UAttributeReward>(RuntimeReward)) {
        AttributeReward->PermanentSourceGuid = MakeProficiencyRewardSourceGuid(
            Definition, EProficiencyRewardSourceKind::AuthoredMilestone,
            AuthoredMilestoneIndex, RewardSlot);
        if (!AttributeReward->PermanentSourceGuid.IsValid()) {
            return nullptr;
        }
    }
    return RuntimeReward;
}

const FAttributeGoal &LevelGain(const UProficiencyDefinition &Definition, int32 Index, float &Amount) {
    const int32 Count = Definition.AttributeGoals.Num();
    const int32 Slot = Index % Count;
    const auto &Goal = Definition.AttributeGoals[Slot];
    const int32 Occurrences = 1 + (Definition.MaxLevel - 1 - Slot) / Count;
    Amount = Goal.Goal / Occurrences;
    return Goal;
}

bool MaterializeProficiencyMilestone(const UProficiencyDefinition &Definition,
                                     const int32 TrackIndex,
                                     const int32 AuthoredMilestoneIndex,
                                     const FMilestone &AuthoredMilestone,
                                     FMilestone &OutMilestone) {
    FMilestone CompiledMilestone;
    CompiledMilestone.Icon = AuthoredMilestone.Icon;
    CompiledMilestone.Name = AuthoredMilestone.Name;
    CompiledMilestone.Rewards.Reserve(AuthoredMilestone.Rewards.Num());

    for (int32 RewardSlot = 0; RewardSlot < AuthoredMilestone.Rewards.Num(); ++RewardSlot) {
        const URewardBase *AuthoredReward = AuthoredMilestone.Rewards[RewardSlot];
        if (!AuthoredReward) {
            UE_LOG(Myth, Error,
                   TEXT("Proficiency %s contains a null authored reward at track index %d, reward slot %d."),
                   *GetNameSafe(&Definition), TrackIndex, RewardSlot);
            return false;
        }

        URewardBase *RuntimeReward = MaterializeProficiencyReward(
            Definition, AuthoredMilestoneIndex, RewardSlot, *AuthoredReward);
        if (!RuntimeReward) {
            UE_LOG(Myth, Error,
                   TEXT("Proficiency %s could not materialize track index %d, reward slot %d."),
                   *GetNameSafe(&Definition), TrackIndex, RewardSlot);
            return false;
        }
        CompiledMilestone.Rewards.Add(RuntimeReward);
    }

    OutMilestone = MoveTemp(CompiledMilestone);
    return true;
}
}

void FProficiency::GenerateTrack() {
    // Compiled rewards are disposable derivations. Any invalid rebuild must leave no stale track or definition-owned
    // reward references behind for save restore to consume.
    this->Track.Reset();
    if (!this->Definition) {
        UE_LOG(Myth, Error, TEXT("Proficiency: Missing Definition"));
        return;
    }

    const int NumKeyMilestones = this->Definition->KeyMilestones.Num();
    const int NumGoals = this->Definition->AttributeGoals.Num();
    const int MaxLevel = this->Definition->MaxLevel;

    if (NumGoals <= 0 || NumGoals > MaxLevel || !Definition->HasOrderedMilestones()
        || !Definition->HasReachableMastery()) {
        UE_LOG(Myth, Error, TEXT("Proficiency: Missing required data or invalid goal or milestone levels in %s"), *GetNameSafe(Definition));
        return;
    }

    this->Track.SetNum(MaxLevel);

    int milestones_added = 0;

    for (int32 i = MaxLevel - 1; i >= 0; --i) {
        if (milestones_added < NumKeyMilestones) {
            const int32 AuthoredMilestoneIndex =
                NumKeyMilestones - milestones_added - 1;

            if (i == this->Definition->GetMilestoneLevel(AuthoredMilestoneIndex) - 1) {
                const FMilestone &AuthoredMilestone =
                    this->Definition->KeyMilestones[AuthoredMilestoneIndex];
                if (!MaterializeProficiencyMilestone(
                        *this->Definition, i, AuthoredMilestoneIndex,
                        AuthoredMilestone, this->Track[i])) {
                    this->Track.Reset();
                    return;
                }
                milestones_added++;
            }
        }

        Track[i].Level = i + 1;
        constexpr int32 GeneratedRewardOrdinal = 0;
        UAttributeReward *AttributeReward = NewObject<UAttributeReward>(
            GetTransientPackageAsObject(), NAME_None, RF_Transient);
        AttributeReward->PermanentSourceGuid = MakeProficiencyRewardSourceGuid(
            *this->Definition, EProficiencyRewardSourceKind::GeneratedAttributeGoal,
            i, GeneratedRewardOrdinal);
        const auto &ChosenGoal = LevelGain(*Definition, i, AttributeReward->Magnitude);
        AttributeReward->TargetStat = ChosenGoal.TargetStat;
        AttributeReward->Modifier = ChosenGoal.Modifier;

        if (!AttributeReward->PermanentSourceGuid.IsValid()) {
            UE_LOG(Myth, Error,
                   TEXT("Proficiency %s could not derive a permanent reward source identity for track index %d."),
                   *GetNameSafe(this->Definition), i);
            this->Track.Reset();
            return;
        }
        this->Track[i].Rewards.Add(AttributeReward);
    }
}

void FProficiency::Instantiate() {
    if (!this->Definition) {
        UE_LOG(Myth, Error, TEXT("Proficiency: Missing Definition"));
        return;
    }

    GenerateTrack();
}

FMythicStat FProficiency::GetProgressAttribute() const {
    return Definition ? Definition->GetProgressAttribute() : FMythicStat();
}

FMythicStat FProficiency::GetProgressCapacityAttribute() const {
    return Definition ? Definition->GetProgressCapacityAttribute() : FMythicStat();
}

void FProficiencyAward::Record(TArray<FProficiencyAward> &Out, int32 First, const FMilestone &Step,
    int32 Index, const FMythicRewardReceipt &Receipt) {
    // GenerateTrack appends the ordinary stat to the authored rewards.
    if (Index == Step.Rewards.Num() - 1) {
        Out[First].Count = Receipt.bSucceeded ? 1 : 0;
        return;
    }
    if (!Receipt.bSucceeded) return;
    const auto *Item = Cast<UItemReward>(Step.Rewards[Index]);
    if (Item) {
        if (!Item->bCelebrate || !Item->Item || Item->Quantity <= 0) return;
        for (int32 Earlier = First + 1; Earlier < Out.Num(); ++Earlier) {
            auto &Prior = Out[Earlier];
            if (Prior.bDroppedNearby != Receipt.bDroppedNearby) continue;
            const auto *Other = Cast<UItemReward>(Step.Rewards[Prior.Grant]);
            if (Other && Other->Item == Item->Item && Prior.Count <= MAX_int32 - Item->Quantity) {
                Prior.Count += Item->Quantity;
                return;
            }
        }
    }
    auto &Grant = Out.AddDefaulted_GetRef();
    Grant.Level = Step.Level;
    Grant.Grant = Index;
    Grant.Count = Item ? Item->Quantity : 1;
    Grant.bDroppedNearby = Receipt.bDroppedNearby;
}

void UProficiencyComponent::OnAttributeChanged(const FMythicStatChange &OnAttributeChangeData) {
    auto NewValue = OnAttributeChangeData.NewValue;
    auto OldValue = OnAttributeChangeData.OldValue;

    auto Proficiency = this->Proficiencies.FindByPredicate([&OnAttributeChangeData](const FProficiency &Proficiency) {
        return Proficiency.GetProgressAttribute() == OnAttributeChangeData.Stat;
    });
    if (!Proficiency) {
        UE_LOG(Myth, Error, TEXT("Proficiency: Missing Proficiency"));
        return;
    }

    if (bIsRestoring) return;

    int32 OldLevel = UProficiencyDefinition::CalcLevelAtXP(OldValue, Proficiency->Definition);
    int32 NewLevel = UProficiencyDefinition::CalcLevelAtXP(NewValue, Proficiency->Definition);

    if (NewLevel <= OldLevel) return;

    auto *Player = Cast<AMythicPlayerController>(GetOwner());
    if (!Player || !Player->HasAuthority()) return;

    TArray<FProficiencyAward> Awards;
    Awards.Reserve(NewLevel - OldLevel);
    for (int32 Level = OldLevel; Level < NewLevel && Level < Proficiency->Track.Num(); ++Level) {
        auto &Milestone = Proficiency->Track[Level];
        UE_LOG(Myth, Log, TEXT("%s Proficiency Reward: Level %d: %s"),
               *Proficiency->Definition->Name.ToString(), Level + 1, *Milestone.Name.ToString());

        const int32 First = Awards.AddDefaulted();
        Awards[First].Level = Milestone.Level;
        for (int32 Index = 0; Index < Milestone.Rewards.Num(); ++Index) {
            auto *Reward = Milestone.Rewards[Index];
            if (!Reward) continue;
            const auto Receipt = FRewardsToGive::GiveMilestoneGrant(*Reward, *Player);
            FProficiencyAward::Record(Awards, First, Milestone, Index, Receipt);
            if (!Receipt.bSucceeded) {
                UE_LOG(Myth, Warning, TEXT("Unable to deliver %s at %s level %d"),
                    *GetNameSafe(Reward), *GetNameSafe(Proficiency->Definition), Level + 1);
            }
        }
    }

    UE_LOG(Myth, Log, TEXT("%s Proficiency: XP: %.0f -> %.0f (Level %d -> %d)"),
           *Proficiency->Definition->Name.ToString(), OldValue, NewValue, OldLevel, NewLevel);

    if (!Awards.IsEmpty()) Player->ClientNotifyProficiencyLevel(Proficiency->Definition, Awards);
}

bool UProficiencyComponent::ConfigureProgressionAttribute(FProficiency &Proficiency) {
    UProficiencyDefinition *Def = Proficiency.Definition;
    UGameInstance *GameInstance = GetWorld() ? GetWorld()->GetGameInstance() : nullptr;
    const UMythicItemizationDataRegistrySubsystem *Registry = GameInstance
        ? GameInstance->GetSubsystem<UMythicItemizationDataRegistrySubsystem>() : nullptr;
    const UMythicStatDefinition *ProgressStat = Def ? Def->GetProgressStatDefinition() : nullptr;
    const UMythicStatDefinition *CapacityStat = ProgressStat
        ? ProgressStat->PairedStat.GetAsset() : nullptr;
    const FMythicStat ProgressAttribute = ProgressStat
        ? FMythicStat(ProgressStat->StatTag) : FMythicStat();
    const FMythicStat CapacityAttribute = CapacityStat
        ? FMythicStat(CapacityStat->StatTag) : FMythicStat();
    if (!Def || !Registry || !Registry->IsCoreSemanticReady() || !ProgressStat || !CapacityStat
        || Registry->FindStat(ProgressStat->GetPrimaryAssetId()) != ProgressStat
        || Registry->FindStat(CapacityStat->GetPrimaryAssetId()) != CapacityStat
        || ProgressStat->PairRole != EMythicStatPairRole::Current
        || CapacityStat->PairRole != EMythicStatPairRole::Capacity
        || CapacityStat->PairedStat.GetAsset() != ProgressStat
        || !ProgressAttribute.IsValid() || !CapacityAttribute.IsValid()
        || !ASC->HasStat(ProgressAttribute)
        || !ASC->HasStat(CapacityAttribute)) {
        UE_LOG(Myth, Error,
               TEXT("Proficiency '%s' rejected an unavailable, unregistered, unpaired, or uninstalled Progress Stat."),
               *GetNameSafe(Def));
        return false;
    }

    ASC->OnStatChanged(ProgressAttribute).RemoveAll(this);
    ASC->OnStatChanged(ProgressAttribute).AddUObject(
        this, &UProficiencyComponent::OnAttributeChanged);

    Proficiency.MaxXP = ceil(UProficiencyDefinition::CalcCumulativeXPForLevel(Def->MaxLevel, Def));

    // The XP cannot rise above this, and overall XP reads it.
    ASC->SetStatBase(CapacityAttribute, Proficiency.MaxXP);

    UE_LOG(Myth, Log, TEXT("Proficiency: Bound to %s / %s (MaxXP: %.1f)"),
           *ProgressAttribute.GetName(), *CapacityAttribute.GetName(), Proficiency.MaxXP);
    return true;
}

void UProficiencyComponent::ReapplyRewardsForLevel(FProficiency &Proficiency, int32 TargetLevel) {
    if (!Proficiency.Definition) {
        return;
    }

    APlayerController *Owner = Cast<APlayerController>(GetOwner());
    if (!Owner) {
        return;
    }

    auto Context = FRewardContext(Owner);
    int32 ReappliedCount = 0;

    for (int32 Level = 1; Level < TargetLevel && Level < Proficiency.Track.Num(); ++Level) {
        auto &Milestone = Proficiency.Track[Level];
        for (auto Reward : Milestone.Rewards) {
            // Attribute rewards are restored as one source-addressed ledger set before any other reward replays.
            if (Reward && !Reward->IsA<UAttributeReward>() && Reward->CanReapplyOnLoad()) {
                Reward->Give(Context);
                ReappliedCount++;
            }
        }
    }

    UE_LOG(Myth, Log, TEXT("Proficiency %s: Reapplied %d rewards for %d levels"),
           *Proficiency.Definition->Name.ToString(), ReappliedCount, TargetLevel);
}

void UProficiencyComponent::ApplyLoadedProficiencies() {
    auto Owner = GetOwner();
    if (!Owner->HasAuthority()) {
        return;
    }

    ASC = UMythicCombatComponent::Find(Owner);
    checkf(ASC, TEXT("%s has proficiencies and no combat component"), *GetNameSafe(Owner));

    UGameInstance *GameInstance = GetWorld() ? GetWorld()->GetGameInstance() : nullptr;
    UMythicItemizationDataRegistrySubsystem *Registry = GameInstance
        ? GameInstance->GetSubsystem<UMythicItemizationDataRegistrySubsystem>() : nullptr;
    if (!Registry || !Registry->IsCoreSemanticReady()) {
        if (Registry && !bSemanticDataRequestPending) {
            bSemanticDataRequestPending = true;
            TWeakObjectPtr<UProficiencyComponent> WeakThis(this);
            Registry->RequestCoreSemanticDataAsync(FOnMythicItemizationDataReady::CreateLambda(
                [WeakThis](const bool bSuccess) {
                    if (!WeakThis.IsValid()) return;
                    WeakThis->bSemanticDataRequestPending = false;
                    if (bSuccess) {
                        WeakThis->ApplyLoadedProficiencies();
                    }
                    else {
                        UE_LOG(Myth, Error,
                               TEXT("Proficiency initialization failed because canonical Stat Definitions did not become ready."));
                    }
                }));
        }
        return;
    }

    UMythicAffixApplicationComponent *Application = nullptr;
    if (AActor *OwnerActor = ASC->GetOwner()) {
        Application = OwnerActor->FindComponentByClass<UMythicAffixApplicationComponent>();
    }
    if (!Application) {
        if (AActor *AvatarActor = ASC->GetAvatarActor()) {
            Application = AvatarActor->FindComponentByClass<UMythicAffixApplicationComponent>();
        }
    }
    if (!Application) {
        UE_LOG(Myth, Error,
               TEXT("Proficiency initialization requires the authoritative permanent-stat application component."));
        return;
    }

    // Reject the complete roster before binding delegates or writing any stat. The roster is a semantic graph,
    // so duplicate definitions/tags/progress stats are a whole-graph failure rather than partially usable content.
    TSet<const UProficiencyDefinition *> SeenDefinitions;
    TSet<FGameplayTag> SeenTrackTags;
    TSet<const UMythicStatDefinition *> SeenProgressStats;
    for (const FProficiency &Proficiency : Proficiencies) {
        const UProficiencyDefinition *Definition = Proficiency.Definition;
        const UMythicStatDefinition *ProgressStat = Definition
            ? Definition->GetProgressStatDefinition() : nullptr;
        const UMythicStatDefinition *CapacityStat = ProgressStat
            ? ProgressStat->PairedStat.GetAsset() : nullptr;
        const FMythicStat ProgressAttribute = ProgressStat
            ? FMythicStat(ProgressStat->StatTag) : FMythicStat();
        const FMythicStat CapacityAttribute = CapacityStat
            ? FMythicStat(CapacityStat->StatTag) : FMythicStat();
        if (!Definition || SeenDefinitions.Contains(Definition)
            || !Definition->HasReachableMastery() || !Definition->HasOrderedMilestones()
            || !Definition->TrackTag.IsValid() || SeenTrackTags.Contains(Definition->TrackTag)
            || !ProgressStat || SeenProgressStats.Contains(ProgressStat) || !CapacityStat
            || Registry->FindStat(ProgressStat->GetPrimaryAssetId()) != ProgressStat
            || Registry->FindStat(CapacityStat->GetPrimaryAssetId()) != CapacityStat
            || ProgressStat->PairRole != EMythicStatPairRole::Current
            || CapacityStat->PairRole != EMythicStatPairRole::Capacity
            || CapacityStat->PairedStat.GetAsset() != ProgressStat
            || !ProgressAttribute.IsValid() || !CapacityAttribute.IsValid()
            || !ASC->HasStat(ProgressAttribute)
            || !ASC->HasStat(CapacityAttribute)
            || !FMath::IsFinite(Proficiency.SavedXP) || Proficiency.SavedXP < 0.0f) {
            UE_LOG(Myth, Error,
                   TEXT("Proficiency initialization rejected the complete roster at %s."),
                   *GetNameSafe(Definition));
            return;
        }
        SeenDefinitions.Add(Definition);
        SeenTrackTags.Add(Definition->TrackTag);
        SeenProgressStats.Add(ProgressStat);
    }

    TGuardValue<bool> RestoringGuard(bIsRestoring, true);
    TArray<TPair<FProficiency *, int32>> ToReapply;
    TArray<FGuid> OwnedPermanentSourceGuids;
    TArray<FMythicPermanentStatSourceSpec> DesiredPermanentSources;
    TSet<FGuid> SeenPermanentSourceGuids;

    for (FProficiency &Proficiency : Proficiencies) {
        Proficiency.Instantiate();
        if (Proficiency.Track.Num() != Proficiency.Definition->MaxLevel
            || !ConfigureProgressionAttribute(Proficiency)) {
            UE_LOG(Myth, Error,
                   TEXT("Proficiency initialization failed closed while compiling %s."),
                   *GetNameSafe(Proficiency.Definition));
            return;
        }

        if (Proficiency.SavedXP > Proficiency.MaxXP) {
            UE_LOG(Myth, Warning, TEXT("Proficiency %s: SavedXP %.1f exceeds MaxXP %.1f. Clamping."),
                   *Proficiency.Definition->Name.ToString(), Proficiency.SavedXP, Proficiency.MaxXP);
            Proficiency.SavedXP = Proficiency.MaxXP;
        }

        const int32 Level = UProficiencyDefinition::CalcLevelAtXP(
            Proficiency.SavedXP, Proficiency.Definition);
        UE_LOG(Myth, Log, TEXT("Proficiency %s: Restoring XP=%.1f, Level=%d"),
               *Proficiency.Definition->Name.ToString(), Proficiency.SavedXP, Level);
        ASC->SetStatBase(Proficiency.GetProgressAttribute(), Proficiency.SavedXP);

        for (int32 TrackLevel = 0; TrackLevel < Proficiency.Track.Num(); ++TrackLevel) {
            for (const auto &Reward : Proficiency.Track[TrackLevel].Rewards) {
                const UAttributeReward *AttrReward = Cast<UAttributeReward>(Reward);
                if (!AttrReward) {
                    continue;
                }
                if (!AttrReward->PermanentSourceGuid.IsValid()
                    || SeenPermanentSourceGuids.Contains(AttrReward->PermanentSourceGuid)) {
                    UE_LOG(Myth, Error,
                           TEXT("Proficiency reward source identity is invalid or duplicated on %s."),
                           *GetNameSafe(Proficiency.Definition));
                    return;
                }
                SeenPermanentSourceGuids.Add(AttrReward->PermanentSourceGuid);
                OwnedPermanentSourceGuids.Add(AttrReward->PermanentSourceGuid);
                if (TrackLevel >= 1 && TrackLevel < Level) {
                    DesiredPermanentSources.Add(FMythicPermanentStatSourceSpec{
                        AttrReward->PermanentSourceGuid, AttrReward->TargetStat,
                        AttrReward->Modifier, AttrReward->Magnitude});
                }
            }
        }

        if (Level > 0) {
            ToReapply.Emplace(&Proficiency, Level);
        }
    }

    if (!Application->ReplacePermanentStatSourceSetTransactional(
            OwnedPermanentSourceGuids, DesiredPermanentSources)) {
        UE_LOG(Myth, Error,
               TEXT("Proficiency reward restore failed closed because its complete typed source set was rejected."));
        return;
    }

    for (const TPair<FProficiency *, int32> &Entry : ToReapply) {
        ReapplyRewardsForLevel(*Entry.Key, Entry.Value);
    }
}

FProficiency* UProficiencyComponent::FindCombatProficiency() {
    const FMythicStat CombatAttr = STAT_COMBAT_PROFICIENCY;
    for (auto &Proficiency : Proficiencies) {
        if (Proficiency.GetProgressAttribute() == CombatAttr) {
            return &Proficiency;
        }
    }
    return nullptr;
}

void UProficiencyComponent::GrantCombatXP(float Amount) {
    FProficiency *CombatProf = FindCombatProficiency();
    if (!CombatProf) {
        UE_LOG(Myth, Warning, TEXT("ProficiencyComponent: no combat proficiency configured, cannot grant XP"));
        return;
    }

    // Combat is a proficiency like any other. Granting it by hand skipped GAS.Event.Proficiency.Gained, so a
    // talent that rewards work saw every kind of work except killing.
    GrantProficiencyXPWithContext(CombatProf->Definition, Amount, FGameplayTagContainer());
}

void UProficiencyComponent::GrantProficiencyXP(UProficiencyDefinition *Definition, float Amount) {
    GrantProficiencyXPWithContext(Definition, Amount, FGameplayTagContainer());
}

void UProficiencyComponent::GrantProficiencyXPWithContext(UProficiencyDefinition *Definition, float Amount,
                                                          FGameplayTagContainer ContextTags) {
    TryGrantProficiencyXPWithContext(Definition, Amount, ContextTags);
}

bool UProficiencyComponent::TryGrantProficiencyXPWithContext(
    UProficiencyDefinition *Definition, const float Amount,
    const FGameplayTagContainer &ContextTags) {
    if (!Definition || !FMath::IsFinite(Amount) || Amount <= 0.0f
        || !ASC || !GetOwner() || !GetOwner()->HasAuthority()) {
        return false;
    }

    FProficiency *Prof = nullptr;
    for (auto &P : Proficiencies) {
        if (P.Definition == Definition) {
            Prof = &P;
            break;
        }
    }
    const FMythicStat ProgressAttribute = Prof
        ? Prof->GetProgressAttribute() : FMythicStat();
    if (!Prof || !ProgressAttribute.IsValid()
        || !ASC->HasStat(ProgressAttribute)) {
        UE_LOG(Myth, Warning, TEXT("ProficiencyComponent: no proficiency configured for %s, cannot grant XP"),
               *GetNameSafe(Definition));
        return false;
    }

    const float Current = ASC->GetStatBase(ProgressAttribute);
    const float Updated = Current + MythicProficiencyLevels::ScaleGain(*ASC, Amount);
    if (!FMath::IsFinite(Current) || !FMath::IsFinite(Updated)) {
        return false;
    }
    ASC->SetStatBase(ProgressAttribute, Updated);

    UE_LOG(Myth, Log, TEXT("ProficiencyComponent: granted %.1f %s XP (%.1f -> %.1f)"),
           Amount, *GetNameSafe(Definition), Current, Updated);

    {
        FMythicEventData Payload;
        Payload.EventTag = GAS_EVENT_PROFICIENCY_GAINED;
        Payload.Instigator = ASC->GetAvatarActor();
        Payload.Target = ASC->GetAvatarActor();
        Payload.OptionalObject = Definition;
        Payload.EventMagnitude = Amount;
        if (Definition->TrackTag.IsValid()) {
            Payload.InstigatorTags.AddTag(Definition->TrackTag);
        }
        Payload.InstigatorTags.AppendTags(ContextTags);
        UMythicEventComponent::Send(*ASC, Payload);
    }
    return true;
}

float UProficiencyComponent::ComputeXpOverflow(float CurrentXP, float Amount, float MaxXP) {
    if (MaxXP <= 0.0f || Amount <= 0.0f) {
        return 0.0f;
    }

    return FMath::Clamp((CurrentXP + Amount) - MaxXP, 0.0f, Amount);
}

void UProficiencyComponent::ApplyDeathPenalty(float PenaltyFraction) {
    if (PenaltyFraction <= 0.0f) {
        return;
    }
    if (!ASC || !GetOwner() || !GetOwner()->HasAuthority()) {
        return;
    }

    FProficiency *CombatProf = FindCombatProficiency();
    const FMythicStat ProgressAttribute = CombatProf
        ? CombatProf->GetProgressAttribute() : FMythicStat();
    if (!CombatProf || !ProgressAttribute.IsValid()
        || !ASC->HasStat(ProgressAttribute)) {
        return;
    }

    const float OldXP = ASC->GetStatBase(ProgressAttribute);
    const int32 OldLevel = UProficiencyDefinition::CalcLevelAtXP(OldXP, CombatProf->Definition);
    const float LevelFloorXP = UProficiencyDefinition::CalcCumulativeXPForLevel(OldLevel, CombatProf->Definition);
    const float NewXP = ComputeXpAfterDeathPenalty(OldXP, PenaltyFraction, LevelFloorXP);
    ASC->SetStatBase(ProgressAttribute, NewXP);

    UE_LOG(Myth, Log, TEXT("ProficiencyComponent: death penalty, combat XP %.1f -> %.1f (%.0f%% loss, level %d floor %.1f)"),
           OldXP, NewXP, PenaltyFraction * 100.0f, OldLevel, LevelFloorXP);
}

float UProficiencyComponent::ComputeXpAfterDeathPenalty(float CurrentXP, float PenaltyFraction) {
    return ComputeXpAfterDeathPenalty(CurrentXP, PenaltyFraction, 0.0f);
}

float UProficiencyComponent::ComputeXpAfterDeathPenalty(float CurrentXP, float PenaltyFraction, float LevelFloorXP) {
    const float Frac = FMath::Clamp(PenaltyFraction, 0.0f, 1.0f);
    const float AfterPenalty = FMath::Max(0.0f, CurrentXP * (1.0f - Frac));
    return FMath::Max(LevelFloorXP, AfterPenalty);
}

float UProficiencyComponent::ReadXP(const FProficiency &Proficiency) const {
    // The owning client never restores the component, so its ASC member stays empty there.
    const auto *System = UMythicCombatComponent::Find(GetOwner());
    return UMythicStatComponent::Read(System, Proficiency.GetProgressAttribute(), Proficiency.SavedXP);
}

void FProficiencyMilestonePreview::UpdateDistance(float CurrentXP) {
    RemainingXP = FMath::CeilToDouble(FMath::Max(0., double(RequiredXP) - CurrentXP));
}

namespace {
FGameplayTag StatOf(const FMythicStatDefinitionHandle &Handle) {
    const auto *Stat = Handle.GetAsset();
    return Stat ? Stat->StatTag : FGameplayTag();
}

FText DescribeLevel(const UProficiencyDefinition &Definition, int32 Level, FGameplayTag *OutStat = nullptr) {
    if (Level <= 1 || Definition.AttributeGoals.IsEmpty()) return FText::GetEmpty();
    float Amount;
    const auto &Gain = LevelGain(Definition, Level - 1, Amount);
    if (OutStat) *OutStat = StatOf(Gain.TargetStat);
    return UAttributeReward::DescribeChange(Gain.TargetStat, Gain.Modifier, Amount);
}

FProficiencyGrantPreview DescribeGrant(const URewardBase &Reward) {
    FProficiencyGrantPreview Entry;
    Entry.Description = Reward.GetPreviewText();
    Entry.Kind = Reward.GetClass();
    Entry.Icon = Reward.GetPreviewIcon();
    if (const auto *Item = Cast<UItemReward>(&Reward); Item && Item->Item) {
        Entry.Portrait = FSoftObjectPath(Item->Item);
    } else if (const auto *Gain = Cast<UAttributeReward>(&Reward); Gain && Entry.Icon.IsNull()) {
        Entry.Stat = StatOf(Gain->TargetStat);
    }
    return Entry;
}

FProficiencyMilestonePreview DescribeStep(const UProficiencyDefinition &Definition, int32 Level, float CurrentXP,
                                          const FMilestone *Mark) {
    FProficiencyMilestonePreview Preview;
    Preview.Level = Level;
    Preview.RequiredXP = UProficiencyDefinition::CalcCumulativeXPForLevel(Level, &Definition);
    Preview.UpdateDistance(CurrentXP);
    if (Mark) {
        Preview.Name = Mark->Name;
        Preview.Icon = Mark->Icon;
        TArray<FText> Spoken;
        for (const URewardBase *Reward : Mark->Rewards) {
            if (!Reward) continue;
            auto Grant = DescribeGrant(*Reward);
            if (Grant.Description.IsEmptyOrWhitespace()) continue;
            Spoken.Add(Grant.Description);
            Preview.Grants.Add(MoveTemp(Grant));
        }
        Preview.Benefits = FText::Join(FText::FromString(TEXT("\n")), Spoken);
        Preview.bMilestone = !Preview.Name.IsEmpty() || !Preview.Grants.IsEmpty();
    }
    Preview.RegularGain = DescribeLevel(Definition, Level, &Preview.GainStat);
    return Preview;
}
}

FProficiencyGrantPreview UProficiencyComponent::ReadAward(const UProficiencyDefinition &Trade,
    const FProficiencyAward &Award, FText &Title, TSoftObjectPtr<UTexture2D> &Emblem) {
    Title = FText::GetEmpty();
    Emblem = Trade.Icon;
    FProficiencyGrantPreview Grant;
    if (Award.Level < 1 || Award.Level > Trade.MaxLevel) return Grant;
    const int32 Index = Trade.FirstMarkAt(Award.Level);
    const auto *Mark = Trade.GetMilestoneLevel(Index) == Award.Level ? &Trade.KeyMilestones[Index] : nullptr;
    if (Mark) {
        Title = Mark->Name;
        if (!Mark->Icon.IsNull()) Emblem = Mark->Icon;
    }
    if (Award.Count < 1) return Grant;
    if (Award.Grant == INDEX_NONE) {
        Grant.Kind = UAttributeReward::StaticClass();
        Grant.Description = DescribeLevel(Trade, Award.Level, &Grant.Stat);
        return Grant;
    }
    if (!Mark || !Mark->Rewards.IsValidIndex(Award.Grant)) return Grant;
    const URewardBase *Reward = Mark->Rewards[Award.Grant];
    if (!Reward) return Grant;
    Grant = DescribeGrant(*Reward);
    if (const auto *Item = Cast<UItemReward>(Reward); Item && Item->Item && Item->Quantity != Award.Count) {
        Grant.Description = FText::Format(NSLOCTEXT("Mythic", "ItemRewardQuantity", "{0} × {1}"),
            FText::AsNumber(Award.Count), Item->Item->Name);
    }
    if (Award.bDroppedNearby && !Grant.Description.IsEmpty()) {
        Grant.Description = FText::Format(NSLOCTEXT("MythicProficiencies", "Nearby", "{0} · Dropped nearby"), Grant.Description);
    }
    return Grant;
}

FProficiencySummary UProficiencyComponent::GetStanding(int32 Index) const {
    FProficiencySummary Summary;
    if (!Proficiencies.IsValidIndex(Index)) {
        return Summary;
    }

    const FProficiency &Prof = Proficiencies[Index];
    if (!Prof.Definition) {
        return Summary;
    }

    Summary.Name = Prof.Definition->Name;
    Summary.TrackTag = Prof.Definition->TrackTag;
    Summary.Description = Prof.Definition->Description;
    Summary.Icon = Prof.Definition->Icon;

    Summary.CurrentXP = ReadXP(Prof);

    Summary.Level = UProficiencyDefinition::CalcLevelAtXP(Summary.CurrentXP, Prof.Definition);

    Summary.LevelXPStart = UProficiencyDefinition::CalcCumulativeXPForLevel(Summary.Level, Prof.Definition);
    Summary.MaxLevel = Prof.Definition->MaxLevel;
    Summary.MilestoneCount = Prof.Definition->KeyMilestones.Num();
    Summary.bMastered = Summary.Level >= Summary.MaxLevel;
    if (Summary.bMastered) {
        Summary.ProgressFraction = 1.0f;
        Summary.LevelXPEnd = Summary.LevelXPStart;
    } else {
        Summary.LevelXPEnd = UProficiencyDefinition::CalcCumulativeXPForLevel(Summary.Level + 1, Prof.Definition);
        const float Cost = Summary.LevelXPEnd - Summary.LevelXPStart;
        if (Cost > 0.0f) {
            Summary.ProgressFraction = FMath::Clamp((Summary.CurrentXP - Summary.LevelXPStart) / Cost, 0.0f, 1.0f);
        }
        Summary.NextLevelGain = DescribeLevel(*Prof.Definition, Summary.Level + 1);
        const auto &Marks = Prof.Definition->KeyMilestones;
        for (int32 Key = Prof.Definition->FirstMarkAt(Summary.Level + 1); Key < Marks.Num(); ++Key) {
            if (Marks[Key].Name.IsEmpty() && Marks[Key].Rewards.IsEmpty()) continue;
            Summary.NextMilestoneName = Marks[Key].Name;
            Summary.NextMilestoneLevel = Prof.Definition->GetMilestoneLevel(Key);
            break;
        }
    }
    return Summary;
}

void UProficiencyComponent::ReadLevels(int32 Index, int32 First, int32 Count, float CurrentXP,
                                        TArray<FProficiencyMilestonePreview> &Out) const {
    Out.Reset();
    if (!Proficiencies.IsValidIndex(Index) || First < 1 || Count <= 0) return;
    const auto *Definition = Proficiencies[Index].Definition.Get();
    if (!Definition || First > Definition->MaxLevel) return;
    Count = FMath::Min(Count, Definition->MaxLevel - First + 1);
    Out.Reserve(Count);
    int32 Key = Definition->FirstMarkAt(First);
    for (int32 Offset = 0; Offset < Count; ++Offset) {
        const int32 Level = First + Offset;
        const auto *Mark = Definition->GetMilestoneLevel(Key) == Level ? &Definition->KeyMilestones[Key++] : nullptr;
        Out.Add(DescribeStep(*Definition, Level, CurrentXP, Mark));
    }
}

FProficiencySummary UProficiencyComponent::GetSummary(int32 Index) const {
    FProficiencySummary Summary = GetStanding(Index);
    if (Summary.MaxLevel < 1) return Summary;
    const auto &Definition = *Proficiencies[Index].Definition;
    Summary.Milestones.Reserve(Definition.KeyMilestones.Num());
    for (int32 Key = 0; Key < Definition.KeyMilestones.Num(); ++Key) {
        auto Preview = DescribeStep(Definition, Definition.GetMilestoneLevel(Key), Summary.CurrentXP, &Definition.KeyMilestones[Key]);
        if (Preview.bMilestone) Summary.Milestones.Add(MoveTemp(Preview));
    }
    return Summary;
}

bool UProficiencyComponent::TryGetLevelForDefinition(
    const UProficiencyDefinition *Definition, int32 &OutLevel) const {
    OutLevel = 0;
    if (!Definition) {
        return false;
    }

    const FProficiency *Match = nullptr;
    for (const FProficiency &Proficiency : Proficiencies) {
        if (Proficiency.Definition != Definition) {
            continue;
        }
        if (Match) {
            return false;
        }
        Match = &Proficiency;
    }
    if (!Match) {
        return false;
    }

    const float CurrentXP = ReadXP(*Match);
    if (!FMath::IsFinite(CurrentXP) || CurrentXP < 0.0f) {
        return false;
    }

    OutLevel = UProficiencyDefinition::CalcLevelAtXP(CurrentXP, Definition);
    return OutLevel >= 0;
}

int32 UProficiencyComponent::FindLevel(const AMythicPlayerController& Player, const UProficiencyDefinition* Definition) {
    int32 Level = 0;
    const auto* Skills = Player.GetProficiencyComponent();
    if (Skills && Definition) Skills->TryGetLevelForDefinition(Definition, Level);
    return Level;
}

void UProficiencyComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    DOREPLIFETIME_CONDITION(UProficiencyComponent, Proficiencies, COND_OwnerOnly);
}
