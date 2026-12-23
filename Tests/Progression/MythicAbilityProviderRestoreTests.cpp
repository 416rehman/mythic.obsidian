#include "Misc/AutomationTest.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "Player/MythicPlayerController.h"
#include "Player/Proficiency/ProficiencyComponent.h"
#include "Player/Proficiency/ProficiencyDefinition.h"
#include "Subsystem/SaveSystem/Character/SavedProficiency.h"
#include "Itemization/Affixes/MythicItemizationDataRegistrySubsystem.h"
#include "UObject/StrongObjectPtr.h"

namespace {
class FMatureAbilityProviderRestore final : public IAutomationLatentCommand {
    FAutomationTestBase* Test;
    TStrongObjectPtr<UGameInstance> Game;
    double Deadline=FPlatformTime::Seconds()+20;
public:
    explicit FMatureAbilityProviderRestore(FAutomationTestBase* InTest,UGameInstance* InGame):Test(InTest),Game(InGame) {}
    virtual bool Update() override {
        auto* Registry=Game->GetSubsystem<UMythicItemizationDataRegistrySubsystem>();
        auto* Catalog=Game->GetSubsystem<UMythicAbilityCatalog>();
        if (!Registry->IsCoreSemanticReady() || !Catalog->IsReady()) {
            if (FPlatformTime::Seconds()<Deadline) return false;
            Test->AddError(TEXT("Configured semantic data and ability catalogue did not become ready within 20 seconds"));
            DestroyOwnedAbilityTestWorld(Game.Get()); return true;
        }
        auto* Player=Game->GetWorld()->SpawnActor<AMythicPlayerState>(); InitializeAbilityTestPlayer(Player,false);
        auto* PC=Game->GetWorld()->SpawnActor<AMythicPlayerController>(); PC->PlayerState=Player; Player->SetOwner(PC);
        auto* Skills=Player->GetSkillComponent(); auto* ASC=Player->GetCombatComponent();
        auto* Component=PC->GetProficiencyComponent();
        auto* Combat=LoadObject<UProficiencyDefinition>(nullptr,TEXT("/Game/Mythic/Proficiencies/Combat_Proficiency.Combat_Proficiency"));
        if (!Test->TestNotNull(TEXT("published Combat provider loads"),Combat)) { DestroyOwnedAbilityTestWorld(Game.Get()); return true; }
        FProficiency Track; Track.Definition=Combat; Component->Proficiencies={Track};
        FSerializedProficiencyData Saved; Saved.ProficiencyDefinition=Combat;
        Saved.CurrentXP=UProficiencyDefinition::CalcCumulativeXPForLevel(15,Combat)+0.5f;
        Test->TestTrue(TEXT("mature fixture starts with no new skill progress"),Skills->GetSkillProgress().IsEmpty());
        if (!Test->TestTrue(TEXT("legacy proficiency payload restores through the typed save helper"),FSerializedProficiencyHelper::Deserialize(Component,{Saved}))) {
            DestroyOwnedAbilityTestWorld(Game.Get()); return true;
        }
        Component->ApplyLoadedProficiencies();
        int32 Level=0;
        Test->TestTrue(TEXT("restored Combat XP resolves to level 15"),Component->TryGetLevelForDefinition(Combat,Level) && Level==15);
        for (const TCHAR* Identity:{TEXT("CinderLash"),TEXT("Winterbite"),TEXT("MortalMolt")}) {
            auto* Definition=LoadObject<UMythicSkillDefinition>(nullptr,*FString::Printf(TEXT("/Game/Mythic/Progression/Abilities/DA_Ability_%s.DA_Ability_%s"),Identity,Identity));
            Test->TestTrue(*FString::Printf(TEXT("mature milestone replay recovers %s without a prior progress row"),Identity),Definition && Skills->IsSkillUnlocked(Definition));
        }
        Test->TestEqual(TEXT("milestone replay creates exactly three learned rows"),Skills->GetSkillProgress().Num(),3);
        const auto HasEquipped=[Skills] {
            for (int32 Slot=0;Slot<UMythicSkillComponent::SlotCount;++Slot) if (Skills->GetWindow(Slot)) return true;
            return false;
        };
        Test->TestFalse(TEXT("learning equips nothing"),HasEquipped());
        TArray<FGameplayAttribute> Attributes; ASC->GetAllAttributes(Attributes);
        TMap<FGameplayAttribute,float> Before;
        for (const auto& Attribute:Attributes) Before.Add(Attribute,ASC->GetNumericAttributeBase(Attribute));
        Component->ApplyLoadedProficiencies();
        Test->TestEqual(TEXT("repeat mature replay cannot duplicate learned rows"),Skills->GetSkillProgress().Num(),3);
        for (const auto& Row:Before) Test->TestTrue(*FString::Printf(TEXT("repeat replay preserves permanent base %s"),*Row.Key.GetName()),FMath::IsNearlyEqual(Row.Value,ASC->GetNumericAttributeBase(Row.Key)));
        Test->TestFalse(TEXT("a repeated replay equips nothing"),HasEquipped());
        const auto Server=Component->GetSummary(0);
        Test->TestFalse(TEXT("a level 15 fighter still has a milestone ahead"),Server.NextMilestoneName.IsEmpty());
        // Only the server restores this component. An owning client has the roster and the stats, nothing else.
        Component->ASC=nullptr; Component->Proficiencies={Track};
        const auto Client=Component->GetSummary(0);
        Test->TestEqual(TEXT("the owning client reads the same level"),Client.Level,Server.Level);
        Test->TestEqual(TEXT("the owning client reads the same XP"),Client.CurrentXP,Server.CurrentXP);
        Test->TestEqual(TEXT("the owning client names the same next milestone"),Client.NextMilestoneName.ToString(),Server.NextMilestoneName.ToString());
        Test->TestEqual(TEXT("the owning client places it at the same level"),Client.NextMilestoneLevel,Server.NextMilestoneLevel);
        DestroyOwnedAbilityTestWorld(Game.Get()); return true;
    }
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicMatureAbilityProviderTest,"Mythic.Progression.Skills.MatureProficiencyProviderRestore",EAutomationTestFlags::EditorContext|EAutomationTestFlags::ProductFilter)
bool FMythicMatureAbilityProviderTest::RunTest(const FString&) {
    auto* Game=NewObject<UGameInstance>(GEngine); Game->InitializeStandalone();
    Game->GetSubsystem<UMythicItemizationDataRegistrySubsystem>()->RequestCoreSemanticDataAsync(FOnMythicItemizationDataReady::CreateLambda([](bool) {}));
    ADD_LATENT_AUTOMATION_COMMAND(FMatureAbilityProviderRestore(this,Game));
    return true;
}
#endif
