#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/NPCs/MythicNpcHusk.h"
#include "Algo/Reverse.h"
#include "GameplayEffectAggregator.h"
#include "GameFramework/GameModeBase.h"
#include "GAS/Abilities/MythicGA_Triggered.h"
#include "Itemization/Affixes/MythicAffixApplicationComponent.h"
#include "Itemization/Inventory/Fragments/Passive/AffixesFragment.h"
#include "Itemization/Inventory/Fragments/Passive/SocketsFragment.h"
#include "Itemization/Inventory/Fragments/Passive/TalentFragment.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "MassAbilityProfile.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Player/MythicPlayerController.h"
#include "Tests/GAS/MythicAbilityStudyTimings.h"
#include "Tests/Itemization/MythicNpcEquipmentFixture.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include <limits>

namespace MythicEquipmentStudy {
using namespace UE::MassAbilities;
using namespace MythicNpcPossessionTests;

constexpr uint64 RollSeed = 173;
enum EMethod { Gas, Compiled, Profile, Methods };

int32 FindSlot(const UMythicInventoryComponent &Inventory, UMythicItemInstance &Item,
        EMythicInventorySlotDomain Domain) {
    for (int32 I = 0; I < Inventory.GetNumSlots(); ++I) {
        const auto &Slot = Inventory.GetAllSlots()[I];
        const bool bFits = Domain == EMythicInventorySlotDomain::Equipment ? Slot.AppliesEquipmentEffects() : Slot.IsEmptyPickupSlot();
        if (bFits && Inventory.CanSlotAcceptItem(I, &Item)) return I;
    }
    return INDEX_NONE;
}

bool Compare(const FMythicActionAffixSnapshot &Snapshot, TMap<FGameplayAttribute, float> &Expected,
        FAutomationTestBase *Report = nullptr) {
    int32 Subjects = 1;
    int32 Repeats = 1;
    if (Report) {
        FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRecipients="), Subjects);
        FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRepeats="), Repeats);
    }
    TSet<FGuid> Winners;
    if (!UMythicAffixApplicationComponent::ResolveActionEquipmentBases(Snapshot, {}, {}, {}, Expected)
        || Subjects <= 0 || Repeats <= 0 || Expected.IsEmpty() || Subjects > MAX_int32 / Expected.Num()
        || !UMythicAffixApplicationComponent::SelectActionRolls(Snapshot.Candidates, {}, {}, {}, Winners)
        || Winners.IsEmpty() || Subjects > MAX_int32 / Winners.Num()) return false;

    TArray<FGameplayAttribute> Attributes;
    TArray<FMassAbilityParameter> Parameters;
    TArray<FMassAbilityModifier> Modifiers;
    TArray<FMassAbilitySourceView> Sources;
    Modifiers.Reserve(Winners.Num());
    const auto Start = FPlatformTime::Seconds();
    TArray<FGuid> Ordered = Winners.Array();
    Ordered.Sort();
    for (const auto &Pair : Snapshot.Candidates) {
        const auto &Roll = Pair.Value;
        if (Roll.SourceItem.IsValid()) return false;
        const int32 Slot = Attributes.AddUnique(Roll.TargetAttribute);
        if (Slot == Parameters.Num()) Parameters.Add({Roll.TargetStatTag, Snapshot.NonEquipmentBases.FindChecked(Roll.TargetAttribute)});
    }
    if (Parameters.Num() != Expected.Num()) return false;
    for (const auto &Id : Ordered) {
        const auto &Roll = Snapshot.Candidates.FindChecked(Id);
        auto &Rule = Modifiers.AddDefaulted_GetRef();
        Rule.Parameter = Roll.TargetStatTag;
        Rule.Magnitude = Roll.Magnitude;
        Rule.Operation = static_cast<EMassAbilityOperation>(Roll.ModifierOp.GetValue());
        Sources.Add({Id, Roll.TargetStatTag.GetTagName(), MakeArrayView(&Rule, 1)});
    }
    Algo::Reverse(Sources);
    FMassAbilityProgram Program;
    FText Error;
    if (!Program.CompileViews(Parameters, Sources, Error)) {
        if (Report) Report->AddError(Error.ToString());
        return false;
    }
    const auto &Plan = Program.GetPlan();
    const auto CompileMs = (FPlatformTime::Seconds() - Start) * 1000.;
    const int32 Width = Parameters.Num();
    const int32 InputsPerSubject = Sources.Num();
    FModifierWorkspace Scratch;
    FMassAbilityWorkspace Work;
    Scratch.Reserve(Width);
    Work.Reserve(Width, InputsPerSubject);
    const auto ScratchBytes = Work.GetAllocatedSize() + Scratch.GetAllocatedSize();
    TArray<FModifierInput> Inputs;
    TArray<FModifierValue> Values;
    Inputs.SetNum(Subjects * InputsPerSubject);
    Values.SetNum(Subjects * Width);
    const auto Rows = [&](int32 Subject) -> FMassAbilityRows {
        return {MakeArrayView(Values).Slice(Subject * Width, Width),
            MakeArrayView(Inputs).Slice(Subject * InputsPerSubject, InputsPerSubject)};
    };
    const FGameplayTagRequirements Unconditional;
    TArray<FAggregator> Aggregators;
    Aggregators.SetNum(Values.Num());
    for (int32 Subject = 0; Subject < Subjects; ++Subject) {
        if (!Program.Initialize(Rows(Subject), {}, Work)) return false;
        auto Native = MakeArrayView(Aggregators).Slice(Subject * Width, Width);
        for (int32 I = 0; I < Width; ++I) Native[I].SetBaseValue(Parameters[I].Base, false);
        for (const auto &Id : Ordered) {
            const auto &Roll = Snapshot.Candidates.FindChecked(Id);
            Native[Attributes.IndexOfByKey(Roll.TargetAttribute)].AddAggregatorMod(Roll.Magnitude, Roll.ModifierOp, EGameplayModEvaluationChannel::Channel0,
                &Unconditional, &Unconditional, false);
        }
    }

    MythicAbilityStudy::FTimings Samples[Methods];
    const FMassAbilityContext Conditions;
    const auto Run = [&](int32 Method) {
        if (Method == Gas) {
            for (int32 I = 0; I < Values.Num(); ++I) Values[I].Current = Aggregators[I].Evaluate(FAggregatorEvaluateParameters{});
            return true;
        }
        for (int32 Subject = 0; Subject < Subjects; ++Subject) {
            const auto Instance = Rows(Subject);
            if (Method == Profile) {
                if (!Program.Initialize(Instance, Conditions, Work)) return false;
            } else if (!Plan.Evaluate(Instance.Values, Instance.Inputs, Scratch)) return false;
        }
        return true;
    };
    for (int32 Trial = 0; Trial < Repeats; ++Trial) {
        for (int32 Offset = 0; Offset < Methods; ++Offset) {
            const int32 Method = (Trial % Methods + Offset) % Methods;
            for (auto &Row : Values) Row.Current = std::numeric_limits<float>::quiet_NaN();
            if (!Samples[Method].Sample([&] { return Run(Method); })) return false;
            for (int32 I = 0; I < Values.Num(); ++I) {
                if (Values[I].Current != Expected.FindChecked(Attributes[I % Width])) return false;
            }
        }
    }
    if (Report) {
        Samples[Gas].Report(*Report, TEXT("EquipmentNative"), Subjects);
        Samples[Compiled].Report(*Report, TEXT("EquipmentCompiled"), Subjects);
        Samples[Profile].Report(*Report, TEXT("EquipmentProfile"), Subjects);
        Report->AddInfo(FString::Printf(TEXT("EquipmentStudy compile_ms=%.5f rules=%d stats=%d plan_bytes=%llu scratch_bytes=%llu input_value_bytes=%llu aggregator_inline_bytes=%llu"),
            CompileMs, InputsPerSubject, Width, Plan.GetAllocatedSize(), ScratchBytes, Values.GetAllocatedSize() + Inputs.GetAllocatedSize(),
            Aggregators.GetAllocatedSize()));
    }
    return Work.GetAllocatedSize() + Scratch.GetAllocatedSize() == ScratchBytes;
}

bool Stow(UMythicInventoryComponent &Inventory, UMythicItemInstance &Item) {
    const int32 Pack = FindSlot(Inventory, Item, EMythicInventorySlotDomain::Carried);
    return Pack != INDEX_NONE && Inventory.TryTransferToSlot(&Item, Pack);
}

int32 Listeners(UAbilitySystemComponent &ASC, const UTalentFragment *Source = nullptr) {
    int32 Count = 0;
    for (const auto &Spec : ASC.GetActivatableAbilities()) {
        if ((!Source || Spec.SourceObject.Get() == Source) && Spec.IsActive() && Spec.Ability->IsA<UMythicGA_Triggered>()) ++Count;
    }
    return Count;
}

void ExerciseTransfer(FAutomationTestBase &Test, UGameInstance &Game) {
    auto *World = Game.GetWorld();
    if (!Test.TestTrue(TEXT("Authority game mode"), World && World->SetGameMode(FURL()))) return;
    if (!World->AreActorsInitialized()) World->InitializeActorsForPlay(FURL());
    auto *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto *Controller = World->SpawnActor<AMythicPlayerController>(World->GetAuthGameMode()->PlayerControllerClass);
    if (!Test.TestTrue(TEXT("Authority and resident systems"), Controller && Living && Living->IsSystemActive())) return;
    auto *Player = Controller->GetPlayerState<AMythicPlayerState>();
    if (!Player) {
        Player = World->SpawnActor<AMythicPlayerState>();
        if (!Test.TestNotNull(TEXT("Player state"), Player)) return;
        Controller->PlayerState = Player;
        Player->SetOwner(Controller);
    }
    InitializeAbilityTestPlayer(Player, false);
    auto *PlayerAffixes = Player->GetAffixApplicationComponent();
    auto *Inventory = Player->GetEquipmentInventory();
    if (!Test.TestTrue(TEXT("Player equipment"), PlayerAffixes && Inventory && Inventory->InventoryProfile)) return;
    if (!PlayerAffixes->UActorComponent::IsRegistered()) PlayerAffixes->RegisterComponent();
    Inventory->InitializeSlots();

    auto *Gear = CreateGift(Game, *Controller, RollSeed);
    FGuard Guard;
    auto *Other = Guard.Admit(*Living, FVector::ZeroVector);
    if (!Test.TestNotNull(TEXT("Resident equipment"), Other)) return;
    auto *NpcAffixes = Guard.Actor->FindComponentByClass<UMythicAffixApplicationComponent>();
    if (!Test.TestTrue(TEXT("Rolled gear with a socketed gem and prior wear"), Gear && NpcAffixes)) return;
    const auto Id = Gear->GetItemInstanceGuid();
    const auto ItemRoll = Gear->GetFragment<UAffixesFragment>()->GetAffixSnapshots().Items[0].Affix.RollGuid;
    const auto GemRoll = Gear->GetFragment<USocketsFragment>()->GetSocketState(0)->SocketedAffixSnapshots[0].RollGuid;
    const auto ContainsBoth = [&](const FMythicActionAffixSnapshot &Snapshot) {
        const auto *Item = Snapshot.Candidates.Find(ItemRoll);
        const auto *Gem = Snapshot.Candidates.Find(GemRoll);
        return Item && Gem && Item->SourceItemGuid == Id && Gem->SourceItemGuid == Id;
    };
    const int32 From = FindSlot(*Inventory, *Gear, EMythicInventorySlotDomain::Equipment);
    const int32 To = FindSlot(*Other, *Gear, EMythicInventorySlotDomain::Equipment);
    if (!Test.TestTrue(TEXT("Both profiles accept the same gear"), From != INDEX_NONE && To != INDEX_NONE)) return;
    if (auto *Worn = Other->GetItem(To)) {
        if (!Test.TestTrue(TEXT("Stow the resident's previous item"), Stow(*Other, *Worn))) return;
    }
    FMythicActionAffixSnapshot First, Second, Removed;
    TMap<FGameplayAttribute, float> Initial, AfterTransfer, Replay;
    if (!Test.TestTrue(TEXT("Player equips both rolls through inventory"),
        Inventory->TryTransferToSlot(Gear, From) && PlayerAffixes->CaptureActionAffixState(First) && ContainsBoth(First))) return;
    if (!Test.TestTrue(TEXT("Player agrees with native aggregation"), Compare(First, Initial))) return;
    const auto *Talents = Gear->GetFragment<UTalentFragment>();
    if (!Test.TestNotNull(TEXT("Rolled talent source"), Talents)) return;
    auto &PlayerASC = *Player->GetMythicAbilitySystemComponent();
    const int32 Active = Listeners(PlayerASC, Talents);
    if (!Test.TestTrue(TEXT("The worn item grants passive listeners"), Active > 0)) return;
    UMythicItemInstance *Transfer[] = {Gear};
    if (!Test.TestTrue(TEXT("Transfer the physical item to the resident's pack"),
        Other->TryInsertItemsIntoEmptyCarriedSlots(Transfer, true) && Gear->GetInventoryComponent() == Other)) return;
    auto &ResidentASC = Guard.Actor->Abilities();
    const int32 OtherListeners = Listeners(ResidentASC);
    if (!Test.TestTrue(TEXT("Resident equips the transferred gear"), Other->TryTransferToSlot(Gear, To))) return;
    Test.TestEqual(TEXT("The player loses the item's listeners"), Listeners(PlayerASC, Talents), 0);
    if (!Test.TestEqual(TEXT("The resident gains the same listeners"), Listeners(ResidentASC, Talents), Active)) return;
    if (!Test.TestTrue(TEXT("Resident captures both original rolls"),
        NpcAffixes->CaptureActionAffixState(Second) && ContainsBoth(Second))) return;
    Test.TestTrue(TEXT("New actions drop both of the previous owner's rolls"),
        PlayerAffixes->CaptureActionAffixState(Removed) && !Removed.Candidates.Contains(ItemRoll) && !Removed.Candidates.Contains(GemRoll));
    Test.TestTrue(TEXT("The first action retains its own bases and rolls"),
        Compare(First, Replay, &Test) && Replay.OrderIndependentCompareEqual(Initial));
    if (!Test.TestTrue(TEXT("Resident agrees with native aggregation"), Compare(Second, AfterTransfer))) return;
    const bool bPinned = !MythicTestIdentity::ReleaseEffectHost(*Living, Guard.Entity);
    if (!Test.TestTrue(TEXT("Stock listeners retain the host until the gear is stowed"), bPinned)) return;
    Test.TestEqual(TEXT("A retirement attempt preserves all listeners"), Listeners(ResidentASC), Active + OtherListeners);
    if (!Test.TestTrue(TEXT("Stow the transferred gear"), Stow(*Other, *Gear))) return;
    Test.TestEqual(TEXT("The resident loses the item's listeners"), Listeners(ResidentASC, Talents), 0);
    Test.TestEqual(TEXT("Unrelated talents keep listening"), Listeners(ResidentASC), OtherListeners);
    for (int32 I = 0; I < Other->GetNumSlots(); ++I) {
        auto *Item = Other->GetItem(I);
        const auto *Source = Item ? Item->GetFragment<UTalentFragment>() : nullptr;
        if (!Source || !Listeners(ResidentASC, Source)) continue;
        if (!Test.TestFalse(TEXT("Independent listeners still retain the host"), MythicTestIdentity::ReleaseEffectHost(*Living, Guard.Entity))
            || !Test.TestTrue(TEXT("Stow another source of passive grants"), Stow(*Other, *Item))) return;
    }
    if (!Test.TestTrue(TEXT("Release the resident host after the passive grants end"),
        MythicTestIdentity::ReleaseEffectHost(*Living, Guard.Entity))) return;
    Test.TestTrue(TEXT("No host is needed to finish the second action"),
        Compare(Second, Replay) && Replay.OrderIndependentCompareEqual(AfterTransfer));
    Test.AddInfo(FString::Printf(TEXT("EquipmentStudy seed=%llu player=%d resident=%d values=%d/%d listeners=%d independent=%d pinned=%d"),
        RollSeed, First.Candidates.Num(), Second.Candidates.Num(), Initial.Num(), AfterTransfer.Num(), Active, OtherListeners, bPinned));
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicEquipmentStudy, "Mythic.GAS.MassExperiment.EquipmentTransfer",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicEquipmentStudy::RunTest(const FString &) {
    ADD_LATENT_AUTOMATION_COMMAND(MythicNpcPossessionTests::FWaitForCatalog(*this, MythicEquipmentStudy::ExerciseTransfer));
    return true;
}

#endif
