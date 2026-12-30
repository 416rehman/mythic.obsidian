#include "World/Death/MythicCorpses.h"

#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "AI/Cognition/CognitiveTypes.h"
#include "Algo/AnyOf.h"
#include "Engine/World.h"
#include "GAS/Combat/MythicMassCombat.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/WorldSettings.h"
#include "GAS/Life/MythicLifeComponent.h"
#include "Interaction/ContextActions/MythicContextActionDefinition.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Interaction/WorldActions/MythicParticipant.h"
#include "Itemization/Inventory/InventoryProfile.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicItemFactorySubsystem.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/MythicLootSettings.h"
#include "Itemization/Storage/MythicWorldStorage.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicNpcAgent.h"
#include "MassCommandBuffer.h"
#include "MassCommands.h"
#include "MassEntitySubsystem.h"
#include "MassEntityView.h"
#include "Mythic.h"
#include "Player/Proficiency/ProficiencyDefinition.h"
#include "Replication/MythicNpcReplication.h"
#include "Settings/MythicDecisionSettings.h"
#include "Settings/MythicPopulationSettings.h"
#include "Settings/MythicValuesSettings.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "Utility/MythicArchive.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Death/MythicCorpseConfig.h"
#include "World/Death/MythicCorpseContainer.h"
#include "World/Death/MythicCorpseIdentity.h"
#include "World/Death/MythicGraves.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/Hunting/MythicTags_Hunting.h"
#include "World/Influence/MythicInfluenceSubsystem.h"
#include "World/Influence/MythicTags_Influence.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/Factions/MythicKindRelations.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"
#include "World/LivingWorld/NPCGeneration/MythicNpcKindDefinition.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Senses/MythicSigns.h"
#include "World/LivingWorld/Senses/MythicTags_Senses.h"
#include "World/LivingWorld/Social/MythicNpcMinds.h"
#include "World/LivingWorld/Spawn/MythicPlacement.h"
#include "World/LivingWorld/Territory/TerritoryGrid.h"
#include "World/Sites/MythicWorldSites.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicCorpses)

namespace {
void VisitKill(FArchive& Ar, FMythicKillContext& Kill) {
    uint8 bCritical = Kill.bCriticalKill;
    Ar << bCritical << Kill.OverkillFraction << Kill.HitsTaken;
    if (bCritical > 1 || !FMath::IsFinite(Kill.OverkillFraction) || Kill.HitsTaken < 0) Ar.SetError();
    Kill.bCriticalKill = bCritical != 0;
    TArray<FGameplayTag> Causes;
    Kill.CauseTags.GetGameplayTagArray(Causes);
    MythicArchive::VisitRows(Ar, Causes, sizeof(int32), [&Ar](FGameplayTag& Cause) { MythicArchive::VisitTag(Ar, Cause); });
    if (Ar.IsLoading()) Kill.CauseTags = FGameplayTagContainer::CreateFromArray(Causes);
}

void VisitFlag(FArchive& Ar, bool& bFlag) {
    uint8 Value = bFlag;
    Ar << Value;
    if (Value > 1) Ar.SetError();
    bFlag = Value != 0;
}

void VisitHarvest(FArchive& Ar, FMythicSkinningProgress& Harvest, bool& bSkinned) {
    uint8 Skinned = bSkinned;
    auto Quality = static_cast<uint8>(Harvest.Quality);
    Ar << Skinned << Harvest.Row << Harvest.UnitsLeft << Harvest.HuntingLevel << Quality;
    if (Skinned > 1 || Harvest.Row < 0 || Harvest.UnitsLeft < 0 || Harvest.HuntingLevel < 0
        || !StaticEnum<EMythicYieldQuality>()->IsValidEnumValue(Quality)) {
        Ar.SetError();
        return;
    }
    bSkinned = Skinned != 0;
    Harvest.Quality = static_cast<EMythicYieldQuality>(Quality);
}

void VisitLook(FArchive& Ar, FMythicNpcFrame& Look) {
    auto Location = FVector(Look.Motion.Location);
    auto Rig = static_cast<uint8>(Look.Rig);
    MythicArchive::VisitName(Ar, Look.PublicIdentity);
    Ar << Location << Look.Motion.Yaw << Look.Motion.Pitch << Look.Motion.Roll << Look.AnchorHeight << Look.ContactRadius
        << Look.Scale << Rig << Look.Coat << Look.Phase;
    MythicArchive::VisitName(Ar, Look.Outfit.Frame);
    auto& Body = Look.Outfit.Body;
    Ar << Body.BodyMassIndex << Body.Muscle << Body.Belly << Body.Hips;
    for (const auto Slider : MythicBodyShape::FigureSliders) Ar << Body.*Slider;
    for (const auto Slider : MythicBodyShape::FaceSliders) Ar << Body.*Slider;
    for (const auto Slider : MythicBodyShape::PoseAndToneSliders) Ar << Body.*Slider;
    // Every name is saved at least as its length.
    MythicArchive::VisitRows(Ar, Look.Outfit.Parts, 2 * sizeof(int32), [&Ar](FMythicAppearancePartState& Part) {
        MythicArchive::VisitName(Ar, Part.Part);
        MythicArchive::VisitRows(Ar, Part.Colors, 2 * sizeof(int32), [&Ar](FMythicAppearanceColor& Color) {
            MythicArchive::VisitName(Ar, Color.Channel);
            MythicArchive::VisitName(Ar, Color.Palette);
        });
    });
    if (Ar.IsError() || Location.ContainsNaN() || Look.Scale.ContainsNaN() || !Body.IsValid() || !StaticEnum<EMythicNpcRig>()->IsValidEnumValue(Rig)
        || Look.Outfit.Parts.Num() > MythicAppearanceLimits::Parts) {
        Ar.SetError();
        return;
    }
    Look.Motion.Location = Location;
    Look.Rig = static_cast<EMythicNpcRig>(Rig);
}
}

FVector UMythicCorpses::FRecord::GetLocation() const {
    return Look->Motion.Location;
}

UMythicCorpses* UMythicCorpses::Find(const UWorld* World) {
    const auto* Living = World ? World->GetSubsystem<UMythicLivingWorldSubsystem>() : nullptr;
    return Living ? Living->GetCorpses() : nullptr;
}

void UMythicCorpses::Initialize(UMythicLivingWorldSubsystem& InLiving) {
    Living = &InLiving;
    Settings = NewObject<UMythicCorpseSettings>(this);
    Settings->OpenAction = FMythicCorpseConfig::Get().SearchAction.LoadSynchronous();
    Settings->SkinAction = FMythicCorpseConfig::Get().SkinAction.LoadSynchronous();
    Settings->FeedAction = FMythicCorpseConfig::Get().FeedAction.LoadSynchronous();
    Settings->Slots = FMythicCorpseConfig::Get().Slots.LoadSynchronous();
    Settings->Reach = FMythicCorpseConfig::Get().Reach;
    Living->GetStorage()->OnPutAway.AddUObject(this, &ThisClass::HandlePutAway);
}

void UMythicCorpses::Stop() {
    UMythicClockSubsystem::CancelHandle(GetWorld(), DecayHandle);
    UMythicClockSubsystem::CancelHandle(GetWorld(), ScentHandle);
    Records.Reset();
    if (auto* World = UMythicInfluenceSubsystem::Find(GetWorld())) {
        for (auto& [Id, Current] : Spreads) World->Remove(Current.Areas);
    }
    Spreads.Reset();
}

bool UMythicCorpses::Lay(const FMythicCorpseIdentity& Identity, FMassEntityHandle Dying, const FTransform& Pose,
    const FVector& Velocity, const FMythicLethalBodyImpact& Impact) {
    auto& World = *GetWorld();
    auto* Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
    auto& Manager = World.GetSubsystemChecked<UMassEntitySubsystem>()->GetMutableEntityManager();
    const auto* Seen = Views ? Views->Find(Dying) : nullptr;
    FMythicNpcView View;
    if (Seen) View = *Seen;
    else if (!Views || !Views->DescribeNpc(Manager, *Living, Dying, View)) return false;

    auto& Look = View.Frame;
    if (!Look.IsCharacter()) return false;
    const double Now = UMythicClockSubsystem::Now(World);
    const FTransform Standing = Seen ? Seen->Sample(Now) : View.MeshOffset * Pose;
    FVector Place = Standing.GetLocation();
    FVector Up = FVector::UpVector;
    FHitResult Ground;
    const FVector Top = Place + FVector::UpVector * Look.ContactHalfHeight;
    const FVector Bottom(Place.X, Place.Y, World.GetWorldSettings()->KillZ);
    if (World.LineTraceSingleByObjectType(Ground, Top, Bottom, ECC_WorldStatic, FCollisionQueryParams(SCENE_QUERY_STAT(MythicCorpseRest)))) {
        Place = Ground.ImpactPoint;
        Up = Ground.ImpactNormal;
    }
    const float Heading = Standing.Rotator().Yaw;
    const FQuat Facing = FQuat::FindBetweenNormals(FVector::UpVector, Up) * FQuat(FRotator(0., Heading, 0.));

    Look.Presentation = EMythicMassPresentation::Body;
    Look.Vitality = 0;
    Look.Walk = 0;
    Look.Run = 0;
    Look.Motion = {};
    Look.Motion.Location = Place.GridSnap(0.1);
    Look.Motion.Face(Facing.Rotator());
    if (!Look.Events.HasKind(EMythicMassRowEventKind::Death)) {
        const FMythicMassRowEvent Death{Look.Events.LatestSequence() + 1, float(World.GetTimeSeconds()), 0.f, EMythicMassRowEventKind::Death, 0};
        Look.Events.Push(Death, UMythicPopulationSettings::Get().LayersFor(Look.Rig).MaxEventsPerRow);
    }
    // A lying body is as thick as its capsule is wide, and it can fall to any side.
    Look.AnchorHeight = static_cast<uint16>(FMath::RoundToInt(Look.ContactRadius + FMythicCorpseConfig::Get().PromptClearance));
    Look.ContactRadius += Look.ContactHalfHeight;
    Look.ContactHalfHeight = 0;
    if (Look.Rig == EMythicNpcRig::Modular) {
        const uint32 Seed = HashCombineFast(GetTypeHash(Identity.DeathIncidentId), GetTypeHash(Identity.SourceEntityId)) | 1u;
        const float Mass = FMythicCorpseConfig::Get().Throw.MassOf(Look.Scale.Z, Look.Outfit.Body.BodyMassIndex);
        Look.Fall = FMythicCorpseMotion::Resolve(Impact, Velocity, Pose.GetRotation().GetForwardVector(), Mass, Seed, FMythicCorpseConfig::Get().Throw);
    }

    const auto& Id = Identity.SourceEntityId;
    Remove(Id);
    FRecord Record;
    Record.Incident = Identity.DeathIncidentId;
    Record.Kind = Identity.SourceKind;
    Record.Role = Identity.RoleTag;
    Record.Faction = Identity.Faction;
    Record.Tier = Identity.SourceTier;
    Record.KillContext = Identity.KillContext;
    Record.DiedAt = Now;
    Record.Look = MakeShared<FMythicNpcFrame>(MoveTemp(Look));
    Records.Add(Id, MoveTemp(Record));
    if (!AddSite(Id)) {
        Records.Remove(Id);
        return false;
    }
    Spread(Id);
    ScheduleDecay();
    if (Manager.RequiresDeferredCommands()) {
        Manager.Defer().PushCommand<FMassDeferredCreateCommand>([Sites = MakeWeakObjectPtr(Living->GetSites()), Id](FMassEntityManager& Rows) {
            if (Sites.IsValid()) Sites->Show(Rows, Id);
        });
    } else {
        Living->GetSites()->Show(Manager, Id);
    }
    return true;
}

bool UMythicCorpses::AddSite(const FMythicEntityId& Id) {
    const auto& Record = Records.FindChecked(Id);
    FMythicWorldSite Site;
    Site.Pose = Record.Look->Pose();
    Site.Identity = Record.Look->Cover();
    Site.Anchor = Record.GetLocation() + FVector::UpVector * Record.Look->AnchorHeight;
    Site.Provider = this;
    Site.Settings = Settings;
    Site.Body = Record.Look;
    Site.bEmpty = IsEmpty(Id);
    return Living->GetSites()->Add(Id, MoveTemp(Site));
}

void UMythicCorpses::HandlePutAway(const FMythicEntityId& Id) {
    if (Records.Contains(Id) && IsEmpty(Id)) Living->GetSites()->MarkEmpty(Id);
}

void UMythicCorpses::Remove(const FMythicEntityId& Id) {
    const auto* Record = Records.Find(Id);
    if (!Record) return;
    auto* Registry = Living->GetPersistentNPCRegistry();
    if (Registry && Registry->HasPendingPossessions(Id, Record->Incident)) Registry->CompletePossessions(Id);
    Records.Remove(Id);
    Spread(Id);
    Living->GetStorage()->Close(Id);
    Living->GetStorage()->Forget(Id);
    Living->GetSites()->Remove(Id);
    Living->GetGraves()->PlaceStone(Id);
}

const UMythicCorpses::FRecord* UMythicCorpses::Find(const FMythicEntityId& Id, const FGuid& Incident) const {
    const auto* Record = Records.Find(Id);
    return Record && Record->Incident == Incident ? Record : nullptr;
}

FMythicEntityId UMythicCorpses::FindNearest(const FVector& Location, double Reach) const {
    FMythicEntityId Nearest;
    double Closest = FMath::Square(Reach);
    for (const auto& [Id, Record] : Records) {
        const double Distance = FVector::DistSquared(Record.GetLocation(), Location);
        if (Distance > Closest) continue;
        Closest = Distance;
        Nearest = Id;
    }
    return Nearest;
}

EMythicDecompStage UMythicCorpses::GetStage(const FRecord& Record) const {
    return FMythicCorpseRules::StageForAge(UMythicClockSubsystem::Now(*GetWorld()) - Record.DiedAt, FMythicCorpseConfig::Get().StageAges);
}

bool UMythicCorpses::HasGoods(const FMythicEntityId& Id) const {
    const auto* Record = Records.Find(Id);
    if (!Record) return false;
    const auto* Registry = Living->GetPersistentNPCRegistry();
    return (Registry && Registry->HasPendingPossessions(Id, Record->Incident)) || !Living->GetStorage()->IsEmpty(Id)
        || (Record->bSkinned && FindYield(*Record));
}

bool UMythicCorpses::CanSkin(const FMythicEntityId& Id) const {
    const auto* Record = Records.Find(Id);
    return Record && !Record->bSkinned && FindYield(*Record) && !HasGoods(Id);
}

void UMythicCorpses::Fill(const FMythicEntityId& Id, UMythicContainerInventory& Goods) {
    auto* Record = Records.Find(Id);
    if (!Record) return;
    Living->DeliverNpcPossessions(Id, Record->Incident, Goods);
    if (Goods.IsEmpty() && Record->bSkinned && FindYield(*Record)) FillHides(*Record, Goods);
}

const FMythicNpcHarvestYield* UMythicCorpses::FindYield(const FRecord& Record) const {
    const auto* Kind = Living->FindKind(Record.Kind);
    const bool bLeft = Kind && Kind->Profile.HarvestYields.IsValidIndex(Record.Harvest.Row) && (Record.Eaten <= 0.f || Record.Eaten < MeasureFlesh(Record));
    return bLeft ? &Kind->Profile.HarvestYields[Record.Harvest.Row] : nullptr;
}

float UMythicCorpses::MeasureFlesh(const FRecord& Record) const {
    const auto* Kind = Living->FindKind(Record.Kind);
    if (!Kind || !Record.Look) return 0.f;
    const FVector Size = FVector(Record.Look->Scale) * FVector(Kind->Body.Radius, Kind->Body.Radius, 2.f * Kind->Body.HalfHeight);
    const double Liters = UE_DOUBLE_PI * Size.X * Size.Y * Size.Z / 1000.;
    return static_cast<float>(Liters) * FMythicCorpseConfig::Get().NourishmentPerLiter;
}

float UMythicCorpses::FindFlesh(const FRecord& Record) const {
    return GetStage(Record) == EMythicDecompStage::Skeletal ? 0.f : FMath::Max(0.f, MeasureFlesh(Record) - Record.Eaten);
}

float UMythicCorpses::Eat(const FMythicEntityId& Id, float Nourishment) {
    auto* Record = Records.Find(Id);
    if (!Record) return 0.f;
    const float Bite = FMath::Min(Nourishment, FindFlesh(*Record));
    Record->Eaten += Bite;
    if (IsEmpty(Id)) Living->GetSites()->MarkEmpty(Id);
    return Bite;
}

bool UMythicCorpses::Feeds(const FMythicParticipant& User, const FRecord& Record) const {
    const auto& Relations = Living->GetKindRelations();
    const auto Kind = Relations.Find(MythicCurrency::ResolveKind(*GetWorld(), User.GetId()));
    return !User.HasHands() && Relations.Get(Kind, Relations.Find(Record.Kind)).Predation > 0.f;
}

void UMythicCorpses::DrawPredators() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicCorpses_DrawPredators);
    struct FScent {
        FMythicEntityId Id;
        FVector Place;
        FMythicKindId Kind;
        double Reach = 0.;
    };
    TArray<FScent, TInlineAllocator<16>> Scents;
    const auto& Relations = Living->GetKindRelations();
    for (const auto& [Id, Record] : Records) {
        if (FindFlesh(Record) <= 0.f) continue;
        double Reach = 0.;
        for (const auto& Influence : FMythicCorpseConfig::Get().Influences) {
            if (Influence.Tag == TAG_Influence_Carrion) Reach = Influence.Radius * FMath::Min(1.f, Influence.ReadStrength(GetStage(Record)));
        }
        if (Reach > 0.) Scents.Add({Id, Record.GetLocation(), Relations.Find(Record.Kind), Reach});
    }
    auto& World = *GetWorld();
    const auto* Views = World.GetSubsystem<UMythicNpcReplicationSubsystem>();
    auto* Brain = World.GetSubsystem<UMythicCognitiveBrainSubsystem>();
    if (Scents.IsEmpty() || !Views || !Brain) return;
    const auto& Manager = World.GetSubsystem<UMassEntitySubsystem>()->GetEntityManager();
    const double Now = UMythicClockSubsystem::Now(World);
    for (const auto& Row : Views->GetBriefs()) {
        const auto Smells = [&Row](const FScent& Scent) { return FVector::DistSquaredXY(Row.Location, Scent.Place) <= FMath::Square(Scent.Reach); };
        if (!Row.bCharacter || !Algo::AnyOf(Scents, Smells)) continue;
        const auto View = FMassEntityView::TryMakeView(Manager, Row.Entity);
        if (!View.IsSet()) continue;
        const auto& Identity = View.GetFragmentData<FMythicIdentityFragment>();
        const auto Kind = Relations.Find(Identity.GetKindTag());
        float Hunger = 0.f, Thirst = 0.f;
        if (!Relations.Hunts(Kind) || !Living->ReadNpcNeeds(View, Identity.GetEntityId(), Now, Hunger, Thirst)
            || Hunger < UMythicDecisionSettings::Get().Errands.MealHunger) continue;
        const FScent* Best = nullptr;
        for (const auto& Scent : Scents) {
            if (!Smells(Scent) || Relations.Get(Kind, Scent.Kind).Predation <= 0.f) continue;
            if (!Best || FVector::DistSquaredXY(Row.Location, Scent.Place) < FVector::DistSquaredXY(Row.Location, Best->Place)) Best = &Scent;
        }
        if (Best) Brain->FollowScent(Row.Entity, Identity.GetEntityId(), Best->Id, Best->Place);
    }
}

TArray<MythicStores::FTaken> UMythicCorpses::FillHides(FRecord& Record, UMythicContainerInventory& Goods) {
    auto* Factory = GetWorld()->GetGameInstance()->GetSubsystem<UMythicItemFactorySubsystem>();
    auto* Owner = GetWorld()->GetGameState();
    if (!Factory || !Owner) return {};
    auto Left = Record;
    const int32 Free = Goods.CountEmptyPickupSlots(Goods.GetNumSlots());
    TArray<UMythicItemInstance*> Hides;
    Hides.Reserve(Free);
    bool bMade = Free > 0;
    while (bMade && Hides.Num() < Free) {
        const auto* Yield = FindYield(Left);
        if (!Yield) break;
        const int64 Whole = FMythicSkinningRules::ComputeYieldCount(Yield->Quantity, Left.Harvest.HuntingLevel, Left.Tier,
            Yield->LevelsPerUnit, Yield->UnitsPerTier);
        const double Share = Left.Eaten > 0.f ? 1. - Left.Eaten / MeasureFlesh(Left) : 1.;
        const int64 Units = FMath::Max<int64>(1, FMath::RoundToInt64(Whole * Share));
        FMythicCreateItemRequest Request;
        Request.ItemDefinition = Yield->Item;
        Request.Quantity = Left.Harvest.TakeStack(Units, Yield->Item->StackSizeMax);
        Request.OwningActor = Owner;
        Request.YieldQualityOverride = Left.Harvest.Quality;
        const auto Made = Factory->CreateItemReady(Request);
        if (Made.IsSuccess()) Hides.Add(Made.Item);
        bMade = Made.IsSuccess() && Made.Item->GetStacks() == Request.Quantity;
    }
    TArray<MythicStores::FTaken> Taken;
    for (const auto* Hide : Hides) Taken.Emplace(Hide->GetItemDefinition(), Hide->GetStacks());
    if (!bMade || Hides.IsEmpty() || !Goods.TryInsertItemsIntoEmptyCarriedSlots(Hides)) {
        for (auto* Hide : Hides) Hide->Destroy();
        UE_LOG(Myth, Error, TEXT("The hides of %s cannot be made. Check its Harvest Yields and the Slots in the Bodies settings"), *Record.Kind.ToString());
        return {};
    }
    Record.Harvest = Left.Harvest;
    return Taken;
}

bool UMythicCorpses::Skin(const FMythicEntityId& Id, FMythicParticipant& User) {
    auto* Goods = Living->GetStorage()->Open(Id);
    if (!Goods) return false;
    auto& Record = Records.FindChecked(Id);
    Record.Harvest.HuntingLevel = User.GetLevel(FMythicCorpseConfig::Get().HuntingSkill.LoadSynchronous());
    const auto& Loot = UMythicLootSettings::Get();
    const FRandomStream Luck(static_cast<int32>(GetTypeHash(Record.Incident)));
    Record.Harvest.Quality = FMythicSkinningRules::ResolveQuality(Record.KillContext, GetStage(Record), Record.Harvest.HuntingLevel,
        Loot.YieldQuality, Loot.PeltQuality, Luck.FRand());
    const auto Hides = FillHides(Record, *Goods);
    const bool bSkinned = !Hides.IsEmpty();
    Record.bSkinned = bSkinned;
    MythicStores::TakeFromLand(*Living, User.GetId(), User.GetLocation(), Hides);
    // Hides that nobody takes stay in the body.
    if (bSkinned) User.Visit(*Goods);
    Goods->PutAwayIfUnused();
    return bSkinned;
}

TArray<FMythicOfferedGoods> UMythicCorpses::FindGoods(const FMythicEntityId& Id) const {
    TArray<FMythicOfferedGoods> Goods;
    const auto& Record = Records.FindChecked(Id);
    const auto* Yield = Record.bSkinned ? FindYield(Record) : nullptr;
    if (Yield) Goods.Add({Yield->Item});
    // The clothes show what somebody did for a living.
    const auto* Role = Living->GetRoleCatalog().Find(Record.Role);
    if (!Role) return Goods;
    for (const auto& Rule : Role->Possessions) {
        if (const auto* Item = Rule.Item.Get()) Goods.Add({Item, Rule.Chance, Rule.MinQuantity});
    }
    return Goods;
}

void UMythicCorpses::GatherActions(const FMythicParticipant& User, const FMythicEntityId& Subject,
    TArray<FMythicWorldActionOffer>& Offers) const {
    const auto& Body = Records.FindChecked(Subject);
    if (const float Flesh = Settings->FeedAction && Feeds(User, Body) ? FindFlesh(Body) : 0.f; Flesh > 0.f) {
        auto Meal = FMythicActionEffect::ChangesNothing();
        Meal.Feeds = Flesh;
        Meal.bForMany = true;
        Offers.Emplace(*Settings->FeedAction, Meal);
    }
    if (!User.HasHands()) return;
    if (HasGoods(Subject)) {
        if (Settings->OpenAction) Offers.Emplace(*Settings->OpenAction, Settings->DescribeUse(FindGoods(Subject)));
    } else if (Settings->SkinAction && CanSkin(Subject)) {
        TArray<FMythicOfferedGoods> Hides;
        if (const auto* Yield = FindYield(Body)) Hides.Add({Yield->Item});
        Offers.Emplace(*Settings->SkinAction, Settings->DescribeUse(Hides));
    }
}

bool UMythicCorpses::Perform(FMythicParticipant& User, const FMythicEntityId& Subject, const FMythicWorldActionOffer& Offer,
    FGameplayTag& Failure) {
    const bool bDone = Offer.Definition == Settings->FeedAction ? Feast(Subject, User)
        : Offer.Definition == Settings->SkinAction ? Skin(Subject, User) : Living->GetStorage()->Show(User, Subject);
    if (bDone) return true;
    Failure = CONTEXT_ACTION_REASON_UNAVAILABLE;
    return false;
}

bool UMythicCorpses::Feast(const FMythicEntityId& Id, const FMythicParticipant& User) {
    auto& Manager = GetWorld()->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
    const auto Row = MythicCurrency::ResolveNpc(*GetWorld(), User.GetId());
    auto* Agent = Row.IsSet() ? Row.GetFragmentDataPtr<FMythicNpcAgentFragment>() : nullptr;
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    float Hunger = 0.f, Thirst = 0.f;
    if (!Agent || !Living->ReadNpcNeeds(Row, User.GetId(), Now, Hunger, Thirst)) return false;
    const float Meal = Eat(Id, Hunger * UMythicValuesSettings::Get().NourishmentCapacity);
    Agent->WatchUntil = Now + FMythicCorpseConfig::Get().FeedSeconds;
    Agent->bReplan = true;
    return Meal > 0.f && Living->MassCombat().Feed(Manager, {Row.GetEntity(), User.GetId()}, 0.f, Meal, 0.f);
}

void UMythicCorpses::MarkKnown(const FMythicEntityId& Id) {
    if (auto* Record = Records.Find(Id)) Record->bKnown = true;
}

bool UMythicCorpses::IsUnfound(const FMythicEntityId& Id) const {
    const auto* Record = Records.Find(Id);
    return Record && !Record->bKnown && Living->GetRoleCatalog().Find(Record->Role);
}

void UMythicCorpses::NoteSeen(const FMythicParticipant& By, const FMythicEntityId& Subject) {
    auto& Record = Records.FindChecked(Subject);
    // Nobody spreads the word about a dead wolf.
    const auto* Role = Living->GetRoleCatalog().Find(Record.Role);
    if (!Role || By.GetId().GetDomain() != EMythicEntityDomain::LivingWorld) return;
    const auto* Dead = Living->GetPersistentNPCRegistry()->FindIdentityRecord(Subject);
    FMythicWorldEvent Find;
    Find.EventTag = TAG_LIVINGWORLD_EVENT_BODY_FOUND;
    Find.CategoryFlags = EMythicEventCategory::Death;
    Find.VictimEntityId = Subject;
    Find.VictimNameSeed = Dead ? Dead->NameSeed : 0;
    if (Dead) Find.PrimaryFaction = Dead->Origin.Faction;
    Find.Cell = Living->GetTerritoryGrid()->WorldToCell(Record.GetLocation());
    Find.IncidentId = Record.Incident;
    Find.WorldTime = Record.DiedAt;
    auto& Minds = *Living->GetMinds();
    const auto News = FMythicBelief::About(Find, 1.f);
    if (Minds.Knows(By.GetId(), News)) return;
    Minds.Learn(By.GetId(), News, UMythicClockSubsystem::Now(*GetWorld()));
    if (Record.bKnown) return;
    Record.bKnown = true;
    Living->SubmitWorldEvent(Find);
    Living->GetSigns()->MakeNoise(By.GetId(), TAG_Sign_Body, Record.GetLocation());
}

double UMythicCorpses::GetDecayTime(const FRecord& Record) const {
    return Record.DiedAt + FMythicCorpseRules::DecayLifetimeForTier(Record.Tier, FMythicCorpseConfig::Get().LifetimeSeconds, FMythicCorpseConfig::Get().LifetimePerTierSeconds);
}

double UMythicCorpses::GetNextChange(const FRecord& Record, double Now) const {
    double Next = GetDecayTime(Record);
    for (const float Age : FMythicCorpseConfig::Get().StageAges) {
        if (Record.DiedAt + Age > Now) Next = FMath::Min(Next, Record.DiedAt + Age);
    }
    return Next;
}

void UMythicCorpses::Spread(const FMythicEntityId& Id) {
    auto* World = UMythicInfluenceSubsystem::Find(GetWorld());
    if (!World) return;
    const auto* Record = Records.Find(Id);
    auto* Current = Spreads.Find(Id);
    if (Record && Current && Current->Stage == GetStage(*Record)) return;
    if (Current) World->Remove(Current->Areas);
    if (!Record) {
        Spreads.Remove(Id);
        return;
    }
    auto& Next = Spreads.FindOrAdd(Id);
    Next.Stage = GetStage(*Record);
    for (const auto& Influence : FMythicCorpseConfig::Get().Influences) {
        const auto Area = World->Add({Influence.Tag, Influence.Radius, Influence.ReadStrength(Next.Stage)}, Record->GetLocation());
        if (Area) Next.Areas.Add(Area);
    }
}

void UMythicCorpses::ScheduleDecay(double Earliest) {
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    double Next = TNumericLimits<double>::Max();
    for (const auto& [Id, Record] : Records) {
        const double Change = GetNextChange(Record, Now);
        Next = FMath::Min(Next, Change <= Now ? FMath::Max(Change, Earliest) : Change);
    }
    if (DecayHandle && Next == DecayAt) return;
    UMythicClockSubsystem::CancelHandle(GetWorld(), DecayHandle);
    auto* Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>();
    if (!Clock || Records.IsEmpty()) {
        UMythicClockSubsystem::CancelHandle(GetWorld(), ScentHandle);
        return;
    }
    if (!ScentHandle) {
        ScentHandle = UMythicClockSubsystem::RegisterWorldCadence(GetWorld(), GetDefault<UMythicClockSettings>()->AreaCadenceId, {},
            FSimpleDelegate::CreateUObject(this, &ThisClass::DrawPredators));
    }
    DecayAt = Next;
    DecayHandle = Clock->ScheduleAt(Next, FSimpleDelegate::CreateUObject(this, &ThisClass::Decay));
}

void UMythicCorpses::Decay() {
    DecayHandle = 0;
    const double Now = UMythicClockSubsystem::Now(*GetWorld());
    TArray<FMythicEntityId> Gone;
    bool bWaiting = false;
    for (const auto& [Id, Record] : Records) {
        const double Overdue = Now - GetDecayTime(Record);
        if (Overdue < 0.) {
            Spread(Id);
            continue;
        }
        const bool bWatched = Overdue < FMythicCorpseConfig::Get().WatchedSeconds
            && MythicPlacement::IsObserved(GetWorld(), Record.GetLocation(), Record.Look->ContactRadius, Record.Look->AnchorHeight);
        if (bWatched || Living->GetStorage()->IsOpen(Id)) bWaiting = true;
        else Gone.Add(Id);
    }
    for (const auto& Id : Gone) Remove(Id);
    ScheduleDecay(bWaiting ? Now + FMythicCorpseConfig::Get().RetrySeconds : 0.);
}

bool UMythicCorpses::CaptureCheckpoint(FCheckpoint& Pending) const {
    Pending.Records = Records;
    return true;
}

void UMythicCorpses::SerializeCheckpoint(FArchive& Ar, FCheckpoint& Pending) {
    int32 Version = SaveVersion;
    int32 Count = Pending.Records.Num();
    Ar << Version << Count;
    // An identity, an incident, the time and rank of the death, what was eaten, and where it lies.
    constexpr int64 MinimumBytes = sizeof(uint8) + 2 * sizeof(FGuid) + sizeof(double) + sizeof(int32) + sizeof(float) + 3 * sizeof(double);
    if (Version != SaveVersion || Count < 0 || (Ar.IsLoading() && Count > (Ar.TotalSize() - Ar.Tell()) / MinimumBytes)) {
        Ar.SetError();
        return;
    }
    const auto Visit = [&Ar](FMythicEntityId& Id, FRecord& Record) {
        Id.SerializeAuthority(Ar);
        Ar << Record.Incident << Record.Tier << Record.DiedAt << Record.Eaten;
        if (Ar.IsError() || !Id.IsValid() || !Record.Incident.IsValid() || Record.Tier < 0 || !FMath::IsFinite(Record.DiedAt)
            || !FMath::IsFinite(Record.Eaten) || Record.Eaten < 0.f) {
            Ar.SetError();
            return false;
        }
        MythicArchive::VisitTag(Ar, Record.Kind);
        MythicArchive::VisitTag(Ar, Record.Role);
        MythicArchive::VisitTag(Ar, Record.Faction);
        VisitKill(Ar, Record.KillContext);
        VisitHarvest(Ar, Record.Harvest, Record.bSkinned);
        VisitFlag(Ar, Record.bKnown);
        auto Look = Record.Look ? *Record.Look : FMythicNpcFrame();
        if (!Ar.IsError()) VisitLook(Ar, Look);
        if (Ar.IsLoading()) Record.Look = MakeShared<FMythicNpcFrame>(MoveTemp(Look));
        return !Ar.IsError();
    };
    if (Ar.IsLoading()) {
        Pending.Records.Reserve(Count);
        for (int32 Index = 0; Index < Count; ++Index) {
            FMythicEntityId Id;
            FRecord Record;
            if (!Visit(Id, Record)) return;
            Pending.Records.Add(Id, MoveTemp(Record));
        }
    } else {
        for (auto& [Id, Record] : Pending.Records) {
            if (!Visit(const_cast<FMythicEntityId&>(Id), Record)) return;
        }
    }
}

void UMythicCorpses::InstallCheckpoint(FCheckpoint&& Pending) {
    for (const auto& [Id, Record] : Records) Living->GetSites()->Remove(Id);
    Stop();
    Records = MoveTemp(Pending.Records);
    for (auto It = Records.CreateIterator(); It; ++It) {
        // Someone still lying here in the save may have a gravestone in the world it replaces.
        Living->GetSites()->Remove(It.Key());
        auto& Record = It.Value();
        auto Look = *Record.Look;
        Look.KindId = Living->GetKindRelations().Find(Record.Kind);
        Look.Presentation = EMythicMassPresentation::Body;
        Look.Vitality = 0;
        // A death this short is already over, so the body lies still.
        Look.Events.Push({1, 0.f, UE_KINDA_SMALL_NUMBER, EMythicMassRowEventKind::Death, 0}, 1);
        Record.Look = MakeShared<FMythicNpcFrame>(MoveTemp(Look));
        if (Living->FindKind(Record.Kind) && AddSite(It.Key())) continue;
        UE_LOG(MythSaveLoad, Error, TEXT("Body %s cannot be shown: %s"), *It.Key().ToDebugString(), *Record.Kind.ToString());
        It.RemoveCurrent();
    }
    for (const auto& [Id, Record] : Records) Spread(Id);
    ScheduleDecay();
}
