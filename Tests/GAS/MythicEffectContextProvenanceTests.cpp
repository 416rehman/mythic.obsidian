#include "Misc/AutomationTest.h"
#include "GAS/MythicTags_GAS.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/NPCs/MythicNPCCharacter.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GAS/Abilities/MythicGA_Rune.h"
#include "GAS/Abilities/MythicGA_Skill.h"
#include "GAS/Abilities/MythicGA_Triggered.h"
#include "GAS/Abilities/MythicWeaponAttackAbility.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/MythicAbilitySystemComponent.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "Itemization/Inventory/Fragments/Actionable/AttackFragment.h"
#include "Itemization/Inventory/Fragments/Passive/TalentFragment.h"
#include "Misc/ScopeExit.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UObject/UnrealType.h"

#if UE_WITH_IRIS
#include "Iris/Serialization/IrisObjectReferencePackageMap.h"
#include "UObject/StrongObjectPtr.h"
#endif

namespace {

FMythicGameplayEffectContext MakeSourcedContext(const UGameplayAbility *Ability, const UObject *Source, const FGameplayTag Origin) {
    FMythicGameplayEffectContext Context;
    Context.SetAbility(Ability);
    Context.AddSourceObject(Source);
    Context.DamageOrigin = Origin;
    return Context;
}

#if UE_WITH_IRIS
struct FContextWire {
    TArray<uint8> Bytes;
    int64 Bits = 0;
    UE::Net::FIrisPackageMapExports Exports;
};

// The package map Iris hands this context's NetSerialize, used the way FLastResortPropertyNetSerializer uses it:
// object references leave the bit stream as indices into the captured exports and resolve from them on read.
bool WriteContext(UIrisObjectReferencePackageMap *Map, const FMythicGameplayEffectContext &Context, FContextWire &Out) {
    FMythicGameplayEffectContext Source = Context;
    UE::Net::FIrisObjectReferencePackageMapWriteScope Scope(Map, &Out.Exports);
    FNetBitWriter Writer(Map, 8192);
    bool bSaved = false;
    Source.NetSerialize(Writer, Map, bSaved);
    Out.Bits = Writer.GetNumBits();
    Out.Bytes = *Writer.GetBuffer();
    return bSaved && !Writer.IsError();
}

bool ReadContext(UIrisObjectReferencePackageMap *Map, const FContextWire &Wire, FMythicGameplayEffectContext &Out) {
    const UE::Net::FNetTokenResolveContext ResolveContext{};
    UE::Net::FIrisObjectReferencePackageMapReadScope Scope(Map, &Wire.Exports, &ResolveContext);
    FNetBitReader Reader(Map, Wire.Bytes.GetData(), Wire.Bits);
    bool bLoaded = false;
    Out.NetSerialize(Reader, Map, bLoaded);
    return bLoaded && !Reader.IsError() && Reader.GetPosBits() == Wire.Bits;
}

bool RoundTripContext(UIrisObjectReferencePackageMap *Map, const FMythicGameplayEffectContext &Source,
                      FMythicGameplayEffectContext &OutLoaded, int64 &OutBits) {
    FContextWire Wire;
    if (!WriteContext(Map, Source, Wire)) {
        return false;
    }
    OutBits = Wire.Bits;
    return ReadContext(Map, Wire, OutLoaded);
}
#endif

}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicProvenanceSourceRulesTest,
    "Mythic.Stats.Provenance.SourceRules",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicProvenanceSourceRulesTest::RunTest(const FString &Parameters) {
    const UGameplayAbility *Talent = GetDefault<UMythicGA_Triggered>();
    const UGameplayAbility *Skill = GetDefault<UMythicGA_Skill>();
    const UObject *Helmet = GetDefault<UTalentFragment>();
    const UObject *Weapon = GetDefault<UAttackFragment>();
    const UMythicStatusEffectDefinition *Status = GetDefault<UMythicStatusEffectDefinition>();

    TestTrue(TEXT("an effect from a talent fragment is a talent's"),
             MythicEffectOrigin::Classify(Talent, Helmet) == GAS_HIT_TALENT);
    TestTrue(TEXT("a talent fragment names the origin even with no ability"),
             MythicEffectOrigin::Classify(nullptr, Helmet) == GAS_HIT_TALENT);
    TestTrue(TEXT("a skill ability is a skill"), MythicEffectOrigin::Classify(Skill, nullptr) == GAS_HIT_SKILL);
    TestTrue(TEXT("a rune ability is a rune"),
             MythicEffectOrigin::Classify(GetDefault<UMythicGA_Rune>(), nullptr) == GAS_HIT_RUNE);
    TestTrue(TEXT("an attack fragment outside any item is not a weapon hit"),
             MythicEffectOrigin::Classify(Talent, Weapon) == FGameplayTag{});

    const FMythicGameplayEffectContext Own = MakeSourcedContext(Talent, Helmet, GAS_HIT_TALENT);
    TestTrue(TEXT("the same ability on the same source is one source, whatever the origin"),
             FMythicGameplayEffectContext::IsSameSource(Own, MakeSourcedContext(Talent, Helmet, FGameplayTag{})));
    TestFalse(TEXT("the same talent on another item is another source"),
              FMythicGameplayEffectContext::IsSameSource(Own, MakeSourcedContext(Talent, Weapon, GAS_HIT_TALENT)));
    TestFalse(TEXT("another ability on the same item is another source"),
              FMythicGameplayEffectContext::IsSameSource(Own, MakeSourcedContext(Skill, Helmet, GAS_HIT_TALENT)));
    TestFalse(TEXT("two unattributed effects are not one source"),
              FMythicGameplayEffectContext::IsSameSource(MakeSourcedContext(Talent, nullptr, GAS_HIT_TALENT),
                                                         MakeSourcedContext(Talent, nullptr, GAS_HIT_TALENT)));

    FMythicGameplayEffectContext StatusContext = MakeSourcedContext(Talent, Helmet, GAS_HIT_PERIODIC);
    StatusContext.SetStatusDefinition(Status);
    TestTrue(TEXT("a status names its definition"), StatusContext.GetStatusDefinition() == Status);

    FMythicGameplayEffectContext Reaction = MakeSourcedContext(Talent, Helmet, GAS_HIT_TALENT);
    TestFalse(TEXT("a fresh context has no cause"), Reaction.HasCause());
    Reaction.SetCause(StatusContext, 2);
    TestTrue(TEXT("a cause from this ability and source is a same-source cause, whatever its origin"),
             Reaction.HasCause() && Reaction.IsCauseSameSource());
    TestTrue(TEXT("the cause keeps its origin and the firing clause"),
             Reaction.GetCauseOrigin() == GAS_HIT_PERIODIC && Reaction.GetTriggerClause() == 2);

    Reaction.SetCause(MakeSourcedContext(Skill, Weapon, GAS_HIT_DIRECTWEAPON), 1);
    TestFalse(TEXT("a kill by another source is not this source"), Reaction.IsCauseSameSource());
    TestTrue(TEXT("a cross-source cause names the other ability and source"),
             Reaction.GetCauseAbility() == Skill && Reaction.GetCauseSourceObject() == Weapon);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicProvenanceAbilityOriginTest,
    "Mythic.Stats.Provenance.AbilityOrigin",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicProvenanceAbilityOriginTest::RunTest(const FString &Parameters) {
    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    UWorld *World = Game->GetWorld();
    if (!TestNotNull(TEXT("standalone world exists"), World)) {
        return false;
    }

    AActor *Owner = World->SpawnActor<AActor>();
    UMythicAbilitySystemComponent *ASC = NewObject<UMythicAbilitySystemComponent>(Owner);
    ASC->RegisterComponent();
    ASC->InitAbilityActorInfo(Owner, Owner);
    UTalentFragment *Helmet = NewObject<UTalentFragment>(Owner);
    const FGameplayAbilitySpecHandle TalentHandle =
        ASC->GiveAbility(FGameplayAbilitySpec(UMythicGA_Triggered::StaticClass(), 1, INDEX_NONE, Helmet));
    const FGameplayAbilitySpecHandle OtherHandle =
        ASC->GiveAbility(FGameplayAbilitySpec(UMythicGA_Triggered::StaticClass(), 1, INDEX_NONE, Owner));

    const auto MakeAbilityContext = [ASC](const FGameplayAbilitySpecHandle Handle) {
        const FGameplayAbilitySpec *Spec = ASC->FindAbilitySpecFromHandle(Handle);
        const UGameplayAbility *Instance = Spec ? Spec->GetPrimaryInstance() : nullptr;
        return Instance ? Instance->MakeEffectContext(Handle, ASC->AbilityActorInfo.Get()) : FGameplayEffectContextHandle();
    };
    const FGameplayEffectContextHandle TalentContextHandle = MakeAbilityContext(TalentHandle);
    const FGameplayEffectContextHandle OtherContextHandle = MakeAbilityContext(OtherHandle);
    const FMythicGameplayEffectContext *TalentContext = FMythicGameplayEffectContext::ExtractEffectContext(TalentContextHandle);
    const FMythicGameplayEffectContext *OtherContext = FMythicGameplayEffectContext::ExtractEffectContext(OtherContextHandle);
    if (!TestNotNull(TEXT("a talent granted from its fragment builds its context"), TalentContext)
        || !TestNotNull(TEXT("the same ability granted from its owner builds its context"), OtherContext)) {
        return false;
    }
    TestTrue(TEXT("the talent's context names the fragment it was granted from"), TalentContext->GetSourceObject() == Helmet);
    TestTrue(TEXT("an effect from a talent's ability is the talent's"), TalentContext->DamageOrigin == GAS_HIT_TALENT);
    TestTrue(TEXT("the same ability granted from anything else is not a talent's"),
             OtherContext->DamageOrigin == FGameplayTag{});

    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AMythicNPCCharacter *NPC = World->SpawnActor<AMythicNPCCharacter>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    const FClassProperty *AttackProperty = FindFProperty<FClassProperty>(AMythicNPCCharacter::StaticClass(), TEXT("AttackAbility"));
    if (!TestNotNull(TEXT("an NPC spawns"), NPC) || !TestNotNull(TEXT("an NPC authors its attack ability"), AttackProperty)) {
        return false;
    }
    AttackProperty->SetObjectPropertyValue_InContainer(NPC, UMythicWeaponAttackAbility::StaticClass());
    TestTrue(TEXT("an NPC's own attack is a weapon hit"),
             MythicEffectOrigin::Classify(GetDefault<UMythicWeaponAttackAbility>(), NPC) == GAS_HIT_DIRECTWEAPON);
    TestTrue(TEXT("another ability sourced from the NPC is not"),
             MythicEffectOrigin::Classify(GetDefault<UMythicGA_Triggered>(), NPC) == FGameplayTag{});
    return true;
}

#if UE_WITH_IRIS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMythicProvenanceContextNetSerializeTest,
    "Mythic.Stats.Provenance.ContextNetSerialize",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicProvenanceContextNetSerializeTest::RunTest(const FString &Parameters) {
    TStrongObjectPtr<UIrisObjectReferencePackageMap> Map(NewObject<UIrisObjectReferencePackageMap>());
    // Class defaults are stable for networking, so every reference below takes the same path a shipped asset does.
    const UGameplayAbility *Talent = GetDefault<UMythicGA_Triggered>();
    const UGameplayAbility *Skill = GetDefault<UMythicGA_Skill>();
    const UObject *Helmet = GetDefault<UTalentFragment>();
    const UObject *Weapon = GetDefault<UAttackFragment>();
    const UMythicStatusEffectDefinition *Status = GetDefault<UMythicStatusEffectDefinition>();

    FMythicGameplayEffectContext Bare;
    Bare.DamageOrigin = GAS_HIT_TALENT;
    Bare.ReactionGeneration = 2;
    FMythicGameplayEffectContext Activated = Bare;
    Activated.SourceActivationId = FGuid::NewGuid();
    FMythicGameplayEffectContext BareLoaded;
    FMythicGameplayEffectContext ActivatedLoaded;
    int64 BareBits = 0;
    int64 ActivatedBits = 0;
    if (!TestTrue(TEXT("an origin without an activation round-trips"), RoundTripContext(Map.Get(), Bare, BareLoaded, BareBits))
        || !TestTrue(TEXT("an origin with an activation round-trips"),
                     RoundTripContext(Map.Get(), Activated, ActivatedLoaded, ActivatedBits))) {
        return false;
    }
    TestTrue(TEXT("origin and generation survive"),
             BareLoaded.DamageOrigin == GAS_HIT_TALENT && BareLoaded.ReactionGeneration == 2);
    TestFalse(TEXT("no activation id is invented"), BareLoaded.SourceActivationId.IsValid());
    TestTrue(TEXT("the activation id survives"), ActivatedLoaded.SourceActivationId == Activated.SourceActivationId);
    TestEqual(TEXT("a context without an activation id skips its 128 bits"), ActivatedBits - BareBits, int64(128));

    const FMythicGameplayEffectContext Own = MakeSourcedContext(Talent, Helmet, GAS_HIT_TALENT);
    FMythicGameplayEffectContext SameSource = Own;
    SameSource.SetCause(Own, 2);
    FMythicGameplayEffectContext OwnLoaded;
    FMythicGameplayEffectContext SameLoaded;
    int64 OwnBits = 0;
    int64 SameBits = 0;
    if (!TestTrue(TEXT("a sourced context round-trips"), RoundTripContext(Map.Get(), Own, OwnLoaded, OwnBits))
        || !TestTrue(TEXT("a same-source cause round-trips"), RoundTripContext(Map.Get(), SameSource, SameLoaded, SameBits))) {
        return false;
    }
    TestTrue(TEXT("the ability and source resolve through the package map"),
             OwnLoaded.GetAbility() == Talent && OwnLoaded.GetSourceObject() == Helmet);
    TestTrue(TEXT("the cause reads back as this source's"), SameLoaded.HasCause() && SameLoaded.IsCauseSameSource());
    TestTrue(TEXT("the cause origin and clause survive"),
             SameLoaded.GetCauseOrigin() == GAS_HIT_TALENT && SameLoaded.GetTriggerClause() == 2);
    TestTrue(TEXT("a same-source cause answers with the context's own ability and source"),
             SameLoaded.GetCauseAbility() == Talent && SameLoaded.GetCauseSourceObject() == Helmet);
    TestEqual(TEXT("a repeated source and tag take only the clause and two flags"),
              SameBits - OwnBits, int64(FMythicGameplayEffectContext::TriggerClauseNetBits + 2));

    FMythicGameplayEffectContext OtherOrigin = Own;
    OtherOrigin.SetCause(MakeSourcedContext(Talent, Helmet, GAS_HIT_DIRECTWEAPON), 1);
    FMythicGameplayEffectContext OtherLoaded;
    int64 OtherBits = 0;
    if (!TestTrue(TEXT("one source can have another hit origin"), RoundTripContext(Map.Get(), OtherOrigin, OtherLoaded, OtherBits))) {
        return false;
    }
    TestTrue(TEXT("a new origin keeps its exact tag without changing source"),
             OtherLoaded.IsCauseSameSource() && OtherLoaded.GetCauseOrigin() == GAS_HIT_DIRECTWEAPON);
    TestTrue(TEXT("the repeated origin saved the second tag"), OtherBits > SameBits);

    FMythicGameplayEffectContext CrossSource = Own;
    CrossSource.SetCause(MakeSourcedContext(Skill, Weapon, GAS_HIT_DIRECTWEAPON), 1);
    FMythicGameplayEffectContext CrossLoaded;
    int64 CrossBits = 0;
    if (!TestTrue(TEXT("a cross-source cause round-trips"), RoundTripContext(Map.Get(), CrossSource, CrossLoaded, CrossBits))) {
        return false;
    }
    TestFalse(TEXT("a cause from another source stays another source"), CrossLoaded.IsCauseSameSource());
    TestTrue(TEXT("the cross-source origin and clause survive"),
             CrossLoaded.GetCauseOrigin() == GAS_HIT_DIRECTWEAPON && CrossLoaded.GetTriggerClause() == 1);
    TestTrue(TEXT("the other source's ability survives"), CrossLoaded.GetCauseAbility() == Skill);
    TestTrue(TEXT("the other source's object survives"), CrossLoaded.GetCauseSourceObject() == Weapon);
    TestTrue(TEXT("the context keeps its own ability and source"),
             CrossLoaded.GetAbility() == Talent && CrossLoaded.GetSourceObject() == Helmet);
    // Each reference costs a presence bit and its index into the Iris exports, which packs into 8 bits below 128.
    TestEqual(TEXT("a cross-source cause pays exactly for its two references"), CrossBits - OtherBits, int64(1 + 8 + 1 + 8));

    FMythicGameplayEffectContext StatusContext = MakeSourcedContext(Talent, Helmet, GAS_HIT_PERIODIC);
    StatusContext.SetStatusDefinition(Status);
    FMythicGameplayEffectContext StatusLoaded;
    int64 StatusBits = 0;
    if (TestTrue(TEXT("a status context round-trips"), RoundTripContext(Map.Get(), StatusContext, StatusLoaded, StatusBits))) {
        TestTrue(TEXT("the status definition survives"), StatusLoaded.GetStatusDefinition() == Status);
        TestTrue(TEXT("beside the source that applied it"), StatusLoaded.GetSourceObject() == Helmet);
        TestTrue(TEXT("so a status context still matches that source after the trip"),
                 FMythicGameplayEffectContext::IsSameSource(StatusLoaded, Own));
    }

    FMythicGameplayEffectContext Full = CrossSource;
    Full.SetStatusDefinition(Status);
    Full.SourceActivationId = Activated.SourceActivationId;
    const FGameplayEffectContextHandle FullHandle(new FMythicGameplayEffectContext(Full));
    const FGameplayEffectContextHandle CopyHandle = FullHandle.Duplicate();
    if (const FMythicGameplayEffectContext *Copy = FMythicGameplayEffectContext::ExtractEffectContext(CopyHandle);
        TestNotNull(TEXT("the duplicate is a Mythic context"), Copy)) {
        TestTrue(TEXT("the duplicate keeps the cause"), Copy->HasCause() && !Copy->IsCauseSameSource()
                 && Copy->GetCauseAbility() == Skill && Copy->GetCauseSourceObject() == Weapon && Copy->GetTriggerClause() == 1);
        TestTrue(TEXT("the duplicate keeps the status"), Copy->GetStatusDefinition() == Status);
    }

    FMythicGameplayEffectContext Reused = Full;
    FContextWire EmptyWire;
    if (TestTrue(TEXT("an empty context writes"), WriteContext(Map.Get(), FMythicGameplayEffectContext(), EmptyWire))
        && TestTrue(TEXT("and reads into a filled destination"), ReadContext(Map.Get(), EmptyWire, Reused))) {
        TestFalse(TEXT("a stale cause clears"), Reused.HasCause() || Reused.GetCauseAbility() || Reused.GetCauseSourceObject());
        TestFalse(TEXT("a stale status clears"), Reused.GetStatusDefinition() != nullptr);
        TestFalse(TEXT("a stale activation clears"), Reused.SourceActivationId.IsValid());
    }
    return true;
}
#endif

#endif
