// Copyright Stellar Games. All Rights Reserved.

#include "UI/Inventory/MythicItemComparisonPresentation.h"
#include "UI/MythicSignalPalette.h"

#include "UI/MythicUIStyle.h"
#include "UI/MythicUIKit.h"
#include "Engine/Texture2D.h"
#include "Framework/Text/RichTextMarkupProcessing.h"
#include "Internationalization/ITextGenerator.h"
#include "Framework/Text/ITextDecorator.h"
#include "Itemization/Inventory/Fragments/Actionable/ConsumableEffectFragment.h"
#include "Itemization/Inventory/Fragments/Actionable/WeaponBlockFragment.h"
#include "Itemization/Inventory/Fragments/Actionable/WeaponSecondaryAttackFragment.h"
#include "Itemization/Inventory/Fragments/Passive/BaitFragment.h"
#include "Itemization/Inventory/Fragments/Passive/CraftableFragment.h"
#include "Itemization/Inventory/Fragments/Passive/HarvestToolFragment.h"
#include "Itemization/Inventory/Fragments/Passive/MythicGemFragment.h"
#include "UI/Inventory/MythicGemSelection.h"
#include "Itemization/Inventory/Fragments/Passive/PerishableFragment.h"
#include "Itemization/Inventory/Fragments/Passive/SeedFragment.h"
#include "Itemization/Inventory/Fragments/Passive/TreasureMapFragment.h"
#include "Itemization/Inventory/Fragments/Passive/YieldQualityFragment.h"
#include "Itemization/Sockets/MythicSocketTypes.h"
#include "UI/ViewModels/MythicAffixViewData.h"
#include "World/Farming/MythicCropDefinition.h"
#include "World/Harvesting/MythicHarvestToolTypeDefinition.h"
#include "Itemization/Inventory/Fragments/Passive/SocketsFragment.h"
#include "Itemization/Inventory/Fragments/Passive/TalentFragment.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/InventorySlotDefinition.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/ViewModels/ItemComparisonVM.h"
#include "Itemization/Inventory/ViewModels/MythicStatDelta.h"
#include "Itemization/Affixes/MythicTags_Affixes.h"
#include "Itemization/Affixes/MythicItemizationDataRegistrySubsystem.h"
#include "Stats/MythicStatDefinition.h"
#include "Stats/MythicTags_Stats.h"

#define LOCTEXT_NAMESPACE "MythicItemFacts"

namespace {
FMythicItemFact &AddFact(TArray<FMythicItemFact> &Rows, FText Label, FText Left, FText Right) {
    FMythicItemFact &Fact = Rows.AddDefaulted_GetRef();
    Fact.Label = MoveTemp(Label);
    Fact.Inspected = MoveTemp(Left);
    Fact.Equipped = MoveTemp(Right);
    return Fact;
}

void AddDifference(FMythicItemFact &Fact, const FAttributeDiff &Diff) {
    if (Diff.bSemanticConflict || Diff.bAggregatedFromMultipleContributions) return;
    Fact.Difference = FMythicItemComparisonPresentation::BuildDeltaToken(Diff);
    Fact.Verdict = Diff.Verdict;
}
} // namespace

void FMythicItemFacts::AppendAttacks(const FMythicWeaponAttackViewData &Inspected,
                                     const FMythicWeaponAttackViewData &Equipped,
                                     TArray<FMythicItemFact> &Out) {
    if (!Inspected.bIsValid && !Equipped.bIsValid) return;
    const auto Attack = UItemComparisonVM::BuildWeaponAttackComparison(Inspected, Equipped);
    auto Add = [&](FText Label, FText FMythicWeaponAttackViewData::*Value) -> FMythicItemFact & {
        return AddFact(Out, MoveTemp(Label), Inspected.bIsValid ? Inspected.*Value : FText(),
                       Equipped.bIsValid ? Equipped.*Value : FText());
    };
    auto &DPS = Add(LOCTEXT("DPS", "DPS"), &FMythicWeaponAttackViewData::DamagePerSecondText);
    DPS.Kind = EMythicItemLine::Measure;
    if (Attack.bHasComparisonDeltas) AddDifference(DPS, Attack.DamagePerSecondComparison);
    auto &Damage = Add(LOCTEXT("Damage", "Damage"), &FMythicWeaponAttackViewData::DamagePerHitText);
    Damage.Kind = EMythicItemLine::Attack;
    // When the endpoints move in opposite directions, the average would hide a loss.
    if (Attack.bHasComparisonDeltas) {
        const float Low = Inspected.MinimumDamagePerHit - Equipped.MinimumDamagePerHit;
        const float High = Inspected.MaximumDamagePerHit - Equipped.MaximumDamagePerHit;
        if (Low >= 0.f && High >= 0.f && Low + High > UE_KINDA_SMALL_NUMBER) Damage.Verdict = EMythicComparisonVerdict::Better;
        if (Low <= 0.f && High <= 0.f && Low + High < -UE_KINDA_SMALL_NUMBER) Damage.Verdict = EMythicComparisonVerdict::Worse;
    }
    auto &Rate = Add(LOCTEXT("Rate", "Attacks per second"), &FMythicWeaponAttackViewData::AttacksPerSecondText);
    Rate.Kind = EMythicItemLine::Attack;
    if (Attack.bHasComparisonDeltas) AddDifference(Rate, Attack.EffectiveAttacksPerSecondComparison);
}

namespace {
struct FItemChannel {
    const FMythicAffixViewData &Effect;
    const FMythicAffixValueViewData *Value;

    bool IsPermanent() const {
        return Effect.ApplicationScope == EMythicAffixApplicationScope::Permanent;
    }

    bool Matches(const FItemChannel &Other) const {
        if (Effect.ApplicationScope != Other.Effect.ApplicationScope || bool(Value) != bool(Other.Value)) return false;
        if (!Value) return Effect.AffixTag == Other.Effect.AffixTag;
        // The same amount on strike and on block has a different meaning.
        if (!IsPermanent() && Effect.AffixTag != Other.Effect.AffixTag) return false;
        return Value->StatTag == Other.Value->StatTag
            && (Effect.SourceKind == AFFIX_SOURCE_IMPLICIT) == (Other.Effect.SourceKind == AFFIX_SOURCE_IMPLICIT);
    }

    FText Label() const {
        if (!Value) return Effect.DisplayName;
        // Two names can refer to the same permanent stat.
        if (IsPermanent() && !Value->StatLabel.IsEmpty()) return Value->StatLabel;
        if (Effect.DisplayName.IsEmpty()) return Value->StatLabel;
        if (Effect.Values.Num() == 1 || Value->StatLabel.IsEmpty()) return Effect.DisplayName;
        return FText::Format(LOCTEXT("Channel", "{0} · {1}"), Effect.DisplayName, Value->StatLabel);
    }

    FText Amount() const {
        return Value ? Value->FormattedValue : Effect.Description;
    }
};

struct FAffixChannels {
    TArray<FItemChannel> Lines;
    TArray<FMythicComparableStat> Stats;

    explicit FAffixChannels(TConstArrayView<FAffixDisplayData> Affixes) {
        for (const FAffixDisplayData &Affix : Affixes) {
            if (Affix.bOwnedByWeaponAttackPresentation) continue;
            const auto &Effect = Affix.ViewData;
            if (Effect.Values.IsEmpty()) Lines.Add({Effect, nullptr});
            for (const auto &Value : Effect.Values) {
                const FItemChannel &Line = Lines.Add_GetRef({Effect, &Value});
                if (Line.IsPermanent()) {
                    Stats.Emplace(Value.StatTag, Value.StatLabel, Value.ComparisonValue, Value.ContributionIdentity,
                                  Value.ComparisonDirection, Value.NumberPresentation);
                }
            }
        }
    }
};
} // namespace

void FMythicItemFacts::AppendAffixes(TConstArrayView<FAffixDisplayData> Inspected,
                                     TConstArrayView<FAffixDisplayData> Equipped,
                                     bool bShowRanges, bool bCompareAll, TArray<FMythicItemFact> &Out) {
    const FAffixChannels Left(Inspected);
    const FAffixChannels Right(Equipped);
    const auto Diffs = FMythicStatDeltaCore::ComputeDiffs(Left.Stats, Right.Stats);
    TBitArray<> Used(false, Right.Lines.Num());

    auto Append = [&](const FItemChannel *A, const FItemChannel *B) {
        const FItemChannel &Source = A ? *A : *B;
        auto &Fact = AddFact(Out, Source.Label(), A ? A->Amount() : FText(), B ? B->Amount() : FText());
        Fact.Kind = EMythicItemLine::Modifier;
        if (B) Fact.EquippedLabel = B->Label();
        if (!Source.Value) {
            Fact.Kind = EMythicItemLine::Power;
            return;
        }
        Fact.bInspectedPerfect = A && A->Value->bPerfectRoll;
        Fact.bEquippedPerfect = B && B->Value->bPerfectRoll;
        if (bShowRanges) {
            if (A) Fact.InspectedNote = A->Value->FormattedRange;
            if (B) Fact.EquippedNote = B->Value->FormattedRange;
        }
        if (!Source.IsPermanent() || (!bCompareAll && (!A || !B))) return;
        const auto *Diff = Diffs.FindByPredicate([&](const FAttributeDiff &D) {
            return D.ComparisonTag == Source.Value->StatTag
                && D.bCandidateOnly == !B && D.bBaselineOnly == !A;
        });
        if (Diff) AddDifference(Fact, *Diff);
    };
    for (const auto &A : Left.Lines) {
        const FItemChannel *B = nullptr;
        for (int32 Index = 0; Index < Right.Lines.Num(); ++Index) {
            if (!Used[Index] && A.Matches(Right.Lines[Index])) {
                Used[Index] = true;
                B = &Right.Lines[Index];
                break;
            }
        }
        Append(&A, B);
    }
    for (int32 Index = 0; Index < Right.Lines.Num(); ++Index) {
        if (!Used[Index]) Append(nullptr, &Right.Lines[Index]);
    }
}

namespace {
FText ReadableTag(FGameplayTag Tag) {
    if (!Tag.IsValid()) return {};
    const auto *Kit = UMythicUIKit::Get();
    if (!Kit) return {};
    if (const auto *Mark = Kit->SocketMark(Tag)) return Mark->Family;
    return Kit->ItemLabel(Tag);
}

FText SocketName(const USocketsFragment *Sockets, int32 Index) {
    if (!Sockets || Index >= Sockets->GetSocketCount()) return {};
    if (const auto *Well = Sockets->GetSocketState(Index); Well && Well->bFilled && Well->SocketedAffixSnapshots.IsEmpty()) {
        // A power-only stone is already identified by its illustrated effect and its filled well.
        return {};
    }
    if (Sockets->IsSocketFilled(Index)) return FMythicItemFacts::FittingName(*Sockets, Index);
    const auto Color = Sockets->GetSocketColor(Index);
    // Unrestricted empty settings already have individual, interactive wells.
    if (!Color.IsValid()) return {};
    const auto Kind = ReadableTag(Color);
    return Kind.IsEmpty() ? LOCTEXT("RestrictedSocket", "Restricted socket")
        : FText::Format(LOCTEXT("AvailableSocket", "Empty · {0}"), Kind);
}

} // namespace

FText FMythicItemFacts::FittingName(const USocketsFragment &Sockets, int32 Index) {
    if (!Sockets.IsSocketFilled(Index)) return {};
    const auto *Stone = Sockets.GetStone(Index);
    const auto *Definition = Stone ? Stone->Definition.Get() : nullptr;
    if (Definition && !Definition->Name.IsEmptyOrWhitespace()) return Definition->Name;
    const auto Kind = ReadableTag(Sockets.GetSocketedGemType(Index));
    return Kind.IsEmpty() ? LOCTEXT("OccupiedSocket", "Filled socket") : Kind;
}

namespace {
// A translated effect can move a roll to a different sentence. Re-evaluate the actual runs
// whenever Slate rebuilds the text. Only the description belongs to the item or save.
class FMythicEffectReading final : public ITextGenerator {
public:
    FMythicEffectReading(const FText &Source, bool bRanges) : Description(Source), bShowRanges(bRanges) {}

    virtual FString BuildLocalizedDisplayString() const override { return Read(Description.ToString()); }
    virtual FString BuildInvariantDisplayString() const override { return Read(Description.BuildSourceString()); }
    virtual FName GetTypeID() const override { return NAME_None; }
    virtual void Serialize(FStructuredArchive::FRecord) override {}

private:
    FString Read(const FString &Source) const;
    FText Description;
    bool bShowRanges;
};

FString FMythicEffectReading::Read(const FString &Source) const {
    TArray<FTextLineParseResults> Lines;
    FString Output;
    FDefaultRichTextMarkupParser::GetStaticInstance()->Process(Lines, Source, Output);
    // Walk backwards so edits to an optional interval never invalidate the next range.
    for (int32 Index = Lines.Num() - 1; Index >= 0; --Index) {
        const int32 LineStart = Lines[Index].Range.BeginIndex;
        const auto &Runs = Lines[Index].Runs;
        for (int32 RunIndex = Runs.Num() - 1; RunIndex >= 0; --RunIndex) {
            const auto &Run = Runs[RunIndex];
            const bool bContext = Run.Name == TEXT("Context");
            if (Run.Name == TEXT("Roll") || (bContext && bShowRanges)) {
                // The number-width stroke stays with both digits. The font has no word joiner.
                for (int32 Pos = Run.ContentRange.BeginIndex; Pos < Run.ContentRange.EndIndex; ++Pos) {
                    if (Output[Pos] == TEXT(' ')) Output[Pos] = TEXT('\u00a0');
                    if (Output[Pos] == TEXT('–') || Output[Pos] == TEXT('-')) Output[Pos] = TEXT('\u2212');
                }
            }
            if (bContext) {
                int32 Start = Run.OriginalRange.BeginIndex;
                if (Start > LineStart && Output[Start - 1] == TEXT(' ')) --Start;
                if (!bShowRanges) {
                    Output.RemoveAt(Start, Run.OriginalRange.EndIndex - Start, EAllowShrinking::No);
                } else if (Start > LineStart) {
                    if (Start == Run.OriginalRange.BeginIndex) Output.InsertAt(Start, TEXT('\u00a0'));
                    else Output[Start] = TEXT('\u00a0');
                }
            }
        }
        // Slate returns the rows as one string with their boundaries stored separately.
        if (Index > 0) Output.InsertAt(LineStart, TEXT('\n'));
    }
    return Output;
}
}

FText FMythicItemFacts::FormatEffect(const FText &Description, bool bShowRanges) {
    if (Description.IsEmpty() || !Description.ToString().Contains(TEXT("<"))) return Description;
    return FText::FromTextGenerator(MakeShared<FMythicEffectReading>(Description, bShowRanges));
}

namespace {
FText ConsumableTime(const FMythicEffectDurationDisplayData &Time) {
    if (Time.DurationType == EMassEffectLifetime::Instant) return {};
    if (Time.DurationType == EMassEffectLifetime::Infinite) return NSLOCTEXT("Mythic", "Perm", "permanent");
    if (!Time.bHasDuration) return LOCTEXT("VariableDuration", "for a variable duration");
    const auto Seconds = FText::AsNumber(Time.Duration);
    if (!Time.IsPeriodic()) return FText::Format(NSLOCTEXT("Mythic", "EffectTime", "for <Val>{0}\u00a0s</>"), Seconds);
    if (Time.Period == 1.f) {
        return FText::Format(NSLOCTEXT("Mythic", "EffectPerSecond", "per second for <Val>{0}\u00a0s</>"), Seconds);
    }
    return FText::Format(NSLOCTEXT("Mythic", "EffectPeriod", "every <Val>{0}\u00a0s</> for <Val>{1}\u00a0s</>"),
                         FText::AsNumber(Time.Period), Seconds);
}

FText ConsumableChange(const FMythicEffectModifierDisplayData &Change, const FMythicStatRegistry &Stats) {
    const FMythicStat Target = Change.Attribute == STAT_NOURISHMENT_CHANGE ? FMythicStat(STAT_NOURISHMENT) : Change.Attribute;
    const auto *Stat = Stats.FindStat(Target);
    if (!Stat || Stat->DisplayName.IsEmpty()) return {};
    if (!Change.bHasMagnitude) return FText::Format(LOCTEXT("VariableAmount", "{0} varies"), Stat->DisplayName);
    FMythicAffixValueViewData Value;
    if (!Value.SetModifier(*Stat, Change.ModifierOp, Change.Magnitude)) return {};
    return Value.FormatContribution();
}
}

FText FMythicItemFacts::ReadConsumable(const UConsumableEffectFragment &Use,
                                        const UMythicItemizationDataRegistrySubsystem *Registry, bool bShowRanges) {
    TArray<FText> Lines;
    for (const auto &Effect : Use.GetAllEffectDisplayData()) {
        if (!Effect.DisplayTextOverride.IsEmpty()) {
            Lines.Add(Effect.DisplayTextOverride);
            continue;
        }
        TArray<FText> Changes;
        for (const auto &Value : Effect.Modifiers) {
            const FText Change = Registry ? ConsumableChange(Value, Registry->GetStatRegistry()) : FText();
            Changes.Add(Change.IsEmpty() ? LOCTEXT("UnavailableEffect", "Effect unavailable") : Change);
        }
        if (Changes.IsEmpty()) continue;
        FText Line = FText::Join(NSLOCTEXT("Mythic", "EffectSeparator", ", "), Changes);
        const FText Time = ConsumableTime(Effect.Duration);
        if (!Time.IsEmpty()) Line = FText::Format(NSLOCTEXT("Mythic", "EffectWithTime", "{0} {1}"), Line, Time);
        Lines.Add(MoveTemp(Line));
        if (Effect.Stacking.CanStack()) {
            const int32 Limit = Effect.Stacking.StackLimit;
            const FText Note = Limit <= 0 ? NSLOCTEXT("Mythic", "UnlimitedStacks", "No stack limit")
                : FText::Format(NSLOCTEXT("Mythic", "EffectStacks", "Up to {0} stacks"), FText::AsNumber(Limit));
            Lines.Add(FText::Format(NSLOCTEXT("Mythic", "StackNote", "<Stack>{0}</>"), Note));
        }
    }
    return FormatEffect(FText::Join(FText::FromString(TEXT("\n")), Lines), bShowRanges);
}

namespace {

void ReadTalent(const FTalentSpec &Spec, bool bShowRanges, FText &Name, FText &Rule, TSoftObjectPtr<UTexture2D> &Icon) {
    if (const auto *Definition = Spec.TalentDef.Get()) {
        Name = Definition->Name;
        Icon = Definition->Icon;
        FText Description;
        if (Spec.Describe(Description)) Rule = FMythicItemFacts::FormatEffect(Description, bShowRanges);
        if (Spec.bSuppressed) {
            Name = FText::Format(LOCTEXT("Dormant", "{0} · Dormant"), Name);
            return;
        }
        if (Spec.SourceSocketGuid.IsValid() && Definition->Draw.KillsPerDraw > 0) {
            const auto Needed = Definition->Draw.KillsPerDraw;
            Name = FText::Format(LOCTEXT("KillMeter", "{0}   {1}/{2}"), Name,
                FText::AsNumber(Spec.Meter.Kills % Needed), FText::AsNumber(Needed));
            if (const auto *Current = Spec.Meter.Borrowed.Get()) {
                FText Words;
                Current->AbilityDef.GetRichText(Words, Spec.Meter.Draw.RolledAttributes);
                Rule = FText::Format(LOCTEXT("Granted", "{0}\n{1} · {2}"), Rule, Current->Name,
                    FMythicItemFacts::FormatEffect(Words, bShowRanges));
            }
        }
        if (Spec.SourceSocketGuid.IsValid() && Definition->Reservoir.IsValid()) {
            Name = FText::Format(LOCTEXT("ChargeMeter", "{0}   {1}/{2}"), Name,
                FText::AsNumber(FMath::FloorToInt(Spec.Meter.Stored)), FText::AsNumber(Definition->Reservoir.Capacity));
        }
    } else {
        Name = LOCTEXT("LoadingTalent", "Reading effect…");
    }
}

FText PairName(const FMythicSocketCombination &Recipe) {
    TArray<FText> Stones;
    for (const auto &Tag : Recipe.Ingredients) {
        FText Name = ReadableTag(Tag);
        if (Name.IsEmpty()) return LOCTEXT("SocketCombination", "Socket combination");
        Stones.Add(MoveTemp(Name));
    }
    return FText::Join(LOCTEXT("CombinedStones", " + "), Stones);
}

void ReadFittedTalent(const FTalentSpec &Spec, const UMythicItemInstance *Host, bool bShowRanges,
                      FText &Name, FText &Rule, TSoftObjectPtr<UTexture2D> &Icon, FText &Source) {
    ReadTalent(Spec, bShowRanges, Name, Rule, Icon);
    const auto *Sockets = Host ? Host->GetFragment<USocketsFragment>() : nullptr;
    if (!Sockets || Spec.IsIntrinsic()) return;
    if (Spec.bCombination) {
        for (const auto &Recipe : Sockets->GetCombinations()) {
            if (Recipe.Effect.Get() == Spec.TalentDef.Get()) {
                Source = PairName(Recipe);
                return;
            }
        }
        return;
    }
    for (int32 I = 0; I < Sockets->GetSocketCount(); ++I) {
        const auto *Well = Sockets->GetSocketState(I);
        if (!Well || Well->SocketGuid != Spec.SourceSocketGuid) continue;
        const auto *Stone = Sockets->GetStone(I);
        if (const auto *Definition = Stone ? Stone->Definition.Get() : nullptr) {
            if (!Definition->Icon2d.IsNull()) Icon = Definition->Icon2d;
            if (!Name.ToString().StartsWith(Definition->Name.ToString())) Source = Definition->Name;
        }
        return;
    }
}

void PreviewCombinations(const UMythicItemInstance &Item, const UMythicItemInstance &Host,
                         bool bShowRanges, TArray<FMythicItemFact> &Out) {
    const auto *Sockets = Host.GetFragment<USocketsFragment>();
    if (!Sockets || Sockets->GetCombinations().IsEmpty()) return;
    const auto Stone = FMythicGemSelection::GetGemType(&Item, &Host);
    if (!Stone.IsValid()) return;
    for (const auto &Recipe : Sockets->GetCombinations()) {
        if (!Recipe.Effect || Recipe.Ingredients.Num() > Sockets->GetSocketCount()
            || Recipe.Missing(*Sockets) != 1 || Recipe.Missing(*Sockets, Stone) != 0) continue;
        auto &Line = Out.AddDefaulted_GetRef();
        Line.Kind = EMythicItemLine::Talent;
        ReadTalent(Recipe.Roll(Host.GetItemInstanceGuid()), bShowRanges, Line.Label, Line.Inspected, Line.InspectedIcon);
        Line.InspectedGem = FText::Format(LOCTEXT("CompletesPair", "Completes {0}"), PairName(Recipe));
    }
}

FText ReadTags(const FGameplayTagContainer &Tags) {
    TArray<FText> Names;
    for (const FGameplayTag Tag : Tags) {
        FText Name = ReadableTag(Tag);
        if (!Name.IsEmpty() && !Names.ContainsByPredicate([&](const FText &Other) { return Name.EqualTo(Other); })) {
            Names.Add(MoveTemp(Name));
        }
    }
    return FText::Join(LOCTEXT("List", ", "), Names);
}

void AppendHarvest(const UMythicItemInstance &Item, const UMythicItemInstance *Other,
                   TArray<FMythicItemFact> &Out) {
    const auto *A = Item.GetFragment<UHarvestToolFragment>();
    const auto *B = Other ? Other->GetFragment<UHarvestToolFragment>() : nullptr;
    if (!A && !B) return;
    auto Add = [&](const FText &Name, auto Property, bool bLowerIsBetter = false) {
        auto &Line = AddFact(Out, Name, A ? FText::AsNumber(A->*Property) : FText(),
                             B ? FText::AsNumber(B->*Property) : FText());
        if (!A || !B || !A->ToolType || A->ToolType != B->ToolType) return;
        const double Change = double(A->*Property) - double(B->*Property);
        if (FMath::IsNearlyZero(Change) || Line.Inspected.EqualTo(Line.Equipped)) return;
        const auto Format = FNumberFormattingOptions().SetAlwaysSign(true);
        Line.Difference = FText::AsNumber(Change, &Format);
        Line.Verdict = (Change < 0.) == bLowerIsBetter
            ? EMythicComparisonVerdict::Better : EMythicComparisonVerdict::Worse;
    };
    Add(LOCTEXT("ToolTier", "Tool tier"), &UHarvestToolFragment::ToolTier);
    Add(LOCTEXT("Work", "Work per swing"), &UHarvestToolFragment::BaseWork);
    Add(LOCTEXT("Targets", "Targets per swing"), &UHarvestToolFragment::MaxNodesPerCycle);
    Add(LOCTEXT("Wear", "Wear per hit"), &UHarvestToolFragment::DurabilityWearPerAcceptedHit, true);
}

void AppendUtility(const UMythicItemInstance &Item, const UMythicItemInstance *Other, TArray<FMythicItemFact> &Out) {
    auto Add = [&](const FText &Label, auto Read) {
        FText Left = Read(Item);
        FText Right = Other ? Read(*Other) : FText();
        if (!Left.IsEmpty() || !Right.IsEmpty()) AddFact(Out, Label, MoveTemp(Left), MoveTemp(Right));
    };
    Add(LOCTEXT("Quality", "Quality"), [](const UMythicItemInstance &Stack) {
        const auto *Quality = Stack.GetFragment<UYieldQualityFragment>();
        return Quality ? ReadableTag(Quality->GetQualityTag()) : FText();
    });
    Add(LOCTEXT("Freshness", "Freshness"), [](const UMythicItemInstance &Stack) {
        const auto *Food = Stack.GetFragment<UPerishableFragment>();
        if (!Food || Food->PerishableConfig.ShelfLifeSeconds <= 0.) return FText();
        const float Fraction = Food->GetFreshnessFractionNow();
        return Fraction > 0.f ? FText::AsPercent(Fraction) : LOCTEXT("Spoiled", "Spoiled");
    });
    Add(LOCTEXT("Produces", "Grows into"), [](const UMythicItemInstance &Stack) {
        const auto *Crop = USeedFragment::FindCrop(Stack.GetItemDefinition());
        return Crop ? Crop->DisplayName : FText();
    });
    Add(LOCTEXT("Bait", "Bait"), [](const UMythicItemInstance &Stack) {
        const auto *Bait = Stack.GetFragment<UBaitFragment>();
        return Bait ? ReadTags(Bait->BaitTags) : FText();
    });
    Add(LOCTEXT("CraftAt", "Made at"), [](const UMythicItemInstance &Stack) {
        const auto *Recipe = Stack.GetFragment<UCraftableFragment>();
        return Recipe ? ReadableTag(Recipe->RequiredStationTag) : FText();
    });
    Add(LOCTEXT("Map", "Map"), [](const UMythicItemInstance &Stack) {
        const auto *Map = Stack.GetFragment<UTreasureMapFragment>();
        return Map ? Map->MapName : FText();
    });
    Add(LOCTEXT("Block", "While blocking"), [](const UMythicItemInstance &Stack) {
        const auto *Def = Stack.GetItemDefinition();
        const auto *Guard = Def ? UItemDefinition::GetFragment<UWeaponBlockFragment>(Def) : nullptr;
        return Guard ? ReadTags(Guard->GrantedTags) : FText();
    });
    Add(LOCTEXT("Heavy", "Heavy strike"), [](const UMythicItemInstance &Stack) {
        const auto *Heavy = Stack.GetFragment<UWeaponSecondaryAttackFragment>();
        return Heavy && Heavy->HasValidHeavyTuning()
            ? FText::Format(LOCTEXT("HeavyRatios", "{0} damage · {1} speed"),
                            FText::AsPercent(Heavy->DamageMultiplier), FText::AsPercent(Heavy->AttackRateMultiplier))
            : FText();
    });
}

TArray<FAffixDisplayData> GemGrants(const UMythicItemInstance *Loose, const USocketsFragment *Host, int32 Index,
                                  const UMythicItemizationDataRegistrySubsystem *Registry,
                                  TConstArrayView<FRolledAffix> Selected = {}) {
    TArray<FAffixDisplayData> Grants;
    if (!Registry) return Grants;
    const auto *Gem = Loose ? Loose->GetFragment<UMythicGemFragment>() : nullptr;
    const auto *Socket = Host && Index < Host->GetSocketCount() ? Host->GetSocketState(Index) : nullptr;
    if (!Gem && (!Socket || !Socket->bFilled)) return Grants;
    TArray<FRolledAffix> Rolls;
    FGameplayTagContainer Tags;
    if (Gem) {
        if (Selected.IsEmpty()) Gem->GetGrantedAffixSnapshots(Rolls);
        Loose->GetTypeProbe(Tags);
    }
    // A gem can have a different level and different tags from the equipment that holds it.
    TConstArrayView<FRolledAffix> Snapshots = Selected;
    if (Snapshots.IsEmpty()) Snapshots = Gem ? Rolls : Socket->SocketedAffixSnapshots;
    for (const auto &Roll : Snapshots) {
        FAffixDisplayData Grant;
        const bool bReady = Gem
            ? UMythicAffixViewDataLibrary::BuildViewDataWithItemContext(Roll, Tags,
                  FMath::Max(1, Loose->GetItemLevel()), Registry, Grant.ViewData)
            : UMythicAffixViewDataLibrary::BuildViewData(Roll, Registry, Grant.ViewData);
        if (bReady) Grants.Add(MoveTemp(Grant));
    }
    return Grants;
}

FText Destination(const FMythicGemUse &Use) {
    if (!Use.Destination.IsEmpty()) return Use.Destination;
    if (Use.EquipmentSlot && !Use.EquipmentSlot->DisplayName.IsEmpty()) return Use.EquipmentSlot->DisplayName;
    return ReadableTag(Use.ItemType);
}

void DescribeStone(const UMythicItemInstance &Item, const UMythicGemFragment &Gem, const UMythicItemInstance *Host,
                   const UMythicItemizationDataRegistrySubsystem *Registry, bool bShowRanges,
                   TArray<FMythicItemFact> &Out) {
    const FMythicGemUse *Match = nullptr;
    if (Host && !Gem.FindUse(*Host, Match)) return;
    for (const auto &Use : Gem.Recipe().Uses) {
        if (Host && Match != &Use) continue;
        const auto DestinationName = Host ? FText() : Destination(Use);
        TArray<FRolledAffix> Rolls;
        TArray<FTalentSpec> Powers;
        if (!Gem.ReadUse(&Use, Rolls, Powers)) continue;
        if (!Rolls.IsEmpty()) {
            const auto Grants = GemGrants(&Item, nullptr, INDEX_NONE, Registry, Rolls);
            const int32 First = Out.Num();
            FMythicItemFacts::AppendAffixes(Grants, {}, bShowRanges, false, Out);
            if (Out.Num() > First) Out[First].Destination = DestinationName;
        }
        const int32 FirstTalent = Out.Num();
        for (const auto &Power : Powers) {
            auto &Line = Out.AddDefaulted_GetRef();
            Line.Kind = EMythicItemLine::Talent;
            ReadTalent(Power, bShowRanges, Line.Label, Line.Inspected, Line.InspectedIcon);
        }
        if (Out.Num() > FirstTalent) Out[FirstTalent].Destination = DestinationName;
    }
}
} // namespace

void FMythicItemFacts::AppendDetails(const UMythicItemInstance &Inspected, const UMythicItemInstance *Equipped,
                                     bool bShowRanges, TArray<FMythicItemFact> &Out,
                                     const UMythicItemizationDataRegistrySubsystem *Registry, bool bCompareAll,
                                     const UMythicItemInstance *FittingHost) {
    const auto *A = Inspected.GetItemDefinition();
    const auto *B = Equipped ? Equipped->GetItemDefinition() : nullptr;
    if (!A) return;
    auto AddOptional = [&](FText Label, FText Left, FText Right, EMythicItemLine Kind) {
        if (!Left.IsEmpty() || !Right.IsEmpty()) {
            AddFact(Out, MoveTemp(Label), MoveTemp(Left), MoveTemp(Right)).Kind = Kind;
        }
    };
    AddOptional(LOCTEXT("Requires", "Requires"), ReadableTag(A->RequiredEquipTag),
                B ? ReadableTag(B->RequiredEquipTag) : FText(), EMythicItemLine::Attribute);
    AppendHarvest(Inspected, Equipped, Out);
    AppendUtility(Inspected, Equipped, Out);
    const auto *Stone = Inspected.GetFragment<UMythicGemFragment>();
    if (Stone && !Stone->Recipe().Uses.IsEmpty()) {
        DescribeStone(Inspected, *Stone, FittingHost, Registry, bShowRanges, Out);
    } else {
        const auto Loose = GemGrants(&Inspected, nullptr, INDEX_NONE, Registry);
        const auto WornGem = GemGrants(Equipped, nullptr, INDEX_NONE, Registry);
        if (!Loose.IsEmpty() || !WornGem.IsEmpty()) AppendAffixes(Loose, WornGem, bShowRanges, bCompareAll, Out);
    }
    if (Stone && FittingHost) PreviewCombinations(Inspected, *FittingHost, bShowRanges, Out);
    const auto Usage = [bShowRanges, Registry](const UMythicItemInstance *Item) -> FText {
        const auto *Use = Item ? Item->GetFragment<UConsumableEffectFragment>() : nullptr;
        return Use ? ReadConsumable(*Use, Registry, bShowRanges) : FText();
    };
    AddOptional(LOCTEXT("OnUse", "On use"), Usage(&Inspected), Usage(Equipped), EMythicItemLine::Power);

    const auto *Effects = Inspected.GetFragment<UTalentFragment>();
    const auto *WornEffects = Equipped ? Equipped->GetFragment<UTalentFragment>() : nullptr;
    const auto Talents = [](const UTalentFragment *Fragment) -> TConstArrayView<FTalentSpec> {
        if (!Fragment) return {};
        return Fragment->TalentRuntimeReplicatedData.RolledTalents;
    };
    const auto Left = Talents(Effects);
    const auto Right = Talents(WornEffects);
    TBitArray<> Used(false, Right.Num());
    for (const FTalentSpec &Spec : Left) {
        auto &Line = Out.AddDefaulted_GetRef();
        Line.Kind = EMythicItemLine::Talent;
        ReadFittedTalent(Spec, &Inspected, bShowRanges, Line.Label, Line.Inspected, Line.InspectedIcon, Line.InspectedGem);
        Line.bInspectedSuppressed = Spec.bSuppressed;
        for (int32 Index = 0; Index < Right.Num(); ++Index) {
            if (!Used[Index] && Right[Index].TalentDef == Spec.TalentDef && Right[Index].bCombination == Spec.bCombination
                && Right[Index].IsIntrinsic() == Spec.IsIntrinsic()) {
                Used[Index] = true;
                ReadFittedTalent(Right[Index], Equipped, bShowRanges, Line.EquippedLabel, Line.Equipped, Line.EquippedIcon, Line.EquippedGem);
                Line.bEquippedSuppressed = Right[Index].bSuppressed;
                break;
            }
        }
    }
    for (int32 Index = 0; Index < Right.Num(); ++Index) {
        if (Used[Index]) continue;
        auto &Line = Out.AddDefaulted_GetRef();
        Line.Kind = EMythicItemLine::Talent;
        ReadFittedTalent(Right[Index], Equipped, bShowRanges, Line.EquippedLabel, Line.Equipped, Line.EquippedIcon, Line.EquippedGem);
        Line.bEquippedSuppressed = Right[Index].bSuppressed;
    }

    const auto *Slots = Inspected.GetFragment<USocketsFragment>();
    const auto *WornSlots = Equipped ? Equipped->GetFragment<USocketsFragment>() : nullptr;
    const int32 Count = FMath::Max(Slots ? Slots->GetSocketCount() : 0, WornSlots ? WornSlots->GetSocketCount() : 0);
    for (int32 Index = 0; Index < Count; ++Index) {
        const int32 TitleIndex = Out.Num();
        AddOptional(FText::Format(LOCTEXT("Socket", "Socket {0}"), FText::AsNumber(Index + 1)),
                    SocketName(Slots, Index), SocketName(WornSlots, Index), EMythicItemLine::Socket);
        if (Out.IsValidIndex(TitleIndex)) Out[TitleIndex].SocketIndex = Index;

        const auto Offered = GemGrants(nullptr, Slots, Index, Registry);
        const auto Worn = GemGrants(nullptr, WornSlots, Index, Registry);
        if (Offered.IsEmpty() && Worn.IsEmpty()) continue;
        const int32 Start = Out.Num();
        AppendAffixes(Offered, Worn, bShowRanges, bCompareAll, Out);
        // Preserve socket order, even when two gems contribute to the same stat.
        for (int32 Row = Start; Row < Out.Num(); ++Row) {
            Out[Row].Kind = EMythicItemLine::Socket;
            Out[Row].bSocketBonus = true;
            Out[Row].SocketIndex = Index;
        }
    }
    AddOptional(FText(), A->Description, B ? B->Description : FText(), EMythicItemLine::Description);
}

void FMythicItemFacts::JoinSocketLabels(TArray<FMythicItemFact> &Rows) {
    for (int32 Index = Rows.Num() - 1; Index >= 0; --Index) {
        auto &Title = Rows[Index];
        if (Title.SocketIndex == INDEX_NONE || Title.bSocketBonus) continue;
        const auto Position = FText::AsNumber(Title.SocketIndex + 1);
        const auto Source = [&](const FText &Name) {
            return FText::Format(LOCTEXT("GemPosition", "{0} · {1}"), Position, Name);
        };
        bool bLeft = false, bRight = false;
        for (int32 Next = Index + 1; Next < Rows.Num(); ++Next) {
            auto &Grant = Rows[Next];
            if (Grant.SocketIndex != Title.SocketIndex || !Grant.bSocketBonus) break;
            if (Grant.HasInspected() && !Title.Inspected.IsEmpty()) {
                Grant.InspectedGem = Source(Title.Inspected);
                bLeft = true;
            }
            if (Grant.HasEquipped() && !Title.Equipped.IsEmpty()) {
                Grant.EquippedGem = Source(Title.Equipped);
                bRight = true;
            }
        }
        if (bLeft) Title.Inspected = FText();
        if (bRight) Title.Equipped = FText();
        // A restricted empty setting or an unresolved gem has no grant. Keep its own row.
        if (!Title.HasInspected() && !Title.HasEquipped()) Rows.RemoveAt(Index);
    }
}

void FMythicItemFacts::OrderForComparison(TArray<FMythicItemFact> &Rows) {
    Rows.StableSort([](const FMythicItemFact &A, const FMythicItemFact &B) {
        if (A.Kind != B.Kind) return A.Kind < B.Kind;
        return (A.Kind == EMythicItemLine::Modifier || A.Kind == EMythicItemLine::Talent)
            && A.IsShared() && !B.IsShared();
    });
    // Adding space only for matched values lets a short card finish early.
    int32 Left = 0;
    int32 Right = 0;
    int32 LastSocket = INDEX_NONE;
    EMythicItemLine Previous = EMythicItemLine::Measure;
    for (auto &Fact : Rows) {
        if (Previous != Fact.Kind || Fact.IsShared() || LastSocket != Fact.SocketIndex) Left = Right = FMath::Max(Left, Right);
        Fact.ComparisonRow = Fact.HasInspected() ? Left : Right;
        if (Fact.HasInspected()) ++Left;
        if (Fact.HasEquipped()) ++Right;
        Previous = Fact.Kind;
        LastSocket = Fact.SocketIndex;
    }
}

FText FMythicItemFacts::SlotLabel(const UMythicInventoryComponent &Inventory, int32 SlotIndex) {
    FMythicInventorySlotEntry Entry;
    if (!Inventory.GetSlotEntry(SlotIndex, Entry) || !Entry.SlotDefinition || Entry.SlotDefinition->DisplayName.IsEmptyOrWhitespace()) {
        return FText::Format(NSLOCTEXT("MythicInventory", "SlotNumber", "Slot {0}"),
                             FText::AsNumber(SlotIndex + 1));
    }

    int32 TotalMatching = 0;
    int32 Ordinal = 0;
    for (int32 Index = 0; Index < Inventory.GetAllSlots().Num(); ++Index) {
        const FMythicInventorySlotEntry &Candidate = Inventory.GetAllSlots()[Index];
        if (Candidate.SlotDefinition == Entry.SlotDefinition) {
            ++TotalMatching;
            if (Index <= SlotIndex) {
                ++Ordinal;
            }
        }
    }
    return TotalMatching > 1
        ? FText::Format(NSLOCTEXT("MythicInventory", "SharedSlot", "Slot {0}"), FText::AsNumber(Ordinal))
        : Entry.SlotDefinition->DisplayName;
}

#undef LOCTEXT_NAMESPACE


bool FMythicItemComparisonPresentation::HasVisibleDelta(const FAttributeDiff &Diff) {
    return Diff.ComparisonTag.IsValid()
        && Diff.Movement != EMythicStatValueMovement::Equal
        && !Diff.FormattedDelta.IsEmpty();
}

FText FMythicItemComparisonPresentation::BuildDeltaToken(const FAttributeDiff &Diff) {
    if (!HasVisibleDelta(Diff)) {
        return FText::GetEmpty();
    }
    return Diff.FormattedDelta;
}

FText FMythicItemComparisonPresentation::BuildMovementGlyph(const FAttributeDiff &Diff) {
    (void)Diff;
    return FText::GetEmpty();
}

FLinearColor FMythicItemComparisonPresentation::ResolveOutcomeColor(
    const EMythicComparisonVerdict Verdict) {
    const UMythicUIStyleSettings &Style = FMythicUIStyle::Get();
    if (Verdict == EMythicComparisonVerdict::Better) {
        return FMythicSignalPalette::Signal(EMythicSignalRole::Recovery, Style.ComparisonBetter);
    }
    if (Verdict == EMythicComparisonVerdict::Worse) {
        return FMythicSignalPalette::Signal(EMythicSignalRole::Harm, Style.ComparisonWorse);
    }
    return Style.ComparisonNeutral;
}

FLinearColor FMythicItemComparisonPresentation::ResolveCombinedOutcomeColor(
    const TConstArrayView<const FAttributeDiff *> Diffs) {
    bool bHasBetter = false;
    bool bHasWorse = false;
    for (const FAttributeDiff *Diff : Diffs) {
        bHasBetter |= Diff && Diff->Verdict == EMythicComparisonVerdict::Better;
        bHasWorse |= Diff && Diff->Verdict == EMythicComparisonVerdict::Worse;
    }
    if (bHasBetter != bHasWorse) {
        return ResolveOutcomeColor(
            bHasBetter ? EMythicComparisonVerdict::Better : EMythicComparisonVerdict::Worse);
    }
    return ResolveOutcomeColor(EMythicComparisonVerdict::Neutral);
}
