#include "Itemization/MythicLootSettings.h"
#include "Itemization/Inventory/ItemDefinition.h"

UItemDefinition *UMythicLootSettings::GetCurrencyItemDefinition() const {
    return CurrencyItemDefinition.Get();
}
