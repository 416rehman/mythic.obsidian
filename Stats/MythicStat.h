#pragma once

#include "GameplayTagContainer.h"
#include "NativeGameplayTags.h"
#include "MythicStat.generated.h"

/** Names one stat, such as Power or Max Health. Its range, starting value and look are in its stat definition. */
USTRUCT(BlueprintType, meta = (Categories = "Stat.Attribute"))
struct MYTHIC_API FMythicStat : public FGameplayTag {
    GENERATED_BODY()

    FMythicStat() = default;
    FMythicStat(const FGameplayTag &Tag) : FGameplayTag(Tag) {}
    FMythicStat(const FNativeGameplayTag &Tag) : FGameplayTag(Tag.GetTag()) {}

    /** The last part of the tag, such as MaxHealth. */
    FString GetName() const { return GetTagLeafName().ToString(); }
    /** The stat with this last part. Empty when there is none. */
    static FMythicStat Find(FStringView Name);
};

template <>
struct TStructOpsTypeTraits<FMythicStat> : TStructOpsTypeTraitsBase2<FMythicStat> {
    enum {
        WithNetSerializer = true,
        WithNetSharedSerialization = true,
        WithPostSerialize = true,
        WithStructuredSerializeFromMismatchedTag = true,
        WithImportTextItem = true,
    };
    static constexpr EPropertyObjectReferenceType WithSerializerObjectReferences = EPropertyObjectReferenceType::None;
};
