#pragma once
#include <juce_core/juce_core.h>
#include <cstddef>
#include <vector>

namespace sonicator {

struct AkpZoneSpec
{
    juce::String sampleName;
    int keyLow = 21;
    int keyHigh = 127;
    int velocityLow = 0;
    int velocityHigh = 127;
    double tuningCents = 0.0;
    double pan = 0.0;
    double attenuationDb = 0.0;
    int playbackMode = 0; // 0=As Sample, 1=Loop in Release, 2=Loop Until Release, 3=No Looping, 4=Play to End
    bool keyboardTrack = true;
};

struct AkpProgramData
{
    juce::String name;
    int midiProgram = 0;
    std::vector<AkpZoneSpec> zones;
    juce::StringArray warnings;
};

// Fast prefix probe used during indexing so corrupt/non-APRG `.akp` files receive an honest error.
bool isAkpFile(const juce::File& file, juce::String* detail = nullptr);

// Pure, bounded parser for Akai S5000 / S6000 RIFF APRG `.akp` programs.
bool parseAkp(const std::vector<std::byte>& bytes, const juce::String& fallbackName,
              AkpProgramData& out, juce::String& error);

} // namespace sonicator
