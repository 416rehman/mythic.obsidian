#include "Interaction/WorldActions/MythicWorldActions.h"

#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "Algo/Transform.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Interaction/ContextActions/MythicTags_ContextActions.h"
#include "Interaction/WorldActions/MythicParticipant.h"
#include "Itemization/Inventory/Fragments/Passive/DurabilityFragment.h"
#include "Itemization/Inventory/Fragments/Passive/YieldQualityFragment.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "MassCommonFragments.h"
#include "MassEntityView.h"
#include "Rewards/ItemReward.h"
#include "Rewards/RewardBase.h"
#include "Settings/MythicRelationsAndLawSettings.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/Harvesting/MythicHarvestWorldSubsystem.h"
#include "World/LivingWorld/Crime/MythicJusticeSubsystem.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/Senses/MythicSigns.h"
#include "World/LivingWorld/Social/MythicPeople.h"
#include "World/LivingWorld/Spawn/MythicDomesticPopulation.h"
#include "World/Ownership/MythicOwnership.h"
#include "World/Sites/MythicSiteComponent.h"
#include "World/Sites/MythicWorldSites.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MythicWorldActions)

FMythicActionEffect FMythicActionEffect::Gives(const UItemDefinition* Definition, int32 Count) {
    FMythicActionEffect Effect;
    if (Definition) Effect.Goods.Add({Definition, 1.f, Count});
    return Effect;
}

FMythicActionEffect FMythicActionEffect::Gives(const FRewardsToGive& Rewards) {
    return FMythicActionEffect().And(Rewards);
}

FMythicActionEffect FMythicActionEffect::Gives(TConstArrayView<FMythicOfferedGoods> Goods) {
    FMythicActionEffect Effect;
    Effect.Goods.Append(Goods);
    return Effect;
}

FMythicActionEffect FMythicActionEffect::Grows(const FMythicActionEffect& Yield) {
    auto Effect = Yield;
    Effect.bLater = true;
    return Effect;
}

FMythicActionEffect FMythicActionEffect::MovesSwitch(const FGuid& Switch) {
    FMythicActionEffect Effect;
    Effect.Moves = Switch;
    return Effect;
}

FMythicActionEffect FMythicActionEffect::HelpsEntity(const FMythicEntityId& Entity) {
    FMythicActionEffect Effect;
    Effect.Helps = Entity;
    return Effect;
}

FMythicActionEffect FMythicActionEffect::TellsNews() {
    FMythicActionEffect Effect;
    Effect.bTellsNews = true;
    return Effect;
}

FMythicActionEffect FMythicActionEffect::Teaches(const FMythicBelief& Lesson) {
    FMythicActionEffect Effect;
    Effect.Lesson = Lesson;
    return Effect;
}

FMythicActionEffect FMythicActionEffect::TakesPlace() {
    FMythicActionEffect Effect;
    Effect.bTakesPlace = true;
    return Effect;
}

FMythicActionEffect FMythicActionEffect::LaysToRest(FMythicFactionId Side) {
    FMythicActionEffect Effect;
    Effect.Buries = Side;
    return Effect;
}

FMythicActionEffect FMythicActionEffect::MendsGear(int32 Coins) {
    FMythicActionEffect Effect;
    Effect.Mends = Coins;
    return Effect;
}

FMythicActionEffect FMythicActionEffect::CarriesUser(float Speed) {
    FMythicActionEffect Effect;
    Effect.Carries = Speed;
    return Effect;
}

FMythicActionEffect FMythicActionEffect::Answers(float Urgency, float Seconds) {
    FMythicActionEffect Effect;
    Effect.Urgency = Urgency;
    Effect.Seconds = Seconds;
    return Effect;
}

FMythicActionEffect FMythicActionEffect::Affects(const FMythicEntityId& Other, float Pleases, float Frightens, float Comforts) {
    FMythicActionEffect Effect;
    Effect.Toward = Other;
    Effect.Pleases = Pleases;
    Effect.Frightens = Frightens;
    Effect.Comforts = Comforts;
    return Effect;
}

FMythicActionEffect& FMythicActionEffect::And(const FRewardsToGive& Rewards) {
    if (Rewards.ItemReward && Rewards.ItemReward->Item) Goods.Add({Rewards.ItemReward->Item, 1.f, Rewards.ItemReward->Quantity});
    return *this;
}

FMythicActionEffect& FMythicActionEffect::Against(const FMythicOwner& Owner) {
    Wrongs = Owner;
    return *this;
}

FMythicActionEffect& FMythicActionEffect::Lasting(float InSeconds, int32 InRounds) {
    Seconds = InSeconds;
    Rounds = InRounds;
    return *this;
}

FMythicActionEffect& FMythicActionEffect::For(int32 Coins) {
    Pays = Coins;
    return *this;
}

FString FMythicActionChoice::ToString() const {
    return Goods.IsNone() ? Way.ToString() : FString::Printf(TEXT("%s %s"), *Way.ToString(), *Goods.ToString());
}

FMythicWorldActionOffer& FMythicWorldActionOffer::Require(const FMythicParticipant& User, FMythicNeededGoods Need, FGameplayTag Reason) {
    Needs.Add(Need);
    User.VisitCarried([&Need](const FMythicCarriedStack& Stack) {
        if (Need.Fits(Stack)) Need.Count -= Stack.Quantity;
        return Need.Count > 0;
    });
    // Goods cannot help with something that is refused for another reason.
    if (Need.Count <= 0 || (!IsAvailable() && !NeedsOnlyGoods())) return *this;
    Refusal = Reason;
    Missing.Add(MoveTemp(Need));
    return *this;
}

FMythicCarriedStack FMythicCarriedStack::Of(const UItemDefinition& Definition) {
    FMythicCarriedStack Stack;
    Stack.Definition = &Definition;
    Stack.Quantity = 1;
    UMythicItemInstance::AppendTypeTags(Stack.Types, {}, &Definition, {});
    if (const auto* Wear = UItemDefinition::GetFragment<UDurabilityFragment>(&Definition)) {
        Stack.Condition = Stack.MaxCondition = Wear->GetMaxDurability();
    }
    return Stack;
}

FMythicCarriedStack FMythicCarriedStack::Of(const UMythicItemInstance& Item) {
    FMythicCarriedStack Stack;
    Stack.Definition = Item.GetItemDefinition();
    Item.AppendTypeTags(Stack.Types);
    Stack.Grade = UYieldQualityFragment::GetTierOfInstance(&Item);
    Stack.Quantity = Item.GetStacks();
    Stack.StolenFrom = Item.GetStolenFrom();
    if (const auto* Wear = Item.GetFragment<UDurabilityFragment>()) {
        Stack.Condition = Wear->GetCurrentDurability();
        Stack.MaxCondition = Wear->GetMaxDurability();
        Stack.bBroken = Wear->IsBroken();
    }
    return Stack;
}

TOptional<FMythicCarriedStack> FMythicParticipant::FindCarried(TFunctionRef<bool(const FMythicCarriedStack&)> Fits) const {
    TOptional<FMythicCarriedStack> Found;
    VisitCarried([&](const FMythicCarriedStack& Stack) {
        if (Fits(Stack)) Found = Stack;
        return !Found.IsSet();
    });
    return Found;
}

const FMythicStandingWord& FMythicParticipant::GetWord(FMythicFactionId Side) const {
    return UMythicRelationsAndLawSettings::Get().GetWord(GetStanding(Side));
}

void FMythicParticipant::Steal(const FMythicEntityId& Site) const {
    MythicProperty::ReportTheft(World, Id, Site);
}

void UMythicWorldActions::Initialize(UMythicLivingWorldSubsystem& InLiving) {
    Living = &InLiving;
    Living->GetSites()->OnLeaving.AddUObject(this, &ThisClass::ForgetSubject);
}

void UMythicWorldActions::VisitProviders(const FMythicEntityId& Subject, TFunctionRef<void(IMythicWorldActionProvider&)> Visit) const {
    const auto Ask = [&Visit](UObject* Owner) {
        if (auto* Provider = Cast<IMythicWorldActionProvider>(Owner)) Visit(*Provider);
    };
    if (const auto* Site = Living->GetSites()->Find(Subject)) {
        auto* Provider = Site->Provider.Get();
        // What a prop is for comes before what its owner can do with it.
        auto* Kind = Site->Settings.IsValid() ? Site->Settings->FindProvider(*Living) : nullptr;
        Ask(Kind);
        if (Provider != Kind) Ask(Provider);
        return;
    }
    if (Living->GetSigns()->Find(Subject)) {
        Ask(Living->GetSigns());
        return;
    }
    if (Subject.GetDomain() == EMythicEntityDomain::LivingWorld) {
        Ask(Living->GetDomesticPopulation());
        Ask(GetWorld()->GetSubsystem<UMythicCognitiveBrainSubsystem>());
        Ask(GetWorld()->GetSubsystem<UMythicJusticeSubsystem>());
        Ask(Living->GetPeople());
        return;
    }
    if (Subject.GetDomain() == EMythicEntityDomain::PlayerCharacter) {
        Ask(GetWorld()->GetSubsystem<UMythicJusticeSubsystem>());
        Ask(Living->GetPeople());
    }
    if (Subject.GetDomain() == EMythicEntityDomain::AuthoredWorld) {
        Ask(GetWorld()->GetSubsystem<UMythicHarvestWorldSubsystem>());
    }
    auto* Body = MythicCurrency::ResolveActorForEntity(GetWorld(), Subject);
    if (!Body) return;
    Ask(Body);
    TInlineComponentArray<UActorComponent*> Parts(Body);
    for (auto* Part : Parts) Ask(Part);
}

TArray<FVector> UMythicWorldActions::FindPlaces(const FMythicEntityId& Subject) const {
    TArray<FVector> Places;
    const auto* Site = Living->GetSites()->Find(Subject);
    if (const auto* Settings = Site ? Site->Settings.Get() : nullptr) {
        Algo::Transform(Settings->Places, Places, [Site](const FVector& Place) { return Site->Pose.TransformPosition(Place); });
    }
    return Places;
}

TOptional<FVector> UMythicWorldActions::FindLocation(const FMythicEntityId& Subject) const {
    if (const auto* Site = Living->GetSites()->Find(Subject)) return Site->Anchor;
    if (const auto* Sign = Living->GetSigns()->Find(Subject)) return Sign->Spot;
    const auto Row = MythicCurrency::ResolveNpc(*GetWorld(), Subject);
    if (const auto* Shape = Row.IsSet() ? Row.GetFragmentDataPtr<FMythicCombatCapsuleFragment>() : nullptr) {
        return Shape->CenterAt(Row.GetFragmentData<FTransformFragment>().GetTransform().GetLocation());
    }
    if (const auto* Resources = GetWorld()->GetSubsystem<UMythicHarvestWorldSubsystem>()) {
        if (const auto Resource = Resources->FindLocation(Subject)) return Resource;
    }
    const auto* Body = MythicCurrency::ResolveActorForEntity(GetWorld(), Subject);
    return Body ? Body->GetActorLocation() : TOptional<FVector>();
}

void UMythicWorldActions::Gather(const FMythicEntityId& User, const FMythicEntityId& Subject,
    TArray<FMythicWorldActionOffer>& Offers) const {
    const auto Participant = User == Subject ? nullptr : FMythicParticipant::Find(*GetWorld(), User);
    if (Participant) Gather(*Participant, Subject, Offers);
}

void UMythicWorldActions::Gather(const FMythicParticipant& User, const FMythicEntityId& Subject,
    TArray<FMythicWorldActionOffer>& Offers) const {
    const int32 First = Offers.Num();
    VisitProviders(Subject, [&](IMythicWorldActionProvider& Provider) { Provider.GatherActions(User, Subject, Offers); });
    CheckPlaces(User, Subject, MakeArrayView(Offers).RightChop(First));
}

void UMythicWorldActions::GatherChoices(const FMythicParticipant& User, const FMythicEntityId& Subject,
    TArray<FMythicWorldActionOffer>& Offers) const {
    const int32 First = Offers.Num();
    VisitProviders(Subject, [&](IMythicWorldActionProvider& Provider) { Provider.GatherChoices(User, Subject, Offers); });
    CheckPlaces(User, Subject, MakeArrayView(Offers).RightChop(First));
}

void UMythicWorldActions::GatherAll(const FMythicParticipant& User, const FMythicEntityId& Subject,
    TArray<FMythicWorldActionOffer>& Offers) const {
    const int32 First = Offers.Num();
    VisitProviders(Subject, [&](IMythicWorldActionProvider& Provider) {
        Provider.GatherActions(User, Subject, Offers);
        Provider.GatherChoices(User, Subject, Offers);
    });
    CheckPlaces(User, Subject, MakeArrayView(Offers).RightChop(First));
}

void UMythicWorldActions::NoteSeen(const FMythicParticipant& By, const FMythicEntityId& Subject) const {
    VisitProviders(Subject, [&](IMythicWorldActionProvider& Provider) { Provider.NoteSeen(By, Subject); });
}

void UMythicWorldActions::CheckPlaces(const FMythicParticipant& User, const FMythicEntityId& Subject,
    TArrayView<FMythicWorldActionOffer> Offers) const {
    for (auto& Offer : Offers) {
        if (Offer.Effect.bTakesPlace && IsFull(Subject, User.GetId(), true)) Offer.Refuse(CONTEXT_ACTION_REASON_IN_USE);
    }
}

bool UMythicWorldActions::Perform(const FMythicEntityId& User, const FMythicEntityId& Subject, FGameplayTag Action, uint32 Revision,
    FGameplayTag& Failure, const FMythicActionChoice& Choice) {
    check(IsInGameThread());
    Failure = CONTEXT_ACTION_REASON_UNAVAILABLE;
    const auto Participant = User == Subject ? nullptr : FMythicParticipant::Find(*GetWorld(), User);
    IMythicWorldActionProvider* Owner = nullptr;
    TOptional<FMythicWorldActionOffer> Chosen;
    if (Participant) {
        VisitProviders(Subject, [&](IMythicWorldActionProvider& Provider) {
            if (Chosen) return;
            TArray<FMythicWorldActionOffer> Offers;
            if (Choice.IsValid()) Provider.GatherChoices(*Participant, Subject, Offers);
            else Provider.GatherActions(*Participant, Subject, Offers);
            const auto* Offer = Offers.FindByPredicate([&](const auto& Row) {
                return Row.Definition->ActionTag == Action && Row.Choice == Choice;
            });
            if (!Offer) return;
            Chosen.Emplace(*Offer);
            Owner = &Provider;
        });
    }
    const auto Place = FindLocation(Subject);
    const auto Standing = Participant ? Participant->GetLocation() : FVector::ZeroVector;
    bool bDone = false;
    if (Chosen && Place) {
        const auto& Definition = *Chosen->Definition;
        const bool bTooFar = Definition.RangePolicy == EMythicContextActionRangePolicy::DefinitionRange
            && FVector::DistSquared(Standing, *Place) > FMath::Square(Definition.MaximumRangeCentimeters);
        Failure = Chosen->Revision != Revision ? CONTEXT_ACTION_REASON_STALE.GetTag()
            : bTooFar ? CONTEXT_ACTION_REASON_OUT_OF_RANGE.GetTag()
            : Chosen->Effect.bTakesPlace && IsFull(Subject, User, true) ? CONTEXT_ACTION_REASON_IN_USE.GetTag()
            : Chosen->Refusal;
        bDone = !Failure.IsValid() && Owner->Perform(*Participant, Subject, *Chosen, Failure);
        if (bDone && Definition.Noise.IsValid()) Living->GetSigns()->MakeNoise(User, Definition.Noise, Standing);
    }
    const bool bStays = bDone && (Chosen->Effect.bTakesPlace || Chosen->Effect.Rounds > 1 || Chosen->Effect.Waits > 0.f);
    if (bStays) Occupy(User, Subject, Chosen->Definition->MaximumRangeCentimeters);
    else if (const auto* Mine = SubjectByUser.Find(User); Mine && *Mine == Subject) Release(User);
    return bDone;
}

bool UMythicWorldActions::HasLeft(const FMythicEntityId& Subject, const FClaim& Claim) const {
    const auto User = FMythicParticipant::Find(*GetWorld(), Claim.User);
    if (!User) return true;
    const auto Place = Claim.Reach > 0.f ? FindLocation(Subject) : TOptional<FVector>();
    return Place && FVector::DistSquared(User->GetLocation(), *Place) > FMath::Square(Claim.Reach);
}

bool UMythicWorldActions::IsFull(const FMythicEntityId& Subject, const FMythicEntityId& User, bool bOnlyInUse) const {
    const auto* Held = Claims.Find(Subject);
    if (!Held) return false;
    int32 Taken = 0;
    for (const auto& Claim : *Held) {
        if (Claim.User != User && !Claim.bForMany && (Claim.Reach > 0.f || !bOnlyInUse) && !HasLeft(Subject, Claim)) ++Taken;
    }
    // With no authored places, one user at a time sets out for it, and any number can use it once there.
    const int32 Places = FindPlaces(Subject).Num();
    return Places ? Taken >= Places : Taken > 0 && !bOnlyInUse;
}

UMythicWorldActions::FClaim& UMythicWorldActions::AddClaim(const FMythicEntityId& User, const FMythicEntityId& Subject) {
    auto& Held = Claims.FindOrAdd(Subject);
    for (int32 I = Held.Num() - 1; I >= 0; --I) {
        if (Held[I].User == User || !HasLeft(Subject, Held[I])) continue;
        SubjectByUser.Remove(Held[I].User);
        Held.RemoveAt(I);
    }
    if (auto* Mine = Held.FindByPredicate([&User](const FClaim& Claim) { return Claim.User == User; })) return *Mine;
    int32 Place = 0;
    while (Held.ContainsByPredicate([Place](const FClaim& Claim) { return Claim.Place == Place; })) ++Place;
    SubjectByUser.Add(User, Subject);
    return Held.Add_GetRef({User, Place});
}

bool UMythicWorldActions::Claim(const FMythicEntityId& User, const FMythicEntityId& Subject, bool bForMany) {
    if (const auto* Mine = SubjectByUser.Find(User); Mine && *Mine == Subject) return true;
    if (!bForMany && IsFull(Subject, User, false)) return false;
    Release(User);
    AddClaim(User, Subject).bForMany = bForMany;
    return true;
}

void UMythicWorldActions::Occupy(const FMythicEntityId& User, const FMythicEntityId& Subject, float Reach) {
    const auto* Mine = SubjectByUser.Find(User);
    if (!Mine || *Mine != Subject) Release(User);
    AddClaim(User, Subject).Reach = Reach;
}

TOptional<FVector> UMythicWorldActions::FindClaimedPlace(const FMythicEntityId& User) const {
    const auto* Subject = SubjectByUser.Find(User);
    if (!Subject) return {};
    const auto Places = FindPlaces(*Subject);
    const auto* Claim = Claims.FindChecked(*Subject).FindByPredicate([&User](const FClaim& Row) { return Row.User == User; });
    return Places.IsValidIndex(Claim->Place) ? Places[Claim->Place] : FindLocation(*Subject);
}

bool UMythicWorldActions::IsUsing(const FMythicEntityId& User, const FMythicEntityId& Subject) const {
    const auto* Held = Claims.Find(Subject);
    return Held && Held->ContainsByPredicate([&](const FClaim& Claim) {
        return Claim.User == User && Claim.Reach > 0.f && !HasLeft(Subject, Claim);
    });
}

void UMythicWorldActions::Release(const FMythicEntityId& User) {
    FMythicEntityId Subject;
    if (!SubjectByUser.RemoveAndCopyValue(User, Subject)) return;
    auto& Held = Claims.FindChecked(Subject);
    Held.RemoveAll([&User](const FClaim& Claim) { return Claim.User == User; });
    if (Held.IsEmpty()) Claims.Remove(Subject);
}

void UMythicWorldActions::ForgetSubject(const FMythicEntityId& Subject) {
    FClaims Held;
    if (!Claims.RemoveAndCopyValue(Subject, Held)) return;
    for (const auto& Claim : Held) SubjectByUser.Remove(Claim.User);
}
