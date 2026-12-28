#include "AI/Cognition/CognitiveTypes.h"

#include "Settings/MythicDecisionSettings.h"
#include "Settings/MythicKnowledgeSettings.h"
#include "World/LivingWorld/CausalFabric/CausalFabric.h"
#include "World/LivingWorld/MythicTags_LivingWorld.h"

namespace {
float Halve(float Value, double Seconds, float HalfLife) {
    return Seconds > 0. ? Value * FMath::Exp2(-static_cast<float>(Seconds) / HalfLife) : Value;
}
}

void FMythicFeelings::Add(const FMythicFeelings &Other) {
    for (int32 Index = 0; Index < PressureChannelCount; ++Index) Values[Index] += Other.Values[Index];
}

float FMythicFeelings::Total() const {
    float Sum = 0.f;
    for (const float Value : Values) Sum += Value;
    return Sum;
}

bool FMythicFeelings::IsZero() const {
    for (const float Value : Values) {
        if (Value > 0.f) return false;
    }
    return true;
}

void FMythicFeelings::Fade(double Seconds) {
    if (Seconds <= 0. || IsZero()) return;
    const auto &Rules = UMythicDecisionSettings::Get().Pressure;
    for (int32 Index = 0; Index < PressureChannelCount; ++Index) {
        auto &Value = Values[Index];
        if (Value <= 0.f) continue;
        const auto *HalfLife = Rules.HalfLifeSeconds.Find(static_cast<EMythicPressureChannel>(Index));
        if (HalfLife) Value = Halve(Value, Seconds, *HalfLife);
        if (Value < Rules.LeastFeeling) Value = 0.f;
    }
}

FMythicBelief FMythicBelief::About(const FMythicWorldEvent &Event, float Confidence) {
    FMythicBelief Fact;
    Fact.EventTag = Event.EventTag;
    Fact.Subject = Event.VictimEntityId;
    Fact.Cell = Event.Cell;
    Fact.InvolvedFaction = Event.PrimaryFaction;
    Fact.Confidence = Confidence;
    Fact.HappenedAt = Event.WorldTime;
    Fact.SourceEventId = Event.EventId;
    // A killing and the death it causes are recorded one by one, but they are the same news.
    const bool bGone = Fact.Subject.IsValid() && Fact.Subject.GetDomain() != EMythicEntityDomain::PlayerCharacter;
    if (bGone && (Event.CategoryFlags & EMythicEventCategory::Death) && !Fact.IsDeath()) Fact.EventTag = TAG_WORLD_EVENT_DEATH_PERMANENT;
    return Fact;
}

bool FMythicBelief::IsDeath() const {
    return EventTag == TAG_WORLD_EVENT_DEATH_PERMANENT || EventTag == TAG_LIVINGWORLD_EVENT_BODY_FOUND;
}

bool FMythicBelief::IsSame(const FMythicBelief &Other) const {
    if (SourceEventId && SourceEventId == Other.SourceEventId) return true;
    // Two people can each threaten the same person. Two accounts of one death are about the same death.
    if (Culprit.IsValid() && Other.Culprit.IsValid() && Culprit != Other.Culprit && !IsDeath()) return false;
    if (Subject.IsValid() || Other.Subject.IsValid()) {
        return Subject == Other.Subject && (EventTag == Other.EventTag || (IsDeath() && Other.IsDeath()));
    }
    return !SourceEventId && !Other.SourceEventId && EventTag == Other.EventTag && Cell == Other.Cell && InvolvedFaction == Other.InvolvedFaction;
}

float FMythicBelief::Recall(double Now) const {
    const auto &Rules = UMythicKnowledgeSettings::Get().BeliefMemory;
    return Halve(Confidence, Now - FormationTime, bPersonal ? Rules.PersonalHalfLifeSeconds : Rules.HalfLifeSeconds);
}

float FMythicBelief::FindAlarm(double Now) const {
    return Halve(Confidence, Now - HappenedAt, UMythicDecisionSettings::Get().Utility.AlarmHalfLifeSeconds);
}

bool FMythicBelief::IsNews(double Now) const {
    const auto &Rules = UMythicKnowledgeSettings::Get();
    return PropagationHops < Rules.MaxBeliefPropagationHops && Recall(Now) >= Rules.MinConfidenceToTell;
}

bool FMythicBelief::Merge(const FMythicBelief &Other) {
    const bool bNames = !Culprit.IsValid() && Other.Culprit.IsValid();
    const auto Known = Culprit.IsValid() ? Culprit : Other.Culprit;
    const auto Whom = Subject.IsValid() ? Subject : Other.Subject;
    const bool bConcerns = bPersonal || Other.bPersonal;
    const int32 Taken = FMath::Max(Paid, Other.Paid);
    const bool bFound = EventTag == TAG_LIVINGWORLD_EVENT_BODY_FOUND || Other.EventTag == TAG_LIVINGWORLD_EVENT_BODY_FOUND;
    // Hearing the same account again makes nobody surer.
    const bool bNewAccount = SourceEventId != Other.SourceEventId || Other.PropagationHops < PropagationHops || Other.HappenedAt > HappenedAt;
    if (bNewAccount && Other.Confidence > Recall(Other.FormationTime)) *this = Other;
    Culprit = Known;
    // A body is a riddle until somebody knows who did it.
    if (bFound) EventTag = Known.IsValid() ? TAG_WORLD_EVENT_DEATH_PERMANENT.GetTag() : TAG_LIVINGWORLD_EVENT_BODY_FOUND.GetTag();
    Subject = Whom;
    bPersonal = bConcerns;
    Paid = Taken;
    return bNames;
}
