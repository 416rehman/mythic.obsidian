#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

/**
 * The arch/baseline.json entries the C++ checks own: ARCH-TEST-* rules (automation tests) and ARCH-ASSET-* rules (the
 * editor asset validator). An entry's "file" names its subject (a class, tag or asset package) and its "count" is how
 * many failures that subject may keep, so known debt stays green while any new failure still fails.
 */
class FMythicArchBaseline {
public:
    /** Absolute path of a file under the repository's arch/ folder. */
    static FString ArchFile(const FString &RelativePath) {
        return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT("arch"), RelativePath));
    }

    static bool LoadJson(const FString &RelativePath, TSharedPtr<FJsonObject> &OutRoot, FString &OutError) {
        const FString Path = ArchFile(RelativePath);
        FString Text;
        if (!FFileHelper::LoadFileToString(Text, *Path)) {
            OutError = FString::Printf(TEXT("Cannot read %s."), *Path);
            return false;
        }
        const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
        if (!FJsonSerializer::Deserialize(Reader, OutRoot) || !OutRoot.IsValid()) {
            OutError = FString::Printf(TEXT("%s is not a JSON object: %s"), *Path, *Reader->GetErrorMessage());
            return false;
        }
        return true;
    }

    /** Reads the entries whose rule starts with RulePrefix. A missing baseline grandfathers nothing. */
    bool Load(const FString &RulePrefix, FString &OutError) {
        Allowances.Reset();
        if (!FPaths::FileExists(ArchFile(TEXT("baseline.json")))) {
            return true;
        }
        TSharedPtr<FJsonObject> Root;
        if (!LoadJson(TEXT("baseline.json"), Root, OutError)) {
            return false;
        }
        const TArray<TSharedPtr<FJsonValue>> *Entries = nullptr;
        if (!Root->TryGetArrayField(TEXT("entries"), Entries)) {
            OutError = TEXT("arch/baseline.json has no \"entries\" array.");
            return false;
        }
        for (const TSharedPtr<FJsonValue> &Value : *Entries) {
            const TSharedPtr<FJsonObject> *Entry = nullptr;
            FString Rule;
            if (!Value.IsValid() || !Value->TryGetObject(Entry) || !(*Entry)->TryGetStringField(TEXT("rule"), Rule)) {
                OutError = TEXT("arch/baseline.json has an entry without a \"rule\" string.");
                return false;
            }
            if (!Rule.StartsWith(RulePrefix, ESearchCase::CaseSensitive)) {
                continue;
            }
            FString Subject;
            int32 Count = 0;
            if (!(*Entry)->TryGetStringField(TEXT("file"), Subject) || !(*Entry)->TryGetNumberField(TEXT("count"), Count)
                || Subject.IsEmpty() || Count < 1) {
                OutError = FString::Printf(
                    TEXT("arch/baseline.json entry for %s needs a \"file\" subject and a positive \"count\"."), *Rule);
                return false;
            }
            Allowances.FindOrAdd(Rule).FindOrAdd(Subject) += Count;
        }
        return true;
    }

    /** How many failures of Rule the baseline lets Subject keep. */
    int32 Allowance(const FString &Rule, const FString &Subject) const {
        const TMap<FString, int32> *Subjects = Allowances.Find(Rule);
        const int32 *Count = Subjects ? Subjects->Find(Subject) : nullptr;
        return Count ? *Count : 0;
    }

    TArray<FString> Subjects(const FString &Rule) const {
        TArray<FString> Out;
        if (const TMap<FString, int32> *Recorded = Allowances.Find(Rule)) {
            Recorded->GenerateKeyArray(Out);
        }
        Out.Sort();
        return Out;
    }

private:
    TMap<FString, TMap<FString, int32>> Allowances;
};
