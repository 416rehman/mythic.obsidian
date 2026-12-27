#include "MythicAssetManager.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "GAS/Cues/MythicCue.h"
#include "NiagaraSystem.h"
#include "Mythic.h"
#include "Engine/Engine.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Input/MythicControlsSettings.h"
#include "Itemization/MythicLootSettings.h"
#include "Player/Proficiency/ProficiencyDefinition.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "Settings/MythicCombatSettings.h"
#include "Settings/MythicIdentitySettings.h"
#include "Settings/MythicKnowledgeSettings.h"
#include "Settings/MythicPopulationSettings.h"
#include "Settings/MythicValuesSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "Stats/MythicStatDefinition.h"

const FPrimaryAssetType UMythicAssetManager::ItemDefinitionType = TEXT("ItemDefinition");
const FPrimaryAssetType UMythicAssetManager::ConversionRecipeType = TEXT("ConversionRecipe");
const FPrimaryAssetType UMythicAssetManager::StatCategoryDefinitionType = TEXT("StatCategoryDefinition");
const FPrimaryAssetType UMythicAssetManager::StatDefinitionType = TEXT("StatDefinition");
const FPrimaryAssetType UMythicAssetManager::CueDefinitionType = TEXT("CueDefinition");
const FPrimaryAssetType UMythicAssetManager::AffixDefinitionType = TEXT("AffixDefinition");
const FPrimaryAssetType UMythicAssetManager::AffixPoolType = TEXT("AffixPool");
const FPrimaryAssetType UMythicAssetManager::AffixRollPolicyType = TEXT("AffixRollPolicy");
const FPrimaryAssetType UMythicAssetManager::AffixProfileType = TEXT("AffixProfile");
const FPrimaryAssetType UMythicAssetManager::ItemizationRulesetType = TEXT("ItemizationRuleset");
const FPrimaryAssetType UMythicAssetManager::HarvestToolTypeDefinitionType = TEXT("HarvestToolTypeDefinition");
const FPrimaryAssetType UMythicAssetManager::HarvestableDefinitionType = TEXT("HarvestableDefinition");
const FPrimaryAssetType UMythicAssetManager::ProficiencyDefinitionType = TEXT("ProficiencyDefinition");

void UMythicAssetManager::StartInitialLoading() {
    Super::StartInitialLoading();

    TArray<FSoftObjectPath> StartupPaths;
    if (const UMythicCombatSettings *Combat = GetDefault<UMythicCombatSettings>()) {
        Combat->GetStartupAssetPaths(StartupPaths);
    }
    if (const UMythicLootSettings *Loot = GetDefault<UMythicLootSettings>()) {
        Loot->GetStartupAssetPaths(StartupPaths);
    }
    if (const UMythicValuesSettings *Values = GetDefault<UMythicValuesSettings>()) {
        Values->GetStartupAssetPaths(StartupPaths);
    }
    if (const UMythicKnowledgeSettings *Knowledge = GetDefault<UMythicKnowledgeSettings>()) {
        Knowledge->GetStartupAssetPaths(StartupPaths);
    }
    if (const UMythicIdentitySettings *Identity = GetDefault<UMythicIdentitySettings>()) {
        Identity->GetStartupAssetPaths(StartupPaths);
    }
    if (const UMythicPopulationSettings *Population = GetDefault<UMythicPopulationSettings>()) {
        Population->GetStartupAssetPaths(StartupPaths);
    }
    if (const UMythicWorldSimulationSettings *WorldSim = GetDefault<UMythicWorldSimulationSettings>()) {
        WorldSim->GetStartupAssetPaths(StartupPaths);
    }
    if (const UMythicControlsSettings *Controls = GetDefault<UMythicControlsSettings>()) {
        Controls->GetStartupAssetPaths(StartupPaths);
    }

    if (!StartupPaths.IsEmpty()) {
        UE_LOG(Myth, Log, TEXT("PreloadStartupAssets: Preloading %d startup assets"), StartupPaths.Num());
        LoadAssetsInternal(
            StartupPaths,
            [](const TArray<UObject *> &LoadedAssets) {
                int32 SuccessCount = 0;
                for (UObject *Asset : LoadedAssets) {
                    if (Asset) {
                        SuccessCount++;
                    }
                }
                UE_LOG(Myth, Log, TEXT("PreloadStartupAssets: Loaded %d/%d"), SuccessCount, LoadedAssets.Num());
            },
            FStreamableManager::AsyncLoadHighPriority, true);
    }
}

const MythicNpcSpawner::FSpawnCatalog& UMythicAssetManager::GetNpcKinds() {
    // Client worlds have no authority simulation. Both sides need identical compact indices and animation providers.
    if (!NpcKinds) {
        check(IsInGameThread());
        NpcKinds = MakeShared<MythicNpcSpawner::FSpawnCatalog>(MythicNpcSpawner::LoadKinds(MythicNpcSpawner::EAudit::References));
    }
    return *NpcKinds;
}

const MythicNpcSpawner::FRoleCatalog& UMythicAssetManager::GetNpcRoles() {
    if (!NpcRoles) {
        check(IsInGameThread());
        const auto* Factions = UMythicWorldSimulationSettings::Get().FactionSettings.LoadSynchronous();
        NpcRoles = MakeShared<MythicNpcSpawner::FRoleCatalog>(MythicNpcSpawner::LoadRoles(Factions, GetNpcKinds().RoleKind, MythicNpcSpawner::EAudit::References));
    }
    return *NpcRoles;
}

const FMythicStatRules &UMythicAssetManager::GetStatRules() {
    if (!StatRules) {
        check(IsInGameThread());
        TArray<FAssetData> Assets;
        DefinitionRegistry().GetAssetsByClass(UMythicStatDefinition::StaticClass()->GetClassPathName(), Assets);
        TArray<UMythicStatDefinition *> Definitions;
        for (const auto &Asset : Assets) {
            if (auto *Definition = Cast<UMythicStatDefinition>(Asset.GetAsset())) Definitions.Add(Definition);
        }
        StatRules = MakeShared<FMythicStatRules>(Definitions);
    }
    return *StatRules;
}

TConstArrayView<FMythicProficiencyTrack> UMythicAssetManager::GetProficiencyTracks() {
    if (bTracksListed) return ProficiencyTracks;
    check(IsInGameThread());
    bTracksListed = true;
    ProficiencyTracks.Reset();
    TArray<FAssetData> Assets;
    DefinitionRegistry().GetAssetsByClass(UProficiencyDefinition::StaticClass()->GetClassPathName(), Assets, true);
    Assets.Sort([](const auto &Left, const auto &Right) { return Left.PackageName.LexicalLess(Right.PackageName); });
    for (const auto &Asset : Assets) {
        const auto *Definition = Cast<UProficiencyDefinition>(Asset.GetAsset());
        if (!Definition) continue;
        const auto Xp = Definition->GetProgressAttribute();
        if (!Xp.IsValid() || ProficiencyTracks.ContainsByPredicate([&Xp](const auto &Row) { return Row.Xp == Xp; })) {
            UE_LOG(Myth, Error, TEXT("%s needs a Progress Stat that no other proficiency uses."), *Definition->GetPathName());
            continue;
        }
        auto &Track = ProficiencyTracks.AddDefaulted_GetRef();
        Track.Definition = Definition;
        Track.Xp = Xp;
        Track.MaxXp = Definition->GetProgressCapacityAttribute();
    }
    return ProficiencyTracks;
}

void UMythicAssetManager::LoadCues() {
    if (bCuesListed) return;
    check(IsInGameThread());
    bCuesListed = true;
    Cues.Reset();
    TArray<FAssetData> Assets;
    DefinitionRegistry().GetAssetsByClass(UMythicCueDefinition::StaticClass()->GetClassPathName(), Assets);
    // Two cues with one tag are an authoring error. The same one has to win on every machine.
    Assets.Sort([](const auto &Left, const auto &Right) { return Left.PackageName.LexicalLess(Right.PackageName); });
    TArray<FSoftObjectPath> Played;
    for (const auto &Asset : Assets) {
        const auto *Definition = Cast<UMythicCueDefinition>(Asset.GetAsset());
        if (!Definition || !Definition->Cue.IsValid() || Cues.Contains(Definition->Cue)) continue;
        Cues.Add(Definition->Cue, Definition);
        Definition->AppendAssets(Played);
    }
    if (IsRunningDedicatedServer()) return;
    LoadAssetsInternal(Played, [](const TArray<UObject *> &Loaded) {
#if WITH_EDITOR
        // Editor builds otherwise compile Niagara scripts on the first hit.
        for (auto *Asset : Loaded) {
            if (auto *System = Cast<UNiagaraSystem>(Asset); System && System->NeedsRequestCompile()) System->RequestCompile(false);
        }
#endif
    }, FStreamableManager::DefaultAsyncLoadPriority, true);
}

const UMythicCueDefinition *UMythicAssetManager::FindCue(const FGameplayTag &Cue) {
    LoadCues();
    const auto *Found = Cues.Find(Cue);
    return Found ? Found->Get() : nullptr;
}

IAssetRegistry &UMythicAssetManager::DefinitionRegistry() {
    auto &Registry = Get().GetAssetRegistry();
#if WITH_EDITOR
    // Finish the editor's existing discovery. A fresh disk scan stalls active encounters in cooked builds.
    if (Registry.IsLoadingAssets()) Registry.WaitForCompletion();
#endif
    return Registry;
}

UMythicAssetManager &UMythicAssetManager::Get() {
    auto This = Cast<UMythicAssetManager>(GEngine->AssetManager);

    if (This) {
        return *This;
    }
    else {
        UE_LOG(Myth, Fatal, TEXT("Invalid AssetManager in DefaultEngine.ini, must be MythicAssetManager!"));
        return *NewObject<UMythicAssetManager>();
    }
}

void UMythicAssetManager::StoreHandle(const FSoftObjectPath &AssetPath, TSharedPtr<FStreamableHandle> Handle) {
    if (Handle.IsValid()) {
        ActiveHandles.Add(AssetPath, Handle);
    }
}

void UMythicAssetManager::LoadAssetInternal(
    const FSoftObjectPath &AssetPath,
    TFunction<void(UObject *)> OnLoaded,
    TAsyncLoadPriority Priority) {
    if (!AssetPath.IsValid()) {
        UE_LOG(Myth, Warning, TEXT("LoadAssetInternal: Invalid asset path"));
        OnLoaded(nullptr);
        return;
    }

    if (UObject *LoadedAsset = AssetPath.ResolveObject()) {
        OnLoaded(LoadedAsset);
        return;
    }

    FSoftObjectPath PathCopy = AssetPath;
    TSharedPtr<FStreamableHandle> Handle = GetStreamableManager().RequestAsyncLoad(
        AssetPath,
        FStreamableDelegate::CreateLambda([PathCopy, OnLoaded = MoveTemp(OnLoaded)]() {
            UObject *LoadedAsset = PathCopy.ResolveObject();
            if (!LoadedAsset) {
                UE_LOG(Myth, Warning, TEXT("LoadAssetInternal: Failed to load %s"), *PathCopy.ToString());
            }
            OnLoaded(LoadedAsset);
        }),
        Priority,
        false,
        false,
        TEXT("MythicAsyncLoad"));

    if (Handle.IsValid()) {
        StoreHandle(AssetPath, Handle);
    }
}

void UMythicAssetManager::LoadAssetsInternal(
    const TArray<FSoftObjectPath> &AssetPaths,
    TFunction<void(const TArray<UObject *> &)> OnLoaded,
    TAsyncLoadPriority Priority, bool bKeepResident) {
    if (AssetPaths.IsEmpty()) {
        OnLoaded(TArray<UObject *>());
        return;
    }

    TArray<FSoftObjectPath> PathsToLoad;
    TArray<FSoftObjectPath> AllPaths = AssetPaths;

    for (const FSoftObjectPath &Path : AssetPaths) {
        // A startup asset may already be loaded by a transient map. The batch must retain it across travel.
        if (Path.IsValid() && (bKeepResident || !Path.ResolveObject())) {
            PathsToLoad.Add(Path);
        }
    }

    if (PathsToLoad.IsEmpty()) {
        TArray<UObject *> Results;
        Results.Reserve(AssetPaths.Num());
        for (const FSoftObjectPath &Path : AssetPaths) {
            Results.Add(Path.ResolveObject());
        }
        OnLoaded(Results);
        return;
    }

    TSharedPtr<FStreamableHandle> Handle = GetStreamableManager().RequestAsyncLoad(
        PathsToLoad,
        FStreamableDelegate::CreateLambda([AllPaths, OnLoaded = MoveTemp(OnLoaded)]() {
            TArray<UObject *> Results;
            Results.Reserve(AllPaths.Num());
            for (const FSoftObjectPath &Path : AllPaths) {
                Results.Add(Path.ResolveObject());
            }
            OnLoaded(Results);
        }),
        Priority,
        false,
        false,
        TEXT("MythicAsyncLoadBatch"));

    if (Handle.IsValid()) {
        for (const FSoftObjectPath &Path : PathsToLoad) {
            StoreHandle(Path, Handle);
        }
    }
}
