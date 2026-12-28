#include "Misc/AutomationTest.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "GAS/MythicEventComponent.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "Tests/Combat/MythicAbilityWindowTestFixture.h"
#include "Rewards/AbilityReward.h"
#include "Subsystem/SaveSystem/Character/CharacterData.h"
#include "GAS/Abilities/MythicGA_AbilityWindow.h"
#include "GAS/Life/MythicLifeComponent.h"
#include "GAS/MythicEffectContext.h"
#include "GAS/MythicTags_GAS.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAbilityCharacterOwnershipTest,"Mythic.Progression.Skills.AbilityCharacterOwnership",EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FAbilityCharacterOwnershipTest::RunTest(const FString&) {
    auto* Game=NewObject<UGameInstance>(GEngine); Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    auto* World=Game->GetWorld(); auto* Player=World->SpawnActor<AMythicPlayerState>();
    InitializeAbilityTestPlayer(Player); auto* Skills=Player->GetSkillComponent();
    auto* Shipped=LoadObject<UMythicSkillDefinition>(nullptr,TEXT("/Game/Mythic/Progression/Abilities/DA_Ability_CinderLash.DA_Ability_CinderLash"));
    if (!TestNotNull(TEXT("the shipped definition supplies a real duration cooldown"),Shipped)) return false;
    const auto MakeDefinition=[&]() {
        auto* Definition=DuplicateObject<UMythicSkillDefinition>(Shipped,GetTransientPackage());
        Definition->RuntimeAbility = UMythicAbilityWindowTestProbe::StaticClass();
        Definition->Acquisition=EMythicAbilityAcquisition::RewardOnly;
        Definition->Modifiers.Reset();
        for (const FName Id:{FName(TEXT("SavedChoiceA")),FName(TEXT("SavedChoiceB"))}) {
            auto& Modifier=Definition->Modifiers.AddDefaulted_GetRef();
            Modifier.ModifierId=Id; Modifier.PointCost=1; Modifier.RadiusDelta=10;
        }
        RegisterAbilityTestDefinition(Skills,Definition,false);
        return Definition;
    };
    auto* A=MakeDefinition(); auto* B=MakeDefinition(); auto* LearnedOnly=MakeDefinition();
    B->CooldownTag=FGameplayTag::RequestGameplayTag(TEXT("Cooldown.Ability.Winterbite"));
    LearnedOnly->CooldownTag=FGameplayTag::RequestGameplayTag(TEXT("Cooldown.Ability.ObsidianMaw"));
    TestEqual(TEXT("catalog visibility does not grant ownership"),Skills->Preflight(EMythicAbilityAction::Equip,0,A,NAME_None,false),EMythicAbilityResult::LockedAbility);
    Skills->ServerRequestAbilityAction(FGuid::NewGuid(),EMythicAbilityAction::Equip,0,A,NAME_None,false, Skills->GetRevision());
    TestNull(TEXT("a forged equip request cannot bypass the reward"),Skills->GetSkillInSlot(0));
    auto* PC=World->SpawnActor<APlayerController>(); PC->PlayerState=Player;
    auto* Reward=NewObject<UAbilityReward>(); Reward->SkillDefinition=A; FRewardContext Context(PC);
    TestTrue(TEXT("the common reward path learns the ability"),Reward->Give(Context));
    TestTrue(TEXT("reward replay is idempotent"),Reward->Give(Context));
    TestEqual(TEXT("reward replay stores one learned row"),Skills->GetSkillProgress().Num(),1);
    TestNull(TEXT("learning does not equip a skill"),Skills->GetWindow(0));
    Skills->LearnSkill(B); Skills->LearnSkill(LearnedOnly); Skills->GrantSlot();
    Skills->ServerEquipSkill(0,A); Skills->ServerEquipSkill(1,B);
    TestTrue(TEXT("Q contains its selected ability"),Skills->GetSkillInSlot(0)==A);
    TestTrue(TEXT("E contains a different selected ability"),Skills->GetSkillInSlot(1)==B);
    Skills->GrantSlot(); TestEqual(TEXT("legacy slot rewards cannot exceed four sockets"),Skills->GetUnlockedSlots(),UMythicSkillComponent::SlotCount);
    TestEqual(TEXT("forged fifth-slot requests fail"),Skills->Preflight(EMythicAbilityAction::Equip,4,LearnedOnly,NAME_None,false),EMythicAbilityResult::InvalidSlot);
    TestEqual(TEXT("ownership permits a learned ability in R"),Skills->Preflight(EMythicAbilityAction::Equip,2,LearnedOnly,NAME_None,false),EMythicAbilityResult::Success);
    TestEqual(TEXT("the fourth slot cannot duplicate Q"),Skills->Preflight(EMythicAbilityAction::Equip,3,A,NAME_None,false),EMythicAbilityResult::EquippedElsewhere);
    if (!TestTrue(TEXT("the fixture defines stable saved transformation choices"),!A->Modifiers.IsEmpty())) return false;
    const FName ModifierId=A->Modifiers[0].ModifierId;
    Skills->ServerRequestAbilityAction(FGuid::NewGuid(),EMythicAbilityAction::Modifier,0,A,ModifierId,true, Skills->GetRevision());
    TestTrue(TEXT("the learned transformation can be selected"),Skills->IsModifierActive(A,0));
    TestTrue(TEXT("a successful cast can begin a durable cooldown"),Skills->StartCooldown(A,30));
    const int32 Revision = Skills->GetRevision();
    const auto FirstBinding = Skills->GetEquippedSkills()[0].Binding;
    const auto SecondBinding = Skills->GetEquippedSkills()[1].Binding;
    auto Move = [&](int32 Target, int32 Expected) {
        Skills->ServerRequestAbilityAction(FGuid::NewGuid(), EMythicAbilityAction::Move, Target, A, NAME_None, false, Expected);
    };
    Move(1, Revision);
    TestTrue(TEXT("One action swaps both occupied positions"), Skills->GetSkillInSlot(0) == B && Skills->GetSkillInSlot(1) == A);
    TestTrue(TEXT("Both earlier button presses are stale"), Skills->GetEquippedSkills()[0].Binding != FirstBinding &&
        Skills->GetEquippedSkills()[1].Binding != SecondBinding);
    Move(3, Revision);
    TestTrue(TEXT("The old view cannot move the new selection"), Skills->GetSkillInSlot(1) == A && !Skills->GetSkillInSlot(3));
    Move(3, Skills->GetRevision());
    TestTrue(TEXT("Move into an empty position vacates the original"), Skills->GetSkillInSlot(3) == A && !Skills->GetSkillInSlot(1));
    TestTrue(TEXT("A move keeps modifiers and cooldown"), Skills->IsModifierActive(A, 0) && Skills->GetCooldownRemaining(A) > 0.f);
    TestEqual(TEXT("A move cannot equip a skill from the library"), Skills->Preflight(
        EMythicAbilityAction::Move, 1, LearnedOnly, NAME_None, false), EMythicAbilityResult::InvalidSlot);
    Move(1, Skills->GetRevision());
    Move(0, Skills->GetRevision());
    const float Before=Skills->GetCooldownRemaining(A);
    Skills->ServerUnequipSkill(0);
    TestTrue(TEXT("unequipping does not erase cooldown"),Skills->GetCooldownRemaining(A)>=Before-.1f);
    Skills->ServerEquipSkill(0,A);
    TestTrue(TEXT("The original cooldown still blocks the skill"), Skills->GetCooldownRemaining(A) > 29);
    FSerializedCharacterData Saved;
    if (!TestTrue(TEXT("real character serialization succeeds"),FSerializedCharacterData::Serialize(Player,Saved))) return false;
    TestEqual(TEXT("all learned abilities are saved, including unequipped ones"),Saved.SkillProgress.Num(),3);
    TestEqual(TEXT("the live cooldown is part of the character save"),Saved.AbilityCooldowns.Num(),1);
    TestTrue(TEXT("cooldown shortening attempts cannot refresh the ability"),Skills->StartCooldown(A,1));
    TestTrue(TEXT("starting a shorter cooldown preserves the longer debt"),Skills->GetCooldownRemaining(A)>29);
    // Reordering authored rows must not change which behavior a saved choice means.
    if (A->Modifiers.Num()>1) A->Modifiers.Swap(0,1);
    Skills->ServerUnequipSkill(0); Skills->ServerUnequipSkill(1);
    if (!TestTrue(TEXT("real character deserialization succeeds"),FSerializedCharacterData::Deserialize(Player,Saved))) return false;
    TestTrue(TEXT("Q restores through the character integration"),Skills->GetSkillInSlot(0)==A);
    TestTrue(TEXT("E restores through the character integration"),Skills->GetSkillInSlot(1)==B);
    TestTrue(TEXT("unequipped ownership survives reload"),Skills->IsSkillUnlocked(LearnedOnly));
    TestTrue(TEXT("the active transformation follows its stable ID after reorder"),Skills->IsModifierActive(A,A->FindModifier(ModifierId)));
    TestTrue(TEXT("a fresh reload keeps the unexpired cooldown"),Skills->GetCooldownRemaining(A)>29);
    TestTrue(TEXT("restored state is ready for requests"),Skills->IsReady());
    TestTrue(TEXT("replaying the same character save is safe"),FSerializedCharacterData::Deserialize(Player,Saved));
    TestTrue(TEXT("load replay equips exactly Q and E"), Skills->GetWindow(0) && Skills->GetWindow(1) && !Skills->GetWindow(2) && !Skills->GetWindow(3));
    TestEqual(TEXT("load replay cannot duplicate ownership"),Skills->GetSkillProgress().Num(),3);
    FSerializedCharacterData RoundTrip;
    TestTrue(TEXT("the reconstructed character serializes again"),FSerializedCharacterData::Serialize(Player,RoundTrip));
    TestEqual(TEXT("cooldown debt survives the complete round trip"),RoundTrip.AbilityCooldowns.Num(),1);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAbilityLifecycleTest,"Mythic.Progression.Skills.AbilityLifecycleEvents",EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::ProductFilter)
bool FAbilityLifecycleTest::RunTest(const FString&) {
    auto* Game=NewObject<UGameInstance>(GEngine); Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    auto* Player=Game->GetWorld()->SpawnActor<AMythicPlayerState>(); InitializeAbilityTestPlayer(Player);
    auto* Avatar=InitializeAbilityTestAvatar(Player);
    if (!TestNotNull(TEXT("a real gameplay avatar owns the native life component"),Avatar)) return false;
    auto* Skills=Player->GetSkillComponent(); auto* ASC=Player->GetCombatComponent();
    // Exercise production lifecycle without depending on a retired designer prototype's behavior.
    auto* Shipped=MakeAbilityWindowTestDefinition(GetTransientPackage(),FGameplayTag::RequestGameplayTag(TEXT("Cooldown.Ability.CinderLash")));
    if (!FillAbilityTestStamina(*ASC, 100.f)) return false;
    auto* Life=UMythicLifeComponent::FindHealthComponent(Avatar);
    if (!TestNotNull(TEXT("production actor initialization populates the cached life component"),Life)) return false;
    if (!TestTrue(TEXT("the real avatar life component is initialized"),Life->IsInitialized())) return false;
    if (!TestTrue(TEXT("the real avatar can pay stamina"),Life->CanSpendStamina(10))) return false;
    TestTrue(TEXT("the combat component points at the possessed avatar"),ASC->GetAvatarActor()==Avatar && Avatar->GetPlayerState()==Player);
    int32 Begins=0,Ends=0; FGuid BegunActivation;
    auto Begin=UMythicEventComponent::On(*ASC, GAS_EVENT_SKILL_BEGIN).AddLambda([&](const FMythicEventData* Event) {
        ++Begins;
        const auto* Context=Event->ContextHandle.Get();
        TestTrue(TEXT("skill lifecycle carries its source and activation identity"),Context && Context->DamageOrigin==GAS_HIT_SKILL && Context->SourceActivationId.IsValid());
        if (Context) BegunActivation=Context->SourceActivationId;
        TestNull(TEXT("a solo cast cannot target its caster for Other talents"),Event->Target.Get());
    });
    auto End=UMythicEventComponent::On(*ASC, GAS_EVENT_SKILL_END).AddLambda([&](const FMythicEventData* Event) {
        ++Ends;
        const auto* Context=Event->ContextHandle.Get();
        TestTrue(TEXT("finish event belongs to the committed cast"),Context && Context->SourceActivationId==BegunActivation);
        TestNull(TEXT("solo finish does not debuff the caster"),Event->Target.Get());
    });
    for (int32 Attempt=0;Attempt<2;++Attempt) {
        auto* Definition=DuplicateObject<UMythicSkillDefinition>(Shipped,GetTransientPackage());
        if (Attempt) Definition->CooldownTag=FGameplayTag::RequestGameplayTag(TEXT("Cooldown.Ability.Winterbite"));
        RegisterAbilityTestDefinition(Skills,Definition); Skills->ServerEquipSkill(0,Definition);
        auto *Window = Skills->GetWindow(0);
        if (!TestNotNull(TEXT("equipped runtime exists before activation"), Window)) break;
        TestTrue(TEXT("the equipped skill is ready and affordable"), Window->CanStart() && Skills->GetCooldownRemaining(Definition) == 0.f);
        TestTrue(TEXT("authority can activate the equipped ability"), Skills->PressSkill(0));
        TestTrue(TEXT("the authored ability committed"),Window->IsWindowAuthority());
        Window->EndAbilityWindow(Attempt ? EMythicAbilityWindowEnd::Cancelled:EMythicAbilityWindowEnd::Completed);
    }
    TestEqual(TEXT("each committed cast publishes one begin"),Begins,2);
    TestEqual(TEXT("cancellation does not publish a finish reward"),Ends,1);
    UMythicEventComponent::On(*ASC, GAS_EVENT_SKILL_BEGIN).Remove(Begin);
    UMythicEventComponent::On(*ASC, GAS_EVENT_SKILL_END).Remove(End);
    return true;
}
#endif
