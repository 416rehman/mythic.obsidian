#include "ConversionRecipe.h"

#include "GAS/MythicTagComponent.h"
#include "GameFramework/Controller.h"
#include "Itemization/InventoryProviderInterface.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Itemization/Inventory/Fragments/ItemFragment.h"
#include "Itemization/Inventory/Fragments/Passive/DurabilityFragment.h"

#if WITH_EDITOR
#include "Misc/DataValidation.h"
#endif

bool FConversionIngredient::MatchesInstance(const UMythicItemInstance *Inst) const {
    if (!Inst || !Inst->GetItemDefinition()) {
        return false;
    }

    bool bTypeMatch = false;
    if (MatchMode == EConversionMatchMode::ExactItem) {
        bTypeMatch = (Inst->GetItemDefinition() == ExactItem.Get());
    }
    else {
        FGameplayTagContainer Probe;
        Inst->GetTypeProbe(Probe);
        bTypeMatch = !TypeQuery.IsEmpty() && TypeQuery.Matches(Probe);
    }
    if (!bTypeMatch) {
        return false;
    }

    if (Inst->GetItemLevel() < MinItemLevel) {
        return false;
    }

    for (const FGameplayTag &T : RequiredItemTags) {
        if (!Inst->HasTag(T)) {
            return false;
        }
    }
    return true;
}

const UItemDefinition *FConversionProduct::GetDefinition() const {
    return Mode == EConversionProductMode::Create ? ItemDefinition.Get() : TransformToDefinition.Get();
}

bool UConversionRecipe::MatchesStation(const FGameplayTagContainer &StationOwnedTags) const {
    return Requirements.StationTagQuery.IsEmpty() || Requirements.StationTagQuery.Matches(StationOwnedTags);
}

bool UConversionRecipe::MatchesInputs(const TArray<UMythicItemInstance *> &InInputs) const {
    for (const FConversionIngredient &Ing : Inputs) {
        if (!Ing.bConsumed) {
            continue;
        }
        int32 Found = 0;
        for (const UMythicItemInstance *Inst : InInputs) {
            if (Inst && Ing.MatchesInstance(Inst)) {
                Found += Inst->GetStacks();
            }
        }
        if (Found < Ing.RequiredAmount) {
            return false;
        }
    }
    return true;
}

bool UConversionRecipe::IsAvailableTo(AController &Crafter, const FGameplayTagContainer &StationTags, FText &Why) const {
    if (!MatchesStation(StationTags)) {
        Why = NSLOCTEXT("Conversion", "WrongStation", "Not available at this station");
        return false;
    }
    const auto *Provider = Cast<IInventoryProviderInterface>(&Crafter);
    if (!Requirements.InstigatorTagQuery.IsEmpty()
        && (!Provider || !Requirements.InstigatorTagQuery.Matches(UMythicTagComponent::Read(Provider->GetSchematicsASC())))) {
        Why = NSLOCTEXT("Conversion", "RecipeLocked", "Requires a schematic you have not learned");
        return false;
    }
    return PassesDynamicGates(&Crafter, Why);
}

TArray<int32, TInlineAllocator<4>> UConversionRecipe::FindTransformedInputs() const {
    TArray<int32, TInlineAllocator<4>> Transformed;
    for (const FConversionProduct &Product : Products) {
        int32 Chosen = INDEX_NONE;
        for (int32 Index = 0; Product.Mode == EConversionProductMode::Transform && Chosen == INDEX_NONE && Index < Inputs.Num(); ++Index) {
            const FConversionIngredient &Input = Inputs[Index];
            const bool bMendable = Input.MatchMode == EConversionMatchMode::TypeQuery
                || (Input.ExactItem.Get() && UItemDefinition::GetFragment<UDurabilityFragment>(Input.ExactItem.Get()));
            if (Input.bConsumed && !Transformed.Contains(Index) && (!Product.bRepairToFull || bMendable)) Chosen = Index;
        }
        Transformed.Add(Chosen);
    }
    return Transformed;
}

int32 UConversionRecipe::ResolveProductLevel(EProductLevelMode LevelMode, int32 InputLevel, int32 StationLevel, int32 FixedLevel) {
    switch (LevelMode) {
    case EProductLevelMode::InheritInputLevel:
        return InputLevel;
    case EProductLevelMode::InheritStationLevel:
        return StationLevel;
    case EProductLevelMode::FixedLevel:
    default:
        return FixedLevel;
    }
}

int32 UConversionRecipe::ComputeProficiencyScaledLevel(int32 CrafterLevel, int32 BaseLevel, int32 PerLevelBonus, int32 MaxLevel) {
    const int64 Scaled = (int64)BaseLevel + (int64)FMath::Max(0, CrafterLevel) * (int64)FMath::Max(0, PerLevelBonus);
    const int32 Level = (int32)FMath::Clamp<int64>(Scaled, 0, (int64)MAX_int32);
    return MaxLevel > 0 ? FMath::Min(Level, MaxLevel) : Level;
}

float UConversionRecipe::ComputeCraftingXpReward(float BaseXpPerCraft, int32 Pieces, int32 CrafterLevel, int32 NoGainAtOrAboveLevel) {
    if (BaseXpPerCraft <= 0.0f || Pieces <= 0) {
        return 0.0f;
    }
    if (NoGainAtOrAboveLevel > 0 && CrafterLevel >= NoGainAtOrAboveLevel) {
        return 0.0f;
    }
    return BaseXpPerCraft * (float)Pieces;
}

#if WITH_EDITOR

static FString Conversion_IngredientLabel(const FConversionIngredient &Ing) {
    FString Target;
    if (Ing.MatchMode == EConversionMatchMode::ExactItem) {
        Target = Ing.ExactItem.IsNull() ? TEXT("<none>") : Ing.ExactItem.GetAssetName();
    }
    else {
        Target = TEXT("Query");
    }
    return FString::Printf(TEXT("%dx %s%s"), Ing.RequiredAmount, *Target, Ing.bConsumed ? TEXT("") : TEXT(" (tool)"));
}

static FString Conversion_ProductLabel(const FConversionProduct &P) {
    if (P.Mode == EConversionProductMode::Create) {
        const FString Name = P.ItemDefinition.IsNull() ? TEXT("<none>") : P.ItemDefinition.GetAssetName();
        FString Label = FString::Printf(TEXT("%dx %s"), P.Quantity, *Name);
        if (P.Probability < 1.f) {
            Label += FString::Printf(TEXT(" (%.0f%%)"), P.Probability * 100.f);
        }
        return Label;
    }

    FString Target = P.TransformToDefinition.IsNull()
        ? (P.NewItemType.IsValid() ? P.NewItemType.ToString() : TEXT("tags"))
        : P.TransformToDefinition.GetAssetName();
    return FString::Printf(TEXT("Transform -> %s"), *Target);
}

void UConversionRecipe::RebuildDisplayLabels() {
    for (FConversionIngredient &Ing : Inputs) {
        Ing.DisplayLabel = Conversion_IngredientLabel(Ing);
    }
    for (FConversionProduct &P : Products) {
        P.DisplayLabel = Conversion_ProductLabel(P);
    }
    for (FFuelDefinition &Fuel : Process.AcceptedFuels) {
        Fuel.DisplayLabel = FString::Printf(TEXT("%s @ %.1fs/unit"), *Conversion_IngredientLabel(Fuel.FuelMatch), Fuel.BurnSecondsPerUnit);
    }
}

void UConversionRecipe::PostLoad() {
    Super::PostLoad();
    RebuildDisplayLabels();
}

void UConversionRecipe::PostEditChangeProperty(FPropertyChangedEvent &PropertyChangedEvent) {
    Super::PostEditChangeProperty(PropertyChangedEvent);
    RebuildDisplayLabels();
}

EDataValidationResult UConversionRecipe::IsDataValid(FDataValidationContext &Context) const {
    EDataValidationResult Result = Super::IsDataValid(Context);
    auto Fail = [&](const FString &Msg) {
        Context.AddError(FText::FromString(Msg));
        Result = EDataValidationResult::Invalid;
    };

    int32 ConsumedInputs = 0;
    for (const FConversionIngredient &Ing : Inputs) {
        if (Ing.bConsumed) {
            ConsumedInputs++;
        }
    }

    if (ConsumedInputs == 0 && Products.Num() == 0) {
        Fail(TEXT("Recipe has no consumed inputs and no products."));
    }

    if (!RecipeId.IsValid()) {
        Fail(TEXT("Recipe has no RecipeId (stable identity is required)."));
    }

    if (Process.bRequiresFuel) {
        if (Process.AcceptedFuels.IsEmpty()) {
            Fail(TEXT("Recipe requires fuel but lists no AcceptedFuels."));
        }
        if (Process.Duration <= 0.f) {
            Fail(TEXT("A recipe that requires fuel needs a Duration above 0, because the fuel it takes comes from the time."));
        }
        for (int32 i = 0; i < Process.AcceptedFuels.Num(); i++) {
            if (Process.AcceptedFuels[i].BurnSecondsPerUnit <= 0.f) {
                Fail(FString::Printf(TEXT("AcceptedFuels %d: BurnSecondsPerUnit must be above 0."), i));
            }
        }
    }

    for (int32 i = 0; i < Inputs.Num(); i++) {
        if (Inputs[i].MatchMode == EConversionMatchMode::ExactItem) {
            Inputs[i].ExactItem.LoadSynchronous();
        }
        else if (Inputs[i].Name.IsEmpty()) {
            Fail(FString::Printf(TEXT("Input %d takes any fitting item, so it needs a Name that players can read."), i));
        }
    }
    const auto Transformed = FindTransformedInputs();

    for (int32 i = 0; i < Products.Num(); i++) {
        const FConversionProduct &P = Products[i];

        if (P.Probability < 0.f || P.Probability > 1.f) {
            Fail(FString::Printf(TEXT("Product %d: Probability must be within [0,1]."), i));
        }
        else if (FMath::IsNearlyZero(P.Probability)) {
            Context.AddWarning(FText::FromString(FString::Printf(TEXT("Product %d: Probability is 0 (item will never be produced)."), i)));
        }

        if (P.Mode == EConversionProductMode::Create) {
            UItemDefinition *Def = P.ItemDefinition.LoadSynchronous();
            if (!Def) {
                Fail(FString::Printf(TEXT("Product %d (Create): ItemDefinition is not set."), i));
            }
            else if (Def->StackSizeMax > 0 && P.Quantity > Def->StackSizeMax) {
                Fail(FString::Printf(TEXT("Product %d (Create): Quantity %d exceeds the item's StackSizeMax %d. Add multiple product lines."),
                                     i, P.Quantity, Def->StackSizeMax));
            }
        }
        else {
            if (Transformed[i] == INDEX_NONE) {
                Fail(FString::Printf(TEXT("Product %d (Transform): no consumed input is left for it to change%s. Add one."), i,
                                     P.bRepairToFull ? TEXT(" that has durability") : TEXT("")));
            }
            if (P.Probability < 1.f) {
                Fail(FString::Printf(TEXT("Product %d (Transform): Probability must be 1.0 (transforms cannot be chance-based)."), i));
            }

            UItemDefinition *NewDef = P.TransformToDefinition.LoadSynchronous();
            if (NewDef && P.NewItemType.IsValid() && NewDef->ItemType != P.NewItemType) {
                Fail(FString::Printf(TEXT("Product %d (Transform): NewItemType must equal TransformToDefinition->ItemType."), i));
            }

            if (P.bRepairToFull) {
                int32 DurableExactCount = 0;
                for (const FConversionIngredient &In : Inputs) {
                    if (!In.bConsumed || In.MatchMode != EConversionMatchMode::ExactItem) {
                        continue;
                    }
                    if (UItemDefinition *D = In.ExactItem.LoadSynchronous()) {
                        if (UItemDefinition::GetFragment<UDurabilityFragment>(D)) {
                            DurableExactCount++;
                        }
                    }
                }
                if (DurableExactCount > 1) {
                    Fail(FString::Printf(TEXT("Product %d (Transform): bRepairToFull is ambiguous — %d consumed ExactItem "
                        "inputs carry a UDurabilityFragment. Use exactly one durable input."), i, DurableExactCount));
                }
            }

            for (const FConversionIngredient &Ing : Inputs) {
                if (!Ing.bConsumed || Ing.MatchMode != EConversionMatchMode::ExactItem) {
                    continue;
                }
                UItemDefinition *InDef = Ing.ExactItem.LoadSynchronous();
                if (InDef && InDef->StackSizeMax > 1) {
                    Fail(FString::Printf(TEXT("Product %d (Transform): consumed input '%s' is stackable; transform requires a non-stackable input."),
                                         i, *InDef->GetName()));
                }
                if (NewDef && InDef) {
                    bool bSameSchema = (InDef->Fragments.Num() == NewDef->Fragments.Num());
                    for (int32 f = 0; bSameSchema && f < InDef->Fragments.Num(); f++) {
                        UClass *A = InDef->Fragments[f] ? InDef->Fragments[f]->GetClass() : nullptr;
                        UClass *B = NewDef->Fragments[f] ? NewDef->Fragments[f]->GetClass() : nullptr;
                        if (A != B) {
                            bSameSchema = false;
                        }
                    }
                    if (!bSameSchema) {
                        Fail(FString::Printf(TEXT("Product %d (Transform): TransformToDefinition fragment schema differs from input '%s'."),
                                             i, *InDef->GetName()));
                    }
                }
            }

            for (const FConversionIngredient &Ing : Inputs) {
                if (Ing.bConsumed
                    && (Ing.MatchMode == EConversionMatchMode::ExactItem || Ing.MatchMode == EConversionMatchMode::TypeQuery)
                    && Ing.RequiredAmount != 1) {
                    Fail(FString::Printf(TEXT("Product %d (Transform): a consumed input has RequiredAmount=%d, but a Transform "
                                              "consumes exactly ONE non-stackable item per cycle — set RequiredAmount=1."),
                                         i, Ing.RequiredAmount));
                }
            }
        }
    }

    return Result;
}

#endif
