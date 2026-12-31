// Copyright Stellar Games. All Rights Reserved.

#include "MythicHudNotice.h"
#include "Itemization/Inventory/ItemDefinition.h"

FMythicHudNotice FMythicHudNotice::ForPickup(const UItemDefinition &Item, int32 Quantity, bool bGold) {
    FMythicHudNotice Notice;
    Notice.Kind = EMythicNoticeKind::Loot;
    Notice.Count = Quantity;
    if (bGold) {
        Notice.Gold = Quantity;
        Notice.StackKey = TEXT("Currency.Gold");
    } else {
        Notice.Pickup = &Item;
        Notice.Text = Item.Name;
        Notice.StackKey = Item.GetFName();
    }
    return Notice;
}

void FMythicAwardQueue::Add(const FMythicHudNotice &Award) {
    if (!Award.IsAward()) return;
    if (Award.Pickup && Award.Count > 0 && !Pending.IsEmpty()) {
        auto &Last = Pending.Last();
        if (Last.Pickup == Award.Pickup && Last.bDroppedNearby == Award.bDroppedNearby
            && Last.Count <= MAX_int32 - Award.Count) {
            Last.Count += Award.Count;
            return;
        }
    }
    Pending.Add(Award);
}

bool FMythicAwardQueue::Take(FMythicHudNotice &Out) {
    if (!Pending.IsValidIndex(Next)) return false;
    Out = MoveTemp(Pending[Next++]);
    if (Next == Pending.Num()) {
        Pending.Reset();
        Next = 0;
    } else if (Next >= Pending.Num() - Next) {
        Pending.RemoveAt(0, Next, EAllowShrinking::No);
        Next = 0;
    }
    return true;
}

void FMythicAwardQueue::Restore(FMythicHudNotice &&Interrupted) {
    if (!Interrupted.IsAward()) return;
    if (Next > 0) Pending[--Next] = MoveTemp(Interrupted);
    else Pending.Insert(MoveTemp(Interrupted), 0);
}
