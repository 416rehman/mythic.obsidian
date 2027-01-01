#include "Settings/MythicPopulationSettings.h"

#include "Mass/MythicPopulationAdmission.h"
#include "MassEntityConfigAsset.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Replication/MythicMassViewers.h"
#include "Settings/MythicClockSettings.h"
#if WITH_EDITOR
#include "Engine/DataTable.h"
#include "Misc/DataValidation.h"
#include "World/LivingWorld/NPCGeneration/MythicSpawnCatalog.h"
#endif

int32 FMythicTerritoryPatrolConfig::Garrison(float Strength, float Influence, EMythicBiome Biome, bool bContested) const {
    const float* Scale = GarrisonByBiome.Find(Biome);
    const double Readiness = FMath::Clamp(Strength, 0.f, 1.f) * FMath::Clamp(Influence, 0.f, 1.f);
    const double Border = bContested ? FMath::Max(1.f, ContestedBorderSoldierMultiplier) : 1.;
    const double Demand = SoldiersPerControlledCell * Readiness * (Scale ? *Scale : 1.f) * Border;
    return FMath::CeilToInt32(FMath::Clamp(Demand, 0., double(MAX_int32)));
}

void UMythicPopulationSettings::GetStartupAssetPaths(TArray<FSoftObjectPath> &OutPaths) const {
    auto AddIfSet = [&OutPaths](const FSoftObjectPath &Path) {
        if (Path.IsValid()) OutPaths.Add(Path);
    };
    AddIfSet(Agents.Template.ToSoftObjectPath());
    AddIfSet(StockAction.ToSoftObjectPath());
    AddIfSet(FeedAction.ToSoftObjectPath());
    AddIfSet(BreedAction.ToSoftObjectPath());
    AddIfSet(CollectAction.ToSoftObjectPath());
    AddIfSet(PackUpAction.ToSoftObjectPath());
    for (const auto& Pair : NpcTemplates) AddIfSet(Pair.Value.ToSoftObjectPath());
}

#if WITH_EDITOR
#define LOCTEXT_NAMESPACE "MythicPopulationSettings"

EDataValidationResult UMythicPopulationSettings::IsDataValid(FDataValidationContext &Context) const {
    EDataValidationResult Result = Super::IsDataValid(Context);
    const auto Catalog = MythicNpcSpawner::LoadKinds(MythicNpcSpawner::EAudit::LoadAssets);
    Context.AddMessage(EMessageSeverity::Info, FText::FromString(Catalog.Report()));
    for (const auto &Error : Catalog.Errors) Context.AddError(FText::FromString(Error));
    if (!Catalog.Errors.IsEmpty()) Result = EDataValidationResult::Invalid;
    if (!Agents.IsValid()) {
        Context.AddError(LOCTEXT("AgentLimits", "Set the NPC agent template, projection and route budgets, walk radius and retry delay."));
        Result = EDataValidationResult::Invalid;
    }
    if (!Inspection.IsValid()) {
        Context.AddError(LOCTEXT("Inspection", "Choose positive NPC detail and browsing counts and at least one marker page size from 1 to 255."));
        Result = EDataValidationResult::Invalid;
    }
    if (!FMath::IsFinite(PenRadius) || PenRadius <= 0.f || PenRadius >= MaxDistance || PenCapacity <= 0
        || !FMath::IsFinite(PenGroundTolerance) || PenGroundTolerance <= 0.f || GateHeight == 0
        || PenSupports.IsEmpty() || PenSupports.ContainsByPredicate([](const FVector2D& Point) { return Point.ContainsNaN(); })
        || PenIdentity.IsNull() || StockAction.IsNull() || FeedAction.IsNull() || BreedAction.IsNull() || CollectAction.IsNull()) {
        Context.AddError(LOCTEXT("Pen", "Set gate identity and height, a footprint with ground samples and tolerance, capacity and the four husbandry actions."));
        Result = EDataValidationResult::Invalid;
    }
    if (PackUpAction.IsNull()) {
        Context.AddError(LOCTEXT("PackUp", "Set Pack Up Action. Without it, players cannot take back what they put down."));
        Result = EDataValidationResult::Invalid;
    }
    if (!HasValidAdmission()) {
        Context.AddError(LOCTEXT("AdmissionLimits", "Check Population work per player, capacity and Clock budgets for simulation and combat."));
        Result = EDataValidationResult::Invalid;
    }
    return Result == EDataValidationResult::Invalid ? Result : EDataValidationResult::Valid;
}

#undef LOCTEXT_NAMESPACE
#endif

FMythicArmWeights FMythicNpcPresentationTuning::ArmClearanceFor(FName Frame, float BodyMassIndex) const {
    const auto* Curves = ArmClearance.Find(Frame);
    if (!Curves) return {};
    const auto Weight = [BodyMassIndex](const FRuntimeFloatCurve& Curve) {
        return FMath::Clamp(Curve.GetRichCurveConst()->Eval(BodyMassIndex, 0.f), 0.f, 1.f);
    };
    return {Weight(Curves->Standing), Weight(Curves->Moving)};
}

bool FMythicNpcPresentationTuning::HasValidArmClearance() const {
    for (const auto& [Frame, Curves] : ArmClearance) {
        if (Frame.IsNone() || !Curves.IsValid()) return false;
    }
    return true;
}

namespace {
bool HasShares(const FRuntimeFloatCurve& Curve, float Limit = MAX_flt) {
    const auto& Keys = Curve.EditorCurveData.GetConstRefOfKeys();
    return !Curve.ExternalCurve && !Keys.IsEmpty() && !Keys.ContainsByPredicate([Limit](const FRichCurveKey& Key) {
        return !FMath::IsFinite(Key.Time) || Key.Time <= 0.f || !(Key.Value >= 0.f && Key.Value <= Limit);
    });
}
}

bool FMythicArmClearance::IsValid() const {
    return HasShares(Standing, 1.f) && HasShares(Moving, 1.f);
}

// A bell curve puts most people near the middle. The limit keeps out caricatures.
float FMythicBodyTuning::Draw(FRandomStream& Random, float Spread) const {
    float Deviate = 0.f;
    do {
        Deviate = FMath::Sqrt(-2.f * FMath::Loge(1.f - Random.FRand())) * FMath::Cos(UE_TWO_PI * Random.FRand());
    } while (FMath::Abs(Deviate) > SpreadLimit);
    return Spread * Deviate;
}

FMythicBodyShape FMythicBodyTuning::Sample(uint32 Person) const {
    FRandomStream Random(HashCombineFast(Person, 5));
    FMythicBodyShape Body;
    Body.BodyMassIndex = Random.FRand() < UnusualShare ? Random.FRandRange(WeightRange.X, WeightRange.Y)
        : FMath::Clamp(TypicalWeight * FMath::Exp(Draw(Random, WeightSpread)), WeightRange.X, WeightRange.Y);
    Body.Muscle = FMath::Clamp(TypicalMuscle + Draw(Random, MuscleSpread), MuscleRange.X, MuscleRange.Y);
    const auto DrawSlider = [&](float& Slider, float Spread) { Slider = FMath::Clamp(Draw(Random, Spread), -1.f, 1.f); };
    for (float* Slider : {&Body.Belly, &Body.Hips}) DrawSlider(*Slider, FigureSpread);
    for (const auto Slider : MythicBodyShape::FigureSliders) DrawSlider(Body.*Slider, FigureSpread);
    for (const auto Slider : MythicBodyShape::FaceSliders) DrawSlider(Body.*Slider, FaceSpread);
    for (float* Slider : {&Body.SkinTone, &Body.HairTone, &Body.EyeTone}) DrawSlider(*Slider, ToneSpread);
    const auto Stature = SampleStature(Person);
    Body.Legs = Stature.Legs;
    Body.HeadSize = Stature.HeadSize;
    return Body;
}

FMythicStature FMythicBodyTuning::SampleStature(uint32 Person) const {
    FRandomStream Random(HashCombineFast(Person, 6));
    const float Extra = Draw(Random, HeightSpread);
    FMythicStature Stature;
    Stature.Legs = FMath::Clamp(LegsByHeight * Extra + Draw(Random, LegSpread), -1.f, 1.f);
    Stature.Scale = (1.f + Extra) / (1.f - LegReach * Stature.Legs);
    const float Head = (1.f + HeadByHeight * Extra) / Stature.Scale;
    Stature.HeadSize = FMath::Clamp((Head - 1.f) / HeadReach + Draw(Random, HeadSpread), -1.f, 1.f);
    return Stature;
}

void FMythicBaseCloth::Apply(UMaterialInstanceDynamic& Material, FName PartId, FName MaterialSlot) const {
    if (MaterialSlot == Slot && Parts.Contains(PartId)) Material.SetVectorParameterValue(Parameter, Dye);
}

float FMythicBodyTuning::Brightness(const FMythicBodyShape& Body, FName Parameter) const {
    if (Parameter == SkinTone.Parameter) return 1.f + SkinTone.Reach * Body.SkinTone;
    if (Parameter == HairTone.Parameter) return 1.f + HairTone.Reach * Body.HairTone;
    if (Parameter == EyeTone.Parameter) return 1.f + EyeTone.Reach * Body.EyeTone;
    return 1.f;
}

float FMythicBodyTuning::ShareAt(const FRuntimeFloatCurve& Curve, float BodyMassIndex) const {
    return Curve.GetRichCurveConst()->Eval(BodyMassIndex, 0.f);
}

float FMythicBodyTuning::ArmWeight(const FMythicBodyShape& Body) const {
    return Body.BodyMassIndex + MuscleArmWeight * FMath::Max(Body.Muscle, 0.f);
}

bool FMythicBodyMaterialParameters::IsValid() const {
    return !Shapes.IsNone() && !Layout.IsNone() && !Values.Contains(FName())
        && Values.Num() * sizeof(FLinearColor) == sizeof(MythicBodyShape::FMaterialValues);
}

bool FMythicBodyTuning::IsValid() const {
    const auto IsShare = [](float Value) { return Value >= 0.f && Value <= 1.f; };
    const auto IsTone = [&](const FMythicToneTuning& Tone) { return !Tone.Parameter.IsNone() && IsShare(Tone.Reach); };
    return Material.IsValid() && WeightRange.X > 0.f && FMath::IsFinite(WeightRange.Y) && TypicalWeight >= WeightRange.X && TypicalWeight <= WeightRange.Y
        && WeightSpread >= 0.f && FMath::IsFinite(WeightSpread) && UnusualShare >= 0.f && UnusualShare <= 1.f
        && MuscleRange.X >= -1.f && MuscleRange.Y <= 1.f && TypicalMuscle >= MuscleRange.X && TypicalMuscle <= MuscleRange.Y
        && MuscleSpread >= 0.f && MuscleSpread <= 1.f && FigureSpread >= 0.f && FigureSpread <= 1.f
        && FaceSpread >= 0.f && FaceSpread <= 1.f && HeightSpread >= 0.f && HeightSpread <= 0.1f
        && IsShare(LegSpread) && LegsByHeight >= 0.f && FMath::IsFinite(LegsByHeight) && LegReach >= 0.f && LegReach <= 0.2f
        && IsShare(HeadSpread) && IsShare(HeadByHeight) && HeadReach > 0.f && HeadReach <= 0.5f
        && IsShare(ToneSpread) && IsTone(SkinTone) && IsTone(HairTone) && IsTone(EyeTone)
        && SpreadLimit > 0.f && FMath::IsFinite(SpreadLimit) && MuscleArmWeight >= 0.f && FMath::IsFinite(MuscleArmWeight) && HasShares(MuscleByWeight) && HasShares(FigureByWeight);
}

bool UMythicPopulationSettings::HasValidAdmission() const {
    const auto *Clock = GetDefault<UMythicClockSettings>();
    const auto *Cadence = Clock->AdmissionCadence();
    const auto *Fights = Clock->NpcCombatCadence();
    const auto *Habitat = Clock->GetCadence(Clock->HabitatCadenceId);
    if (!Habitat || !FMath::IsFinite(Habitat->IntervalSeconds) || Habitat->IntervalSeconds <= 0.
        || Ecology.HabitatWorkPerFrame <= 0) return false;
    if (!Fights || !FMath::IsFinite(Fights->IntervalSeconds) || Fights->IntervalSeconds <= 0.) return false;
    return Cadence && Cadence->IntervalSeconds > 0 && Cadence->HostBudget > 0 && Cadence->ServerBudget > 0
        && FMath::IsFinite(BodyVisibilityCheckInterval) && BodyVisibilityCheckInterval > 0.
        && FMath::IsFinite(BodyRetentionMarginCells) && BodyRetentionMarginCells >= 0.f
        && FMath::IsFinite(MaxDistance) && MaxDistance > 0.f && MaxDistance <= MaxPreparationDistance
        && Presentation.IsValid() && BodyShapes.IsValid()
        && AnimationLayers.Contains(EMythicNpcRig::Modular) && LayersFor(EMythicNpcRig::Modular).IsValid()
        && AnimationLayers.Contains(EMythicNpcRig::SingleMesh) && LayersFor(EMythicNpcRig::SingleMesh).IsValid()
        && MindsPerPlayer > 0 && PromotionsPerPlayer > 0 && DemotionsPerPlayer > 0;
}

FMythicAdmissionLimits FMythicAdmissionLimits::Resolve(ENetMode Mode, const FMythicMassViewers& Viewers) {
    FMythicAdmissionLimits Limits;
    const auto &Policy = UMythicPopulationSettings::Get();
    const auto *Cadence = GetDefault<UMythicClockSettings>()->AdmissionCadence();
    if (Mode == NM_Client || !Cadence || Cadence->IntervalSeconds <= 0 || Cadence->BudgetFor(Mode) <= 0) return Limits;

    const int64 Players = FMath::Max(1, Viewers.NumPlayers());
    const auto Scale = [Players](int32 PerPlayer) {
        return int32(FMath::Clamp<int64>(Players * PerPlayer, 0, MAX_int32));
    };
    Limits.Minds = Scale(Policy.MindsPerPlayer);
    Limits.Promotions = Scale(Policy.PromotionsPerPlayer);
    Limits.Demotions = Scale(Policy.DemotionsPerPlayer);
    Limits.Microseconds = Cadence->BudgetFor(Mode);
    Limits.IntervalSeconds = Cadence->IntervalSeconds;
    return Limits;
}
