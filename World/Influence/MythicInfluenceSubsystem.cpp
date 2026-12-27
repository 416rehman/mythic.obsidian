#include "World/Influence/MythicInfluenceSubsystem.h"

#include "Components/LocalLightComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "GAS/Effects/MythicEffect.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GAS/Effects/MythicVitalSchedule.h"
#include "GAS/MythicCombatComponent.h"
#include "GAS/MythicTagComponent.h"
#include "GAS/MythicTags_GAS.h"
#include "Mythic.h"
#include "Player/MythicPlayerState.h"
#include "Settings/MythicClockSettings.h"
#include "Settings/MythicKnowledgeSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Influence/MythicInfluenceSourceComponent.h"
#include "World/Influence/MythicTags_Influence.h"
#include "World/Props/MythicPropCell.h"
#include "World/Props/MythicPropLayout.h"
#include "World/Props/MythicPropScheduleComponent.h"
#include "World/Sites/MythicSiteComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicInfluenceSubsystem)

UMythicInfluenceSubsystem* UMythicInfluenceSubsystem::Find(const UWorld* World) {
    return World ? World->GetSubsystem<UMythicInfluenceSubsystem>() : nullptr;
}

TSharedRef<const FMythicInfluenceField> UMythicInfluenceSubsystem::Read(const UWorld& World) {
    static const auto Nothing = MakeShared<const FMythicInfluenceField>();
    auto* Influences = Find(&World);
    return Influences ? Influences->Publish() : Nothing;
}

FMythicInfluence UMythicInfluenceSubsystem::MakeLight(const ULocalLightComponent& Light) {
    if (!Light.bAffectsWorld || !Light.IsVisible()) return {};
    return {TAG_Influence_Light, Light.AttenuationRadius * UMythicKnowledgeSettings::Get().Senses.LampShare, 1.f};
}

void UMythicInfluenceSubsystem::OnWorldBeginPlay(UWorld& World) {
    Super::OnWorldBeginPlay(World);
    FWorldDelegates::LevelAddedToWorld.AddUObject(this, &ThisClass::AddLevel);
    FWorldDelegates::PreLevelRemovedFromWorld.AddUObject(this, &ThisClass::RemoveLevel);
    for (auto* Level : World.GetLevels()) AddLevel(Level, &World);
    Wake();
}

void UMythicInfluenceSubsystem::Deinitialize() {
    FWorldDelegates::LevelAddedToWorld.RemoveAll(this);
    FWorldDelegates::PreLevelRemovedFromWorld.RemoveAll(this);
    UMythicClockSubsystem::CancelHandle(GetWorld(), ExposureCadence);
    UMythicClockSubsystem::CancelHandle(GetWorld(), PlayerCadence);
    Super::Deinitialize();
}

void UMythicInfluenceSubsystem::AddLevel(ULevel* Level, UWorld* World) {
    if (World != GetWorld() || !Level || Placed.Contains(Level)) return;
    TArray<uint64> Ids;
    UMythicSiteCell::VisitSpots<UMythicInfluenceSourceComponent>(*Level, [&](const auto& Source, const FMythicSiteSpot& Spot) {
        AddSource(Source, Spot.Pose.GetLocation(), Ids);
    });
    for (const AActor* Actor : Level->Actors) {
        if (!Actor) continue;
        const auto* Schedule = Actor->FindComponentByClass<UMythicPropScheduleComponent>();
        const uint8 Burning = Schedule ? Schedule->MakeSpot(Actor->GetActorLocation()).DayTimes : MAX_uint8;
        Actor->ForEachComponent<ULocalLightComponent>(false, [&](const ULocalLightComponent* Light) {
            if (const auto Id = Add(MakeLight(*Light), Light->GetComponentLocation(), Burning)) Ids.Add(Id);
        });
    }
    if (!Ids.IsEmpty()) Placed.Add(Level, MoveTemp(Ids));
}

void UMythicInfluenceSubsystem::RemoveLevel(ULevel* Level, UWorld* World) {
    TArray<uint64> Ids;
    if (World == GetWorld() && Placed.RemoveAndCopyValue(Level, Ids)) Remove(Ids);
}

const FMythicInfluenceRule* UMythicInfluenceSubsystem::FindRule(FGameplayTag Tag) const {
    return GetDefault<UMythicWorldSimulationSettings>()->Influences.FindByPredicate([Tag](const auto& Rule) { return Rule.Tag == Tag; });
}

uint64 UMythicInfluenceSubsystem::Add(const FMythicInfluence& Influence, const FVector& Place, uint8 DayTimes) {
    if (!Influence.IsValid()) return 0;
    auto& Area = Areas.Add(++LastId);
    Area.Id = LastId;
    Area.Place = Place;
    Area.Radius = Influence.Radius;
    Area.Strength = Influence.Strength;
    Area.Tag = Influence.Tag;
    Area.DayTimes = DayTimes;
    Changed.Add(Area.Tag);
    Wake();
    return LastId;
}

uint64 UMythicInfluenceSubsystem::AddFor(const FMythicInfluence& Influence, const FVector& Place, double Seconds) {
    auto* Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>();
    const uint64 Id = Clock && Seconds > 0. ? Add(Influence, Place) : 0;
    if (Id) Clock->ScheduleAt(Clock->GetWorldTime() + Seconds, FSimpleDelegate::CreateWeakLambda(this, [this, Id] { Remove(Id); }));
    return Id;
}

void UMythicInfluenceSubsystem::AddSource(const UMythicInfluenceSourceComponent& Source, const FVector& Place, TArray<uint64>& Ids) {
    for (const auto& Influence : Source.Influences) {
        if (const auto Id = Add(Influence, Place, Source.GetDayMask())) Ids.Add(Id);
    }
}

void UMythicInfluenceSubsystem::AddProp(const FMythicPropLayout& Layout, const FTransform& Pose, TArray<uint64>& Ids) {
    if (Layout.Influence) AddSource(*Layout.Influence, Pose.GetLocation(), Ids);
    const uint8 Burning = Layout.Schedule ? Layout.Schedule->MakeSpot(Pose.GetLocation()).DayTimes : MAX_uint8;
    for (const auto& Flame : Layout.Flames) {
        const auto* Light = Cast<ULocalLightComponent>(Flame.Settings);
        if (const auto Id = Light ? Add(MakeLight(*Light), (Flame.Pose * Pose).GetLocation(), Burning) : 0) Ids.Add(Id);
    }
}

void UMythicInfluenceSubsystem::Move(uint64 Id, const FVector& Place) {
    auto* Area = Areas.Find(Id);
    if (!Area || Area->Place == Place) return;
    Area->Place = Place;
    Changed.Add(Area->Tag);
}

void UMythicInfluenceSubsystem::Remove(uint64 Id) {
    FArea Area;
    if (Areas.RemoveAndCopyValue(Id, Area)) Changed.Add(Area.Tag);
}

void UMythicInfluenceSubsystem::Remove(TArray<uint64>& Ids) {
    for (const auto Id : Ids) Remove(Id);
    Ids.Reset();
}

TSharedRef<const FMythicInfluenceField> UMythicInfluenceSubsystem::Publish() {
    if (!IsInGameThread()) {
        check(Field && Changed.IsEmpty());
        return Field.ToSharedRef();
    }
    const auto* Clock = GetWorld()->GetSubsystem<UMythicClockSubsystem>();
    const int32 Phase = Clock ? static_cast<int32>(Clock->GetDayPhase()) : INDEX_NONE;
    if (Phase != FieldPhase) {
        FieldPhase = Phase;
        for (const auto& [Id, Area] : Areas) {
            if (Area.DayTimes != MAX_uint8) Changed.Add(Area.Tag);
        }
    }
    if (Field && Changed.IsEmpty()) return Field.ToSharedRef();
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicInfluence_Publish);
    const auto Next = Field ? MakeShared<FMythicInfluenceField>(*Field) : MakeShared<FMythicInfluenceField>();
    TMap<FGameplayTag, TArray<FMythicInfluenceField::FArea>> Fresh;
    for (const auto Tag : Changed) Next->Layers.Remove(Tag);
    for (const auto& [Id, Area] : Areas) {
        const bool bWorks = Phase == INDEX_NONE || (Area.DayTimes & (1 << Phase));
        if (bWorks && Changed.Contains(Area.Tag)) Fresh.FindOrAdd(Area.Tag).Add(Area);
    }
    for (auto& [Tag, Rows] : Fresh) {
        const auto* Rule = FindRule(Tag);
        Next->Layers.Add(Tag, MakeShared<const FMythicInfluenceField::FLayer>(Rule ? *Rule : FMythicInfluenceRule(), MoveTemp(Rows)));
    }
    Changed.Reset();
    Field = Next;
    return Next;
}

void UMythicInfluenceSubsystem::Wake() {
    const auto* Settings = GetDefault<UMythicWorldSimulationSettings>();
    const auto& Rules = Settings->Influences;
    const auto IsUsed = [this](const FMythicInfluenceRule& Rule) {
        for (const auto& [Id, Area] : Areas) {
            if (Area.Tag == Rule.Tag) return true;
        }
        return false;
    };
    if (!ExposureCadence && Rules.ContainsByPredicate([&](const auto& Rule) { return Rule.Status.IsValid() && IsUsed(Rule); })) {
        ExposureCadence = UMythicClockSubsystem::RegisterWorldCadence(GetWorld(), Settings->ExposureCadenceId, {},
            FSimpleDelegate::CreateUObject(this, &ThisClass::Expose));
    }
    const bool bMeets = Rules.ContainsByPredicate([&](const auto& Rule) {
        const bool bBrought = Settings->AroundPlayers.ContainsByPredicate([&Rule](const auto& Influence) { return Influence.Tag == Rule.Tag; });
        return Rule.TouchesPlayers() && (bBrought || IsUsed(Rule));
    });
    if (PlayerCadence || !bMeets) return;
    PlayerCadence = UMythicClockSubsystem::RegisterWorldCadence(GetWorld(), GetDefault<UMythicClockSettings>()->PlayerFeedbackCadenceId, {},
        FSimpleDelegate::CreateUObject(this, &ThisClass::TouchPlayers));
}

void UMythicInfluenceSubsystem::Expose() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicInfluence_Expose);
    struct FExposed {
        FMythicCombatQueryHit Hit;
        float Severity = 0.f;
    };

    auto& World = *GetWorld();
    const auto Now = Publish();
    const auto* Game = World.GetGameInstance();
    const auto* Statuses = Game ? Game->GetSubsystem<UMythicStatusRegistry>() : nullptr;
    FMythicCombatQueryFilter Filter;
    Filter.bRequireAbilityTarget = true;
    TArray<FMythicCombatQueryHit> Hits;
    TArray<FExposed> People;
    bool bHarmful = false;
    for (const auto& Rule : GetDefault<UMythicWorldSimulationSettings>()->Influences) {
        const auto* Layer = Rule.Status.IsValid() ? Now->Find(Rule.Tag) : nullptr;
        const auto* Status = Layer && Statuses ? Statuses->FindStatus(Rule.Status) : nullptr;
        if (!Status) continue;
        bHarmful = true;
        People.Reset();
        for (const auto& Area : Layer->Areas) {
            FMythicCombatQueryResolver::QuerySphere(World, Area.Place, Area.Radius, Filter, Hits);
            for (const auto& Hit : Hits) People.Add({Hit, Layer->ReadAt(Area, Hit.Distance)});
        }
        People.Sort([](const auto& A, const auto& B) { return A.Severity > B.Severity; });
        TSet<FMythicEntityId> Known;
        TSet<TWeakObjectPtr<AActor>> KnownActors;
        for (const auto& Person : People) {
            bool bAgain = false;
            if (Person.Hit.EntityId.IsValid()) Known.Add(Person.Hit.EntityId, &bAgain);
            else KnownActors.Add(Person.Hit.Actor, &bAgain);
            if (!bAgain) UMythicStatusRegistry::ApplyWorldExposure(World, Person.Hit, Status, Person.Severity, Rule.StatusSeconds);
        }
    }
    if (!bHarmful) UMythicClockSubsystem::CancelHandle(&World, ExposureCadence);
}

void UMythicInfluenceSubsystem::TouchPlayers() {
    TRACE_CPUPROFILER_EVENT_SCOPE(MythicInfluence_TouchPlayers);
    const auto* Game = GetWorld()->GetGameState();
    if (!Game) return;
    const auto* Settings = GetDefault<UMythicWorldSimulationSettings>();
    for (auto It = Visitors.CreateIterator(); It; ++It) {
        if (It.Key().IsValid()) continue;
        Remove(It.Value().Around);
        It.RemoveCurrent();
    }
    TArray<AMythicPlayerState*, TInlineAllocator<8>> Players;
    for (APlayerState* Row : Game->PlayerArray) {
        auto* Player = Cast<AMythicPlayerState>(Row);
        if (!Player || !Player->GetCombatComponent()) continue;
        Players.Add(Player);
        auto& Around = Visitors.FindOrAdd(Player).Around;
        const auto* Pawn = Player->GetPawn();
        if (!Pawn) {
            Remove(Around);
            continue;
        }
        if (Around.IsEmpty()) {
            for (const auto& Influence : Settings->AroundPlayers) {
                const auto* Rule = FindRule(Influence.Tag);
                if (Rule && Rule->TouchesPlayers()) Around.Add(Add(Influence, Pawn->GetActorLocation()));
            }
        }
        for (const auto Id : Around) Move(Id, Pawn->GetActorLocation());
    }
    const auto Now = Publish();
    for (auto* Player : Players) {
        auto& Visitor = Visitors.FindChecked(Player);
        for (const auto& Rule : Settings->Influences) {
            if (Rule.TouchesPlayers()) Touch(*Player, *Now, Rule, Visitor);
        }
    }
}

void UMythicInfluenceSubsystem::Touch(AMythicPlayerState& Player, const FMythicInfluenceField& Now, const FMythicInfluenceRule& Rule, FVisitor& Visitor) {
    const auto* Pawn = Player.GetPawn();
    // Nobody keeps themselves company.
    const auto* Own = Visitor.Around.FindByPredicate([&](uint64 Id) { return Areas.FindChecked(Id).Tag == Rule.Tag; });
    const float Strength = Pawn ? Now.Total(Rule.Tag, Pawn->GetActorLocation(), Own ? *Own : 0) : 0.f;
    const int32 Stacks = Strength > 0.f ? FMath::Clamp(FMath::RoundToInt32(Strength), 1, FMath::Max(1, Rule.MostStacks)) : 0;
    const int32 Index = Visitor.Touches.IndexOfByPredicate([&Rule](const FTouch& Row) { return Row.Tag == Rule.Tag; });
    if (Index == INDEX_NONE && !Stacks) return;
    auto& Row = Index == INDEX_NONE ? Visitor.Touches.Add_GetRef({Rule.Tag}) : Visitor.Touches[Index];
    if (Row.Stacks == Stacks) return;
    auto& System = *Player.GetCombatComponent();
    if (!Row.Stacks) UMythicTagComponent::Add(System, Rule.Grants);
    else if (!Stacks) UMythicTagComponent::Remove(System, Rule.Grants);
    Hold(Player, Rule, Row, Stacks);
    Row.Stacks = Stacks;
    if (!Stacks) Visitor.Touches.RemoveAll([&Rule](const FTouch& Gone) { return Gone.Tag == Rule.Tag; });
}

void UMythicInfluenceSubsystem::Hold(AMythicPlayerState& Player, const FMythicInfluenceRule& Rule, FTouch& Touch, int32 Stacks) {
    FMythicVitalSchedule::Drop(GetWorld(), Touch.Effect);
    const TSubclassOf<UMythicEffect> Effect = Stacks ? Rule.Effect.LoadSynchronous() : nullptr;
    if (!Effect) return;
    const float Amount = Rule.AmountPerStack * Stacks;
    auto Offer = FMythicHeldEffect::Bind(*Effect.GetDefaultObject(), 1.f,
        [&Amount](FGameplayTag Tag) { return Tag == GAS_SETBYCALLER_GENERIC ? &Amount : nullptr; }, true);
    auto& System = *Player.GetCombatComponent();
    const auto Schedule = Offer ? FMythicVitalSchedule::ForPlayer(System) : nullptr;
    if (Schedule) {
        Offer->Context = System.MakeEffectContext();
        Offer->Context.AddSourceObject(&Player);
        Touch.Effect = Schedule->Hold(System, *Offer);
    } else if (!Offer) {
        UE_LOG(Myth, Warning, TEXT("The effect %s of %s cannot be held by a player. Run Validate Assets on Mythic World Simulation."),
            *Effect->GetName(), *Rule.Tag.ToString());
    }
}
