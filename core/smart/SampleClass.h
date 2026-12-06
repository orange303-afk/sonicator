#pragma once
#include <juce_core/juce_core.h>
namespace sonicator {
// The three classes a library uses to ask which metadata can exist at all. They are derived from
// the already resolved fields, never stored separately: Structure says loop / one-shot, Type says
// Foley, and a UCS FOLEY category marks a sound-design effect whose Type may still be FX.
enum class SampleClass { other, loop, oneShot, foley };

// Structure and Type are the effective values (manual overrides applied); ucsCategory is the
// sample's UCS CatID (for example "FOLYFeet") or the category name. Foley outranks one-shot and
// loop: a foley loop is still foley, and a foley one-shot is not a musical one-shot.
SampleClass classifySample(const juce::String& structure, const juce::String& type,
                           const juce::String& ucsCategory = juce::String());

// Automatic BPM belongs to a loop or phrase. A one-shot carries its pack's tempo in the name, not
// a tempo of its own, and a foley effect has no musical tempo. Automatic key belongs to tonal
// material only, so foley has none. Manual overrides are allowed in every class.
bool automaticBpmApplies(SampleClass);
bool automaticKeyApplies(SampleClass);

// A short label for explanations and tests: "loop", "one-shot", "foley" or "other".
juce::String sampleClassKey(SampleClass);
} // namespace sonicator
