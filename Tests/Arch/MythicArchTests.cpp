#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/Arch/MythicArchBaseline.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Components/ActorComponent.h"
#include "Engine/DataAsset.h"
#include "Engine/DeveloperSettings.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Level.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GAS/AttributeSets/Shared/MythicAttributeSet_Defense.h"
#include "GAS/Effects/MythicStatusEffectDefinition.h"
#include "GAS/Effects/MythicStatusRegistry.h"
#include "GameplayEffect.h"
#include "GAS/MythicGameplayEffectContext.h"
#include "GAS/MythicTagComponent.h"
#include "Tests/Combat/MythicAbilityCombatFixture.h"
#include "Tests/Combat/MythicTestBody.h"
#include "GameplayTagContainer.h"
#include "GameplayTagsManager.h"
#include "HAL/FileManager.h"
#include "Internationalization/Regex.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "Settings/MythicValuesSettings.h"
#include "Settings/MythicWorldRecordSettings.h"
#include "Subsystems/EngineSubsystem.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Subsystems/LocalPlayerSubsystem.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectHash.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "World/Props/MythicPropCellTransformer.h"

namespace MythicArchTests {

/** One rule's failures in check.py's format. arch/baseline.json keeps recorded failures green up to their count. */
class FReport {
public:
    FReport(FAutomationTestBase &InTest, const TCHAR *InRule, const TCHAR *InDecision)
        : Test(InTest), Rule(InRule), Decision(InDecision) {}

    bool LoadBaseline() {
        FString Error;
        if (Baseline.Load(Rule, Error)) {
            return true;
        }
        Test.AddError(Error);
        return false;
    }

    void Fail(const FString &Subject, const FString &Detail, const FString &Fix) {
        const int32 Seen = ++Failures.FindOrAdd(Subject);
        const FString Line = FString::Printf(
            TEXT("[%s] %s (%s) violates \"%s\". %s"), *Rule, *Subject, *Detail, *Decision, *Fix);
        if (Seen <= Baseline.Allowance(Rule, Subject)) {
            Test.AddInfo(Line + TEXT(" Grandfathered by arch/baseline.json."));
        } else {
            Test.AddError(Line);
        }
    }

    /** Paid-off debt must leave the baseline, or the spare allowance would hide the next regression. */
    void FailStaleEntries() {
        for (const FString &Subject : Baseline.Subjects(Rule)) {
            const int32 Seen = Failures.FindRef(Subject);
            const int32 Allowed = Baseline.Allowance(Rule, Subject);
            if (Seen < Allowed) {
                Test.AddError(FString::Printf(
                    TEXT("[%s] %s fails %d times but arch/baseline.json still allows %d. Lower that entry's count to %d, ")
                    TEXT("or delete the entry when it reaches 0."),
                    *Rule, *Subject, Seen, Allowed, Seen));
            }
        }
    }

private:
    FAutomationTestBase &Test;
    FString Rule;
    FString Decision;
    FMythicArchBaseline Baseline;
    TMap<FString, int32> Failures;
};

struct FClassEntry {
    FString Name;
    FString Domain;
    FString Kind;
    FString Module;
    bool bRequiredInGameWorld = false;
};

struct FDomainEntry {
    FString Name;
    FString OwnerModule;
    FString OwnerClass;
    FString SettingsSection;
    TMap<FString, FString> SupportingSections;
    bool bCore = false;
};

/** arch/ownership.json: the domain that owns each registry-gated class. */
struct FOwnership {
    TMap<FString, FClassEntry> Classes;
    TMap<FString, FDomainEntry> Domains;

    bool Load(FAutomationTestBase &Test) {
        FString Error;
        TSharedPtr<FJsonObject> Root;
        if (!FMythicArchBaseline::LoadJson(TEXT("ownership.json"), Root, Error)) {
            Test.AddError(Error);
            return false;
        }
        const TSharedPtr<FJsonObject> *ClassObjects = nullptr;
        if (!LoadDomains(Test, Root, TEXT("domains"), true) || !LoadDomains(Test, Root, TEXT("features"), false)) {
            return false;
        }
        if (!Root->TryGetObjectField(TEXT("classes"), ClassObjects)) {
            Test.AddError(TEXT("arch/ownership.json needs a classes object."));
            return false;
        }
        for (const auto &Pair : (*ClassObjects)->Values) {
            const FString Name = *Pair.Key;
            const TSharedPtr<FJsonObject> *Fields = nullptr;
            if (!Pair.Value.IsValid() || !Pair.Value->TryGetObject(Fields)) {
                Test.AddError(FString::Printf(TEXT("arch/ownership.json class %s is not an object."), *Name));
                return false;
            }
            FClassEntry Entry;
            Entry.Name = Name;
            (*Fields)->TryGetStringField(TEXT("domain"), Entry.Domain);
            (*Fields)->TryGetStringField(TEXT("kind"), Entry.Kind);
            (*Fields)->TryGetStringField(TEXT("module"), Entry.Module);
            (*Fields)->TryGetBoolField(TEXT("required_in_game_world"), Entry.bRequiredInGameWorld);
            Classes.Add(Name, MoveTemp(Entry));
        }
        return true;
    }

private:
    bool LoadDomains(FAutomationTestBase &Test, const TSharedPtr<FJsonObject> &Root, const TCHAR *Group, bool bCore) {
        const TSharedPtr<FJsonObject> *Entries = nullptr;
        if (!Root->TryGetObjectField(Group, Entries) || (bCore && (*Entries)->Values.IsEmpty())) {
            Test.AddError(FString::Printf(TEXT("arch/ownership.json needs a %s object."), Group));
            return false;
        }
        for (const auto &Pair : (*Entries)->Values) {
            FDomainEntry Domain;
            Domain.Name = *Pair.Key;
            Domain.bCore = bCore;
            const TSharedPtr<FJsonObject> *Fields = nullptr;
            if (Domains.Contains(Domain.Name) || !Pair.Value.IsValid() || !Pair.Value->TryGetObject(Fields)) {
                Test.AddError(FString::Printf(TEXT("Invalid or repeated ownership entry for %s."), *Domain.Name));
                return false;
            }
            (*Fields)->TryGetStringField(TEXT("owner_module"), Domain.OwnerModule);
            (*Fields)->TryGetStringField(TEXT("owner_class"), Domain.OwnerClass);
            if (bCore) {
                (*Fields)->TryGetStringField(TEXT("settings_section"), Domain.SettingsSection);
            } else {
                const TSharedPtr<FJsonObject> *Sections = nullptr;
                if ((*Fields)->TryGetObjectField(TEXT("sections"), Sections)) {
                    for (const auto &Section : (*Sections)->Values) {
                        Domain.SupportingSections.Add(*Section.Key, Section.Value->AsString());
                    }
                }
            }
            Domains.Add(*Pair.Key, MoveTemp(Domain));
        }
        return true;
    }
};

/** What a registry kind promises. Manager and System promise only a class, which may be a plain C++ one. */
struct FKind {
    const TCHAR *Name;
    const UClass *Base;
    bool bPlainClassAllowed;
};

TArray<FKind> Kinds() {
    return {
        {TEXT("WorldSubsystem"), UWorldSubsystem::StaticClass(), false},
        {TEXT("GameInstanceSubsystem"), UGameInstanceSubsystem::StaticClass(), false},
        {TEXT("LocalPlayerSubsystem"), ULocalPlayerSubsystem::StaticClass(), false},
        {TEXT("EngineSubsystem"), UEngineSubsystem::StaticClass(), false},
        // The runtime module cannot link the editor's base class; it exists only where the editor is loaded.
        {TEXT("EditorSubsystem"), FindObject<UClass>(FTopLevelAssetPath(TEXT("/Script/EditorSubsystem.EditorSubsystem"))), false},
        {TEXT("ActorComponent"), UActorComponent::StaticClass(), false},
        {TEXT("DeveloperSettings"), UDeveloperSettings::StaticClass(), false},
        {TEXT("Manager"), UObject::StaticClass(), true},
        {TEXT("System"), UObject::StaticClass(), true},
    };
}

FString KindNames(const TArray<FKind> &AllKinds) {
    TArray<FString> Names;
    for (const FKind &Kind : AllKinds) {
        Names.Add(Kind.Name);
    }
    return FString::Join(Names, TEXT(", "));
}

/** The most specific registry kind a class actually is. */
FString ActualKind(const TArray<FKind> &AllKinds, const UClass *Class) {
    for (const FKind &Kind : AllKinds) {
        if (!Kind.bPlainClassAllowed && Kind.Base && Class->IsChildOf(Kind.Base)) {
            return Kind.Name;
        }
    }
    return TEXT("Manager or System");
}

bool IsReflectedName(const FString &CppName) {
    return CppName.Len() > 1 && (CppName[0] == TEXT('U') || CppName[0] == TEXT('A'));
}

/** Finds the reflected class a registry name such as UMythicCombatSettings names in Module; OutProblem says why not. */
UClass *ResolveClass(const FString &CppName, const FString &Module, FString &OutProblem) {
    if (!IsReflectedName(CppName)) {
        OutProblem = TEXT("is not a reflected class name with a U or A prefix");
        return nullptr;
    }
    const FString ScriptName = CppName.RightChop(1);
    const FName ScriptPackage = FPackageName::GetModuleScriptPackageName(FName(*Module));
    if (UClass *Class = FindObject<UClass>(FTopLevelAssetPath(ScriptPackage, FName(*ScriptName)))) {
        const FString Declared = FString(Class->GetPrefixCPP()) + Class->GetName();
        if (Declared == CppName) {
            return Class;
        }
        OutProblem = FString::Printf(TEXT("is declared as %s"), *Declared);
        return nullptr;
    }
    if (const UClass *Elsewhere = FindFirstObject<UClass>(*ScriptName, EFindFirstObjectOptions::NativeFirst)) {
        const FString PackageName = Elsewhere->GetPackage()->GetName();
        FStringView ElsewhereModule;
        if (FPackageName::TryConvertScriptPackageNameToModuleName(PackageName, ElsewhereModule)) {
            OutProblem = FString::Printf(TEXT("lives in module %s, not %s"), *FString(ElsewhereModule), *Module);
            return nullptr;
        }
    }
    OutProblem = FString::Printf(TEXT("does not exist in module %s"), *Module);
    return nullptr;
}

/** The discovered plugin whose descriptor lists Module, enabled or not. */
TSharedPtr<IPlugin> PluginDeclaring(const FName Module) {
    for (const TSharedRef<IPlugin> &Plugin : IPluginManager::Get().GetDiscoveredPlugins()) {
        if (Plugin->GetDescriptor().Modules.ContainsByPredicate(
                [Module](const FModuleDescriptor &Descriptor) { return Descriptor.Name == Module; })) {
            return Plugin;
        }
    }
    return nullptr;
}

/**
 * The editor can find every project and plugin module, so there a module it cannot find is a wrong name. Cooked targets
 * leave editor modules out, game features load theirs on demand and a disabled plugin builds nothing, so an unloaded
 * module only skips its classes.
 */
bool RequireLoadedModule(FAutomationTestBase &Test, FReport &Report, const FString &Subject, const FString &Module) {
    FModuleManager &Modules = FModuleManager::Get();
    if (!Module.IsEmpty() && Modules.IsModuleLoaded(FName(*Module))) {
        return true;
    }
    const TSharedPtr<IPlugin> Plugin = Module.IsEmpty() ? TSharedPtr<IPlugin>() : PluginDeclaring(FName(*Module));
    if (Plugin.IsValid() && !Plugin->IsEnabled()) {
        Test.AddInfo(FString::Printf(TEXT("%s is skipped: plugin %s, which declares module %s, is disabled."), *Subject,
                                     *Plugin->GetName(), *Module));
        return false;
    }
    if (Module.IsEmpty() || (GIsEditor && !Plugin.IsValid() && !Modules.ModuleExists(*Module))) {
        Report.Fail(Subject, FString::Printf(TEXT("module '%s' does not exist"), *Module),
                    TEXT("Set \"module\" to the module that declares the class, as in its MODULE_API macro."));
    } else {
        Test.AddInfo(FString::Printf(TEXT("%s is skipped: module %s is not loaded in this session."), *Subject, *Module));
    }
    return false;
}

/** The asset's own identity can be a name, tag or GUID stored under the class name. */
TArray<const FProperty *> IdentityProperties(const UClass *Class) {
    TArray<const FProperty *> Out;
    for (TFieldIterator<FProperty> It(Class); It; ++It) {
        const FProperty *Property = *It;
        const UClass *Owner = Property->GetOwnerClass();
        const FString Name = Property->GetName();
        if (!Owner || Property->ArrayDim != 1 || !Name.EndsWith(TEXT("Id"), ESearchCase::CaseSensitive)) {
            continue;
        }
        const FString Stem = Name.LeftChop(2);
        if (!Stem.IsEmpty() && !Owner->GetName().Contains(Stem, ESearchCase::CaseSensitive)) {
            continue;
        }
        const FStructProperty *Struct = CastField<FStructProperty>(Property);
        if (Property->IsA<FNameProperty>()
            || (Struct && (Struct->Struct == FGameplayTag::StaticStruct() || Struct->Struct == TBaseStructure<FGuid>::Get()))) {
            Out.Add(Property);
        }
    }
    return Out;
}

FString IdentityFamily(const FProperty &Property) {
    const UClass *Owner = Property.GetOwnerClass();
    return FString::Printf(TEXT("%s%s::%s"), Owner->GetPrefixCPP(), *Owner->GetName(), *Property.GetName());
}

/** The identity an asset carries in Property, empty when unset. */
FString ReadIdentity(const FProperty &Property, const UObject *Asset) {
    if (const FNameProperty *NameProperty = CastField<FNameProperty>(&Property)) {
        const FName Value = NameProperty->GetPropertyValue_InContainer(Asset);
        return Value.IsNone() ? FString() : Value.ToString();
    }
    const FStructProperty *StructProperty = CastFieldChecked<FStructProperty>(&Property);
    if (StructProperty->Struct == FGameplayTag::StaticStruct()) {
        const FGameplayTag *Tag = StructProperty->ContainerPtrToValuePtr<FGameplayTag>(Asset);
        return Tag->IsValid() ? Tag->ToString() : FString();
    }
    const FGuid *Guid = StructProperty->ContainerPtrToValuePtr<FGuid>(Asset);
    return Guid->IsValid() ? Guid->ToString() : FString();
}

bool IsLiveMythicNativeClass(const UClass *Class, const FName MythicPackage) {
    return Class->HasAnyClassFlags(CLASS_Native)
        && !Class->HasAnyClassFlags(CLASS_Deprecated | CLASS_NewerVersionExists)
        && Class->GetPackage()->GetFName() == MythicPackage;
}

FName MythicScriptPackage() {
    return FPackageName::GetModuleScriptPackageName(FName(TEXT("Mythic")));
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicArchOwnershipRegisteredTest, "Mythic.Arch.Ownership.Registered",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicArchOwnershipRegisteredTest::RunTest(const FString &Parameters) {
    MythicArchTests::FOwnership Ownership;
    MythicArchTests::FReport Report(*this, TEXT("ARCH-TEST-OWNERSHIP"),
        TEXT("Every class in arch/ownership.json is a live class of its declared kind in a declared domain whose owner ")
        TEXT("class exists, so each system has exactly one owner"));
    if (!Ownership.Load(*this) || !Report.LoadBaseline()) {
        return false;
    }
    if (Ownership.Classes.IsEmpty() || Ownership.Domains.IsEmpty()) {
        AddError(TEXT("arch/ownership.json registers no classes or no domains, so nothing proves who owns what."));
        return false;
    }

    const TArray<MythicArchTests::FKind> AllKinds = MythicArchTests::Kinds();
    int32 Verified = 0;
    for (const TPair<FString, MythicArchTests::FClassEntry> &Pair : Ownership.Classes) {
        const MythicArchTests::FClassEntry &Entry = Pair.Value;
        if (!Ownership.Domains.Contains(Entry.Domain)) {
            Report.Fail(Entry.Name, FString::Printf(TEXT("domain '%s' is not declared"), *Entry.Domain),
                        TEXT("Set \"domain\" to one of the domains declared in arch/ownership.json."));
            continue;
        }
        const MythicArchTests::FKind *Kind = AllKinds.FindByPredicate([&Entry](const MythicArchTests::FKind &Candidate) {
            return Entry.Kind == Candidate.Name;
        });
        if (!Kind) {
            Report.Fail(Entry.Name, FString::Printf(TEXT("kind '%s' is unknown"), *Entry.Kind),
                        FString::Printf(TEXT("Set \"kind\" to one of %s."), *MythicArchTests::KindNames(AllKinds)));
            continue;
        }
        if (!MythicArchTests::IsReflectedName(Entry.Name)) {
            if (Kind->bPlainClassAllowed) {
                AddInfo(FString::Printf(TEXT("%s is a plain C++ %s; check.py verifies its header."), *Entry.Name, Kind->Name));
            } else {
                Report.Fail(Entry.Name, FString::Printf(TEXT("a %s must be a UCLASS"), Kind->Name),
                            TEXT("Register the UCLASS name with its U or A prefix."));
            }
            continue;
        }
        if (!MythicArchTests::RequireLoadedModule(*this, Report, Entry.Name, Entry.Module)) {
            continue;
        }
        FString Problem;
        const UClass *Class = MythicArchTests::ResolveClass(Entry.Name, Entry.Module, Problem);
        if (!Class) {
            Report.Fail(Entry.Name, Problem,
                        FString::Printf(TEXT("Point the entry at the class that does this job now, or move the job into ")
                                        TEXT("domain %s's owner class."), *Entry.Domain));
            continue;
        }
        if (!Kind->Base) {
            AddInfo(FString::Printf(TEXT("%s is a %s, which only the editor can check."), *Entry.Name, Kind->Name));
            continue;
        }
        if (!Class->IsChildOf(Kind->Base)) {
            const FString Actual = MythicArchTests::ActualKind(AllKinds, Class);
            Report.Fail(Entry.Name, FString::Printf(TEXT("is a %s, not a %s"), *Actual, Kind->Name),
                        FString::Printf(TEXT("Set its \"kind\" to %s."), *Actual));
            continue;
        }
        ++Verified;
    }

    for (const TPair<FString, MythicArchTests::FDomainEntry> &Pair : Ownership.Domains) {
        const MythicArchTests::FDomainEntry &Domain = Pair.Value;
        if (Domain.OwnerClass.IsEmpty()) {
            Report.Fail(Domain.Name, TEXT("declares no owner_class"),
                        TEXT("Name the one class that owns this domain in its \"owner_class\"."));
            continue;
        }
        const MythicArchTests::FClassEntry *Registered = Ownership.Classes.Find(Domain.OwnerClass);
        if (Registered && Registered->Domain != Domain.Name) {
            Report.Fail(Domain.OwnerClass,
                        FString::Printf(TEXT("owns domain %s but is registered under %s"), *Domain.Name, *Registered->Domain),
                        FString::Printf(TEXT("Register %s under %s, or name that domain's real owner."),
                                        *Domain.OwnerClass, *Domain.Name));
            continue;
        }
        const FString &Module = Registered ? Registered->Module : Domain.OwnerModule;
        if (!MythicArchTests::RequireLoadedModule(*this, Report, Domain.OwnerClass, Module)) {
            continue;
        }
        FString Problem;
        if (!MythicArchTests::ResolveClass(Domain.OwnerClass, Module, Problem)) {
            Report.Fail(Domain.OwnerClass, FString::Printf(TEXT("owner of domain %s %s"), *Domain.Name, *Problem),
                        TEXT("Point \"owner_class\" at the class that runs this domain today."));
        }
    }

    AddInfo(FString::Printf(TEXT("%d of %d registered classes resolve to their declared kind across %d domains."),
                            Verified, Ownership.Classes.Num(), Ownership.Domains.Num()));
    Report.FailStaleEntries();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicArchCoreSubsystemsTest, "Mythic.Arch.Ownership.CoreSubsystems",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicArchCoreSubsystemsTest::RunTest(const FString &Parameters) {
    MythicArchTests::FOwnership Ownership;
    MythicArchTests::FReport Report(*this, TEXT("ARCH-TEST-CORE-SUBSYSTEM"),
        TEXT("Core systems marked required_in_game_world exist in every game world, so callers extend them instead of ")
        TEXT("building parallel owners"));
    if (!Ownership.Load(*this) || !Report.LoadBaseline()) {
        return false;
    }

    TArray<TPair<FString, UClass *>> Required;
    int32 Declared = 0;
    bool bNeedsLocalPlayer = false;
    for (const TPair<FString, MythicArchTests::FClassEntry> &Pair : Ownership.Classes) {
        const MythicArchTests::FClassEntry &Entry = Pair.Value;
        if (!Entry.bRequiredInGameWorld) {
            continue;
        }
        ++Declared;
        FString Problem;
        UClass *Class = !Entry.Module.IsEmpty() && FModuleManager::Get().IsModuleLoaded(FName(*Entry.Module))
            ? MythicArchTests::ResolveClass(Entry.Name, Entry.Module, Problem) : nullptr;
        if (!Class) {
            AddInfo(FString::Printf(TEXT("%s is skipped; Mythic.Arch.Ownership.Registered reports why it does not resolve."),
                                    *Entry.Name));
            continue;
        }
        bNeedsLocalPlayer |= Class->IsChildOf(ULocalPlayerSubsystem::StaticClass());
        Required.Emplace(Entry.Name, Class);
    }
    if (Declared == 0) {
        AddError(TEXT("arch/ownership.json marks no class required_in_game_world, so nothing proves the core systems ")
                 TEXT("exist. Mark the owner subsystem of each core domain."));
        return false;
    }

    UGameInstance *Game = NewObject<UGameInstance>(GEngine);
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game); };
    UWorld *World = Game->GetWorld();
    TStrongObjectPtr<UGameViewportClient> Viewport;
    ULocalPlayer *Local = nullptr;
    ON_SCOPE_EXIT {
        if (Local) {
            Game->RemoveLocalPlayer(Local);
        }
    };
    if (bNeedsLocalPlayer) {
        if (!TestTrue(TEXT("Slate runs, so a real local player can join the fixture world"),
                      FSlateApplication::IsInitialized())) {
            return false;
        }
        // A local player resolves its world through its viewport; bind one to this fixture's own context only.
        FWorldContext *Context = Game->GetWorldContext();
        if (!TestNotNull(TEXT("the fixture game instance owns a world context"), Context)) {
            return false;
        }
        Viewport.Reset(NewObject<UGameViewportClient>(GEngine));
        Viewport->Init(*Context, Game, false);
        Context->GameViewport = Viewport.Get();
        ULocalPlayer *Candidate = NewObject<ULocalPlayer>(GEngine);
        if (!TestTrue(TEXT("the fixture local player joins its game instance"),
                      Game->AddLocalPlayer(Candidate, FPlatformUserId::CreateFromInternalId(0)) != INDEX_NONE)) {
            return false;
        }
        Local = Candidate;
    }

    int32 Present = 0;
    for (const TPair<FString, UClass *> &Item : Required) {
        UClass *Class = Item.Value;
        const USubsystem *Instance = nullptr;
        if (Class->IsChildOf(UWorldSubsystem::StaticClass())) {
            Instance = World->GetSubsystemBase(Class);
        } else if (Class->IsChildOf(UGameInstanceSubsystem::StaticClass())) {
            Instance = Game->GetSubsystemBase(Class);
        } else if (Class->IsChildOf(ULocalPlayerSubsystem::StaticClass())) {
            Instance = Local->GetSubsystemBase(Class);
        } else if (Class->IsChildOf(UEngineSubsystem::StaticClass())) {
            Instance = GEngine->GetEngineSubsystemBase(Class);
        } else {
            Report.Fail(Item.Key, TEXT("is not a world, game instance, local player or engine subsystem"),
                        TEXT("Clear required_in_game_world: only those subsystems live in a game world."));
            continue;
        }
        if (!Instance) {
            Report.Fail(Item.Key, TEXT("has no instance in a standalone game world"),
                        FString::Printf(TEXT("Let %s::ShouldCreateSubsystem accept game worlds, or clear ")
                                        TEXT("required_in_game_world if the system is optional."), *Item.Key));
            continue;
        }
        ++Present;
    }

    AddInfo(FString::Printf(TEXT("%d of %d required core subsystems exist in a standalone game world."),
                            Present, Declared));
    Report.FailStaleEntries();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicArchRequiredTagsTest, "Mythic.Arch.Tags.Required",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicArchRequiredTagsTest::RunTest(const FString &Parameters) {
    MythicArchTests::FReport Report(*this, TEXT("ARCH-TEST-REQUIRED-TAG"),
        TEXT("Gameplay tags the architecture depends on are registered natively or in config, so lookups never ")
        TEXT("silently resolve to an empty tag"));
    FString Error;
    TSharedPtr<FJsonObject> Root;
    if (!FMythicArchBaseline::LoadJson(TEXT("rules/tags.json"), Root, Error)) {
        AddError(Error);
        return false;
    }
    if (!Report.LoadBaseline()) {
        return false;
    }
    const TArray<TSharedPtr<FJsonValue>> *Tags = nullptr;
    if (!Root->TryGetArrayField(TEXT("required_tags"), Tags) || Tags->IsEmpty()) {
        AddError(TEXT("arch/rules/tags.json has no \"required_tags\" entries; list the tags the core systems depend on."));
        return false;
    }

    UGameplayTagsManager &Manager = UGameplayTagsManager::Get();
    int32 Registered = 0;
    for (const TSharedPtr<FJsonValue> &Value : *Tags) {
        FString Tag;
        const TSharedPtr<FJsonObject> *Object = nullptr;
        const bool bRead = Value.IsValid()
            && (Value->Type == EJson::String
                    ? Value->TryGetString(Tag)
                    : Value->TryGetObject(Object) && (*Object)->TryGetStringField(TEXT("tag"), Tag));
        if (!bRead || Tag.IsEmpty()) {
            AddError(TEXT("arch/rules/tags.json has a required_tags entry that is neither a tag string nor an object ")
                     TEXT("with a \"tag\" string."));
            continue;
        }
        FText Invalid;
        if (!Manager.IsValidGameplayTagString(Tag, &Invalid)) {
            Report.Fail(Tag, Invalid.ToString(), TEXT("Correct the tag's spelling in arch/rules/tags.json."));
            continue;
        }
        if (!Manager.RequestGameplayTag(FName(*Tag), false).IsValid()) {
            Report.Fail(Tag, TEXT("is not registered"),
                        TEXT("Declare it with UE_DEFINE_GAMEPLAY_TAG in the owning system's MythicTags_*.cpp or in ")
                        TEXT("Config/DefaultGameplayTags.ini, or drop it from required_tags if no system uses it."));
            continue;
        }
        ++Registered;
    }

    AddInfo(FString::Printf(TEXT("%d of %d required tags are registered."), Registered, Tags->Num()));
    Report.FailStaleEntries();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicArchTestNamesTest, "Mythic.Arch.Tests.Selectable",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

/** Unreal shows a name that other tests extend as a folder, so the test behind that name can never be selected or run. */
bool FMythicArchTestNamesTest::RunTest(const FString &) {
    TArray<FAutomationTestInfo> Tests;
    FAutomationTestFramework::Get().GetValidTestNames(Tests);
    TSet<FString> Folders;
    for (const auto &Test : Tests) {
        FString Path = Test.GetFullTestPath();
        int32 Dot;
        while (Path.FindLastChar(TEXT('.'), Dot)) {
            Path.LeftInline(Dot);
            Folders.Add(Path);
        }
    }
    if (!TestTrue(TEXT("Unreal lists the project's tests"), Folders.Contains(TEXT("Mythic.Arch.Tests")))) return false;
    for (const auto &Test : Tests) {
        const FString &Path = Test.GetFullTestPath();
        if ((Path.StartsWith(TEXT("Mythic.")) || Path.StartsWith(TEXT("MassAbilities."))) && Folders.Contains(Path)) {
            AddError(FString::Printf(TEXT("%s never runs because other tests extend its name. Give it a last part of its own."), *Path));
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicArchConfigNamesTest, "Mythic.Arch.Config.ScriptNames",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

/** Unreal crashes when a server starts if the replication settings name a class that is gone. Other settings are ignored without a word. */
bool FMythicArchConfigNamesTest::RunTest(const FString &) {
    TArray<FString> Files;
    IFileManager::Get().FindFiles(Files, *(FPaths::ProjectConfigDir() / TEXT("*.ini")), true, false);
    const FRegexPattern Pattern(TEXT("/Script/(?:Mythic|MassAbilities)\\w*\\.\\w+"));
    TSet<FString> Names;
    for (const FString &File : Files) {
        FString Text;
        if (!TestTrue(File, FFileHelper::LoadFileToString(Text, *(FPaths::ProjectConfigDir() / File)))) return false;
        FRegexMatcher Matcher(Pattern, Text);
        while (Matcher.FindNext()) {
            bool bSeen;
            const FString &Name = Names.FindOrAdd(Matcher.GetCaptureGroup(0), &bSeen);
            if (!bSeen && !FindObject<UField>(nullptr, *Name)) {
                AddError(FString::Printf(TEXT("%s names %s, which does not exist. Remove the line or name the type that replaced it."), *File, *Name));
            }
        }
    }
    return TestTrue(TEXT("the project's settings name its own types"), Names.Num() > 0);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicArchUniqueIdsTest, "Mythic.Arch.Data.UniqueIds",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicArchUniqueIdsTest::RunTest(const FString &Parameters) {
    MythicArchTests::FReport Report(*this, TEXT("ARCH-TEST-UNIQUE-ID"),
        TEXT("Every data asset identity, its primary asset id or its own Id property, is unique within its class ")
        TEXT("family, so saves, replication and lookups resolve exactly one asset"));
    if (!Report.LoadBaseline()) {
        return false;
    }

    // Each Mythic data asset root class once; the registry adds every subclass, Blueprint ones included.
    const FName MythicPackage = MythicArchTests::MythicScriptPackage();
    TArray<UClass *> DataAssetClasses;
    GetDerivedClasses(UDataAsset::StaticClass(), DataAssetClasses, true);
    FARFilter Filter;
    Filter.bRecursiveClasses = true;
    for (const UClass *Class : DataAssetClasses) {
        const UClass *Super = Class->GetSuperClass();
        if (MythicArchTests::IsLiveMythicNativeClass(Class, MythicPackage)
            && (!Super || Super->GetPackage()->GetFName() != MythicPackage)) {
            Filter.ClassPaths.Add(Class->GetClassPathName());
        }
    }
    if (!TestFalse(TEXT("the Mythic module declares data asset classes"), Filter.ClassPaths.IsEmpty())) {
        return false;
    }

    IAssetRegistry &Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    Registry.SearchAllAssets(true);
    TArray<FAssetData> Assets;
    Registry.GetAssets(Filter, Assets);
    Assets.Sort([](const FAssetData &A, const FAssetData &B) { return A.PackageName.LexicalLess(B.PackageName); });

    // Identity family -> value -> packages carrying it, in package order so the first holder is stable.
    TMap<FString, TMap<FString, TArray<FName>>> Identities;
    TMap<const UClass *, TArray<const FProperty *>> PropertiesByClass;
    int32 Loaded = 0;
    for (const FAssetData &Asset : Assets) {
        // The asset manager resolves primary assets from these registry tags, so they are what must be unique.
        const FPrimaryAssetId PrimaryId = Asset.GetPrimaryAssetId();
        if (PrimaryId.IsValid()) {
            Identities.FindOrAdd(TEXT("primary asset id")).FindOrAdd(PrimaryId.ToString()).Add(Asset.PackageName);
        }
        const UClass *Class = Asset.GetClass(EResolveClass::Yes);
        if (!Class) {
            AddWarning(FString::Printf(TEXT("%s has no loadable class, so its Id properties are unchecked."),
                                       *Asset.PackageName.ToString()));
            continue;
        }
        if (!PropertiesByClass.Contains(Class)) {
            PropertiesByClass.Add(Class, MythicArchTests::IdentityProperties(Class));
        }
        const TArray<const FProperty *> &Properties = PropertiesByClass[Class];
        if (Properties.IsEmpty()) {
            continue;
        }
        const UObject *Object = Asset.GetAsset();
        if (!Object) {
            AddWarning(FString::Printf(TEXT("%s does not load, so its Id properties are unchecked."),
                                       *Asset.PackageName.ToString()));
            continue;
        }
        ++Loaded;
        for (const FProperty *Property : Properties) {
            const FString Value = MythicArchTests::ReadIdentity(*Property, Object);
            if (!Value.IsEmpty()) {
                Identities.FindOrAdd(MythicArchTests::IdentityFamily(*Property)).FindOrAdd(Value).Add(Asset.PackageName);
            }
        }
    }

    int32 Distinct = 0;
    for (const TPair<FString, TMap<FString, TArray<FName>>> &Family : Identities) {
        for (const TPair<FString, TArray<FName>> &Holders : Family.Value) {
            ++Distinct;
            const FString First = Holders.Value[0].ToString();
            for (int32 Index = 1; Index < Holders.Value.Num(); ++Index) {
                const FString Duplicate = Holders.Value[Index].ToString();
                Report.Fail(Duplicate,
                            FString::Printf(TEXT("%s '%s' is also used by %s"), *Family.Key, *Holders.Key, *First),
                            FString::Printf(TEXT("Give %s its own %s; a duplicated asset keeps its source's identity."),
                                            *Duplicate, *Family.Key));
            }
        }
    }

    AddInfo(FString::Printf(TEXT("%d Mythic data assets checked, %d loaded for Id properties, %d distinct identities."),
                            Assets.Num(), Loaded, Distinct));
    Report.FailStaleEntries();
    return true;
}

#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicArchPlacedActorsTest, "Mythic.Arch.World.PlacedActors",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMythicArchPlacedActorsTest::RunTest(const FString &) {
    MythicArchTests::FReport Report(*this, TEXT("ARCH-TEST-PLACED-ACTOR"),
        TEXT("An object placed on a shipped map keeps no actor in play unless arch/ownership.json allows its class"));
    FString Error;
    TSharedPtr<FJsonObject> Root;
    const TSharedPtr<FJsonObject> *Allowed = nullptr;
    if (!Report.LoadBaseline()) {
        return false;
    }
    if (!FMythicArchBaseline::LoadJson(TEXT("ownership.json"), Root, Error)
        || !Root->TryGetObjectField(TEXT("placed_actors"), Allowed)) {
        AddError(Error.IsEmpty() ? TEXT("arch/ownership.json needs a placed_actors object.") : Error);
        return false;
    }

    TArray<FString> Maps;
    GConfig->GetArray(TEXT("/Script/UnrealEd.ProjectPackagingSettings"), TEXT("MapsToCook"), Maps, GGameIni);
    IAssetRegistry &Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    Registry.SearchAllAssets(true);
    TMap<UClass *, int32> Placed;
    for (const FString &Map : Maps) {
        FString Package;
        TArray<FAssetData> Actors;
        FParse::Value(*Map, TEXT("FilePath="), Package);
        Registry.GetAssetsByPath(*ULevel::GetExternalActorsPath(Package), Actors, true);
        TestFalse(FString::Printf(TEXT("%s has placed actors"), *Package), Actors.IsEmpty());
        for (const FAssetData &Actor : Actors) {
            UClass *Class = Actor.GetClass(EResolveClass::Yes);
            if (TestNotNull(FString::Printf(TEXT("the class of %s"), *Actor.PackageName.ToString()), Class)) {
                ++Placed.FindOrAdd(Class);
            }
        }
    }

    TSet<FString> Used;
    for (const auto &[Class, Count] : Placed) {
        const FString Name = Class->GetPathName();
        const auto *Default = Class->GetDefaultObject<AActor>();
        if (Default->IsEditorOnly()) {
            continue;
        }
        TArray<FText> Problems;
        UMythicPropCellTransformer::FindProblems(*Default, Problems);
        AddInfo(FString::Printf(TEXT("%d placed: %s%s"), Count, *Name, Problems.IsEmpty() ? TEXT(", shared") : TEXT("")));
        if (Problems.IsEmpty()) {
            continue;
        }
        if ((*Allowed)->HasField(Name)) {
            Used.Add(Name);
            continue;
        }
        Report.Fail(Name, FString::Printf(TEXT("%d placed. %s"), Count, *Problems[0].ToString()),
                    TEXT("Build it from meshes, lights and effects as a prop, or give its state to the owner that keeps ")
                    TEXT("records. Allow a class only when Unreal needs that actor."));
    }
    for (const auto &Pair : (*Allowed)->Values) {
        TestTrue(FString::Printf(TEXT("%s in placed_actors is still placed"), *Pair.Key), Used.Contains(*Pair.Key));
    }
    Report.FailStaleEntries();
    return true;
}
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSlowSourcesTest, "Mythic.Arch.GAS.SlowSources",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSlowSourcesTest::RunTest(const FString &) {
    FAbilityCombatFixture Fixture;
    const auto *Registry = Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
    const auto *Slow = Registry ? Registry->FindStatusByMeter(EMythicStatusMeter::Slow) : nullptr;
    if (!TestTrue(TEXT("the shipped Slow definition selects a gameplay effect"), Slow && Slow->EffectToApply)) {
        return false;
    }
    TestFalse(TEXT("Mortal Molt cannot consume Slow"), Slow->bAllowSourceGroupRemoval);
    if (!TestFalse(TEXT("the combined rolls apply only once"), Slow->EffectToApply.GetDefaultObject()->bFactorInStackCount)) {
        return false;
    }
    auto *Target = Fixture.Combatant();
    FMythicTestBody::Join(*Target);
    auto *First = Fixture.Combatant();
    auto *Second = Fixture.Combatant();
    const auto Apply = [&](const UMythicCombatComponent &Source) {
        auto *Actor = Source.GetAvatarActor();
        return UMythicStatusRegistry::ApplyStatusEffect(Target, Slow, Actor, Actor);
    };
    if (!TestTrue(TEXT("a second applier does not prevent the first from stacking"), Apply(*First) && Apply(*Second) && Apply(*First))) {
        return false;
    }

    const auto Stacks = [&](const UMythicCombatComponent *Source) {
        for (const auto &Active : FMythicTestBody::FindStatuses(*Target, *Slow)) {
            const auto &Spec = *Active.Spec.Data;
            if (FMythicGameplayEffectContext::FindSource(Spec.GetContext()) == Source) return Spec.GetStackCount();
        }
        return 0;
    };
    const auto Clear = [&](const UMythicCombatComponent *Source) {
        UMythicStatusRegistry::RemoveMatching(*Target, [Source](const FGameplayEffectSpec &Spec) {
            return FMythicGameplayEffectContext::FindSource(Spec.GetContext()) == Source;
        });
    };
    TestEqual(TEXT("the first applier owns both rolls"), Stacks(First), 2);
    TestEqual(TEXT("the other applier keeps its own roll"), Stacks(Second), 1);
    Clear(First);
    TestTrue(TEXT("clearing one source preserves the other"), Stacks(First) == 0 && Stacks(Second) == 1);
    TestTrue(TEXT("Slow remains until the last source expires"), UMythicTagComponent::Has(Target, Slow->GrantedStateTag));
    Clear(Second);
    TestFalse(TEXT("the last removal releases control"), UMythicTagComponent::Has(Target, Slow->GrantedStateTag));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicArchAttributeMetadataTest, "Mythic.Arch.GAS.AttributeMetadata",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicArchAttributeMetadataTest::RunTest(const FString &Parameters) {
    const FGameplayAttribute &First = UMythicAttributeSet_Defense::GetBurnResistanceAttribute();
    const FGameplayAttribute &Second = UMythicAttributeSet_Defense::GetBurnResistanceAttribute();
    TestTrue(TEXT("native getters reuse a valid GAS descriptor"), First.IsValid() && &First == &Second);

    const FName MythicPackage = MythicArchTests::MythicScriptPackage();
    TArray<UClass *> Classes;
    GetDerivedClasses(UMythicAttributeSet::StaticClass(), Classes, true);
    int32 SetCount = 0;
    int32 PairCount = 0;
    for (UClass *Class : Classes) {
        if (!MythicArchTests::IsLiveMythicNativeClass(Class, MythicPackage) || Class->HasAnyClassFlags(CLASS_Abstract)) {
            continue;
        }
        ++SetCount;
        const UMythicAttributeSet *Set = Class->GetDefaultObject<UMythicAttributeSet>();
        TSet<const FProperty *> Seen;
        for (const FMythicBoundedAttributePair &Pair : Set->GetBoundedAttributePairs()) {
            ++PairCount;
            for (const FGameplayAttribute *Attribute : {&Pair.CurrentAttribute, &Pair.MaximumAttribute}) {
                const FProperty *Field = Attribute->GetUProperty();
                if (!Field || !Class->IsChildOf(Field->GetOwnerClass())) {
                    AddError(FString::Printf(TEXT("%s declares a bound outside its own set"), *Class->GetName()));
                } else if (Seen.Contains(Field)) {
                    AddError(FString::Printf(TEXT("%s uses %s more than once in its bounds"),
                                             *Class->GetName(), *Field->GetName()));
                } else {
                    Seen.Add(Field);
                }
            }
        }
    }
    AddInfo(FString::Printf(TEXT("Checked %d current and maximum pairs across %d attribute sets."), PairCount, SetCount));
    return TestTrue(TEXT("the shipped sets have bounded attributes"), PairCount > 0);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSettingsLawOwnerTest, "Mythic.Settings.OneSectionPerOwner.RelationsAndLaw",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSettingsLawOwnerTest::RunTest(const FString &) {
    MythicArchTests::FOwnership Registry;
    if (!Registry.Load(*this)) {
        return false;
    }
    const auto &Policy = UMythicRelationsAndLawSettings::Get();
    UClass *Owner = Policy.GetClass();
    const FString DomainName(TEXT("Relations and Law"));
    const auto *Domain = Registry.Domains.Find(DomainName);
    if (!TestTrue(TEXT("the faction law subsystem owns the registered section"), Domain
        && Domain->OwnerClass == TEXT("UMythicFactionLawSubsystem") && Domain->SettingsSection == TEXT("Mythic Relations and Law"))) {
        return false;
    }
    int32 Sections = 0;
    for (const auto &Pair : Registry.Classes) {
        if (Pair.Value.Kind == TEXT("DeveloperSettings") && Pair.Value.Domain == DomainName) {
            ++Sections;
            TestEqual(TEXT("the section resolves to the native policy"), Pair.Key, FString(Owner->GetPrefixCPP()) + Owner->GetName());
        }
    }
    TestEqual(TEXT("the owner has one registered section"), Sections, 1);
    TestTrue(TEXT("the editor and server read the Game section"), Policy.GetCategoryName() == NAME_Game
        && Owner->ClassConfigName == NAME_Game && Owner->HasAnyClassFlags(CLASS_DefaultConfig));
#if WITH_EDITOR
    TestEqual(TEXT("designers see the registered section name"), Policy.GetSectionText().ToString(), Domain->SettingsSection);
#endif

    const FName RulesKey = GET_MEMBER_NAME_CHECKED(UMythicRelationsAndLawSettings, FactionLawRules);
    const FName ReportsKey = GET_MEMBER_NAME_CHECKED(UMythicRelationsAndLawSettings, ReportsPerUpdate);
    const FName DispatchKey = GET_MEMBER_NAME_CHECKED(UMythicRelationsAndLawSettings, GuardDispatchCooldownSeconds);
    const FName SocialKey = GET_MEMBER_NAME_CHECKED(UMythicRelationsAndLawSettings, SocialApproaches);
    const FName CowerKey = GET_MEMBER_NAME_CHECKED(UMythicRelationsAndLawSettings, CowerThreshold);
    const FName GuardKey = GET_MEMBER_NAME_CHECKED(UMythicRelationsAndLawSettings, GuardCallThreshold);
    TArray<UClass *> Classes;
    GetDerivedClasses(UDeveloperSettings::StaticClass(), Classes, true);
    const FName Package = MythicArchTests::MythicScriptPackage();
    for (const FName Key : {RulesKey, ReportsKey, DispatchKey, SocialKey, CowerKey, GuardKey}) {
        const auto *Property = Owner->FindPropertyByName(Key);
        TestTrue(*FString::Printf(TEXT("%s is editable Game config"), *Key.ToString()),
            Property && Property->HasAllPropertyFlags(CPF_Config | CPF_Edit));
        for (UClass *Class : Classes) {
            if (Class == Owner || !MythicArchTests::IsLiveMythicNativeClass(Class, Package)) {
                continue;
            }
            FString OtherValue;
            TestFalse(*FString::Printf(TEXT("%s must not also own %s"), *Class->GetName(), *Key.ToString()),
                Class->FindPropertyByName(Key) || GConfig->GetString(*Class->GetPathName(), *Key.ToString(), OtherValue, GGameIni));
        }
    }
#if WITH_EDITOR
    for (const UStruct *Type : {static_cast<const UStruct *>(Owner), static_cast<const UStruct *>(FMythicFactionLawRule::StaticStruct()),
                                static_cast<const UStruct *>(FMythicSocialApproach::StaticStruct())}) {
        for (TFieldIterator<FProperty> It(Type); It; ++It) {
            if (It->GetOwnerStruct() == Type && It->HasAnyPropertyFlags(CPF_Edit)) {
                TestTrue(*FString::Printf(TEXT("%s explains its effect to designers"), *It->GetName()),
                    It->GetMetaData(TEXT("ToolTip")).Contains(TEXT(" ")));
            }
        }
    }
#endif
    const FString Section = Owner->GetPathName();
    TArray<FString> Rows;
    GConfig->GetArray(*Section, *RulesKey.ToString(), Rows, GGameIni);
    TestTrue(TEXT("all authored law rows loaded"), !Rows.IsEmpty() && Rows.Num() == Policy.FactionLawRules.Num());
    GConfig->GetArray(*Section, *SocialKey.ToString(), Rows, GGameIni);
    TestTrue(TEXT("all conversation choices are authored"), !Rows.IsEmpty() && Rows.Num() == Policy.SocialApproaches.Num());
    TSet<EMythicSocialVerb> Offered;
    for (const auto &Approach : Policy.SocialApproaches) {
        TestTrue(TEXT("each social action offers one readable choice"), Approach.Verb < EMythicSocialVerb::COUNT
            && !Approach.Label.IsEmptyOrWhitespace() && !Offered.Contains(Approach.Verb));
        Offered.Add(Approach.Verb);
        TestTrue(TEXT("each reaction has a finite standing cost and a valid fight threshold"),
            FMath::IsFinite(Approach.StandingChange) && FMath::IsWithinInclusive(Approach.RetaliationThreshold, 0.f, 1.f));
    }
    for (const auto Key : {CowerKey, GuardKey}) {
        float Threshold;
        TestTrue(TEXT("fear and enforcement use authored weights"),
            GConfig->GetFloat(*Section, *Key.ToString(), Threshold, GGameIni) && FMath::IsWithinInclusive(Threshold, 0.f, 1.f));
    }
    int32 Reports = 0;
    float Cooldown = 0.f;
    TestTrue(TEXT("the world clock receives the authored report budget"),
        GConfig->GetInt(*Section, *ReportsKey.ToString(), Reports, GGameIni) && Reports > 0 && Reports == Policy.ReportsPerUpdate);
    TestTrue(TEXT("repeat alerts follow the authored cooldown"),
        GConfig->GetFloat(*Section, *DispatchKey.ToString(), Cooldown, GGameIni) && Cooldown >= 0.f
        && Cooldown == Policy.GuardDispatchCooldownSeconds);
    return true;
}

namespace MythicArchTests {

static bool CheckSettings(FAutomationTestBase &Test) {
    FOwnership Ownership;
    FReport Report(Test, TEXT("ARCH-TEST-SETTINGS"),
        TEXT("Every core owner has one Game section in DefaultGame.ini and each property has one owner"));
    if (!Ownership.Load(Test) || !Report.LoadBaseline() || !Test.TestNotNull(TEXT("Game config loaded"), GConfig)) {
        return false;
    }

    TMap<FString, int32> CoreCounts;
    TSet<FString> Seen;
    TMap<FName, FString> SectionIds;
    TMap<FName, FString> PropertyOwners;
#if WITH_EDITOR
    TMap<FName, FString> Titles;
#endif
    const FName MythicPackage = MythicScriptPackage();
    TArray<UClass *> Classes;
    GetDerivedClasses(UDeveloperSettings::StaticClass(), Classes, true);
    for (UClass *Class : Classes) {
        if (!IsLiveMythicNativeClass(Class, MythicPackage) || Class->HasAnyClassFlags(CLASS_Abstract)) {
            continue;
        }
        const FString Name = FString(Class->GetPrefixCPP()) + Class->GetName();
        Seen.Add(Name);
        const FClassEntry *Entry = Ownership.Classes.Find(Name);
        const FDomainEntry *Domain = Entry ? Ownership.Domains.Find(Entry->Domain) : nullptr;
        if (!Entry || !Domain || Entry->Kind != TEXT("DeveloperSettings") || Entry->Module != TEXT("Mythic")) {
            Report.Fail(Name, TEXT("has no matching registration"),
                        TEXT("Register this DeveloperSettings class under its owner in arch/ownership.json."));
            continue;
        }

        const FString *Expected = &Domain->SettingsSection;
        if (Domain->bCore) {
            ++CoreCounts.FindOrAdd(Domain->Name);
        } else {
            Expected = Domain->SupportingSections.Find(Name);
        }
        if (!Expected || Expected->IsEmpty()) {
            Report.Fail(Name, TEXT("has no registered section title"),
                        TEXT("Move its values into the owner section or register a supporting section."));
        }

        const auto Claim = [&](TMap<FName, FString> &Owners, FName Key, const TCHAR *Kind) {
            FString &Owner = Owners.FindOrAdd(Key);
            if (Owner.IsEmpty()) {
                Owner = Name;
            } else if (Owner != Name) {
                Report.Fail(Name, FString::Printf(TEXT("shares %s %s with %s"), Kind, *Key.ToString(), *Owner),
                            TEXT("Keep the section or property with a single owner."));
            }
        };
        const UDeveloperSettings *Settings = Class->GetDefaultObject<UDeveloperSettings>();
        if (Class->ClassConfigName != NAME_Game || !Class->HasAnyClassFlags(CLASS_DefaultConfig)
            || Settings->GetContainerName() != FName(TEXT("Project")) || Settings->GetCategoryName() != NAME_Game
            || Settings->GetSectionName().IsNone()) {
            Report.Fail(Name, TEXT("is outside Project Settings > Game"),
                        TEXT("Use Config=Game, DefaultConfig and a unique section name."));
        }
        Claim(SectionIds, Settings->GetSectionName(), TEXT("section ID"));
#if WITH_EDITOR
        const FString Title = Settings->GetSectionText().ToString();
        if (!Settings->SupportsAutoRegistration() || (Expected && !Title.Equals(*Expected, ESearchCase::CaseSensitive))) {
            Report.Fail(Name, FString::Printf(TEXT("cannot register as '%s'"), *Title),
                        TEXT("Enable auto registration and match the display name in arch/ownership.json."));
        }
        Claim(Titles, FName(*Title), TEXT("section title"));
#endif
        for (TFieldIterator<FProperty> Property(Class); Property; ++Property) {
            if (Property->HasAnyPropertyFlags(CPF_Config)) {
                Claim(PropertyOwners, Property->GetFName(), TEXT("config property"));
            }
        }
        // A moved property can still have a row in its old section even after its declaration is gone.
        TArray<FString> Rows;
        if (!GConfig->GetSection(*Class->GetPathName(), Rows, GGameIni)) {
            Report.Fail(Name, TEXT("has no loaded Game section"), TEXT("Add its defaults to Config/DefaultGame.ini."));
        }
        for (const FString &Row : Rows) {
            int32 Separator;
            if (Row.FindChar(TEXT('='), Separator)) {
                Claim(PropertyOwners, FName(*Row.Left(Separator)), TEXT("config key"));
            }
        }
    }
    for (const auto &[Name, Domain] : Ownership.Domains) {
        if (Domain.bCore) {
            if (CoreCounts.FindRef(Name) != 1 || !Domain.SettingsSection.Equals(TEXT("Mythic ") + Name, ESearchCase::CaseSensitive)) {
                Report.Fail(Name, TEXT("has no unique owner section"),
                            TEXT("Register exactly one native settings class titled Mythic <Owner>."));
            }
        } else {
            for (const auto &Section : Domain.SupportingSections) {
                const FClassEntry *Entry = Ownership.Classes.Find(Section.Key);
                if (!Seen.Contains(Section.Key) || !Entry || Entry->Domain != Name) {
                    Report.Fail(Section.Key, TEXT("has no matching supporting settings class"),
                                TEXT("Match the live class and feature in arch/ownership.json."));
                }
            }
        }
    }
    for (const auto &[Name, Entry] : Ownership.Classes) {
        if (Entry.Kind == TEXT("DeveloperSettings") && Entry.Module == TEXT("Mythic") && !Seen.Contains(Name)) {
            Report.Fail(Name, TEXT("has no live settings class"), TEXT("Remove the stale registration or restore the class."));
        }
    }

    for (const TCHAR *RetiredName : {TEXT("MythicDeveloperSettings"), TEXT("MythicLivingWorldSettings")}) {
        if (FindObject<UClass>(FTopLevelAssetPath(MythicPackage, FName(RetiredName)))) {
            Report.Fail(FString::Printf(TEXT("U%s"), RetiredName), TEXT("still exists in /Script/Mythic"),
                        TEXT("Delete the retired settings class and route all properties to owning Mythic*Settings."));
        }
    }

    if (const UClass *CameraManager = FindObject<UClass>(FTopLevelAssetPath(MythicPackage, TEXT("MythicPlayerCameraManager")))) {
        const UClass *CameraSuper = CameraManager->GetSuperClass();
        if (CameraManager->HasAnyClassFlags(CLASS_Config) && (!CameraSuper || !CameraSuper->HasAnyClassFlags(CLASS_Config))) {
            Report.Fail(TEXT("AMythicPlayerCameraManager"), TEXT("still carries CLASS_Config"),
                        TEXT("Remove Config = Game from AMythicPlayerCameraManager and read UMythicControlsSettings."));
        }
        for (const FName RetiredProp : {FName(TEXT("ImpactShakePackages")), FName(TEXT("ImpactShakeScale"))}) {
            if (CameraManager->FindPropertyByName(RetiredProp)) {
                Report.Fail(TEXT("AMythicPlayerCameraManager"),
                            FString::Printf(TEXT("still declares retired %s"), *RetiredProp.ToString()),
                            TEXT("Keep camera impact shake tunables on UMythicControlsSettings."));
            }
        }
    }

    if (const UClass *LootManager = FindObject<UClass>(FTopLevelAssetPath(MythicPackage, TEXT("MythicLootManagerSubsystem")))) {
        for (const FName RetiredProp : {FName(TEXT("MaxLiveWorldItems")),
                FName(TEXT("WorldItemLifetimeSeconds")), FName(TEXT("WorldItemFXDistance")), FName(TEXT("WorldItemFXInterval"))}) {
            if (LootManager->FindPropertyByName(RetiredProp)) {
                Report.Fail(TEXT("UMythicLootManagerSubsystem"),
                            FString::Printf(TEXT("still declares retired %s"), *RetiredProp.ToString()),
                            TEXT("Keep world-item tunables on UMythicLootSettings."));
            }
        }
        if (const FProperty *DefaultItemProp = LootManager->FindPropertyByName(TEXT("DefaultWorldItemClass"))) {
            if (DefaultItemProp->HasAnyPropertyFlags(CPF_Config)) {
                Report.Fail(TEXT("UMythicLootManagerSubsystem"),
                            TEXT("DefaultWorldItemClass still carries CPF_Config"),
                            TEXT("Keep DefaultWorldItemClass Config on UMythicLootSettings and cache Transient in runtime."));
            }
        }
    }

    const UClass *UserSettingsClass = FindObject<UClass>(FTopLevelAssetPath(TEXT("/Script/Engine.GameUserSettings")));
    for (TObjectIterator<UClass> It; It; ++It) {
        const UClass *Class = *It;
        if (!IsLiveMythicNativeClass(Class, MythicPackage) || Class->HasAnyClassFlags(CLASS_Abstract)) {
            continue;
        }
        if (Class->IsChildOf(UDeveloperSettings::StaticClass())
            || (UserSettingsClass && Class->IsChildOf(UserSettingsClass))) {
            continue;
        }
        const FString ClassName = FString(Class->GetPrefixCPP()) + Class->GetName();
        const UClass *Super = Class->GetSuperClass();
        if (Class->HasAnyClassFlags(CLASS_Config) && (!Super || !Super->HasAnyClassFlags(CLASS_Config))) {
            Report.Fail(ClassName, TEXT("declares Config = ... outside UDeveloperSettings"),
                        TEXT("Remove Config = ... and route settings through the owning Mythic*Settings class."));
        }
        for (TFieldIterator<FProperty> Prop(Class, EFieldIteratorFlags::ExcludeSuper); Prop; ++Prop) {
            if (Prop->HasAnyPropertyFlags(CPF_Config)) {
                Report.Fail(ClassName,
                            FString::Printf(TEXT("declares Config property %s outside UDeveloperSettings"), *Prop->GetName()),
                            TEXT("Move Config properties onto the owning Mythic*Settings class."));
            }
        }
    }
    Test.AddInfo(FString::Printf(TEXT("%d core owners, %d sections and %d config keys checked."),
                                CoreCounts.Num(), Seen.Num(), PropertyOwners.Num()));
    Report.FailStaleEntries();
    return true;
}

}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSettingsValuesOwnerTest, "Mythic.Settings.OneSectionPerOwner.Values",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSettingsValuesOwnerTest::RunTest(const FString &) {
    MythicArchTests::FOwnership Registry;
    if (!Registry.Load(*this)) return false;
    const auto &Values = UMythicValuesSettings::Get();
    UClass *Owner = Values.GetClass();
    const auto *Registration = Registry.Classes.Find(FString(Owner->GetPrefixCPP()) + Owner->GetName());
    const auto *Domain = Registration ? Registry.Domains.Find(Registration->Domain) : nullptr;
    if (!TestTrue(TEXT("Values has a registered Game section"), Domain && Registration->Kind == TEXT("DeveloperSettings")
        && Domain->SettingsSection == TEXT("Mythic Values") && Values.GetCategoryName() == NAME_Game
        && Owner->ClassConfigName == NAME_Game && Owner->HasAnyClassFlags(CLASS_DefaultConfig))) return false;
#if WITH_EDITOR
    TestEqual(TEXT("designers see the registered section name"), Values.GetSectionText().ToString(), Domain->SettingsSection);
#endif
    int32 Owners = 0;
    for (const auto &Pair : Registry.Classes) {
        Owners += Pair.Value.Kind == Registration->Kind && Pair.Value.Domain == Registration->Domain;
    }
    TestEqual(TEXT("Values has exactly one section"), Owners, 1);
    TArray<UClass *> Classes;
    GetDerivedClasses(UDeveloperSettings::StaticClass(), Classes, true);
    const FName Package = MythicArchTests::MythicScriptPackage();
    for (TFieldIterator<FProperty> It(Owner); It; ++It) {
        if (It->GetOwnerStruct() != Owner) continue;
        const FString Key = It->GetName();
        FString Value;
        TestTrue(*FString::Printf(TEXT("%s is authored in Game config"), *Key),
            It->HasAllPropertyFlags(CPF_Config | CPF_Edit) && GConfig->GetString(*Owner->GetPathName(), *Key, Value, GGameIni));
#if WITH_EDITOR
        TestTrue(*FString::Printf(TEXT("%s explains its effect"), *Key), It->GetMetaData(TEXT("ToolTip")).Contains(TEXT(" ")));
#endif
        for (UClass *Class : Classes) {
            if (Class == Owner || !MythicArchTests::IsLiveMythicNativeClass(Class, Package)) continue;
            TestFalse(*FString::Printf(TEXT("%s must not also own %s"), *Class->GetName(), *Key),
                Class->FindPropertyByName(It->GetFName()) || GConfig->GetString(*Class->GetPathName(), *Key, Value, GGameIni));
        }
    }
    TestTrue(TEXT("all survival capacities are usable"), Values.NourishmentCapacity > 0.f && Values.HydrationCapacity > 0.f
        && Values.WarmthCapacity > 0.f && Values.WetnessCapacity > 0.f);
    TestTrue(TEXT("hunger has a usable seeded range"), Values.HunterAppetiteSteps > 1 && Values.InitialHunterHungerMin >= 0.f
        && Values.InitialHunterHungerMin <= Values.InitialHunterHungerMax && Values.InitialHunterHungerMax <= 1.f);
    TestTrue(TEXT("exhaustion has a recovery edge"), !Values.bStaminaGatedSprint
        || (Values.SprintStaminaDrainPerSecond > 0.f && Values.SprintRecoverStaminaFraction > 0.f
            && Values.SprintRecoverStaminaFraction <= 1.f));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicArchSettingsRegisteredTest, "Mythic.Arch.Settings.Registered",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicArchSettingsRegisteredTest::RunTest(const FString &) {
    return MythicArchTests::CheckSettings(*this);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicSettingsOneSectionPerOwnerTest, "Mythic.Settings.OneSectionPerOwner.All",
                                 EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicSettingsOneSectionPerOwnerTest::RunTest(const FString &) {
    if (!MythicArchTests::CheckSettings(*this)) {
        return false;
    }
    const auto *Record = GetDefault<UMythicWorldRecordSettings>();
    return TestTrue(TEXT("World Record loads its event rules independently of session rules"),
        !Record->RecordRules.IsEmpty() && Record->GetRules()->Num() == Record->RecordRules.Num());
}
#endif
