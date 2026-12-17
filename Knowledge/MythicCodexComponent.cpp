#include "MythicCodexComponent.h"

#include "Mythic.h"
#include "Net/UnrealNetwork.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemInterface.h"
#include "Engine/GameInstance.h"
#include "Knowledge/MythicBestiaryEntry.h"
#include "Knowledge/MythicCodexRegistry.h"
#include "GameFramework/PlayerState.h"
#include "Player/MythicPlayerController.h"
#include "UI/HUD/MythicHudNotice.h"

UMythicCodexComponent::UMythicCodexComponent() {
    PrimaryComponentTick.bCanEverTick = false;
    SetIsReplicatedByDefault(true);
}

void UMythicCodexComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const {
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(UMythicCodexComponent, Bestiary, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UMythicCodexComponent, DiscoveredTerms, COND_OwnerOnly);
}

FMythicBestiaryRecord &UMythicCodexComponent::FindOrAddRecord(const FGameplayTag &Key) {
    for (FMythicBestiaryRecord &Record : Bestiary) {
        if (Record.Key == Key) {
            return Record;
        }
    }
    FMythicBestiaryRecord &NewRecord = Bestiary.AddDefaulted_GetRef();
    NewRecord.Key = Key;
    return NewRecord;
}

const UMythicBestiaryEntry *UMythicCodexComponent::FindPage(FGameplayTag Key) const {
    UGameInstance *Game = GetWorld() ? GetWorld()->GetGameInstance() : nullptr;
    const auto *Registry = Game ? Game->GetSubsystem<UMythicCodexRegistry>() : nullptr;
    return Registry ? Registry->FindBestiaryEntry(Key) : nullptr;
}

void UMythicCodexComponent::ServerRegisterBestiaryKill(FGameplayTag Key) {
    AdvanceBestiary(Key, true);
}

void UMythicCodexComponent::ServerRegisterEncounter(FGameplayTag Key) {
    AdvanceBestiary(Key, false);
}

void UMythicCodexComponent::AdvanceBestiary(FGameplayTag Key, bool bKill) {
    if (!GetOwner() || !GetOwner()->HasAuthority()) return;
    const auto *Page = FindPage(Key);
    if (!Page) return;
    auto &Record = FindOrAddRecord(Key);
    if (Record.bEncountered && !bKill) return;
    const auto Previous = Page->Tier(Record);
    Record.bEncountered = true;
    if (bKill) ++Record.KillCount;
    const auto Tier = Page->Tier(Record);
    if (Tier != Previous) {
        if (Tier == EMythicCodexTier::Full) SetMastery(*Page, true);
        NotifyDiscovery(*Page, Tier);
    }
    OnBestiaryUpdated.Broadcast(Key);
}

void UMythicCodexComponent::SetMastery(const UMythicBestiaryEntry &Page, bool bFull) const {
    const auto *Provider = Cast<IAbilitySystemInterface>(GetOwner());
    if (auto *ASC = Provider ? Provider->GetAbilitySystemComponent() : nullptr) {
        const FGameplayTag Tag = Page.MasteryTag();
        if (Tag.IsValid()) ASC->SetLooseGameplayTagCount(Tag, bFull ? 1 : 0);
    }
}

void UMythicCodexComponent::NotifyDiscovery(const UMythicBestiaryEntry &Page, EMythicCodexTier Tier) const {
    const auto *Player = Cast<APlayerState>(GetOwner());
    auto *Viewer = Player ? Cast<AMythicPlayerController>(Player->GetPlayerController()) : nullptr;
    if (!Viewer) return;

    FMythicHudNotice Notice;
    Notice.Kind = EMythicNoticeKind::Progression;
    Notice.StackKey = Page.CodexKey.GetTagName();
    if (Tier == EMythicCodexTier::Sighted) {
        Notice.Text = FText::Format(NSLOCTEXT("Mythic", "BestiarySighting", "{0} sighted"), Page.DisplayName);
    } else if (Tier == EMythicCodexTier::Basic) {
        Notice.Text = FText::Format(NSLOCTEXT("Mythic", "BestiaryNotes", "Field notes on {0}"), Page.DisplayName);
        Notice.Detail = Page.DropHint;
    } else {
        Notice.Text = FText::Format(NSLOCTEXT("Mythic", "BestiaryMastery", "{0} mastered"), Page.DisplayName);
    }
    Viewer->ClientRaiseHudNotice(Notice);
}

void UMythicCodexComponent::ServerDiscoverTerm(FGameplayTag Term) {
    const AActor *Owner = GetOwner();
    if (!Owner || !Owner->HasAuthority() || !Term.IsValid()) {
        return;
    }
    if (DiscoveredTerms.HasTagExact(Term)) {
        return;
    }
    DiscoveredTerms.AddTag(Term);
    OnTermDiscovered.Broadcast(Term);
}

EMythicCodexTier UMythicCodexComponent::GetBestiaryTier(FGameplayTag Key) const {
    for (const FMythicBestiaryRecord &Record : Bestiary) {
        if (Record.Key == Key) {
            const auto *Page = FindPage(Key);
            return Page ? Page->Tier(Record) : EMythicCodexTier::Unknown;
        }
    }
    return EMythicCodexTier::Unknown;
}

int32 UMythicCodexComponent::GetKillCount(FGameplayTag Key) const {
    for (const FMythicBestiaryRecord &Record : Bestiary) {
        if (Record.Key == Key) {
            return Record.KillCount;
        }
    }
    return 0;
}

void UMythicCodexComponent::RestoreCodex(const TArray<FMythicBestiaryRecord> &SavedBestiary, const TArray<FGameplayTag> &SavedTerms) {
    const AActor *Owner = GetOwner();
    if (!Owner || !Owner->HasAuthority()) {
        return;
    }
    TSet<const UMythicBestiaryEntry *> PreviousMastery;
    for (const auto &Record : Bestiary) {
        if (const auto *Page = FindPage(Record.Key); Page && Page->Tier(Record) == EMythicCodexTier::Full) {
            PreviousMastery.Add(Page);
        }
    }
    Bestiary.Reset(SavedBestiary.Num());
    for (const auto &Record : SavedBestiary) {
        const auto *Page = FindPage(Record.Key);
        if (!Page || Record.KillCount < 0) continue;
        Bestiary.Add(Record);
        if (Page->Tier(Record) == EMythicCodexTier::Full) {
            PreviousMastery.Remove(Page);
            SetMastery(*Page, true);
        }
    }
    for (const auto *Page : PreviousMastery) SetMastery(*Page, false);
    DiscoveredTerms.Reset();
    for (const auto Term : SavedTerms) {
        if (Term.IsValid()) DiscoveredTerms.AddTag(Term);
    }
    UE_LOG(MythSaveLoad, Log, TEXT("Codex: %s restored %d bestiary records, %d terms"),
           *GetNameSafe(Owner), Bestiary.Num(), DiscoveredTerms.Num());
}

void UMythicCodexComponent::OnRep_Bestiary() {
    const bool bInitialSync = !bClientBestiarySeeded;
    bClientBestiarySeeded = true;
    for (const FMythicBestiaryRecord &Record : Bestiary) {
        const FMythicBestiaryRecord *Shadow = ClientBestiaryShadow.Find(Record.Key);
        if (!bInitialSync && (!Shadow || Shadow->KillCount != Record.KillCount || Shadow->bEncountered != Record.bEncountered)) {
            OnBestiaryUpdated.Broadcast(Record.Key);
        }
        ClientBestiaryShadow.Add(Record.Key, Record);
    }
}

void UMythicCodexComponent::OnRep_DiscoveredTerms() {
    const bool bInitialSync = !bClientTermsSeeded;
    bClientTermsSeeded = true;
    for (const FGameplayTag &Term : DiscoveredTerms) {
        if (!bInitialSync && !ClientTermsShadow.HasTagExact(Term)) {
            OnTermDiscovered.Broadcast(Term);
        }
    }
    ClientTermsShadow = DiscoveredTerms;
}
