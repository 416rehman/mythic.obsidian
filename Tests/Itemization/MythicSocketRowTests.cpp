// Copyright Stellar Games. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Stats/MythicTags_Stats.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
// ItemDefinition.h, reached through the fragment headers, names USkeletalMesh without declaring it.
#include "Engine/SkeletalMesh.h"
#include "GAS/MythicCombatComponent.h"
#include "GameplayTagContainer.h"
#include "Internationalization/StringTableRegistry.h"
#include "Serialization/BufferArchive.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"

#include "Itemization/Affixes/MythicAffixDefinition.h"
#include "Itemization/Affixes/MythicItemizationDataRegistrySubsystem.h"
#include "Itemization/Affixes/MythicTags_Affixes.h"
#include "Itemization/Inventory/Fragments/Passive/MythicGemFragment.h"
#include "Itemization/Inventory/Fragments/Passive/SocketsFragment.h"
#include "GAS/Combat/MythicTriggerState.h"
#include "GAS/MythicTags_GAS.h"
#include "GAS/Executions/MythicDamageApplication.h"
#include "Settings/MythicCombatSettings.h"
#include "Itemization/Inventory/InventorySlotDefinition.h"
#include "Itemization/MythicTags_Inventory.h"
#include "Subsystem/SaveSystem/Character/SavedInventory.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Sockets/MythicSocketTypes.h"
#include "Itemization/Sockets/MythicTags_Sockets.h"
#include "Player/MythicPlayerController.h"
#include "Stats/MythicStatCategoryDefinition.h"
#include "Stats/MythicStatDefinition.h"
#include "UI/Inventory/MythicGemSelection.h"
#include "UI/Inventory/MythicItemComparisonPresentation.h"

namespace {

const FName SocketStringTableId(TEXT("MythicSocketRowTests"));

// Every socket verb is authority-gated on the fragment's owning actor, so none of them can be reached without a
// live owner. The player controller is what the loot manager hands an item instance in the game, and it is the
// actor the row reads bags off, so spawning one is the honest fixture rather than a stand-in.
struct FMythicSocketFixture {
    ~FMythicSocketFixture() {
        DestroyOwnedAbilityTestWorld(GameInstance);
        FStringTableRegistry::Get().UnregisterStringTable(SocketStringTableId);
    }

    UGameInstance *GameInstance = nullptr;
    AMythicPlayerController *PC = nullptr;
    UMythicAffixDefinition *AffixDefinition = nullptr;
};

bool BuildSocketFixture(FAutomationTestBase &Test, FMythicSocketFixture &Out) {
    if (!Test.TestNotNull(TEXT("engine is available"), GEngine)) {
        return false;
    }
    Out.GameInstance = NewObject<UGameInstance>(GEngine);
    Out.GameInstance->InitializeStandalone();
    UWorld *World = Out.GameInstance->GetWorld();
    if (!Test.TestNotNull(TEXT("standalone world exists"), World)) {
        return false;
    }
    Out.PC = World->SpawnActor<AMythicPlayerController>();
    if (!Test.TestNotNull(TEXT("the owning controller spawned"), Out.PC)) {
        return false;
    }

    FStringTableRegistry::Get().UnregisterStringTable(SocketStringTableId);
    FStringTableRegistry::Get().Internal_NewLocTable(
        SocketStringTableId, TEXT("MythicSocketRowTests"));
    auto AddText = [](const TCHAR *Key, const TCHAR *Source) {
        FStringTableRegistry::Get().Internal_SetLocTableEntry(SocketStringTableId, Key, Source);
        return FText::FromStringTable(SocketStringTableId, Key);
    };

    UMythicStatCategoryDefinition *Category =
        NewObject<UMythicStatCategoryDefinition>(GetTransientPackage());
    Category->DeveloperName = TEXT("Offense");
    Category->DesignerPurpose = TEXT("Socket integration fixture.");
    Category->CategoryTag = FGameplayTag::RequestGameplayTag(
        FName(TEXT("Stat.Category.Offense")), true);
    Category->DisplayName = AddText(TEXT("Offense"), TEXT("Offense"));

    UMythicStatDefinition *Stat =
        NewObject<UMythicStatDefinition>(GetTransientPackage());
    Stat->DeveloperName = TEXT("Power");
    Stat->DesignerPurpose = TEXT("Socket integration fixture.");
    Stat->StatTag = FGameplayTag::RequestGameplayTag(
        FName(TEXT("Stat.Attribute.Power")), true);
    Stat->StatTag = STAT_POWER;
    Stat->DisplayName = AddText(TEXT("PowerStat"), TEXT("Power"));
    Stat->Category.SetAsset(Category);
    Stat->bCanBeAffixTarget = true;

    Out.AffixDefinition = NewObject<UMythicAffixDefinition>(GetTransientPackage());
    Out.AffixDefinition->DeveloperName = TEXT("Power");
    Out.AffixDefinition->DesignerPurpose = TEXT("Socket integration fixture.");
    Out.AffixDefinition->AffixTag = FGameplayTag::RequestGameplayTag(
        FName(TEXT("Itemization.Affix.Power")), true);
    Out.AffixDefinition->DisplayNameTemplate = AddText(
        TEXT("PowerAffix"), TEXT("Power"));
    Out.AffixDefinition->TargetStat.SetAsset(Stat);
    Out.AffixDefinition->ModifierOp = EMassAbilityOperation::AddBase;
    Out.AffixDefinition->StackingRule = EMythicAffixStackingRule::StackAll;
    FMythicAffixTierProgressionDefinition &Progression =
        Out.AffixDefinition->TierProgressions.AddDefaulted_GetRef();
    Progression.DeveloperName = TEXT("Fallback");
    Progression.TuningContext = TEXT("Core");
    FMythicAffixTierDefinition &Tier = Progression.Tiers.AddDefaulted_GetRef();
    Tier.DeveloperName = TEXT("Rank1");
    Tier.Magnitude.Min = 1.0f;
    Tier.Magnitude.Max = 5.0f;

    UMythicItemizationDataRegistrySubsystem *Registry =
        Out.GameInstance->GetSubsystem<UMythicItemizationDataRegistrySubsystem>();
    if (!Test.TestNotNull(TEXT("the itemization registry exists"), Registry)) {
        return false;
    }
    TArray<UObject *> Assets{Category, Stat, Out.AffixDefinition};
    TArray<FText> Errors;
    const bool bPublished = Registry->PublishCoreSemanticAssetsForTests(Assets, Errors);
    for (const FText &Error : Errors) {
        Test.AddError(Error.ToString());
    }
    return Test.TestTrue(TEXT("the owner holds authority, so every refusal below is a real refusal"),
                         Out.PC->HasAuthority())
        && Test.TestTrue(TEXT("the socket fixture publishes a complete typed semantic closure"),
                         bPublished);
}

FRolledAffix MakeGemAffix(UMythicAffixDefinition *Definition,
                          const FGuid SourceGemItemGuid = FGuid::NewGuid()) {
    FRolledAffix Affix;
    Affix.RollGuid = FGuid::NewGuid();
    Affix.AffixDefinition.SetAsset(Definition);
    Affix.TierRank = 1;
    Affix.Magnitude = 3.0f;
    Affix.Provenance.RollGroup = AFFIX_ROLL_GROUP_PREFIX;
    Affix.Provenance.SourceKind = AFFIX_SOURCE_GEM;
    Affix.Provenance.SourceItemGuid = SourceGemItemGuid;
    Affix.Provenance.GeneratedItemLevel = 1;
    Affix.Provenance.AlgorithmVersion = 1;
    Affix.bIsLocked = true;
    return Affix;
}

bool SocketTestGem(USocketsFragment *Fragment, UMythicAffixDefinition *Definition,
                   const int32 SocketIndex, const FGameplayTag &GemType) {
    const FGuid SourceGemItemGuid = FGuid::NewGuid();
    const TArray<FRolledAffix> Grants{MakeGemAffix(Definition, SourceGemItemGuid)};
    return Fragment && Fragment->ServerSocketGem(
        SocketIndex, GemType, SourceGemItemGuid, Grants);
}

USocketsFragment *MakeSockets(AActor *Owner, int32 Count, const FGameplayTag &Colour,
                              UMythicItemInstance **OutItem = nullptr) {
    // Production item instances are outered to their owning actor/component, which gives nested fragments a
    // world and therefore the GameInstance-scoped typed registry. A transient-package outer makes
    // BuildSocketCandidates fail closed at ResolveRegistry even when the fixture published a valid closure.
    UMythicItemInstance *Host = NewObject<UMythicItemInstance>(Owner);
    Host->SetOwner(Owner);
    UItemDefinition *Definition = NewObject<UItemDefinition>(Owner);
    Definition->StackSizeMax = 1;
    USocketsFragment *Template = NewObject<USocketsFragment>(Definition);
    Template->RolledSocketColor = Colour;
    Definition->Fragments.Add(Template);
    Host->InitializeFixtureForTests(Definition, 1, 1);
    USocketsFragment *Frag = const_cast<USocketsFragment *>(Host->GetFragment<USocketsFragment>());
    if (!Frag) {
        return nullptr;
    }
    for (int32 i = 0; i < Count; ++i) {
        if (!Frag->ServerAddSocket()) return nullptr;
    }
    if (OutItem) *OutItem = Host;
    return Frag;
}

// AddFragment hard-checks the owner's authority, so an instance whose SetOwner did not take must never reach it.
UMythicItemInstance *MakeItem(AActor *Owner, UMythicAffixDefinition *Definition,
                              const FGameplayTag &GemType, int32 GrantCount) {
    UMythicItemInstance *Item = NewObject<UMythicItemInstance>(Owner);
    Item->SetOwner(Owner);
    Item->EnsureNewItemInstanceGuid();
    const bool bWantsFragment = GemType.IsValid() || GrantCount > 0;
    if (!Item->GetOwningActor() || !bWantsFragment) {
        return Item;
    }
    UMythicGemFragment *Template = NewObject<UMythicGemFragment>();
    Template->GemType = GemType;
    TArray<FRolledAffix> Snapshots;
    for (int32 i = 0; i < GrantCount; ++i) {
        Snapshots.Add(MakeGemAffix(Definition, Item->GetItemInstanceGuid()));
    }
    Template->GrantedAffixSnapshots.ReplaceAll(MoveTemp(Snapshots));
    Item->AddFragmentFixtureForTests(Template);
    return Item;
}

void SeedSlots(UMythicInventoryComponent *Inv, const TArray<UMythicItemInstance *> &Items) {
    TArray<FMythicInventorySlotEntry> &Slots = Inv->GetAllSlotsMutable();
    Slots.Reset();
    for (UMythicItemInstance *Item : Items) {
        FMythicInventorySlotEntry Entry;
        Entry.SlottedItemInstance = Item;
        Slots.Add(Entry);
    }
}

}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPackOrderTest, "Mythic.UI.Items.SortByTypeAndGrade",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPackOrderTest::RunTest(const FString &) {
    FMythicSocketFixture Fixture;
    if (!BuildSocketFixture(*this, Fixture)) return false;
    const auto Make = [&](FGameplayTag Family, EItemRarity Grade) {
        auto *Definition = NewObject<UItemDefinition>(Fixture.PC);
        Definition->Rarity = Grade;
        Definition->ItemType = Family;
        Definition->StackSizeMax = 1;
        auto *Item = NewObject<UMythicItemInstance>(Fixture.PC);
        Item->SetOwner(Fixture.PC);
        Item->InitializeFixtureForTests(Definition, 1, 1);
        Item->EnsureNewItemInstanceGuid();
        return Item;
    };
    auto *Early = Make(ITEMIZATION_GEM_RUBY.GetTag(), EItemRarity::Rare);
    auto *Best = Make(ITEMIZATION_GEM_RUBY.GetTag(), EItemRarity::Legendary);
    auto *Later = Make(ITEMIZATION_GEM_SAPPHIRE.GetTag(), EItemRarity::Mythic);
    TArray<UMythicItemInstance *> Items{Later, Early, Best};
    for (int32 Pass = 0; Pass < 2; ++Pass) {
        Items.Sort([](const UMythicItemInstance &A, const UMythicItemInstance &B) {
            return UMythicInventoryComponent::SortsBefore(A, B, ESortMode::ByType);
        });
        TestTrue(TEXT("Type first, descending rarity inside a type, same order on repeat"),
                 Items[0] == Best && Items[1] == Early && Items[2] == Later);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSocketCombinationTest, "Mythic.Itemization.Sockets.SameItemCombination",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicSocketCombinationTest::RunTest(const FString &) {
    FMythicSocketFixture Fixture;
    if (!BuildSocketFixture(*this, Fixture)) return false;
    auto *Effect = NewObject<UTalentDefinition>(Fixture.PC);
    Effect->Name = FText::FromString(TEXT("Firelight"));
    auto &Trigger = Effect->Triggers.AddDefaulted_GetRef();
    Trigger.TriggerEvent = GAS_EVENT_DMG_DELIVERED;
    Trigger.StatusToApply = FGameplayTag::RequestGameplayTag(TEXT("Status.Type.Burn"));
    const auto Ruby = ITEMIZATION_GEM_RUBY.GetTag();
    const auto Fire = ITEMIZATION_GEM_DRAGONFIRE.GetTag();
    for (bool bReverse : {false, true}) {
        UMythicItemInstance *Host = nullptr;
        auto *Settings = MakeSockets(Fixture.PC, 3, {}, &Host);
        if (!Settings) return false;
        auto *Definition = Host->GetItemDefinition();
        Definition->Rarity = Epic;
        auto *Template = CastChecked<USocketsFragment>(Definition->Fragments[0]);
        auto &Pair = Template->Combinations.AddDefaulted_GetRef();
        Pair.Ingredients = {Ruby, Fire};
        Pair.Effect = Effect;
        auto *Powers = NewObject<UTalentFragment>(Definition);
        Definition->Fragments.Add(Powers);
        Host->AddFragmentFixtureForTests(Powers);
        const auto *Runtime = Host->GetFragment<UTalentFragment>();
        if (!Runtime) return false;
        const auto &Active = Runtime->TalentRuntimeReplicatedData.RolledTalents;
        const auto First = bReverse ? Ruby : Fire;
        const auto Second = bReverse ? Fire : Ruby;
        const auto Fit = [&](int32 Index, FGameplayTag Stone) { return SocketTestGem(Settings, Fixture.AffixDefinition, Index, Stone); };
        if (!TestTrue(TEXT("The first stone fits"), Fit(2, First))) return false;
        auto *Other = MakeSockets(Fixture.PC, 1, {});
        TestTrue(TEXT("A second piece cannot complete this one"), SocketTestGem(Other, Fixture.AffixDefinition, 0, Second)
            && Pair.Missing(*Settings) == 1 && Active.IsEmpty());
        TestTrue(TEXT("Preview changes no state"), Pair.Missing(*Settings, Second) == 0 && Pair.Missing(*Settings, First) == 1 && Active.IsEmpty());
        if (!TestTrue(TEXT("Both orders add one sourced power to the Epic"), Fit(0, Second) && Active.Num() == 1
                && Active[0].bCombination && !Active[0].IsIntrinsic() && Active[0].TalentDef.Get() == Effect)) return false;
        FMythicSocketCombination Double;
        Double.Ingredients = {Ruby, Ruby};
        TestEqual(TEXT("Cannot count one well twice"), Double.Missing(*Settings), 1);
        auto &Live = const_cast<UTalentFragment *>(Runtime)->TalentRuntimeReplicatedData.RolledTalents[0];
        Live.Progress.Add({GAS_EVENT_DMG_DELIVERED, 3, FTimespan::Zero()});
        if (!TestTrue(TEXT("A spare Ruby does not duplicate or reset the bonus"), Fit(1, Ruby)
                && Double.Missing(*Settings) == 0 && Active.Num() == 1 && Active[0].Progress.Num() == 1)) return false;
        FSerializedItemData Archive;
        TStrongObjectPtr<UMythicItemInstance> Staged;
        if (!TestTrue(TEXT("Reload fitted gear"), Archive.Capture(*Host) && Archive.Stage(Fixture.PC, 0, Staged))) return false;
        const auto *Restored = Staged->GetFragment<UTalentFragment>();
        if (!Restored) return false;
        const auto &Saved = Restored->TalentRuntimeReplicatedData.RolledTalents;
        TestTrue(TEXT("One bonus retains progress"), Saved.Num() == 1 && Saved[0].bCombination
            && Saved[0].Progress.Num() == 1 && Saved[0].Progress[0].Count == 3);
        TArray<FMythicItemFact> Lines;
        FMythicItemFacts::AppendDetails(*Host, Staged.Get(), true, Lines,
            Fixture.GameInstance->GetSubsystem<UMythicItemizationDataRegistrySubsystem>(), true);
        TestTrue(TEXT("Both readings name the complete pair"), Lines.ContainsByPredicate([](const auto &Line) {
            return Line.Kind == EMythicItemLine::Talent && Line.IsShared()
                && !Line.InspectedGem.IsEmpty() && !Line.EquippedGem.IsEmpty();
        }));
        TestTrue(TEXT("An unrelated removal keeps the pair"), Settings->ServerUnsocketGem(1) == Ruby && Active.Num() == 1);
        TestTrue(TEXT("Removing a required stone retires only the bonus"), Settings->ServerUnsocketGem(0) == Second
            && Active.IsEmpty() && Settings->GetSocketedGemType(2) == First);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSocketOutcomesTest, "Mythic.Itemization.Sockets.ConditionalPowers",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicSocketOutcomesTest::RunTest(const FString &) {
    FMythicSocketFixture Fixture;
    if (!BuildSocketFixture(*this, Fixture)) return false;
    UMythicItemInstance *Sword = nullptr;
    auto *Settings = MakeSockets(Fixture.PC, 2, {}, &Sword);
    if (!TestNotNull(TEXT("Weapon sockets"), Settings)) return false;
    auto *Weapon = Sword->GetItemDefinition();
    Weapon->Rarity = Mythic;
    Weapon->ItemType = ITEMIZATION_TYPE_EQUIPMENT_WEAPON_SWORD;
    auto *Template = NewObject<UTalentFragment>(Weapon);
    Weapon->Fragments.Add(Template);
    Sword->AddFragmentFixtureForTests(Template);
    auto *Effects = const_cast<UTalentFragment *>(Sword->GetFragment<UTalentFragment>());
    if (!TestNotNull(TEXT("Host talent fragment"), Effects)) return false;
    FRandomStream Random(17);
    const auto MakePower = [&](const TCHAR *Label) {
        auto *Power = NewObject<UTalentDefinition>(Fixture.PC);
        Power->Name = FText::FromString(Label);
        auto &Trigger = Power->Triggers.AddDefaulted_GetRef();
        Trigger.TriggerEvent = GAS_EVENT_DMG_DELIVERED;
        Trigger.StatusToApply = FGameplayTag::RequestGameplayTag(TEXT("Status.Type.Burn"));
        return Power;
    };
    auto *First = MakePower(TEXT("Original"));
    auto *Other = MakePower(TEXT("Other native power"));
    auto *A = MakePower(TEXT("First draw"));
    auto *B = MakePower(TEXT("Second draw"));
    auto &Powers = Effects->TalentRuntimeReplicatedData.RolledTalents;
    Powers.Emplace(*First, Random);
    Powers.Emplace(*Other, Random);
    Powers[0].Progress.Add({GAS_EVENT_DMG_DELIVERED, 4, FTimespan::Zero()});
    auto *Paw = NewObject<UTalentDefinition>(Fixture.PC);
    Paw->Name = FText::FromString(TEXT("Monkey's Paw"));
    Paw->Draw.Choices = {First, Other, A, B};
    Paw->Draw.KillsPerDraw = 10;
    Paw->Draw.bDisplacesFirst = true;
    auto *Def = NewObject<UItemDefinition>(Fixture.PC);
    auto *Curio = NewObject<UMythicGemFragment>(Def);
    Def->Fragments.Add(Curio);
    Curio->GemType = ITEMIZATION_GEM_MONKEYS_PAW;
    auto &Use = Curio->Uses.AddDefaulted_GetRef();
    Use.Destination = FText::FromString(TEXT("Weapon"));
    Use.ItemType = ITEMIZATION_TYPE_EQUIPMENT_WEAPON;
    Use.Talents.Add(Paw);
    auto *Unit = NewObject<UMythicItemInstance>(Fixture.PC);
    Unit->SetOwner(Fixture.PC);
    Unit->InitializeFixtureForTests(Def, 1, 1);
    const auto *Stone = Unit->GetFragment<UMythicGemFragment>();
    const FMythicGemUse *Match = nullptr;
    if (!TestTrue(TEXT("Weapon parent accepts a sword"), Stone && Stone->FindUse(*Sword, Match) && Match == &Use)) return false;
    auto *Position = NewObject<UInventorySlotDefinition>(Fixture.PC);
    Position->WhitelistedItemTypes.AddTag(ITEMIZATION_TYPE_EQUIPMENT_GEAR_HEAD);
    Use.EquipmentSlot = Position;
    TestFalse(TEXT("Position and type must both match"), Stone->FindUse(*Sword, Match));
    TestFalse(TEXT("The drag resolver agrees"), FMythicGemSelection::GetGemType(Unit, Sword).IsValid());
    Weapon->ItemType = ITEMIZATION_TYPE_EQUIPMENT_GEAR_HEAD;
    TestFalse(TEXT("Position does not override an incompatible type"), Stone->FindUse(*Sword, Match));
    Use.ItemType = {};
    TestTrue(TEXT("Position alone accepts the matching helmet"), Stone->FindUse(*Sword, Match));
    Use.ItemType = ITEMIZATION_TYPE_EQUIPMENT_WEAPON;
    Use.EquipmentSlot = nullptr;
    Curio->Uses.AddDefaulted();
    TestTrue(TEXT("An unrestricted final rule is a fallback"), Stone->FindUse(*Sword, Match) && Match == &Curio->Uses[1]);
    Weapon->ItemType = ITEMIZATION_TYPE_EQUIPMENT_WEAPON_SWORD;
    TestTrue(TEXT("A specific match wins"), Stone->FindUse(*Sword, Match) && Match == &Curio->Uses[0]);
    TArray<FRolledAffix> Values;
    TArray<FTalentSpec> Grants;
    if (!TestTrue(TEXT("Read only the chosen payload"), Stone->ReadUse(Match, Values, Grants) && Values.IsEmpty() && Grants.Num() == 1)) return false;
    TestFalse(TEXT("No empty payload"), Settings->ServerSocketGem(0, Curio->GemType, Unit->GetItemInstanceGuid(), {}));
    if (!TestTrue(TEXT("A talent needs no placeholder stat"), Settings->ServerSocketGem(0, Curio->GemType,
            Unit->GetItemInstanceGuid(), Values, Grants)) || !TestEqual(TEXT("Add exactly one power"), Powers.Num(), 3)) return false;
    TestTrue(TEXT("Only the first native power sleeps"), Powers[0].bSuppressed && !Powers[1].bSuppressed && !Powers[2].bSuppressed);
    TestTrue(TEXT("The source is the chosen socket"), Powers[2].SourceSocketGuid == Settings->GetSocketState(0)->SocketGuid);
    TestTrue(TEXT("An independent stat fits beside it"), SocketTestGem(Settings, Fixture.AffixDefinition, 1, ITEMIZATION_GEM_RUBY));
    const auto Ruby = Settings->GetSocketState(1)->SourceGemItemGuid;
    const auto Unclaimed = [](const UTalentDefinition *) { return false; };
    FMythicTriggerState State;
    const auto Id = Sword->GetItemInstanceGuid();
    if (!TestTrue(TEXT("Bind the granted talent"), State.Bind(*Paw, Id, Powers[2], Powers))) return false;
    for (int32 I = 1; I < 10; ++I) TestFalse(TEXT("Wait for ten credits"), State.CountKill(*Paw, Unclaimed));
    TestNull(TEXT("No effect at nine"), State.Borrowed());
    TestTrue(TEXT("Draw at ten"), State.CountKill(*Paw, Unclaimed));
    const auto *Chosen = State.Borrowed();
    if (!TestTrue(TEXT("No copy of either original"), Chosen == A || Chosen == B)) return false;
    TestTrue(TEXT("The borrowed trigger is live"), State.ListensFor(GAS_EVENT_DMG_DELIVERED));
    for (int32 I = 11; I < 20; ++I) State.CountKill(*Paw, Unclaimed);
    TestTrue(TEXT("Still the same at nineteen"), State.Borrowed() == Chosen);
    if (!TestTrue(TEXT("Persist the active draw"), State.Save(Powers[2]))) return false;

    FSerializedItemData Archive;
    TStrongObjectPtr<UMythicItemInstance> Staged;
    if (!TestTrue(TEXT("Save and stage a talisman with two occupied wells"), Archive.Capture(*Sword)
            && Archive.Stage(Fixture.PC, 0, Staged))) return false;
    const auto *Reload = Staged->GetFragment<UTalentFragment>();
    if (!TestTrue(TEXT("All talents survived the item frame"), Reload && Reload->TalentRuntimeReplicatedData.RolledTalents.Num() == 3)) return false;
    const auto &Saved = Reload->TalentRuntimeReplicatedData.RolledTalents;
    FMythicTriggerState Rebound;
    TestTrue(TEXT("Resume exactly at 19/20"), Saved[0].bSuppressed && Saved[2].Meter.Kills == 19
        && Rebound.Bind(*Paw, Id, Saved[2], Saved) && Rebound.Borrowed() == Chosen);
    TestTrue(TEXT("Twenty replaces the last choice"), Rebound.CountKill(*Paw, Unclaimed)
        && Rebound.Borrowed() && Rebound.Borrowed() != Chosen);
    for (int32 I = 21; I <= 30; ++I) Rebound.CountKill(*Paw, [](const UTalentDefinition *) { return true; });
    TestNull(TEXT("An exhausted pool retires its last draw"), Rebound.Borrowed());
    auto *Loose = NewObject<UMythicGemFragment>(Def);
    Loose->RolledPowers = Grants;
    Loose->RestoreProgress(Settings->GetSocketState(1)->SocketGuid, Saved);
    TestTrue(TEXT("An adjacent stone cannot inherit the draw"), Loose->RolledPowers[0].Meter.Kills == 0);
    Loose->RestoreProgress(Settings->GetSocketState(0)->SocketGuid, Saved);
    const auto &Returned = Loose->RolledPowers[0];
    TestTrue(TEXT("Recovery keeps the draw without attaching it to the old well"),
        Returned.Meter.Kills == 19 && Returned.Meter.Borrowed.Get() == Chosen && !Returned.SourceSocketGuid.IsValid());
    TestEqual(TEXT("Release only the curio"), Settings->ServerUnsocketGem(0), Curio->GemType);
    TestTrue(TEXT("Native effects return with prior progress"), Powers.Num() == 2 && !Powers[0].bSuppressed
        && !Powers[0].Progress.IsEmpty() && Powers[0].Progress[0].Count == 4);
    TestTrue(TEXT("The other well kept its stone"), Settings->GetSocketState(1)->SourceGemItemGuid == Ruby);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicElementalStoneTest, "Mythic.Itemization.Sockets.ElementalDamage",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicElementalStoneTest::RunTest(const FString &) {
    const auto *Settings = GetDefault<UMythicCombatSettings>();
    const auto Burn = FGameplayTag::RequestGameplayTag(TEXT("Status.Type.Burn"));
    const auto Bleed = FGameplayTag::RequestGameplayTag(TEXT("Status.Type.Bleed"));
    const FGameplayTagContainer Flame(GAS_DAMAGE_ELEMENTAL);
    TestTrue(TEXT("A fire action is elemental"), Settings->DealsElementalDamage({}, Flame));
    TestFalse(TEXT("A physical hit is still physical"), Settings->DealsElementalDamage({}));
    TestTrue(TEXT("The burn it starts is elemental"), Settings->DealsElementalDamage(Burn));
    TestFalse(TEXT("Bleeding caused by a fire action is physical"), Settings->DealsElementalDamage(Bleed, Flame));
    FMythicDamageOriginRules Origin;
    const FMythicTargetDamageRules Hit{Origin};
    TestEqual(TEXT("Costs bypass the stone"), Hit.ElementalMultiplier(.25f), 1.f);
    Origin.bTargetModifiers = true;
    TestEqual(TEXT("A quarter is stopped before armor and shields"), Hit.ElementalMultiplier(.25f), .75f);
    TestEqual(TEXT("Multiple stones cannot heal the wearer"), Hit.ElementalMultiplier(1.25f), 0.f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSocketReservoirTest, "Mythic.Itemization.Sockets.WoundReservoir",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicSocketReservoirTest::RunTest(const FString &) {
    auto *Star = NewObject<UTalentDefinition>();
    auto &Rule = Star->Reservoir;
    Rule.Fraction = .25f;
    Rule.Capacity = 200.f;
    Rule.Multiplier = 10.f;
    Rule.Radius = 500.f;
    FRandomStream Seed(22);
    FTalentSpec Roll(*Star, Seed);
    const auto Host = FGuid::NewGuid();
    FMythicTriggerState State;
    if (!TestTrue(TEXT("Starpiece binds without a status rule"), State.Bind(*Star, Host, Roll))) return false;
    TestFalse(TEXT("Health costs do not charge the reservoir"), State.CanStore(GAS_HIT_SELF));
    TestFalse(TEXT("Talent damage cannot charge another burst"), State.CanStore(GAS_HIT_TALENT));
    TestTrue(TEXT("Weapon hits and burns can reach health"), State.CanStore(GAS_HIT_DIRECTWEAPON) && State.CanStore(GAS_HIT_PERIODIC));
    float Wound = 0.f;
    TestFalse(TEXT("Shields and misses add nothing"), State.Absorb(*Star, Wound) || State.IsDirty());
    Wound = 760.f;
    TestFalse(TEXT("190 is below the threshold"), State.Absorb(*Star, Wound));
    TestEqual(TEXT("Only the unabsorbed portion gets through"), Wound, 570.f);
    if (!TestTrue(TEXT("Save the charge"), State.Save(Roll) && Roll.Meter.Stored == 190.f)) return false;
    FMythicTriggerState Restored;
    if (!TestTrue(TEXT("Resume the charge"), Restored.Bind(*Star, Host, Roll))) return false;
    Wound = 100.f;
    TestTrue(TEXT("Spend once at capacity"), Restored.Absorb(*Star, Wound));
    TestEqual(TEXT("The 15 above quota also pass through"), Wound, 90.f);
    const FMythicTalentBurst Burst(*Star);
    TestEqual(TEXT("Five metres in Unreal units"), Burst.Radius, 500.f);
    TestEqual(TEXT("Release ten times the charge"), Burst.Damage, 2000.f);
    TestTrue(TEXT("Reset before applying damage"), Restored.Save(Roll) && Roll.Meter.Stored == 0.f);
    Wound = 4.f;
    TestFalse(TEXT("A new cycle begins"), Restored.Absorb(*Star, Wound));
    TestTrue(TEXT("One point in the new cycle"), Restored.Save(Roll) && Roll.Meter.Stored == 1.f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSocketCardTest, "Mythic.UI.Items.MultipleSocketCards",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicSocketCardTest::RunTest(const FString &) {
    FMythicSocketFixture Fixture;
    if (!BuildSocketFixture(*this, Fixture)) return false;
    auto *Registry = Fixture.GameInstance->GetSubsystem<UMythicItemizationDataRegistrySubsystem>();
    UMythicItemInstance *Offered = nullptr;
    UMythicItemInstance *Worn = nullptr;
    auto *Left = MakeSockets(Fixture.PC, 3, FGameplayTag(), &Offered);
    auto *Right = MakeSockets(Fixture.PC, 1, FGameplayTag(), &Worn);
    if (!TestNotNull(TEXT("Three socket item"), Left) || !TestNotNull(TEXT("One socket item"), Right)) return false;
    const auto Ruby = ITEMIZATION_GEM_RUBY.GetTag();
    const auto Sapphire = ITEMIZATION_GEM_SAPPHIRE.GetTag();
    if (!TestTrue(TEXT("Set the middle socket"), SocketTestGem(Left, Fixture.AffixDefinition, 1, Ruby))
        || !TestTrue(TEXT("Set an independent gem on the worn item"), SocketTestGem(Right, Fixture.AffixDefinition, 0, Sapphire))) {
        return false;
    }
    const FGuid Middle = Left->GetSocketState(1)->SourceGemItemGuid;
    TestTrue(TEXT("An empty socket cannot announce a neighbour's name"), FMythicItemFacts::FittingName(*Left, 0).IsEmpty());
    const FText MiddleName = FMythicItemFacts::FittingName(*Left, 1);
    TestFalse(TEXT("A filled setting has a readable name without a stored source"), MiddleName.IsEmpty());
    TestFalse(TEXT("Each item names its own fitting"), MiddleName.EqualTo(FMythicItemFacts::FittingName(*Right, 0)));
    TestNull(TEXT("Knowing the family alone never authorises recovery"), Left->GetStone(1));

    const auto Free = FMythicGemSelection::Destinations(Offered, Sapphire);
    TestTrue(TEXT("Two compatible settings ask for a position"), Free.Num() == 2 && Free[0] == 0 && Free[1] == 2);
    TestFalse(TEXT("An empty or unresolved stone cannot fill a universal socket"),
              FMythicGemSelection::CanSet(Offered, 0, {}));
    TestFalse(TEXT("An occupied position never accepts a replacement"), FMythicGemSelection::CanSet(Offered, 1, Ruby));
    TestFalse(TEXT("An out-of-range well is never offered"), FMythicGemSelection::CanSet(Offered, 3, Ruby));
    TArray<FMythicItemFact> Lines;
    auto CheckFacts = [&](int32 LeftCount) {
        Lines.Reset();
        FMythicItemFacts::AppendDetails(*Offered, Worn, true, Lines, Registry, true);
        FMythicItemFacts::OrderForComparison(Lines);
        int32 A = 0, B = 0;
        for (const auto &Line : Lines) {
            if (Line.Kind != EMythicItemLine::Socket) continue;
            if (!Line.Inspected.IsEmpty()) ++A;
            if (!Line.Equipped.IsEmpty()) ++B;
        }
        TestEqual(TEXT("Each set socket carries its own name and bonus"), A, LeftCount * 2);
        TestEqual(TEXT("One socket and its bonus on the other item"), B, 2);

        FMythicItemFacts::JoinSocketLabels(Lines);
        FMythicItemFacts::OrderForComparison(Lines);
        TSet<int32> SocketPositions;
        int32 Pairs = 0;
        for (const auto &Line : Lines) {
            if (Line.Kind != EMythicItemLine::Socket) continue;
            if (Line.HasInspected()) {
                TestFalse(TEXT("Each left grant keeps its own stone"), Line.InspectedGem.IsEmpty());
                SocketPositions.Add(Line.SocketIndex);
            }
            if (Line.HasEquipped()) {
                TestFalse(TEXT("The worn stone keeps its name"), Line.EquippedGem.IsEmpty());
                TestEqual(TEXT("The worn socket stays first"), Line.SocketIndex, 0);
                ++Pairs;
            }
        }
        TestEqual(TEXT("Each left position is still present"), SocketPositions.Num(), LeftCount);
        TestEqual(TEXT("One independent worn bonus"), Pairs, 1);
    };
    CheckFacts(1);
    TestTrue(TEXT("Same gem type in a different position"), SocketTestGem(Left, Fixture.AffixDefinition, 0, Ruby));
    const auto Only = FMythicGemSelection::Destinations(Offered, Sapphire);
    TestTrue(TEXT("One destination can accept a direct drop"), Only.Num() == 1 && Only[0] == 2);
    TestTrue(TEXT("Another type at the end"), SocketTestGem(Left, Fixture.AffixDefinition, 2, Sapphire));
    TestTrue(TEXT("A full item refuses a gem"), FMythicGemSelection::Destinations(Offered, Ruby).IsEmpty());
    CheckFacts(3);
    TestEqual(TEXT("Remove just the first gem"), Left->ServerUnsocketGem(0), Ruby);
    TestEqual(TEXT("Middle gem keeps its identity"), Left->GetSocketState(1)->SourceGemItemGuid, Middle);
    CheckFacts(2);
    Left->CountTableOverride = FMythicSocketMath::DefaultSocketCountTable();
    Left->CountTableOverride.HardCap = MythicSocketSerialization::MaxSocketsPerItem;
    for (int32 Index = 3; Index < MythicSocketSerialization::MaxSocketsPerItem; ++Index) {
        if (!TestTrue(TEXT("Explicitly authored larger socket count"), Left->ServerAddSocket())) return false;
    }
    TestFalse(TEXT("Storage ceiling respected"), Left->ServerAddSocket());
    TestTrue(TEXT("Last allowed socket"), SocketTestGem(Left, Fixture.AffixDefinition,
            MythicSocketSerialization::MaxSocketsPerItem - 1, Sapphire));
    CheckFacts(3);
    UMythicItemInstance *Restricted = nullptr;
    if (!TestNotNull(TEXT("Restricted socket"), MakeSockets(Fixture.PC, 1, Sapphire, &Restricted))) return false;
    TestFalse(TEXT("Only fitting stones are offered"), FMythicGemSelection::CanSet(Restricted, 0, Ruby));
    TestTrue(TEXT("Sapphire fills its own setting"), FMythicGemSelection::CanSet(Restricted, 0, Sapphire));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSocketGemCompatibilityTest,
    "Mythic.Itemization.Sockets.GemCompatibility",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSocketGemCompatibilityTest::RunTest(const FString &Parameters) {
    const FGameplayTag AnyGem = ITEMIZATION_GEM.GetTag();
    const FGameplayTag Ruby = ITEMIZATION_GEM_RUBY.GetTag();
    const FGameplayTag Sapphire = ITEMIZATION_GEM_SAPPHIRE.GetTag();
    const FGameplayTag Universal;

    if (!TestTrue(TEXT("the native gem tags are registered"),
                  AnyGem.IsValid() && Ruby.IsValid() && Sapphire.IsValid())) {
        return false;
    }

    TestTrue(TEXT("a socket with no colour takes a ruby"), FMythicSocketMath::IsGemCompatible(Ruby, Universal));
    TestTrue(TEXT("and a sapphire, so an uncoloured socket restricts nothing"),
             FMythicSocketMath::IsGemCompatible(Sapphire, Universal));
    // The one caller gates on UMythicGemFragment::IsGem() before asking, so the universal branch answering an
    // unset gem type is the caller's guarantee to keep, not this function's to re-check.
    TestTrue(TEXT("an uncoloured socket is decided by the socket alone, never by the gem"),
             FMythicSocketMath::IsGemCompatible(FGameplayTag(), Universal));

    TestTrue(TEXT("a ruby socket takes a ruby"), FMythicSocketMath::IsGemCompatible(Ruby, Ruby));
    TestFalse(TEXT("a ruby socket refuses a sapphire"), FMythicSocketMath::IsGemCompatible(Sapphire, Ruby));
    TestFalse(TEXT("a coloured socket refuses a gem carrying no type at all"),
              FMythicSocketMath::IsGemCompatible(FGameplayTag(), Ruby));

    TestTrue(TEXT("a socket coloured on the parent takes any gem beneath it"),
             FMythicSocketMath::IsGemCompatible(Ruby, AnyGem));
    TestFalse(TEXT("but matching runs one way only - a ruby socket refuses the bare parent type"),
              FMythicSocketMath::IsGemCompatible(AnyGem, Ruby));

    const FGameplayTag Flawless = FGameplayTag::RequestGameplayTag(FName("Itemization.Gem.Ruby.Flawless"), false);
    if (Flawless.IsValid()) {
        TestTrue(TEXT("a ruby socket takes a deeper variant of its own colour"),
                 FMythicSocketMath::IsGemCompatible(Flawless, Ruby));
        TestFalse(TEXT("and a variant socket still refuses the broader colour"),
                  FMythicSocketMath::IsGemCompatible(Ruby, Flawless));
    }
    else {
        AddInfo(TEXT("Itemization.Gem.Ruby.Flawless is not registered; the deeper-variant case is unverified."));
    }

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSocketFragmentStateTest,
    "Mythic.Itemization.Sockets.FragmentSocketState",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSocketFragmentStateTest::RunTest(const FString &Parameters) {
    FMythicSocketFixture Fixture;
    const bool bReady = BuildSocketFixture(*this, Fixture);
    if (!bReady) {
        return false;
    }

    const FGameplayTag Ruby = ITEMIZATION_GEM_RUBY.GetTag();
    const FGameplayTag Sapphire = ITEMIZATION_GEM_SAPPHIRE.GetTag();
    if (!TestTrue(TEXT("the native gem tags are registered"), Ruby.IsValid() && Sapphire.IsValid())) {
        return false;
    }

    USocketsFragment *Frag = MakeSockets(Fixture.PC, 3, FGameplayTag());
    if (!TestEqual(TEXT("three sockets were opened on the item"), Frag->GetSocketCount(), 3)) {
        return false;
    }
    TestEqual(TEXT("the count the row reads agrees with the array"), Frag->GetSocketCount(), 3);
    TestEqual(TEXT("and none of them is set yet"), Frag->GetFilledSocketCount(), 0);

    TestTrue(TEXT("the canonical socket route accepts a source-provenanced gem"),
             SocketTestGem(Frag, Fixture.AffixDefinition, 1, Ruby));
    TestEqual(TEXT("socketing changes no socket count"), Frag->GetSocketCount(), 3);
    TestEqual(TEXT("exactly one socket is now set"), Frag->GetFilledSocketCount(), 1);
    if (TestNotNull(TEXT("the array is still three long"), Frag->GetSocketState(2))) {
        TestTrue(TEXT("the socket that took the gem is filled"), Frag->IsSocketFilled(1));
        TestEqual(TEXT("and remembers which gem type it took"),
                  Frag->GetSocketedGemType(1).ToString(), Ruby.ToString());
        const FMythicReplicatedSocketItem *Filled = Frag->GetSocketState(1);
        TestEqual(TEXT("with the gem's granted affixes copied onto it"),
                  Filled ? Filled->SocketedAffixSnapshots.Num() : 0, 1);
        TestFalse(TEXT("its neighbours are untouched"), Frag->IsSocketFilled(0));
        TestFalse(TEXT("on both sides"), Frag->IsSocketFilled(2));
    }

    // A second gem into a set socket would silently replace the first and orphan the affixes it already applied.
    TestFalse(TEXT("the canonical route refuses a second gem"),
              SocketTestGem(Frag, Fixture.AffixDefinition, 1, Sapphire));
    TestEqual(TEXT("a socket that already holds a gem takes no second one"), Frag->GetFilledSocketCount(), 1);
    if (Frag->GetSocketState(1)) {
        TestEqual(TEXT("and keeps the gem it had"), Frag->GetSocketedGemType(1).ToString(), Ruby.ToString());
    }

    // The gem type comes back so the caller can mint the gem into the bag; losing it silently destroys the gem.
    const FGameplayTag Removed = Frag->ServerUnsocketGem(1);
    TestEqual(TEXT("unsocketing hands back the gem type that was in the slot"), Removed.ToString(), Ruby.ToString());
    TestEqual(TEXT("the socket count never moves"), Frag->GetSocketCount(), 3);
    TestEqual(TEXT("and the slot reads empty again"), Frag->GetFilledSocketCount(), 0);
    if (TestNotNull(TEXT("the array is still three long"), Frag->GetSocketState(1))) {
        TestFalse(TEXT("the slot is cleared"), Frag->IsSocketFilled(1));
        TestFalse(TEXT("its gem type is cleared with it"), Frag->GetSocketedGemType(1).IsValid());
        TestEqual(TEXT("and so are the affixes it was granting"),
                  Frag->GetSocketState(1)->SocketedAffixSnapshots.Num(), 0);
    }

    TestFalse(TEXT("unsocketing an empty socket hands back nothing"), Frag->ServerUnsocketGem(1).IsValid());
    TestEqual(TEXT("and takes nothing away"), Frag->GetSocketCount(), 3);

    // The denominator for every refusal above: the emptied socket takes a gem again.
    TestTrue(TEXT("the emptied socket accepts a new source-provenanced gem"),
             SocketTestGem(Frag, Fixture.AffixDefinition, 1, Sapphire));
    TestEqual(TEXT("the emptied socket takes the gem it just refused"), Frag->GetFilledSocketCount(), 1);
    if (Frag->GetSocketState(1)) {
        TestEqual(TEXT("and it is the new gem"), Frag->GetSocketedGemType(1).ToString(), Sapphire.ToString());
    }

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSocketOutOfRangeTest,
    "Mythic.Itemization.Sockets.OutOfRangeRefused",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSocketOutOfRangeTest::RunTest(const FString &Parameters) {
    FMythicSocketFixture Fixture;
    const bool bReady = BuildSocketFixture(*this, Fixture);
    if (!bReady) {
        return false;
    }

    const FGameplayTag Ruby = ITEMIZATION_GEM_RUBY.GetTag();
    if (!TestTrue(TEXT("the native gem tags are registered"), Ruby.IsValid())) {
        return false;
    }

    USocketsFragment *Frag = MakeSockets(Fixture.PC, 2, FGameplayTag());
    if (!TestEqual(TEXT("two sockets were opened on the item"), Frag->GetSocketCount(), 2)) {
        return false;
    }

    // A well the row never drew still names an index. Growing the array to meet it would hand the player a socket
    // the item never rolled.
    TestFalse(TEXT("socketing past the end is refused"),
              SocketTestGem(Frag, Fixture.AffixDefinition, 5, Ruby));
    TestEqual(TEXT("socketing past the end never grows the array"), Frag->GetSocketCount(), 2);
    TestEqual(TEXT("and sets nothing"), Frag->GetFilledSocketCount(), 0);

    TestFalse(TEXT("a negative socket index is refused"),
              SocketTestGem(Frag, Fixture.AffixDefinition, -1, Ruby));
    TestEqual(TEXT("a negative index never grows the array either"), Frag->GetSocketCount(), 2);
    TestEqual(TEXT("and sets nothing"), Frag->GetFilledSocketCount(), 0);

    TestFalse(TEXT("unsocketing past the end hands back nothing"), Frag->ServerUnsocketGem(5).IsValid());
    TestEqual(TEXT("and leaves the array alone"), Frag->GetSocketCount(), 2);

    // The denominator: an index that IS in range fills, so the two refusals above were the range check and not an
    // inert fixture that could never socket anything.
    TestTrue(TEXT("an in-range canonical insertion succeeds"),
             SocketTestGem(Frag, Fixture.AffixDefinition, 0, Ruby));
    TestEqual(TEXT("an index inside the array fills its socket"), Frag->GetFilledSocketCount(), 1);
    if (TestNotNull(TEXT("the array is still two long"), Frag->GetSocketState(0))) {
        TestTrue(TEXT("and it is the socket that was named"), Frag->IsSocketFilled(0));
    }

    // The same ceiling on the other verb: sockets are rolled, and nothing may add past the table's hard cap.
    USocketsFragment *Growable = MakeSockets(Fixture.PC, 0, FGameplayTag());
    const int32 HardCap = FMythicSocketMath::DefaultSocketCountTable().HardCap;
    if (TestTrue(TEXT("the default table authors a cap worth testing"), HardCap > 0)) {
        for (int32 i = 0; i < HardCap; ++i) {
            Growable->ServerAddSocket();
        }
        TestEqual(TEXT("sockets can be added up to the table's hard cap"), Growable->GetSocketCount(), HardCap);
        TestFalse(TEXT("the add past the cap is refused"), Growable->ServerAddSocket());
        TestEqual(TEXT("and does not grow the array"), Growable->GetSocketCount(), HardCap);
    }

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSocketGemIdentityTest,
    "Mythic.Itemization.Sockets.GemIdentity",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSocketGemIdentityTest::RunTest(const FString &Parameters) {
    FMythicSocketFixture Fixture;
    const bool bReady = BuildSocketFixture(*this, Fixture);
    if (!bReady) {
        return false;
    }

    const FGameplayTag Ruby = ITEMIZATION_GEM_RUBY.GetTag();
    if (!TestTrue(TEXT("the native gem tags are registered"), Ruby.IsValid())) {
        return false;
    }

    // The bag's notion of "is this a gem" has to be the server's, or the list offers a row ServerSocketGem
    // will refuse - a click that does nothing, which is the failure the whole row was shaped to avoid.
    TestFalse(TEXT("nothing is not a gem"), FMythicGemSelection::GetGemType(nullptr).IsValid());

    UMythicItemInstance *Plain = MakeItem(
        Fixture.PC, Fixture.AffixDefinition, FGameplayTag(), 0);
    TestFalse(TEXT("an item carrying no gem fragment is not a gem"),
              FMythicGemSelection::GetGemType(Plain).IsValid());

    UMythicItemInstance *Typeless = MakeItem(
        Fixture.PC, Fixture.AffixDefinition, FGameplayTag(), 1);
    TestFalse(TEXT("a gem fragment with affixes but no type is not a gem"),
              FMythicGemSelection::GetGemType(Typeless).IsValid());

    UMythicItemInstance *Barren = MakeItem(
        Fixture.PC, Fixture.AffixDefinition, Ruby, 0);
    TestFalse(TEXT("a gem fragment that grants nothing is not a gem the bag may offer"),
              FMythicGemSelection::GetGemType(Barren).IsValid());

    UMythicItemInstance *Gem = MakeItem(
        Fixture.PC, Fixture.AffixDefinition, Ruby, 1);
    TestEqual(TEXT("a typed gem that grants an affix answers with its type"),
              FMythicGemSelection::GetGemType(Gem).ToString(), Ruby.ToString());

    // Both halves of the identity must reach the socket filter, or a barren gem is offered for a ruby socket.
    TestFalse(TEXT("so a barren gem fits no coloured socket"),
              FMythicSocketMath::IsGemCompatible(FMythicGemSelection::GetGemType(Barren), Ruby));
    TestTrue(TEXT("while the usable one does"),
             FMythicSocketMath::IsGemCompatible(FMythicGemSelection::GetGemType(Gem), Ruby));

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSocketCarriedGemsTest,
    "Mythic.Itemization.Sockets.CarriedGems",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSocketCarriedGemsTest::RunTest(const FString &Parameters) {
    FMythicSocketFixture Fixture;
    const bool bReady = BuildSocketFixture(*this, Fixture);
    if (!bReady) {
        return false;
    }

    const FGameplayTag Ruby = ITEMIZATION_GEM_RUBY.GetTag();
    const FGameplayTag Sapphire = ITEMIZATION_GEM_SAPPHIRE.GetTag();
    if (!TestTrue(TEXT("the native gem tags are registered"), Ruby.IsValid() && Sapphire.IsValid())) {
        return false;
    }

    UMythicInventoryComponent *Inv = Fixture.PC->GetInventoryComponent();
    if (!TestNotNull(TEXT("the controller carries an inventory"), Inv)) {
        return false;
    }

    UMythicItemInstance *RubyGem = MakeItem(
        Fixture.PC, Fixture.AffixDefinition, Ruby, 1);
    UMythicItemInstance *SapphireGem = MakeItem(
        Fixture.PC, Fixture.AffixDefinition, Sapphire, 1);
    UMythicItemInstance *Plain = MakeItem(
        Fixture.PC, Fixture.AffixDefinition, FGameplayTag(), 0);
    UMythicItemInstance *Barren = MakeItem(
        Fixture.PC, Fixture.AffixDefinition, Ruby, 0);
    SeedSlots(Inv, {RubyGem, Plain, Barren, nullptr, SapphireGem});

    TArray<UMythicItemInstance *> Carried;
    Carried.Add(Plain);
    FMythicGemSelection::CollectGems(Fixture.PC, Carried);

    // Five slots in, two out: the scan runs AND the filter bites. A list of five or of none would not say that.
    if (TestEqual(TEXT("only the usable gems come back out of five slots"), Carried.Num(), 2)) {
        TestEqual(TEXT("in bag order, first slot first"), Carried[0], RubyGem);
        TestEqual(TEXT("then the later one"), Carried[1], SapphireGem);
    }
    TestFalse(TEXT("the caller's stale entry is cleared, never appended to"), Carried.Contains(Plain));
    TestFalse(TEXT("and a gem granting nothing is left out of the list"), Carried.Contains(Barren));

    FMythicGemSelection::CollectGems(nullptr, Carried);
    TestEqual(TEXT("no controller means no gems, and the previous list is cleared"), Carried.Num(), 0);

    // Bags holding no gem at all is the case the tab's empty state exists for; it must read as zero, not as
    // "everything you carry".
    SeedSlots(Inv, {Plain, Barren});
    FMythicGemSelection::CollectGems(Fixture.PC, Carried);
    TestEqual(TEXT("bags with no usable gem collect none"), Carried.Num(), 0);

    TArray<UMythicItemInstance *> Many;
    for (int32 N = 0; N < 128; ++N) {
        Many.Add(MakeItem(Fixture.PC, Fixture.AffixDefinition, N % 2 ? Ruby : Sapphire, 1));
    }
    SeedSlots(Inv, Many);
    FMythicGemSelection::CollectGems(Fixture.PC, Carried);
    TestEqual(TEXT("All 128 different stacks can be selected"), Carried.Num(), 128);
    Inv->GetAllSlotsMutable()[1].bCanPlayerTake = false;
    FMythicGemSelection::CollectGems(Fixture.PC, Carried, Ruby);
    TestEqual(TEXT("A restricted setting excludes other types and protected stones"), Carried.Num(), 63);
    TestTrue(TEXT("The last physical stack stays reachable"), !Carried.IsEmpty() && Carried.Last() == Many.Last());

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicCanonicalSocketProvenanceTest,
    "Mythic.Itemization.Sockets.CanonicalProvenanceAndStableRollGuid",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicCanonicalSocketProvenanceTest::RunTest(const FString &Parameters) {
    FMythicSocketFixture Fixture;
    const bool bReady = BuildSocketFixture(*this, Fixture);
    if (!bReady) {
        return false;
    }

    USocketsFragment *Fragment = MakeSockets(Fixture.PC, 1, FGameplayTag());
    if (!TestNotNull(TEXT("canonical socket fixture exists"), Fragment)) {
        return false;
    }
    const FMythicReplicatedSocketItem *EmptySocket = Fragment->GetSocketState(0);
    if (!TestNotNull(TEXT("authority generated a stable socket identity"), EmptySocket)) {
        return false;
    }
    const FGuid SocketGuid = EmptySocket->SocketGuid;
    const FGuid SourceGemGuid(100, 200, 300, 400);
    const FGameplayTag Ruby = ITEMIZATION_GEM_RUBY.GetTag();
    const TArray<FRolledAffix> Grants{
        MakeGemAffix(Fixture.AffixDefinition, SourceGemGuid)};
    const FGuid ExpectedRollGuid = USocketsFragment::DeriveSocketAffixRollGuid(
        Fragment->GetOwningItemInstance()->GetItemInstanceGuid(), SocketGuid,
        SourceGemGuid, Grants[0].RollGuid);

    TestTrue(TEXT("canonical insertion commits"),
             Fragment->ServerSocketGem(0, Ruby, SourceGemGuid, Grants));
    const FMythicReplicatedSocketItem *Filled = Fragment->GetSocketState(0);
    if (!TestNotNull(TEXT("filled socket state remains addressable"), Filled)
        || !TestEqual(TEXT("one immutable grant was copied"), Filled->SocketedAffixSnapshots.Num(), 1)) {
        return false;
    }
    const FRolledAffix &Copied = Filled->SocketedAffixSnapshots[0];
    TestEqual(TEXT("host rekey uses the stable canonical tuple"), Copied.RollGuid, ExpectedRollGuid);
    TestEqual(TEXT("source gem identity remains snapshot provenance"),
              Copied.Provenance.SourceItemGuid, SourceGemGuid);
    TestEqual(TEXT("origin socket identity remains snapshot provenance"),
              Copied.Provenance.OriginSocketGuid, SocketGuid);
    TestEqual(TEXT("socket source kind is explicit"), Copied.Provenance.SourceKind, AFFIX_SOURCE_SOCKET.GetTag());
    TestEqual(TEXT("copying never rescales the gem magnitude"),
              Copied.Magnitude, Grants[0].Magnitude);

    TestEqual(TEXT("unsocket returns the gem type"), Fragment->ServerUnsocketGem(0), Ruby);
    TestTrue(TEXT("reinserting the same grant into the same socket succeeds"),
             Fragment->ServerSocketGem(0, Ruby, SourceGemGuid, Grants));
    TestEqual(TEXT("reinsertion deterministically recreates the same host RollGuid"),
              Fragment->GetSocketState(0)->SocketedAffixSnapshots[0].RollGuid, ExpectedRollGuid);

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicSocketSaveFramingTest,
    "Mythic.Itemization.Sockets.SaveRoundTripResetsDeltaBookkeeping",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSocketSaveFramingTest::RunTest(const FString &Parameters) {
    UMythicAffixDefinition *Definition = NewObject<UMythicAffixDefinition>(
        GetTransientPackage());
    Definition->AffixTag = FGameplayTag::RequestGameplayTag(
        FName(TEXT("Itemization.Affix.Power")), true);
    FMythicReplicatedSocketArray Source;
    FMythicReplicatedSocketItem &Socket = Source.Items.AddDefaulted_GetRef();
    Socket.SocketGuid = FGuid(11, 12, 13, 14);
    Socket.SocketedGemType = ITEMIZATION_GEM_RUBY.GetTag();
    Socket.SourceGemItemGuid = FGuid(21, 22, 23, 24);
    Socket.bFilled = true;
    Socket.SocketedAffixSnapshots.Add(MakeGemAffix(
        Definition, Socket.SourceGemItemGuid));
    Socket.SocketedAffixSnapshots[0].Provenance.SourceKind = AFFIX_SOURCE_SOCKET;
    Socket.SocketedAffixSnapshots[0].Provenance.SourceItemGuid = Socket.SourceGemItemGuid;
    Socket.SocketedAffixSnapshots[0].Provenance.OriginSocketGuid = Socket.SocketGuid;

    FBufferArchive Buffer;
    FObjectAndNameAsStringProxyArchive SaveArchive(Buffer, false);
    SaveArchive.ArIsSaveGame = true;
    Source.Serialize(SaveArchive);
    if (!TestFalse(TEXT("bounded socket state saves without error"), SaveArchive.IsError())) {
        return false;
    }

    FMythicReplicatedSocketArray Restored;
    FMemoryReader Reader(Buffer, true);
    FObjectAndNameAsStringProxyArchive LoadArchive(Reader, true);
    LoadArchive.ArIsSaveGame = true;
    Restored.Serialize(LoadArchive);
    if (!TestFalse(TEXT("bounded socket state loads without error"), LoadArchive.IsError())
        || !TestEqual(TEXT("one socket roundtrips"), Restored.Items.Num(), 1)) {
        return false;
    }
    const FMythicReplicatedSocketItem &Loaded = Restored.Items[0];
    TestEqual(TEXT("socket identity roundtrips"), Loaded.SocketGuid, Socket.SocketGuid);
    TestEqual(TEXT("source gem identity roundtrips"), Loaded.SourceGemItemGuid, Socket.SourceGemItemGuid);
    if (!TestEqual(TEXT("ordinary snapshot array roundtrips"),
                   Loaded.SocketedAffixSnapshots.Num(), 1)) {
        return false;
    }
    TestEqual(TEXT("socket save retains the direct Affix Definition reference"),
              Loaded.SocketedAffixSnapshots[0].AffixDefinition.GetAsset(), Definition);
    TestEqual(TEXT("socket save retains the singular rolled magnitude"),
              Loaded.SocketedAffixSnapshots[0].Magnitude,
              Socket.SocketedAffixSnapshots[0].Magnitude);
    TestEqual(TEXT("snapshot socket origin roundtrips"),
              Loaded.SocketedAffixSnapshots[0].Provenance.OriginSocketGuid, Socket.SocketGuid);
    TestEqual(TEXT("replication id is rebuilt, never persisted"), Loaded.ReplicationID, INDEX_NONE);
    TestEqual(TEXT("replication key is rebuilt, never persisted"), Loaded.ReplicationKey, INDEX_NONE);

    // The socket serializer deliberately leaves per-row IDs unallocated until a
    // normal FastArray write. The container must nevertheless leave key zero.
    TestEqual(TEXT("recent row key is also never persisted"), Loaded.MostRecentArrayReplicationKey, INDEX_NONE);
    TestTrue(TEXT("restored sockets leave the empty default delta state"), Restored.ArrayReplicationKey > 0);
    Restored.SetOwner(Definition);
    const auto WriteSockets = [](FMythicReplicatedSocketArray &Array, TArray<uint8> &Bytes) {
        FBufferArchive Out;
        FObjectAndNameAsStringProxyArchive Ar(Out, false); Ar.ArIsSaveGame = true;
        const bool bResult = Array.Serialize(Ar) && !Ar.IsError();
        Bytes = Out;
        return bResult;
    };
    const auto ReadSockets = [](TArray<uint8> &Bytes, FMythicReplicatedSocketArray &Array) {
        FMemoryReader In(Bytes, true);
        FObjectAndNameAsStringProxyArchive Ar(In, true); Ar.ArIsSaveGame = true;
        return Array.Serialize(Ar) && !Ar.IsError() && In.AtEnd();
    };
    TArray<uint8> Resaved;
    TestTrue(TEXT("rehydrated sockets save without errors"), WriteSockets(Restored, Resaved));
    TestTrue(TEXT("socket bookkeeping does not alter canonical save bytes"), Resaved == Buffer);

    // Use the engine's public allocation API, as its first delta write does.
    // This is identity bookkeeping coverage, not a claim of network transport.
    Restored.MarkItemDirty(Restored.Items[0]);
    const int32 PreviousId = Restored.Items[0].ReplicationID;
    const int32 BeforeReloadCounter = Restored.IDCounter;
    const int32 BeforeReloadKey = Restored.ArrayReplicationKey;
    TestTrue(TEXT("engine allocates the initial socket row identity"), PreviousId != INDEX_NONE);
    Socket.SocketedAffixSnapshots[0].Magnitude += 1.0f;
    Source.MarkItemDirty(Socket);
    TArray<uint8> ReplacementBytes;
    if (!TestTrue(TEXT("same-size socket replacement saves"), WriteSockets(Source, ReplacementBytes))
        || !TestTrue(TEXT("same-size socket replacement loads"), ReadSockets(ReplacementBytes, Restored))
        || !TestEqual(TEXT("replacement retains one socket"), Restored.Items.Num(), 1)) return false;
    if (!TestEqual(TEXT("replacement retains one immutable gem grant"), Restored.Items[0].SocketedAffixSnapshots.Num(), 1)) return false;
    TestEqual(TEXT("reload retains stable socket identity"), Restored.Items[0].SocketGuid, Socket.SocketGuid);
    TestEqual(TEXT("reload changes contained grant payload"),
              Restored.Items[0].SocketedAffixSnapshots[0].Magnitude, Socket.SocketedAffixSnapshots[0].Magnitude);
    TestTrue(TEXT("socket reload advances its existing array key"), Restored.ArrayReplicationKey > BeforeReloadKey);
    TestEqual(TEXT("socket reload does not reset existing ID counter"), Restored.IDCounter, BeforeReloadCounter);
    TestEqual(TEXT("replacement socket has no inherited network identity"), Restored.Items[0].ReplicationID, INDEX_NONE);
    TestEqual(TEXT("replacement socket has no inherited row key"), Restored.Items[0].ReplicationKey, INDEX_NONE);
    Restored.MarkItemDirty(Restored.Items[0]);
    TestTrue(TEXT("next normal allocation cannot reuse a prior socket delta identity"), Restored.Items[0].ReplicationID > PreviousId);
    TestTrue(TEXT("socket reload retains runtime callback owner"), Restored.Owner.Get() == Definition);

    // Production serialization rejects duplicate persistent socket GUIDs after
    // reading the first valid row. Retain those bounded bytes for a load test.
    FMythicReplicatedSocketArray Invalid;
    Invalid.Items.Add(Socket);
    Invalid.Items[0].SocketedAffixSnapshots[0].Magnitude = 999.0f;
    Invalid.Items.Add(Socket);
    TArray<uint8> MalformedBytes;
    TestFalse(TEXT("duplicate-socket fixture is rejected by production writer"), WriteSockets(Invalid, MalformedBytes));
    const int32 BeforeFailureKey = Restored.ArrayReplicationKey;
    const int32 BeforeFailureCounter = Restored.IDCounter;
    const int32 BeforeFailureId = Restored.Items[0].ReplicationID;
    const int32 BeforeFailureRowKey = Restored.Items[0].ReplicationKey;
    TArray<uint8> BeforeFailureBytes;
    if (!TestTrue(TEXT("capture valid socket state"), WriteSockets(Restored, BeforeFailureBytes))) return false;
    TestFalse(TEXT("malformed second socket rejects the entire staged load"), ReadSockets(MalformedBytes, Restored));
    TArray<uint8> AfterFailureBytes;
    TestTrue(TEXT("previous socket payload remains serializable"), WriteSockets(Restored, AfterFailureBytes));
    TestTrue(TEXT("failed socket load preserves every saved field"), AfterFailureBytes == BeforeFailureBytes);
    TestEqual(TEXT("failed socket load preserves array key"), Restored.ArrayReplicationKey, BeforeFailureKey);
    TestEqual(TEXT("failed socket load preserves ID counter"), Restored.IDCounter, BeforeFailureCounter);
    if (!TestEqual(TEXT("failed socket load preserves row count"), Restored.Items.Num(), 1)) return false;
    TestEqual(TEXT("failed socket load preserves row ID"), Restored.Items[0].ReplicationID, BeforeFailureId);
    TestEqual(TEXT("failed socket load preserves row key"), Restored.Items[0].ReplicationKey, BeforeFailureRowKey);
    TestTrue(TEXT("failed socket load preserves callback owner"), Restored.Owner.Get() == Definition);

    FMythicReplicatedSocketArray Empty;
    TArray<uint8> EmptyBytes;
    const int32 BeforeEmptyKey = Restored.ArrayReplicationKey;
    const int32 BeforeEmptyCounter = Restored.IDCounter;
    if (!TestTrue(TEXT("empty socket array saves"), WriteSockets(Empty, EmptyBytes))
        || !TestTrue(TEXT("empty socket replacement loads"), ReadSockets(EmptyBytes, Restored))) return false;
    TestTrue(TEXT("empty socket load removes all rows"), Restored.Items.IsEmpty());
    TestTrue(TEXT("empty socket load advertises the deletion"), Restored.ArrayReplicationKey > BeforeEmptyKey);
    TestEqual(TEXT("empty socket load preserves allocation history"), Restored.IDCounter, BeforeEmptyCounter);
    TestTrue(TEXT("empty socket load preserves callback owner"), Restored.Owner.Get() == Definition);
    return true;
}

#endif
