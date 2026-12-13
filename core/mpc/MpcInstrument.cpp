#include "MpcInstrument.h"
#include "MpcProgram.h"
#include "core/audio/SonicatorFormats.h"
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

juce::String normaliseSeparators(juce::String value)
{
    value = value.replaceCharacter('\\', '/').replaceCharacter(':', '/');
    while (value.contains("//"))
        value = value.replace("//", "/");
    return value;
}

bool hasAudioExtension(const juce::String& filename)
{
    static constexpr std::array<const char*, 7> exts {
        ".wav", ".snd", ".aif", ".aiff", ".flac", ".mp3", ".ogg"
    };
    const auto lower = filename.toLowerCase();
    for (const char* ext : exts)
        if (lower.endsWith(ext))
            return true;
    return false;
}

std::vector<juce::String> buildCandidateFilenames(const juce::String& stored)
{
    std::vector<juce::String> names;
    auto pushUnique = [&names](const juce::String& n)
    {
        if (n.isNotEmpty()
            && std::find(names.begin(), names.end(), n) == names.end())
        {
            names.push_back(n);
        }
    };

    const auto leaf = juce::File(normaliseSeparators(stored)).getFileName();
    if (leaf.isEmpty())
        return names;

    if (hasAudioExtension(leaf))
    {
        pushUnique(leaf);
        return names;
    }

    static constexpr std::array<const char*, 7> audioExts {
        ".wav", ".snd", ".aif", ".aiff", ".flac", ".mp3", ".ogg"
    };
    for (const char* ext : audioExts)
        pushUnique(leaf + ext);
    const auto trimmedLeaf = leaf.trim();
    if (trimmedLeaf != leaf)
    {
        for (const char* ext : audioExts)
            pushUnique(trimmedLeaf + ext);
    }
    return names;
}

juce::File resolveRelativePath(const juce::File& programFile, const MpcZoneSpec& spec,
                               const juce::String& rawRef, juce::String& error)
{
    auto clean = normaliseSeparators(rawRef);
    while (clean.startsWithChar('/'))
        clean = clean.substring(1);
    if (clean.trim().isEmpty())
        return {};

    const auto base = programFile.getParentDirectory();
    const auto filenames = buildCandidateFilenames(clean);
    const auto relDir = juce::File(clean).getParentDirectory();
    const bool hasSubdir = clean.containsChar('/');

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
        if (parent == ancestor) break;
        ancestor = parent;
    }

    // 1. Direct relative path or sibling folder lookup (fast exact & case-insensitive probe).
    for (const auto& folder : searchFolders)
    {
        if (hasSubdir)
        {
            for (const auto& candidateName : filenames)
            {
                const auto candidatePath = (relDir != juce::File() ? clean : candidateName);
                const auto exact = folder.getChildFile(candidatePath);
                if (exact.existsAsFile())
                    return exact;
                const int slash = clean.lastIndexOfChar('/');
                const auto prefix = slash >= 0 ? clean.substring(0, slash + 1) : juce::String();
                const auto withExt = folder.getChildFile(prefix + candidateName);
                if (withExt.existsAsFile())
                    return withExt;
            }
        }
        if (folder.exists() && folder.isDirectory())
        {
            for (const auto& candidateName : filenames)
            {
                const auto direct = folder.getChildFile(candidateName);
                if (direct.existsAsFile())
                    return direct;
            }
            for (const auto& entry : juce::RangedDirectoryIterator(folder, false, "*",
                                                                   juce::File::findFiles))
            {
                const auto child = entry.getFile();
                const auto childName = child.getFileName();
                for (const auto& candidateName : filenames)
                {
                    if (childName.equalsIgnoreCase(candidateName))
                        return child;
                }
            }
        }
    }

    // 2. Bounded recursive basename search. Accepts only a unique match to avoid guessing when a
    // name repeats across sibling packs.
    const auto stemTarget = juce::File(normaliseSeparators(rawRef)).getFileNameWithoutExtension().trim();
    const bool extensionPresent = hasAudioExtension(juce::File(normaliseSeparators(rawRef)).getFileName());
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
                        for (const auto& candidateName : filenames)
                        {
                            if (childName.equalsIgnoreCase(candidateName))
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
            const auto display = spec.sampleName.isNotEmpty() ? spec.sampleName : spec.sampleFile;
            error = "Ambiguous MPC sample name: " + display;
            return {};
        }
    }

    return {};
}

juce::File resolveMpcSample(const juce::File& programFile, const MpcZoneSpec& spec, juce::String& error)
{
    error.clear();
    if (spec.sampleFile.isNotEmpty())
    {
        if (const auto found = resolveRelativePath(programFile, spec, spec.sampleFile, error);
            found != juce::File())
            return found;
        if (error.isNotEmpty())
            return {};
    }
    if (spec.sampleName.trim().isNotEmpty())
    {
        if (const auto found = resolveRelativePath(programFile, spec, spec.sampleName, error);
            found != juce::File())
            return found;
        if (error.isNotEmpty())
            return {};
    }
    const auto display = spec.sampleFile.isNotEmpty() ? spec.sampleFile : spec.sampleName.trim();
    error = "Cannot resolve MPC sample: " + display;
    return {};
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

bool buildMpcInstrument(const juce::File& file, const MpcProgramData& program,
                        FileInstrument& instrument, juce::String& error)
{
    instrument = {};
    instrument.file = file;
    instrument.name = program.name.isNotEmpty() ? program.name : file.getFileNameWithoutExtension();
    instrument.warnings = program.warnings;

    if (program.zones.empty())
    {
        error = "Akai MPC program has no playable zones";
        return false;
    }
    if ((int) program.zones.size() > maxZones)
    {
        error = "Akai MPC program exceeds zone limit";
        return false;
    }

    juce::AudioFormatManager formats;
    registerSonicatorFormats(formats);
    int64_t decodedBytes = 0;
    std::map<juce::String, int> sourceByPath;
    std::map<juce::String, juce::File> resolvedByKey;
    std::map<juce::String, juce::String> resolveErrors;
    std::map<juce::String, int> missingSource;

    for (const auto& spec : program.zones)
    {
        const auto lookupKey = spec.sampleFile + "\n" + spec.sampleName;
        juce::File resolved;
        juce::String resolveError;
        if (const auto cached = resolvedByKey.find(lookupKey); cached != resolvedByKey.end())
        {
            resolved = cached->second;
        }
        else if (const auto cachedErr = resolveErrors.find(lookupKey); cachedErr != resolveErrors.end())
        {
            resolveError = cachedErr->second;
        }
        else
        {
            resolved = resolveMpcSample(file, spec, resolveError);
            if (resolved == juce::File())
                resolveErrors[lookupKey] = resolveError;
            else
                resolvedByKey[lookupKey] = resolved;
        }

        if (resolved == juce::File())
        {
            instrument.partial = true;
            instrument.warnings.add(resolveError);
            if (missingSource.count(lookupKey) == 0 && (int) instrument.sources.size() < maxSources)
            {
                SampleDescriptor descriptor;
                descriptor.id = (int) instrument.sources.size();
                descriptor.name = spec.sampleFile.isNotEmpty()
                    ? juce::File(normaliseSeparators(spec.sampleFile)).getFileName()
                    : spec.sampleName.trim();
                descriptor.error = resolveError;
                missingSource[lookupKey] = descriptor.id;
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
            }
            sourceIndex = descriptor.id;
            sourceByPath[pathKey] = sourceIndex;
            instrument.sources.push_back(std::move(descriptor));
            instrument.audio.push_back(std::move(audio));
        }

        if (instrument.audio[(size_t) sourceIndex] == nullptr)
            continue;
        const auto& audio = *instrument.audio[(size_t) sourceIndex];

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
        zone.rootKey = juce::jlimit(0, 127, spec.rootKey >= 0 ? spec.rootKey : zone.keyLow);
        zone.tuningCents = spec.tuningCents;
        zone.attenuationDb = spec.attenuationDb;
        zone.pan = juce::jlimit(-1.0, 1.0, spec.pan);
        zone.start = juce::jlimit<int64_t>(0, audio.frames, spec.startFrame);
        zone.end = spec.endFrame > 0
            ? juce::jlimit(zone.start, audio.frames, spec.endFrame)
            : audio.frames;
        if (zone.end <= zone.start)
        {
            instrument.warnings.add("MPC layer starts at or past the end of its sample: "
                                    + resolved.getFileName());
            continue;
        }
        zone.oneShot = spec.oneShot;
        if (spec.looping)
        {
            zone.loopStart = juce::jlimit(zone.start, zone.end,
                                          spec.loopStart > 0 ? spec.loopStart : zone.start);
            zone.loopEnd = spec.loopEnd > 0
                ? juce::jlimit(zone.start, zone.end, spec.loopEnd)
                : zone.end;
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
            ? "Akai MPC program has no playable regions"
            : instrument.warnings.joinIntoString("; ");
        return false;
    }
    return true;
}

} // namespace

bool loadMpcXpmInstrument(const juce::File& file, FileInstrument& instrument, juce::String& error)
{
    error.clear();
    instrument = {};
    if (! file.existsAsFile() || file.getSize() <= 0 || file.getSize() > maxInstrumentFileSize)
    {
        error = "Akai MPC .xpm file has an invalid size";
        return false;
    }
    juce::MemoryBlock block;
    if (! file.loadFileAsData(block))
    {
        error = "Cannot read the Akai MPC .xpm file";
        return false;
    }
    const auto* raw = (const juce::uint8*) block.getData();
    if (block.getSize() >= 2 && raw[0] == 0x1f && raw[1] == 0x8b)
    {
        error = "MPC 3 JSON/compressed .xpm format is not yet supported";
        return false;
    }
    int offset = 0;
    if (block.getSize() >= 3 && raw[0] == 0xef && raw[1] == 0xbb && raw[2] == 0xbf)
        offset = 3;
    const auto text = juce::String::fromUTF8((const char*) (raw + offset),
                                             (int) block.getSize() - offset);
    if (text.isEmpty() && block.getSize() > (size_t) offset)
    {
        error = "Akai MPC .xpm file is not readable text";
        return false;
    }

    MpcProgramData parsed;
    if (! parseMpcXpm(text, file.getFileNameWithoutExtension(), parsed, error))
        return false;
    return buildMpcInstrument(file, parsed, instrument, error);
}

bool loadMpcPgmInstrument(const juce::File& file, FileInstrument& instrument, juce::String& error)
{
    error.clear();
    instrument = {};
    if (! file.existsAsFile() || file.getSize() <= 0 || file.getSize() > maxInstrumentFileSize)
    {
        error = "Akai MPC .pgm file has an invalid size";
        return false;
    }
    juce::MemoryBlock block;
    if (! file.loadFileAsData(block))
    {
        error = "Cannot read the Akai MPC .pgm file";
        return false;
    }
    const auto* byteBegin = (const std::byte*) block.getData();
    std::vector<std::byte> bytes(byteBegin, byteBegin + block.getSize());

    MpcProgramData parsed;
    if (! parseMpcPgm(bytes, file.getFileNameWithoutExtension(), parsed, error))
        return false;
    return buildMpcInstrument(file, parsed, instrument, error);
}

} // namespace sonicator
