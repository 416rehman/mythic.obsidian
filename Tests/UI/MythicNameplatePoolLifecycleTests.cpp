#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/CanvasPanel.h"
#include "Components/HorizontalBox.h"
#include "Components/Image.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "UI/Nameplate/MythicNameplateActionRailWidget.h"
#include "UI/Nameplate/MythicNameplateLayer.h"
#include "UI/Nameplate/MythicNameplateDirector.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UI/MythicUIStyle.h"
#include "UI/Nameplate/MythicNameplateViewModel.h"
#include "UI/Nameplate/MythicNameplateWidget.h"
#include "UObject/UnrealType.h"
#include "World/Entity/MythicEntityId.h"
#include "World/Entity/MythicEntityPresentationRegistry.h"

namespace {

class FScopedNameplatePoolWorld final {
public:
    FScopedNameplatePoolWorld() {
        InitializationValues = UWorld::InitializationValues()
                                   .CreatePhysicsScene(false)
                                   .ShouldSimulatePhysics(false)
                                   .EnableTraceCollision(false)
                                   .CreateNavigation(false)
                                   .CreateAISystem(false);
        World = UWorld::CreateWorld(
            EWorldType::Game, false,
            MakeUniqueObjectName(nullptr, UWorld::StaticClass(),
                                 TEXT("NameplatePoolLifecycleTest")),
            nullptr, true, ERHIFeatureLevel::Num, &InitializationValues,
            true);
        if (World) {
            World->InitWorld(InitializationValues);
        }
    }

    ~FScopedNameplatePoolWorld() {
        if (World) {
            World->DestroyWorld(false);
        }
    }

    UWorld *Get() const { return World; }

private:
    UWorld::InitializationValues InitializationValues;
    UWorld *World = nullptr;
};

FMythicEntityId MakeNameplatePoolEntityId(const uint32 Salt) {
    return FMythicEntityId::FromAuthorityGuid(
        EMythicEntityDomain::Runtime,
        FGuid(0x51000000u + Salt, 0x62000000u + Salt,
              0x73000000u + Salt, 0x84000000u + Salt));
}

} // namespace

struct FMythicNameplateLayerTestAccess {
    static void SeedPrewarmedRenderers(UMythicNameplateLayer &Layer) {
        Layer.PlateCanvas = NewObject<UCanvasPanel>(&Layer);

        UMythicNameplateWidget *Widget =
            NewObject<UMythicNameplateWidget>(&Layer);
        UMythicNameplateViewModel *ViewModel =
            NewObject<UMythicNameplateViewModel>(&Layer);
        Widget->SetNameplateViewModel(ViewModel);
        Layer.PooledWidgets.Add(Widget);
        Layer.PooledViewModels.Add(ViewModel);
        Layer.ClaimedInstances.AddDefaulted();

        Layer.ActionRailWidget =
            NewObject<UMythicNameplateActionRailWidget>(&Layer);
    }

    static FVector2D LocalPosition(const UMythicNameplateLayer &Layer, FVector2D Point) {
        return Layer.ToLocalSlatePosition(Point);
    }

    static bool HasActionRailRenderer(
        const UMythicNameplateLayer &Layer) {
        return Layer.ActionRailWidget != nullptr;
    }

    static int32 GetViewModelCount(const UMythicNameplateLayer &Layer) {
        return Layer.PooledViewModels.Num();
    }

    static int32 GetClaimCellCount(const UMythicNameplateLayer &Layer) {
        return Layer.ClaimedInstances.Num();
    }

    static FMythicEntityPresentationInstance GetActionRailInstance(
        const UMythicNameplateLayer &Layer) {
        return Layer.ActionRailInstance;
    }

    static UMythicNameplateWidget *GetPooledWidget(
        const UMythicNameplateLayer &Layer, const int32 Index) {
        return Layer.PooledWidgets.IsValidIndex(Index)
            ? Layer.PooledWidgets[Index] : nullptr;
    }
};

struct FMythicNameplateWidgetTestAccess {
    static UMythicNameplateWidget *Plate(FAutomationTestBase &Test, FMythicAbilityTestWorld &Fixture) {
        if (!Fixture.Start(Test)) return nullptr;
        UClass *Class = LoadClass<UMythicNameplateWidget>(nullptr,
            TEXT("/Game/Mythic/UI/Nameplates/WBP_EntityNameplate.WBP_EntityNameplate_C"));
        if (!Test.TestNotNull(TEXT("The authored nameplate"), Class)) return nullptr;
        auto *Widget = CreateWidget<UMythicNameplateWidget>(Fixture.GameInstance, Class);
        if (!Test.TestTrue(TEXT("The condition row is in the asset"), Widget && Widget->StatusBadgeHost &&
            Widget->StatusOverflowText && Widget->StatusOverflowText->GetParent() == Widget->StatusBadgeHost)) return nullptr;
        if (!Test.TestEqual(TEXT("A nameplate supports four disclosed conditions"), Widget->ConditionCount(), 4)) return nullptr;
        for (int32 I = 0; I < Widget->ConditionCount(); ++I) {
            if (!Test.TestNotNull(TEXT("Each position carries the condition widget"), Widget->ConditionAt(I))) return nullptr;
        }
        return Widget;
    }

    static TArray<UWidget *> Slots(const UMythicNameplateWidget &Widget) {
        return Widget.StatusBadgeHost->GetAllChildren();
    }

    static void RefreshBadges(
        UMythicNameplateWidget &Widget,
        const FMythicNameplateProjection &Projection) {
        Widget.RefreshStatusBadges(Projection);
    }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicNameplateLayerReconstructKeepsPoolTest,
    "Mythic.UI.Nameplate.Pool.LayerReconstructKeepsPool",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicNameplateLayerReconstructKeepsPoolTest::RunTest(
    const FString &Parameters) {
    UMythicNameplateLayer *Layer = NewObject<UMythicNameplateLayer>();
    FMythicNameplateLayerTestAccess::SeedPrewarmedRenderers(*Layer);

    Layer->NativeDestruct();
    TestEqual(TEXT("destruct retains the ordinary renderer pool"),
              Layer->GetPrewarmedSlotCount(), 1);
    TestEqual(TEXT("destruct retains allocation-stable view models"),
              FMythicNameplateLayerTestAccess::GetViewModelCount(*Layer), 1);
    TestEqual(TEXT("destruct retains one claim cell per renderer"),
              FMythicNameplateLayerTestAccess::GetClaimCellCount(*Layer), 1);
    TestTrue(TEXT("destruct retains the separate prewarmed action rail"),
             FMythicNameplateLayerTestAccess::HasActionRailRenderer(*Layer));

    Layer->NativeConstruct();
    TestEqual(TEXT("reconstruct still has the original renderer pool"),
              Layer->GetPrewarmedSlotCount(), 1);
    TestTrue(TEXT("reconstruct still has the original action rail"),
             FMythicNameplateLayerTestAccess::HasActionRailRenderer(*Layer));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicNameplatePooledFocusExactReleaseTest,
    "Mythic.UI.Nameplate.Pool.FocusUsesPoolAndExactRelease",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicNameplatePooledFocusExactReleaseTest::RunTest(
    const FString &Parameters) {
    FScopedNameplatePoolWorld ScopedWorld;
    UWorld *World = ScopedWorld.Get();
    if (!TestNotNull(TEXT("authority game world exists"), World)) {
        return false;
    }

    UMythicEntityPresentationRegistry *Registry =
        World->GetSubsystem<UMythicEntityPresentationRegistry>();
    if (!TestNotNull(TEXT("presentation registry exists"), Registry)) {
        return false;
    }

    const FMythicEntityPresentationInstance Current =
        Registry->AllocateAuthorityInstance(
            MakeNameplatePoolEntityId(1));
    if (!TestTrue(TEXT("authority allocated an exact instance"),
                  Current.IsValid())) {
        return false;
    }
    const FMythicEntityPresentationInstance Stale(
        Current.Handle, Current.EmbodimentGeneration + 1u);

    UMythicNameplateLayer *Layer = NewObject<UMythicNameplateLayer>(World);
    FMythicNameplateLayerTestAccess::SeedPrewarmedRenderers(*Layer);

    const FVector2D Point(42.0, 19.5);
    TestEqual(TEXT("Prewarm has a world before a player is attached"), Layer->GetWorld(), World);
    TestEqual(TEXT("Keep player-relative positions until the viewport exists"),
              FMythicNameplateLayerTestAccess::LocalPosition(*Layer, Point), Point);

    FMythicNameplateProjection FocusProjection;
    FocusProjection.Instance = Current;
    FocusProjection.DisclosureTier = EMythicNameplateDisclosureTier::Focus;
    FocusProjection.VisualFamily = EMythicNameplateVisualFamily::Combat;
    FocusProjection.AttentionState =
        EMythicNameplateAttentionState::Focused;
    FocusProjection.ResolvedName = FText::FromString(TEXT("Focused Target"));
    TestTrue(TEXT("Focus claims an ordinary pooled renderer"),
             Layer->ApplyProjection(FocusProjection, FVector2D::ZeroVector));
    TestEqual(TEXT("Focus consumes exactly one ordinary claim"),
              Layer->GetClaimedSlotCount(), 1);

    FMythicNameplateActionRailProjection ActionRail;
    ActionRail.Instance = Current;
    FMythicNameplateActionProjection &Action =
        ActionRail.Actions.AddDefaulted_GetRef();
    Action.ActionTag = FGameplayTag::RequestGameplayTag(
        FName(TEXT("Context.Action.NPC.Talk")), false);
    Action.ResolvedLabel = FText::FromString(TEXT("Talk"));
    Action.InputActionTag = FGameplayTag::RequestGameplayTag(
        FName(TEXT("UI.Action.ContextPrimary")), false);
    Action.OfferRevision = 17;
    if (!TestTrue(TEXT("action rail uses a canonical action tag"),
                  Action.ActionTag.IsValid()
                      && Action.InputActionTag.IsValid())) {
        return false;
    }
    TestTrue(TEXT("separate action rail accepts the same exact subject"),
             Layer->ApplyActionRailProjection(
                 ActionRail, FVector2D::ZeroVector));
    TestTrue(TEXT("action rail records the current exact instance"),
             FMythicNameplateLayerTestAccess::GetActionRailInstance(*Layer)
                 == Current);

    Registry->ReleaseAuthorityInstance(Current);
    TestNull(TEXT("authority retirement removes live component resolution"),
             Registry->ResolvePresentationComponent(Current));
    TestTrue(TEXT("a claimed renderer can finish a frozen outgoing fade after registry retirement"),
             Layer->UpdateProjectionPlacement(
                 Current, FVector2D(120.0f, 80.0f), 0.5f, 0.9f));
    TestEqual(TEXT("the retiring fade retains exactly one claim until explicit release"),
              Layer->GetClaimedSlotCount(), 1);

    Layer->ReleaseProjection(Stale);
    TestEqual(TEXT("stale generation cannot evict the pooled Focus claim"),
              Layer->GetClaimedSlotCount(), 1);
    TestTrue(TEXT("stale generation cannot release the action rail"),
             FMythicNameplateLayerTestAccess::GetActionRailInstance(*Layer)
                 == Current);

    Layer->ReleaseProjection(Current);
    TestEqual(TEXT("exact current instance releases the pooled Focus claim"),
              Layer->GetClaimedSlotCount(), 0);
    TestFalse(TEXT("exact current instance also releases its action rail"),
              FMythicNameplateLayerTestAccess::GetActionRailInstance(*Layer)
                  .IsValid());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicNameplateWidgetReconstructKeepsBadgesTest,
    "Mythic.UI.Nameplate.Pool.WidgetReconstructKeepsBadges",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicNameplateWidgetReconstructKeepsBadgesTest::RunTest(
    const FString &Parameters) {
    FMythicAbilityTestWorld Fixture;
    auto *Widget = FMythicNameplateWidgetTestAccess::Plate(*this, Fixture);
    if (!Widget) return false;
    const auto Original = FMythicNameplateWidgetTestAccess::Slots(*Widget);
    TestEqual(TEXT("One position for each badge plus overflow"), Original.Num(), 5);
    TSharedPtr<SWidget> Visible = Widget->TakeWidget();
    Visible.Reset();
    TestTrue(TEXT("Releasing the plate retains every badge"), FMythicNameplateWidgetTestAccess::Slots(*Widget) == Original);
    Visible = Widget->TakeWidget();
    TestTrue(TEXT("Reconstruct keeps every badge in order"), FMythicNameplateWidgetTestAccess::Slots(*Widget) == Original);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicNameplateResidentOnlyIconContractTest,
    "Mythic.UI.Nameplate.Pool.ResidentOnlyIconContract",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicNameplateResidentOnlyIconContractTest::RunTest(
    const FString &Parameters) {
    TestNull(
        TEXT("pooled widgets carry no per-slot pending soft-icon requests"),
        FindFProperty<FProperty>(UMythicNameplateWidget::StaticClass(),
                                 TEXT("StatusBadgeRequestedIcons")));
    TestNull(
        TEXT("status identity is not rendered as a separate colored backplate"),
        FindFProperty<FProperty>(UMythicNameplateWidget::StaticClass(),
                                 TEXT("StatusBadgeBackplates")));

    FProperty *ProjectedIcon = FindFProperty<FProperty>(
        FMythicNameplateStatusCandidate::StaticStruct(), TEXT("Icon"));
    TestNotNull(TEXT("status projections expose a resident icon property"),
                ProjectedIcon);
    TestNotNull(TEXT("status projections retain a strong object reference"),
                CastField<FObjectPropertyBase>(ProjectedIcon));
    TestNull(TEXT("status projections never carry a soft asset path"),
             CastField<FSoftObjectProperty>(ProjectedIcon));

    FMythicAbilityTestWorld Fixture;
    auto *Widget = FMythicNameplateWidgetTestAccess::Plate(*this, Fixture);
    if (!Widget) return false;
    [[maybe_unused]] const auto Visible = Widget->TakeWidget();
    auto Slots = FMythicNameplateWidgetTestAccess::Slots(*Widget);
    auto *Badge = CastChecked<UMythicNameplateCondition>(Slots[0]);
    auto *Icon = Cast<UImage>(Badge->GetWidgetFromName(TEXT("Icon")));
    auto *Caption = Cast<UTextBlock>(Badge->GetWidgetFromName(TEXT("Caption")));
    auto *Count = Cast<UTextBlock>(Badge->GetWidgetFromName(TEXT("Count")));
    if (!TestTrue(TEXT("Icon, name and stack have separate places"), Icon && Caption && Count)) return false;
    UTexture2D *Texture = NewObject<UTexture2D>(Widget);
    FMythicNameplateProjection Projection;
    FMythicNameplateStatusCandidate &Status =
        Projection.Statuses.AddDefaulted_GetRef();
    Status.ResolvedLabel = INVTEXT("Burning");
    Status.StackCount = 3;
    FMythicNameplateWidgetTestAccess::RefreshBadges(*Widget, Projection);
    TestTrue(TEXT("A missing icon has a name"), Caption->IsVisible() && Caption->GetText().EqualTo(Status.ResolvedLabel));
    TestTrue(TEXT("Only the affected badge is shown"), Badge->IsVisible() && !Slots[1]->IsVisible() && Count->IsVisible());
    Status.Icon = Texture;
    Status.DisplayColor = FLinearColor(0.12f, 0.64f, 0.31f, 0.42f);

    FMythicNameplateWidgetTestAccess::RefreshBadges(*Widget, Projection);
    TestTrue(TEXT("the authored status identity color tints the icon glyph"),
             Icon->GetColorAndOpacity().Equals(
                 FLinearColor(0.12f, 0.64f, 0.31f, 1.0f)));
    Widget->ResetForPool();
    TestNull(TEXT("Pool release drops the icon"), Icon->GetBrush().GetResourceObject());
    TestTrue(TEXT("No name or stack leaks to the next subject"), !Badge->IsVisible()
        && Caption->GetText().IsEmpty() && Count->GetText().IsEmpty());
    TestTrue(TEXT("pool release clears the previous status identity tint"),
             Icon->GetColorAndOpacity().Equals(FLinearColor::White));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicNameplatePlacementVisibilityBandTest,
    "Mythic.UI.Nameplate.Pool.PlacementStaysOutOfHitTestAndPrepass",
    EAutomationTestFlags_ApplicationContextMask
        | EAutomationTestFlags::ProductFilter)

bool FMythicNameplatePlacementVisibilityBandTest::RunTest(
    const FString &Parameters) {
    FScopedNameplatePoolWorld ScopedWorld;
    UWorld *World = ScopedWorld.Get();
    if (!TestNotNull(TEXT("authority game world exists"), World)) {
        return false;
    }
    UMythicEntityPresentationRegistry *Registry =
        World->GetSubsystem<UMythicEntityPresentationRegistry>();
    if (!TestNotNull(TEXT("presentation registry exists"), Registry)) {
        return false;
    }
    const FMythicEntityPresentationInstance Instance =
        Registry->AllocateAuthorityInstance(MakeNameplatePoolEntityId(42));
    if (!TestTrue(TEXT("authority allocated an exact instance"),
                  Instance.IsValid())) {
        return false;
    }

    UMythicNameplateLayer *Layer = NewObject<UMythicNameplateLayer>(World);
    FMythicNameplateLayerTestAccess::SeedPrewarmedRenderers(*Layer);

    FMythicNameplateProjection Projection;
    Projection.Instance = Instance;
    Projection.DisclosureTier = EMythicNameplateDisclosureTier::Focus;
    Projection.VisualFamily = EMythicNameplateVisualFamily::Combat;
    Projection.AttentionState = EMythicNameplateAttentionState::Focused;
    Projection.ResolvedName = FText::FromString(TEXT("Band Target"));

    if (!TestTrue(TEXT("the projection claims a pooled renderer"),
                  Layer->ApplyProjection(Projection, FVector2D::ZeroVector,
                                         1.0f, 1.0f))) {
        return false;
    }
    UMythicNameplateWidget *Widget =
        FMythicNameplateLayerTestAccess::GetPooledWidget(*Layer, 0);
    if (!Widget) {
        AddError(TEXT("pooled renderer missing after a successful claim"));
        return false;
    }

    // A nameplate carries no interactive child, so it must take itself and its whole subtree out
    // of the hit-test grid. SelfHitTestInvisible would still insert every child, every frame.
    TestEqual(TEXT("a shown nameplate keeps its subtree out of the hit-test grid"),
              static_cast<int32>(Widget->GetVisibility()),
              static_cast<int32>(ESlateVisibility::HitTestInvisible));

    Layer->UpdateProjectionPlacement(Instance, FVector2D::ZeroVector, 0.0f, 1.0f);
    // Hidden still walks to every leaf during Slate pre-pass to compute geometry; Collapsed does not.
    TestEqual(TEXT("a fully faded nameplate leaves the pre-pass entirely"),
              static_cast<int32>(Widget->GetVisibility()),
              static_cast<int32>(ESlateVisibility::Collapsed));

    Layer->UpdateProjectionPlacement(Instance, FVector2D::ZeroVector, 1.0f, 1.0f);
    TestEqual(TEXT("fading back in restores the hit-test-invisible band"),
              static_cast<int32>(Widget->GetVisibility()),
              static_cast<int32>(ESlateVisibility::HitTestInvisible));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicDiscoveryDensityTest,
    "Mythic.Arch.UI.Discovery.Density",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicDiscoveryDensityTest::RunTest(const FString &Parameters) {
    using FSource = UMythicNameplateDirector::FInteractableMarkerSource;
    const auto &Style = FMythicUIStyle::Get();
    TestTrue(TEXT("marker range options increase"),
        Style.MarkerNear > 0 && Style.MarkerNear < Style.MarkerStandard && Style.MarkerStandard < Style.MarkerFar);
    TestTrue(TEXT("visible rings fit the candidate budget"),
        Style.MarkerLimit > 0 && Style.MarkerLimit <= Style.MarkerSamples && Style.MarkerSpacing > 0);
    if (!TestTrue(TEXT("visibility pass has a budget"), Style.MarkerTraces > 0 && Style.MarkerRefresh > 0)) return false;
    TestTrue(TEXT("every candidate gets a sight check before expiry"),
        Style.MarkerRefresh * FMath::DivideAndRoundUp(Style.MarkerSamples, Style.MarkerTraces) <= Style.MarkerLifetime);

    TArray<FSource> Samples;
    Samples.Reserve(Style.MarkerSamples);
    const int32 Allocated = Samples.Max();
    for (const int32 Count : {10, 100, 1000}) {
        Samples.Reset();
        for (int32 Distance = Count; Distance > 0; --Distance) {
            FSource Source;
            Source.DistanceSquared = FMath::Square(static_cast<double>(Distance));
            FSource::Offer(Samples, Source, Style.MarkerSamples);
        }
        TestEqual(TEXT("scan reuses its initial reservation"), Samples.Max(), Allocated);
        TestEqual(TEXT("scan stays within its local budget"), Samples.Num(), FMath::Min(Count, Style.MarkerSamples));
        Samples.Sort(FSource::Nearer);
        for (int32 Index = 0; Index < Samples.Num(); ++Index) {
            TestEqual(TEXT("nearer subjects arriving last displace farther ones"), Samples[Index].DistanceSquared,
                FMath::Square(static_cast<double>(Index + 1)));
        }
    }
    const FVector2D Center(Style.MarkerSpacing, Style.MarkerSpacing);
    const TArray<FBox2D> Plates{FBox2D(FVector2D::ZeroVector, Center)};
    const TArray<FMythicInteractableMarker> Markers{{Center, 1.0f, 1.0f}};
    TestFalse(TEXT("the prompt always wins"),
        UMythicNameplateDirector::HasMarkerSpace(Center, Style.MarkerSpacing, Plates, {}));
    TestFalse(TEXT("overlapping rings show only the nearest"),
        UMythicNameplateDirector::HasMarkerSpace(Center, Style.MarkerSpacing, {}, Markers));
    TestTrue(TEXT("a separate opportunity remains visible"),
        UMythicNameplateDirector::HasMarkerSpace(Center * 3, Style.MarkerSpacing, Plates, Markers));
    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
