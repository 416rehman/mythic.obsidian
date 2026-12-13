#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/GameInstance.h"
#include "Itemization/Affixes/MythicItemizationDataRegistrySubsystem.h"
#include "Itemization/ItemizationSubsystem.h"
#include "Misc/AutomationTest.h"

struct FMythicTestItemCatalog {
    double Deadline = FPlatformTime::Seconds() + 20;

    bool RunWhenReady(FAutomationTestBase &Test, UGameInstance &Game, TFunctionRef<void()> Exercise) const {
        auto *Registry = Game.GetSubsystem<UMythicItemizationDataRegistrySubsystem>();
        auto *Catalog = Game.GetSubsystem<UItemizationSubsystem>();
        if (Registry && Registry->IsActiveRulesetReady() && Catalog && Catalog->AreItemCreationClosuresPrewarmed()) {
            Exercise();
        } else if (FPlatformTime::Seconds() < Deadline) {
            return false;
        } else {
            Test.AddError(TEXT("the shipped item catalog and affix rules did not finish loading"));
        }
        return true;
    }
};
#endif
