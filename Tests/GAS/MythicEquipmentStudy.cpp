#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "AI/NPCs/MythicNpcHusk.h"
#include "Algo/Reverse.h"
#include "GameplayEffectAggregator.h"
#include "GameFramework/GameModeBase.h"
#include "GAS/Abilities/MythicGA_Triggered.h"
#include "GAS/MythicEffectProjection.h"
#include "GAS/MythicTags_GAS.h"
#include "Itemization/Affixes/MythicAffixApplicationComponent.h"
#include "Itemization/Inventory/Fragments/Passive/AffixesFragment.h"
#include "Itemization/Inventory/Fragments/Passive/SocketsFragment.h"
#include "Itemization/Inventory/Fragments/Passive/TalentFragment.h"
#include "Itemization/Inventory/MythicInventoryComponent.h"
#include "Itemization/Inventory/MythicItemInstance.h"
#include "MassAbilityLoadout.h"
#include "MassAbilityReactionCheckpoint.h"
#include "MassAbilitySet.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Player/MythicPlayerController.h"
#include "Tests/GAS/MythicAbilityStudyTimings.h"
#include "Tests/GAS/MythicEffectStudy.h"
#include "Tests/Itemization/MythicNpcEquipmentFixture.h"
#include "Tests/LivingWorld/MythicTestIdentity.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "UObject/StrongObjectPtr.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"
#include <limits>

namespace MythicEquipmentStudy {
using namespace UE::MassAbilities;
using namespace MythicNpcPossessionTests;

constexpr uint64 RollSeed = 173;
enum EMethod { Gas, Compiled, Profile, Methods };

int32 FindSlot(const UMythicInventoryComponent &Inventory, UMythicItemInstance &Item,
        EMythicInventorySlotDomain Domain) {
    for (int32 I = 0; I < Inventory.GetNumSlots(); ++I) {
        const auto &Slot = Inventory.GetAllSlots()[I];
        const bool bFits = Domain == EMythicInventorySlotDomain::Equipment ? Slot.AppliesEquipmentEffects() : Slot.IsEmptyPickupSlot();
        if (bFits && Inventory.CanSlotAcceptItem(I, &Item)) return I;
    }
    return INDEX_NONE;
}

bool Resolve(const FMythicActionAffixSnapshot &Snapshot, TSet<FGuid> &Winners, TMap<FGameplayAttribute, float> &Expected) {
    return UMythicAffixApplicationComponent::ResolveActionEquipmentBases(Snapshot, {}, {}, {}, Expected)
        && UMythicAffixApplicationComponent::SelectActionRolls(Snapshot.Candidates, {}, {}, {}, Winners);
}

FMassAbilityModifier ProjectRoll(const FMythicAppliedAffixState &Roll) {
    FMassAbilityModifier Rule;
    Rule.Parameter = Roll.TargetStatTag;
    Rule.Operation = static_cast<EMassAbilityOperation>(Roll.ModifierOp.GetValue());
    Rule.Magnitude = Roll.Magnitude;
    return Rule;
}

bool Compare(const FMythicActionAffixSnapshot &Snapshot, TMap<FGameplayAttribute, float> &Expected,
        FAutomationTestBase *Report = nullptr) {
    int32 Subjects = 1;
    int32 Repeats = 1;
    if (Report) {
        FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRecipients="), Subjects);
        FParse::Value(FCommandLine::Get(), TEXT("MythicStudyRepeats="), Repeats);
    }
    TSet<FGuid> Winners;
    if (!Resolve(Snapshot, Winners, Expected) || Subjects <= 0 || Repeats <= 0
        || Expected.IsEmpty() || Subjects > MAX_int32 / Expected.Num()
        || Winners.IsEmpty() || Subjects > MAX_int32 / Winners.Num()) return false;

    TArray<FGameplayAttribute> Attributes;
    TArray<FMassAbilityParameter> Parameters;
    TArray<FMassAbilityModifier> Modifiers;
    TArray<FMassAbilitySourceView> Sources;
    Modifiers.Reserve(Winners.Num());
    const auto Start = FPlatformTime::Seconds();
    TArray<FGuid> Ordered = Winners.Array();
    Ordered.Sort();
    for (const auto &Pair : Snapshot.Candidates) {
        const auto &Roll = Pair.Value;
        if (Roll.SourceItem.IsValid()) return false;
        const int32 Slot = Attributes.AddUnique(Roll.TargetAttribute);
        if (Slot == Parameters.Num()) Parameters.Add({Roll.TargetStatTag, Snapshot.NonEquipmentBases.FindChecked(Roll.TargetAttribute)});
    }
    if (Parameters.Num() != Expected.Num()) return false;
    for (const auto &Id : Ordered) {
        const auto &Roll = Snapshot.Candidates.FindChecked(Id);
        const auto &Rule = Modifiers.Add_GetRef(ProjectRoll(Roll));
        Sources.Add({Id, Roll.TargetStatTag.GetTagName(), MakeArrayView(&Rule, 1)});
    }
    Algo::Reverse(Sources);
    FMassAbilityProgram Program;
    FText Error;
    if (!Program.CompileViews(Parameters, Sources, Error)) {
        if (Report) Report->AddError(Error.ToString());
        return false;
    }
    const auto &Plan = Program.GetPlan();
    const auto CompileMs = (FPlatformTime::Seconds() - Start) * 1000.;
    const int32 Width = Parameters.Num();
    const int32 InputsPerSubject = Sources.Num();
    FModifierWorkspace Scratch;
    FMassAbilityWorkspace Work;
    Scratch.Reserve(Width);
    Work.Reserve(Width, InputsPerSubject);
    const auto ScratchBytes = Work.GetAllocatedSize() + Scratch.GetAllocatedSize();
    TArray<FModifierInput> Inputs;
    TArray<FModifierValue> Values;
    Inputs.SetNum(Subjects * InputsPerSubject);
    Values.SetNum(Subjects * Width);
    const auto Rows = [&](int32 Subject) -> FMassAbilityRows {
        return {MakeArrayView(Values).Slice(Subject * Width, Width),
            MakeArrayView(Inputs).Slice(Subject * InputsPerSubject, InputsPerSubject)};
    };
    const FGameplayTagRequirements Unconditional;
    TArray<FAggregator> Aggregators;
    Aggregators.SetNum(Values.Num());
    for (int32 Subject = 0; Subject < Subjects; ++Subject) {
        if (!Program.Initialize(Rows(Subject), {}, Work)) return false;
        auto Native = MakeArrayView(Aggregators).Slice(Subject * Width, Width);
        for (int32 I = 0; I < Width; ++I) Native[I].SetBaseValue(Parameters[I].Base, false);
        for (const auto &Id : Ordered) {
            const auto &Roll = Snapshot.Candidates.FindChecked(Id);
            Native[Attributes.IndexOfByKey(Roll.TargetAttribute)].AddAggregatorMod(Roll.Magnitude, Roll.ModifierOp, EGameplayModEvaluationChannel::Channel0,
                &Unconditional, &Unconditional, false);
        }
    }

    MythicAbilityStudy::FTimings Samples[Methods];
    const FMassAbilityContext Conditions;
    const auto Run = [&](int32 Method) {
        if (Method == Gas) {
            for (int32 I = 0; I < Values.Num(); ++I) Values[I].Current = Aggregators[I].Evaluate(FAggregatorEvaluateParameters{});
            return true;
        }
        for (int32 Subject = 0; Subject < Subjects; ++Subject) {
            const auto Instance = Rows(Subject);
            if (Method == Profile) {
                if (!Program.Initialize(Instance, Conditions, Work)) return false;
            } else if (!Plan.Evaluate(Instance.Values, Instance.Inputs, Scratch)) return false;
        }
        return true;
    };
    for (int32 Trial = 0; Trial < Repeats; ++Trial) {
        for (int32 Offset = 0; Offset < Methods; ++Offset) {
            const int32 Method = (Trial % Methods + Offset) % Methods;
            for (auto &Row : Values) Row.Current = std::numeric_limits<float>::quiet_NaN();
            if (!Samples[Method].Sample([&] { return Run(Method); })) return false;
            for (int32 I = 0; I < Values.Num(); ++I) {
                if (Values[I].Current != Expected.FindChecked(Attributes[I % Width])) return false;
            }
        }
    }
    if (Report) {
        Samples[Gas].Report(*Report, TEXT("EquipmentNative"), Subjects);
        Samples[Compiled].Report(*Report, TEXT("EquipmentCompiled"), Subjects);
        Samples[Profile].Report(*Report, TEXT("EquipmentProfile"), Subjects);
        Report->AddInfo(FString::Printf(TEXT("EquipmentStudy compile_ms=%.5f rules=%d stats=%d plan_bytes=%llu scratch_bytes=%llu input_value_bytes=%llu aggregator_inline_bytes=%llu"),
            CompileMs, InputsPerSubject, Width, Plan.GetAllocatedSize(), ScratchBytes, Values.GetAllocatedSize() + Inputs.GetAllocatedSize(),
            Aggregators.GetAllocatedSize()));
    }
    return Work.GetAllocatedSize() + Scratch.GetAllocatedSize() == ScratchBytes;
}

bool Stow(UMythicInventoryComponent &Inventory, UMythicItemInstance &Item) {
    const int32 Pack = FindSlot(Inventory, Item, EMythicInventorySlotDomain::Carried);
    return Pack != INDEX_NONE && Inventory.TryTransferToSlot(&Item, Pack);
}

int32 Listeners(UAbilitySystemComponent &ASC, const UTalentFragment *Source = nullptr) {
    int32 Count = 0;
    for (const auto &Spec : ASC.GetActivatableAbilities()) {
        if ((!Source || Spec.SourceObject.Get() == Source) && Spec.IsActive() && Spec.Ability->IsA<UMythicGA_Triggered>()) ++Count;
    }
    return Count;
}

struct FExpectedTalent {
    FGuid Listener;
    FGameplayTag Event;
    FGameplayTag Status;
    FMassAbilityContext Context;
    TMap<FGameplayTag, float> Measurements;
    float OwnerHealth;
    float OtherHealth;
    bool bSelf;
    int32 Interval;
    float Magnitude;
    float Duration;
    float Radius;
    int32 MaxTargets;

    void Read(FGuid Id, const FMythicTriggerSpec &Rule, const UMythicGA_Triggered &Native) {
        Listener = Id;
        Event = Rule.TriggerEvent;
        Status = Rule.StatusToApply;
        bSelf = Rule.Target == EMythicTriggerTarget::Self;
        Interval = FMath::Max<int32>(1, Rule.EveryNthEvent);
        Magnitude = Native.ResolveRolledValue(Rule.MagnitudeParameter, Rule.Magnitude);
        Duration = Native.ResolveRolledValue(Rule.DurationParameter, Rule.Duration);
        Radius = Native.ResolveRolledValue(Rule.RadiusParameter, Rule.Radius);
        MaxTargets = Rule.MaxTargets;

        const auto &Gate = Rule.Condition;
        OwnerHealth = (Gate.SourceHealthMin + Gate.SourceHealthMax) * .5f;
        OtherHealth = (Gate.TargetHealthMin + Gate.TargetHealthMax) * .5f;
        for (auto Tag : Gate.SourceQuery.GetGameplayTagArray()) Context.Source.AddTag(Tag);
        for (auto Tag : Gate.TargetQuery.GetGameplayTagArray()) (bSelf ? Context.Source : Context.Target).AddTag(Tag);
        if (Gate.RequiredWorldTag.IsValid()) Context.World.AddTag(Gate.RequiredWorldTag);
        if (Gate.RequiredEventTag.IsValid()) Context.Action.AddTag(Gate.RequiredEventTag);
        FMythicReactionProjection::ExampleFacing(Rule, Measurements);
    }
};

struct FOutfit {
    struct FReading {
        int32 Index;
        float Worn;
        float Stowed;
    };

    TSet<FGuid> Worn;
    TSet<FGuid> Stowed;
    TMap<FGameplayTag, float> Bases;
    TArray<FReading> Readings;
    TArray<FModifierValue> Values;
    TArray<FModifierInput> Inputs;
    TMap<FGuid, FGrantHandle> Active;
    bool bEquipped = false;

    FMassAbilityRows Rows() { return {Values, Inputs}; }

    bool Record(UMassAbilityProfile &Profile, const FMythicActionAffixSnapshot &With, const FMythicActionAffixSnapshot &Without) {
        TMap<FGameplayAttribute, float> After, Before;
        if (!Resolve(With, Worn, After) || !Resolve(Without, Stowed, Before)) return false;
        for (const auto &[Id, Roll] : Without.Candidates) {
            const auto *Previous = With.Candidates.Find(Id);
            if (!Previous || Previous->Magnitude != Roll.Magnitude || Previous->TargetAttribute != Roll.TargetAttribute) return false;
        }
        for (const auto &[Id, Roll] : With.Candidates) {
            const auto Key = Roll.TargetStatTag;
            if (Bases.Contains(Key)) continue;
            const auto Attribute = Roll.TargetAttribute;
            const float Base = With.NonEquipmentBases.FindChecked(Attribute);
            int32 Index = Profile.Parameters.IndexOfByPredicate([&](const auto &P) { return P.Key == Key; });
            if (Index == INDEX_NONE) Index = Profile.Parameters.Add({Key, Base});
            Bases.Add(Key, Base);
            const auto *Removed = Before.Find(Attribute);
            Readings.Add({Index, After.FindChecked(Attribute), Removed ? *Removed : Base});
        }
        return Readings.Num() == After.Num();
    }

    bool Select(FParticipant Owner, FAbilityLoadout &Kit, FMassAbilityWorkspace &Work, bool bWear) {
        const auto &Chosen = bWear ? Worn : Stowed;
        for (auto It = Active.CreateIterator(); It; ++It) {
            if (Chosen.Contains(It.Key())) continue;
            if (!Kit.Revoke(It.Value(), Owner, Rows(), Work)) return false;
            It.RemoveCurrent();
        }
        for (FGuid Id : Chosen) {
            if (Active.Contains(Id)) continue;
            const auto Handle = Kit.Give(Owner, Id, Rows(), Work);
            if (!Handle.IsValid()) return false;
            Active.Add(Id, Handle);
        }
        bEquipped = bWear;
        return true;
    }

    bool Matches() const {
        for (const auto &Stat : Readings) {
            if (Values[Stat.Index].Current != (bEquipped ? Stat.Worn : Stat.Stowed)) return false;
        }
        return true;
    }
};

struct FTalentTransfer {
    FGuid Item;
    TUniquePtr<FAbilityLoadout> Kit;
    TMap<FName, FMassAbilityGrantRolls> Rolls;
    TArray<FExpectedTalent> Expected;
    FMassAbilityWorkspace Work;
    TStrongObjectPtr<UMassAbilityProfile> Profile{NewObject<UMassAbilityProfile>()};
    TStrongObjectPtr<UMassAbilitySet> Set{NewObject<UMassAbilitySet>()};
    TMap<FGuid, const FMythicAppliedAffixState *> Candidates;
    TMap<FName, float> Magnitudes;
    TMap<FParticipant, FOutfit> Outfits;
    FGrantHandle Equipped;
    FReactionBatch Batch;
    FAbilityReferences References;
    FMassReactionCheckpoint Saved;
    FTimespan Delay = FTimespan::Zero();
    FTimespan Now = FTimespan::Zero();
    uint64 Sequence = 0;
    int32 Replies = 0;

    bool Capture(const UMythicItemInstance &Gear, const UTalentFragment &Talents, UAbilitySystemComponent &ASC, FText &Error) {
        Item = Gear.GetItemInstanceGuid();
        const FAbilitySetSource Slot{Item, Set.Get()};
        if (!Item.IsValid() || !Gear.CanApplyWornEffects()) return false;
        for (const auto &Copy : Talents.TalentRuntimeReplicatedData.RolledTalents) {
            const auto *Spec = ASC.FindAbilitySpecFromHandle(Copy.AbilitySpec.Handle);
            const auto *Native = Spec ? Cast<UMythicGA_Triggered>(Spec->GetPrimaryInstance()) : nullptr;
            const auto *Def = Copy.TalentDef.Get();
            if (!Def || !Native || !Spec->IsActive() || Spec->SourceObject.Get() != &Talents) return false;
            const auto &Grant = Def->AbilityDef;
            const auto *Rule = FMythicReactionProjection::SingleRule(Grant, Error);
            FMythicReactionProjection Projected;
            const FName Key(*Def->GetPathName(), Expected.Num() + 1);
            if (!Rule || !Projected.Translate(*Rule, Error) || !Projected.ReadRolls(Grant, Copy, Rolls.Add(Key), Error)) return false;
            for (const auto &Parameter : Projected.Parameters) {
                const auto *Prior = Profile->Parameters.FindByPredicate([&](const auto &P) { return P.Key == Parameter.Key; });
                if (!Prior) Profile->Parameters.Add(Parameter);
                else if (Prior->Base != Parameter.Base) return false;
            }
            auto *Listener = NewObject<UMassAbilityReaction>(Set.Get());
            Listener->Reaction = MoveTemp(Projected.Reaction);
            Set->Reactions.Add(Key, Listener);
            Expected.AddDefaulted_GetRef().Read(Slot.ListenerId(Key), *Rule, *Native);
            FTimespan Cooldown;
            if (!FMassAbilityAmount::ReadTime(Rule->InternalCooldown, Cooldown)) return false;
            Delay = FMath::Max(Delay, Cooldown);
        }
        return !Expected.IsEmpty();
    }

    bool Record(FParticipant Owner, const FMythicActionAffixSnapshot &With, const FMythicActionAffixSnapshot &Without) {
        if (Outfits.Contains(Owner) || !Outfits.Add(Owner).Record(*Profile.Get(), With, Without)) return false;
        for (const auto &[Id, Roll] : With.Candidates) {
            if (const auto *Other = Candidates.Find(Id)) {
                if ((*Other)->SourceItemGuid != Roll.SourceItemGuid || (*Other)->Magnitude != Roll.Magnitude
                    || (*Other)->TargetAttribute != Roll.TargetAttribute || (*Other)->ModifierOp != Roll.ModifierOp) return false;
            } else Candidates.Add(Id, &Roll);
        }
        return true;
    }

    bool Prepare(FText &Error) {
        TArray<FAbilitySetSource> Slots{{Item, Set.Get()}};
        TArray<FGuid> Order;
        Candidates.GenerateKeyArray(Order);
        Order.Sort();
        for (int32 I = 0; I < Order.Num(); ++I) {
            const FGuid Id = Order[I];
            const auto &Roll = *Candidates.FindChecked(Id);
            bool bCommon = Roll.SourceItemGuid == Item;
            bool bSelected = false;
            for (const auto &Pair : Outfits) {
                bCommon &= Pair.Value.Worn.Contains(Id);
                bSelected |= Pair.Value.Worn.Contains(Id) || Pair.Value.Stowed.Contains(Id);
            }
            if (!bSelected) continue;
            auto Rule = ProjectRoll(Roll);
            // The stat ledger orders all contributions by roll ID, even when one grant carries several of them.
            Rule.Priority = -I;
            if (bCommon) {
                if (!Set->Modifiers) Set->Modifiers = NewObject<UMassAbilityRuleSet>(Set.Get());
                Rule.RollName = FName(Roll.TargetStatTag.GetTagName(), I + 1);
                Magnitudes.Add(Rule.RollName, Rule.Magnitude);
                Rule.Magnitude = Roll.NeutralValue;
                Set->Modifiers->Modifiers.Add(MoveTemp(Rule));
                for (auto &Pair : Outfits) Pair.Value.Worn.Remove(Id);
            } else {
                auto *Piece = NewObject<UMassAbilitySet>();
                Piece->Modifiers = NewObject<UMassAbilityRuleSet>(Piece);
                Piece->Modifiers->Modifiers.Add(MoveTemp(Rule));
                Slots.Add({Id, Piece});
            }
        }
        Candidates.Reset();
        Kit = FAbilityLoadout::Compile(*Profile.Get(), Slots, Error);
        if (!Kit || Magnitudes.IsEmpty()) return false;
        Set.Reset();
        Profile.Reset();
        for (auto &[Owner, State] : Outfits) {
            State.Values.SetNum(Kit->Program.NumValues());
            State.Inputs.SetNum(Kit->Program.NumInputs());
            if (!Kit->Initialize(State.Rows(), {}, Work, &State.Bases) || !State.Select(Owner, *Kit, Work, false)) return false;
        }
        return Matches();
    }

    bool Matches() const {
        for (const auto &Pair : Outfits) {
            if (!Pair.Value.Matches()) return false;
        }
        return true;
    }

    bool Equip(FParticipant Owner) {
        auto &State = Outfits.FindChecked(Owner);
        if (!State.Select(Owner, *Kit, Work, true)) return false;
        Equipped = Kit->Give(Owner, Item, State.Rows(), Work, {}, &Rolls, &Magnitudes);
        return Equipped.IsValid() && Matches();
    }

    bool Send(FParticipant Owner, FParticipant Other, bool bListening) {
        auto &Source = Outfits.FindChecked(Owner);
        auto &Target = Outfits.FindChecked(Other);
        for (const auto &Case : Expected) {
            if (!Kit->Program.SetBase(Source.Rows(), GAS_MEASURE_HEALTH_FRACTION, Case.OwnerHealth, Work)
                || !Kit->Program.SetBase(Target.Rows(), GAS_MEASURE_HEALTH_FRACTION, Case.OtherHealth, Work)) return false;
            int32 Received = 0;
            bool bMatches = true;
            for (int32 I = 0; I < Case.Interval; ++I) {
                Now += Delay;
                const FReactionEvent Event{Owner, Other, Case.Event, ++Sequence, Now};
                const auto Result = Kit->Reactions.Dispatch(Batch, Event, Case.Context, Source.Rows(), Target.Rows(),
                    [](const auto &, uint64) { return 0.f; },
                    [&](const FReactionResponse &Reply) {
                        if (Reply.Grant.Id != Case.Listener) return true;
                        ++Received;
                        bMatches &= Reply.Grant.Owner == Owner && Reply.Target == (Case.bSelf ? Owner : Other)
                            && Reply.Tag == Case.Status && Reply.Magnitude == Case.Magnitude && Reply.Duration == Case.Duration
                            && Reply.Targets.Radius == Case.Radius && Reply.Targets.MaxTargets == Case.MaxTargets;
                        return true;
                    }, nullptr, nullptr, &Case.Measurements);
                if (Result != EDelivery::Applied && Result != EDelivery::Ineligible) return false;
                if (!bListening && Result != EDelivery::Ineligible) return false;
            }
            if (!bMatches || Received != int32(bListening)) return false;
            Replies += Received;
        }
        return true;
    }

    bool Wear(FParticipant Owner, FParticipant Other) {
        return Equip(Owner) && Send(Owner, Other, true);
    }

    bool Save(FParticipant Owner, FGuid Identity, FText &Error) {
        if (!References.Subject(Owner, Identity)) return false;
        for (const auto &[Key, Inputs] : Rolls) {
            const int32 Definition = Kit->ReactionDefinition(Item, Key);
            if (!References.Define(Definition, FGuid::NewDeterministicGuid(Key.ToString()), 1)) return false;
        }
        if (!Batch.Reset() || !Kit->Reactions.WriteCheckpoint(References, Batch, Now, Saved, Error)) return false;
        return Saved.Listeners.Num() == Expected.Num() && !Saved.Listeners.ContainsByPredicate(
            [&](const auto &Entry) { return Entry.Owner != Identity || Entry.Count == 0; });
    }

    bool Replay(FParticipant Owner, FParticipant Other, FText &Error) {
        if (!Kit->Reactions.Restart(Batch) || !Equip(Owner)) return false;
        FMassReactionCheckpoint Loaded;
        if (!Kit->Reactions.ReadCheckpoint(References, Now, Saved, Error)
            || !Kit->Reactions.WriteCheckpoint(References, Batch, Now, Loaded, Error)
            || Loaded.Listeners.Num() != Saved.Listeners.Num()) return false;
        for (int32 I = 0; I < Saved.Listeners.Num(); ++I) {
            const auto &From = Saved.Listeners[I];
            const auto &To = Loaded.Listeners[I];
            if (From.Grant != To.Grant || From.Count != To.Count || From.Remaining != To.Remaining) return false;
        }
        return Send(Owner, Other, true) && Stow(Owner, Other);
    }

    bool Stow(FParticipant Owner, FParticipant Other) {
        auto &State = Outfits.FindChecked(Owner);
        return Kit->Revoke(Equipped, Owner, State.Rows(), Work) && State.Select(Owner, *Kit, Work, false)
            && Matches() && Send(Owner, Other, false);
    }
};

void ExerciseTransfer(FAutomationTestBase &Test, UGameInstance &Game) {
    auto *World = Game.GetWorld();
    if (!Test.TestTrue(TEXT("Authority game mode"), World && World->SetGameMode(FURL()))) return;
    if (!World->AreActorsInitialized()) World->InitializeActorsForPlay(FURL());
    auto *Living = World->GetSubsystem<UMythicLivingWorldSubsystem>();
    auto *Controller = World->SpawnActor<AMythicPlayerController>(World->GetAuthGameMode()->PlayerControllerClass);
    if (!Test.TestTrue(TEXT("Authority and resident systems"), Controller && Living && Living->IsSystemActive())) return;
    auto *Player = Controller->GetPlayerState<AMythicPlayerState>();
    if (!Player) {
        Player = World->SpawnActor<AMythicPlayerState>();
        if (!Test.TestNotNull(TEXT("Player state"), Player)) return;
        Controller->PlayerState = Player;
        Player->SetOwner(Controller);
    }
    InitializeAbilityTestPlayer(Player, false);
    auto *PlayerAffixes = Player->GetAffixApplicationComponent();
    auto *Inventory = Player->GetEquipmentInventory();
    if (!Test.TestTrue(TEXT("Player equipment"), PlayerAffixes && Inventory && Inventory->InventoryProfile)) return;
    if (!PlayerAffixes->UActorComponent::IsRegistered()) PlayerAffixes->RegisterComponent();
    Inventory->InitializeSlots();

    auto *Gear = CreateGift(Game, *Controller, RollSeed);
    FGuard Guard;
    auto *Other = Guard.Admit(*Living, FVector::ZeroVector);
    if (!Test.TestNotNull(TEXT("Resident equipment"), Other)) return;
    auto *NpcAffixes = Guard.Actor->FindComponentByClass<UMythicAffixApplicationComponent>();
    if (!Test.TestTrue(TEXT("Rolled gear with a socketed gem and prior wear"), Gear && NpcAffixes)) return;
    const auto Id = Gear->GetItemInstanceGuid();
    const auto ItemRoll = Gear->GetFragment<UAffixesFragment>()->GetAffixSnapshots().Items[0].Affix.RollGuid;
    const auto GemRoll = Gear->GetFragment<USocketsFragment>()->GetSocketState(0)->SocketedAffixSnapshots[0].RollGuid;
    const auto ContainsBoth = [&](const FMythicActionAffixSnapshot &Snapshot) {
        const auto *Item = Snapshot.Candidates.Find(ItemRoll);
        const auto *Gem = Snapshot.Candidates.Find(GemRoll);
        return Item && Gem && Item->SourceItemGuid == Id && Gem->SourceItemGuid == Id;
    };
    const int32 From = FindSlot(*Inventory, *Gear, EMythicInventorySlotDomain::Equipment);
    const int32 To = FindSlot(*Other, *Gear, EMythicInventorySlotDomain::Equipment);
    if (!Test.TestTrue(TEXT("Both profiles accept the same gear"), From != INDEX_NONE && To != INDEX_NONE)) return;
    if (auto *Worn = Other->GetItem(To)) {
        if (!Test.TestTrue(TEXT("Stow the resident's previous item"), Stow(*Other, *Worn))) return;
    }
    FMythicActionAffixSnapshot First, Second, Removed, Stowed;
    TMap<FGameplayAttribute, float> Initial, AfterTransfer, Replay;
    if (!Test.TestTrue(TEXT("Player equips both rolls through inventory"),
        Inventory->TryTransferToSlot(Gear, From) && PlayerAffixes->CaptureActionAffixState(First) && ContainsBoth(First))) return;
    if (!Test.TestTrue(TEXT("Player agrees with native aggregation"), Compare(First, Initial))) return;
    const auto *Talents = Gear->GetFragment<UTalentFragment>();
    if (!Test.TestNotNull(TEXT("Rolled talent source"), Talents)) return;
    auto &PlayerASC = *Player->GetMythicAbilitySystemComponent();
    const int32 Active = Listeners(PlayerASC, Talents);
    if (!Test.TestTrue(TEXT("The worn item grants passive listeners"), Active > 0)) return;
    const FParticipant Human{1, uint32(Player->GetUniqueID())};
    const auto Npc = MythicEffectStudy::Participant(Guard.Entity);
    FTalentTransfer Trial;
    FText Error;
    if (!Trial.Capture(*Gear, *Talents, PlayerASC, Error)) {
        Test.AddError(FString::Printf(TEXT("Cannot read the worn talents. %s"), *Error.ToString()));
        return;
    }
    if (!Test.TestEqual(TEXT("All worn talents were captured"), Trial.Expected.Num(), Active)) return;
    UMythicItemInstance *Transfer[] = {Gear};
    if (!Test.TestTrue(TEXT("Transfer the physical item to the resident's pack"),
        Other->TryInsertItemsIntoEmptyCarriedSlots(Transfer, true) && Gear->GetInventoryComponent() == Other)) return;
    if (!Test.TestTrue(TEXT("The carried item responds for neither owner"),
        !Gear->CanApplyWornEffects() && !Listeners(PlayerASC, Talents) && !Listeners(Guard.Actor->Abilities(), Talents))) return;
    auto &ResidentASC = Guard.Actor->Abilities();
    const int32 OtherListeners = Listeners(ResidentASC);
    if (!Test.TestTrue(TEXT("Resident equips the transferred gear"), Other->TryTransferToSlot(Gear, To))) return;
    const auto &Manager = World->GetSubsystemChecked<UMassEntitySubsystem>()->GetMutableEntityManager();
    const auto Identity = Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Guard.Entity).GetEntityId().GetAuthorityGuid();
    if (!Test.TestTrue(TEXT("Only the resident wears the original item"),
        Gear->CanApplyWornEffects() && Gear->GetItemInstanceGuid() == Trial.Item && !Listeners(PlayerASC, Talents))) return;
    if (!Test.TestEqual(TEXT("The resident gains the same listeners"), Listeners(ResidentASC, Talents), Active)) return;
    if (!Test.TestTrue(TEXT("Resident captures both original rolls"),
        NpcAffixes->CaptureActionAffixState(Second) && ContainsBoth(Second))) return;
    if (!Test.TestTrue(TEXT("New actions drop both of the previous owner's rolls"),
        PlayerAffixes->CaptureActionAffixState(Removed) && !Removed.Candidates.Contains(ItemRoll) && !Removed.Candidates.Contains(GemRoll))) return;
    Test.TestTrue(TEXT("The first action retains its own bases and rolls"),
        Compare(First, Replay, &Test) && Replay.OrderIndependentCompareEqual(Initial));
    if (!Test.TestTrue(TEXT("Resident agrees with native aggregation"), Compare(Second, AfterTransfer))) return;
    const bool bPinned = !MythicTestIdentity::ReleaseEffectHost(*Living, Guard.Entity);
    if (!Test.TestTrue(TEXT("Stock listeners retain the host until the gear is stowed"), bPinned)) return;
    Test.TestEqual(TEXT("A retirement attempt preserves all listeners"), Listeners(ResidentASC), Active + OtherListeners);
    if (!Test.TestTrue(TEXT("Stow the transferred gear"), Stow(*Other, *Gear))) return;
    if (!Test.TestTrue(TEXT("Stowing the item removes both rolls from the resident"),
        !Gear->CanApplyWornEffects() && NpcAffixes->CaptureActionAffixState(Stowed)
        && !Stowed.Candidates.Contains(ItemRoll) && !Stowed.Candidates.Contains(GemRoll))) return;
    Test.TestEqual(TEXT("The resident loses the item's listeners"), Listeners(ResidentASC, Talents), 0);
    Test.TestEqual(TEXT("Unrelated talents keep listening"), Listeners(ResidentASC), OtherListeners);
    for (int32 I = 0; I < Other->GetNumSlots(); ++I) {
        auto *Item = Other->GetItem(I);
        const auto *Source = Item ? Item->GetFragment<UTalentFragment>() : nullptr;
        if (!Source || !Listeners(ResidentASC, Source)) continue;
        if (!Test.TestFalse(TEXT("Independent listeners still retain the host"), MythicTestIdentity::ReleaseEffectHost(*Living, Guard.Entity))
            || !Test.TestTrue(TEXT("Stow another source of passive grants"), Stow(*Other, *Item))) return;
    }
    if (!Test.TestTrue(TEXT("Release the resident host after the passive grants end"),
        MythicTestIdentity::ReleaseEffectHost(*Living, Guard.Entity))) return;
    const int32 Held = Living->NumActiveHusks();
    if (!Trial.Record(Human, First, Removed) || !Trial.Record(Npc, Second, Stowed) || !Trial.Prepare(Error)) {
        Test.AddError(FString::Printf(TEXT("Could not bind both wearers' stats and talent rolls. %s"), *Error.ToString()));
        return;
    }
    if (!Test.TestTrue(TEXT("Compare both sets of stats and rolled talents without borrowing a component"),
        Trial.Wear(Human, Npc) && Trial.Stow(Human, Npc) && Trial.Send(Npc, Human, false)
        && Trial.Wear(Npc, Human) && Trial.Save(Npc, Identity, Error) && Trial.Send(Human, Npc, false)
        && Trial.Stow(Npc, Human) && !Living->FindHusk(Guard.Entity) && Living->NumActiveHusks() == Held)) return;
    if (!Test.TestTrue(TEXT("Replay the saved worn configuration after the real item was stowed and the component returned"),
        Manager.IsEntityActive(Guard.Entity) && !Living->FindHusk(Guard.Entity)
        && Manager.GetFragmentDataChecked<FMythicIdentityFragment>(Guard.Entity).GetEntityId().GetAuthorityGuid() == Identity
        && Trial.Replay(Npc, Human, Error) && Trial.Replies == 3 * Active
        && !Living->FindHusk(Guard.Entity) && Living->NumActiveHusks() == Held)) return;
    Test.TestTrue(TEXT("No host is needed to finish the second action"),
        Compare(Second, Replay) && Replay.OrderIndependentCompareEqual(AfterTransfer));
    Test.AddInfo(FString::Printf(TEXT("EquipmentStudy seed=%llu player=%d resident=%d values=%d/%d listeners=%d independent=%d pinned=%d replies=%d named=%d"),
        RollSeed, First.Candidates.Num(), Second.Candidates.Num(), Initial.Num(), AfterTransfer.Num(), Active, OtherListeners, bPinned, Trial.Replies, Trial.Magnitudes.Num()));
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicEquipmentStudy, "Mythic.GAS.MassExperiment.EquipmentTransfer",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicEquipmentStudy::RunTest(const FString &) {
    ADD_LATENT_AUTOMATION_COMMAND(MythicNpcPossessionTests::FWaitForCatalog(*this, MythicEquipmentStudy::ExerciseTransfer));
    return true;
}

#endif
