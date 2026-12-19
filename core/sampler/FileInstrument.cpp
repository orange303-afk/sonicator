#include "FileInstrument.h"
#include "core/akai/AkpInstrument.h"
#include "core/audio/SonicatorFormats.h"
#include "core/kurzweil/KrzInstrument.h"
#include "core/mpc/MpcInstrument.h"
#include "core/reason/SxtInstrument.h"
#include "core/sfz/SfzInstrument.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <zlib.h>
namespace sonicator {
namespace {
constexpr int64_t maxInstrumentFileSize = 64 * 1024 * 1024;
constexpr int64_t maxDecodedBytes = 256 * 1024 * 1024;
constexpr int maxSources = 4096;
constexpr int maxZones = 65536;
constexpr int maxNestedFiles = 20000;
constexpr int maxSearchDepth = 4;
struct ParsedZone
{
    ExternalZone zone;
    int sampleRef = -1;
    int groupIndex = -1;
};
struct ParsedInstrument
{
    juce::String name;
    std::vector<juce::String> sampleDirectories, sampleNames;
    std::vector<ParsedZone> zones;
    juce::StringArray warnings;
};
juce::uint16 le16(const juce::uint8* p) { return (juce::uint16) (p[0] | (p[1] << 8)); }
juce::uint32 le32(const juce::uint8* p)
{
    return (juce::uint32) p[0] | ((juce::uint32) p[1] << 8)
         | ((juce::uint32) p[2] << 16) | ((juce::uint32) p[3] << 24);
}
juce::String readFixedString(const juce::uint8* data, int maxLength)
{
    int length = 0;
    while (length < maxLength && data[length] != 0) ++length;
    return juce::String::fromUTF8((const char*) data, length).trim();
}
juce::String normaliseSeparators(juce::String value)
{
    value = value.replaceCharacter('\\', '/').replaceCharacter(':', '/');
    while (value.contains("//")) value = value.replace("//", "/");
    return value;
}
bool decodeZlib(const juce::uint8* data, size_t size, std::vector<juce::uint8>& output)
{
    for (size_t start = 0; start + 2 < size && start < 1024; ++start)
    {
        const auto second = data[start + 1];
        if (data[start] != 0x78 || (second != 0x01 && second != 0x9c && second != 0xda)) continue;
        z_stream stream {};
        stream.next_in = const_cast<Bytef*>(data + start);
        stream.avail_in = (uInt) juce::jmin<size_t>(size - start, 0x7fffffffu);
        if (inflateInit(&stream) != Z_OK) continue;
        std::vector<juce::uint8> buffer(1 << 20);
        int status = Z_OK;
        int64_t total = 0;
        while (status == Z_OK)
        {
            stream.next_out = buffer.data();
            stream.avail_out = (uInt) buffer.size();
            status = inflate(&stream, Z_NO_FLUSH);
            const auto produced = (int64_t) buffer.size() - stream.avail_out;
            total += produced;
            if (total > maxInstrumentFileSize) { status = Z_MEM_ERROR; break; }
            output.insert(output.end(), buffer.begin(), buffer.begin() + produced);
        }
        inflateEnd(&stream);
        if (status == Z_STREAM_END) return true;
        output.clear();
    }
    return false;
}
// Resolves a stored sample path without writing anything. Tries an absolute path, the stored
// relative path, suffixes of the stored path under the instrument folder and its parents, then a
// bounded basename search below the instrument folder. Two basename matches are an error.
juce::File resolveSample(const juce::File& instrumentFile, const juce::String& storedDirectory,
                         const juce::String& fileName, juce::String& error)
{
    const auto directory = normaliseSeparators(storedDirectory).trimCharactersAtEnd("/");
    juce::StringArray segments;
    segments.addTokens(directory, "/", "");
    segments.removeEmptyStrings();
    auto instrumentDir = instrumentFile.getParentDirectory();
    auto check = [&] (const juce::File& candidate) { return candidate.existsAsFile() ? candidate : juce::File(); };
    if (directory.startsWith("/"))
    {
        if (auto found = check(juce::File(directory + "/" + fileName)); found != juce::File()) return found;
    }
    if (directory.isNotEmpty())
        if (auto found = check(instrumentDir.getChildFile(directory).getChildFile(fileName)); found != juce::File())
            return found;
    auto ancestor = instrumentDir;
    for (int depth = 0; depth < 5 && ancestor != juce::File(); ++depth)
    {
        for (int first = 0; first < segments.size(); ++first)
        {
            juce::File candidate = ancestor;
            for (int i = first; i < segments.size(); ++i) candidate = candidate.getChildFile(segments[i]);
            candidate = candidate.getChildFile(fileName);
            if (auto found = check(candidate); found != juce::File()) return found;
        }
        if (auto found = check(ancestor.getChildFile(fileName)); found != juce::File()) return found;
        const auto parent = ancestor.getParentDirectory();
        if (parent == ancestor) break;
        ancestor = parent;
    }
    std::vector<juce::File> matches;
    int visited = 0;
    std::function<void(const juce::File&, int)> search = [&](const juce::File& folder, int depth)
    {
        if (depth > maxSearchDepth || visited > maxNestedFiles) return;
        for (const auto& entry : juce::RangedDirectoryIterator(folder, false, "*",
                                                               juce::File::findFilesAndDirectories))
        {
            if (++visited > maxNestedFiles) return;
            const auto child = entry.getFile();
            if (child.isDirectory()) search(child, depth + 1);
            else if (child.getFileName().equalsIgnoreCase(fileName)) matches.push_back(child);
        }
    };
    search(instrumentDir, 0);
    if (matches.size() == 1) return matches.front();
    if (matches.size() > 1) { error = "Ambiguous sample name: " + fileName; return {}; }
    error = "Cannot resolve sample: " + fileName;
    return {};
}
SampleAudioPtr decodeAudio(const juce::File& file, juce::AudioFormatManager& formats,
                           int64_t& decodedBytes, juce::String& error)
{
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
    if (reader == nullptr) { error = "Cannot decode sample: " + file.getFileName(); return {}; }
    if (! (reader->sampleRate > 0) || ! std::isfinite(reader->sampleRate))
    { error = "Sample has an invalid rate: " + file.getFileName(); return {}; }
    if (reader->numChannels < 1 || reader->numChannels > 2)
    { error = "Sample must be mono or stereo: " + file.getFileName(); return {}; }
    if (reader->lengthInSamples <= 0 || reader->lengthInSamples > (int64_t) INT_MAX)
    { error = "Sample has no usable frames: " + file.getFileName(); return {}; }
    const auto bytes = (int64_t) reader->lengthInSamples * (int64_t) reader->numChannels * 4;
    if (decodedBytes + bytes > maxDecodedBytes)
    { error = "Instrument exceeds the 256 MiB decoded sample limit"; return {}; }
    juce::AudioBuffer<float> buffer((int) reader->numChannels, (int) reader->lengthInSamples);
    if (! reader->read(&buffer, 0, (int) reader->lengthInSamples, 0, true, true))
    { error = "Cannot read sample: " + file.getFileName(); return {}; }
    auto audio = std::make_shared<SampleAudio>();
    audio->sampleRate = (int) std::lround(reader->sampleRate);
    audio->channels = (int) reader->numChannels;
    audio->bitsPerSample = reader->bitsPerSample;
    audio->floatingPoint = reader->usesFloatingPointData;
    audio->frames = reader->lengthInSamples;
    audio->left.resize((size_t) audio->frames);
    for (int64_t i = 0; i < audio->frames; ++i)
    {
        const float value = buffer.getSample(0, (int) i);
        audio->left[(size_t) i] = std::isfinite(value) ? value : 0.0f;
    }
    if (audio->channels > 1)
    {
        audio->right.resize((size_t) audio->frames);
        for (int64_t i = 0; i < audio->frames; ++i)
        {
            const float value = buffer.getSample(1, (int) i);
            audio->right[(size_t) i] = std::isfinite(value) ? value : 0.0f;
        }
    }
    decodedBytes += bytes;
    return audio;
}
bool readExs(const juce::File& file, ParsedInstrument& parsed, juce::String& error)
{
    if (file.getSize() <= 84 || file.getSize() > maxInstrumentFileSize)
    { error = "EXS24 file has an invalid size"; return false; }
    juce::MemoryBlock block;
    if (! file.loadFileAsData(block)) { error = "Cannot read EXS24 file"; return false; }
    const auto* bytes = (const juce::uint8*) block.getData();
    const auto size = (size_t) block.getSize();
    const bool isTbos = std::memcmp(bytes + 16, "TBOS", 4) == 0;
    const bool isJbos = std::memcmp(bytes + 16, "JBOS", 4) == 0;
    if (bytes[0] != 1 || bytes[1] != 1 || (! isTbos && ! isJbos))
    { error = "Not a supported EXS24 instrument"; return false; }
    const bool bigEndian = isJbos;
    auto readU16 = [bigEndian](const juce::uint8* p) noexcept -> juce::uint16
    {
        return bigEndian ? (juce::uint16) ((p[0] << 8) | p[1])
                         : (juce::uint16) (p[0] | (p[1] << 8));
    };
    auto readI16 = [&](const juce::uint8* p) noexcept -> int
    {
        return (int) (int16_t) readU16(p);
    };
    auto readU32 = [bigEndian](const juce::uint8* p) noexcept -> juce::uint32
    {
        if (bigEndian)
            return ((juce::uint32) p[0] << 24) | ((juce::uint32) p[1] << 16)
                 | ((juce::uint32) p[2] << 8) | (juce::uint32) p[3];
        return (juce::uint32) p[0] | ((juce::uint32) p[1] << 8)
             | ((juce::uint32) p[2] << 16) | ((juce::uint32) p[3] << 24);
    };
    auto exsTimeToSec = [](int raw) noexcept -> float
    {
        const float n = std::clamp((float) raw, 0.0f, 127.0f) / 127.0f;
        return 10.0f * n * n * n * n;
    };

    struct ExsGroup
    {
        int volumeDb = 0;
        double pan = 0.0;
        int exclusiveClass = 0;
        int cutoffOffset = 0;
        int resoOffset = 0;
        int env1AttackOffset = 0;
        int env1DecayOffset = 0;
        int env1SustainOffset = 0;
        int env1ReleaseOffset = 0;
    };

    std::map<int, int> sampleByIndex;
    std::vector<ExsGroup> groups;
    std::map<int, int> params;
    ParsedInstrument instrument;
    size_t position = 0;
    int blockCount = 0;
    while (position + 84 <= size)
    {
        if (++blockCount > 100000) { error = "EXS24 has too many blocks"; return false; }
        const auto* header = bytes + position;
        const auto payloadSize = bigEndian
            ? (size_t) (((header[4] & 0x7f) << 8) | header[5])
            : (size_t) (header[4] | ((header[5] & 0x7f) << 8));
        if (payloadSize > size - position - 84) { error = "EXS24 block exceeds the file"; return false; }
        const auto marker = header[3] & 0x0f;
        const auto* payload = header + 84;
        const auto name = readFixedString(header + 20, 64);
        if (marker == 0)
        {
            if (instrument.name.isEmpty() && name.isNotEmpty() && name != "(null)")
                instrument.name = name;
        }
        else if (marker == 1)
        {
            if (payloadSize < 96) { error = "EXS24 zone block is truncated"; return false; }
            ParsedZone pz;
            auto& zone = pz.zone;
            const auto flags = payload[0];
            const bool oneshot = (flags & 1) != 0;
            if ((flags & 4) != 0) instrument.warnings.add("EXS24 reverse zone plays forward");
            zone.keyLow = payload[6]; zone.keyHigh = payload[7];
            zone.velocityLow = payload[9]; zone.velocityHigh = payload[10];
            zone.rootKey = payload[1];
            zone.tuningCents = (double) (int8_t) payload[2];
            zone.pan = (double) (int8_t) payload[3] / 64.0;
            zone.attenuationDb = -(double) (int8_t) payload[4];
            zone.end = (int64_t) readU32(payload + 16);
            zone.start = (int64_t) readU32(payload + 20);
            zone.loopEnd = (int64_t) readU32(payload + 24);
            zone.loopStart = (int64_t) readU32(payload + 28);
            // Byte 33 carries the loop options; bit 0 is loop-on in the files checked here.
            const bool loopOn = payloadSize > 33 && (payload[33] & 1) != 0;
            zone.looping = loopOn && zone.loopEnd > zone.loopStart;
            zone.oneShot = oneshot;
            // Older 96-byte zones end with the sample index; 100+ add a group index first.
            if (payloadSize >= 100)
            {
                pz.groupIndex = (int) (int32_t) readU32(payload + 88);
                pz.sampleRef = (int) readU32(payload + 92);
            }
            else
            {
                pz.sampleRef = (int) readU32(payload + 88);
            }
            if (zone.keyLow > zone.keyHigh) std::swap(zone.keyLow, zone.keyHigh);
            if (zone.velocityLow > zone.velocityHigh) std::swap(zone.velocityLow, zone.velocityHigh);
            instrument.zones.push_back(pz);
        }
        else if (marker == 2)
        {
            if (payloadSize >= 8)
            {
                ExsGroup grp;
                grp.volumeDb = (int) (int8_t) payload[0];
                grp.pan = (double) (int8_t) payload[1] / 64.0;
                grp.exclusiveClass = payload[4];
                if (payloadSize > 41) grp.cutoffOffset = (int) (int8_t) payload[41];
                if (payloadSize > 43) grp.resoOffset = (int) (int8_t) payload[43];
                if (payloadSize >= 60) grp.env1AttackOffset = (int) (int32_t) readU32(payload + 56);
                if (payloadSize >= 64) grp.env1DecayOffset = (int) (int32_t) readU32(payload + 60);
                if (payloadSize >= 68) grp.env1SustainOffset = (int) (int32_t) readU32(payload + 64);
                if (payloadSize >= 72) grp.env1ReleaseOffset = (int) (int32_t) readU32(payload + 68);
                groups.push_back(grp);
            }
        }
        else if (marker == 3)
        {
            if (payloadSize < 336) { error = "EXS24 sample block is truncated"; return false; }
            const auto fileName = name.isNotEmpty() ? name
                : (payloadSize >= 592 ? readFixedString(payload + 336, 256) : juce::String());
            instrument.sampleDirectories.push_back(readFixedString(payload + 80, 256));
            instrument.sampleNames.push_back(fileName);
            // EXS sample references use the sample-block order. Some writers leave the
            // block header index at zero, so the header index is not a usable key.
            sampleByIndex[(int) instrument.sampleNames.size() - 1] = (int) instrument.sampleNames.size() - 1;
        }
        else if (marker == 4 && payloadSize >= 4)
        {
            const size_t paramCount = (size_t) readU32(payload);
            const size_t oldBytes = paramCount * 3;
            if (paramCount <= 4096 && 4 + oldBytes <= payloadSize)
            {
                for (size_t i = 0; i < paramCount; ++i)
                {
                    const int id = (int) payload[4 + i];
                    if (id != 0)
                        params[id] = readI16(payload + 4 + paramCount + 2 * i);
                }
                const size_t extOff = 4 + oldBytes;
                if (extOff + 4 <= payloadSize)
                {
                    const size_t extCount = (size_t) readU32(payload + extOff);
                    if (extCount <= 4096 && extOff + 4 + extCount * 4 <= payloadSize)
                    {
                        for (size_t i = 0; i < extCount; ++i)
                        {
                            const auto* ep = payload + extOff + 4 + i * 4;
                            const int id = (int) readU16(ep);
                            const int val = (int) readU16(ep + 2);
                            if (id != 0)
                                params[id] = val;
                        }
                    }
                }
            }
        }
        position += 84 + payloadSize;
    }
    if (instrument.name.isEmpty()) instrument.name = file.getFileNameWithoutExtension();
    if (instrument.zones.empty()) { error = "EXS24 instrument has no zones"; return false; }

    auto hasParam = [&](int id) { return params.find(id) != params.end(); };
    auto getParam = [&](int id, int fallback)
    {
        auto it = params.find(id);
        return it != params.end() ? it->second : fallback;
    };

    const bool hasEnv1 = hasParam(0x16d) || hasParam(0x52) || hasParam(0x58)
                      || hasParam(0x54) || hasParam(0x51) || hasParam(0x55);
    const bool hasEnv2 = hasParam(0x16c) || hasParam(0x4c) || hasParam(0x38)
                      || hasParam(0x4e) || hasParam(0x4f) || hasParam(0x50);
    const int baseEnv1Delay = getParam(0x16d, 0);
    const int baseEnv1Atk = getParam(0x52, 0);
    const int baseEnv1Hold = getParam(0x58, 0);
    const int baseEnv1Dec = getParam(0x54, 0);
    const int baseEnv1Sus = getParam(0x51, 127);
    const int baseEnv1Rel = getParam(0x55, 0);

    InstrumentArticulation globalArtic;
    if (hasEnv1)
    {
        globalArtic.ampEnv.specified = true;
        globalArtic.ampEnv.delaySec = exsTimeToSec(baseEnv1Delay);
        globalArtic.ampEnv.attackSec = std::max(0.0005f, exsTimeToSec(baseEnv1Atk));
        globalArtic.ampEnv.holdSec = exsTimeToSec(baseEnv1Hold);
        globalArtic.ampEnv.decaySec = exsTimeToSec(baseEnv1Dec);
        globalArtic.ampEnv.sustainLevel = std::clamp((float) baseEnv1Sus / 127.0f, 0.0f, 1.0f);
        globalArtic.ampEnv.releaseSec = std::max(0.005f, exsTimeToSec(baseEnv1Rel));
    }
    if (hasParam(0x5a))
        globalArtic.velToAmp = std::clamp((float) getParam(0x5a, -60) / -60.0f, 0.0f, 1.0f);
    if (hasEnv2)
    {
        globalArtic.modEnv.specified = true;
        globalArtic.modEnv.delaySec = exsTimeToSec(getParam(0x16c, 0));
        globalArtic.modEnv.attackSec = std::max(0.0005f, exsTimeToSec(getParam(0x4c, 0)));
        globalArtic.modEnv.holdSec = exsTimeToSec(getParam(0x38, 0));
        globalArtic.modEnv.decaySec = exsTimeToSec(getParam(0x4e, 0));
        globalArtic.modEnv.sustainLevel = std::clamp((float) getParam(0x4f, 127) / 127.0f, 0.0f, 1.0f);
        globalArtic.modEnv.releaseSec = std::max(0.005f, exsTimeToSec(getParam(0x50, 0)));
    }
    const bool filterOn = getParam(0x2c, 0) > 0;
    const int baseCutoff = getParam(0x1e, 1000);
    const int baseReso = getParam(0x1d, 0);
    if (filterOn)
    {
        const int ftype = getParam(0xf3, 0);
        globalArtic.filterMode = (ftype == 4) ? FilterMode::HighPass
                               : (ftype == 5) ? FilterMode::BandPass
                                              : FilterMode::LowPass;
        globalArtic.filterCutoffHz = 20.0f * std::pow(1000.0f, std::clamp((float) baseCutoff, 0.0f, 1000.0f) / 1000.0f);
        globalArtic.filterResonance = std::clamp((float) baseReso / 1000.0f * 0.9f, 0.0f, 0.9f);
        if (hasParam(0x2e))
            globalArtic.filterKeyTrack = std::clamp((float) getParam(0x2e, 0) / 1000.0f, 0.0f, 1.0f);
    }
    if (hasParam(0x03))
        globalArtic.pitchBendRangeSemitones = (float) std::clamp(getParam(0x03, 2), 1, 24);

    for (auto& pz : instrument.zones)
    {
        pz.zone.articulation = globalArtic;
        if (pz.groupIndex >= 0 && pz.groupIndex < (int) groups.size())
        {
            const auto& grp = groups[(size_t) pz.groupIndex];
            pz.zone.attenuationDb -= (double) grp.volumeDb;
            pz.zone.pan = juce::jlimit(-1.0, 1.0, pz.zone.pan + grp.pan);
            if (grp.exclusiveClass > 0)
                pz.zone.articulation.exclusiveClass = grp.exclusiveClass;
            if (hasEnv1 || grp.env1AttackOffset != 0 || grp.env1DecayOffset != 0
                || grp.env1SustainOffset != 0 || grp.env1ReleaseOffset != 0)
            {
                pz.zone.articulation.ampEnv.specified = true;
                pz.zone.articulation.ampEnv.attackSec = std::max(0.0005f, exsTimeToSec(std::clamp(baseEnv1Atk + grp.env1AttackOffset, 0, 127)));
                pz.zone.articulation.ampEnv.decaySec = exsTimeToSec(std::clamp(baseEnv1Dec + grp.env1DecayOffset, 0, 127));
                pz.zone.articulation.ampEnv.sustainLevel = std::clamp((float) (baseEnv1Sus + grp.env1SustainOffset) / 127.0f, 0.0f, 1.0f);
                pz.zone.articulation.ampEnv.releaseSec = std::max(0.005f, exsTimeToSec(std::clamp(baseEnv1Rel + grp.env1ReleaseOffset, 0, 127)));
            }
            if (filterOn && (grp.cutoffOffset != 0 || grp.resoOffset != 0))
            {
                const float c = std::clamp((float) baseCutoff + (float) grp.cutoffOffset * 8.0f, 0.0f, 1000.0f);
                const float r = std::clamp((float) baseReso + (float) grp.resoOffset * 8.0f, 0.0f, 1000.0f);
                pz.zone.articulation.filterCutoffHz = 20.0f * std::pow(1000.0f, c / 1000.0f);
                pz.zone.articulation.filterResonance = std::clamp(r / 1000.0f * 0.9f, 0.0f, 0.9f);
            }
        }
        const auto found = sampleByIndex.find(pz.sampleRef);
        if (found == sampleByIndex.end())
        {
            instrument.warnings.add("EXS24 zone references a missing sample block");
            pz.sampleRef = -1;
        }
        else pz.sampleRef = found->second;
    }
    parsed = std::move(instrument);
    return true;
}
juce::String decodeNkiPath(const juce::String& raw)
{
    if (! raw.startsWith("@")) return normaliseSeparators(raw);
    juce::String out;
    int i = 1;
    while (i < raw.length())
    {
        const auto c = raw[i];
        if (c == 'b') { out << "../"; ++i; }
        else if (c == 'd' && i + 4 < raw.length())
        {
            const int available = raw.length() - i - 4;
            const int length = juce::jlimit(0, available, raw.substring(i + 1, i + 4).getIntValue());
            out << raw.substring(i + 4, i + 4 + length) << "/";
            i += 4 + length;
        }
        else if (c == 'F' && i + 12 < raw.length())
        {
            const auto code = raw.substring(i + 2, i + 12);
            const int available = raw.length() - i - 12;
            int length = code.substring(4, 7).getIntValue();
            if (length <= 0) length = available;
            length = juce::jlimit(0, available, length);
            out << raw.substring(i + 12, i + 12 + length);
            i += 12 + length;
        }
        else { out << c; ++i; }
    }
    return out;
}
bool readNki(const juce::File& file, ParsedInstrument& parsed, juce::String& error)
{
    if (file.getSize() <= 16 || file.getSize() > maxInstrumentFileSize)
    { error = "NKI file has an invalid size"; return false; }
    juce::MemoryBlock block;
    if (! file.loadFileAsData(block)) { error = "Cannot read NKI file"; return false; }
    const auto* bytes = (const juce::uint8*) block.getData();
    const auto size = (size_t) block.getSize();
    const auto magic = le32(bytes);
    if (magic == 0x4e205c2fu)
    { error = "NI file container NKI is unsupported by the built-in reader"; return false; }
    std::vector<juce::uint8> xml;
    if (! decodeZlib(bytes, size, xml))
    { error = "Unsupported NKI container (no readable XML payload)"; return false; }
    auto document = juce::XmlDocument::parse(juce::String::fromUTF8((const char*) xml.data(), (int) xml.size()));
    if (document == nullptr) { error = "NKI XML payload is malformed"; return false; }
    const auto rootName = document->getTagName();
    const bool k2 = rootName == "K2_Container";
    const bool niss = rootName == "NiSS_Program";
    if (! k2 && ! niss) { error = "Unsupported NKI XML root: " + rootName; return false; }
    ParsedInstrument instrument;
    instrument.name = document->getStringAttribute("name", file.getFileNameWithoutExtension());
    if (k2)
        if (const auto* programs = document->getChildByName("Programs"))
            if (const auto* program = programs->getChildByName("K2_Program"))
            {
                const auto programName = program->getStringAttribute("name");
                if (programName.isNotEmpty() && (instrument.name.isEmpty() || instrument.name == "(null)"))
                    instrument.name = programName;
            }
    auto readValueMap = [](const juce::XmlElement& el)
    {
        std::map<juce::String, juce::String> values;
        auto collect = [&](const juce::XmlElement& container)
        {
            for (int i = 0; i < container.getNumChildElements(); ++i)
            {
                const auto* v = container.getChildElement(i);
                if (v != nullptr && v->hasTagName("V"))
                    values[v->getStringAttribute("name")] = v->getStringAttribute("value");
            }
        };
        collect(el);
        if (const auto* params = el.getChildByName("Parameters"))
            collect(*params);
        return values;
    };

    struct NkiGroupData
    {
        InstrumentArticulation artic;
        double volumeDb = 0.0;
        double pan = 0.0;
        double tuningCents = 0.0;
        bool oneShot = false;
    };
    std::map<int, NkiGroupData> groups;
    int nextGroupSeq = 0;

    std::function<void(const juce::XmlElement&)> visitGroups = [&](const juce::XmlElement& element)
    {
        if (element.hasTagName("K2_Group") || element.hasTagName("NiSS_Group"))
        {
            const int gIdx = element.hasAttribute("index") ? element.getIntAttribute("index") : nextGroupSeq;
            nextGroupSeq = std::max(nextGroupSeq + 1, gIdx + 1);
            NkiGroupData gd;
            const auto gVals = readValueMap(element);
            if (auto it = gVals.find("voiceGroup"); it != gVals.end())
                gd.artic.exclusiveClass = juce::jmax(0, it->second.getIntValue());
            if (auto it = gVals.find("pan"); it != gVals.end())
                gd.pan = juce::jlimit(-1.0, 1.0, it->second.getDoubleValue());
            if (auto it = gVals.find("volume"); it != gVals.end())
            {
                const double v = it->second.getDoubleValue();
                if (v > 0.0001) gd.volumeDb = 20.0 * std::log10(v);
                else if (v <= 0.0001) gd.volumeDb = -60.0;
            }
            if (auto it = gVals.find("tune"); it != gVals.end())
            {
                const double t = it->second.getDoubleValue();
                if (t > 0.0 && std::abs(t - 1.0) > 1e-9)
                    gd.tuningCents = 1200.0 * std::log2(t);
            }

            // Internal modulators: AHDSR / AHD / DBD envelopes targeting volume / filterCutoff / pitch
            if (const auto* intMods = element.getChildByName("IntModulators"))
            {
                for (int i = 0; i < intMods->getNumChildElements(); ++i)
                {
                    const auto* mod = intMods->getChildElement(i);
                    if (mod == nullptr || (! mod->hasTagName("K2_IntMod") && ! mod->hasTagName("NiSS_IntMod")))
                        continue;
                    const auto modVals = readValueMap(*mod);
                    if (auto bp = modVals.find("bypass"); bp != modVals.end() && bp->second.equalsIgnoreCase("yes"))
                        continue;

                    juce::String target;
                    double intensity = 1.0;
                    if (const auto* targets = mod->getChildByName("Targets"))
                    {
                        if (const auto* tgt = targets->getChildByName("Target"))
                        {
                            const auto tv = readValueMap(*tgt);
                            if (auto it = tv.find("target"); it != tv.end()) target = it->second;
                            if (auto it = tv.find("intensity"); it != tv.end()) intensity = it->second.getDoubleValue();
                        }
                    }
                    else
                    {
                        if (auto it = modVals.find("target"); it != modVals.end()) target = it->second;
                        if (auto it = modVals.find("intensity"); it != modVals.end()) intensity = it->second.getDoubleValue();
                    }

                    const auto* envEl = mod->getChildByName("Envelope");
                    if (envEl == nullptr || target.isEmpty()) continue;
                    const auto envType = envEl->getStringAttribute("type").toLowerCase();
                    const auto ev = readValueMap(*envEl);
                    auto envNum = [&](const char* key, float fb)
                    {
                        auto it = ev.find(key);
                        return it != ev.end() ? (float) it->second.getDoubleValue() : fb;
                    };

                    AhdsrEnvelope env;
                    bool parsedEnv = false;
                    if (envType == "ahdsr" || envType == "ahd")
                    {
                        env.specified = true;
                        env.attackSec = std::max(0.0005f, envNum("attack", 0.0f) * 0.001f);
                        env.holdSec = std::max(0.0f, envNum("hold", 0.0f) * 0.001f);
                        env.decaySec = std::max(0.0f, envNum("decay", 0.0f) * 0.001f);
                        if (envType == "ahdsr")
                        {
                            env.sustainLevel = std::clamp(envNum("sustain", 1.0f), 0.0f, 1.0f);
                            env.releaseSec = std::max(0.005f, envNum("release", 40.0f) * 0.001f);
                        }
                        else
                        {
                            env.sustainLevel = 0.0f;
                            env.releaseSec = 0.01f;
                        }
                        if (auto it = ev.find("noteOffLessMode"); it != ev.end() && it->second.equalsIgnoreCase("yes")
                            && target == "volume")
                            gd.oneShot = true;
                        parsedEnv = true;
                    }
                    else if (envType == "dbd")
                    {
                        const float d1 = std::max(0.0f, envNum("decay1", 0.0f) * 0.001f);
                        const float brk = envNum("break", 0.0f);
                        const float d2 = std::max(0.0f, envNum("decay2", 0.0f) * 0.001f);
                        env.specified = true;
                        env.attackSec = 0.0005f;
                        env.holdSec = 0.0f;
                        env.decaySec = (brk == 0.0f) ? d1 : (d1 + d2);
                        env.sustainLevel = 0.0f;
                        env.releaseSec = 0.01f;
                        parsedEnv = true;
                    }

                    if (! parsedEnv) continue;
                    if (target == "volume")
                    {
                        gd.artic.ampEnv = env;
                    }
                    else if (target == "filterCutoff")
                    {
                        gd.artic.modEnv = env;
                        gd.artic.modEnvToFilterCents = (float) (intensity * 4800.0);
                    }
                    else if (target == "pitch")
                    {
                        gd.artic.modEnv = env;
                        gd.artic.modEnvToPitchCents = (float) (intensity * 1200.0);
                    }
                }
            }

            // Group filter (Kontakt 1 <Filter> or Kontakt 2 <GroupInsertFX>/<K2_Effect>)
            auto applyFilterEl = [&](const juce::XmlElement& fx)
            {
                const auto fv = readValueMap(fx);
                if (auto bp = fv.find("bypass"); bp != fv.end() && bp->second.equalsIgnoreCase("yes"))
                    return;
                const auto fType = (fx.getStringAttribute("type").isNotEmpty()
                                        ? fx.getStringAttribute("type")
                                        : (fv.count("type") ? fv.at("type") : juce::String())).toLowerCase();
                FilterMode fm = FilterMode::Off;
                if (fType.startsWith("lp") || fType == "ladder" || fType == "pro52") fm = FilterMode::LowPass;
                else if (fType.startsWith("hp")) fm = FilterMode::HighPass;
                else if (fType.startsWith("bp")) fm = FilterMode::BandPass;
                if (fm == FilterMode::Off) return;
                gd.artic.filterMode = fm;
                if (auto it = fv.find("cutoff"); it != fv.end())
                {
                    const float norm = std::clamp((float) it->second.getDoubleValue(), 0.0f, 1.0f);
                    gd.artic.filterCutoffHz = 35.0f * std::pow(20000.0f / 35.0f, norm);
                }
                if (auto it = fv.find("resonance"); it != fv.end())
                    gd.artic.filterResonance = std::clamp((float) it->second.getDoubleValue() * 0.9f, 0.0f, 0.9f);
            };
            if (const auto* fEl = element.getChildByName("Filter"))
                applyFilterEl(*fEl);
            if (const auto* insertFx = element.getChildByName("GroupInsertFX"))
            {
                for (int i = 0; i < insertFx->getNumChildElements(); ++i)
                {
                    if (const auto* fx = insertFx->getChildElement(i))
                        if (fx->hasTagName("K2_Effect"))
                            applyFilterEl(*fx);
                }
            }

            groups[gIdx] = gd;
        }
        for (int i = 0; i < element.getNumChildElements(); ++i)
            visitGroups(*element.getChildElement(i));
    };
    visitGroups(*document);

    int zoneCount = 0;
    std::function<void(const juce::XmlElement&)> visit = [&](const juce::XmlElement& element)
    {
        const bool isZone = element.hasTagName("K2_Zone") || element.hasTagName("NiSS_Zone");
        if (isZone)
        {
            if (++zoneCount > maxZones) return;
            ParsedZone pz;
            auto& zone = pz.zone;
            const auto values = readValueMap(element);
            auto number = [&] (const juce::String& key, int fallback)
            { return values.count(key) ? values.at(key).getIntValue() : fallback; };
            zone.keyLow = juce::jlimit(0, 127, number("lowKey", 0));
            zone.keyHigh = juce::jlimit(0, 127, number("highKey", 127));
            zone.velocityLow = juce::jlimit(0, 127, number("lowVelocity", 1));
            zone.velocityHigh = juce::jlimit(0, 127, number("highVelocity", 127));
            zone.rootKey = juce::jlimit(0, 127, number("rootKey", 60));
            zone.start = number("sampleStart", 0);
            zone.end = number("sampleEnd", 0);
            const double tune = values.count("zoneTune") ? values.at("zoneTune").getDoubleValue() : 1.0;
            if (tune > 0 && std::abs(tune - 1.0) > 1e-9)
                zone.tuningCents = 1200.0 * std::log2(tune);

            // Inherit group articulation & offsets
            int groupIdx = -1;
            if (values.count("groupIdx")) groupIdx = values.at("groupIdx").getIntValue();
            else if (element.hasAttribute("groupIdx")) groupIdx = element.getIntAttribute("groupIdx", -1);
            const NkiGroupData* grp = nullptr;
            if (auto it = groups.find(groupIdx); it != groups.end()) grp = &it->second;
            else if (groups.size() == 1) grp = &groups.begin()->second;
            if (grp != nullptr)
            {
                zone.articulation = grp->artic;
                zone.attenuationDb -= grp->volumeDb;
                zone.pan = juce::jlimit(-1.0, 1.0, zone.pan + grp->pan);
                zone.tuningCents += grp->tuningCents;
            }

            // Parse <Loops><Loop> entries
            bool loopHandled = false;
            if (const auto* loops = element.getChildByName("Loops"))
            {
                for (int i = 0; i < loops->getNumChildElements(); ++i)
                {
                    const auto* loopEl = loops->getChildElement(i);
                    if (loopEl == nullptr || ! loopEl->hasTagName("Loop")) continue;
                    const auto lv = readValueMap(*loopEl);
                    const auto loopMode = lv.count("mode") ? lv.at("mode").toLowerCase() : juce::String();
                    if (loopMode == "oneshot")
                    {
                        zone.oneShot = true;
                        zone.looping = false;
                        loopHandled = true;
                        break;
                    }
                    const int64_t lStart = lv.count("loopStart") ? lv.at("loopStart").getLargeIntValue() : 0;
                    const int64_t lLen = lv.count("loopLength") ? lv.at("loopLength").getLargeIntValue() : 0;
                    if (lLen > 0 && (loopMode == "until_end" || loopMode == "until_release"))
                    {
                        zone.looping = true;
                        zone.loopStart = juce::jmax<int64_t>(0, lStart);
                        zone.loopEnd = zone.loopStart + lLen;
                        zone.oneShot = false;
                        zone.articulation.loopMode = (loopMode == "until_release")
                            ? ZoneLoopMode::Sustain : ZoneLoopMode::Continuous;
                        loopHandled = true;
                        break;
                    }
                }
            }
            if (! loopHandled)
                zone.oneShot = (grp != nullptr && grp->oneShot) || (zone.keyLow == zone.keyHigh && ! zone.looping);

            if (const auto* sample = element.getChildByName("Sample"))
            {
                juce::String fileName;
                for (int i = 0; i < sample->getNumChildElements(); ++i)
                {
                    const auto* v = sample->getChildElement(i);
                    if (v == nullptr || ! v->hasTagName("V")) continue;
                    if (v->getStringAttribute("name") == "file_ex2")
                        fileName = decodeNkiPath(v->getStringAttribute("value"));
                    else if (v->getStringAttribute("name") == "file")
                        fileName = normaliseSeparators(v->getStringAttribute("value"));
                }
                if (fileName.isNotEmpty())
                {
                    const auto slash = fileName.lastIndexOfChar('/');
                    instrument.sampleDirectories.push_back(slash >= 0 ? fileName.substring(0, slash) : juce::String());
                    instrument.sampleNames.push_back(slash >= 0 ? fileName.substring(slash + 1) : fileName);
                    pz.sampleRef = (int) instrument.sampleNames.size() - 1;
                }
            }
            instrument.zones.push_back(pz);
        }
        for (int i = 0; i < element.getNumChildElements(); ++i) visit(*element.getChildElement(i));
    };
    visit(*document);
    if (instrument.zones.empty()) { error = "NKI instrument has no zones"; return false; }
    parsed = std::move(instrument);
    return true;
}
} // namespace
bool isExs24File(const juce::File& file)
{
    if (! file.existsAsFile() || file.getSize() < 84) return false;
    juce::FileInputStream stream(file);
    if (! stream.openedOk()) return false;
    juce::uint8 header[20] {};
    if (stream.read(header, 20) != 20) return false;
    return header[0] == 1 && header[1] == 1
        && (std::memcmp(header + 16, "TBOS", 4) == 0 || std::memcmp(header + 16, "JBOS", 4) == 0);
}
bool isNkiFile(const juce::File& file, juce::String& detail)
{
    detail.clear();
    if (! file.existsAsFile() || file.getSize() < 16) return false;
    juce::FileInputStream stream(file);
    if (! stream.openedOk()) return false;
    juce::uint8 header[4] {};
    if (stream.read(header, 4) != 4) return false;
    const auto magic = le32(header);
    if (magic == 0x7fa89012u || magic == 0xb36ee55eu)
    { detail = "NKI XML container"; return true; }
    if (magic == 0x4e205c2fu)
    { detail = "NI file container is unsupported"; return true; }
    return false;
}
bool loadFileInstrument(const juce::File& file, FileInstrumentFormat format,
                        FileInstrument& instrument, juce::String& error)
{
    if (format == FileInstrumentFormat::krz) return loadKrzInstrument(file, instrument, error);
    if (format == FileInstrumentFormat::sfz) return loadSfzInstrument(file, instrument, error);
    if (format == FileInstrumentFormat::mpcXpm) return loadMpcXpmInstrument(file, instrument, error);
    if (format == FileInstrumentFormat::mpcPgm) return loadMpcPgmInstrument(file, instrument, error);
    if (format == FileInstrumentFormat::akp) return loadAkpInstrument(file, instrument, error);
    if (format == FileInstrumentFormat::sxt) return loadSxtInstrument(file, instrument, error);
    error.clear();
    instrument = {};
    instrument.file = file;
    ParsedInstrument parsed;
    const bool ok = format == FileInstrumentFormat::exs24 ? readExs(file, parsed, error)
                                                          : readNki(file, parsed, error);
    if (! ok) return false;
    instrument.name = parsed.name;
    instrument.warnings = parsed.warnings;
    juce::AudioFormatManager formats;
    registerSonicatorFormats(formats);
    int64_t decodedBytes = 0;
    std::map<juce::String, int> sourceByPath;
    std::vector<int> refToSource(parsed.sampleNames.size(), -1);
    for (int ref = 0; ref < (int) parsed.sampleNames.size(); ++ref)
    {
        juce::String resolveError;
        auto resolved = resolveSample(file, parsed.sampleDirectories[(size_t) ref],
                                      parsed.sampleNames[(size_t) ref], resolveError);
        if (resolved == juce::File())
        {
            SampleDescriptor descriptor;
            descriptor.id = (int) instrument.sources.size();
            descriptor.name = parsed.sampleNames[(size_t) ref];
            descriptor.error = resolveError;
            instrument.sources.push_back(std::move(descriptor));
            instrument.audio.push_back({});
            refToSource[(size_t) ref] = descriptor.id;
            instrument.partial = true;
            instrument.warnings.add(resolveError);
            continue;
        }
        const auto key = resolved.getFullPathName();
        const auto existing = sourceByPath.find(key);
        if (existing != sourceByPath.end()) { refToSource[(size_t) ref] = existing->second; continue; }
        if ((int) instrument.sources.size() >= maxSources)
        {
            error = "Instrument has too many samples";
            return false;
        }
        juce::String decodeError;
        auto audio = decodeAudio(resolved, formats, decodedBytes, decodeError);
        SampleDescriptor descriptor;
        descriptor.id = (int) instrument.sources.size();
        descriptor.name = parsed.sampleNames[(size_t) ref].isNotEmpty()
                              ? parsed.sampleNames[(size_t) ref] : resolved.getFileName();
        if (audio == nullptr)
        {
            descriptor.error = decodeError;
            instrument.partial = true;
            instrument.warnings.add(decodeError);
        }
        else
        {
            descriptor.sampleRate = audio->sampleRate;
            descriptor.channels = audio->channels;
            descriptor.frameCount = audio->frames;
        }
        sourceByPath[key] = descriptor.id;
        refToSource[(size_t) ref] = descriptor.id;
        instrument.sources.push_back(std::move(descriptor));
        instrument.audio.push_back(std::move(audio));
    }
    for (const auto& parsedZone : parsed.zones)
    {
        if (parsedZone.sampleRef < 0 || parsedZone.sampleRef >= (int) refToSource.size()) continue;
        const int source = refToSource[(size_t) parsedZone.sampleRef];
        if (source < 0 || source >= (int) instrument.audio.size() || instrument.audio[(size_t) source] == nullptr)
            continue;
        const auto& audio = *instrument.audio[(size_t) source];
        auto zone = parsedZone.zone;
        if (zone.end <= zone.start) zone.end = audio.frames;
        zone.start = juce::jlimit<int64_t>(0, audio.frames, zone.start);
        zone.end = juce::jlimit<int64_t>(0, audio.frames, zone.end);
        if (zone.end <= zone.start)
        {
            instrument.warnings.add("Sample zone is shorter than one frame");
            continue;
        }
        if (zone.looping)
        {
            zone.loopStart = juce::jlimit(zone.start, zone.end, zone.loopStart);
            zone.loopEnd = juce::jlimit(zone.start, zone.end, zone.loopEnd);
            zone.looping = zone.loopEnd > zone.loopStart;
        }
        zone.sampleIndex = source;
        auto& descriptor = instrument.sources[(size_t) source];
        descriptor.zones.push_back({ zone.keyLow, zone.keyHigh, zone.velocityLow, zone.velocityHigh });
        if (! descriptor.looping && zone.looping)
        {
            descriptor.looping = true;
            descriptor.loopStart = zone.loopStart - zone.start;
            descriptor.loopEnd = zone.loopEnd - zone.start;
        }
        instrument.zones.push_back(zone);
    }
    if (instrument.zones.empty())
    {
        error = instrument.warnings.isEmpty() ? "Instrument has no playable zones"
                                              : instrument.warnings.joinIntoString("; ");
        return false;
    }
    return true;
}
} // namespace sonicator
