#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"

#include "AI/NPCs/MythicNPCData.h"
#include "AI/NPCs/MythicNpcCombat.h"
#include "Animation/AnimSequence.h"
#include "Engine/SkeletalMesh.h"
#include "GameplayEffect.h"
#include "GAS/Abilities/MythicGameplayAbility.h"
#include "World/Death/MythicCorpse.h"
#include "AI/MythicTags_AI.h"
#include "Knowledge/MythicTags_Knowledge.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "Itemization/Inventory/Fragments/Passive/YieldQualityFragment.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/MythicLootSettings.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"

const FPrimaryAssetType UMythicNpcKindDefinition::PrimaryAssetType(TEXT("MythicNpcKind"));

void UMythicNpcKindDefinition::PostLoad() {
    Super::PostLoad();
    Profile.RefreshSeed();
}

#if WITH_EDITOR
void UMythicNpcKindDefinition::PostEditChangeProperty(FPropertyChangedEvent& Event) {
    Profile.RefreshSeed();
    Super::PostEditChangeProperty(Event);
}
#endif

void FMythicNpcBody::SetDimensions(FMythicPlacementParams& Params) const {
    Params.CapsuleRadius = Radius * Scale;
    Params.CapsuleHalfHeight = HalfHeight * Scale;
}

float FMythicNpcBody::StrikeDuration() const {
    return Strike ? Strike->GetPlayLength() : 0.f;
}

bool FMythicNpcBody::IsValid(bool bModular) const {
    if (!Rig || !Corpse || Scale <= 0.f || !FMath::IsFinite(Scale) || Offset.ContainsNaN()
        || !(HalfHeight >= Radius && Radius > 0.f) || !FMath::IsFinite(HalfHeight)
        || !(GroundAlignment >= 0.f && GroundAlignment <= 1.f)
        || !(AccelerationSeconds > 0.f && FMath::IsFinite(AccelerationSeconds))
        || !FMath::IsFinite(JumpHeight) || JumpHeight < 0.f
        || !(StopSpeed >= 0.f && StartSpeed >= 0.f && (StartSpeed == 0.f || StartSpeed >= StopSpeed))
        || !(LoseSight >= Sight && Sight >= 0.f) || !FMath::IsFinite(LoseSight)
        || !Category.IsValid() || GetAITierInt(Tier) < 0 || Effects.IsEmpty()
        || Effects.ContainsByPredicate([](const auto& Effect) { return !Effect; })) return false;
    if (bModular) return Attack && !Strike && !Death;
    if (!Death || Death->GetSkeleton() != Rig->GetSkeleton()) return false;
    if (!Attack) return !Strike && Windup == 0.f && Reach == 0.f;
    return Strike && Strike->GetSkeleton() == Rig->GetSkeleton() && Reach > 0.f && FMath::IsFinite(Reach)
        && Windup > 0.f && Windup <= StrikeDuration();
}

bool FMythicNpcAssignment::IsAdditionalTrait(FGameplayTag Trait) {
    return Trait.MatchesTag(TAG_NPC_TRAIT) && Trait != TAG_NPC_TRAIT && !Trait.MatchesTag(TAG_NPC_ASSIGNMENT);
}

FTransform UMythicNpcKindDefinition::MeshAtFeet(float Scale) const {
    return FTransform(FRotator(0., Presentation.MeshForwardYaw, 0.), Body.Offset * Scale, FVector(Scale));
}

FMythicNpcCombatSpec UMythicNpcKindDefinition::MakeCombatSpec(const FMythicNPCData& Data, bool bUnarmed) const {
    const auto* Job = Data.FindAssignment();
    return {Data, Data.EntityId, Profile.KindTag, Body.Category, Job ? Job->Tier : Body.Tier, Job ? Job->Bestiary : Body.Bestiary,
        bUnarmed ? TSubclassOf<UMythicGameplayAbility>() : Body.Attack, Body.Effects,
        Body.Affixes.Get(), Body.PartyHealth, Body.PartyDamage, Job};
}

FPrimaryAssetId UMythicNpcKindDefinition::GetPrimaryAssetId() const {
    return Profile.KindTag.IsValid()
        ? FPrimaryAssetId(PrimaryAssetType, Profile.KindTag.GetTagName()) : FPrimaryAssetId();
}

void UMythicNpcKindDefinition::Validate(FGameplayTag RoleKind, TArray<FString>& Errors) const {
    const auto Reject = [&](const TCHAR* Reason) { Errors.Add(FString::Printf(TEXT("%s: %s"), *GetPathName(), Reason)); };
    const bool bRoles = Profile.KindTag == RoleKind;
    if (!Profile.KindTag.MatchesTag(TAG_NPC_KIND) || Profile.KindTag == TAG_NPC_KIND || Profile.DisplayName.IsEmpty()) {
        Reject(TEXT("Select a registered kind and a localized name."));
    }
    for (const FGameplayTag Trait : Traits) {
        if (!FMythicNpcAssignment::IsAdditionalTrait(Trait)) Reject(TEXT("Select traits below Npc.Trait outside the assignment tree."));
    }
    if ((Profile.Habitat == EMythicNpcHabitat::Scheduled) != bRoles) Reject(TEXT("Scheduled homes require the role kind set in Mythic Identity."));
    if (!bRoles && !Assignments.IsEmpty()) Reject(TEXT("Only a kind with scheduled roles can supply assignments."));
    if (!bRoles && (Profile.HomeSpacingCells < 1 || !FMath::IsFinite(Profile.RecoveryDays) || Profile.RecoveryDays <= 0.f)) {
        Reject(TEXT("Set a positive home spacing in cells and a positive replacement time in game days."));
    }
    const auto& Pen = Husbandry;
    if (!FMath::IsFinite(Pen.FeedSecondsPerUnit) || !FMath::IsFinite(Pen.MaxFeedBankSeconds)
        || !FMath::IsFinite(Pen.ProduceIntervalSeconds) || !FMath::IsFinite(Pen.FarmingXPPerUnit)
        || Pen.FeedSecondsPerUnit < 0.f || Pen.MaxFeedBankSeconds < Pen.FeedSecondsPerUnit
        || Pen.MaxStoredUnitsPerAnimal <= 0 || Pen.ProduceIntervalSeconds < 0.f || Pen.FarmingXPPerUnit < 0.f
        || (Pen.FarmingXPPerUnit > 0.f && !Pen.Farming) || (Pen.ProduceIntervalSeconds > 0 && Pen.FeedSecondsPerUnit <= 0)
        || (Profile.Habitat != EMythicNpcHabitat::Domestic && (!Pen.StockItem.IsNull() || Pen.FeedSecondsPerUnit > 0.f))) {
        Reject(TEXT("Use a domestic kind with finite production, a full feed serving and a Farming track for XP."));
    }
    if (Pen.ProduceIntervalSeconds > 0.f && (!Pen.Produce || Pen.Produce->StackSizeMax < Pen.MaxStoredUnitsPerAnimal
        || !UItemDefinition::GetFragment<UYieldQualityFragment>(Pen.Produce))) {
        Reject(TEXT("Choose graded produce with room in one stack for a full harvest."));
    }
    if (!Levels.IsValid()) Reject(TEXT("Choose a positive combat level range with minimum no higher than maximum."));
    if (bRoles && Profile.EmbodimentClass.IsNull()) Reject(TEXT("The role kind requires a body."));
    if (!Body.IsValid(bRoles) || !Body.Bestiary.MatchesTag(CODEX_BESTIARY_ROOT) || Body.Bestiary == CODEX_BESTIARY_ROOT) {
        Reject(TEXT("Choose a rig, valid body dimensions, combat and reward data, a bestiary entry and matching animations."));
    }
    if (bRoles != Presentation.Provider.IsNull() || (!bRoles && (!Profile.EmbodimentClass.IsNull()
        || Profile.PublicIdentityDefinition.IsNull() || !(Presentation.WalkSpeed > 0.f)
        || !(Presentation.RunSpeed > Presentation.WalkSpeed) || !FMath::IsFinite(Presentation.RunSpeed)
        || !FMath::IsFinite(Presentation.MeshForwardYaw)))) {
        Reject(TEXT("A single-mesh kind needs a public identity, a Mass provider and a faster running gait."));
    }
    if (!(Presentation.WalkSpeed > FMath::Max(Body.StartSpeed, Body.StopSpeed)
        && Presentation.RunSpeed >= Presentation.WalkSpeed && FMath::IsFinite(Presentation.RunSpeed))) {
        Reject(TEXT("Start and stop thresholds must lie below walking speed. Run speed must be at least walking speed."));
    }
    if (!Presentation.Variation.IsValid()) {
        Reject(TEXT("Age fractions must fit within one. Order size and drive ranges, use positive sizes and nonnegative drive. ")
               TEXT("Choose finite nonnegative coat weights with a positive total for variation. Each coat needs its own network index."));
    }
    if (Riding.Action && (!Riding.IsRideable() || Presentation.Provider.IsNull() || Riding.Coat > Presentation.Variation.Coats.Num()
        || !Body.Rig || Body.Rig->GetRefSkeleton().FindBoneIndex(Riding.SeatBone) == INDEX_NONE)) {
        Reject(TEXT("Riding requires a Mass body, one seat bone, rider motion, locomotion and positive distances."));
    }
    const auto& Loot = UMythicLootSettings::Get();
    if (Profile.HarvestYields.Num() > Loot.MaxSkinningRows) Reject(TEXT("Too many skinning rows for one carcass."));
    for (const auto& Yield : Profile.HarvestYields) {
        if (!Loot.CanSkin(Yield.Item, Yield.Quantity)) {
            Errors.Add(FString::Printf(TEXT("%s: %s requires a valid item type, one Yield Quality fragment and 1 to %d units."),
                *GetPathName(), *GetNameSafe(Yield.Item), Loot.MaxSkinningQuantity));
        }
    }
}
