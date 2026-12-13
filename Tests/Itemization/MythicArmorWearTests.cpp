#include "Misc/AutomationTest.h"
#include "Tests/Itemization/MythicTestItemCatalog.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "GameFramework/GameModeBase.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Life.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTags_GAS.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "Itemization/Affixes/MythicAffixApplicationComponent.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "Itemization/Inventory/Fragments/Passive/AffixesFragment.h"
#include "Itemization/Inventory/Fragments/Passive/DurabilityFragment.h"
#include "Itemization/Inventory/Fragments/Passive/MythicGemFragment.h"
#include "Itemization/Inventory/Fragments/Passive/SocketsFragment.h"
#include "Itemization/Inventory/Fragments/Passive/TalentFragment.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Itemization/ItemizationSubsystem.h"
#include "Itemization/MythicTags_Inventory.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Player/MythicPlayerController.h"
#include "Settings/MythicCombatSettings.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "Subsystem/SaveSystem/Character/SavedInventory.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UObject/StrongObjectPtr.h"

namespace {
template <typename T>
T *FindWearTestFragment(const UMythicItemInstance &Item) {
    for (UItemFragment *Fragment : Item.GetFragmentsView()) {
        if (auto *Match = Cast<T>(Fragment)) return Match;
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
            for (const auto *Inventory : Player.GetInventorySnapshot()) {
                for (const auto &Slot : Inventory->GetAllSlots()) {
                    const auto *Item = Slot.SlottedItemInstance.Get();
                    if (Slot.AppliesEquipmentEffects() && Item && !Item->GetFragment<UAttackFragment>()) {
                        if (auto *Piece = FindWearTestFragment<UDurabilityFragment>(*Item)) Piece->ServerApplyWear(Wear);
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

void CheckWornTalents(FAutomationTestBase &Test, UAbilitySystemComponent &ASC,
                      TConstArrayView<UDurabilityFragment *> Gear, bool bGranted) {
    int32 Rolled = 0;
    for (auto *Piece : Gear) {
        const auto *Source = Piece->GetOwningItemInstance()->GetFragment<UTalentFragment>();
        if (!Source) continue;
        const auto &Talents = Source->TalentRuntimeReplicatedData.RolledTalents;
        Rolled += Talents.Num();
        int32 Grants = 0;
        for (const auto &Spec : ASC.GetActivatableAbilities()) {
            if (Spec.SourceObject.Get() == Source) ++Grants;
        }
        Test.TestEqual(TEXT("GAS grants match each current item's rolled talents"), Grants, bGranted ? Talents.Num() : 0);
        for (const auto &Talent : Talents) {
            Test.TestEqual(TEXT("talent's grant handle follows its host"), Talent.AbilitySpec.Handle.IsValid(), bGranted);
        }
    }
    Test.TestTrue(TEXT("profile exercises real rolled talents"), Rolled > 0);
}

void CheckBrokenSockets(FAutomationTestBase &Test, UGameInstance &Game,
                        TConstArrayView<UDurabilityFragment *> Gear, UMythicAffixApplicationComponent &Application) {
    for (auto *Piece : Gear) {
        auto *Item = Piece->GetOwningItemInstance();
        auto *Sockets = FindWearTestFragment<USocketsFragment>(*Item);
        if (!Sockets) continue;
        if (!Sockets->GetSocketCount() && !Sockets->ServerAddSocket()) continue;
        for (auto *Definition : Game.GetSubsystem<UItemizationSubsystem>()->GetItemDefinitions()) {
            const auto *Template = UItemDefinition::GetFragment<UMythicGemFragment>(Definition);
            if (!Template || !FMythicSocketMath::IsGemCompatible(Template->GetGemType(), Sockets->GetSocketColor(0))) continue;
            FMythicCreateItemRequest Request;
            Request.OwningActor = Item->GetInventoryOwner();
            Request.ItemDefinition = Definition;
            const auto Result = Game.GetSubsystem<UMythicItemFactorySubsystem>()->CreateItemReady(Request);
            if (!Test.TestTrue(TEXT("factory materializes a compatible shipped gem"), Result.IsSuccess())) return;
            const auto *Gem = Result.Item->GetFragment<UMythicGemFragment>();
            if (!Test.TestNotNull(TEXT("factory gem has a grant source"), Gem)) return;
            TArray<FRolledAffix> Grants;
            Gem->GetGrantedAffixSnapshots(Grants);
            auto Insert = [&] {
                return Sockets->ServerSocketGem(0, Gem->GetGemType(), Result.Item->GetItemInstanceGuid(), Grants);
            };
            if (!Test.TestTrue(TEXT("set a gem while its host is broken"), Insert())) return;
            const auto *Socket = Sockets->GetSocketState(0);
            if (!Test.TestTrue(TEXT("gem keeps a host-local roll"), Socket && !Socket->SocketedAffixSnapshots.IsEmpty())) return;
            const auto Roll = Socket->SocketedAffixSnapshots[0].RollGuid;
            Test.TestFalse(TEXT("setting a gem cannot wake broken equipment"), Application.IsRegistered(Roll));
            Test.TestTrue(TEXT("removing a silent gem needs no live stat source"), Sockets->ServerUnsocketGem(0) == Gem->GetGemType());
            if (!Test.TestTrue(TEXT("same gem can be reset before repair"), Insert())) return;
            Piece->ServerRepairFull();
            Test.TestTrue(TEXT("repair admits the actual socket roll"), Application.IsRegistered(Roll));
            Test.TestTrue(TEXT("remove an active gem"), Sockets->ServerUnsocketGem(0) == Gem->GetGemType());
            Test.TestFalse(TEXT("unsocket removes the active source"), Application.IsRegistered(Roll));
            return;
        }
    }
    Test.AddError(TEXT("shipped armour must admit a compatible gem"));
}

void CheckPeriodicWear(FAutomationTestBase &Test, AMythicPlayerState &Player, TConstArrayView<UDurabilityFragment *> Gear) {
    auto *World = Player.GetWorld();
    auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    auto *ASC = Player.GetMythicAbilitySystemComponent();
    auto *Life = UMythicLifeComponent::FindHealthComponent(ASC->GetAvatarActor());
    auto *Registry = World->GetGameInstance()->GetSubsystem<UMythicStatusRegistry>();
    const auto *Poison = Registry ? Registry->FindStatusByBuildupAttribute(UMythicAttributeSet_Defense::GetPoisonBuildupAttribute()) : nullptr;
    if (!Test.TestTrue(TEXT("resident poison, Clock and the equipped player are ready"),
            Poison && Poison->EffectToApply && Clock && Life && !Gear.IsEmpty())) return;
    TArray<int32> Before;
    for (const auto *Piece : Gear) Before.Add(Piece->GetCurrentDurability());
    const int32 Strikes = Life->GetStrikeCount();
    const auto *Vitals = ASC->GetSet<UMythicAttributeSet_Life>();
    ASC->SetNumericAttributeBase(Vitals->GetHealthAttribute(), Vitals->GetMaxHealth());
    Clock->SetPaused(true);
    if (!Test.TestTrue(TEXT("a world status applies"), Registry->ApplyStatusEffect(ASC, Poison, nullptr, nullptr))) return;

    FMythicAbilityDamageResult Hit;
    auto &Received = ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_DMG_RECEIVED);
    const auto Listener = Received.AddLambda([&Hit](const FGameplayEventData *Payload) {
        const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Payload->ContextHandle);
        if (Context) Hit = Context->ResolvedDamage;
    });
    const double Period = Poison->EffectToApply.GetDefaultObject()->Period.GetValueAtLevel(1.f);
    Clock->Restore(Clock->GetWorldTime() + Period);
    World->Tick(LEVELTICK_All, 0.f);
    ASC->GenericGameplayEventCallbacks.FindChecked(GAS_EVENT_DMG_RECEIVED).Remove(Listener);
    Test.TestTrue(TEXT("the settled tick keeps its status and cannot stagger"),
        Hit.Origin == GAS_HIT_PERIODIC && Hit.Status == Poison->StatusType && Hit.bPeriodic && !Hit.bCanStagger
        && Hit.HealthLost + Hit.ShieldAbsorbed > 0.f);
    Test.TestEqual(TEXT("the tick did not count as a strike"), Life->GetStrikeCount(), Strikes);
    for (int32 Index = 0; Index < Gear.Num(); ++Index) {
        Test.TestEqual(TEXT("the tick did not wear equipped armour"), Gear[Index]->GetCurrentDurability(), Before[Index]);
    }
}

void ExerciseArmorWear(FAutomationTestBase &Test, UGameInstance &Game, bool bPeriodic) {
    UWorld *World = Game.GetWorld();
    if (!Test.TestTrue(TEXT("shipped authority game mode loads"), World && World->SetGameMode(FURL()))) return;
    if (bPeriodic && !World->AreActorsInitialized()) World->InitializeActorsForPlay(FURL());
    auto *Controller = World->SpawnActor<AMythicPlayerController>(World->GetAuthGameMode()->PlayerControllerClass);
    auto *Player = World->SpawnActor<AMythicPlayerState>();
    if (!Test.TestTrue(TEXT("authority player and controller spawn"), Player && Controller)) return;
    Controller->PlayerState = Player;
    Player->SetOwner(Controller);
    InitializeAbilityTestPlayer(Player, false);
    if (bPeriodic) {
        Controller->SetPlayer(NewObject<ULocalPlayer>(GEngine));
        auto *Avatar = World->SpawnActor<AMythicCharacter_Player>();
        if (!Test.TestNotNull(TEXT("equipped player avatar"), Avatar)) return;
        Controller->Possess(Avatar);
    }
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
    const auto* Living = UWorld::GetSubsystem<UMythicLivingWorldSubsystem>(Game.GetWorld());
    if (!Test.TestNotNull(TEXT("shipped NPC role catalog"), Living)) return;
    for (const auto& Path : Living->GetRoleCatalog().ItemAssets) {
        auto* Definition = Cast<UItemDefinition>(Path.TryLoad());
        if (!Definition) continue;
        if (Definition->ItemType.MatchesTag(ITEMIZATION_TYPE_EQUIPMENT_TOOL)
            && UItemDefinition::GetFragment<UDurabilityFragment>(Definition)
            && UItemDefinition::GetFragment<UAttackFragment>(Definition)) ToolDefinition = Definition;
    }
    for (auto *Definition : Game.GetSubsystem<UItemizationSubsystem>()->GetItemDefinitions()) {
        if (Definition->ItemType.MatchesTag(ITEMIZATION_TYPE_EQUIPMENT_GEAR)) Armor.AddUnique(Definition);
    }
    if (!Test.TestTrue(TEXT("a resident attack tool and multiple shipped armour pieces load"),
                       ToolDefinition && Armor.Num() > 1)) return;
    auto *Tool = Equip(ToolDefinition);
    if (!Tool) return;
    auto *ToolDurability = FindWearTestFragment<UDurabilityFragment>(*Tool);
    if (!Test.TestNotNull(TEXT("equipped tool keeps its durability"), ToolDurability)) return;
    Inventory->ServerApplyArmorWear();
    Test.TestEqual(TEXT("equipped attack fragments never pay incoming wear"),
                   ToolDurability->GetCurrentDurability(), ToolDurability->GetMaxDurability());

    TArray<UDurabilityFragment *> Gear;
    for (auto *Definition : Armor) {
        if (!Test.TestTrue(*FString::Printf(TEXT("%s provides wearable armour"), *Definition->GetName()),
                           UItemDefinition::GetFragment<UDurabilityFragment>(Definition)
                           && !UItemDefinition::GetFragment<UAttackFragment>(Definition))) return;
        if (const auto *Talents = UItemDefinition::GetFragment<UTalentFragment>(Definition)) {
            if (!Test.TestNotNull(TEXT("shipped gear talent pool loads"), Talents->TalentBuildData.TalentPool.LoadSynchronous())) return;
        }
        auto *Item = Equip(Definition);
        if (!Item) return;
        auto *Piece = FindWearTestFragment<UDurabilityFragment>(*Item);
        if (!Test.TestTrue(TEXT("factory issues fresh armour with room for an ordinary hit"),
                           Piece && Piece->GetCurrentDurability() == Piece->GetMaxDurability()
                           && !Piece->IsBroken() && Piece->GetMaxDurability() > Wear)) return;
        Gear.Add(Piece);
    }
    Test.AddInfo(FString::Printf(TEXT("ArmorWear authored=%d attack control=%s"), Gear.Num(), *ToolDefinition->GetName()));
    if (bPeriodic) {
        CheckPeriodicWear(Test, *Player, Gear);
        return;
    }
    const int32 SlotCount = Inventory->GetNumSlots();
    const int32 ToolSlot = Tool->GetSlot();
    Inventory->UnregisterComponent();
    Inventory->RegisterComponent();
    if (!Test.TestTrue(TEXT("component registration preserves the live loadout"),
            Inventory->GetNumSlots() == SlotCount && Inventory->GetItem(ToolSlot) == Tool)) return;

    // A controller can lose its old PlayerState before a new provider is available.
    Controller->PlayerState = nullptr;
    const bool bReset = Inventory->TryResetSlots();
    Controller->PlayerState = Player;
    if (!Test.TestTrue(TEXT("failed retirement preserves the entire profile and equipped items"),
            !bReset && Inventory->GetNumSlots() == SlotCount && Inventory->GetItem(ToolSlot) == Tool)) return;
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
        if (auto *Piece = FindWearTestFragment<UDurabilityFragment>(*Item)) {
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
    auto &ASC = *Player->GetMythicAbilitySystemComponent();
    CheckWornTalents(Test, ASC, Gear, true);
    Inventory->ServerApplyArmorWear();
    for (auto *Piece : Gear) Test.TestTrue(TEXT("one hit breaks all remaining pieces"), Piece->IsBroken());
    for (const auto &Roll : ActiveRolls) Test.TestFalse(TEXT("broken gear loses GAS contributions"), Application->IsActive(Roll));
    CheckWornTalents(Test, ASC, Gear, false);
    CheckBrokenSockets(Test, Game, Gear, *Application);
    for (auto *Piece : Gear) Piece->ServerRepairFull();
    CheckWornTalents(Test, ASC, Gear, true);
    for (const auto &Roll : ActiveRolls) Test.TestTrue(TEXT("repair restores the same rolled sources"), Application->IsActive(Roll));
    Inventory->ServerApplyArmorWear();
    for (auto *Piece : Gear) {
        Test.TestEqual(TEXT("repaired loadout pays exactly once"), Piece->GetCurrentDurability(), Piece->GetMaxDurability() - Wear);
    }
    for (auto *Piece : Gear) {
        auto *Item = Piece->GetOwningItemInstance();
        if (!Test.TestTrue(TEXT("release through the equipment transaction"), Inventory->ReleaseFromSlot(Item->GetSlot()) == Item)) return;
    }
    CheckWornTalents(Test, ASC, Gear, false);
    Inventory->ServerApplyArmorWear();
    for (auto *Piece : Gear) {
        Test.TestEqual(TEXT("released gear no longer wears"), Piece->GetCurrentDurability(), Piece->GetMaxDurability() - Wear);
    }
    if (!Test.TestTrue(TEXT("a live retirement reconciles the last equipped tool"), Inventory->TryResetSlots())) return;
    Test.TestEqual(TEXT("retirement removes the whole profile"), Inventory->GetNumSlots(), 0);
    Inventory->InitializeSlots();
    Test.TestEqual(TEXT("rebuilding the profile restores each slot once"), Inventory->GetNumSlots(), SlotCount);
    Test.TestNotNull(TEXT("real equipment can remain equipped when the world shuts down"), Equip(ToolDefinition));
}

class FWaitForArmorWearData final : public IAutomationLatentCommand {
    FAutomationTestBase &Test;
    TStrongObjectPtr<UGameInstance> Game;
    const bool bPeriodic;
    FMythicTestItemCatalog Catalog;
public:
    explicit FWaitForArmorWearData(FAutomationTestBase &InTest, bool bInPeriodic = false)
        : Test(InTest), Game(NewObject<UGameInstance>(GEngine)), bPeriodic(bInPeriodic) {
        Game->InitializeStandalone();
    }
    virtual bool Update() override {
        if (!Catalog.RunWhenReady(Test, *Game, [&] { ExerciseArmorWear(Test, *Game, bPeriodic); })) return false;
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPeriodicWearTest, "Mythic.Combat.Origins.PeriodicDoesNotWear",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMythicPeriodicWearTest::RunTest(const FString &) {
    ADD_LATENT_AUTOMATION_COMMAND(FWaitForArmorWearData(*this, true));
    return true;
}
#endif
