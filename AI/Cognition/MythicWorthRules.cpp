#include "AI/Cognition/MythicWorthRules.h"

#include "AI/Cognition/CognitiveBrainSubsystem.h"
#include "AI/Cognition/MythicErrandPlan.h"
#include "AI/Party/PartySubsystem.h"
#include "Engine/World.h"
#include "Interaction/WorldActions/MythicParticipant.h"
#include "Interaction/WorldActions/MythicWorldActionProvider.h"
#include "Itemization/Inventory/Fragments/Passive/DurabilityFragment.h"
#include "Itemization/Inventory/ItemDefinition.h"
#include "Itemization/Inventory/MythicCurrency.h"
#include "Itemization/Inventory/MythicItemBenefit.h"
#include "Itemization/Inventory/MythicResidentPack.h"
#include "Mass/Fragments/MythicMassFragments.h"
#include "Mass/MythicNpcAgent.h"
#include "Mass/MythicNpcTemplates.h"
#include "MassEntityView.h"
#include "Settings/MythicDecisionSettings.h"
#include "Settings/MythicValuesSettings.h"
#include "Settings/MythicWorldSimulationSettings.h"
#include "World/Clock/MythicClockSubsystem.h"
#include "World/Entity/MythicCurrencyResolver.h"
#include "World/LivingWorld/Encounters/MythicEncounterAssessment.h"
#include "World/LivingWorld/Factions/FactionDatabase.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#include "World/LivingWorld/Persistence/PersistentNPCRegistry.h"
#include "World/LivingWorld/Relations/MythicRegard.h"
#include "World/LivingWorld/Social/MythicNpcMinds.h"

namespace {
float ReadStrength(UMythicLivingWorldSubsystem& Living, const FMythicEntityId& Id, bool bWithWeapon) {
    const auto& World = *Living.GetWorld();
    const auto& Tuning = MythicEncounter::GetTuning();
    const float Exponent = Tuning.Utility.CapabilityExponent;
    const auto View = MythicCurrency::ResolveNpc(World, Id);
    if (const auto* Fight = View.IsSet() ? View.GetFragmentDataPtr<FMythicNpcFightFragment>() : nullptr) {
        const auto& Body = View.GetFragmentData<FMythicConditionFragment>().Values;
        FMythicEncounterVitals Vitals;
        Vitals.HealthFraction = Body.IsSet() && Body.MaxHealth > 0.f ? Body.Health.Value / Body.MaxHealth : 1.f;
        Vitals.EffectivePressure = bWithWeapon && Fight->StartingPressure <= 0.f
            ? MythicNpcSpawner::EstimatePressure(Living, View.GetFragmentData<FMythicIdentityFragment>()) : Fight->StartingPressure;
        return MythicEncounter::MakeCondition(Vitals, Exponent, Tuning).Strength;
    }
    const auto* Body = MythicCurrency::ResolveActorForEntity(&World, Id);
    return Body ? MythicEncounter::ReadCondition(*Body, &Living, Exponent, Tuning).Strength : 0.f;
}
}

FMythicWorthRules::FMythicWorthRules(UMythicLivingWorldSubsystem& InLiving, const FMythicEntityId& InId)
    : Living(InLiving), Tuning(UMythicDecisionSettings::Get().Errands), Id(InId) {}

TOptional<FMythicWorthRules> FMythicWorthRules::Read(UMythicLivingWorldSubsystem& Living, const FMythicEntityId& Id) {
    const auto& World = *Living.GetWorld();
    const auto View = MythicCurrency::ResolveNpc(World, Id);
    const auto* Mind = View.IsSet() ? View.GetFragmentDataPtr<FMythicPersonalityFragment>() : nullptr;
    FMythicWorthRules Rules(Living, Id);
    float Thirst = 0.f;
    if (!Mind || !Living.ReadNpcNeeds(View, Id, UMythicClockSubsystem::Now(World), Rules.Hunger, Thirst)) return {};
    Rules.Faction = View.GetFragmentData<FMythicIdentityFragment>().GetAllegiance();
    Rules.Greed = Mind->VentWeights[static_cast<int32>(EMythicVentChannel::Exploit)];
    Rules.Kindness = Mind->VentWeights[static_cast<int32>(EMythicVentChannel::Tend)];
    Rules.Courage = 1.f - Mind->VentWeights[static_cast<int32>(EMythicVentChannel::Flee)];
    Rules.Temper = Mind->VentWeights[static_cast<int32>(EMythicVentChannel::Fight)];
    Rules.Humility = Mind->VentWeights[static_cast<int32>(EMythicVentChannel::Submit)];
    Rules.Company = Mind->VentWeights[static_cast<int32>(EMythicVentChannel::Rally)];
    Rules.MissingNourishment = Rules.Hunger * UMythicValuesSettings::Get().NourishmentCapacity;
    const auto& Body = View.GetFragmentData<FMythicConditionFragment>().Values;
    if (Body.IsSet() && Body.MaxHealth > 0.f) {
        Rules.MaxHealth = Body.MaxHealth;
        Rules.MissingHealth = FMath::Max(0.f, Body.MaxHealth - Body.Health.Value);
        Rules.Injury = Rules.MissingHealth / Body.MaxHealth;
    }
    const auto* Agent = View.GetFragmentDataPtr<FMythicNpcAgentFragment>();
    const auto* Fight = View.GetFragmentDataPtr<FMythicNpcFightFragment>();
    Rules.bThreatened = Agent && Fight && (Agent->bEngaged || Agent->bEscaping || Agent->bUrgent);
    if (Rules.bThreatened) {
        const auto& Threat = Fight->Opponent.IsValid() ? Fight->Opponent : Fight->Threat.IsValid() ? Fight->Threat : Fight->Focus;
        Rules.Danger = Threat.IsValid() ? Rules.FindRisk(Threat, false) : 1.f;
    }
    const auto* Role = Living.GetRoleCatalog().Find(View.GetFragmentData<FMythicIdentityFragment>().GetRoleTag());
    Rules.bLabors = Role && !Role->CanFight();
    Rules.ReadShortage(View);
    return Rules;
}

float FMythicWorthRules::FindNeed(const UMythicLivingWorldSubsystem& Living, const FMassEntityView& View, const FMythicEntityId& Id, double Now) {
    float Hunger = 0.f, Thirst = 0.f;
    if (!Living.ReadNpcNeeds(View, Id, Now, Hunger, Thirst)) return 0.f;
    const auto& Body = View.GetFragmentData<FMythicConditionFragment>().Values;
    const float Injury = Body.IsSet() && Body.MaxHealth > 0.f ? 1.f - Body.Health.Value / Body.MaxHealth : 0.f;
    return FMath::Max(Hunger, Injury);
}

FString FMythicWorthRules::Describe() const {
    auto Text = FString::Printf(TEXT("hunger %.2f, injury %.2f, danger %.2f, greed %.2f, kindness %.2f, courage %.2f, temper %.2f, humility %.2f, supplies the settlement: %s"),
        Hunger, Injury, Danger, Greed, Kindness, Courage, Temper, Humility, bSupplies ? TEXT("yes") : bStarves ? TEXT("with food") : TEXT("no"));
    for (int32 I = 0; I < ResourceTypeCount; ++I) {
        if (Shortage[I] > 0.f) Text.Appendf(TEXT(", short of %s %.2f"), *StaticEnum<EMythicResourceType>()->GetNameStringByIndex(I), Shortage[I]);
    }
    return Text;
}

void FMythicWorthRules::ReadShortage(const FMassEntityView& View) {
    const UMythicFactionDatabase::FReadScope Sides(*Living.GetFactionDatabase());
    const auto* Side = Sides.Find(Faction);
    if (!Side || !Side->bHasEconomy) return;
    for (int32 I = 0; I < ResourceTypeCount; ++I) {
        Shortage[I] = FMath::Clamp(1.f - Side->Reserves.GetResource(static_cast<EMythicResourceType>(I)) / Tuning.ReserveTarget, 0.f, 1.f);
    }
    const auto* Schedule = View.GetFragmentDataPtr<FMythicScheduleFragment>();
    bSupplies = bLabors && Schedule && Schedule->Phase == EMythicSchedulePhase::Work && Living.GetPersistentNPCRegistry()->FindResident(Id);
    bStarves = Side->bFamineActive && Hunger >= Tuning.MealHunger;
}

bool FMythicWorthRules::Shares(const FMythicOwner& Owner) const {
    return MythicProperty::IsShared(Living, Owner, Id, Faction);
}

float FMythicWorthRules::FindRisk(const FMythicEntityId& Other, bool bWithWeapon) const {
    return FindRisk(Living, Id, Other, bWithWeapon);
}

float FMythicWorthRules::FindRisk(UMythicLivingWorldSubsystem& Living, const FMythicEntityId& Who, const FMythicEntityId& Other, bool bWithWeapon) {
    const float Ours = ReadStrength(Living, Who, bWithWeapon);
    const float Theirs = ReadStrength(Living, Other, false);
    return Theirs > 0.f ? Theirs / (Ours + Theirs) : 0.f;
}

float FMythicWorthRules::WeighFill(float Need, float Missing, float Gives) const {
    if (Missing <= 0.f || Gives <= 0.f) return 0.f;
    // The first bite matters most, and what the body cannot take in is wasted.
    const float Share = FMath::Min(1.f, Gives / Missing);
    return Need * FMath::Lerp(Tuning.SnackShare, 1.f, Share) * FMath::Min(1.f, Missing / Gives);
}

float FMythicWorthRules::WeighUse(const FMythicItemBenefit& Use) const {
    return FMath::Max(bThreatened ? 0.f : WeighFill(Hunger, MissingNourishment, Use.Nourishment), WeighFill(Injury, MissingHealth, Use.Health));
}

float FMythicWorthRules::WeighLoss(const FMythicActionEffect& Effect, TConstArrayView<FMythicNeededGoods> Needs,
    TConstArrayView<FMythicCarriedStack> Carried) const {
    float Loss = WeighCoins(Effect.Pays, Greed);
    // Somebody who is well now will be hungry or hurt another day, so their last meal still counts.
    const float Hungry = FMath::Max(Hunger, Tuning.MealHunger);
    const float Hurt = FMath::Max(Injury, Tuning.MealHunger);
    const float Meal = UMythicValuesSettings::Get().NourishmentCapacity;
    for (const auto& Need : Needs) {
        if (Need.bStays) continue;
        FMythicItemBenefit Use;
        int32 Left = -Need.Count;
        for (const auto& Stack : Carried) {
            if (!Need.Fits(Stack)) continue;
            Left += Stack.Quantity;
            Use = FMythicItemBenefit::Read(Stack.Definition);
        }
        Left = FMath::Max(0, Left);
        if (Left * Use.Nourishment < Meal) Loss = FMath::Max(Loss, WeighFill(Hungry, Hungry * Meal, Use.Nourishment));
        if (Left * Use.Health < MaxHealth) Loss = FMath::Max(Loss, WeighFill(Hurt, Hurt * MaxHealth, Use.Health));
    }
    return Loss;
}

float FMythicWorthRules::WeighCoins(int32 Coins, float Weight) const {
    return Coins > 0 ? Weight * Coins / (Coins + Tuning.TemptingCoins) : 0.f;
}

const FMythicWant* FMythicWorthRules::FindWant(const UItemDefinition& Goods) const {
    const auto* Minds = Living.GetWorld()->GetSubsystem<UMythicCognitiveBrainSubsystem>();
    const auto Wants = Minds ? Minds->FindWants(Id) : TConstArrayView<FMythicWant>();
    if (Wants.IsEmpty()) return nullptr;
    const auto Sample = FMythicCarriedStack::Of(Goods);
    return Wants.FindByPredicate([&Sample](const FMythicWant& Want) { return Want.Goods.Fits(Sample); });
}

const FMythicWorthRules::FGoodsWorth& FMythicWorthRules::Judge(const UItemDefinition& Goods) const {
    if (const auto* Known = Judged.Find(&Goods)) return *Known;
    auto& Worth = Judged.Add(&Goods);
    Worth.Use = WeighUse(FMythicItemBenefit::Read(&Goods));
    // A weapon matters all the more in the middle of a fight.
    Worth.Wear = WeighCoins(FMythicResidentPack::FindWornGain(Living, Id, Goods), Tuning.WearWeight) * (1.f + Tuning.DangerWeight * Danger);
    if (const auto* Want = FindWant(Goods)) Worth.Want = Want->Worth;
    const auto Reserve = GetDefault<UMythicWorldSimulationSettings>()->FindReserve(Goods);
    const float Need = Reserve ? Shortage[static_cast<int32>(*Reserve)] : 0.f;
    if (Need <= 0.f) return Worth;
    if (bSupplies) Worth.Supply = UMythicDecisionSettings::Get().Utility.WorkScheduled + Tuning.ShortageWeight * Need;
    if (bStarves && *Reserve == EMythicResourceType::Food) Worth.Supply = FMath::Max(Worth.Supply, Hunger * Need);
    return Worth;
}

float FMythicWorthRules::Weigh(const UItemDefinition& Goods, int32 Count, const FSource& Source) const {
    const auto& Known = Judge(Goods);
    float Worth = Source.bLater ? 0.f : FMath::Max(Known.Use, Known.Want);
    if (!Source.bOurs) {
        // Nobody shops in the middle of a fight.
        const float Coins = bThreatened ? 0.f : WeighCoins(MythicCurrency::FindWorth(Goods, Count), Greed);
        Worth = FMath::Max3(Worth, Coins, Source.bLater ? 0.f : Known.Wear);
    }
    return Source.bStored || bThreatened ? Worth : FMath::Max(Worth, Known.Supply);
}

bool FMythicWorthRules::IsForUse(const UItemDefinition& Goods, const FSource& Source) const {
    const float Use = Judge(Goods).Use;
    return Use > 0.f && Use >= Weigh(Goods, 1, Source);
}

int32 FMythicWorthRules::CountWanted(const UItemDefinition& Goods, int32 Available, const FSource& Source) const {
    if (const auto* Want = FindWant(Goods)) return FMath::Min(Available, Want->Goods.Count);
    if (!IsForUse(Goods, Source)) return Weigh(Goods, Available, Source) <= 0.f ? 0 : Source.bForSale ? 1 : Available;
    const auto Use = FMythicItemBenefit::Read(&Goods);
    const float Meals = Use.Nourishment > 0.f ? MissingNourishment / Use.Nourishment : 0.f;
    const float Cures = Use.Health > 0.f ? MissingHealth / Use.Health : 0.f;
    return FMath::Clamp(FMath::CeilToInt32(FMath::Max(Meals, Cures)), 1, Available);
}

TArray<FMythicSpareGoods> FMythicWorthRules::FindSpare(TConstArrayView<FMythicCarriedStack> Carried, TArray<FMythicWant> Wants) const {
    TArray<FMythicSpareGoods> Spare;
    const auto& Economy = *GetDefault<UMythicWorldSimulationSettings>();
    float Food = UMythicValuesSettings::Get().NourishmentCapacity;
    float Cures = MaxHealth;
    for (int32 I = 0; I < Carried.Num(); ++I) {
        const auto& Stack = Carried[I];
        const auto Reserve = Stack.bWorn || UItemDefinition::GetFragment<UDurabilityFragment>(Stack.Definition)
            ? TOptional<EMythicResourceType>() : Economy.FindReserve(*Stack.Definition);
        const float Need = Reserve ? Shortage[static_cast<int32>(*Reserve)] * Tuning.ShortageWeight : 0.f;
        if (Need <= WeighCoins(Stack.Definition->Value, Greed)) continue;
        const auto Use = FMythicItemBenefit::Read(Stack.Definition);
        int32 Kept = 0;
        const auto Keep = [&Kept](float& Left, float Gives) {
            if (Left <= 0.f || Gives <= 0.f) return;
            Kept = FMath::Max(Kept, FMath::CeilToInt32(Left / Gives));
        };
        Keep(Food, Use.Nourishment);
        Keep(Cures, Use.Health);
        Kept = FMath::Min(Kept, Stack.Quantity);
        Food -= Kept * Use.Nourishment;
        Cures -= Kept * Use.Health;
        for (auto& Want : Wants) {
            if (Want.Worth <= Need || Want.Goods.Count <= 0 || !Want.Goods.Fits(Stack)) continue;
            const int32 Part = FMath::Min(Want.Goods.Count, Stack.Quantity);
            Want.Goods.Count -= Part;
            Kept = FMath::Max(Kept, Part);
        }
        if (Kept < Stack.Quantity) Spare.Add({I, Stack.Quantity - Kept, *Reserve});
    }
    return Spare;
}

float FMythicWorthRules::WeighHelp(const FMythicEntityId& Other) const {
    const auto& World = *Living.GetWorld();
    const auto* Body = MythicCurrency::ResolveActorForEntity(&World, Other);
    const auto* Party = World.GetSubsystem<UMythicPartySubsystem>();
    if (Party && Other == Party->FindLeader(Id)) return Tuning.HelpWeight;
    const auto Side = Body ? MythicCurrency::ResolveActorFaction(Body, Living.GetFactionDatabase()) : MythicCurrency::ResolveNpcFaction(World, Other);
    // A tie counts, and so does belonging to the same side.
    const float Care = Side.IsValid() && Side == Faction ? 1.f : FMath::Clamp(ReadRegard(Other), 0.f, 1.f);
    return Care * Kindness * Tuning.HelpWeight;
}

float FMythicWorthRules::ReadRegard(const FMythicEntityId& Other) const {
    if (Regarded.Key != Other) Regarded = {Other, MythicRegard::InTruth(*Living.GetWorld(), Id, Other).Score};
    return Regarded.Value;
}

float FMythicWorthRules::WeighManners(const FMythicActionEffect& Effect, EMythicSchedulePhase Phase) const {
    const float Hurts = FMath::Max(Effect.Frightens, -Effect.Pleases);
    if (Hurts > 0.f) {
        const float Dislike = FMath::Max(0.f, -ReadRegard(Effect.Toward));
        // Cowards only pick on people who are weaker than they are.
        return Dislike > 0.f ? Tuning.GrudgeWeight * Temper * Hurts * Dislike * (1.f - FindRisk(Effect.Toward, false) * (1.f - Courage)) : 0.f;
    }
    float Worth = 0.f;
    if (Effect.Comforts > 0.f) Worth = Effect.Comforts * WeighHelp(Effect.Toward);
    if (Effect.Pleases > 0.f && Phase == EMythicSchedulePhase::Social) {
        Worth = FMath::Max(Worth, Tuning.ChatWeight * Kindness * Effect.Pleases * FMath::Max(0.f, ReadRegard(Effect.Toward)));
    }
    return Worth;
}

float FMythicWorthRules::WeighLesson(const FMythicBelief& Lesson) const {
    const auto& Minds = *Living.GetMinds();
    const float News = Minds.Knows(Id, Lesson) ? 0.f : Tuning.CuriosityWeight;
    const double Now = UMythicClockSubsystem::Now(*Living.GetWorld());
    const float Loss = Minds.FindLoss(Id, Lesson.Subject, Now);
    if (Loss <= 0.f) return News;
    const float Grief = Minds.ReadFeelings(Id, Now)[EMythicPressureChannel::Grief];
    return FMath::Max(News, Tuning.MourningWeight * Loss * FMath::Min(1.f, Grief / UMythicDecisionSettings::Get().Pressure.LossGrief));
}

float FMythicWorthRules::Weigh(const FMythicActionEffect& Effect, EMythicSchedulePhase Phase) const {
    const FSource Source{Shares(Effect.Wrongs), Effect.bStored, Effect.bLater};
    float Worth = Effect.Helps.IsValid() ? WeighHelp(Effect.Helps) : 0.f;
    for (const auto& Goods : Effect.Goods) Worth = FMath::Max(Worth, Goods.Odds * Weigh(*Goods.Definition, Goods.Count, Source));
    // People want others around them the more, the worse it gets and the less they dare.
    if (Effect.bCalls) Worth = FMath::Max(Worth, Danger * FMath::Max(Company, 1.f - Courage));
    if (Effect.Mercy) {
        // Somebody unhurt gives up only when it is hopeless.
        const float Despair = Danger * FMath::Lerp(Tuning.UnhurtShare, 1.f, Injury);
        Worth = FMath::Max(Worth, Tuning.YieldWeight * Despair * Humility * *Effect.Mercy);
    }
    if (bThreatened) return Worth;
    Worth = FMath::Max(Worth, Tuning.DutyWeight * Effect.Tells);
    if (Effect.bSpares) Worth = FMath::Max(Worth, Kindness * Tuning.HelpWeight);
    if (Effect.Toward.IsValid()) Worth = FMath::Max(Worth, WeighManners(Effect, Phase));
    Worth = FMath::Max(Worth, WeighFill(Hunger, MissingNourishment, Effect.Feeds));
    if (Effect.Buries.IsValid() && Effect.Buries == Faction) Worth = FMath::Max(Worth, Kindness * Tuning.HelpWeight);
    if (Effect.bUpholds) Worth = FMath::Max(Worth, Tuning.DutyWeight);
    // Guards have to know what goes on. Others go only as far as they dare.
    Worth = FMath::Max(Worth, Effect.Urgency * (bLabors ? Tuning.CuriosityWeight * Courage : Tuning.DutyWeight));
    Worth = FMath::Max3(Worth, WeighCoins(Effect.Mends, Tuning.WearWeight), WeighCoins(Effect.Settles, Tuning.DebtWeight));
    if (Phase == EMythicSchedulePhase::Social) {
        if (Effect.bTellsNews) Worth = FMath::Max(Worth, Kindness * Tuning.ChatWeight);
        Worth = FMath::Max(Worth, WeighLesson(Effect.Lesson));
    }
    if (Effect.bTakesPlace && bLabors && Phase == EMythicSchedulePhase::Work) {
        Worth = FMath::Max(Worth, UMythicDecisionSettings::Get().Utility.WorkScheduled + Tuning.WorkplaceAppeal);
    }
    return Worth;
}

float FMythicWorthRules::WeighWrong(const FMythicActionEffect& Effect) const {
    return Effect.Wrongs.IsOwned() && !Shares(Effect.Wrongs) ? Tuning.TheftAversion * (1.f - Greed) : 0.f;
}
