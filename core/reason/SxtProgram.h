#pragma once
#include <juce_core/juce_core.h>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace sonicator {

struct SxtSampleRef
{
    juce::String storedPath;
    juce::String fileName;
    juce::String refill;
};

struct SxtZoneSpec
{
    int sampleRef = -1;
    int keyLow = 0;
    int keyHigh = 127;
    int velocityLow = 1;
    int velocityHigh = 127;
    int rootKey = 60;
    double tuningCents = 0.0;
    double pan = 0.0;
    double attenuationDb = 0.0;
    int64_t startFrame = 0;
    int64_t endFrame = 0;
    int64_t loopStart = 0;
    int64_t loopEnd = 0;
    bool looping = false;
    bool oneShot = false;
    bool rootFromFilename = false;
};

struct SxtProgramData
{
    juce::String name;
    std::vector<SxtSampleRef> refs;
    std::vector<SxtZoneSpec> zones;
    bool bodyZonesDecoded = false;
    juce::StringArray warnings;
};

// Fast prefix probe used during indexing so corrupt/non-PTCH `.sxt` files receive an honest error.
bool isSxtFile(const juce::File& file, juce::String* detail = nullptr);

// Pure, bounded parser for Reason NN-XT `FORM/PTCH` `.sxt` patches.
bool parseSxt(const std::vector<std::byte>& bytes, const juce::String& fallbackName,
              SxtProgramData& out, juce::String& error);

} // namespace sonicator
