#pragma once

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/AssetManager.h"

namespace MythicPedFactory {
// The Asset Manager keeps one path per key, so only a class scan can find shadowed definitions.
template<class T>
TArray<T*> LoadDefinitions(bool bAudit, TArray<FString>& Errors) {
    auto& Manager = UAssetManager::Get();
    TArray<FPrimaryAssetId> Keys;
    Manager.GetPrimaryAssetIdList(T::PrimaryAssetType, Keys);
    Keys.Sort([](const auto& A, const auto& B) { return A.LexicalLess(B); });

    TArray<T*> Assets;
    Assets.Reserve(Keys.Num());
    for (const auto& Key : Keys) {
        const auto Path = Manager.GetPrimaryAssetPath(Key);
        auto* Asset = Cast<T>(Path.TryLoad());
        if (!Asset || Asset->GetPrimaryAssetId() != Key || FSoftObjectPath(Asset) != Path) {
            Errors.Add(FString::Printf(TEXT("%s has no matching definition at %s."), *Key.ToString(), *Path.ToString()));
        } else {
            Assets.Add(Asset);
        }
    }
    if (bAudit) {
        TArray<FAssetData> Authored;
        auto& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
        Registry.GetAssetsByClass(T::StaticClass()->GetClassPathName(), Authored, true);
        for (const auto& Data : Authored) {
            const auto Path = Data.GetSoftObjectPath();
            const auto Key = Manager.GetPrimaryAssetIdForPath(Path);
            if (Key.PrimaryAssetType != T::PrimaryAssetType || Manager.GetPrimaryAssetPath(Key) != Path) {
                Errors.Add(FString::Printf(TEXT("Unreachable or duplicate definition %s."), *Path.ToString()));
            }
        }
        if (Authored.Num() != Keys.Num()) {
            Errors.Add(FString::Printf(TEXT("%s has %d primary keys for %d authored assets."),
                *T::PrimaryAssetType.ToString(), Keys.Num(), Authored.Num()));
        }
    }
    return Assets;
}
}
