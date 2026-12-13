#include "World/Digging/MythicDiggingSubsystem.h"

#include "Engine/World.h"
#include "Itemization/MythicLootSettings.h"
#include "Mythic.h"
#include "World/Digging/MythicDigSiteRules.h"

const UMythicDigSiteRegistry *UMythicDiggingSubsystem::GetRegistry() const {
    return GetDefault<UMythicLootSettings>()->DigSiteRegistry.Get();
}

bool UMythicDiggingSubsystem::ServerResolveAndConsumeAt(const FVector &DigLoc, FMythicDigSiteEntry &OutEntry) {
    const UWorld *World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client) {
        return false;
    }

    const UMythicDigSiteRegistry *Reg = GetRegistry();
    if (!Reg) {
        return false;
    }

    FMythicDigSiteEntry Entry;
    const bool bSiteExists = Reg->FindSiteAtLocation(DigLoc, Entry);
    const bool bAlreadyConsumed = bSiteExists && ConsumedSiteIds.Contains(Entry.SiteId);

    if (!MythicDigSite::ShouldYieldBuriedFind(bSiteExists, bSiteExists, bAlreadyConsumed)) {
        return false;
    }

    ConsumedSiteIds.Add(Entry.SiteId);
    OutEntry = Entry;
    UE_LOG(Myth, Log, TEXT("Digging: buried find '%s' (site %d) unearthed + consumed."), *Entry.DisplayName.ToString(), Entry.SiteId);
    return true;
}
