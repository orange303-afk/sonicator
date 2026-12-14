#include "SxtInstrument.h"
#include "SxtProgram.h"
#include "core/audio/SonicatorFormats.h"
#include "core/export/RiffChunks.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <algorithm>
#include <climits>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <vector>

namespace sonicator {
namespace {

constexpr int64_t maxInstrumentFileSize = 64 * 1024 * 1024;
constexpr int64_t maxDecodedBytes = 256 * 1024 * 1024;
constexpr int maxSources = 4096;
constexpr int maxZones = 65536;
constexpr int maxNestedFiles = 20000;
constexpr int maxSearchDepth = 4;

juce::File findPackRoot(const juce::File& patchFile)
{
    auto folder = patchFile.getParentDirectory();
    for (int depth = 0; depth < 12; ++depth)
    {
        if (folder.getChildFile("_samples").isDirectory()
            || folder.getParentDirectory().getFileName().equalsIgnoreCase("Packs"))
            return folder;
        const auto parent = folder.getParentDirectory();
        if (parent == folder)
            break;
        folder = parent;
    }
    return patchFile.getParentDirectory();
}

juce::File resolveSxtSample(const juce::File& patchFile, const SxtSampleRef& ref, juce::String& error)
{
    error.clear();
    const auto patchDir = patchFile.getParentDirectory();
    const auto packRoot = findPackRoot(patchFile);
    auto stored = ref.storedPath;
    while (stored.startsWithChar('/'))
        stored = stored.substring(1);

    juce::StringArray segments;
    segments.addTokens(stored, "/", "");
    segments.removeEmptyStrings();

    auto check = [](const juce::File& f) { return f.existsAsFile() ? f : juce::File(); };

    if (ref.storedPath.startsWithChar('/'))
    {
        if (auto found = check(juce::File(ref.storedPath)); found != juce::File())
            return found;
    }

    if (stored.isNotEmpty())
    {
        if (auto found = check(patchDir.getChildFile(stored)); found != juce::File())
            return found;
        if (auto found = check(packRoot.getChildFile(stored)); found != juce::File())
            return found;
    }

    auto ancestor = patchDir;
    std::vector<juce::File> rootsToSearch { patchDir };
    if (packRoot != patchDir)
        rootsToSearch.push_back(packRoot);

    for (int depth = 0; depth < 6 && ancestor != juce::File(); ++depth)
    {
        if (std::find(rootsToSearch.begin(), rootsToSearch.end(), ancestor) == rootsToSearch.end())
            rootsToSearch.push_back(ancestor);

        for (int first = 0; first < segments.size(); ++first)
        {
            juce::File candidate = ancestor;
            for (int i = first; i < segments.size(); ++i)
                candidate = candidate.getChildFile(segments[i]);
            if (auto found = check(candidate); found != juce::File())
                return found;
        }
        for (const char* sub : { "", "_samples", "Samples", "Audio" })
        {
            const auto dir = std::strlen(sub) == 0 ? ancestor : ancestor.getChildFile(sub);
            if (auto found = check(dir.getChildFile(ref.fileName)); found != juce::File())
                return found;
        }
        const auto parent = ancestor.getParentDirectory();
        if (parent == ancestor)
            break;
        ancestor = parent;
    }

    for (const auto& searchRoot : rootsToSearch)
    {
        if (! searchRoot.exists() || ! searchRoot.isDirectory())
            continue;
        std::vector<juce::File> matches;
        int visited = 0;
        std::function<void(const juce::File&, int)> search = [&](const juce::File& folder, int depth)
        {
            if (depth > maxSearchDepth || visited > maxNestedFiles)
                return;
            for (const auto& entry : juce::RangedDirectoryIterator(folder, false, "*",
                                                                   juce::File::findFilesAndDirectories))
            {
                if (++visited > maxNestedFiles)
                    return;
                const auto child = entry.getFile();
                if (child.isDirectory())
                    search(child, depth + 1);
                else if (child.getFileName().equalsIgnoreCase(ref.fileName))
                    matches.push_back(child);
            }
        };
        search(searchRoot, 0);
        if (matches.size() == 1)
            return matches.front();
        if (matches.size() > 1)
        {
            error = "Ambiguous Reason NN-XT sample name: " + ref.fileName;
            return {};
        }
    }

    error = "Cannot resolve Reason NN-XT sample: " + ref.fileName;
    return {};
}

struct WavSmplMetadata
{
    int rootKey = -1;
    bool hasLoop = false;
    int64_t loopStart = 0;
    int64_t loopEnd = 0;
};

uint32_t readU32Le(const uint8_t* p)
{
    return (uint32_t) p[0] | ((uint32_t) p[1] << 8)
         | ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24);
}

WavSmplMetadata readWavSmplMetadata(const juce::File& file, int64_t frames)
{
    WavSmplMetadata meta;
    if (! file.hasFileExtension("wav;wave"))
        return meta;
    juce::MemoryBlock smpl;
    if (! riff::readChunk(file, "smpl", smpl) || smpl.getSize() < 36)
        return meta;
    const auto* p = static_cast<const uint8_t*>(smpl.getData());
    const uint32_t unity = readU32Le(p + 12);
    if (unity <= 127)
        meta.rootKey = (int) unity;
    const uint32_t loopCount = readU32Le(p + 28);
    if (loopCount >= 1 && smpl.getSize() >= 60)
    {
        const int64_t start = (int64_t) readU32Le(p + 44);
        const int64_t endInclusive = (int64_t) readU32Le(p + 48);
        const int64_t loopStart = juce::jlimit<int64_t>(0, frames, start);
        const int64_t loopEnd = juce::jlimit<int64_t>(0, frames, endInclusive + 1);
        if (loopEnd > loopStart)
        {
            meta.hasLoop = true;
            meta.loopStart = loopStart;
            meta.loopEnd = loopEnd;
        }
    }
    return meta;
}

SampleAudioPtr decodeAudio(const juce::File& file, juce::AudioFormatManager& formats,
                           int64_t& decodedBytes, juce::String& error)
{
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
    if (reader == nullptr)
    {
        error = "Cannot decode sample: " + file.getFileName();
        return {};
    }
    if (! (reader->sampleRate > 0) || ! std::isfinite(reader->sampleRate))
    {
        error = "Sample has an invalid rate: " + file.getFileName();
        return {};
    }
    if (reader->numChannels < 1 || reader->numChannels > 2)
    {
        error = "Sample must be mono or stereo: " + file.getFileName();
        return {};
    }
    if (reader->lengthInSamples <= 0 || reader->lengthInSamples > (int64_t) INT_MAX)
    {
        error = "Sample has no usable frames: " + file.getFileName();
        return {};
    }
    const int64_t bytes = (int64_t) reader->lengthInSamples * (int64_t) reader->numChannels * 4;
    if (decodedBytes + bytes > maxDecodedBytes)
    {
        error = "Instrument exceeds the 256 MiB decoded sample limit";
        return {};
    }
    juce::AudioBuffer<float> buffer((int) reader->numChannels, (int) reader->lengthInSamples);
    if (! reader->read(&buffer, 0, (int) reader->lengthInSamples, 0, true, true))
    {
        error = "Cannot read sample: " + file.getFileName();
        return {};
    }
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

} // namespace

bool loadSxtInstrument(const juce::File& file, FileInstrument& instrument, juce::String& error)
{
    error.clear();
    instrument = {};
    if (! file.existsAsFile() || file.getSize() <= 0 || file.getSize() > maxInstrumentFileSize)
    {
        error = "Reason NN-XT .sxt file has an invalid size";
        return false;
    }
    juce::MemoryBlock block;
    if (! file.loadFileAsData(block))
    {
        error = "Cannot read the Reason NN-XT .sxt file";
        return false;
    }
    const auto* byteBegin = static_cast<const std::byte*>(block.getData());
    std::vector<std::byte> bytes(byteBegin, byteBegin + block.getSize());

    SxtProgramData parsed;
    if (! parseSxt(bytes, file.getFileNameWithoutExtension(), parsed, error))
        return false;

    if ((int) parsed.zones.size() > maxZones)
    {
        error = "Reason NN-XT .sxt patch exceeds zone limit";
        return false;
    }

    instrument.file = file;
    instrument.name = parsed.name;
    instrument.warnings = parsed.warnings;

    juce::AudioFormatManager formats;
    registerSonicatorFormats(formats);
    int64_t decodedBytes = 0;
    std::map<juce::String, int> sourceByPath;
    std::vector<int> refToSource(parsed.refs.size(), -1);
    std::map<int, WavSmplMetadata> smplBySource;

    for (int i = 0; i < (int) parsed.refs.size(); ++i)
    {
        const auto& ref = parsed.refs[(size_t) i];
        if (ref.fileName.isEmpty() && ref.refill.isEmpty())
            continue;
        if (ref.refill.isNotEmpty())
        {
            const auto msg = "Sample is inside Reason ReFill: " + ref.refill
                + (ref.fileName.isNotEmpty() ? " (" + ref.fileName + ")" : juce::String());
            SampleDescriptor descriptor;
            descriptor.id = (int) instrument.sources.size();
            descriptor.name = ref.fileName.isNotEmpty() ? ref.fileName : ref.refill;
            descriptor.error = msg;
            refToSource[(size_t) i] = descriptor.id;
            instrument.sources.push_back(std::move(descriptor));
            instrument.audio.push_back({});
            instrument.partial = true;
            instrument.warnings.add(msg);
            continue;
        }

        juce::String resolveError;
        const auto resolved = resolveSxtSample(file, ref, resolveError);
        if (resolved == juce::File())
        {
            SampleDescriptor descriptor;
            descriptor.id = (int) instrument.sources.size();
            descriptor.name = ref.fileName;
            descriptor.error = resolveError;
            refToSource[(size_t) i] = descriptor.id;
            instrument.sources.push_back(std::move(descriptor));
            instrument.audio.push_back({});
            instrument.partial = true;
            instrument.warnings.add(resolveError);
            continue;
        }

        const auto pathKey = resolved.getFullPathName();
        if (const auto existing = sourceByPath.find(pathKey); existing != sourceByPath.end())
        {
            refToSource[(size_t) i] = existing->second;
            continue;
        }

        if ((int) instrument.sources.size() >= maxSources)
        {
            error = "Instrument exceeds maximum sample count";
            return false;
        }

        SampleDescriptor descriptor;
        descriptor.id = (int) instrument.sources.size();
        descriptor.name = ref.fileName.isNotEmpty() ? ref.fileName : resolved.getFileName();
        juce::String decodeError;
        auto audio = decodeAudio(resolved, formats, decodedBytes, decodeError);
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
            smplBySource[descriptor.id] = readWavSmplMetadata(resolved, audio->frames);
        }
        sourceByPath[pathKey] = descriptor.id;
        refToSource[(size_t) i] = descriptor.id;
        instrument.sources.push_back(std::move(descriptor));
        instrument.audio.push_back(std::move(audio));
    }

    for (const auto& spec : parsed.zones)
    {
        if (spec.sampleRef < 0 || spec.sampleRef >= (int) refToSource.size())
            continue;
        const int sourceIndex = refToSource[(size_t) spec.sampleRef];
        if (sourceIndex < 0 || sourceIndex >= (int) instrument.audio.size()
            || instrument.audio[(size_t) sourceIndex] == nullptr)
            continue;

        const auto& audio = *instrument.audio[(size_t) sourceIndex];
        const auto& smpl = smplBySource[sourceIndex];

        ExternalZone zone;
        zone.sampleIndex = sourceIndex;
        zone.keyLow = juce::jlimit(0, 127, spec.keyLow);
        zone.keyHigh = juce::jlimit(0, 127, spec.keyHigh);
        if (zone.keyLow > zone.keyHigh)
            std::swap(zone.keyLow, zone.keyHigh);
        zone.velocityLow = juce::jlimit(0, 127, spec.velocityLow);
        zone.velocityHigh = juce::jlimit(0, 127, spec.velocityHigh);
        if (zone.velocityLow > zone.velocityHigh)
            std::swap(zone.velocityLow, zone.velocityHigh);

        zone.rootKey = spec.rootKey;
        if (! parsed.bodyZonesDecoded && ! spec.rootFromFilename && smpl.rootKey >= 0 && ! spec.oneShot)
            zone.rootKey = smpl.rootKey;

        zone.tuningCents = spec.tuningCents;
        zone.attenuationDb = spec.attenuationDb;
        zone.pan = spec.pan;
        zone.start = juce::jlimit<int64_t>(0, audio.frames, spec.startFrame);
        zone.end = spec.endFrame > 0 ? juce::jlimit(zone.start, audio.frames, spec.endFrame) : audio.frames;
        if (zone.end <= zone.start)
            continue;
        zone.oneShot = spec.oneShot;
        if (spec.looping && spec.loopEnd > spec.loopStart)
        {
            zone.loopStart = juce::jlimit(zone.start, zone.end, spec.loopStart);
            zone.loopEnd = juce::jlimit(zone.start, zone.end, spec.loopEnd);
            zone.looping = zone.loopEnd > zone.loopStart;
        }
        else if (! parsed.bodyZonesDecoded && smpl.hasLoop)
        {
            zone.loopStart = juce::jlimit(zone.start, zone.end, smpl.loopStart);
            zone.loopEnd = juce::jlimit(zone.start, zone.end, smpl.loopEnd);
            zone.looping = zone.loopEnd > zone.loopStart;
        }

        instrument.zones.push_back(zone);
        auto& descriptor = instrument.sources[(size_t) sourceIndex];
        descriptor.zones.push_back({ zone.keyLow, zone.keyHigh, zone.velocityLow, zone.velocityHigh });
        if (! descriptor.looping && zone.looping)
        {
            descriptor.looping = true;
            descriptor.loopStart = zone.loopStart;
            descriptor.loopEnd = zone.loopEnd;
        }
    }

    if (instrument.zones.empty())
    {
        error = instrument.warnings.isEmpty()
            ? "Reason NN-XT .sxt patch has no playable zones"
            : instrument.warnings.joinIntoString("; ");
        return false;
    }
    return true;
}

} // namespace sonicator
