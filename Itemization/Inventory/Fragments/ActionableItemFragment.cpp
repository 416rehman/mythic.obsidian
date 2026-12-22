#include "ActionableItemFragment.h"

bool UActionableItemFragment::CanBeStackedWith(const UItemFragment *Other) const {
    const auto *Action = Cast<UActionableItemFragment>(Other);
    return Action && InputTag == Action->InputTag && Super::CanBeStackedWith(Other);
}
