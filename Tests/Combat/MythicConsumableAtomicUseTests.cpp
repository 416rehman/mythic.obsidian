#include "Misc/AutomationTest.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/Combat/MythicConsumableUseTestTypes.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Offense.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Survival.h"
#include "GAS/Effects/MythicVitalEffect.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "Tests/GAS/MythicGA_RuneTestTypes.h"
#include "Tests/GAS/MythicHeldEffects.h"
#include "Itemization/Inventory/Fragments/Actionable/ConsumableEffectFragment.h"
#include "Itemization/Inventory/Fragments/Actionable/ConsumableActionFragment.h"
#include "Itemization/Cooking/MythicCookingRecipe.h"
#include "Itemization/Cooking/MythicCookingCore.h"
#include "Player/MythicPlayerController.h"
#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Input/MythicQuickUseComponent.h"
#include "Misc/ScopeExit.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "UObject/StrongObjectPtr.h"

namespace {
void MakeConsumableTestSlots(UMythicInventoryComponent* Inventory,bool bPouch) {
    auto* Profile=NewObject<UInventoryProfile>(Inventory);
    FInventorySlotGroup Group;
    Group.SlotDomain=bPouch ? EMythicInventorySlotDomain::Equipment : EMythicInventorySlotDomain::Carried;
    Group.bAppliesEquipmentEffects=false;
    FInventoryProfileEntry Entry; Entry.SlotDefinition=NewObject<UInventorySlotDefinition>(Profile); Entry.Count=4;
    Group.Slots.Add(Entry);
    Profile->SlotGroups.Add(FGameplayTag::RequestGameplayTag(bPouch ? TEXT("Inventory.Group.Equipment.QuickPouch") : TEXT("Inventory.Group.Inv.Consumables")),Group);
    Inventory->InventoryProfile=Profile; Inventory->InitializeSlots();
}
FMythicInventorySourceLocator LocateUse(UMythicInventoryComponent* Inventory,int32 Slot,EMythicItemUsePurpose Purpose) {
    FMythicInventorySourceLocator Source; Source.Inventory=Inventory; Source.SlotIndex=Slot; Source.UsePurpose=Purpose;
    if (const auto* Item=Inventory->GetItem(Slot)) { Source.ExpectedItemGuid=Item->GetItemInstanceGuid(); Source.ExpectedQuantity=Item->GetStacks(); }
    return Source;
}
bool SaveUseItemHasError(UMythicItemInstance* Item) {
    TArray<uint8> Bytes; FMemoryWriter Writer(Bytes,true); FObjectAndNameAsStringProxyArchive Archive(Writer,false);
    Archive.ArIsSaveGame=true; Item->Serialize(Archive); return Archive.IsError();
}
UItemDefinition* MakeEffectUseDefinition(UObject* Outer,bool bUtility=true,int32 EffectCount=1) {
    auto* Definition=NewObject<UItemDefinition>(Outer);
    Definition->ItemType=ITEMIZATION_TYPE_CONSUMABLE_FOOD; Definition->StackSizeMax=5;
    auto *Effect = NewObject<UConsumableEffectFragment>(Definition);
    Effect->ConsumableEffectConfig.bHealing=true; Effect->ConsumableEffectConfig.bUtility=bUtility;
    for (int32 Index=0;Index<EffectCount;++Index) {
        auto& Entry=Effect->ConsumableEffectConfig.Effects.AddDefaulted_GetRef();
        Entry.GameplayEffectClass=UMythicRuneTestHealMetaEffect::StaticClass(); Entry.EffectLevel=1;
        Entry.SetByCallerMagnitudes.Add(GAS_SETBYCALLER_GENERIC,10.f);
    }
    Definition->Fragments.Add(Effect);
    Definition->Fragments.Add(NewObject<UMythicConsumableUseAuditFragment>(Definition));
    return Definition;
}
UMythicItemInstance *PutUseItem(UMythicInventoryComponent *Inventory, UItemDefinition *Definition, int32 Slot, int32 Quantity,
                                const UMythicCookingRecipe *Recipe = nullptr) {
    auto* Factory=Inventory->GetWorld()->GetGameInstance()->GetSubsystem<UMythicItemFactorySubsystem>();
    if (!Factory) return nullptr;
    FMythicCreateItemRequest Request;
    Request.ItemDefinition=Definition; Request.Quantity=Quantity; Request.ItemLevel=1;
    Request.OwningActor=Inventory->GetOwner();
    const auto Created=Factory->CreateItemReady(Request);
    if (!Created.IsSuccess()) return nullptr;
    auto *Item = Created.Item.Get();
    if (Recipe) Recipe->PostProcessProduct(Item, {});
    if (Inventory->SetItemInSlot(Slot,Item)) return Item;
    Item->Destroy(); return nullptr;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicConsumableAtomicUseTest,"Mythic.Controls.ConsumableAtomicUse",
    EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FMythicConsumableAtomicUseTest::RunTest(const FString&) {
    auto* Game=NewObject<UGameInstance>(GEngine); Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    UWorld* World=Game->GetWorld();
    auto* Player=World->SpawnActor<AMythicPlayerState>();
    if (!TestNotNull(TEXT("real authority player state"),Player)) return false;
    InitializeAbilityTestPlayer(Player);
    if (!World->AreActorsInitialized()) World->InitializeActorsForPlay(FURL());
    auto* Owner=World->SpawnActor<AMythicPlayerController>();
    if (!TestNotNull(TEXT("real inventory/controller owner"),Owner)) return false;
    Owner->SetPlayer(NewObject<ULocalPlayer>(GEngine)); Owner->PlayerState=Player; Player->SetOwner(Owner);
    auto* Avatar=World->SpawnActor<AMythicCharacter_Player>();
    if (!TestNotNull(TEXT("real possessed avatar"),Avatar)) return false;
    Owner->Possess(Avatar);
    auto* ASC=Player->GetMythicAbilitySystemComponent(); auto* Life=UMythicLifeComponent::FindHealthComponent(Avatar);
    if (!TestTrue(TEXT("production possession initialized exact avatar life"),Life && Life->IsInitialized() && ASC->GetAvatarActor()==Avatar)) return false;
    auto* Inventory=Owner->GetInventoryView()[0]; MakeConsumableTestSlots(Inventory,true);
    auto* OtherOwner=World->SpawnActor<AMythicPlayerController>();
    if (!TestNotNull(TEXT("independent receiving owner"),OtherOwner)) return false;
    auto* OtherInventory=OtherOwner->GetInventoryView()[0]; MakeConsumableTestSlots(OtherInventory,false);
    auto* Definition=MakeEffectUseDefinition(Game);
    auto* Item=PutUseItem(Inventory,Definition,0,2);
    auto* OtherItem=PutUseItem(OtherInventory,Definition,0,1);
    if (!TestTrue(TEXT("actual source and destination stacks placed"),Item && OtherItem)) return false;
    TestFalse(TEXT("factory-created typed consumable needs no legacy action tag"),Item->HasTag(ITEMIZATION_ACTIONTYPE_ININVENTORY));
    TestTrue(TEXT("authored typed payload qualifies in passive pouch"),Inventory->CanUseItemInSlot(0));
    TestTrue(TEXT("pouch remains a loadout slot"),Inventory->GetAllSlots()[0].IsGearSlot());
    TestFalse(TEXT("pouch grants no worn effects"),Inventory->GetAllSlots()[0].AppliesEquipmentEffects());
    ASC->SetNumericAttributeBase(UMythicAttributeSet_Life::GetMaxHealthAttribute(),100);
    UMythicAttributeSet_Life::SeedHealth(*ASC, 50);
    const auto OriginalGuid=Item->GetItemInstanceGuid();
    const auto QueryCount=ASC->GameplayEffectApplicationQueries.Num();
    ASC->GameplayEffectApplicationQueries.Add(FGameplayEffectApplicationQuery::CreateLambda([](const FActiveGameplayEffectsContainer&,const FGameplayEffectSpec&){return false;}));
    int32 Consumed=-1;
    auto Result=Inventory->TryUseItemInSlot(LocateUse(Inventory,0,EMythicItemUsePurpose::Healing),Consumed);
    ASC->GameplayEffectApplicationQueries.SetNum(QueryCount);
    TestEqual(TEXT("all-rejected GE returns no accepted transaction"),Result,EMythicInventoryActionResult::CommitFailed);
    TestEqual(TEXT("all-rejected GE consumes zero"),Consumed,0);
    TestTrue(TEXT("all-rejected exact pointer remains slotted"),Inventory->GetItem(0)==Item);
    TestEqual(TEXT("all-rejected exact quantity remains"),Item->GetStacks(),2);
    TestEqual(TEXT("all-rejected physical identity remains"),Item->GetItemInstanceGuid(),OriginalGuid);
    TestEqual(TEXT("all-rejected health remains"),Life->GetHealth(),50.f);

    int32 HealCallbacks=0;
    const auto Delegate=ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_HEAL_RECEIVED).AddLambda([&](const FGameplayEventData*) {
        ++HealCallbacks;
        TestTrue(TEXT("real heal callback sees frozen owner"),UMythicInventoryComponent::IsOwnerMutationFrozen(Owner));
        TestTrue(TEXT("real heal callback sees exact item reservation"),UMythicInventoryComponent::IsItemMutationFrozen(Item));
        TestTrue(TEXT("before settlement source pointer and positive quantity are coherent"),Inventory->GetItem(0)==Item && Item->GetStacks()>0);
        const int32 Before=Item->GetStacks();
        Item->SetStackSize(5); TestEqual(TEXT("direct source quantity callback cannot mutate"),Item->GetStacks(),Before);
        Item->Destroy(); TestTrue(TEXT("source destruction callback is frozen"),IsValid(Item));
        TestFalse(TEXT("source slot detachment callback is frozen"),Inventory->SetItemInSlot(0,nullptr));
        Item->SetInventory(OtherInventory,0);
        TestTrue(TEXT("source back-pointer cannot transfer during callback"),Item->GetInventoryComponent()==Inventory);
        TestEqual(TEXT("foreign-owner stack merge cannot duplicate units"),OtherInventory->AddToSlot(Item,0,true),0);
        TestEqual(TEXT("foreign receive cannot transfer frozen source"),OtherInventory->ReceiveItem(Item,0,true),0);
        TestEqual(TEXT("foreign recipient remains exact"),OtherItem->GetStacks(),1);
        int32 NestedConsumed=-1;
        TestEqual(TEXT("nested use rejects"),Inventory->TryUseItemInSlot(LocateUse(Inventory,0,EMythicItemUsePurpose::Utility),NestedConsumed),EMythicInventoryActionResult::CommitFailed);
        TestEqual(TEXT("nested use reports zero units"),NestedConsumed,0);
        TestTrue(TEXT("save cannot observe an unresolved use"),SaveUseItemHasError(Item));
    });
    ON_SCOPE_EXIT { ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_HEAL_RECEIVED).Remove(Delegate); };
    Result=Inventory->TryUseItemInSlot(LocateUse(Inventory,0,EMythicItemUsePurpose::Healing),Consumed);
    TestEqual(TEXT("accepted canonical instant GE succeeds"),Result,EMythicInventoryActionResult::Succeeded);
    TestEqual(TEXT("accepted instant GE consumes exactly one"),Consumed,1);
    TestEqual(TEXT("one unit remains in source"),Item->GetStacks(),1);
    TestEqual(TEXT("canonical Healing meta attribute really healed"),Life->GetHealth(),60.f);
    TestEqual(TEXT("one real heal callback ran"),HealCallbacks,1);
    TestFalse(TEXT("owner reservation releases on unwind"),UMythicInventoryComponent::IsOwnerUseInProgress(Owner));
    TestFalse(TEXT("source serializes normally after settlement"),SaveUseItemHasError(Item));
    UMythicAttributeSet_Life::SeedHealth(*ASC, 100);
    Result=Inventory->TryUseItemInSlot(LocateUse(Inventory,0,EMythicItemUsePurpose::Healing),Consumed);
    TestEqual(TEXT("full-health Healing rejects"),Result,EMythicInventoryActionResult::NotUsable);
    TestEqual(TEXT("full-health Healing consumes zero"),Consumed,0);
    TestEqual(TEXT("full-health rejection preserves final unit"),Item->GetStacks(),1);

    auto* Audit=const_cast<UMythicConsumableUseAuditFragment*>(Item->GetFragment<UMythicConsumableUseAuditFragment>());
    if (!TestNotNull(TEXT("real fragment lifecycle probe"),Audit)) return false;
    int32 RetireCallbacks=0;
    Audit->InventoryChanged=[&](UMythicInventoryComponent* NewInventory,int32 NewSlot) {
        if (NewInventory) return;
        ++RetireCallbacks;
        TestNull(TEXT("retirement callback sees empty source slot"),Inventory->GetItem(0));
        TestNull(TEXT("retirement callback sees no item back-pointer"),Item->GetInventoryComponent());
        TestEqual(TEXT("retirement callback sees no slot index"),NewSlot,INDEX_NONE);
        TestEqual(TEXT("quantity reaches zero only after complete detach"),Item->GetStacks(),0);
        TestTrue(TEXT("exact reservation survives detached source"),UMythicInventoryComponent::IsItemMutationFrozen(Item));
        TestTrue(TEXT("owner remains frozen through retirement"),UMythicInventoryComponent::IsOwnerMutationFrozen(Owner));
        Item->Destroy(); TestTrue(TEXT("detached source cannot be destroyed reentrantly"),IsValid(Item));
        TestEqual(TEXT("detached-source merge stays forbidden"),OtherInventory->AddToSlot(Item,0,true),0);
        TestEqual(TEXT("detached-source AddToAnySlot stays forbidden"),OtherInventory->AddToAnySlot(Item,true),0);
        TestTrue(TEXT("detached source cannot serialize mid-retirement"),SaveUseItemHasError(Item));
    };
    TArray<TWeakObjectPtr<UMythicReplicatedObject>> ReplicatedObjects;
    ReplicatedObjects.Add(Item); for (const auto& Fragment:Item->GetFragmentsView()) ReplicatedObjects.Add(Fragment.Get());
    TArray<UMythicReplicatedObject*> RegistrationObjects;
    RegistrationObjects.Add(Item); for (const auto& Fragment:Item->GetFragmentsView()) RegistrationObjects.Add(Fragment.Get());
    Result=Inventory->TryUseItemInSlot(LocateUse(Inventory,0,EMythicItemUsePurpose::Utility),Consumed);
    TestEqual(TEXT("full-health Utility remains accepted"),Result,EMythicInventoryActionResult::Succeeded);
    TestEqual(TEXT("full-health Utility consumes its final unit"),Consumed,1);
    TestNull(TEXT("final slot is empty"),Inventory->GetItem(0));
    TestEqual(TEXT("exact final retirement lifecycle runs once"),RetireCallbacks,1);
    for (const auto& Object:ReplicatedObjects) TestFalse(TEXT("consumed item/fragment is retired"),Object.IsValid());
    for (const auto* Object:RegistrationObjects) {
        TestFalse(TEXT("consumed source no longer occupies actor replication list"),Owner->IsReplicatedSubObjectRegistered(Object));
        TestFalse(TEXT("consumed source no longer occupies inventory replication list"),Owner->IsActorComponentReplicatedSubObjectRegistered(Inventory,Object));
    }
    TestFalse(TEXT("final settlement releases owner"),UMythicInventoryComponent::IsOwnerUseInProgress(Owner));
    ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_HEAL_RECEIVED).Remove(Delegate);

    auto* HealingOnly=PutUseItem(Inventory,MakeEffectUseDefinition(Game,false),1,1);
    if (!TestNotNull(TEXT("healing-only source placed"),HealingOnly)) return false;
    Result=Inventory->TryUseItemInSlot(LocateUse(Inventory,1,EMythicItemUsePurpose::Inventory),Consumed);
    TestEqual(TEXT("healing-only cannot bypass full-health gate through Inventory purpose"),Result,EMythicInventoryActionResult::NotUsable);
    TestEqual(TEXT("healing-only rejected stack remains"),HealingOnly->GetStacks(),1);

    auto* Multi=PutUseItem(Inventory,MakeEffectUseDefinition(Game,true,2),2,1);
    if (!TestNotNull(TEXT("two-effect source placed"),Multi)) return false;
    UMythicAttributeSet_Life::SeedHealth(*ASC, 50);
    int32 MultiCallbacks=0;
    const auto LossDelegate=ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_HEAL_RECEIVED).AddLambda([&](const FGameplayEventData*) {
        ++MultiCallbacks; ASC->InitAbilityActorInfo(Player,Player);
    });
    Result=Inventory->TryUseItemInSlot(LocateUse(Inventory,2,EMythicItemUsePurpose::Healing),Consumed);
    ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_HEAL_RECEIVED).Remove(LossDelegate);
    ASC->InitAbilityActorInfo(Player,Avatar);
    TestEqual(TEXT("earlier accepted effect still settles after avatar loss"),Result,EMythicInventoryActionResult::Succeeded);
    TestEqual(TEXT("earlier accepted effect charges one unit"),Consumed,1);
    TestEqual(TEXT("second effect does not execute against changed avatar"),MultiCallbacks,1);
    TestEqual(TEXT("only first ten-point heal applied"),Life->GetHealth(),60.f);
    TestNull(TEXT("invalidated-recipient final source still settled"),Inventory->GetItem(2));
    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicShippedConsumableFactoryEligibility,
    "Mythic.Controls.ShippedConsumableFactoryEligibility",
    EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FMythicShippedConsumableFactoryEligibility::RunTest(const FString&) {
    auto* Game=NewObject<UGameInstance>(GEngine); Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    UWorld* World=Game->GetWorld();
    auto* Player=World->SpawnActor<AMythicPlayerState>();
    if (!TestNotNull(TEXT("real authority player state"),Player)) return false;
    InitializeAbilityTestPlayer(Player);
    if (!World->AreActorsInitialized()) World->InitializeActorsForPlay(FURL());
    auto* Owner=World->SpawnActor<AMythicPlayerController>();
    if (!TestNotNull(TEXT("real inventory owner"),Owner)) return false;
    Owner->SetPlayer(NewObject<ULocalPlayer>(GEngine)); Owner->PlayerState=Player; Player->SetOwner(Owner);
    auto* Avatar=World->SpawnActor<AMythicCharacter_Player>();
    if (!TestNotNull(TEXT("real possessed avatar"),Avatar)) return false;
    Owner->Possess(Avatar);
    auto* ASC=Player->GetMythicAbilitySystemComponent();
    auto* Life=UMythicLifeComponent::FindHealthComponent(Avatar);
    if (!TestTrue(TEXT("actual actor-info/life initialized"),Life && Life->IsInitialized() && ASC->GetAvatarActor()==Avatar)) return false;
    const auto Inventories=Owner->GetInventoryView();
    if (!TestTrue(TEXT("canonical controller inventory exists"),Inventories.Num()>0 && Inventories[0])) return false;
    auto* Inventory=Inventories[0]; MakeConsumableTestSlots(Inventory,false);
    auto* Quick=Owner->FindComponentByClass<UMythicQuickUseComponent>();
    if (!TestNotNull(TEXT("production quick-use component exists"),Quick)) return false;

    auto* AppleDefinition=LoadObject<UItemDefinition>(nullptr,TEXT("/Game/Mythic/Itemization/ItemDefinitions/Consumables/Apple.Apple"));
    auto* PotionDefinition=LoadObject<UItemDefinition>(nullptr,TEXT("/Game/Mythic/Itemization/ItemDefinitions/Consumables/HealingPotion/HealingPotion.HealingPotion"));
    if (!TestTrue(TEXT("published consumable definitions load"),AppleDefinition && PotionDefinition)) return false;
    auto* Apple=PutUseItem(Inventory,AppleDefinition,0,1);
    auto* Potion=PutUseItem(Inventory,PotionDefinition,1,2);
    if (!TestTrue(TEXT("actual factory creates both shipped stacks"),Apple && Potion)) return false;
    for (auto* Item:{Apple,Potion}) {
        TestFalse(TEXT("production factory did not inject an InInventory tag"),Item->HasTag(ITEMIZATION_ACTIONTYPE_ININVENTORY));
        TestEqual(TEXT("factory keeps requested legal quantity"),Item->GetStacks(),Item==Apple ? 1:2);
        TestTrue(TEXT("slotted item replicates through its inventory"),
            Owner->IsActorComponentReplicatedSubObjectRegistered(Inventory, Item));
    }
    auto* AppleEffect=const_cast<UConsumableEffectFragment*>(Apple->GetFragment<UConsumableEffectFragment>());
    const auto* PotionEffect=Potion->GetFragment<UConsumableEffectFragment>();
    if (!TestTrue(TEXT("typed runtime effects exist"),AppleEffect && PotionEffect)) return false;
    const auto *AppleConfig = AppleEffect->GetDefinitionConfig();
    const auto *PotionConfig = PotionEffect->GetDefinitionConfig();
    if (!TestTrue(TEXT("both items resolve their definitions"), AppleConfig && PotionConfig)) return false;
    TestTrue(TEXT("Apple is explicitly Healing and Utility"), AppleConfig->bHealing && AppleConfig->bUtility);
    TestTrue(TEXT("Healing Draught is explicitly Healing only"), PotionConfig->bHealing && !PotionConfig->bUtility);
    TestEqual(TEXT("Apple retains three authored effects"), AppleConfig->Effects.Num(), 3);
    TestEqual(TEXT("Draught retains one authored effect"), PotionConfig->Effects.Num(), 1);
    TestTrue(TEXT("neither stack duplicates its definition"), AppleEffect->ConsumableEffectConfig.Effects.IsEmpty()
        && PotionEffect->ConsumableEffectConfig.Effects.IsEmpty());
    TestTrue(TEXT("tagless Apple has inventory use admission"),Inventory->CanUseItemInSlot(0));
    TestTrue(TEXT("tagless Draught has inventory use admission"),Inventory->CanUseItemInSlot(1));
    const auto EntryCount=[&](bool bHealing,UItemDefinition* Definition) {
        int32 Count=0;
        for (const auto& Entry:Quick->GetEntries(bHealing)) if (Entry.Key.Definition==FSoftObjectPath(Definition)) {
            ++Count;
            const int32 Expected = Definition == AppleDefinition ? 1 : Potion->GetStacks();
            TestEqual(TEXT("quick-use count comes from the matching physical stack"), Entry.Quantity, Expected);
        }
        return Count;
    };
    Quick->RefreshInventories();
    TestEqual(TEXT("Apple appears once in Healing"),EntryCount(true,AppleDefinition),1);
    TestEqual(TEXT("Apple appears once in Utility"),EntryCount(false,AppleDefinition),1);
    TestEqual(TEXT("Draught appears once in Healing"),EntryCount(true,PotionDefinition),1);
    TestEqual(TEXT("Draught cannot enter Utility"),EntryCount(false,PotionDefinition),0);

    ASC->SetNumericAttributeBase(UMythicAttributeSet_Life::GetMaxHealthAttribute(),100);
    UMythicAttributeSet_Life::SeedHealth(*ASC, 50);
    const auto RejectApple=[&](const TCHAR* Reason) {
        TestFalse(Reason,Inventory->CanUseItemInSlot(0));
        int32 Consumed=-1;
        TestEqual(TEXT("server repeats structural rejection"),Inventory->TryUseItemInSlot(LocateUse(Inventory,0,EMythicItemUsePurpose::Healing),Consumed),EMythicInventoryActionResult::NotUsable);
        TestEqual(TEXT("rejected payload consumes nothing"),Consumed,0);
        TestTrue(TEXT("rejected payload keeps exact slot pointer"),Inventory->GetItem(0)==Apple);
        TestEqual(TEXT("rejected payload keeps quantity"),Apple->GetStacks(),1);
        TestEqual(TEXT("rejected payload applies no heal"),Life->GetHealth(),50.f);
        Quick->RefreshInventories();
        TestEqual(TEXT("invalid item is absent from the Healing catalogue"),EntryCount(true,AppleDefinition),0);
    };
    AppleEffect->ConsumableEffectConfig.bUtility = true;
    RejectApple(TEXT("runtime classification cannot replace the definition"));
    AppleEffect->ConsumableEffectConfig = {};
    AppleEffect->ConsumableEffectConfig.QuickUseVariant = TEXT("UnauthoredVariant");
    RejectApple(TEXT("runtime variant cannot replace the definition"));
    AppleEffect->ConsumableEffectConfig = *AppleConfig;
    AppleEffect->ConsumableEffectConfig.Effects[0].EffectLevel = 0.f;
    RejectApple(TEXT("a second effect list on the physical item fails admission"));
    AppleEffect->ConsumableEffectConfig = {};
    TestFalse(TEXT("an occupied slot cannot be rerolled"), AppleEffect->SetRolledMagnitude(GAS_SETBYCALLER_GENERIC, 1.f));
    AppleEffect->SetOwnerItemInstance(Potion);
    RejectApple(TEXT("foreign fragment back-pointer cannot authorize use"));
    AppleEffect->SetOwnerItemInstance(Apple);
    TestTrue(TEXT("restoring exact runtime state restores structural eligibility"),Inventory->CanUseItemInSlot(0));

    // Invalid authored shapes use private transient definitions; the shipped assets above remain read-only.
    auto* BothDefinition=MakeEffectUseDefinition(Game);
    auto* Action=NewObject<UConsumableActionFragment>(BothDefinition); Action->InputTag=FGameplayTag();
    BothDefinition->Fragments.Add(Action);
    auto* Both=PutUseItem(Inventory,BothDefinition,2,1);
    if (!TestNotNull(TEXT("factory materializes ambiguous historical shape for quarantine test"),Both)) return false;
    TestFalse(TEXT("effect plus generic action is ambiguous and unusable"),Inventory->CanUseItemInSlot(2));
    auto* DuplicateDefinition=MakeEffectUseDefinition(Game);
    auto* Extra=DuplicateObject<UConsumableEffectFragment>(UItemDefinition::GetFragment<UConsumableEffectFragment>(DuplicateDefinition),DuplicateDefinition);
    DuplicateDefinition->Fragments.Add(Extra);
    auto* Duplicate=PutUseItem(Inventory,DuplicateDefinition,3,1);
    if (!TestNotNull(TEXT("factory materializes duplicate effect shape for quarantine test"),Duplicate)) return false;
    TestFalse(TEXT("two consumable effect fragments are unusable"),Inventory->CanUseItemInSlot(3));

    const auto *Repeat = AppleConfig->Effects.FindByPredicate([](const auto &Entry) {
        const auto *Definition = Entry.GameplayEffectClass.GetDefaultObject();
        return Definition && Definition->DurationPolicy == EGameplayEffectDurationType::HasDuration;
    });
    if (!TestNotNull(TEXT("The meal has an authored recovery period"), Repeat)) return false;
    const auto *Recovery = Repeat->GameplayEffectClass.GetDefaultObject();
    const auto *Seconds = Repeat->FindMagnitude(Recovery->DurationMagnitude.GetSetByCallerFloat().DataTag, AppleEffect->GetRolls());
    const auto *Amount = Repeat->FindMagnitude(GAS_SETBYCALLER_GENERIC, AppleEffect->GetRolls());
    auto *Clock = World->GetSubsystem<UMythicClockSubsystem>();
    if (!TestTrue(TEXT("The meal specifies strength and duration"), Clock && Amount && Seconds)) return false;
    const double Duration = *Seconds;
    const double Period = Recovery->Period.GetValueAtLevel(Repeat->EffectLevel);
    if (!TestTrue(TEXT("The interval is positive and fits the duration"), Period > 0. && Duration >= Period)) return false;
    const float Pulse = *Amount;
    const double Start = Clock->GetWorldTime();
    Clock->Restore(Start, true);

    const auto Buff = LoadClass<UGameplayEffect>(nullptr, TEXT("/Game/Mythic/GAS/Effects/Buffs/GE_Buff_Power.GE_Buff_Power_C"));
    auto *TonicDefinition = MakeEffectUseDefinition(Game);
    auto *Tonic = const_cast<UConsumableEffectFragment *>(UItemDefinition::GetFragment<UConsumableEffectFragment>(TonicDefinition));
    if (!TestTrue(TEXT("a shipped timed buff loads"), Buff && Tonic)) return false;
    auto &Dose = Tonic->ConsumableEffectConfig.Effects[0];
    constexpr float Gain = 4.f, Lasts = 12.f;
    Dose.GameplayEffectClass = Buff;
    Dose.SetByCallerMagnitudes = {{GAS_SETBYCALLER_GENERIC, Gain}, {GAS_SETBYCALLER_DURATION, Lasts}};
#if WITH_EDITOR
    FText Problem;
    TestTrue(TEXT("an item can carry a timed stat change"), Tonic->IsValidFragment(Problem));
#endif
    if (!Inventory->SetItemInSlot(2, nullptr) || !PutUseItem(Inventory, TonicDefinition, 2, 1)) return false;
    const auto &PowerStat = UMythicAttributeSet_Offense::GetPowerAttribute();
    const float Weak = ASC->GetNumericAttribute(PowerStat);
    int32 Drunk = 0;
    TestTrue(TEXT("drinking it is held on Mass"), Inventory->TryUseItemInSlot(LocateUse(Inventory, 2, EMythicItemUsePurpose::Utility), Drunk)
        == EMythicInventoryActionResult::Succeeded && Drunk == 1 && CountHeldEffects(*ASC, Buff) == 1 && !CountEngineEffects(*ASC, Buff));
    TestEqual(TEXT("the item supplies the amount"), ASC->GetNumericAttribute(PowerStat), Weak + Gain);
    Clock->Restore(Start + Lasts + 1.);
    World->Tick(LEVELTICK_All, 0.f);
    TestTrue(TEXT("it wears off on time"), !CountHeldEffects(*ASC, Buff) && ASC->GetNumericAttribute(PowerStat) == Weak);
    Clock->Restore(Start, true);
#if WITH_EDITOR
    Dose.GameplayEffectClass = LoadClass<UGameplayEffect>(nullptr, TEXT("/Game/Mythic/GAS/Effects/Runes/GE_Rune_WolfsStride.GE_Rune_WolfsStride_C"));
    TestTrue(TEXT("an effect that never ends is refused by name"), !Tonic->IsValidFragment(Problem) && Problem.ToString().Contains(TEXT("GE_Rune_WolfsStride")));
#endif

    float Meal = 0.f;
    for (const auto &Effect : AppleEffect->GetAllEffectDisplayData()) {
        for (const auto &Modifier : Effect.Modifiers) {
            if (Modifier.Attribute == UMythicAttributeSet_Survival::GetNourishmentChangeAttribute()) Meal += Modifier.Magnitude;
        }
    }
    const auto *Survival = ASC->GetSet<UMythicAttributeSet_Survival>();
    if (!TestTrue(TEXT("the apple advertises a meal"), Survival && Meal > 0.f)) return false;
    auto Hungry = Survival->GetLevels();
    Hungry.Nourishment = 0.f;
    if (!Life->CommitNeeds(Hungry)) return false;
    int32 FoodWrites = 0;
    const auto FoodInput = UMythicAttributeSet_Survival::GetNourishmentChangeAttribute();
    const auto FoodListener = ASC->GetGameplayAttributeValueChangeDelegate(FoodInput).AddLambda(
        [&](const FOnAttributeChangeData &) { ++FoodWrites; });
    int32 Consumed=-1;
    TestEqual(TEXT("tagless shipped Apple really executes canonical use"),Inventory->TryUseItemInSlot(LocateUse(Inventory,0,EMythicItemUsePurpose::Healing),Consumed),EMythicInventoryActionResult::Succeeded);
    ASC->GetGameplayAttributeValueChangeDelegate(FoodInput).Remove(FoodListener);
    TestEqual(TEXT("The shipped meal never writes the GAS input"), FoodWrites, 0);
    TestEqual(TEXT("Apple accepts exactly one unit"),Consumed,1);
    TestNull(TEXT("final Apple unit clears its exact slot"),Inventory->GetItem(0));
    TestEqual(TEXT("the last meal leaves the heal count at zero"), EntryCount(true, AppleDefinition), 0);
    TestEqual(TEXT("the last meal leaves the utility count at zero"), EntryCount(false, AppleDefinition), 0);
    TestTrue(TEXT("Apple's canonical instant heal reaches real life"),Life->GetHealth()>50.f);
    TestTrue(TEXT("The meal grants healing"), ASC->HasMatchingGameplayTag(GAS_BUFF_HEALING));
    TestFalse(TEXT("Eating does not block travel"), ASC->HasMatchingGameplayTag(GAS_STATE_INCOMBAT));
    TestEqual(TEXT("No GAS timer owns recovery"), ASC->GetGameplayEffectCount(Repeat->GameplayEffectClass, nullptr, false), 0);
    TestEqual(TEXT("the same apple supplies the displayed meal once"), Survival->GetNourishment(),
              FMath::Min(Meal, Survival->GetMaxNourishment()), UE_KINDA_SMALL_NUMBER);
    TestEqual(TEXT("no second food balance survives the meal"), Survival->GetNourishmentChange(), 0.f);
    UMythicAttributeSet_Life::SeedHealth(*ASC, 100);
    if (!PutUseItem(Inventory, AppleDefinition, 0, 1)) return false;
    auto Full = Hungry;
    Full.Nourishment = Survival->GetMaxNourishment();
    if (!Life->CommitNeeds(Full)) return false;
    const auto Eat = [&] {
        return Inventory->TryUseItemInSlot(LocateUse(Inventory, 0, EMythicItemUsePurpose::Healing), Consumed);
    };
    TestEqual(TEXT("full health and full food leave the meal alone"), Eat(), EMythicInventoryActionResult::NotUsable);
    TestEqual(TEXT("the unnecessary meal costs nothing"), Consumed, 0);
    if (!Life->CommitNeeds(Hungry)) return false;
    int32 RecoveryQueries = 0;
    ASC->GameplayEffectApplicationQueries.Add(FGameplayEffectApplicationQuery::CreateLambda(
        [&](const FActiveGameplayEffectsContainer &, const FGameplayEffectSpec &Spec) {
            if (Spec.Def == Recovery) ++RecoveryQueries;
            return true;
        }));
    TestEqual(TEXT("the heal key can feed a healthy player"), Eat(), EMythicInventoryActionResult::Succeeded);
    ASC->GameplayEffectApplicationQueries.Pop();
    TestEqual(TEXT("A new immunity check sees the second application exactly once"), RecoveryQueries, 1);
    TestEqual(TEXT("The query cannot split the two meals across systems"),
        ASC->GetGameplayEffectCount(Repeat->GameplayEffectClass, nullptr, false), 0);
    TestEqual(TEXT("eating at full health consumes one unit"), Consumed, 1);
    TestEqual(TEXT("the healthy player receives the same meal"), Survival->GetNourishment(),
              FMath::Min(Meal, Survival->GetMaxNourishment()), UE_KINDA_SMALL_NUMBER);
    TestEqual(TEXT("Draught cannot bypass full-health gate through Inventory purpose"),Inventory->TryUseItemInSlot(LocateUse(Inventory,1,EMythicItemUsePurpose::Inventory),Consumed),EMythicInventoryActionResult::NotUsable);
    TestEqual(TEXT("full-health Draught consumes zero"),Consumed,0);
    TestEqual(TEXT("full-health Draught remains two units"),Potion->GetStacks(),2);
    UMythicAttributeSet_Life::SeedHealth(*ASC, 50);
    const auto Drink = [&] {
        return Inventory->TryUseItemInSlot(LocateUse(Inventory, 1, EMythicItemUsePurpose::Healing), Consumed);
    };
    ASC->GameplayEffectApplicationQueries.Add(FGameplayEffectApplicationQuery::CreateLambda(
        [](const FActiveGameplayEffectsContainer &, const FGameplayEffectSpec &) { return false; }));
    const auto Blocked = Drink();
    ASC->GameplayEffectApplicationQueries.Pop();
    TestEqual(TEXT("Immunity rejects the instant effect"), Blocked, EMythicInventoryActionResult::CommitFailed);
    TestEqual(TEXT("Immunity preserves both doses"), Potion->GetStacks(), 2);
    TestEqual(TEXT("Immunity preserves health"), Life->GetHealth(), 50.f);

    int32 HealingWrites = 0;
    const auto HealInput = UMythicAttributeSet_Life::GetHealingAttribute();
    const auto Monitor = ASC->GetGameplayAttributeValueChangeDelegate(HealInput).AddLambda(
        [&](const FOnAttributeChangeData &) { ++HealingWrites; });
    FMythicAbilityHealResult Receipt;
    int32 Received = 0;
    const auto Capture = ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_HEAL_RECEIVED).AddLambda(
        [&](const FGameplayEventData *Event) {
            ++Received;
            TestTrue(TEXT("The event identifies the actual item"), Event->ContextHandle.GetSourceObject() == PotionEffect);
            if (const auto *Context = FMythicGameplayEffectContext::ExtractEffectContext(Event->ContextHandle)) {
                Receipt = Context->ResolvedHealing;
            }
        });
    const auto Accepted = Drink();
    ASC->GetGameplayAttributeValueChangeDelegate(HealInput).Remove(Monitor);
    ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_HEAL_RECEIVED).Remove(Capture);
    TestEqual(TEXT("Shipped draught succeeds"), Accepted, EMythicInventoryActionResult::Succeeded);
    TestEqual(TEXT("The instant heal never writes the GAS input"), HealingWrites, 0);
    TestEqual(TEXT("One notification reaches the player"), Received, 1);
    const auto Draught = PotionEffect->GetPrimaryEffectDisplayData();
    if (!TestEqual(TEXT("The draught has one amount"), Draught.Modifiers.Num(), 1)) return false;
    TestEqual(TEXT("The offer matches the tooltip"), Receipt.Attempted, Draught.Modifiers[0].Magnitude);
    TestEqual(TEXT("Only missing health fits"), Receipt.Gained, Life->GetHealth() - 50.f);
    TestEqual(TEXT("The excess is available for synergies"), Receipt.Unused, Receipt.Attempted - Receipt.Gained);
    TestEqual(TEXT("Draught accepts exactly one unit"),Consumed,1);
    TestEqual(TEXT("Draught leaves exactly one unit"),Potion->GetStacks(),1);
    TestTrue(TEXT("Draught's instant heal reaches real life"),Life->GetHealth()>50.f);
    auto *Recipe = NewObject<UMythicCookingRecipe>(Game);
    Recipe->NourishSetByCallerTag = GAS_SETBYCALLER_GENERIC;
    Recipe->NourishValue = 12.25f;
    auto *Batch = PutUseItem(Inventory, PotionDefinition, 0, 1, Recipe);
    if (!TestNotNull(TEXT("the station prepares the new batch before routing"), Batch)) return false;
    const auto *Rolled = Batch->GetFragment<UConsumableEffectFragment>();
    if (!TestTrue(TEXT("rolled item remains usable"), Rolled && Inventory->CanUseItemInSlot(0))) return false;
    TestFalse(TEXT("different strengths cannot stack"), Rolled->CanBeStackedWith(PotionEffect));
    const auto Display = Rolled->GetPrimaryEffectDisplayData();
    if (!TestTrue(TEXT("the batch tooltip still shows the heal"), Display.Modifiers.Num() == 1)) return false;
    const float Shown = Display.Modifiers[0].Magnitude;
    const float ExpectedHeal = FMythicCookingCore::QuantizePotency(Recipe->NourishValue * Recipe->ComputePotencyForContext({}));
    TestEqual(TEXT("the batch displays its actual strength"), Shown, ExpectedHeal, UE_KINDA_SMALL_NUMBER);
    TestEqual(TEXT("the wheel distinguishes the two batches"), EntryCount(true, PotionDefinition), 2);
    UMythicAttributeSet_Life::SeedHealth(*ASC, 1.f);
    const float Before = Life->GetHealth();
    TestEqual(TEXT("the separate batch can be used"), Eat(), EMythicInventoryActionResult::Succeeded);
    TestEqual(TEXT("the actual change matches the display"), Life->GetHealth() - Before, Shown, UE_KINDA_SMALL_NUMBER);
    TestEqual(TEXT("the original stack survives unchanged"), Potion->GetStacks(), 1);
    TestEqual(TEXT("only the original remains on the wheel"), EntryCount(true, PotionDefinition), 1);

    const auto Skill = ASC->MakeOutgoingSpec(PotionConfig->Effects[0].GameplayEffectClass, 1.f, ASC->MakeEffectContext());
    if (!TestTrue(TEXT("The same heal can be authored on a skill"), Skill.IsValid())) return false;
    Skill.Data->SetSetByCallerMagnitude(GAS_SETBYCALLER_GENERIC, Shown);
    const float AfterBatch = Life->GetHealth();
    TestTrue(TEXT("The skill resolves without applying a GAS effect"),
        FMythicVitalEffect::TryApplySkill(*ASC, *Skill.Data).Get(false));
    TestEqual(TEXT("The same offer produces the same gain"), Life->GetHealth() - AfterBatch, Shown, UE_KINDA_SMALL_NUMBER);

    int32 Pulses = 0;
    float Restored = 0.f;
    const auto Observe = ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_HEAL_RECEIVED).AddLambda(
        [&](const FGameplayEventData *Event) {
            if (Event && Event->OptionalObject == Recovery) {
                ++Pulses;
                Restored += Event->EventMagnitude;
            }
        });
    ON_SCOPE_EXIT { ASC->GenericGameplayEventCallbacks.FindOrAdd(GAS_EVENT_HEAL_RECEIVED).Remove(Observe); };
    const auto Advance = [&](double At) {
        Clock->Restore(At);
        World->Tick(LEVELTICK_All, 0.f);
    };
    Advance(Start + Duration - Period);
    Life->MarkInCombat();
    const double CombatEnd = Life->GetLifeState().InCombatUntil;
    TestTrue(TEXT("The real combat deadline extends beyond this meal"), CombatEnd > Start + Duration);
    Advance(Start + Duration);
    const int32 ExpectedPulses = FMath::FloorToInt(Duration / Period);
    TestEqual(TEXT("The last payment is due at expiry"), Pulses, ExpectedPulses);
    TestEqual(TEXT("Two meals share each payment"), Restored, ExpectedPulses * Pulse * 2.f);
    TestFalse(TEXT("Recovery expires with its last payment"), ASC->HasMatchingGameplayTag(GAS_BUFF_HEALING));
    TestTrue(TEXT("The hit still prevents travel"), ASC->HasMatchingGameplayTag(GAS_STATE_INCOMBAT));
    Advance(CombatEnd);
    TestFalse(TEXT("Only the hit deadline clears combat"), ASC->HasMatchingGameplayTag(GAS_STATE_INCOMBAT));
    TestEqual(TEXT("No orphaned payment follows expiry"), Pulses, ExpectedPulses);

    if (!Life->CommitNeeds(Hungry) || !PutUseItem(Inventory, AppleDefinition, 0, 1)) return false;
    TestEqual(TEXT("A fresh recovery can start"), Eat(), EMythicInventoryActionResult::Succeeded);
    const int32 AtDetach = Pulses;
    const auto Other = ASC->MakeOutgoingSpec(Repeat->GameplayEffectClass, Repeat->EffectLevel, ASC->MakeEffectContext());
    if (!Other.IsValid()) return false;
    Other.Data->SetSetByCallerMagnitude(Recovery->DurationMagnitude.GetSetByCallerFloat().DataTag, float(Duration));
    Other.Data->SetSetByCallerMagnitude(GAS_SETBYCALLER_GENERIC, Pulse);
    const auto Independent = ASC->ApplyGameplayEffectSpecToSelf(*Other.Data);
    if (!TestTrue(TEXT("Engine and Mass recovery can share the same tag"),
        Independent.IsValid() && ASC->GetTagCount(GAS_BUFF_HEALING) == 2)) return false;
    Life->UninitializeFromAbilitySystem();
    TestTrue(TEXT("Detaching leaves the independent grant intact"),
        ASC->GetTagCount(GAS_BUFF_HEALING) == 1 && ASC->GetActiveGameplayEffect(Independent));
    TestTrue(TEXT("Releasing that grant removes the last tag"),
        ASC->RemoveActiveGameplayEffect(Independent) && !ASC->HasMatchingGameplayTag(GAS_BUFF_HEALING));
    Advance(CombatEnd + Duration);
    TestEqual(TEXT("Detaching cancels every remaining payment"), Pulses, AtDetach);
    return true;
}
#endif
