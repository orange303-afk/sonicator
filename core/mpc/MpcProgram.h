#pragma once
#include <juce_core/juce_core.h>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace sonicator {

enum class MpcProgramVariant
{
    unknown,
    xpmDrum,
    xpmKeygroup,
    pgmMpc1000,
    pgmMpc2000,
    pgmMpc3000
};

struct MpcZoneSpec
{
    juce::String sampleName;
    juce::String sampleFile;
    int keyLow = 0;
    int keyHigh = 127;
    int rootKey = -1;
    int velocityLow = 0;
    int velocityHigh = 127;
    double tuningCents = 0.0;
    double attenuationDb = 0.0;
    double pan = 0.0;
    int64_t startFrame = 0;
    int64_t endFrame = 0; // 0 = end of sample
    bool looping = false;
    int64_t loopStart = 0;
    int64_t loopEnd = 0;
    bool oneShot = false;
};

struct MpcProgramData
{
    MpcProgramVariant variant = MpcProgramVariant::unknown;
    juce::String name;
    std::vector<MpcZoneSpec> zones;
    juce::StringArray warnings;
};

// Fast prefix probe used during indexing so corrupt/unsupported .xpm and .pgm files receive an
// honest diagnostic without full sample decoding.
bool isMpcXpmFile(const juce::File& file, juce::String* detail = nullptr);
bool isMpcPgmFile(const juce::File& file, juce::String* detail = nullptr);

// Pure parsers used by MpcInstrument and unit tests.
bool parseMpcXpm(const juce::String& xmlText, const juce::String& fallbackName,
                 MpcProgramData& out, juce::String& error);
bool parseMpcPgm(const std::vector<std::byte>& bytes, const juce::String& fallbackName,
                 MpcProgramData& out, juce::String& error);

} // namespace sonicator
