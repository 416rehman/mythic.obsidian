
#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "MythicCodexTypes.h"
#include "MythicCodexComponent.generated.h"

class UMythicBestiaryEntry;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FMythicOnBestiaryUpdated, FGameplayTag, Key);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FMythicOnTermDiscovered, FGameplayTag, Term);

UCLASS(ClassGroup = (Mythic), meta = (BlueprintSpawnableComponent))
class MYTHIC_API UMythicCodexComponent : public UActorComponent {
    GENERATED_BODY()

public:
    UMythicCodexComponent();

    /** A kill is also a sighting. Only the server can grant credit. */
    UFUNCTION(BlueprintCallable, Category = "Knowledge|Bestiary")
    void ServerRegisterBestiaryKill(FGameplayTag Key);

    /** The first confirmed sighting unlocks the entry without awarding a kill. */
    UFUNCTION(BlueprintCallable, Category = "Knowledge|Bestiary")
    void ServerRegisterEncounter(FGameplayTag Key);

    /** Only a newly learned term triggers a notification. */
    UFUNCTION(BlueprintCallable, Category = "Knowledge|Glossary")
    void ServerDiscoverTerm(FGameplayTag Term);

    UFUNCTION(BlueprintPure, Category = "Knowledge|Bestiary")
    EMythicCodexTier GetBestiaryTier(FGameplayTag Key) const;

    UFUNCTION(BlueprintPure, Category = "Knowledge|Bestiary")
    bool HasFullBestiaryTier(FGameplayTag Key) const {
        return GetBestiaryTier(Key) == EMythicCodexTier::Full;
    }

    UFUNCTION(BlueprintPure, Category = "Knowledge|Bestiary")
    int32 GetKillCount(FGameplayTag Key) const;

    UFUNCTION(BlueprintPure, Category = "Knowledge|Glossary")
    bool HasDiscoveredTerm(FGameplayTag Term) const { return DiscoveredTerms.HasTagExact(Term); }

    const TArray<FMythicBestiaryRecord> &GetAllBestiaryRecords() const { return Bestiary; }
    const FGameplayTagContainer &GetDiscoveredTerms() const { return DiscoveredTerms; }

    void RestoreCodex(const TArray<FMythicBestiaryRecord> &SavedBestiary, const TArray<FGameplayTag> &SavedTerms);

    // ── Events ──
    UPROPERTY(BlueprintAssignable, Category = "Knowledge|Bestiary")
    FMythicOnBestiaryUpdated OnBestiaryUpdated;

    UPROPERTY(BlueprintAssignable, Category = "Knowledge|Glossary")
    FMythicOnTermDiscovered OnTermDiscovered;

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override;

protected:
    // Per-archetype kill/encounter records. COND_OwnerOnly: private per-player discovery progress on a net-everyone
    // PlayerState (mirrors NarrativeState::StoryTags). Small + rarely mutated → a plain replicated array is fine.
    UPROPERTY(ReplicatedUsing = OnRep_Bestiary, BlueprintReadOnly, Category = "Knowledge|Bestiary")
    TArray<FMythicBestiaryRecord> Bestiary;

    // Discovered glossary terms. Same COND_OwnerOnly rationale.
    UPROPERTY(ReplicatedUsing = OnRep_DiscoveredTerms, BlueprintReadOnly, Category = "Knowledge|Glossary")
    FGameplayTagContainer DiscoveredTerms;

    UFUNCTION()
    void OnRep_Bestiary();

    UFUNCTION()
    void OnRep_DiscoveredTerms();

private:
    void AdvanceBestiary(FGameplayTag Key, bool bKill);
    void NotifyDiscovery(const UMythicBestiaryEntry &Page, EMythicCodexTier Tier) const;
    FMythicBestiaryRecord &FindOrAddRecord(const FGameplayTag &Key);
    const UMythicBestiaryEntry *FindPage(FGameplayTag Key) const;
    void SetMastery(const UMythicBestiaryEntry &Page, bool bFull) const;

    TMap<FGameplayTag, FMythicBestiaryRecord> ClientBestiaryShadow;
    FGameplayTagContainer ClientTermsShadow;
    bool bClientBestiarySeeded = false;
    bool bClientTermsSeeded = false;
};
