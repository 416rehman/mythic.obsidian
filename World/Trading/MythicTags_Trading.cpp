#include "World/Trading/MythicTags_Trading.h"
#include "Stats/MythicTags_Stats.h"

UE_DEFINE_GAMEPLAY_TAG_COMMENT(STAT_TRADE_PROFIT, "Stat.Trade.Profit",
                               "Lifetime coins earned from a stall of their own.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(STAT_TRADE_CONTRABAND_SOLD, "Stat.Trade.ContrabandSold",
                               "Lifetime contraband units sold to black-market vendors.");

UE_DEFINE_GAMEPLAY_TAG_COMMENT(TAG_TRADING_EVENT_RUMOR, "LivingWorld.Event.Trade.Rumor",
                               "A trade rumor beat: a notable price differential between two settlements surfaced through the chronicle.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(TAG_TRADING_EVENT_DEFICIT_FOOD, "LivingWorld.Event.Trade.Deficit.Food",
                               "A faction ran short of food, well before a famine. It may ask for a delivery.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(TAG_TRADING_EVENT_DEFICIT_MATERIALS, "LivingWorld.Event.Trade.Deficit.Materials",
                               "Edge-triggered: a faction's Materials reserve fell below the trading deficit threshold (its faction may ask players for help).");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(TAG_TRADING_EVENT_DEFICIT_ARMS, "LivingWorld.Event.Trade.Deficit.Arms",
                               "Edge-triggered: a faction's Arms reserve fell below the trading deficit threshold (its faction may ask players for help).");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(TAG_TRADING_EVENT_STALL_SALE, "LivingWorld.Event.Trade.StallSale",
                               "A player stall sold goods into the local settlement economy.");

UE_DEFINE_GAMEPLAY_TAG_COMMENT(TAG_TRADING_ACTION_CONTRABAND, "LivingWorld.Action.Trade.Contraband",
                               "A contraband sale action — rides the crime-witness pipeline; real perceiving witnesses decide whether it is a crime.");

UE_DEFINE_GAMEPLAY_TAG_COMMENT(TAG_TRADING_CHOICE_BUY, "Interaction.Choice.Buy", "Buys goods from a stall.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(TAG_TRADING_CHOICE_SELL, "Interaction.Choice.Sell", "Sells goods from the pack to a vendor.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(TAG_TRADING_CHOICE_REPAIR, "Interaction.Choice.Repair", "Has a vendor mend worn gear.");
UE_DEFINE_GAMEPLAY_TAG_COMMENT(TAG_TRADING_CHOICE_RECOVER, "Interaction.Choice.RecoverStone", "Pays a jeweller to take one fitting out of an item.");
