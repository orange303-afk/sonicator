#pragma once
#include <juce_core/juce_core.h>
namespace sonicator {
enum class SampleClass { other, loop, oneShot, foley, soundDesign };

// Only a known CatID outside the MUSICAL family establishes a sound effect.
bool isSoundDesignCategory(const juce::String& catId);
SampleClass classifySample(const juce::String& structure, const juce::String& type,
                           const juce::String& ucsCategory = juce::String());

// Automatic BPM belongs to a loop or phrase. A one-shot carries its pack's tempo in the name, not
// a tempo of its own, and a sound effect has no musical tempo. Automatic key belongs to tonal
// material only, so effects have none. Manual overrides are allowed in every class.
bool automaticBpmApplies(SampleClass);
bool automaticKeyApplies(SampleClass);

// A short label for explanations and tests: "loop", "one-shot", "foley", "sound design" or "other".
juce::String sampleClassKey(SampleClass);
} // namespace sonicator
