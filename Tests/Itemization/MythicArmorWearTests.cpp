#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "GameFramework/GameModeBase.h"
#include "Itemization/Affixes/MythicAffixApplicationComponent.h"
#include "Itemization/Affixes/MythicItemizationDataRegistrySubsystem.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "Itemization/Inventory/Fragments/Passive/AffixesFragment.h"
#include "Itemization/Inventory/Fragments/Passive/DurabilityFragment.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Itemization/MythicTags_Inventory.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Player/MythicPlayerController.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicDeveloperSettings.h"
#include "Subsystem/SaveSystem/Character/SavedInventory.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UObject/StrongObjectPtr.h"

namespace {
UDurabilityFragment *FindDurability(const UMythicItemInstance &Item) {
    for (UItemFragment *Fragment : Item.GetFragmentsView()) {
        if (auto *Durability = Cast<UDurabilityFragment>(Fragment)) return Durability;
    }
    return nullptr;
}

void MeasureArmorWear(FAutomationTestBase &Test, AMythicPlayerState &Player,
                      TConstArrayView<UDurabilityFragment *> Gear, int32 Wear) {
    int32 Batches = 0;
    if (!FParse::Value(FCommandLine::Get(), TEXT("MythicArmorWearBatches="), Batches) || Batches <= 0) return;

    // Stop before the first callout so the timing covers steady hits. Both paths pay the same mutation cost.
    int32 Hits = MAX_int32;
    for (const auto *Piece : Gear) {
        const int32 Low = FMath::CeilToInt(Piece->GetMaxDurability() * Piece->DurabilityConfig.LowDurabilityWarnFraction);
        Hits = FMath::Min(Hits, (Piece->GetMaxDurability() - Low - 1) / Wear);
    }
    if (!Test.TestTrue(TEXT("configuration permits a steady hit before a threshold"), Hits > 0)) return;

    TArray<double> Scan, Indexed;
    Scan.Reserve(Batches);
    Indexed.Reserve(Batches);
    auto Measure = [&](TArray<double> &Samples, auto Apply) {
        const double Start = FPlatformTime::Seconds();
        for (int32 Hit = 0; Hit < Hits; ++Hit) Apply();
        Samples.Add((FPlatformTime::Seconds() - Start) * 1.e9 / Hits);
        for (auto *Piece : Gear) {
            if (Piece->GetCurrentDurability() != Piece->GetMaxDurability() - Wear * Hits) {
                Test.AddError(TEXT("measured hits must spend exactly the expected wear on every piece"));
                return false;
            }
            Piece->ServerRepairFull();
        }
        return true;
    };
    for (int32 Batch = 0; Batch < Batches; ++Batch) {
        if (!Measure(Scan, [&] {
            for (const auto *Inventory : Player.GetAllInventoryComponents()) {
                for (const auto &Slot : Inventory->GetAllSlots()) {
                    const auto *Item = Slot.SlottedItemInstance.Get();
                    if (Slot.AppliesEquipmentEffects() && Item && !Item->GetFragment<UAttackFragment>()) {
                        if (auto *Piece = FindDurability(*Item)) Piece->ServerApplyWear(Wear);
                    }
                }
            }
        })) return;
        if (!Measure(Indexed, [&] { Player.GetEquipmentInventory()->ServerApplyArmorWear(); })) return;
    }
    Scan.Sort();
    Indexed.Sort();
    const int32 Median = Batches / 2;
    const int32 Tail = FMath::FloorToInt((Batches - 1) * 0.95);
    Test.AddInfo(FString::Printf(TEXT("ArmorWear slots=%d eligible=%d batches=%d hits/batch=%d ns/hit ")
        TEXT("scan p50=%.1f p95=%.1f indexed p50=%.1f p95=%.1f"),
        Player.GetEquipmentInventory()->GetNumSlots(), Gear.Num(), Batches, Hits,
        Scan[Median], Scan[Tail], Indexed[Median], Indexed[Tail]));
}

void ExerciseArmorWear(FAutomationTestBase &Test, UGameInstance &Game) {
    UWorld *World = Game.GetWorld();
    if (!Test.TestTrue(TEXT("shipped authority game mode loads"), World && World->SetGameMode(FURL()))) return;
    auto *Controller = World->SpawnActor<AMythicPlayerController>(World->GetAuthGameMode()->PlayerControllerClass);
    auto *Player = World->SpawnActor<AMythicPlayerState>();
    if (!Test.TestTrue(TEXT("authority player and controller spawn"), Player && Controller)) return;
    Controller->PlayerState = Player;
    Player->SetOwner(Controller);
    InitializeAbilityTestPlayer(Player, false);
    auto *Application = Player->GetAffixApplicationComponent();
    if (!Test.TestNotNull(TEXT("player has GAS equipment application"), Application)) return;
    if (!Application->UActorComponent::IsRegistered()) Application->RegisterComponent();
    auto *Inventory = Player->GetEquipmentInventory();
    if (!Test.TestTrue(TEXT("ASC owner resolves the controller's shipped equipment profile"),
                       Inventory && Inventory == Controller->GetInventoryComponent() && Inventory->InventoryProfile)) return;
    Inventory->InitializeSlots();
    const int32 Wear = GetDefault<UMythicCombatSettings>()->ArmorWearPerHit;
    if (!Test.TestTrue(TEXT("combat config enables hit wear"), Wear > 0)) return;

    auto *Factory = Game.GetSubsystem<UMythicItemFactorySubsystem>();
    if (!Test.TestNotNull(TEXT("production item factory"), Factory)) return;
    auto Equip = [&](UItemDefinition *Definition) -> UMythicItemInstance * {
        FMythicCreateItemRequest Request;
        Request.ItemDefinition = Definition;
        Request.OwningActor = Controller;
        const auto Result = Factory->CreateItemReady(Request);
        if (!Result.IsSuccess()) {
            Test.AddError(FString::Printf(TEXT("factory rejected %s (%s)"), *Definition->GetName(), *Result.DiagnosticCode.ToString()));
            return nullptr;
        }
        for (int32 Slot = 0; Slot < Inventory->GetNumSlots(); ++Slot) {
            const auto &Entry = Inventory->GetAllSlots()[Slot];
            if (Entry.AppliesEquipmentEffects() && !Entry.SlottedItemInstance &&
                Inventory->CanSlotAcceptItem(Slot, Result.Item) && Inventory->SetItemInSlot(Slot, Result.Item)) {
                return Result.Item.Get();
            }
        }
        Test.AddError(FString::Printf(TEXT("could not equip %s"), *Definition->GetName()));
        return nullptr;
    };

    UItemDefinition *ToolDefinition = nullptr;
    TArray<UItemDefinition *> Armor;
    for (const auto &Row : GetDefault<UMythicDeveloperSettings>()->ResidentPossessions) {
        auto *Definition = Row.Item.LoadSynchronous();
        if (!Definition) continue;
        if (Definition->ItemType.MatchesTag(ITEMIZATION_TYPE_EQUIPMENT_TOOL)
            && UItemDefinition::GetFragment<UDurabilityFragment>(Definition)
            && UItemDefinition::GetFragment<UAttackFragment>(Definition)) ToolDefinition = Definition;
        if (Definition->ItemType.MatchesTag(ITEMIZATION_TYPE_EQUIPMENT_GEAR)) Armor.AddUnique(Definition);
    }
    if (!Test.TestTrue(TEXT("resident loadouts provide a durable attack tool and multiple gear pieces"),
                       ToolDefinition && Armor.Num() > 1)) return;
    auto *Tool = Equip(ToolDefinition);
    if (!Tool) return;
    auto *ToolDurability = FindDurability(*Tool);
    if (!Test.TestNotNull(TEXT("equipped tool keeps its durability"), ToolDurability)) return;
    Inventory->ServerApplyArmorWear();
    Test.TestEqual(TEXT("equipped attack fragments never pay incoming wear"),
                   ToolDurability->GetCurrentDurability(), ToolDurability->GetMaxDurability());

    TArray<UDurabilityFragment *> Gear;
    for (auto *Definition : Armor) {
        if (!Test.TestTrue(*FString::Printf(TEXT("%s provides wearable armour"), *Definition->GetName()),
                           UItemDefinition::GetFragment<UDurabilityFragment>(Definition)
                           && !UItemDefinition::GetFragment<UAttackFragment>(Definition))) return;
        auto *Item = Equip(Definition);
        if (!Item) return;
        auto *Piece = FindDurability(*Item);
        if (!Test.TestTrue(TEXT("factory issues fresh armour with room for an ordinary hit"),
                           Piece && Piece->GetCurrentDurability() == Piece->GetMaxDurability()
                           && !Piece->IsBroken() && Piece->GetMaxDurability() > Wear)) return;
        Gear.Add(Piece);
    }
    Test.AddInfo(FString::Printf(TEXT("ArmorWear authored=%d attack control=%s"), Gear.Num(), *ToolDefinition->GetName()));
    MeasureArmorWear(Test, *Player, Gear, Wear);

    auto *First = Gear[0]->GetOwningItemInstance();
    const int32 Worn = First->GetSlot();
    int32 Carried = INDEX_NONE;
    for (int32 Slot = 0; Slot < Inventory->GetNumSlots(); ++Slot) {
        if (!Inventory->GetAllSlots()[Slot].IsGearSlot() && Inventory->CanSlotAcceptItem(Slot, First)) {
            Carried = Slot;
            break;
        }
    }
    if (!Test.TestTrue(TEXT("move worn gear to a carried slot"), Inventory->TryTransferToSlot(First, Carried))) return;
    Test.TestFalse(TEXT("occupied target rejects transfer"), Inventory->TryTransferToSlot(First, Tool->GetSlot()));
    Inventory->ServerApplyArmorWear();
    for (auto *Piece : Gear) {
        Test.TestEqual(TEXT("only remaining equipped items wear"), Piece->GetCurrentDurability(),
            Piece->GetMaxDurability() - (Piece == Gear[0] ? 0 : Wear));
        Piece->ServerRepairFull();
    }
    if (!Test.TestTrue(TEXT("re-equip previously carried piece"), Inventory->TryTransferToSlot(First, Worn))) return;
    Inventory->ServerApplyArmorWear();
    FMythicInventoryRestoreContext Context;
    Context.SaveGameGuid = FGuid::NewGuid();
    Context.StableContainerId = GetNameSafe(Inventory);
    FSerializedInventoryData Saved;
    if (!Test.TestTrue(TEXT("save actual loadout"), FSerializedInventoryData::Serialize(Inventory, Saved, Context))) return;
    if (!Test.TestTrue(TEXT("restore through slot transactions"), FSerializedInventoryData::Deserialize(Inventory, Saved, Context))) return;

    TArray<FGuid> ActiveRolls;
    Gear.Reset();
    for (const auto &Slot : Inventory->GetAllSlots()) {
        auto *Item = Slot.SlottedItemInstance.Get();
        if (!Slot.AppliesEquipmentEffects() || !Item || Item->GetFragment<UAttackFragment>()) continue;
        if (auto *Piece = FindDurability(*Item)) {
            Gear.Add(Piece);
            Test.TestEqual(TEXT("save retains exact wear between notifications"), Piece->GetCurrentDurability(),
                           Piece->GetMaxDurability() - Wear);
            if (const auto *Affixes = Item->GetFragment<UAffixesFragment>()) {
                for (const auto &Row : Affixes->GetAffixSnapshots().Items) {
                    if (Application->IsActive(Row.Affix.RollGuid)) ActiveRolls.Add(Row.Affix.RollGuid);
                }
            }
            Piece->ServerApplyWear(Piece->GetCurrentDurability() - Wear);
        }
    }
    if (!Test.TestEqual(TEXT("every worn gear piece restored"), Gear.Num(), Armor.Num())) return;
    Test.TestFalse(TEXT("the shipped armour rolls have active GAS contributions"), ActiveRolls.IsEmpty());
    Inventory->ServerApplyArmorWear();
    for (auto *Piece : Gear) Test.TestTrue(TEXT("one hit breaks all remaining pieces"), Piece->IsBroken());
    for (const auto &Roll : ActiveRolls) Test.TestFalse(TEXT("broken gear loses GAS contributions"), Application->IsActive(Roll));
    for (auto *Piece : Gear) Piece->ServerRepairFull();
    for (const auto &Roll : ActiveRolls) Test.TestTrue(TEXT("repair restores the same rolled sources"), Application->IsActive(Roll));
    Inventory->ServerApplyArmorWear();
    for (auto *Piece : Gear) {
        Test.TestEqual(TEXT("repaired loadout pays exactly once"), Piece->GetCurrentDurability(), Piece->GetMaxDurability() - Wear);
    }
    for (auto *Piece : Gear) {
        auto *Item = Piece->GetOwningItemInstance();
        if (!Test.TestTrue(TEXT("release through the equipment transaction"), Inventory->ReleaseFromSlot(Item->GetSlot()) == Item)) return;
    }
    Inventory->ServerApplyArmorWear();
    for (auto *Piece : Gear) {
        Test.TestEqual(TEXT("released gear no longer wears"), Piece->GetCurrentDurability(), Piece->GetMaxDurability() - Wear);
    }
}

class FWaitForArmorWearData final : public IAutomationLatentCommand {
    FAutomationTestBase &Test;
    TStrongObjectPtr<UGameInstance> Game;
    double Deadline = FPlatformTime::Seconds() + 20;
public:
    explicit FWaitForArmorWearData(FAutomationTestBase &InTest) : Test(InTest), Game(NewObject<UGameInstance>(GEngine)) {
        Game->InitializeStandalone();
    }
    virtual bool Update() override {
        auto *Registry = Game->GetSubsystem<UMythicItemizationDataRegistrySubsystem>();
        if (Registry && Registry->IsActiveRulesetReady()) {
            ExerciseArmorWear(Test, *Game);
        } else if (FPlatformTime::Seconds() < Deadline) {
            return false;
        } else {
            Test.AddError(TEXT("shipped itemization ruleset did not become ready"));
        }
        DestroyOwnedAbilityTestWorld(Game.Get());
        return true;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicArmorWearTest, "Mythic.Itemization.Inventory.ArmorWear",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMythicArmorWearTest::RunTest(const FString &) {
    ADD_LATENT_AUTOMATION_COMMAND(FWaitForArmorWearData(*this));
    return true;
}
#endif
