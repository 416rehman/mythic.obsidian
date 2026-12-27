#include "Narrative/MythicWorldChangeJson.h"

#include "Dom/JsonValue.h"
#include "JsonObjectConverter.h"
#include "Mythic.h"

TArray<FMythicWorldChangeRow> MythicWorldChangeJson::Read(const FJsonObject &Parent) {
    TArray<FMythicWorldChangeRow> Rows;
    const TArray<TSharedPtr<FJsonValue>> *Values = nullptr;
    if (!Parent.TryGetArrayField(TEXT("worldChanges"), Values)) return Rows;
    for (const auto &Value : *Values) {
        const TSharedPtr<FJsonObject> *Fields = nullptr;
        FString Name;
        if (!Value.IsValid() || !Value->TryGetObject(Fields) || !(*Fields)->TryGetStringField(TEXT("change"), Name)) {
            UE_LOG(Myth, Error, TEXT("A row in worldChanges has no \"change\" that names what it changes"));
            continue;
        }
        const auto *Type = FindFirstObject<UScriptStruct>(*FString::Printf(TEXT("Mythic%sChange"), *Name), EFindFirstObjectOptions::NativeFirst);
        if (!Type || !Type->IsChildOf(FMythicWorldChange::StaticStruct())) {
            UE_LOG(Myth, Error, TEXT("worldChanges names %s, and there is no such change"), *Name);
            continue;
        }
        auto &Row = Rows.AddDefaulted_GetRef();
        Row.InitializeAsScriptStruct(Type);
        if (!FJsonObjectConverter::JsonObjectToUStruct(Fields->ToSharedRef(), Type, Row.GetMutableMemory())) {
            UE_LOG(Myth, Error, TEXT("The %s row in worldChanges cannot be read"), *Name);
            Rows.RemoveAt(Rows.Num() - 1);
        }
    }
    return Rows;
}

void MythicWorldChangeJson::Write(FJsonObject &Parent, TConstArrayView<FMythicWorldChangeRow> Rows) {
    TArray<TSharedPtr<FJsonValue>> Values;
    for (const auto &Row : Rows) {
        if (!Row.IsValid()) continue;
        const auto Fields = MakeShared<FJsonObject>();
        FString Name = Row.GetScriptStruct()->GetName();
        Name.RemoveFromStart(TEXT("Mythic"));
        Name.RemoveFromEnd(TEXT("Change"));
        FJsonObjectConverter::UStructToJsonObject(Row.GetScriptStruct(), Row.GetMemory(), Fields);
        Fields->SetStringField(TEXT("change"), Name);
        Values.Add(MakeShared<FJsonValueObject>(Fields));
    }
    Parent.SetArrayField(TEXT("worldChanges"), Values);
}
