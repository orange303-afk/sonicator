#include "AkpInstrument.h"
#include "AkpProgram.h"
#include "core/audio/SonicatorFormats.h"
#include "core/export/RiffChunks.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <algorithm>
#include <array>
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

bool hasAudioExtension(const juce::String& filename)
{
    static constexpr std::array<const char*, 8> exts {
        ".wav", ".aif", ".aiff", ".flac", ".mp3", ".ogg", ".snd", ".caf"
    };
    const auto lower = filename.toLowerCase();
    for (const char* ext : exts)
        if (lower.endsWith(ext))
            return true;
    return false;
}

std::vector<juce::String> buildCandidateNames(const juce::String& sampleName)
{
    std::vector<juce::String> names;
    const auto trimmed = sampleName.trim();
    if (trimmed.isEmpty())
        return names;
    if (hasAudioExtension(trimmed))
    {
        names.push_back(trimmed);
        return names;
    }
    static constexpr std::array<const char*, 8> exts {
        ".wav", ".aif", ".aiff", ".flac", ".mp3", ".ogg", ".snd", ".caf"
    };
    for (const char* ext : exts)
        names.push_back(trimmed + ext);
    return names;
}

juce::File resolveAkpSample(const juce::File& programFile, const juce::String& sampleName, juce::String& error)
{
    error.clear();
    const auto filenames = buildCandidateNames(sampleName);
    if (filenames.empty())
    {
        error = "Akai .akp zone has an empty sample name";
        return {};
    }

    const auto base = programFile.getParentDirectory();
    std::vector<juce::File> searchFolders;
    auto addFolder = [&searchFolders](const juce::File& folder)
    {
        if (folder != juce::File()
            && std::find(searchFolders.begin(), searchFolders.end(), folder) == searchFolders.end())
        {
            searchFolders.push_back(folder);
        }
    };

    addFolder(base);
    addFolder(base.getChildFile("Samples"));
    addFolder(base.getChildFile("Audio"));

    auto ancestor = base;
    std::vector<juce::File> ancestors;
    for (int depth = 0; depth < 4 && ancestor != juce::File(); ++depth)
    {
        ancestors.push_back(ancestor);
        addFolder(ancestor);
        addFolder(ancestor.getChildFile("Samples"));
        const auto parent = ancestor.getParentDirectory();
        if (parent == ancestor)
            break;
        ancestor = parent;
    }

    for (const auto& folder : searchFolders)
    {
        if (! folder.exists() || ! folder.isDirectory())
            continue;
        for (const auto& candidate : filenames)
        {
            const auto direct = folder.getChildFile(candidate);
            if (direct.existsAsFile())
                return direct;
        }
        for (const auto& entry : juce::RangedDirectoryIterator(folder, false, "*", juce::File::findFiles))
        {
            const auto child = entry.getFile();
            const auto childName = child.getFileName();
            for (const auto& candidate : filenames)
            {
                if (childName.equalsIgnoreCase(candidate))
                    return child;
            }
        }
    }

    const bool extensionPresent = hasAudioExtension(sampleName.trim());
    const auto stemTarget = juce::File(sampleName.trim()).getFileNameWithoutExtension().trim();
    for (const auto& rootFolder : ancestors)
    {
        if (! rootFolder.exists() || ! rootFolder.isDirectory())
            continue;
        std::vector<juce::File> matches;
        int visited = 0;
        std::function<void(const juce::File&, int)> search = [&](const juce::File& current, int depth)
        {
            if (depth > maxSearchDepth || visited > maxNestedFiles)
                return;
            for (const auto& entry : juce::RangedDirectoryIterator(current, false, "*",
                                                                   juce::File::findFilesAndDirectories))
            {
                if (++visited > maxNestedFiles)
                    return;
                const auto child = entry.getFile();
                if (child.isDirectory())
                {
                    search(child, depth + 1);
                }
                else
                {
                    const auto childName = child.getFileName();
                    if (extensionPresent)
                    {
                        for (const auto& candidate : filenames)
                        {
                            if (childName.equalsIgnoreCase(candidate))
                            {
                                matches.push_back(child);
                                break;
                            }
                        }
                    }
                    else if (hasAudioExtension(childName)
                             && child.getFileNameWithoutExtension().trim().equalsIgnoreCase(stemTarget))
                    {
                        matches.push_back(child);
                    }
                }
            }
        };
        search(rootFolder, 0);
        if (matches.size() == 1)
            return matches.front();
        if (matches.size() > 1)
        {
            error = "Ambiguous Akai sample name: " + sampleName.trim();
            return {};
        }
    }

    error = "Cannot resolve Akai sample: " + sampleName.trim();
    return {};
}

struct WavSmplMetadata
{
    int rootKey = -1;
    double pitchCents = 0.0;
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
    const uint32_t fraction = readU32Le(p + 16);
    if (fraction != 0)
        meta.pitchCents = (double) fraction / 4294967296.0 * 100.0;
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

bool loadAkpInstrument(const juce::File& file, FileInstrument& instrument, juce::String& error)
{
    error.clear();
    instrument = {};
    if (! file.existsAsFile() || file.getSize() <= 0 || file.getSize() > maxInstrumentFileSize)
    {
        error = "Akai .akp file has an invalid size";
        return false;
    }

    juce::MemoryBlock block;
    if (! file.loadFileAsData(block))
    {
        error = "Cannot read the Akai .akp file";
        return false;
    }
    const auto* byteBegin = static_cast<const std::byte*>(block.getData());
    std::vector<std::byte> bytes(byteBegin, byteBegin + block.getSize());

    AkpProgramData parsed;
    if (! parseAkp(bytes, file.getFileNameWithoutExtension(), parsed, error))
        return false;

    if ((int) parsed.zones.size() > maxZones)
    {
        error = "Akai .akp program exceeds zone limit";
        return false;
    }

    instrument.file = file;
    instrument.name = parsed.name;
    instrument.warnings = parsed.warnings;

    juce::AudioFormatManager formats;
    registerSonicatorFormats(formats);
    int64_t decodedBytes = 0;

    std::map<juce::String, int> sourceByPath;
    std::map<juce::String, juce::File> resolvedByName;
    std::map<juce::String, juce::String> resolveErrors;
    std::map<juce::String, int> missingByName;
    std::map<int, WavSmplMetadata> smplBySource;

    for (const auto& spec : parsed.zones)
    {
        const auto keyName = spec.sampleName.toLowerCase();
        juce::File resolved;
        juce::String resolveError;
        if (const auto cached = resolvedByName.find(keyName); cached != resolvedByName.end())
            resolved = cached->second;
        else if (const auto cachedErr = resolveErrors.find(keyName); cachedErr != resolveErrors.end())
            resolveError = cachedErr->second;
        else
        {
            resolved = resolveAkpSample(file, spec.sampleName, resolveError);
            if (resolved == juce::File())
                resolveErrors[keyName] = resolveError;
            else
                resolvedByName[keyName] = resolved;
        }

        if (resolved == juce::File())
        {
            instrument.partial = true;
            instrument.warnings.add(resolveError);
            if (missingByName.count(keyName) == 0 && (int) instrument.sources.size() < maxSources)
            {
                SampleDescriptor descriptor;
                descriptor.id = (int) instrument.sources.size();
                descriptor.name = spec.sampleName;
                descriptor.error = resolveError;
                missingByName[keyName] = descriptor.id;
                instrument.sources.push_back(std::move(descriptor));
                instrument.audio.push_back({});
            }
            continue;
        }

        const auto pathKey = resolved.getFullPathName();
        int sourceIndex = -1;
        if (const auto existing = sourceByPath.find(pathKey); existing != sourceByPath.end())
        {
            sourceIndex = existing->second;
        }
        else
        {
            if ((int) instrument.sources.size() >= maxSources)
            {
                error = "Instrument exceeds maximum sample count";
                return false;
            }
            SampleDescriptor descriptor;
            descriptor.id = (int) instrument.sources.size();
            descriptor.name = resolved.getFileName();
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
            sourceIndex = descriptor.id;
            sourceByPath[pathKey] = sourceIndex;
            instrument.sources.push_back(std::move(descriptor));
            instrument.audio.push_back(std::move(audio));
        }

        if (instrument.audio[(size_t) sourceIndex] == nullptr)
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

        if (smpl.rootKey >= 0)
            zone.rootKey = smpl.rootKey;
        else
            zone.rootKey = (zone.keyLow == zone.keyHigh || ! spec.keyboardTrack) ? zone.keyLow : 60;

        zone.tuningCents = spec.tuningCents + smpl.pitchCents;
        zone.attenuationDb = spec.attenuationDb;
        zone.pan = spec.pan;
        zone.start = 0;
        zone.end = audio.frames;
        zone.oneShot = (spec.playbackMode == 4);

        const bool allowLoop = spec.playbackMode == 0 || spec.playbackMode == 1 || spec.playbackMode == 2;
        if (allowLoop && smpl.hasLoop)
        {
            zone.looping = true;
            zone.loopStart = smpl.loopStart;
            zone.loopEnd = smpl.loopEnd;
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
            ? "Akai .akp program has no playable zones"
            : instrument.warnings.joinIntoString("; ");
        return false;
    }
    return true;
}

} // namespace sonicator
