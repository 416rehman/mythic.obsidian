#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "System/MythicAssetManager.h"
#include "World/Harvesting/MythicHarvestReceiptTypes.h"
#include "World/Harvesting/MythicHarvestRewardEscrowTypes.h"
#include "World/Harvesting/MythicHarvestRewardOutboxSubsystem.h"
#include "World/Harvesting/MythicHarvestTypes.h"

namespace MythicHarvestLineageRetirementTestsPrivate {
const FString Retired(TEXT("character-retired"));
const FString Kept(TEXT("character-kept"));
const FGuid RetiredEpoch(401, 402, 403, 404);
const FGuid KeptEpoch(411, 412, 413, 414);
const FGuid WorldEpoch(421, 422, 423, 424);
const FGuid NodeGuid(431, 432, 433, 434);
constexpr uint32 CompletedGeneration = 9;

FMythicSavedHarvestRewardGrantV1 MakeGrant(const FString &Contributor,
                                           const int32 RewardRowIndex) {
    FMythicSavedHarvestRewardGrantV1 Grant;
    Grant.WorldEpoch = WorldEpoch;
    Grant.NodeGuid = NodeGuid;
    Grant.Generation = CompletedGeneration - 1;
    Grant.Channel = EMythicHarvestRewardChannel::PrimaryMaterial;
    Grant.RewardRowIndex = RewardRowIndex;
    Grant.ContributorKey = Contributor;
    Grant.ItemDefinitionId = FPrimaryAssetId(
        FPrimaryAssetType(TEXT("ItemDefinition")),
        FName(TEXT("LineageTestOre")));
    Grant.OriginalQuantity = 7;
    Grant.RemainingQuantity = 3;
    Grant.ItemLevel = 5;
    Grant.ItemSeed = 0x0123456789abcdefull + RewardRowIndex;
    Grant.ReceiptKey = FMythicHarvestReceiptKey::MakeCompletion(
        Grant.WorldEpoch, FMythicHarvestNodeId(Grant.NodeGuid),
        Grant.Generation,
        EMythicHarvestReceiptChannel::PrimaryMaterial,
        static_cast<uint32>(Grant.RewardRowIndex));
    Grant.ReceiptPayloadFingerprint =
        FMythicHarvestReceiptFingerprint::Build(
            Grant.ReceiptKey, Grant.ItemDefinitionId,
            Grant.OriginalQuantity, Grant.ItemSeed,
            static_cast<uint32>(Grant.ItemLevel),
            static_cast<uint32>(
                static_cast<uint8>(Grant.ResolvedQuality)));
    return Grant;
}

FMythicSavedHarvestDurabilityCostV1 MakeWear(const FString &Contributor) {
    FMythicSavedHarvestDurabilityCostV1 Cost;
    Cost.WorldEpoch = WorldEpoch;
    Cost.NodeGuid = NodeGuid;
    Cost.Generation = CompletedGeneration + 1;
    Cost.ContributorKey = Contributor;
    Cost.ToolItemInstanceGuid = FGuid(441, 442, 443, 444);
    Cost.CumulativeWearTarget = 5;
    Cost.DurablyAppliedWearTarget = 3;
    Cost.ReceiptKey = FMythicHarvestReceiptKey::MakeDurabilityCost(
        Cost.WorldEpoch, FMythicHarvestNodeId(Cost.NodeGuid),
        Cost.Generation, Contributor, Cost.ToolItemInstanceGuid);
    Cost.ReceiptPayloadFingerprint =
        FMythicHarvestReceiptFingerprint::BuildDurabilityCostSeries(
            Cost.ReceiptKey, Cost.ToolItemInstanceGuid);
    return Cost;
}

FMythicSavedHarvestContributorLedgerFenceV1 MakeFence(
    const FString &Contributor, const FGuid &LedgerEpoch,
    const uint64 MinimumLedgerRevision) {
    FMythicSavedHarvestContributorLedgerFenceV1 Fence;
    Fence.ContributorKey = Contributor;
    Fence.LedgerEpoch = LedgerEpoch;
    Fence.MinimumLedgerRevision = MinimumLedgerRevision;
    return Fence;
}

/** A world past one node lifecycle, owing both characters an item and the retired one some wear, fencing both. */
FMythicHarvestRewardOutboxSaveV1 MakeWorld() {
    FMythicHarvestRewardOutboxSaveV1 World;
    World.WorldEpoch = WorldEpoch;
    World.SnapshotSequence = 1;
    FMythicSavedHarvestRewardCompletionV1 &Completion =
        World.KnownCompletions.AddDefaulted_GetRef();
    Completion.WorldEpoch = WorldEpoch;
    Completion.NodeGuid = NodeGuid;
    Completion.Generation = CompletedGeneration;
    FMythicSavedHarvestGenerationHighWaterV1 &HighWater =
        World.GenerationHighWatermarks.AddDefaulted_GetRef();
    HighWater.WorldEpoch = WorldEpoch;
    HighWater.NodeGuid = NodeGuid;
    HighWater.HighestKnownGeneration = CompletedGeneration;
    World.PendingGrants.Add(MakeGrant(Retired, 2));
    World.PendingGrants.Add(MakeGrant(Kept, 3));
    World.DurabilityCosts.Add(MakeWear(Retired));
    World.ContributorLedgerFences.Add(MakeFence(Retired, RetiredEpoch, 3));
    World.ContributorLedgerFences.Add(MakeFence(Kept, KeptEpoch, 1));
    return World;
}

/** Owed XP and quest credit for the completed lifecycle, and applied work on the next one. */
bool AddXPDeliveries(FMythicHarvestRewardOutboxSaveV1 &World,
                     const FString &Contributor) {
    FMythicSavedHarvestCompletionDeliveryV1 &Completion =
        World.PendingCompletionDeliveries.AddDefaulted_GetRef();
    Completion.WorldEpoch = WorldEpoch;
    Completion.NodeGuid = NodeGuid;
    Completion.Generation = CompletedGeneration;
    Completion.ContributorKey = Contributor;
    Completion.ProficiencyDefinitionId = FPrimaryAssetId(
        UMythicAssetManager::ProficiencyDefinitionType,
        FName(TEXT("Mining_Proficiency")));
    Completion.HarvestableDefinitionId = FPrimaryAssetId(
        UMythicAssetManager::HarvestableDefinitionType,
        FName(TEXT("Rock")));
    Completion.CompletionProficiencyXPQuanta =
        25 * FMythicHarvestReceiptQuantity::QuantaPerUnit;
    Completion.QuestCreditCount = 1;
    Completion.ProficiencyReceiptKey =
        FMythicHarvestReceiptKey::MakeCompletion(
            WorldEpoch, FMythicHarvestNodeId(NodeGuid),
            CompletedGeneration,
            EMythicHarvestReceiptChannel::CompletionProficiencyXP);
    Completion.ProficiencyReceiptPayloadFingerprint =
        FMythicHarvestReceiptFingerprint::Build(
            Completion.ProficiencyReceiptKey,
            Completion.ProficiencyDefinitionId,
            Completion.CompletionProficiencyXPQuanta,
            0, 0, 0, Completion.ProficiencyContextTags);
    Completion.QuestReceiptKey =
        FMythicHarvestReceiptKey::MakeCompletion(
            WorldEpoch, FMythicHarvestNodeId(NodeGuid),
            CompletedGeneration,
            EMythicHarvestReceiptChannel::CompletionQuestCredit);
    Completion.QuestReceiptPayloadFingerprint =
        FMythicHarvestReceiptFingerprint::Build(
            Completion.QuestReceiptKey,
            Completion.HarvestableDefinitionId,
            Completion.QuestCreditCount, 0, 0, 0);

    FMythicSavedHarvestWorkDeliveryV1 &Work =
        World.PendingWorkDeliveries.AddDefaulted_GetRef();
    Work.WorldEpoch = WorldEpoch;
    Work.NodeGuid = NodeGuid;
    Work.Generation = CompletedGeneration + 1;
    Work.ContributorKey = Contributor;
    Work.WorkRewardContract.bInitialized = true;
    Work.WorkRewardContract.ProficiencyDefinitionId =
        Completion.ProficiencyDefinitionId;
    Work.WorkRewardContract.ProficiencyXPPerWorkUnitQuanta =
        2 * FMythicHarvestReceiptQuantity::QuantaPerUnit;
    Work.CumulativeAppliedWorkQuanta =
        5 * FMythicHarvestWork::QuantaPerWorkUnit;
    if (!FMythicHarvestReceiptQuantity::TryCalculateCumulativeAppliedWorkXP(
            Work.CumulativeAppliedWorkQuanta,
            Work.WorkRewardContract.ProficiencyXPPerWorkUnitQuanta,
            Work.ProficiencyXPQuanta)) {
        return false;
    }
    Work.ReceiptKey = FMythicHarvestReceiptKey::MakeAppliedWork(
        Work.WorldEpoch, FMythicHarvestNodeId(Work.NodeGuid),
        Work.Generation, Work.ContributorKey);
    Work.ReceiptPayloadFingerprint =
        FMythicHarvestReceiptFingerprint::BuildAppliedWorkSeries(
            Work.ReceiptKey,
            Work.WorkRewardContract.ProficiencyDefinitionId,
            Work.WorkRewardContract.ProficiencyXPPerWorkUnitQuanta,
            Work.WorkRewardContract.ContextTags);
    return true;
}

/** The ledger a replacement character starts with: a lineage no world has seen. */
FMythicHarvestReceiptLedgerSaveV1 MakeReplacementLedger() {
    FMythicHarvestReceiptLedgerSaveV1 Ledger;
    Ledger.LedgerEpoch = FGuid(451, 452, 453, 454);
    return Ledger;
}

FMythicHarvestItemEscrowSaveV1 MakeEmptyEscrow() {
    FMythicHarvestItemEscrowSaveV1 Escrow;
    Escrow.EscrowEpoch = FGuid(461, 462, 463, 464);
    Escrow.EscrowRevision = 1;
    return Escrow;
}

int32 CountRowsOf(const FMythicHarvestRewardOutboxSaveV1 &World,
                  const FString &Contributor) {
    const auto Owned = [&Contributor](const auto &Row) {
        return Row.ContributorKey == Contributor;
    };
    return World.ContributorLedgerFences.FilterByPredicate(Owned).Num()
        + World.PendingGrants.FilterByPredicate(Owned).Num()
        + World.PendingCompletionDeliveries.FilterByPredicate(Owned).Num()
        + World.PendingWorkDeliveries.FilterByPredicate(Owned).Num()
        + World.DurabilityCosts.FilterByPredicate(Owned).Num();
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicHarvestSavedLineageRetirementTest,
    "Mythic.Harvesting.Lineage.SavedWorldDropsRetiredLineage",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicHarvestSavedLineageRetirementTest::RunTest(
    const FString &Parameters) {
    using namespace MythicHarvestLineageRetirementTestsPrivate;
    FMythicHarvestRewardOutboxSaveV1 World = MakeWorld();
    if (!TestTrue(TEXT("the owed work XP is representable"),
                  AddXPDeliveries(World, Retired))) {
        return false;
    }
    FName Diagnostic;
    if (!TestTrue(TEXT("the saved world is a valid outbox snapshot"),
                  UMythicHarvestRewardOutboxSubsystem::ValidateSaveSnapshot(
                      World, Diagnostic))) {
        AddError(Diagnostic.ToString());
        return false;
    }
    const int32 KeptRows = CountRowsOf(World, Kept);
    TestEqual(TEXT("the retired character owes a fence, an item, XP, work and wear"),
              CountRowsOf(World, Retired), 5);

    const FMythicHarvestReceiptLedgerSaveV1 Replacement =
        MakeReplacementLedger();
    const FMythicHarvestItemEscrowSaveV1 Escrow = MakeEmptyEscrow();
    TestFalse(TEXT("the saved world refuses the replacement's new lineage"),
              UMythicHarvestRewardOutboxSubsystem::
                  ValidateCharacterReceiptSnapshotAgainstWorld(
                      World, Retired, Replacement, Escrow, Diagnostic));
    TestEqual(TEXT("it refuses it as a lineage mismatch"), Diagnostic,
              FName(TEXT("HarvestCharacterLedgerLineageMismatch")));

    const FGuid Unrelated(471, 472, 473, 474);
    TestFalse(TEXT("a lineage the world does not fence strips nothing"),
              UMythicHarvestRewardOutboxSubsystem::
                  StripRetiredContributorLineage(
                      World, Retired, {Unrelated}));
    TestEqual(TEXT("so the retired character keeps every row"),
              CountRowsOf(World, Retired), 5);

    TestTrue(TEXT("the fenced lineage, once retired, is stripped"),
             UMythicHarvestRewardOutboxSubsystem::
                 StripRetiredContributorLineage(
                     World, Retired, {Unrelated, RetiredEpoch}));
    TestEqual(TEXT("every row of the retired lineage is gone"),
              CountRowsOf(World, Retired), 0);
    TestEqual(TEXT("the other character keeps every row"),
              CountRowsOf(World, Kept), KeptRows);
    TestTrue(TEXT("the stripped world is still a valid outbox snapshot"),
             UMythicHarvestRewardOutboxSubsystem::ValidateSaveSnapshot(
                 World, Diagnostic));
    TestTrue(TEXT("the stripped world accepts the replacement"),
             UMythicHarvestRewardOutboxSubsystem::
                 ValidateCharacterReceiptSnapshotAgainstWorld(
                     World, Retired, Replacement, Escrow, Diagnostic));
    TestFalse(TEXT("the other character's fence still holds"),
              UMythicHarvestRewardOutboxSubsystem::
                  ValidateCharacterReceiptSnapshotAgainstWorld(
                      World, Kept, Replacement, Escrow, Diagnostic));
    TestFalse(TEXT("a second strip finds nothing left"),
              UMythicHarvestRewardOutboxSubsystem::
                  StripRetiredContributorLineage(
                      World, Retired, {RetiredEpoch}));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicHarvestLiveLineageRetirementTest,
    "Mythic.Harvesting.Lineage.LiveWorldRetiresReplacedCharacter",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicHarvestLiveLineageRetirementTest::RunTest(
    const FString &Parameters) {
    using namespace MythicHarvestLineageRetirementTestsPrivate;
    UMythicHarvestRewardOutboxSubsystem *Outbox =
        NewObject<UMythicHarvestRewardOutboxSubsystem>();
    FName Diagnostic;
    if (!TestTrue(TEXT("the world restores"),
                  Outbox->RestoreSaveSnapshot(MakeWorld(), Diagnostic))) {
        AddError(Diagnostic.ToString());
        return false;
    }
    TestEqual(TEXT("both characters are owed an item"),
              Outbox->GetPendingGrantCount(), 2);
    TestEqual(TEXT("the retired character's wear is still owed"),
              Outbox->GetPendingWorkCount(), 3);

    const FMythicHarvestReceiptLedgerSaveV1 Replacement =
        MakeReplacementLedger();
    const FMythicHarvestItemEscrowSaveV1 Escrow = MakeEmptyEscrow();
    TestFalse(TEXT("the fence refuses the replacement before it is retired"),
              Outbox->ValidateCharacterReceiptSnapshot(
                  Retired, Replacement, Escrow, Diagnostic));
    TestEqual(TEXT("the world names the lineage it fences"),
              Outbox->FindContributorLedgerEpoch(Retired), RetiredEpoch);
    TestFalse(TEXT("and names none for a character it never saw"),
              Outbox->FindContributorLedgerEpoch(TEXT("Unseen")).IsValid());

    FGuid RetiredLineage;
    TestTrue(TEXT("the lineage retires"),
             Outbox->RetireContributorLineage(Retired, RetiredLineage));
    TestEqual(TEXT("it reports the lineage the world fenced"),
              RetiredLineage, RetiredEpoch);
    TestFalse(TEXT("the world no longer names a lineage for it"),
              Outbox->FindContributorLedgerEpoch(Retired).IsValid());
    TestEqual(TEXT("only the other character is still owed an item"),
              Outbox->GetPendingGrantCount(), 1);
    TestEqual(TEXT("the retired character's wear is no longer owed"),
              Outbox->GetPendingWorkCount(), 1);
    TestTrue(TEXT("the replacement is accepted"),
             Outbox->ValidateCharacterReceiptSnapshot(
                 Retired, Replacement, Escrow, Diagnostic));
    TestFalse(TEXT("the other character's fence still holds"),
              Outbox->ValidateCharacterReceiptSnapshot(
                  Kept, Replacement, Escrow, Diagnostic));

    TestTrue(TEXT("retiring again succeeds with nothing to retire"),
             Outbox->RetireContributorLineage(Retired, RetiredLineage));
    TestFalse(TEXT("and reports no fenced lineage"),
              RetiredLineage.IsValid());
    return true;
}

#endif
