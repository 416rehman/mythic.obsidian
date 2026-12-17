
#include "MythicCodexRegistry.h"

#include "Mythic.h"
#include "Knowledge/MythicBestiaryEntry.h"
#include "Knowledge/MythicGlossaryEntry.h"
#include "Settings/MythicKnowledgeSettings.h"

FGameplayTag UMythicBestiaryEntry::MasteryTag() const {
    if (!CodexKey.MatchesTag(CODEX_BESTIARY_ROOT) || CodexKey == CODEX_BESTIARY_ROOT) return {};
    const FString Suffix = CodexKey.ToString().RightChop(CODEX_BESTIARY_ROOT.GetTag().ToString().Len());
    return FGameplayTag::RequestGameplayTag(FName(*(KNOWLEDGE_BESTIARY_FULL.GetTag().ToString() + Suffix)), false);
}

void UMythicCodexRegistry::Initialize(FSubsystemCollectionBase &Collection) {
    Super::Initialize(Collection);

    const UMythicKnowledgeSettings *Settings = GetDefault<UMythicKnowledgeSettings>();
    if (!Settings || Settings->DefaultCodexLibrary.IsNull()) {
        UE_LOG(Myth, Log, TEXT("CodexRegistry: no DefaultCodexLibrary configured — codex content lookups resolve empty."));
        return;
    }

    // Load before play so looking at an NPC never blocks on the codex.
    Library = Settings->DefaultCodexLibrary.LoadSynchronous();
    if (!Library) {
        UE_LOG(Myth, Warning, TEXT("CodexRegistry: DefaultCodexLibrary failed to load (%s)"),
               *Settings->DefaultCodexLibrary.ToString());
        return;
    }

    for (UMythicBestiaryEntry *Entry : Library->BestiaryEntries) {
        if (Entry && Entry->CodexKey.IsValid()) BestiaryByKey.Add(Entry->CodexKey, Entry);
    }
    for (UMythicGlossaryEntry *Entry : Library->GlossaryEntries) {
        if (Entry && Entry->TermKey.IsValid()) GlossaryByKey.Add(Entry->TermKey, Entry);
    }
    if (BestiaryByKey.Num() != Library->BestiaryEntries.Num() || GlossaryByKey.Num() != Library->GlossaryEntries.Num()) {
        UE_LOG(Myth, Warning, TEXT("CodexRegistry: missing or duplicate entries in %s"), *GetNameSafe(Library.Get()));
    }
}

UMythicBestiaryEntry *UMythicCodexRegistry::FindBestiaryEntry(FGameplayTag CodexKey) const {
    return BestiaryByKey.FindRef(CodexKey).Get();
}

UMythicGlossaryEntry *UMythicCodexRegistry::FindGlossaryEntry(FGameplayTag TermKey) const {
    return GlossaryByKey.FindRef(TermKey).Get();
}

TArray<UMythicBestiaryEntry *> UMythicCodexRegistry::GetAllBestiaryEntries() const {
    TArray<UMythicBestiaryEntry *> Out;
    if (!Library) return Out;
    Out.Reserve(BestiaryByKey.Num());
    for (UMythicBestiaryEntry *Entry : Library->BestiaryEntries) {
        if (Entry && FindBestiaryEntry(Entry->CodexKey) == Entry) Out.Add(Entry);
    }
    return Out;
}

TArray<UMythicGlossaryEntry *> UMythicCodexRegistry::GetAllGlossaryEntries() const {
    TArray<UMythicGlossaryEntry *> Out;
    if (!Library) return Out;
    Out.Reserve(GlossaryByKey.Num());
    for (UMythicGlossaryEntry *Entry : Library->GlossaryEntries) {
        if (Entry && FindGlossaryEntry(Entry->TermKey) == Entry) Out.Add(Entry);
    }
    return Out;
}
