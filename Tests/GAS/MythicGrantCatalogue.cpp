#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "AssetRegistry/IAssetRegistry.h"
#include "Components/CapsuleComponent.h"
#include "GAS/Combat/MythicImpactRules.h"
#include "GAS/Effects/MythicCrowdControl.h"
#include "GAS/MythicCombatRelationshipLibrary.h"
#include "GAS/MythicTags_GAS.h"
#include "Itemization/Inventory/Fragments/Passive/TalentFragment.h"
#include "MassAbilityReactionCheckpoint.h"
#include "MassAbilitySet.h"
#include "MassCommonFragments.h"
#include "Misc/ScopeExit.h"
#include "Settings/MythicCombatSettings.h"
#include "System/MythicAssetManager.h"
#include "Tests/GAS/MythicGrantStudy.h"
#include "World/Clock/MythicClockSubsystem.h"

namespace MythicGrantStudy {
bool FTalent::VisitUntil(TFunctionRef<bool(const FTalent &)> Accept) {
    TArray<FAssetData> Definitions;
    UMythicAssetManager::DefinitionRegistry().GetAssetsByClass(UTalentDefinition::StaticClass()->GetClassPathName(), Definitions);
    Definitions.Sort([](const auto &A, const auto &B) { return A.PackageName.LexicalLess(B.PackageName); });
    for (const auto &Asset : Definitions) {
        auto *Def = Cast<UTalentDefinition>(Asset.GetAsset());
        const auto *Ability = Def ? Cast<UMythicGA_Triggered>(Def->AbilityDef.Ability.GetDefaultObject()) : nullptr;
        if (Ability && Accept({Def, Ability})) return true;
    }
    return false;
}

TArray<FTalent> FTalent::Load() {
    TArray<FTalent> Result;
    VisitUntil([&](const FTalent &Entry) {
        Result.Add(Entry);
        return false;
    });
    return Result;
}

#if WITH_EDITOR
bool FTalent::CheckHitCombination(UMassAbilityProfile &Profile, UMassAbilityReaction &Listener, int32 &Combined) const {
    const auto &Rule = Ability->Triggers[0];
    if (Rule.TriggerEvent != GAS_EVENT_DMG_DELIVERED) return true;

    auto &Hits = Profile.PreviewScene.IncomingEvents;
    const auto Sample = Hits[0];
    Hits.Init(Sample, FMath::Max(1, int32(Rule.EveryNthEvent)));
    Profile.PreviewScene.Candidates.AddDefaulted();
    Profile.PreviewCombination();
    const auto &Preview = Profile.PreviewResult;
    if (!Preview.bValid) return false;
    const int32 Expected = Preview.AcceptedResponses;

    FGameplayTagContainer Required = Sample.Tags;
    Required.AddTag(GAS_HIT_CRITICAL);
    Listener.Reaction.Action = FGameplayTagQuery::MakeQuery_MatchAllTags(Required);
    for (auto &Hit : Hits) Hit.Tags.RemoveTag(GAS_HIT_CRITICAL);
    auto *Item = NewObject<UMassAbilitySet>();
    auto &Attack = Item->Outcomes.AddDefaulted_GetRef();
    Attack.Outcome = GAS_HIT_CRITICAL;
    Attack.Tests.Add({GAS_MEASURE_IMPACT_FACING, EMassMeasureComparison::Below, {}, 0.f});
    auto *Ward = NewObject<UMassAbilitySet>();
    auto &Defense = Ward->Outcomes.AddDefaulted_GetRef();
    Defense.Owner = EMassOutcomeSide::Target;
    Defense.Outcome = GAS_HIT_CRITICAL;
    Defense.Decision = EMassOutcomeDecision::Prevent;

    auto &Items = Profile.PreviewSets;
    Items.SetNum(2);
    Items[0].Set = Item;
    Items[1].Set = Ward;
    Items[1].bOnTarget = true;
    Profile.PreviewMeasurements.Add(GAS_MEASURE_IMPACT_FACING, -1.f);
    const auto Check = [&](bool bEquipped, bool bProtected, bool bRolled, int32 Count) {
        Items[0].bEquipped = bEquipped;
        Items[1].bEquipped = bProtected;
        Profile.PreviewRolls.Reset();
        if (bRolled) Profile.PreviewRolls.AddTag(GAS_HIT_CRITICAL);
        Profile.PreviewCombination();
        return Preview.bValid && Preview.AcceptedResponses == Count;
    };
    if (!Check(true, false, false, Expected) || !Check(true, true, true, 0)
        || !Check(false, false, false, 0) || !Check(false, false, true, Expected)) return false;
    Combined += Expected;
    return true;
}
#endif

struct FAttempt {
    FKey Key;
    double Time;
    uint32 Parent;
    float SourceHealth;
    float TargetHealth;
    float Resistance;
    bool bPeriodic;
    bool bImmune;
    bool bTags;
    EDelivery Result = EDelivery::Invalid;
    FMythicStatusAmounts Values;
};

struct FSeries {
    FTalent Talent;
    const UMythicStatusEffectDefinition *Status;
    FGameplayTagContainer Tags;
    TArray<FAttempt> Attempts;
    TMap<FGameplayTag, float> Measurements;
    FQuat Orientation = FQuat::Identity;

    bool Aim(const FVector &ToOwner, EMythicTriggerFacing Arc) {
        if (Arc == EMythicTriggerFacing::Any) return true;
        FVector Forward = ToOwner.GetSafeNormal();
        if (Forward.IsZero()) return false;
        if (Arc == EMythicTriggerFacing::Behind) Forward *= -1.;
        if (Arc == EMythicTriggerFacing::Flank) {
            FVector Side, Up;
            Forward.FindBestAxisVectors(Side, Up);
            Forward = Side;
        }
        Orientation = Forward.ToOrientationQuat();
        const auto Dot = MythicCombat::OtherFacingOwner(Orientation.GetForwardVector(), ToOwner);
        if (!Dot.IsSet()) return false;
        Measurements.Add(GAS_MEASURE_OTHER_FACING_OWNER, Dot.GetValue());
        return true;
    }
};

struct FCatalogue {
    static constexpr int32 Samples = 128;

    FCohort Group;
    TArray<FSeries> Series;
    UMythicClockSubsystem *Clock = nullptr;

    static float Health(float Min, float Max, bool bOpen) {
        if (!bOpen && Max < 1.f) return 1.f;
        return !bOpen && Min > 0.f ? Min * .5f : (Min + Max) * .5f;
    }

    bool Start(FAutomationTestBase &Test) {
        auto *World = Group.Fixture.World;
        if (!World) return false;
        const int32 Pin = UMythicPopulationSettings::Get().HuskPool.HuskLimit(World->GetNetMode());
        const auto Talents = FTalent::Load();
        Series.Reserve(Talents.Num());
        float Clearance = 0.f;
        for (const auto &Talent : Talents) {
            for (const auto &Rule : Talent.Ability->Triggers) Clearance = FMath::Max(Clearance, Rule.Radius);
        }
        if (!Test.TestTrue(TEXT("Pinned Mass cohort"), Group.Create(2, Pin, true, Clearance)) || !Group.CheckRecipients(Test)) return false;
        World->SetShouldTick(false);
        Clock = World->GetSubsystem<UMythicClockSubsystem>();
        auto *Registry = Group.Fixture.Game->GetSubsystem<UMythicStatusRegistry>();
        if (!Registry || !Clock) return false;
        Clock->SetPaused(true);
        const auto &Owner = Group.Subjects[0];
        const auto &Other = Group.Subjects[1];
        if (!Test.TestTrue(TEXT("Harm permitted"), UMythicCombatRelationshipLibrary::CanHarm(World, Owner.Id, Other.Id))) return false;
        const auto &Settings = *GetDefault<UMythicCombatSettings>();
        const auto CC = FMythicCrowdControlRules::ConfigForTier(Settings.CcEscalationByTier, INDEX_NONE);
        const auto Stats = Capture(nullptr);
        const auto Center = [&](FMassEntityHandle Subject) {
            return FMythicCombatCapsule::ResolveForMassEntity(*Group.Manager, Subject, Settings.CombatQuery).Center;
        };
        const FVector ToOwner = Center(Owner.Entity) - Center(Other.Entity);
        const auto Actors = World->GetActorCount();
        double Time = World->GetTimeSeconds();
        for (const auto &Talent : Talents) {
            const auto &Rules = Talent.Ability->Triggers;
            if (!Test.TestEqual(*Talent.Definition->GetName(), Rules.Num(), 1)) return false;
            const auto &Rule = Rules[0];
            const auto *Status = Registry->FindStatus(Rule.StatusToApply);
            const auto &Gate = Rule.Condition;
            if (!Status || Gate.RequiredWorldTag.IsValid() || Gate.RequiredEventTag.IsValid() || !Gate.SourceQuery.IsEmpty()) {
                Test.AddError(FString::Printf(TEXT("Uncovered grant shape on %s"), *Talent.Definition->GetName()));
                return false;
            }
            if (Rule.Radius > 0.f) {
                const auto Origin = Rule.Target == EMythicTriggerTarget::Self ? Owner.Entity : Other.Entity;
                const auto Body = FMythicCombatCapsule::ResolveForMassEntity(*Group.Manager, Origin, Settings.CombatQuery);
                FMythicCombatQueryFilter Filter;
                Filter.bIncludeActors = false;
                Filter.SourceEntityId = Owner.Id;
                TArray<FMythicCombatQueryHit> Hits;
                FMythicCombatQueryResolver::QuerySphere(*World, Body.Center, Rule.Radius, Filter, Hits);
                if (!Test.TestEqual(*Talent.Definition->GetName(), Hits.Num(), 1) || Hits[0].MassEntity != Other.Entity
                    || Hits[0].EntityId != Other.Id) return false;
            } else if (Rule.Target != EMythicTriggerTarget::Other) return false;
            auto &Row = Series.Add_GetRef(FSeries{Talent, Status, {}, {}, {}});
            if (!Row.Aim(ToOwner, Gate.RequiredFacing)) return false;
            for (auto Tag : Gate.TargetQuery.GetGameplayTagArray()) Row.Tags.AddTag(Tag);
            const auto *GE = Status->EffectToApply.GetDefaultObject();
            if (!GE) return false;
            const uint32 Seed = GetTypeHash(Talent.Ability->GetClass()->GetPathName());
            const FGuid Incident(1, 2, 3, Seed);
            const FMythicStatusRoll Roll(*Status, Origin(Stats, {Incident, 0}, Seed), Rule.Duration, GE->GetStackLimitCount());
            TOptional<FStatusReaction> Active;
            FText Error;
            const auto Equip = [&] {
                auto &Binding = Active.Emplace();
                return Binding.Bind(Rule, Error) && Binding.Give(Group, 0, Incident, Samples);
            };
            if (!Equip()) {
                Test.AddError(FString::Printf(TEXT("%s %s"), *Talent.Definition->GetName(), *Error.ToString()));
                return false;
            }
            FMassAbilityContext Open;
            const bool bSelf = Rule.Target == EMythicTriggerTarget::Self;
            (bSelf ? Open.Source : Open.Target) = Row.Tags;
            const FMassAbilityContext Closed;
            const auto Partner = Participant(Group, 1);
            Row.Attempts.Reserve(Samples);
            int32 Applied = 0;
            for (uint32 Index = 0; Index < Samples; ++Index) {
                // Pairs share a timestamp. The next pair starts outside both authored windows.
                if (Index % 2 == 0) Time += FMath::Max(Rule.InternalCooldown, CC.RollingWindowSeconds) + 1.;
                const bool bOpen = Index >= Samples / 8;
                const bool bResist = Status->ResistanceAttribute.IsValid() && bOpen && Index < Samples / 4;
                const bool bImmune = Status->bHardCrowdControl && Index >= Samples / 4 && Index < Samples * 3 / 8;
                auto &Attempt = Row.Attempts.Add_GetRef(FAttempt{{Incident, Index}, Time, Index,
                    Health(Gate.SourceHealthMin, Gate.SourceHealthMax, bOpen),
                    Health(Gate.TargetHealthMin, Gate.TargetHealthMax, bOpen), bResist ? 1.f : 0.f,
                    Index % 2 != 0, bImmune, bOpen});
                FTimespan At;
                if (!FMassAbilityAmount::ReadTime(Time, At)) return false;
                if (Index == Samples / 2 + 1) {
                    // Transfer between simultaneous hits so a lost cooldown or counter changes the next outcome.
                    UE::MassAbilities::FAbilityReferences Refs;
                    FMassReactionCheckpoint Saved;
                    const auto Old = Active->Grant;
                    if (!Refs.Subject(Old.Owner, Owner.Id.GetAuthorityGuid())
                        || !Refs.Define(Active->Definition, FGuid::NewDeterministicGuid(Talent.Definition->GetPathName()), 1)
                        || !Active->Batch.Reset() || !Active->Runtime.WriteCheckpoint(Refs, Active->Batch, At, Saved, Error)
                        || !Equip() || Active->Grant.Handle == Old.Handle || Active->Grant.Owner != Old.Owner
                        || !Active->Runtime.ReadCheckpoint(Refs, At, Saved, Error)) {
                        Test.AddError(FString::Printf(TEXT("Restore %s %s"), *Talent.Definition->GetName(), *Error.ToString()));
                        return false;
                    }
                }
                auto &Reaction = Active.GetValue();
                const UE::MassAbilities::FReactionEvent Event{Reaction.Grant.Owner, Partner, Rule.TriggerEvent, Index, At};
                const uint32 Base = HashCombine(HashCombine(Seed, Attempt.Parent), 0);
                const auto Branch = [&](uint64 Count) {
                    return Attempt.bPeriodic ? HashCombine(Base, static_cast<uint32>(Count)) : Base;
                };
                const auto Rolls = MythicCombat::FHitRolls(Attempt.Key);
                bool bMatches = true;
                Attempt.Result = Reaction.Deliver(Event, bOpen ? Open : Closed, Attempt.SourceHealth, Attempt.TargetHealth,
                    [&](uint64 Count) { return Rolls.Branch(Branch(Count)).Roll(MythicCombat::ERollLane::Trigger); },
                    [&](const UE::MassAbilities::FReactionResponse &Response) {
                        bMatches = Response.Grant.Handle == Reaction.Grant.Handle && Response.Tag == Rule.StatusToApply
                            && Response.Target == (bSelf ? Reaction.Grant.Owner : Partner) && Response.Duration == Rule.Duration
                            && Response.Targets.Radius == Rule.Radius && Response.Targets.MaxTargets == Rule.MaxTargets
                            && Response.Magnitude == Rule.Magnitude;
                        const auto Clause = Branch(Response.Count);
                        const auto Resist = Rolls.Branch(Clause).Branch(0).Roll(MythicCombat::ERollLane::ResistTrigger);
                        if (!MythicCombat::RollSucceeds(MythicCombat::SurviveChanceFromResistance(Attempt.Resistance), Resist)
                            || Attempt.bImmune) return false;
                        Attempt.Values = Roll.Resolve(Attempt.Key, HashCombine(Clause, 0), 0, 0.f, -1.f);
                        ++Applied;
                        return true;
                    }, &Row.Measurements);
                if (!bMatches) return false;
            }
            if (!Active->Runtime.Revoke(Active->Grant) || !Test.TestTrue(*Talent.Definition->GetName(), Applied > 0)) return false;
        }
        return !Series.IsEmpty() && CompareFacing(Test, Series[0].Talent)
            && World->GetActorCount() == Actors && Group.Living->NumActiveHusks() == Pin
            && Group.Matches(0) && Group.Matches(1);
    }

    bool CompareFacing(FAutomationTestBase &Test, const FTalent &Talent) const {
        using namespace UE::MassAbilities;
        using EArc = EMythicTriggerFacing;
        using ETarget = EMythicTriggerTarget;
        FText Error;
        auto *Item = NewObject<UMassAbilitySet>();
        auto &Bonus = Item->Outcomes.AddDefaulted_GetRef();
        Bonus.Outcome = GAS_HIT_CRITICAL;
        Bonus.Tests.Add({GAS_MEASURE_IMPACT_FACING, EMassMeasureComparison::Below});
        const FAbilitySetSource Slot{FGuid::NewDeterministicGuid(Talent.Definition->GetPathName()), Item};
        auto Kit = FAbilityLoadout::Compile(*NewObject<UMassAbilityProfile>(), MakeArrayView(&Slot, 1), Error);
        FMassAbilityWorkspace Work;
        if (!Kit || !Kit->Give(Participant(Group, 0), Slot.Id, {}, Work).IsValid()) return false;

        FMythicTriggerSpec Rule;
        Rule.TriggerEvent = Talent.Ability->Triggers[0].TriggerEvent;
        Rule.StatusToApply = Talent.Ability->Triggers[0].StatusToApply;
        const auto &Body = Group.Manager->GetFragmentDataChecked<FTransformFragment>(Group.Subjects[1].Entity).GetTransform();
        const auto Other = Participant(Group, 1);
        const FVector Forward = Body.GetRotation().GetForwardVector();
        const FVector Origin = Body.GetLocation() - Forward * Group.Radius;
        FHitResult Path;
        Path.TraceStart = Origin;
        Path.ImpactPoint = Body.GetLocation();
        const FVector Options[]{Forward, -Forward, Body.GetRotation().GetRightVector(), FVector::ZeroVector};
        FMythicImpactRules Hit;
        int32 Events = 0, Passed = 0;
        for (const auto Recipient : {ETarget::Self, ETarget::Other}) {
            Rule.Target = Recipient;
            for (const auto Arc : {EArc::Any, EArc::Front, EArc::Flank, EArc::Behind}) {
                Rule.Condition.RequiredFacing = Arc;
                for (const float Limit : {0.f, FMythicTriggerCondition{}.FacingThreshold, 1.f}) {
                    Rule.Condition.FacingThreshold = Limit;
                    FStatusReaction Active;
                    if (!Active.Bind(Rule, Error) || !Active.Give(Group, 0, Slot.Id, UE_ARRAY_COUNT(Options) + 1)) return false;
                    const auto Owner = Active.Grant.Owner;
                    const auto Check = [&](const FVector *Position) {
                        if (!Hit.Evaluate(*Kit, Owner, Other, {}, Origin, Body, &Path, nullptr, nullptr, Position)
                            || !Hit.Intent(GAS_HIT_CRITICAL).bEnabled) return false;
                        const auto Actual = Position ? UMythicGA_Triggered::ResolveFacing(Forward, *Position - Body.GetLocation(), Limit)
                            : EArc::Any;
                        const bool bExpected = UMythicGA_Triggered::PassesFacing(Arc, Actual);
                        const FReactionEvent Event{Owner, Other, Rule.TriggerEvent, uint64(++Events), FTimespan::Zero()};
                        const auto Result = Active.Deliver(Event, {}, 1.f, 1.f, [](uint64) { return 0.f; },
                            [&](const FReactionResponse &Reply) { return Reply.Target == (Recipient == ETarget::Self ? Owner : Other); },
                            &Hit.Measurements);
                        if (Result == EDelivery::Applied) ++Passed;
                        return Result == (bExpected ? EDelivery::Applied : EDelivery::Ineligible);
                    };
                    for (const auto &Offset : Options) {
                        const auto Here = Body.GetLocation() + Offset * Group.Radius;
                        if (!Check(&Here)) return false;
                    }
                    if (!Check(nullptr)) return false;
                }
            }
        }
        Test.AddInfo(FString::Printf(TEXT("TalentPosition checks=%d responded=%d"), Events, Passed));
        return Passed > 0 && Passed < Events;
    }

    UMythicAbilitySystemComponent *MakeReference(int32 Index) {
        auto *ASC = Reference(Group, Index);
        auto *Actor = ASC->GetOwnerActor();
        const auto Body = FMythicCombatCapsule::ResolveForMassEntity(*Group.Manager, Group.Subjects[Index].Entity,
            GetDefault<UMythicCombatSettings>()->CombatQuery);
        auto *Shape = NewObject<UCapsuleComponent>(Actor);
        Actor->SetRootComponent(Shape);
        Actor->AddInstanceComponent(Shape);
        Shape->InitCapsuleSize(Body.Radius, Body.HalfHeight);
        Shape->SetCollisionObjectType(ECC_Pawn);
        Shape->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Shape->SetCollisionResponseToAllChannels(ECR_Ignore);
        Shape->SetCollisionResponseToChannel(ECC_Pawn, ECR_Overlap);
        Shape->SetWorldLocation(Body.Center);
        Shape->RegisterComponent();
        return ASC;
    }

    bool CompareCopies(FAutomationTestBase &Test, UMythicAbilitySystemComponent &Sender, const FSeries &Row, int32 &Checked) {
        using namespace UE::MassAbilities;
        const auto &Talent = Row.Talent;
        const auto &Source = Talent.Definition->AbilityDef;
        const auto &Rule = Talent.Ability->Triggers[0];
        const auto Owner = Participant(Group, 0), Other = Participant(Group, 1);
        FMythicReactionProjection Projected;
        FStatusReaction Active;
        FText Error;
        if (!Projected.Translate(Rule, Error) || !Active.Bind(Projected, Error)) {
            Test.AddError(Error.ToString());
            return false;
        }
        struct FCopy {
            FGameplayAbilitySpecHandle Handle;
            FReactionGrant Grant;
            int32 Responses = 0;
        };
        FCopy Low, High;
        ON_SCOPE_EXIT {
            for (auto *Copy : {&Low, &High}) if (Copy->Handle.IsValid()) Sender.ClearAbility(Copy->Handle);
        };
        for (auto *Copy : {&High, &Low}) {
            const bool bHigh = Copy == &High;
            auto *Item = NewObject<UTalentFragment>(Sender.GetOwnerActor());
            auto &Spec = Item->TalentRuntimeReplicatedData.RolledTalents.AddDefaulted_GetRef();
            Spec.TalentDef = Talent.Definition;
            for (const auto &[Tag, Range] : Source.ParameterRolls) {
                Spec.RolledAttributes.Emplace(Tag, bHigh ? Range.Max : Range.Min);
            }
            FMassAbilityGrantRolls Inputs;
            if (!Projected.ReadRolls(Source, Spec, Inputs, Error)) {
                Test.AddError(FString::Printf(TEXT("%s · %s"), *Talent.Definition->GetName(), *Error.ToString()));
                return false;
            }
            FGameplayAbilitySpec Reference(Source.Ability, 1, INDEX_NONE, Item);
            Item->TalentRuntimeServerOnlyData.CustomAbilities.Add(0, Reference.Handle);
            Copy->Handle = Sender.GiveAbility(Reference);
            Copy->Grant = Active.Runtime.Give(Owner, FGuid(bHigh ? 2 : 1, 0, 0, 0), Active.Definition, &Inputs);
            if (!Copy->Handle.IsValid() || !Copy->Grant.Handle.IsValid()) return false;
        }
        const auto &Gate = Rule.Condition;
        const bool bSelf = Rule.Target == EMythicTriggerTarget::Self;
        FMassAbilityContext Context;
        (bSelf ? Context.Source : Context.Target) = Row.Tags;
        const int32 Interval = FMath::Max(Rule.EveryNthEvent, 1);
        uint64 Sequence = 0;
        bool bMatches = true;
        const auto Send = [&] {
            FTimespan At;
            ++Sequence;
            if (!FMassAbilityAmount::ReadTime(double(Sequence) * (Rule.InternalCooldown + 1.), At)) return false;
            const FReactionEvent Event{Owner, Other, Rule.TriggerEvent, Sequence, At};
            const auto Result = Active.Deliver(Event, Context, Health(Gate.SourceHealthMin, Gate.SourceHealthMax, true),
                Health(Gate.TargetHealthMin, Gate.TargetHealthMax, true), [](uint64) { return 0.f; },
                [&](const FReactionResponse &Reply) {
                    auto &Copy = Reply.Grant.Handle == High.Grant.Handle ? High : Low;
                    const auto *Spec = Sender.FindAbilitySpecFromHandle(Copy.Handle);
                    const auto *Native = Spec ? Cast<UMythicGA_Triggered>(Spec->GetPrimaryInstance()) : nullptr;
                    ++Copy.Responses;
                    bMatches &= Native && Spec->IsActive() && Copy.Grant.Handle == Reply.Grant.Handle
                        && Reply.Grant.Owner == Owner && Reply.Target == (bSelf ? Owner : Other)
                        && Reply.Tag == Rule.StatusToApply && Reply.Count == Sequence
                        && Reply.Magnitude == Native->ResolveRolledValue(Rule.MagnitudeParameter, Rule.Magnitude)
                        && Reply.Duration == Native->ResolveRolledValue(Rule.DurationParameter, Rule.Duration)
                        && Reply.Targets.Radius == Native->ResolveRolledValue(Rule.RadiusParameter, Rule.Radius)
                        && Reply.Targets.MaxTargets == Rule.MaxTargets;
                    ++Checked;
                    return true;
                }, &Row.Measurements);
            if (Sequence % Interval == 0) return bMatches && Result == EDelivery::Applied;
            return Result == EDelivery::Ineligible && Active.Results.Num() == 2
                && Active.Results[0].Delivery == EDelivery::Counting && Active.Results[1].Delivery == EDelivery::Counting;
        };
        for (int32 I = 0; I < Interval; ++I) if (!Send()) return false;
        if (Low.Responses != 1 || High.Responses != 1) return false;
        for (int32 I = 1; I < Interval; ++I) if (!Send()) return false;
        if (!Active.Runtime.Revoke(Low.Grant)) return false;
        Sender.ClearAbility(Low.Handle);
        Low.Handle = {};
        return Send() && High.Responses == 2 && Low.Responses == 1 && Active.Runtime.Revoke(High.Grant)
            && Group.Matches(0) && Group.Matches(1);
    }

    bool Compare(FAutomationTestBase &Test) {
        auto *Sender = MakeReference(0);
        auto *Other = MakeReference(1);
        const auto SetHealth = [](UMythicAbilitySystemComponent &ASC, float Fraction) {
            UMythicAttributeSet_Life::SeedHealth(ASC, ASC.GetNumericAttribute(FLife::GetMaxHealthAttribute()) * Fraction);
        };
        TArray<FMythicStatusSpill> Groups;
        TMap<EDelivery, int32> Results;
        int32 Total = 0;
        int32 Applications = 0;
        int32 Rolled = 0, Checked = 0;
        const auto Listener = Other->GenericGameplayEventCallbacks.FindOrAdd(TAG_Event_ApplyStatus).AddLambda(
            [&](const FGameplayEventData *) { ++Applications; });
        ON_SCOPE_EXIT { Other->GenericGameplayEventCallbacks.FindOrAdd(TAG_Event_ApplyStatus).Remove(Listener); };

        for (const auto &Row : Series) {
            const auto &Talent = Row.Talent;
            const auto &Rule = Talent.Ability->Triggers[0];
            if (!Talent.Definition->AbilityDef.ParameterRolls.IsEmpty()) {
                if (!Test.TestTrue(*Talent.Definition->GetName(), CompareCopies(Test, *Sender, Row, Checked))) return false;
                ++Rolled;
            }
            if (!Row.Measurements.IsEmpty()) Other->GetOwnerActor()->SetActorRotation(Row.Orientation);
            const auto Given = Sender->GiveAbility(FGameplayAbilitySpec(Talent.Definition->AbilityDef.Ability, 1, INDEX_NONE, Talent.Definition));
            const auto *Spec = Sender->FindAbilitySpecFromHandle(Given);
            if (!Test.TestTrue(*Talent.Definition->GetName(), Spec && Spec->IsActive())) return false;
            const auto &Resist = Row.Status->ResistanceAttribute;
            auto *GateTarget = Rule.Target == EMythicTriggerTarget::Self ? Sender : Other;
            int32 Landed = 0;
            for (const auto &Attempt : Row.Attempts) {
                Group.Fixture.World->TimeSeconds = Attempt.Time;
                Clock->Restore(Attempt.Time, true);
                SetHealth(*Sender, Attempt.SourceHealth);
                SetHealth(*Other, Attempt.TargetHealth);
                if (Resist.IsValid()) Other->SetNumericAttributeBase(Resist, Attempt.Resistance);
                if (Attempt.bTags) GateTarget->AddLooseGameplayTags(Row.Tags);
                if (Attempt.bImmune) Other->AddLooseGameplayTag(GAS_IMMUNE_HARDCC);

                FGameplayEventData Event;
                Event.EventTag = Rule.TriggerEvent;
                Event.Instigator = Sender->GetOwnerActor();
                Event.Target = Other->GetOwnerActor();
                Event.ContextHandle = Sender->MakeEffectContext();
                auto *Parent = FMythicGameplayEffectContext::ExtractEffectContext(Event.ContextHandle);
                if (!Parent) return false;
                Parent->SourceActivationId = Attempt.Key.IncidentId;
                Parent->SourceRolls = Attempt.Key;
                Parent->RollBranch = Attempt.Parent;
                if (Attempt.bPeriodic) Parent->DamageOrigin = GAS_HIT_PERIODIC;
                const int32 Before = Applications;
                Sender->HandleGameplayEvent(Event.EventTag, &Event);
                if (Attempt.bImmune) Other->RemoveLooseGameplayTag(GAS_IMMUNE_HARDCC);
                if (Attempt.bTags) GateTarget->RemoveLooseGameplayTags(Row.Tags);
                if (!Test.TestTrue(TEXT("Capture live groups"), UMythicStatusRegistry::CaptureGroups(*Other, Clock->GetWorldTime(), Groups))) return false;
                const bool bApplied = Attempt.Result == EDelivery::Applied;
                ++Total;
                ++Results.FindOrAdd(Attempt.Result);
                if (Groups.Num() != int32(bApplied) || Applications - Before != Groups.Num()) {
                    Test.AddError(FString::Printf(TEXT("GrantCatalogue talent=%s sample=%u outcome=%d groups=%d events=%d chance=%g resist=%g"),
                        *Talent.Definition->GetName(), Attempt.Key.HitIndex, int32(Attempt.Result), Groups.Num(),
                        Applications - Before, Rule.Chance, UMythicGA_Triggered::GetStatusResistance(Other->GetOwnerActor(), Rule.StatusToApply)));
                    return false;
                }
                if (!bApplied) continue;
                ++Landed;
                const auto &Live = Groups[0];
                const auto &Values = Attempt.Values;
                if (Live.Source != Group.Subjects[0].Id || Live.Status != Rule.StatusToApply || Live.Activation != Attempt.Key.IncidentId
                    || Live.Rolls != Attempt.Key || Live.Branch != Values.Branch || Live.Stacks != 1 || Live.Reactions.Num() != 1
                    || Live.bInhibited || !FMath::IsNearlyEqual(Live.Damage, Values.Damage) || Live.Control != Values.Control
                    || !FMath::IsNearlyEqual(float(Live.Remaining), Values.Duration, KINDA_SMALL_NUMBER)) {
                    Test.AddError(FString::Printf(TEXT("GrantCatalogue talent=%s sample=%u source=%d rolls=%d generation=%d branch=%u/%u damage=%g/%g control=%g/%g duration=%g/%g"),
                        *Talent.Definition->GetName(), Attempt.Key.HitIndex, Live.Source == Group.Subjects[0].Id,
                        Live.Rolls == Attempt.Key, Live.Reactions.Num(), Live.Branch, Values.Branch, Live.Damage, Values.Damage,
                        Live.Control.Get(-1.f), Values.Control.Get(-1.f), Live.Remaining, Values.Duration));
                    return false;
                }
                if (!UMythicStatusRegistry::ClearCapturedGroups(*Other)) return false;
            }
            Sender->ClearAbility(Given);
            if (Sender->FindAbilitySpecFromHandle(Given)) return false;
            Test.AddInfo(FString::Printf(TEXT("GrantCatalogue talent=%s attempts=%d applied=%d"),
                *Talent.Definition->GetName(), Row.Attempts.Num(), Landed));
        }
        Test.AddInfo(FString::Printf(TEXT("GrantCatalogue grants=%d attempts=%d applied=%d gated=%d counting=%d cooldown=%d chance=%d rejected=%d"),
            Series.Num(), Total, Applications, Results.FindRef(EDelivery::Ineligible), Results.FindRef(EDelivery::Counting),
            Results.FindRef(EDelivery::CoolingDown), Results.FindRef(EDelivery::Missed), Results.FindRef(EDelivery::Rejected)));
        Test.AddInfo(FString::Printf(TEXT("TalentCopies rolled=%d responses=%d"), Rolled, Checked));
        return Test.TestTrue(TEXT("Each rolled talent answered twice together and once after removing a copy"),
            Rolled > 0 && Checked == 3 * Rolled)
            && Test.TestEqual(TEXT("Live effect callbacks"), Applications, Results.FindRef(EDelivery::Applied));
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicGrantCatalogue, "Mythic.GAS.MassExperiment.GrantCatalogue",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicGrantCatalogue::RunTest(const FString &) {
    MythicGrantStudy::FCatalogue Study;
    return TestTrue(TEXT("Actorless triggered grants"), Study.Start(*this))
        && TestTrue(TEXT("Same applications and rolls in GAS"), Study.Compare(*this));
}

#endif
