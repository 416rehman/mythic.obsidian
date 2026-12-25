#if WITH_DEV_AUTOMATION_TESTS

#include "Character/Appearance/MythicAppearanceCatalog.h"
#include "Settings/MythicPopulationSettings.h"
#include "Engine/SkeletalMesh.h"
#include "Mass/MythicMassPlayback.h"
#include "Mass/MythicNpcPresentation.h"
#include "MassEntitySubsystem.h"
#include "MassRepresentationAnimationProcessor.h"
#include "MassRepresentationFragments.h"
#include "MassRepresentationSubsystem.h"
#include "MassUpdateSkinnedMeshProcessor.h"
#include "MassVisualizationComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMassPlaybackTest, "Mythic.Mass.Presentation.ComponentTrackOwnership",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicMassPlaybackTest::RunTest(const FString&) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };
    UWorld* World = Game->GetWorld();
    auto* Mass = World->GetSubsystem<UMassEntitySubsystem>();
    auto* Representation = World->GetSubsystem<UMassRepresentationSubsystem>();
    auto* Visualization = Representation ? Representation->GetVisualizationComponent() : nullptr;
    if (!Mass || !Visualization) return false;
    const auto* Catalog = UMythicAppearanceCatalog::Get();
    if (!Catalog) return false;
    const auto& Providers = UMythicPopulationSettings::Get().PartProviders;
    TArray<int32> Parts;
    TArray<FMythicMassPaletteData> Palettes;
    for (const auto& Definition : Catalog->Parts) {
        const auto* Provider = Providers.Find(Definition.Mesh);
        if (!Provider) continue;
        FMythicAppearancePartState Row;
        Row.Part = Definition.Id;
        for (const auto& Slot : Definition.Materials) {
            if (Slot.Channel.IsNone()) continue;
            const auto* Palette = Catalog->Palettes.FindByPredicate([&](const auto& Entry) { return Entry.Domain == Slot.PaletteDomain; });
            if (Palette) Row.Colors.AddUnique({Slot.Channel, Palette->Id});
        }
        TMap<FName, uint16> Masks;
        TArray<float> Encoded;
        if (!MythicMassPalette::GetSlotMasks(*Catalog, Definition, Masks)
            || !MythicMassPalette::Encode(*Catalog, Definition, Row, {}, Masks, Encoded)) continue;
        if (Parts.IsEmpty() && Encoded[0] == 0.f) continue;
        FSkinnedMeshInstanceVisualizationDesc Desc;
        auto& Part = Desc.Meshes.AddDefaulted_GetRef();
        Part.Asset = Definition.Mesh.LoadSynchronous();
        Part.TransformProvider = Provider->LoadSynchronous();
        if (!Part.Asset || !Part.TransformProvider) return false;
        const auto Handle = Representation->FindOrAddSkinnedMeshVisualizationDesc(Desc);
        if (!Handle.IsValid()) return false;
        if (Parts.Contains(Handle.ToIndex())) continue;
        Parts.Add(Handle.ToIndex());
        Palettes.Emplace(Encoded);
        TestTrue(TEXT("A contiguous palette preserves every encoded float"),
            FMemory::Memcmp(Palettes.Last().Values, Encoded.GetData(), sizeof(FMythicMassPaletteData)) == 0);
        if (Parts.Num() == 2) break;
    }
    if (!TestEqual(TEXT("Two distinct shipped mesh descriptors"), Parts.Num(), 2)) return false;

    auto& Manager = Mass->GetMutableEntityManager();
    const UScriptStruct* Types[] = {FMythicNpcVisual::StaticStruct(), FMythicMassPresentationMotion::StaticStruct()};
    const auto Archetype = Manager.CreateArchetype(MakeArrayView(Types));
    const auto A = Manager.CreateEntity(Archetype);
    const auto B = Manager.CreateEntity(Archetype);
    ON_SCOPE_EXIT { Manager.DestroyEntity(A); Manager.DestroyEntity(B); };
    auto Submit = [](FMassEntityHandle Entity, FMassInstancedSkinnedMeshInfo& Info, const FMythicMassPaletteData& Palette) {
        FMassRepresentationAnimationFragment Animation;
        Animation.AnimData.SequenceIndex = 0;
        FMassRepresentationAnimationBlendSpaceLayersFragment Locomotion;
        FMassRepresentationAnimationManualLayersFragment Gesture;
        UMassUpdateInstancedSkinnedMeshProcessor::UpdateMeshTransform(Entity, Info, FTransform::Identity, FTransform::Identity, 0.f);
        Info.AddBatchedCustomData(Palette, 0.f);
        UMassConsumeInstancedSkinnedMeshAnimationProcessor::UpdateMeshAnimation(Entity, Info, Animation, &Locomotion, &Gesture, 0.f);
    };
    Visualization->BeginVisualChanges();
    {
        auto Infos = Representation->GetMutableInstancedSkinnedMeshInfos();
        Submit(A, Infos[Parts[0]], Palettes[0]);
        Submit(B, Infos[Parts[0]], Palettes[0]);
        Submit(B, Infos[Parts[1]], Palettes[1]);
        const auto* Data = FMythicMassPlaybackPass::GetPartData(Infos[Parts[0]]);
        if (TestNotNull(TEXT("Stock skinned mesh shared data"), Data)) {
            const auto Stream = Data->GetMeshInstanceCustomFloats();
            TestTrue(TEXT("Both submitted outfits use the native custom data stride without altering palette values"),
                Stream.Num() == 2 * MythicMassPalette::NumFloats
                && FMemory::Memcmp(Stream.GetData() + MythicMassPalette::NumFloats, Palettes[0].Values, sizeof(FMythicMassPaletteData)) == 0);
        }
    }
    Visualization->EndVisualChanges();
    Visualization->BeginVisualChanges();
    {
        auto Infos = Representation->GetMutableInstancedSkinnedMeshInfos();
        FMythicMassPlaybackPass Pass(Infos.Num());
        const FMythicMassPlaybackPass::FKey Key(B);
        const auto First = Pass.Resolve(Parts[0], Infos[Parts[0]], FMythicMassPlaybackPass::FKey(A), MythicMassPalette::NumFloats);
        const auto Shared = Pass.Resolve(Parts[0], Infos[Parts[0]], Key, MythicMassPalette::NumFloats);
        const auto Separate = Pass.Resolve(Parts[1], Infos[Parts[1]], Key, MythicMassPalette::NumFloats);
        TestTrue(TEXT("One mesh shares a provider across individual tracks"),
            First.Player && First.Player == Shared.Player && First.Index != Shared.Index);
        TestTrue(TEXT("The second component owns its own provider and track allocation"),
            Separate.Player && Separate.Player != Shared.Player && Separate.Index != Shared.Index);
        TestEqual(TEXT("Three part submissions"), Pass.Requests, 3);
        TestEqual(TEXT("Only two descriptor resolutions"), Pass.ResolvedBatches, 2);
        Infos[Parts[0]].RemoveInstance(A, 0.f);
        Submit(B, Infos[Parts[0]], Palettes[0]);
        Submit(B, Infos[Parts[1]], Palettes[1]);
    }
    Visualization->EndVisualChanges();
    {
        auto Infos = Representation->GetMutableInstancedSkinnedMeshInfos();
        FMythicMassPlaybackPass Pass(Infos.Num());
        TestNull(TEXT("A removed entity loses its previous binding"),
            Pass.Resolve(Parts[0], Infos[Parts[0]], FMythicMassPlaybackPass::FKey(A), MythicMassPalette::NumFloats).Player);
        TestNotNull(TEXT("The surviving entity still resolves on the same mesh"),
            Pass.Resolve(Parts[0], Infos[Parts[0]], FMythicMassPlaybackPass::FKey(B), MythicMassPalette::NumFloats).Player);
        TestEqual(TEXT("A fresh pass resolves the provider once"), Pass.ResolvedBatches, 1);
    }
    return true;
}

#endif
