#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "Misc/AutomationTest.h"
#include "Tests/Itemization/MythicNpcEquipmentFixture.h"
#include "Engine/World.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/NPCs/MythicNpcHusk.h"
#include "EngineUtils.h"
#include "GAS/Executions/MythicDeathRecord.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GameFramework/PlayerState.h"
#include "Itemization/Affixes/MythicItemizationHash.h"
#include "Itemization/Affixes/MythicAffixApplicationComponent.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "Mass/MythicNpcAgent.h"
#include "Itemization/InventoryProviderInterface.h"
#include "Mythic.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Tests/Itemization/MythicNpcPossessionProbe.h"
#include "World/Death/MythicCorpse.h"
#include "GameFramework/Character.h"
#include "GameFramework/GameModeBase.h"
#include "Itemization/Affixes/MythicItemizationDataRegistrySubsystem.h"
#include "Itemization/Inventory/Fragments/Passive/AffixesFragment.h"
#include "Itemization/Inventory/Fragments/Passive/DurabilityFragment.h"
#include "Itemization/Inventory/Fragments/Passive/MythicGemFragment.h"
#include "Itemization/Inventory/Fragments/Passive/SocketsFragment.h"
#include "Itemization/Inventory/Fragments/Passive/TalentFragment.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/MythicItemRoll.h"
#include "Itemization/Inventory/MythicResidentGear.h"
#include "Itemization/ItemizationSubsystem.h"
#include "Itemization/Loot/MythicWorldItem.h"
#include "Itemization/MythicTags_Inventory.h"
#include "Mass/MythicMassSignals.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "Player/MythicPlayerController.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "Settings/MythicCombatSettings.h"
#include "Subsystem/SaveSystem/World/SavedWorldActor.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"

namespace MythicNpcPossessionTests {
AMythicPlayerState *CreateWearer(FAutomationTestBase &Test, UWorld *World) {
    if (!Test.TestTrue(TEXT("Authority game mode"), World && (World->GetAuthGameMode() || World->SetGameMode(FURL())))) return nullptr;
    if (!World->AreActorsInitialized()) World->InitializeActorsForPlay(FURL());
    auto *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto *Controller = World->SpawnActor<AMythicPlayerController>(World->GetAuthGameMode()->PlayerControllerClass);
    if (!Test.TestTrue(TEXT("Authority and resident systems"), Controller && Living && Living->IsSystemActive())) return nullptr;
    auto *Player = Controller->GetPlayerState<AMythicPlayerState>();
    if (!Player) {
        Player = World->SpawnActor<AMythicPlayerState>();
        if (!Test.TestNotNull(TEXT("Player state"), Player)) return nullptr;
        Controller->PlayerState = Player;
        Player->SetOwner(Controller);
    }
    InitializeAbilityTestPlayer(Player, false);
    auto *PlayerAffixes = Player->GetAffixApplicationComponent();
    auto *Inventory = Player->GetEquipmentInventory();
    if (!Test.TestTrue(TEXT("Player equipment"), PlayerAffixes && Inventory && Inventory->InventoryProfile)) return nullptr;
    if (!PlayerAffixes->UActorComponent::IsRegistered()) PlayerAffixes->RegisterComponent();
    Inventory->InitializeSlots();
    return Player;
}

int32 FindSlot(const UMythicInventoryComponent &Inventory, UMythicItemInstance &Item,
        EMythicInventorySlotDomain Domain) {
    for (int32 I = 0; I < Inventory.GetNumSlots(); ++I) {
        const auto &Slot = Inventory.GetAllSlots()[I];
        const bool bFits = Domain == EMythicInventorySlotDomain::Equipment ? Slot.AppliesEquipmentEffects() : Slot.IsEmptyPickupSlot();
        if (bFits && Inventory.CanSlotAcceptItem(I, &Item)) return I;
    }
    return INDEX_NONE;
}

template <class T>
T *Fragment(UMythicItemInstance &Item) {
    for (UItemFragment *Part : Item.GetFragmentsView()) {
        if (auto *Match = Cast<T>(Part)) return Match;
    }
    return nullptr;
}

UMythicItemInstance *CreateGift(UGameInstance &Game, AActor &Owner, uint64 Seed) {
    auto *Factory = Game.GetSubsystem<UMythicItemFactorySubsystem>();
    auto *Catalog = Game.GetSubsystem<UItemizationSubsystem>();
    FMythicCreateItemRequest Request;
    Request.OwningActor = &Owner;
    Request.ServerSeed = Seed;
    for (auto *Definition : Catalog->GetItemDefinitions()) {
        if (!Definition->ItemType.MatchesTag(ITEMIZATION_TYPE_EQUIPMENT_GEAR)
            || !UItemDefinition::GetFragment<UDurabilityFragment>(Definition)) continue;
        if (const auto *Talents = UItemDefinition::GetFragment<UTalentFragment>(Definition)) {
            if (!Talents->TalentBuildData.TalentPool.LoadSynchronous()) return nullptr;
        }
        Request.ItemDefinition = Definition;
        const auto Made = Factory->CreateItemReady(Request);
        if (!Made.IsSuccess()) return nullptr;
        auto *Gift = Made.Item.Get();
        auto *Durability = Fragment<UDurabilityFragment>(*Gift);
        auto *Sockets = Fragment<USocketsFragment>(*Gift);
        const auto *Affixes = Gift->GetFragment<UAffixesFragment>();
        if (Durability && Sockets && Affixes && !Affixes->GetAffixSnapshots().Items.IsEmpty()
            && (Sockets->GetSocketCount() || Sockets->ServerAddSocket())) {
            for (auto *Stone : Catalog->GetItemDefinitions()) {
                const auto *Template = UItemDefinition::GetFragment<UMythicGemFragment>(Stone);
                if (!Template || !FMythicSocketMath::IsGemCompatible(Template->GetGemType(), Sockets->GetSocketColor(0))) continue;
                Request.ItemDefinition = Stone;
                const auto Created = Factory->CreateItemReady(Request);
                if (!Created.IsSuccess()) return nullptr;
                const auto *Gem = Created.Item->GetFragment<UMythicGemFragment>();
                if (!Gem) return nullptr;
                TArray<FRolledAffix> Grants;
                Gem->GetGrantedAffixSnapshots(Grants);
                const bool bSet = Sockets->ServerSocketGem(0, Gem->GetGemType(), Created.Item->GetItemInstanceGuid(), Grants);
                Created.Item->Destroy();
                if (bSet && !Sockets->GetSocketState(0)->SocketedAffixSnapshots.IsEmpty()) {
                    Durability->ServerApplyWear(GetDefault<UMythicCombatSettings>()->ArmorWearPerHit);
                    return Gift;
                }
            }
        }
        Gift->Destroy();
    }
    return nullptr;
}

bool Checkpoint(UMythicPersistentNPCRegistry &Registry) {
    TArray<uint8> Bytes;
    {
        FMemoryWriter Writer(Bytes, true);
        FObjectAndNameAsStringProxyArchive Ar(Writer, false);
        Registry.Serialize(Ar);
        if (Ar.IsError()) return false;
    }
    FMemoryReader Reader(Bytes, true);
    FObjectAndNameAsStringProxyArchive Ar(Reader, false);
    Registry.Serialize(Ar);
    return !Ar.IsError() && Reader.AtEnd();
}

AMythicWorldItem *FindDrop(UWorld &World, int32 &Count, FGuid ItemId = {}) {
    AMythicWorldItem *Drop = nullptr;
    Count = 0;
    for (TActorIterator<AMythicWorldItem> It(&World); It; ++It) {
        if (It->IsPossessionProjection() && !It->IsActorBeingDestroyed() && IsValid(It->ItemInstance)
            && (!ItemId.IsValid() || It->ItemInstance->GetItemInstanceGuid() == ItemId)) {
            Drop = *It;
            ++Count;
        }
    }
    return Drop;
}

bool FGuard::Spawn(UMythicLivingWorldSubsystem &Living, const FVector &Location) {
    auto *Mass = Living.GetWorld()->GetSubsystem<UMassEntitySubsystem>();
    if (!Mass) return false;
    FMythicNpcSpawnRequest Request;
    Request.Location = Location;
    Request.Cell = Living.GetTerritoryGrid()->WorldToCell(Location);
    Request.Role = MythicTestIdentity::GuardRole();
    MythicNpcSpawner::FSpawnPlan Batch;
    if (!MythicNpcSpawner::Resolve(Living, Request, Batch)
        || !MythicNpcSpawner::PrepareSpawn(Living, Request, Batch, NpcRow)) return false;

    auto &Manager = Mass->GetMutableEntityManager();
    const auto Created = MythicNpcSpawner::CreateNpcs(
        Manager, MakeArrayView(&NpcRow, 1), EMythicNpcParts::Debug);
    if (Created.Num() != 1 || !Manager.IsEntityValid(Created[0])) return false;
    Entity = Created[0];
    const MythicNpcSpawner::FAgentSite Site{Entity, Location};
    MythicNpcSpawner::ActivateAgents(Manager, Living, MakeArrayView(&Site, 1));
    return true;
}

UMythicInventoryComponent *FGuard::Admit(UMythicLivingWorldSubsystem &Living, const FVector &Location) {
    if (!Spawn(Living, Location)) return nullptr;
    Actor = MythicTestIdentity::BorrowForEffect(Living, Entity);
    if (!Actor) return nullptr;
    return Actor->GetEquipmentInventory();
}

bool FGuard::Die(UMythicLivingWorldSubsystem &Living, FGuid Incident) const {
    const auto &Identity = NpcRow.Identity;
    FMythicDeathRecord Death(Identity.GetEntityId(), Identity.GetFaction(), Identity.GetRoleTag(), Identity.Cell, false);
    Death.IncidentId = Incident;
    return Death.Publish(Living) && MythicMass::MarkDead(*Living.GetWorld(), Entity, Identity.GetEntityId());
}

#if !UE_BUILD_SHIPPING
bool Ready(UWorld &World) {
    auto *Game = World.GetGameInstance();
    auto *Registry = Game->GetSubsystem<UMythicItemizationDataRegistrySubsystem>();
    auto *Catalog = Game->GetSubsystem<UItemizationSubsystem>();
    auto *Mass = World.GetSubsystem<UMassEntitySubsystem>();
    return Registry && Registry->IsActiveRulesetReady() && Catalog && Catalog->AreItemCreationClosuresPrewarmed()
        && Mass && !Mass->GetEntityManager().IsProcessing();
}

// Compare private replicated state without exposing item, socket or roll identifiers in logs.
FString Proof(const UMythicItemInstance &Item) {
    const auto *Wear = Item.GetFragment<UDurabilityFragment>();
    const auto *Affixes = Item.GetFragment<UAffixesFragment>();
    const auto *Sockets = Item.GetFragment<USocketsFragment>();
    const auto *Gem = Sockets ? Sockets->GetSocketState(0) : nullptr;
    if (!Wear || Wear->GetCurrentDurability() >= Wear->GetMaxDurability() || !Affixes
        || Affixes->GetAffixSnapshots().Items.IsEmpty() || !Gem || !Gem->bFilled
        || !Gem->SourceGemItemGuid.IsValid() || Gem->SocketedAffixSnapshots.IsEmpty()) return {};

    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes, true);
    auto Id = Item.GetItemInstanceGuid();
    auto Durability = Wear->GetCurrentDurability();
    auto Socket = Gem->SocketGuid;
    auto Stone = Gem->SourceGemItemGuid;
    Writer << Id << Durability << Socket << Stone;
    TArray<const FRolledAffix *> Rolls;
    for (const auto &Row : Affixes->GetAffixSnapshots().Items) Rolls.Add(&Row.Affix);
    for (const auto &Row : Gem->SocketedAffixSnapshots) Rolls.Add(&Row);
    Rolls.Sort([](const FRolledAffix &A, const FRolledAffix &B) { return A.RollGuid < B.RollGuid; });
    for (const auto *Roll : Rolls) {
        auto RollId = Roll->RollGuid;
        auto Magnitude = Roll->Magnitude;
        auto Tier = Roll->TierRank;
        Writer << RollId << Magnitude << Tier;
    }
    FSHA256Signature Digest{};
    if (Writer.IsError() || !MythicItemizationHash::Sha256(MakeArrayView(Bytes), Digest)) return {};
    return BytesToHex(Digest.Signature, UE_ARRAY_COUNT(Digest.Signature));
}

void Observe(APlayerController &Player, TSet<FString> &Observed) {
    const auto *Provider = Cast<IInventoryProviderInterface>(&Player);
    if (!Provider || !Player.PlayerState) return;
    for (const auto *Inventory : Provider->GetInventoryView()) {
        if (!IsValid(Inventory)) continue;
        for (const auto &Slot : Inventory->GetAllSlots()) {
            auto *Item = Slot.SlottedItemInstance.Get();
            if (!IsValid(Item) || Item->GetInventoryComponent() != Inventory) continue;
            FString Digest = Proof(*Item);
            if (!Digest.IsEmpty() && !Observed.Contains(Digest)) {
                UE_LOG(Myth, Display, TEXT("MythicPossessionQA received player=%d proof=%s"),
                    Player.PlayerState->GetPlayerId(), *Digest);
                Observed.Add(MoveTemp(Digest));
            }
        }
    }
}

bool Reload(UWorld &World, UMythicLivingWorldSubsystem &Living, const FMythicEntityId &Projection, int32 &WorldBytes) {
    TArray<FSerializedWorldActorData> Actors;
    TArray<uint8> Blob;
    if (!FSerializedWorldActorHelper::SerializeAll(&World, {}, Actors)
        || Actors.ContainsByPredicate([&](const auto &Row) { return Row.ActorId == Projection; })) return false;
    {
        FMemoryWriter Writer(Blob);
        Living.SaveLivingWorld(Writer);
        if (Writer.IsError()) return false;
    }
    WorldBytes = Blob.Num();
    FName Error;
    TArray<FSerializedWorldActorData> Deferred;
    FSerializedWorldActorHelper Restore;
    if (!Restore.PreflightDeserialize(&World, Actors, Error)
        || !Living.PreflightLoadLivingWorld(Blob, Error)
        || !Restore.DeserializeAll(Deferred) || !Deferred.IsEmpty()) return false;
    FMemoryReader Reader(Blob, true);
    Living.LoadLivingWorld(Reader);
    return !Reader.IsError() && Reader.AtEnd();
}

bool RunAuthority(UWorld &World, APlayerController &Observer) {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicNpcPossessionQA);
    const double Started = FPlatformTime::Seconds();
    auto *Game = World.GetGameInstance();
    auto *Living = Game->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto *Registry = Living ? Living->GetPersistentNPCRegistry() : nullptr;
    auto *Player = Cast<AMythicPlayerController>(&Observer);
    if (!Player || !Player->HasAuthority() || !Player->GetPawn() || !Registry) return false;

    const FVector Location = Player->GetPawn()->GetActorLocation();
    FGuard Guard;
    auto *Source = Guard.Admit(*Living, Location);
    if (!Source) return false;
    Source->InitializeSlots();
    UMythicItemInstance *Gift = CreateGift(*Game, *Player);
    UMythicItemInstance *Batch[] = {Gift};
    if (!Gift || !Source->TryInsertItemsIntoEmptyCarriedSlots(Batch)) return false;
    const FGuid ItemId = Gift->GetItemInstanceGuid();
    const FString Expected = Proof(*Gift);
    const auto Id = Guard.NpcRow.Identity.GetEntityId();
    const FGuid Incident = FGuid::NewGuid();
    if (Expected.IsEmpty() || !Guard.Die(*Living, Incident)) return false;

    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto *Body = World.SpawnActor<AMythicCorpse>(AMythicCorpse::StaticClass(), Guard.Actor->GetActorTransform(), Params);
    if (!Body) return false;
    FMythicCorpseIdentity Identity;
    Identity.SourceEntityId = Id;
    Identity.DeathIncidentId = Incident;
    Identity.RoleTag = Guard.NpcRow.Identity.GetRoleTag();
    Body->ServerInitializeFromDeath(Identity, Identity.SourceTier, Guard.Actor->GetActorTransform());
    const bool bCaptured = Body->ServerCaptureBody(*Guard.Actor);
    if (!Body->GetContainerInventory()->TryResetSlots()) return false;
    if (!Living->SettleNpcPossessions(Id, Incident, Location, Source, bCaptured ? Body : nullptr)
        || !Registry->HasPendingPossessions(Id, Incident) || Source->GetNumSlots()) return false;
    Body->ServerPublishLoot();
    if (!Registry->HasPendingPossessions(Id, Incident) || !Body->Destroy()
        || !MythicTestIdentity::ReleaseEffectHost(*Living, Guard.Entity)) return false;
    UE_LOG(Myth, Display, TEXT("MythicPossessionQA escrow captured=%d"), bCaptured);

    Living->RetryNpcPossessions();
    int32 Count = 0;
    auto *Drop = FindDrop(World, Count, ItemId);
    if (!Drop || Count != 1 || Proof(*Drop->ItemInstance) != Expected) return false;
    int32 Bytes = 0;
    if (!Reload(World, *Living, Drop->GetSaveableActorId(), Bytes)
        || !Registry->HasPendingPossessions(Id, Incident) || FindDrop(World, Count, ItemId)) return false;
    UE_LOG(Myth, Display, TEXT("MythicPossessionQA reloaded"));
    Living->RetryNpcPossessions();
    Living->RetryNpcPossessions();
    Drop = FindDrop(World, Count, ItemId);
    if (!Drop || Count != 1 || Proof(*Drop->ItemInstance) != Expected) return false;
    auto *Destination = Player->GetInventoryForWorldItem(Drop);
    auto *Recovered = Drop->ItemInstance;
    if (!Destination || Destination->TryPickupWorldItem(Drop, false) != EMythicInventoryActionResult::Succeeded
        || Recovered->GetInventoryComponent() != Destination || Proof(*Recovered) != Expected
        || Registry->HasPendingPossessions(Id, Incident)) return false;
    Living->RetryNpcPossessions();
    if (FindDrop(World, Count, ItemId)) return false;
    int32 Copies = 0;
    for (auto It = World.GetPlayerControllerIterator(); It; ++It) {
        const auto *Provider = Cast<IInventoryProviderInterface>(It->Get());
        if (!Provider) continue;
        for (const auto *Inventory : Provider->GetInventoryView()) {
            if (!Inventory) continue;
            for (const auto &Slot : Inventory->GetAllSlots()) {
                if (Slot.SlottedItemInstance && Slot.SlottedItemInstance->GetItemInstanceGuid() == ItemId) ++Copies;
            }
        }
    }
    if (Copies != 1) return false;
    UE_LOG(Myth, Display, TEXT("MythicPossessionQA committed proof=%s bytes=%d elapsed_ms=%.3f"),
        *Expected, Bytes, (FPlatformTime::Seconds() - Started) * 1000.);
    return true;
}
#endif

bool MatchesIssue(const FMythicItemRoll &Roll, const UMythicItemInstance &Item) {
    if (Roll.Id != Item.GetItemInstanceGuid() || Roll.Definition.Get() != Item.GetItemDefinition()
        || Roll.Quantity != Item.GetStacks() || Roll.Level != Item.GetItemLevel() || Roll.Tags != Item.GetItemTags()) return false;
    const auto *Wear = Item.GetFragment<UDurabilityFragment>();
    const auto *Affixes = Item.GetFragment<UAffixesFragment>();
    const auto *Sockets = Item.GetFragment<USocketsFragment>();
    const auto *Talents = Item.GetFragment<UTalentFragment>();
    if ((Wear ? Wear->GetCurrentDurability() : 0) != Roll.Durability
        || (Affixes ? Affixes->GetAffixSnapshots().Items.Num() : 0) != Roll.Affixes.Num()
        || (Sockets ? Sockets->GetSocketCount() : 0) != Roll.Sockets.Num()
        || (Talents ? Talents->TalentRuntimeReplicatedData.RolledTalents.Num() : 0) != Roll.Talents.Num()) return false;
    for (int32 I = 0; I < Roll.Affixes.Num(); ++I) {
        const auto &Actual = Affixes->GetAffixSnapshots().Items[I].Affix;
        if (Roll.Affixes[I].RollGuid != Actual.RollGuid || Roll.Affixes[I].Magnitude != Actual.Magnitude) return false;
    }
    for (int32 I = 0; I < Roll.Sockets.Num(); ++I) {
        if (Roll.Sockets[I].SocketGuid != Sockets->GetSocketState(I)->SocketGuid) return false;
    }
    for (int32 I = 0; I < Roll.Talents.Num(); ++I) {
        const auto &Actual = Talents->TalentRuntimeReplicatedData.RolledTalents[I];
        const auto &Expected = Roll.Talents[I];
        if (Expected.TalentDef != Actual.TalentDef || !(Expected == Actual) || Expected.Progress.Num() != Actual.Progress.Num()) return false;
        for (int32 J = 0; J < Expected.Progress.Num(); ++J) {
            const auto &Before = Expected.Progress[J];
            const auto &After = Actual.Progress[J];
            if (Before.Event != After.Event || Before.Count != After.Count || Before.ReadyAt != After.ReadyAt) return false;
        }
    }
    return true;
}

bool RecoverIssuedGear(FAutomationTestBase &Test, UMythicLivingWorldSubsystem &Living,
        UMythicInventoryComponent &Destination, const FVector &Location) {
    auto &World = *Living.GetWorld();
    auto &Registry = *Living.GetPersistentNPCRegistry();
    auto &Manager = World.GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
    FGuard Guard;
    if (!Guard.Spawn(Living, Location)) return false;
    const auto Id = Guard.NpcRow.Identity.GetEntityId();
    const FMythicStrikeTarget Target{Guard.Entity, Id};
    if (!Living.MassCombat().CanReceive(Manager, Target)) return false;
    const auto *Record = Registry.FindNpcInventory(Id);
    if (!Record || !Record->Gear || !Record->InventorySnapshot.IsEmpty() || Living.FindHusk(Guard.Entity)) return false;
    const auto Weapon = Record->Gear->WeaponId;
    Record->Gear->Wear(true, GetDefault<UMythicCombatSettings>()->WeaponWearPerHit);
    if (!Registry.CommitEquipment(Id, true) || Record->Gear || !Record->InventorySnapshot.IsEmpty()
        || !Living.MassCombat().CanReceive(Manager, Target) || !Record->Gear || Weapon != Record->Gear->WeaponId) return false;
    TMap<FGuid, FMythicItemRoll> Expected;
    for (const auto &Entry : Record->Possessions) {
        if (!Entry.Issued) return false;
        if (Entry.Issued->bCanPlayerTake) Expected.Add(Entry.Issued->Roll.Id, Entry.Issued->Roll);
    }
    const auto Incident = FGuid::NewGuid();
    if (!Expected.Contains(Weapon) || !Guard.Die(Living, Incident)
        || !Living.SettleNpcPossessions(Id, Incident, Location, nullptr, nullptr)
        || !Checkpoint(Registry)) return false;
    Test.AddInfo(FString::Printf(TEXT("Items carried through a Mass death and checkpoint: %d"), Expected.Num()));
    while (!Expected.IsEmpty()) {
        Living.RetryNpcPossessions();
        int32 Count;
        auto *Drop = FindDrop(World, Count);
        if (Count != 1 || !Drop || !Drop->ItemInstance) return false;
        const auto Key = Drop->ItemInstance->GetItemInstanceGuid();
        const auto *Roll = Expected.Find(Key);
        if (!Roll || !MatchesIssue(*Roll, *Drop->ItemInstance)
            || Destination.TryPickupWorldItem(Drop, false) != EMythicInventoryActionResult::Succeeded) return false;
        Expected.Remove(Key);
    }
    return !Registry.HasPendingPossessions(Id, Incident);
}

void Exercise(FAutomationTestBase &Test, UGameInstance &Game) {
    auto *World = Game.GetWorld();
    auto *Living = Game.GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto *Registry = Living ? Living->GetPersistentNPCRegistry() : nullptr;
    if (!Test.TestTrue(TEXT("shipped authority world"), World && Registry && Living->GetTerritoryGrid()
        && World->SetGameMode(FURL()))) return;
    if (!World->AreActorsInitialized()) World->InitializeActorsForPlay(FURL());
    auto *Player = World->SpawnActor<AMythicPlayerController>(World->GetAuthGameMode()->PlayerControllerClass);
    auto *Pawn = World->SpawnActor<ACharacter>();
    if (!Test.TestTrue(TEXT("authority, controller, pawn and active world simulation"),
        World->GetGameState() && Player && Pawn && Player->HasAuthority() && Living->IsSystemActive())) return;
    Player->Possess(Pawn);
    auto *Destination = Player->GetInventoryComponent();
    const FVector Location = Pawn->GetActorLocation();
    FGuard First;
    auto *Source = First.Admit(*Living, Location);
    if (!Test.TestTrue(TEXT("Mass guard has a real inventory and starting kit"), Source && Source->GetNumSlots()
        && Source->GetAllSlots().ContainsByPredicate([](const auto &Slot) { return Slot.SlottedItemInstance != nullptr; }))) return;
    Source->InitializeSlots();
    auto *Gift = CreateGift(Game, *Player);
    UMythicItemInstance *Gifts[] = {Gift};
    if (!Test.TestTrue(TEXT("real affixed, socketed gear fits the guard's inventory"),
        Destination && Destination->InventoryProfile && Gift && Source->TryInsertItemsIntoEmptyCarriedSlots(Gifts))) return;
    const auto Guid = Gift->GetItemInstanceGuid();
    const auto Roll = Gift->GetFragment<UAffixesFragment>()->GetAffixSnapshots().Items[0].Affix.RollGuid;
    const auto *Socket = Gift->GetFragment<USocketsFragment>()->GetSocketState(0);
    const auto GemRoll = Socket->SocketedAffixSnapshots[0].RollGuid;
    const auto SocketId = Socket->SocketGuid;
    const auto StoneId = Socket->SourceGemItemGuid;
    const auto *Durability = Gift->GetFragment<UDurabilityFragment>();
    const int32 Wear = Durability->GetCurrentDurability();
    Test.TestTrue(TEXT("the item paid real wear"), Wear < Durability->GetMaxDurability());

    const FGuid Incident = FGuid::NewGuid();
    const auto Victim = First.NpcRow.Identity.GetEntityId();
    if (!Test.TestTrue(TEXT("the same guard has a terminal identity and Mass tag"), First.Die(*Living, Incident))) return;
    Registry->DiscardTemporaryNpcInventory(Victim);
    Test.TestFalse(TEXT("a different inventory cannot claim this death"),
        Living->SettleNpcPossessions(Victim, Incident, Location, Destination, nullptr));
    Test.TestFalse(TEXT("pooling cannot destroy unrecorded live items"), First.Actor->GetEquipment().Archive());
    if (!Test.TestTrue(TEXT("missing body retains the exact items"),
        Living->SettleNpcPossessions(Victim, Incident, Location, Source, nullptr) && !Source->GetNumSlots()
        && Registry->HasPendingPossessions(Victim, Incident))) return;
    Test.TestFalse(TEXT("repeating the same death cannot admit a second delivery"),
        Living->SettleNpcPossessions(Victim, Incident, Location, Source, nullptr));
    if (!Test.TestTrue(TEXT("the body returns to the normal pool"),
        MythicTestIdentity::ReleaseEffectHost(*Living, First.Entity))) return;
    Test.TestFalse(TEXT("a second death cannot overwrite escrow"),
        Living->SettleNpcPossessions(Victim, FGuid::NewGuid(), Location, nullptr, nullptr));
    if (!Test.TestTrue(TEXT("reloading discarded the temporary profile and retained only the pending receipt"),
        Checkpoint(*Registry) && !Registry->FindNpcInventory(Victim) && Registry->HasPendingPossessions(Victim, Incident))) return;

    Living->RetryNpcPossessions();
    Living->RetryNpcPossessions();
    int32 Count;
    auto *Drop = FindDrop(*World, Count);
    if (!Test.TestTrue(TEXT("one local offer after repeated attempts"), Count == 1 && Drop && Drop->ItemInstance
        && Drop->ItemInstance->GetItemInstanceGuid() == Guid)) return;
    const FMythicEntityId DropId = Drop->GetSaveableActorId();
    TArray<FSerializedWorldActorData> Actors;
    Test.TestTrue(TEXT("the world actor save never duplicates goods held by Identity"),
        FSerializedWorldActorHelper::SerializeAll(World, {}, Actors)
        && !Actors.ContainsByPredicate([&](const auto &Row) { return Row.ActorId == DropId; }));
    if (!Test.TestTrue(TEXT("closed inventory rejects the complete item"), Destination->TryResetSlots()
        && Destination->TryPickupWorldItem(Drop, false) == EMythicInventoryActionResult::InventoryFull
        && IsValid(Drop) && Registry->HasPendingPossessions(Victim, Incident))) return;
    if (!Test.TestTrue(TEXT("checkpoint while on the ground"), Checkpoint(*Registry))) return;
    Drop->Destroy();
    Living->RetryNpcPossessions();
    Drop = FindDrop(*World, Count);
    Destination->InitializeSlots();
    if (!Test.TestTrue(TEXT("relevant cell recovers an evicted projection"),
        Count == 1 && Drop && Drop->ItemInstance && Drop->ItemInstance->GetItemInstanceGuid() == Guid)) return;
    auto *Recovered = Drop->ItemInstance;
    if (!Test.TestTrue(TEXT("an approved pickup transfers the exact instance"),
        Destination->TryPickupWorldItem(Drop, false) == EMythicInventoryActionResult::Succeeded
        && Recovered->GetInventoryComponent() == Destination && Recovered->GetItemInstanceGuid() == Guid)) return;
    const auto *RestoredWear = Recovered->GetFragment<UDurabilityFragment>();
    const auto *Affixes = Recovered->GetFragment<UAffixesFragment>();
    const auto *Sockets = Recovered->GetFragment<USocketsFragment>();
    const auto *Gem = Sockets ? Sockets->GetSocketState(0) : nullptr;
    Test.TestTrue(TEXT("wear survived"), RestoredWear && RestoredWear->GetCurrentDurability() == Wear);
    Test.TestTrue(TEXT("original affix roll survived"), Affixes && !Affixes->GetAffixSnapshots().Items.IsEmpty()
        && Affixes->GetAffixSnapshots().Items[0].Affix.RollGuid == Roll);
    Test.TestTrue(TEXT("original socket and gem identities survived"), Gem
        && Gem->SocketGuid == SocketId && Gem->SourceGemItemGuid == StoneId);
    Test.TestTrue(TEXT("original socket roll survived"), Gem && !Gem->SocketedAffixSnapshots.IsEmpty()
        && Gem->SocketedAffixSnapshots[0].RollGuid == GemRoll);
    Test.TestTrue(TEXT("committed receipt stays consumed"), Checkpoint(*Registry) && !Registry->HasPendingPossessions(Victim, Incident));
    Living->RetryNpcPossessions();
    Test.TestNull(TEXT("no replacement projection after pickup"), FindDrop(*World, Count));

    const FGuid OtherIncident = FGuid::NewGuid();
    FGuard Second;
    Source = Second.Admit(*Living, Location);
    if (!Test.TestTrue(TEXT("next Mass guard receives a clean inventory"), Source
        && !Source->GetAllSlots().ContainsByPredicate([&](const auto &Slot) {
            return Slot.SlottedItemInstance && Slot.SlottedItemInstance->GetItemInstanceGuid() == Guid;
        }))) return;
    Test.TestTrue(TEXT("the same GAS husk is reused"), Second.Actor == First.Actor);
    const auto Other = Second.NpcRow.Identity.GetEntityId();
    Source->InitializeSlots();
    UMythicItemInstance *Transferred[] = {Recovered};
    if (!Test.TestTrue(TEXT("the next resident now owns the same physical gift"),
        Source->TryInsertItemsIntoEmptyCarriedSlots(Transferred, true))) return;
    if (!Test.TestTrue(TEXT("an archived resident can die after the live profile has retired"),
        MythicTestIdentity::ReleaseEffectHost(*Living, Second.Entity) && Second.Die(*Living, OtherIncident)
        && Living->SettleNpcPossessions(Other, OtherIncident, Location, nullptr, nullptr)
        && Checkpoint(*Registry))) return;
    Living->RetryNpcPossessions();
    Drop = FindDrop(*World, Count);
    Test.TestTrue(TEXT("the archived snapshot wins over the initial resident kit"),
        Count == 1 && Drop && Drop->ItemInstance && Drop->ItemInstance->GetItemInstanceGuid() == Guid
        && Destination->TryPickupWorldItem(Drop, false) == EMythicInventoryActionResult::Succeeded
        && !Registry->HasPendingPossessions(Other, OtherIncident));
    Test.TestTrue(TEXT("A Mass guard drops the same rolled equipment after a checkpoint"),
        RecoverIssuedGear(Test, *Living, *Destination, Location));
}

}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicNpcPossessionTest, "Mythic.Itemization.Inventory.NpcPossessions",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMythicNpcPossessionTest::RunTest(const FString &) {
    ADD_LATENT_AUTOMATION_COMMAND(MythicNpcPossessionTests::FWaitForCatalog(*this, MythicNpcPossessionTests::Exercise));
    return true;
}
#endif
