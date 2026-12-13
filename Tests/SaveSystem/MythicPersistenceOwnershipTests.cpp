#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Subsystem/SaveSystem/Character/CharacterData.h"
#include "Subsystem/SaveSystem/World/MythicWorldSections.h"
#include "Subsystem/SaveSystem/World/WorldData.h"
#include "Tests/Arch/MythicArchBaseline.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPersistenceOwnership, "Mythic.Persistence.EveryOwnerDeclares.Ownership",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMythicPersistenceOwnership::RunTest(const FString &) {
    TSharedPtr<FJsonObject> Root;
    FString Error;
    if (!FMythicArchBaseline::LoadJson(TEXT("ownership.json"), Root, Error)) {
        AddError(Error);
        return false;
    }
    const TSharedPtr<FJsonObject> *Classes = nullptr;
    const TSharedPtr<FJsonObject> *Domains = nullptr;
    const TSharedPtr<FJsonObject> *Routes = nullptr;
    if (!TestTrue(TEXT("the persistence registry has owners, domains and routes"),
                  Root->TryGetObjectField(TEXT("classes"), Classes) && !(*Classes)->Values.IsEmpty()
                  && Root->TryGetObjectField(TEXT("domains"), Domains) && !(*Domains)->Values.IsEmpty()
                  && Root->TryGetObjectField(TEXT("persistence"), Routes) && !(*Routes)->Values.IsEmpty())) return false;

    TMap<FString, bool> Coverage;
    Coverage.Reserve((*Classes)->Values.Num() + (*Domains)->Values.Num());
    for (const auto &Entry : (*Classes)->Values) {
        Coverage.Add(FString(Entry.Key.Len(), *Entry.Key), false);
    }
    for (const auto &Entry : (*Domains)->Values) {
        const TSharedPtr<FJsonObject> *Domain = nullptr;
        FString Owner;
        if (!TestTrue(*Entry.Key, Entry.Value->TryGetObject(Domain)
            && (*Domain)->TryGetStringField(TEXT("owner_class"), Owner) && !Owner.IsEmpty())) return false;
        Coverage.Add(MoveTemp(Owner), false);
    }

    TMap<FString, TSet<FString>> Fields;
    for (const auto &Entry : (*Routes)->Values) {
        const TSharedPtr<FJsonObject> *Route = nullptr;
        TArray<FString> Owners;
        FString Policy, Scope;
        if (!TestTrue(*Entry.Key, Entry.Value->TryGetObject(Route)
            && (*Route)->TryGetStringField(TEXT("scope"), Scope) && !Scope.IsEmpty()
            && (*Route)->TryGetStringField(TEXT("policy"), Policy) && !Policy.IsEmpty()
            && (*Route)->TryGetStringArrayField(TEXT("owners"), Owners) && !Owners.IsEmpty())) return false;
        for (const FString &Owner : Owners) {
            if (bool *Covered = Coverage.Find(Owner)) {
                *Covered = true;
            } else {
                AddError(FString::Printf(TEXT("Unknown persistence owner %s"), *Owner));
            }
        }
        if (Policy != TEXT("saved")) continue;
        TArray<FString> Names;
        if (!TestTrue(*Entry.Key, (*Route)->TryGetStringArrayField(TEXT("fields"), Names) && !Names.IsEmpty())) return false;
        auto &Declared = Fields.FindOrAdd(Scope);
        for (const FString &Name : Names) {
            if (Name.IsEmpty() || Declared.Contains(Name)) AddError(FString::Printf(TEXT("Invalid field in %s"), *Entry.Key));
            Declared.Add(Name);
        }
    }
    for (const auto &Owner : Coverage) {
        if (!Owner.Value) AddError(FString::Printf(TEXT("Missing persistence policy for %s"), *Owner.Key));
    }

    // UE writes the reflected record. A field omitted from the native gather or restore must also fail the source check.
    const auto VerifyRecord = [&](const TCHAR *Scope, UScriptStruct *Record) {
        auto &Declared = Fields.FindOrAdd(Scope);
        for (TFieldIterator<FProperty> It(Record); It; ++It) {
            if (It->HasAnyPropertyFlags(CPF_Transient)) continue;
            if (!Declared.Remove(It->GetName())) {
                AddError(FString::Printf(TEXT("Unregistered %s field %s"), Scope, *It->GetName()));
            }
        }
        for (const auto &Missing : Declared) AddError(FString::Printf(TEXT("Missing %s field %s"), Scope, *Missing));
    };
    VerifyRecord(TEXT("World"), FSerializedWorldData::StaticStruct());
    VerifyRecord(TEXT("Character"), FSerializedCharacterData::StaticStruct());
    TestEqual(TEXT("the live LivingWorld section count matches the registry"),
              Fields.FindOrAdd(TEXT("LivingWorld")).Num(), FMythicWorldSections::Count);
    return !HasAnyErrors();
}
#endif
