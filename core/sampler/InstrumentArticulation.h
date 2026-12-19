#pragma once
#include <algorithm>
#include <cmath>

namespace sonicator {

enum class FilterMode : int
{
    Off = 0,
    LowPass = 1,
    HighPass = 2,
    BandPass = 3
};

enum class ZoneLoopMode : int
{
    None = 0,
    Continuous = 1,
    Sustain = 2
};

struct AhdsrEnvelope
{
    float delaySec = 0.0f;
    float attackSec = 0.002f;
    float holdSec = 0.0f;
    float decaySec = 0.0f;
    float sustainLevel = 1.0f;   // 0..1 linear gain (or normalized modulation amount)
    float releaseSec = 0.04f;
    bool specified = false;
};

// Expressive per-zone synthesis/articulation parameters decoded from SF2, SFZ, EXS24, NKI, AKP,
// SXT, MPC or KRZ containers. Additive metadata: preview samplers keep working unchanged, while
// SONICATOR Play honors every populated field.
struct InstrumentArticulation
{
    AhdsrEnvelope ampEnv;
    AhdsrEnvelope modEnv;

    FilterMode filterMode = FilterMode::Off;
    float filterCutoffHz = 20000.0f;
    float filterResonance = 0.0f;   // 0..1 normalized (mapped to SVF Q)
    float filterKeyTrack = 0.0f;    // 0..1 (1 = 100 cents per semitone)

    float modEnvToPitchCents = 0.0f;
    float modEnvToFilterCents = 0.0f;

    float modLfoDelaySec = 0.0f;
    float modLfoFreqHz = 5.0f;
    float modLfoToPitchCents = 0.0f;
    float modLfoToFilterCents = 0.0f;
    float modLfoToVolumeDb = 0.0f;

    float vibLfoDelaySec = 0.0f;
    float vibLfoFreqHz = 5.0f;
    float vibLfoToPitchCents = 0.0f;

    float velToAmp = 1.0f;          // 0..1 sensitivity
    float velToFilterCents = 0.0f;  // negative = quieter velocity lowers cutoff

    float modWheelToVibCents = 50.0f;
    float modWheelToFilterCents = 0.0f;

    float aftertouchToVibCents = 35.0f;
    float aftertouchToFilterCents = 0.0f;
    float aftertouchToGainDb = 0.0f;

    float pitchBendRangeSemitones = 2.0f;
    int scaleTuningCents = 100;
    int exclusiveClass = 0;         // choke group; 0 = none
    ZoneLoopMode loopMode = ZoneLoopMode::None;
};

namespace articulation_math {
inline float sf2TimecentsToSeconds(int tc) noexcept
{
    if (tc <= -32768) return 0.0f;
    const float sec = std::pow(2.0f, (float) tc / 1200.0f);
    return std::clamp(sec, 0.0f, 100.0f);
}

inline float sf2CentsToHz(int cents) noexcept
{
    const float hz = 8.1757989f * std::pow(2.0f, (float) cents / 1200.0f);
    return std::clamp(hz, 20.0f, 20000.0f);
}

inline float sf2FilterQToResonance(int centibels) noexcept
{
    // SF2 initialFilterQ is 0..960 centibels (0..96 dB peak above passband).
    // Map musically into 0..0.95 normalized resonance.
    const float db = std::clamp((float) centibels * 0.1f, 0.0f, 40.0f);
    return std::clamp(db / 40.0f * 0.95f, 0.0f, 0.95f);
}
} // namespace articulation_math

} // namespace sonicator
