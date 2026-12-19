#include "Sf2Bank.h"
#include <algorithm>
#include <cmath>
#include <cstring>
namespace sonicator {
namespace {
constexpr int maxPresets = 2048, maxInstruments = 4096, maxZones = 65536, maxSamples = 65536;
juce::uint16 le16(const juce::uint8* p) { return (juce::uint16) (p[0] | (p[1] << 8)); }
juce::uint32 le32(const juce::uint8* p)
{
    return (juce::uint32) p[0] | ((juce::uint32) p[1] << 8)
         | ((juce::uint32) p[2] << 16) | ((juce::uint32) p[3] << 24);
}
struct Span { const juce::uint8* data = nullptr; size_t size = 0; };
bool idIs(const juce::uint8* p, const char* id) { return std::memcmp(p, id, 4) == 0; }
struct Range { int low = 0, high = 127; };
Range keyRange(juce::uint16 amount) { return { amount & 0x7f, (amount >> 8) & 0x7f }; }
int16_t signed16(juce::uint16 value) { return (int16_t) value; }
struct Sf2RawArtic
{
    int delayVol = -12000;
    int attackVol = -12000;
    int holdVol = -12000;
    int decayVol = -12000;
    int sustainVolCb = 0;
    int releaseVol = -12000;

    int delayMod = -12000;
    int attackMod = -12000;
    int holdMod = -12000;
    int decayMod = -12000;
    int sustainModPermille = 0;
    int releaseMod = -12000;

    int filterFcCents = 13500;
    int filterQCb = 0;

    int delayModLfo = -12000;
    int freqModLfo = 0;
    int delayVibLfo = -12000;
    int freqVibLfo = 0;

    int modLfoToPitch = 0;
    int vibLfoToPitch = 0;
    int modEnvToPitch = 0;
    int modLfoToFilter = 0;
    int modEnvToFilter = 0;
    int modLfoToVolCb = 0;
    int scaleTuning = 100;

    bool ampEnvSpecified = false;
    bool modEnvSpecified = false;
    bool filterSpecified = false;
};

struct InstrumentZone
{
    Sf2Zone zone;
    Sf2RawArtic rawArtic;
    bool hasSample = false;
};
juce::String readName(const juce::uint8* data, size_t maxLength)
{
    size_t length = 0;
    while (length < maxLength && data[length] != 0) ++length;
    return juce::String::fromUTF8((const char*) data, (int) length).trim();
}
struct ResolvedSample
{
    int left = -1, right = -1;
    int64_t start = 0, frames = 0, loopStart = 0, loopEnd = 0;
    int channels = 0, rate = 0;
    bool looping = false;
    juce::String error;
};
// Resolves a sample header to one mono/stereo audio source. Stereo pairs are keyed by the left
// header so a zone that references either side still maps to one descriptor.
ResolvedSample resolveSample(const std::vector<Sf2Sample>& samples,
                             const std::vector<juce::int16>& pcm, int index)
{
    ResolvedSample resolved;
    if (index < 0 || index >= (int) samples.size())
    {
        resolved.error = "SoundFont sample index is out of range";
        return resolved;
    }
    const auto& sample = samples[(size_t) index];
    int left = index, right = -1;
    if (sample.sampleType == 2)
    {
        if (sample.sampleLink >= (int) samples.size() || sample.sampleLink == index)
        {
            resolved.error = "SoundFont right sample has no valid left link";
            return resolved;
        }
        left = sample.sampleLink;
        right = index;
    }
    else if (sample.sampleType == 4 && sample.sampleLink != 0)
    {
        if (sample.sampleLink < 0 || sample.sampleLink >= (int) samples.size()
            || sample.sampleLink == index)
        {
            resolved.error = "SoundFont left sample has an invalid right link";
            return resolved;
        }
        right = sample.sampleLink;
    }
    const auto& leftSample = samples[(size_t) left];
    if (leftSample.start < 0 || leftSample.end <= leftSample.start
        || leftSample.end > (int64_t) pcm.size())
    {
        resolved.error = "SoundFont sample bounds are outside the PCM data";
        return resolved;
    }
    if (leftSample.sampleRate <= 0)
    {
        resolved.error = "SoundFont sample has an invalid sample rate";
        return resolved;
    }
    resolved.left = left;
    resolved.right = right;
    resolved.start = leftSample.start;
    resolved.frames = leftSample.end - leftSample.start;
    resolved.rate = leftSample.sampleRate;
    resolved.channels = 1;
    if (right >= 0)
    {
        const auto& rightSample = samples[(size_t) right];
        if (rightSample.start < 0 || rightSample.end <= rightSample.start
            || rightSample.end > (int64_t) pcm.size()
            || rightSample.end - rightSample.start != resolved.frames)
        {
            resolved.error = "SoundFont stereo pair has mismatched bounds";
            return resolved;
        }
        if (rightSample.sampleRate != leftSample.sampleRate)
        {
            resolved.error = "SoundFont stereo pair has mismatched sample rates";
            return resolved;
        }
        resolved.channels = 2;
    }
    // The kit sampler clamps loop bounds to the usable frame range; descriptors report the same.
    resolved.loopStart = juce::jlimit(leftSample.start, leftSample.end, leftSample.loopStart)
                       - leftSample.start;
    resolved.loopEnd = juce::jlimit(leftSample.start, leftSample.end, leftSample.loopEnd)
                     - leftSample.start;
    resolved.looping = resolved.loopEnd > resolved.loopStart;
    return resolved;
}
} // namespace
void Sf2Bank::clear()
{
    loaded = false; bankName.clear(); presetList.clear(); sampleList.clear(); sampleData.clear();
}
bool Sf2Bank::isDrumPreset(const Sf2Preset& preset) const
{
    if (preset.bank == 128) return true;
    const auto lower = preset.name.toLowerCase();
    return lower.contains("drum") || lower.contains("kit") || lower.contains("perc")
        || lower.contains("beat");
}
int Sf2Bank::firstDrumPreset() const
{
    for (size_t i = 0; i < presetList.size(); ++i)
        if (isDrumPreset(presetList[i])) return (int) i;
    return -1;
}
bool Sf2Bank::load(const juce::File& file, juce::String& error)
{
    clear();
    if (! file.existsAsFile()) { error = "SoundFont file is missing"; return false; }
    if (file.getSize() > maxFileSize) { error = "SoundFont exceeds the 256 MiB preview limit"; return false; }
    juce::MemoryBlock block;
    if (! file.loadFileAsData(block)) { error = "Cannot read SoundFont"; return false; }
    const auto* bytes = (const juce::uint8*) block.getData();
    const auto size = (size_t) block.getSize();
    if (size < 12 || ! idIs(bytes, "RIFF") || ! idIs(bytes + 8, "sfbk"))
    {
        error = "Not a SoundFont 2 bank"; return false;
    }
    Span info, pdta, sdta;
    size_t position = 12;
    int guard = 0;
    while (position + 8 <= size && ++guard < 1024)
    {
        const auto* header = bytes + position;
        const auto chunkSize = (size_t) le32(header + 4);
        const size_t body = position + 8;
        if (chunkSize > size - body) { error = "SoundFont chunk exceeds the file"; return false; }
        if (idIs(header, "LIST") && chunkSize >= 4)
        {
            if (idIs(bytes + body, "pdta")) pdta = { bytes + body + 4, chunkSize - 4 };
            else if (idIs(bytes + body, "sdta")) sdta = { bytes + body + 4, chunkSize - 4 };
            else if (idIs(bytes + body, "INFO")) info = { bytes + body + 4, chunkSize - 4 };
        }
        position = body + chunkSize + (chunkSize & 1);
    }
    if (pdta.data == nullptr) { error = "SoundFont has no pdta chunk"; return false; }
    // INFO name and sdta PCM.
    {
        size_t p = 0;
        while (p + 8 <= info.size)
        {
            const auto chunkSize = (size_t) le32(info.data + p + 4);
            if (chunkSize > info.size - p - 8) break;
            if (idIs(info.data + p, "INAM"))
                bankName = readName(info.data + p + 8, chunkSize);
            p += 8 + chunkSize + (chunkSize & 1);
        }
    }
    if (sdta.data != nullptr)
    {
        size_t p = 0;
        while (p + 8 <= sdta.size)
        {
            const auto chunkSize = (size_t) le32(sdta.data + p + 4);
            if (chunkSize > sdta.size - p - 8) break;
            if (idIs(sdta.data + p, "smpl"))
            {
                const auto frames = chunkSize / 2;
                sampleData.resize(frames);
                for (size_t i = 0; i < frames; ++i)
                    sampleData[i] = (juce::int16) le16(sdta.data + p + 8 + i * 2);
                break;
            }
            p += 8 + chunkSize + (chunkSize & 1);
        }
    }
    Span phdr, pbag, pgen, pmod, inst, ibag, igen, imod, shdr;
    {
        size_t p = 0;
        while (p + 8 <= pdta.size)
        {
            const auto chunkSize = (size_t) le32(pdta.data + p + 4);
            if (chunkSize > pdta.size - p - 8) { error = "SoundFont pdta chunk is truncated"; return false; }
            const auto* id = pdta.data + p;
            const Span span { pdta.data + p + 8, chunkSize };
            if (idIs(id, "phdr")) phdr = span;
            else if (idIs(id, "pbag")) pbag = span;
            else if (idIs(id, "pgen")) pgen = span;
            else if (idIs(id, "pmod")) pmod = span;
            else if (idIs(id, "inst")) inst = span;
            else if (idIs(id, "ibag")) ibag = span;
            else if (idIs(id, "igen")) igen = span;
            else if (idIs(id, "imod")) imod = span;
            else if (idIs(id, "shdr")) shdr = span;
            p += 8 + chunkSize + (chunkSize & 1);
        }
    }
    if (phdr.size < 38 || shdr.size < 46 || inst.size < 22 || pbag.size < 4 || ibag.size < 4)
    {
        error = "SoundFont pdta is incomplete"; return false;
    }
    const auto sampleCount = (int) (shdr.size / 46) - 1;
    if (sampleCount <= 0) { error = "SoundFont has no samples"; return false; }
    if (sampleCount > maxSamples) { error = "SoundFont sample count is invalid"; return false; }
    for (int i = 0; i < sampleCount; ++i)
    {
        const auto* record = shdr.data + (size_t) i * 46;
        Sf2Sample sample;
        sample.name = readName(record, 20);
        sample.start = (int64_t) le32(record + 20);
        sample.end = (int64_t) le32(record + 24);
        sample.loopStart = (int64_t) le32(record + 28);
        sample.loopEnd = (int64_t) le32(record + 32);
        sample.sampleRate = (int) le32(record + 36);
        sample.originalPitch = record[40];
        sample.pitchCorrection = (int8_t) record[41];
        sample.sampleLink = le16(record + 42);
        sample.sampleType = le16(record + 44);
        if ((int64_t) sampleData.size() < sample.end) sample.end = (int64_t) sampleData.size();
        sampleList.push_back(std::move(sample));
    }
    // Helpers for SF2 2.01 articulation generators and modulators.
    // Raw integer generators are accumulated before conversion so preset-level additive offsets
    // apply strictly relative to the SF2 spec defaults (-12000 timecents ~= 1 ms).
    auto applyRawGen = [](Sf2RawArtic& r, int oper, juce::uint16 amount, bool additive)
    {
        const int sv = (int) signed16(amount);
        auto setOrAdd = [&](int& dst, bool* spec = nullptr)
        {
            if (spec != nullptr) *spec = true;
            if (additive) dst += sv;
            else dst = sv;
        };
        switch (oper)
        {
            case 5:  setOrAdd(r.modLfoToPitch); break;
            case 6:  setOrAdd(r.vibLfoToPitch); break;
            case 7:  setOrAdd(r.modEnvToPitch); break;
            case 8:  setOrAdd(r.filterFcCents, &r.filterSpecified); break;
            case 9:  setOrAdd(r.filterQCb, &r.filterSpecified); break;
            case 10: setOrAdd(r.modLfoToFilter); break;
            case 11: setOrAdd(r.modEnvToFilter); break;
            case 13: setOrAdd(r.modLfoToVolCb); break;
            case 21: setOrAdd(r.delayModLfo); break;
            case 22: setOrAdd(r.freqModLfo); break;
            case 23: setOrAdd(r.delayVibLfo); break;
            case 24: setOrAdd(r.freqVibLfo); break;
            case 25: setOrAdd(r.delayMod, &r.modEnvSpecified); break;
            case 26: setOrAdd(r.attackMod, &r.modEnvSpecified); break;
            case 27: setOrAdd(r.holdMod, &r.modEnvSpecified); break;
            case 28: setOrAdd(r.decayMod, &r.modEnvSpecified); break;
            case 29: setOrAdd(r.sustainModPermille, &r.modEnvSpecified); break;
            case 30: setOrAdd(r.releaseMod, &r.modEnvSpecified); break;
            case 33: setOrAdd(r.delayVol, &r.ampEnvSpecified); break;
            case 34: setOrAdd(r.attackVol, &r.ampEnvSpecified); break;
            case 35: setOrAdd(r.holdVol, &r.ampEnvSpecified); break;
            case 36: setOrAdd(r.decayVol, &r.ampEnvSpecified); break;
            case 37: setOrAdd(r.sustainVolCb, &r.ampEnvSpecified); break;
            case 38: setOrAdd(r.releaseVol, &r.ampEnvSpecified); break;
            case 56:
                if (additive) r.scaleTuning = juce::jlimit(0, 1200, r.scaleTuning + sv);
                else r.scaleTuning = juce::jlimit(0, 1200, sv);
                break;
            default: break;
        }
    };
    auto finalizeRawArtic = [](const Sf2RawArtic& r, InstrumentArticulation& a)
    {
        auto tcToSec = [](int tc, float floorAtDefault) noexcept
        {
            if (tc <= -12000) return floorAtDefault;
            return articulation_math::sf2TimecentsToSeconds(juce::jlimit(-12000, 8000, tc));
        };
        a.ampEnv.delaySec = tcToSec(r.delayVol, 0.0f);
        a.ampEnv.attackSec = tcToSec(r.attackVol, 0.001f);
        a.ampEnv.holdSec = tcToSec(r.holdVol, 0.0f);
        a.ampEnv.decaySec = tcToSec(r.decayVol, 0.0f);
        const int susVol = juce::jlimit(0, 1440, r.sustainVolCb);
        a.ampEnv.sustainLevel = susVol >= 1000 ? 0.0f : std::pow(10.0f, -((float) susVol * 0.1f) / 20.0f);
        a.ampEnv.releaseSec = r.releaseVol <= -12000
            ? 0.008f
            : std::max(0.005f, articulation_math::sf2TimecentsToSeconds(juce::jlimit(-12000, 8000, r.releaseVol)));
        a.ampEnv.specified = r.ampEnvSpecified;

        a.modEnv.delaySec = tcToSec(r.delayMod, 0.0f);
        a.modEnv.attackSec = tcToSec(r.attackMod, 0.001f);
        a.modEnv.holdSec = tcToSec(r.holdMod, 0.0f);
        a.modEnv.decaySec = tcToSec(r.decayMod, 0.0f);
        a.modEnv.sustainLevel = std::clamp(1.0f - (float) r.sustainModPermille / 1000.0f, 0.0f, 1.0f);
        a.modEnv.releaseSec = r.releaseMod <= -12000
            ? 0.008f
            : std::max(0.005f, articulation_math::sf2TimecentsToSeconds(juce::jlimit(-12000, 8000, r.releaseMod)));
        a.modEnv.specified = r.modEnvSpecified;

        a.filterCutoffHz = articulation_math::sf2CentsToHz(juce::jlimit(1500, 13500, r.filterFcCents));
        a.filterMode = (a.filterCutoffHz < 19500.0f) ? FilterMode::LowPass : FilterMode::Off;
        a.filterResonance = articulation_math::sf2FilterQToResonance(r.filterQCb);

        a.modLfoDelaySec = tcToSec(r.delayModLfo, 0.0f);
        a.modLfoFreqHz = std::clamp(8.176f * std::pow(2.0f, (float) juce::jlimit(-16000, 4500, r.freqModLfo) / 1200.0f), 0.01f, 50.0f);
        a.vibLfoDelaySec = tcToSec(r.delayVibLfo, 0.0f);
        a.vibLfoFreqHz = std::clamp(8.176f * std::pow(2.0f, (float) juce::jlimit(-16000, 4500, r.freqVibLfo) / 1200.0f), 0.01f, 50.0f);

        a.modLfoToPitchCents = (float) r.modLfoToPitch;
        a.vibLfoToPitchCents = (float) r.vibLfoToPitch;
        a.modEnvToPitchCents = (float) r.modEnvToPitch;
        a.modLfoToFilterCents = (float) r.modLfoToFilter;
        a.modEnvToFilterCents = (float) r.modEnvToFilter;
        a.modLfoToVolumeDb = (float) r.modLfoToVolCb * 0.1f;
        a.scaleTuningCents = juce::jlimit(0, 1200, r.scaleTuning);
    };
    auto applyModulators = [](InstrumentArticulation& a, const Span& modSpan, int start, int end)
    {
        for (int m = start; m < end; ++m)
        {
            if ((size_t) (m + 1) * 10 > modSpan.size) break;
            const auto* rec = modSpan.data + (size_t) m * 10;
            const int src = le16(rec);
            const int dst = le16(rec + 2);
            const int amt = (int) signed16(le16(rec + 4));
            const bool cc = (src & 0x80) != 0;
            const int index = src & 0x7f;
            if (cc && index == 1)
            {
                if (dst == 6 || dst == 5) a.modWheelToVibCents = (float) amt;
                else if (dst == 8) a.modWheelToFilterCents = (float) amt;
            }
            else if (! cc && index == 13)
            {
                if (dst == 6 || dst == 5) a.aftertouchToVibCents = (float) amt;
                else if (dst == 8) a.aftertouchToFilterCents = (float) amt;
                else if (dst == 48) a.aftertouchToGainDb = -(float) amt * 0.1f;
            }
            else if (! cc && index == 2)
            {
                if (dst == 8) a.velToFilterCents = (float) amt;
            }
        }
    };

    // Instrument zones (with SF2 global-zone inheritance).
    const int instrumentCount = (int) (inst.size / 22) - 1;
    if (instrumentCount <= 0 || instrumentCount > maxInstruments) { error = "SoundFont instrument count is invalid"; return false; }
    std::vector<std::vector<InstrumentZone>> instruments((size_t) instrumentCount);
    int totalZones = 0;
    for (int i = 0; i < instrumentCount; ++i)
    {
        const auto* record = inst.data + (size_t) i * 22;
        const int bagIndex = le16(record + 20);
        const int nextBag = le16(record + 22 + 20);
        Sf2Zone globalZone;
        Sf2RawArtic globalRaw;
        bool hasGlobalZone = false;
        for (int b = bagIndex; b < nextBag; ++b)
        {
            if ((size_t) (b + 1) * 4 > ibag.size) break;
            const int start = le16(ibag.data + (size_t) b * 4);
            const int end = (size_t) (b + 2) * 4 <= ibag.size ? le16(ibag.data + (size_t) (b + 1) * 4)
                                                               : (int) (igen.size / 4);
            const int modStart = le16(ibag.data + (size_t) b * 4 + 2);
            const int modEnd = (size_t) (b + 2) * 4 <= ibag.size ? le16(ibag.data + (size_t) (b + 1) * 4 + 2)
                                                                  : (int) (imod.size / 10);
            bool hasSampleOp = false;
            for (int g = start; g < end; ++g)
            {
                if ((size_t) (g + 1) * 4 > igen.size) break;
                if (le16(igen.data + (size_t) g * 4) == 53) { hasSampleOp = true; break; }
            }
            if (b == bagIndex && ! hasSampleOp && end > start)
            {
                hasGlobalZone = true;
                for (int g = start; g < end; ++g)
                {
                    if ((size_t) (g + 1) * 4 > igen.size) break;
                    const int oper = le16(igen.data + (size_t) g * 4);
                    const juce::uint16 amount = le16(igen.data + (size_t) g * 4 + 2);
                    switch (oper)
                    {
                        case 43: { auto r = keyRange(amount); globalZone.keyLow = r.low; globalZone.keyHigh = r.high; } break;
                        case 44: { auto r = keyRange(amount); globalZone.velocityLow = r.low; globalZone.velocityHigh = r.high; } break;
                        case 54: globalZone.loopMode = amount & 3; break;
                        case 57: globalZone.exclusiveClass = amount; break;
                        case 48: globalZone.attenuationDb = amount * 0.1; break;
                        case 17: globalZone.pan = juce::jlimit(-1.0, 1.0, (double) signed16(amount) / 500.0); break;
                        case 51: globalZone.tuningCents += signed16(amount); break;
                        case 52: globalZone.tuningCents += signed16(amount) * 100.0; break;
                        case 58: globalZone.rootKey = amount; break;
                        default: applyRawGen(globalRaw, oper, amount, false); break;
                    }
                }
                applyModulators(globalZone.articulation, imod, modStart, modEnd);
                continue;
            }
            Sf2Zone zone = hasGlobalZone ? globalZone : Sf2Zone {};
            Sf2RawArtic raw = hasGlobalZone ? globalRaw : Sf2RawArtic {};
            bool sampleSet = false, hasOverridingRoot = false;
            for (int g = start; g < end; ++g)
            {
                if ((size_t) (g + 1) * 4 > igen.size) break;
                const int oper = le16(igen.data + (size_t) g * 4);
                const juce::uint16 amount = le16(igen.data + (size_t) g * 4 + 2);
                switch (oper)
                {
                    case 43: { auto r = keyRange(amount); zone.keyLow = r.low; zone.keyHigh = r.high; } break;
                    case 44: { auto r = keyRange(amount); zone.velocityLow = r.low; zone.velocityHigh = r.high; } break;
                    case 53: zone.sampleIndex = amount; sampleSet = true; break;
                    case 54: zone.loopMode = amount & 3; break;
                    case 57: zone.exclusiveClass = amount; break;
                    case 48: zone.attenuationDb = amount * 0.1; break;
                    case 17: zone.pan = juce::jlimit(-1.0, 1.0, (double) signed16(amount) / 500.0); break;
                    case 51: zone.tuningCents += signed16(amount); break;
                    case 52: zone.tuningCents += signed16(amount) * 100.0; break;
                    case 58: zone.rootKey = amount; hasOverridingRoot = true; break;
                    default: applyRawGen(raw, oper, amount, false); break;
                }
            }
            applyModulators(zone.articulation, imod, modStart, modEnd);
            if (! sampleSet || zone.sampleIndex < 0 || zone.sampleIndex >= (int) sampleList.size()) continue;
            if (! hasOverridingRoot) zone.rootKey = sampleList[(size_t) zone.sampleIndex].originalPitch;
            zone.articulation.exclusiveClass = zone.exclusiveClass;
            zone.articulation.loopMode = zone.loopMode == 1 ? ZoneLoopMode::Continuous
                                       : (zone.loopMode == 3 ? ZoneLoopMode::Sustain : ZoneLoopMode::None);
            zone.rootKey = juce::jlimit(0, 127, zone.rootKey);
            zone.keyLow = juce::jlimit(0, 127, zone.keyLow);
            zone.keyHigh = juce::jlimit(0, 127, zone.keyHigh);
            if (zone.keyLow > zone.keyHigh) std::swap(zone.keyLow, zone.keyHigh);
            if (zone.velocityLow > zone.velocityHigh) std::swap(zone.velocityLow, zone.velocityHigh);
            instruments[(size_t) i].push_back({ zone, raw, true });
            if (++totalZones > maxZones) { error = "SoundFont has too many zones"; return false; }
        }
    }
    // Presets: intersect preset ranges with instrument zones and merge preset global/local generators.
    const int presetCount = (int) (phdr.size / 38) - 1;
    if (presetCount <= 0 || presetCount > maxPresets) { error = "SoundFont preset count is invalid"; return false; }
    for (int i = 0; i < presetCount; ++i)
    {
        const auto* record = phdr.data + (size_t) i * 38;
        Sf2Preset preset;
        preset.name = readName(record, 20);
        preset.program = le16(record + 20);
        preset.bank = le16(record + 22);
        const int bagIndex = le16(record + 24);
        const int nextBag = le16(record + 38 + 24);
        Range globalPresetKeys, globalPresetVel;
        bool hasGlobalPreset = false;
        double globalPresetAttn = 0.0, globalPresetTune = 0.0;
        int globalPresetModStart = 0, globalPresetModEnd = 0;
        std::vector<std::pair<int, juce::uint16>> globalPresetOps;
        for (int b = bagIndex; b < nextBag; ++b)
        {
            if ((size_t) (b + 1) * 4 > pbag.size) break;
            const int start = le16(pbag.data + (size_t) b * 4);
            const int end = (size_t) (b + 2) * 4 <= pbag.size ? le16(pbag.data + (size_t) (b + 1) * 4)
                                                               : (int) (pgen.size / 4);
            const int modStart = le16(pbag.data + (size_t) b * 4 + 2);
            const int modEnd = (size_t) (b + 2) * 4 <= pbag.size ? le16(pbag.data + (size_t) (b + 1) * 4 + 2)
                                                                  : (int) (pmod.size / 10);
            bool hasInstOp = false;
            for (int g = start; g < end; ++g)
            {
                if ((size_t) (g + 1) * 4 > pgen.size) break;
                if (le16(pgen.data + (size_t) g * 4) == 41) { hasInstOp = true; break; }
            }
            if (b == bagIndex && ! hasInstOp && end > start)
            {
                hasGlobalPreset = true;
                globalPresetModStart = modStart;
                globalPresetModEnd = modEnd;
                for (int g = start; g < end; ++g)
                {
                    if ((size_t) (g + 1) * 4 > pgen.size) break;
                    const int oper = le16(pgen.data + (size_t) g * 4);
                    const juce::uint16 amount = le16(pgen.data + (size_t) g * 4 + 2);
                    if (oper == 43) globalPresetKeys = keyRange(amount);
                    else if (oper == 44) globalPresetVel = keyRange(amount);
                    else if (oper == 48) globalPresetAttn += (double) signed16(amount) * 0.1;
                    else if (oper == 51) globalPresetTune += signed16(amount);
                    else if (oper == 52) globalPresetTune += signed16(amount) * 100.0;
                    else globalPresetOps.push_back({ oper, amount });
                }
                continue;
            }
            Range presetKeys = hasGlobalPreset ? globalPresetKeys : Range {};
            Range presetVelocity = hasGlobalPreset ? globalPresetVel : Range {};
            int instrumentIndex = -1;
            double presetAttn = hasGlobalPreset ? globalPresetAttn : 0.0;
            double presetTune = hasGlobalPreset ? globalPresetTune : 0.0;
            std::vector<std::pair<int, juce::uint16>> localPresetOps;
            for (int g = start; g < end; ++g)
            {
                if ((size_t) (g + 1) * 4 > pgen.size) break;
                const int oper = le16(pgen.data + (size_t) g * 4);
                const juce::uint16 amount = le16(pgen.data + (size_t) g * 4 + 2);
                if (oper == 41) instrumentIndex = amount;
                else if (oper == 43) presetKeys = keyRange(amount);
                else if (oper == 44) presetVelocity = keyRange(amount);
                else if (oper == 48) presetAttn += (double) signed16(amount) * 0.1;
                else if (oper == 51) presetTune += signed16(amount);
                else if (oper == 52) presetTune += signed16(amount) * 100.0;
                else localPresetOps.push_back({ oper, amount });
            }
            if (instrumentIndex < 0 || instrumentIndex >= (int) instruments.size()) continue;
            for (const auto& instrumentZone : instruments[(size_t) instrumentIndex])
            {
                auto zone = instrumentZone.zone;
                auto raw = instrumentZone.rawArtic;
                zone.keyLow = juce::jmax(zone.keyLow, presetKeys.low);
                zone.keyHigh = juce::jmin(zone.keyHigh, presetKeys.high);
                zone.velocityLow = juce::jmax(zone.velocityLow, presetVelocity.low);
                zone.velocityHigh = juce::jmin(zone.velocityHigh, presetVelocity.high);
                zone.attenuationDb += presetAttn;
                zone.tuningCents += presetTune;
                for (const auto& [op, amt] : globalPresetOps)
                    applyRawGen(raw, op, amt, true);
                for (const auto& [op, amt] : localPresetOps)
                    applyRawGen(raw, op, amt, true);
                finalizeRawArtic(raw, zone.articulation);
                if (hasGlobalPreset)
                    applyModulators(zone.articulation, pmod, globalPresetModStart, globalPresetModEnd);
                applyModulators(zone.articulation, pmod, modStart, modEnd);
                if (zone.articulation.filterMode != FilterMode::Off && zone.articulation.velToFilterCents == 0.0f)
                    zone.articulation.velToFilterCents = -2400.0f;
                if (zone.keyLow > zone.keyHigh || zone.velocityLow > zone.velocityHigh) continue;
                preset.zones.push_back(zone);
                if (preset.zones.size() > (size_t) maxZones) break;
            }
        }
        if (! preset.zones.empty()) presetList.push_back(std::move(preset));
    }
    if (presetList.empty()) { error = "SoundFont has no playable presets"; return false; }
    loaded = true;
    return true;
}
std::vector<SampleDescriptor> Sf2Bank::usedSamples(int presetIndex, juce::String& error) const
{
    error.clear();
    std::vector<SampleDescriptor> result;
    if (! loaded) { error = "SoundFont is not loaded"; return result; }
    if (presetIndex < 0 || presetIndex >= (int) presetList.size())
    {
        error = "SoundFont preset index is out of range";
        return result;
    }
    for (const auto& zone : presetList[(size_t) presetIndex].zones)
    {
        if (zone.sampleIndex < 0) continue;
        const auto resolved = resolveSample(sampleList, sampleData, zone.sampleIndex);
        const int canonical = resolved.left >= 0 ? resolved.left : zone.sampleIndex;
        auto found = std::find_if(result.begin(), result.end(),
            [canonical] (const SampleDescriptor& d) { return d.id == canonical; });
        if (found == result.end())
        {
            SampleDescriptor descriptor;
            descriptor.id = canonical;
            if (canonical >= 0 && canonical < (int) sampleList.size())
                descriptor.name = sampleList[(size_t) canonical].name;
            descriptor.error = resolved.error;
            if (resolved.error.isEmpty())
            {
                descriptor.sampleRate = resolved.rate;
                descriptor.channels = resolved.channels;
                descriptor.frameCount = resolved.frames;
                descriptor.loopStart = resolved.loopStart;
                descriptor.loopEnd = resolved.loopEnd;
                descriptor.looping = resolved.looping;
            }
            result.push_back(std::move(descriptor));
            found = result.end() - 1;
        }
        found->zones.push_back({ zone.keyLow, zone.keyHigh, zone.velocityLow, zone.velocityHigh });
    }
    return result;
}
SampleAudioPtr Sf2Bank::sampleAudio(SampleId id, juce::String& error) const
{
    error.clear();
    if (! loaded) { error = "SoundFont is not loaded"; return {}; }
    const auto resolved = resolveSample(sampleList, sampleData, id);
    if (! resolved.error.isEmpty()) { error = resolved.error; return {}; }
    auto audio = std::make_shared<SampleAudio>();
    audio->sampleRate = resolved.rate;
    audio->channels = resolved.channels;
    audio->bitsPerSample = 16;
    audio->floatingPoint = false;
    audio->frames = resolved.frames;
    audio->left.resize((size_t) resolved.frames);
    for (int64_t i = 0; i < resolved.frames; ++i)
        audio->left[(size_t) i] = (float) sampleData[(size_t) (resolved.start + i)] / 32768.0f;
    if (resolved.channels > 1)
    {
        audio->right.resize((size_t) resolved.frames);
        const int64_t rightStart = sampleList[(size_t) resolved.right].start;
        for (int64_t i = 0; i < resolved.frames; ++i)
            audio->right[(size_t) i] = (float) sampleData[(size_t) (rightStart + i)] / 32768.0f;
    }
    return audio;
}
} // namespace sonicator
