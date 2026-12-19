#include "PlayAssetLoader.h"
#include "PlayTransientDetector.h"
#include "core/audio/FormatRegistry.h"
#include "core/audio/StereoPair.h"
#include "core/database/CatalogCompatibility.h"
#include "core/database/Database.h"
#include "core/database/SampleRepository.h"
#include "core/export/RiffChunks.h"
#include "core/rex/Rex2Decoder.h"
#include "core/rex/Rex2SlicePlayer.h"
#include "core/sampler/FileInstrument.h"
#include "core/sf2/Sf2Bank.h"
#include "core/smart/KeyNames.h"
#include "core/smart/Rex2Metadata.h"
#include "core/tracker/TrackerDocument.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace sonicator::play {
namespace {

constexpr int64_t maxSingleSampleFrames = 64LL * 1024 * 1024; // ~24 minutes at 44.1 kHz

uint32_t readLe32(const uint8_t* p) noexcept
{
    return (uint32_t) p[0] | ((uint32_t) p[1] << 8)
         | ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24);
}

void populateCatalogMeta(const juce::File& file, const juce::File& databaseFile, PlayCatalogMeta& out)
{
    if (! databaseFile.existsAsFile()) return;
    const auto compat = inspectCatalog(databaseFile);
    if (! compat.readable()) return;

    try
    {
        Database db(databaseFile, Database::AccessMode::readOnly);
        SampleRepository repo(db);
        const auto rec = repo.findByPath(file.getFullPathName());
        if (! rec.has_value()) return;
        out.fromCatalog = true;
        out.starred = rec->starred;
        if (rec->sampleRate > 0.0) out.sampleRate = (int) std::llround(rec->sampleRate);
        if (rec->numChannels > 0) out.channels = rec->numChannels;
        if (rec->bitsPerSample > 0) out.bitDepth = rec->bitsPerSample;
        if (rec->duration > 0.0) out.durationSec = rec->duration;
        if (rec->peakLevel > 0.0)
        {
            out.peakDb = 20.0 * std::log10(rec->peakLevel);
            out.hasPeakRms = true;
        }
        if (rec->rmsLevel > 0.0)
        {
            out.rmsDb = 20.0 * std::log10(rec->rmsLevel);
            out.hasPeakRms = true;
        }
        if (rec->spectralCentroid > 0.0) out.spectralCentroid = rec->spectralCentroid;
        if (rec->spectralRolloff > 0.0) out.spectralRolloff = rec->spectralRolloff;
        if (rec->spectralFlatness > 0.0) out.spectralFlatness = rec->spectralFlatness;

        const auto sampleTags = repo.tagsForSample(rec->id);
        out.tags.clear();
        for (size_t i = 0; i < sampleTags.size() && i < 4; ++i)
            out.tags.push_back({ sampleTags[i].id, sampleTags[i].name, sampleTags[i].colour });

        if (const auto smart = repo.smartRepo().smartResult(rec->id); smart.has_value())
        {
            out.detectedType = smart->type;
            out.detectedStructure = smart->structure;
            out.detectedGenre = smart->genre;
            if (smart->hasBpm && smart->bpm > 0.0)
            {
                out.hasBpm = true;
                out.detectedBpm = smart->bpm;
            }
            if (smart->keyTonic >= 0 && smart->keyTonic < 12)
                out.detectedKey = keyDisplayName(smart->keyTonic, smart->keyMode);

            if (smart->hasPitch && smart->pitchMidi >= 0 && smart->pitchMidi <= 127)
            {
                out.detectedRootMidi = smart->pitchMidi;
                out.detectedPitchCents = smart->pitchCents;
            }
            else if (smart->rootNote >= 0 && smart->rootNote <= 127)
            {
                out.detectedRootMidi = smart->rootNote;
            }
            else if (smart->keyTonic >= 0 && smart->keyTonic < 12)
            {
                out.detectedRootMidi = 60 + smart->keyTonic; // C4..B4 default octave
            }
        }
    }
    catch (...)
    {
        // Read-only metadata lookup is purely opportunistic; never fail loading a playable file.
    }
}

void readWavSamplerChunk(const juce::File& file, LoadedPlayAsset& asset)
{
    if (! file.getFileExtension().equalsIgnoreCase(".wav")) return;
    juce::MemoryBlock smpl;
    if (! riff::readChunk(file, "smpl", smpl) || smpl.getSize() < 36) return;
    const auto* d = (const uint8_t*) smpl.getData();
    const uint32_t midiUnity = readLe32(d + 12);
    if (midiUnity <= 127)
        asset.nativeRootKey = (int) midiUnity;

    const uint32_t numLoops = readLe32(d + 28);
    if (numLoops > 0 && smpl.getSize() >= 36 + 24 && asset.primaryAudio != nullptr)
    {
        const int64_t ls = (int64_t) readLe32(d + 36 + 8);
        const int64_t le = (int64_t) readLe32(d + 36 + 12) + 1;
        if (ls >= 0 && le > ls && le <= asset.primaryAudio->frames)
        {
            asset.hasNativeLoop = true;
            asset.nativeLoopStart = ls;
            asset.nativeLoopEnd = le;
        }
    }
}

SampleAudioPtr decodeSingleAudioFile(const juce::File& file, bool mergeStereoPairs, juce::String& error)
{
    if (mergeStereoPairs)
    {
        const auto pair = loadStereoPair(file);
        if (pair.paired && pair.ok && pair.audio != nullptr)
            return pair.audio;
    }
    juce::AudioFormatManager fm;
    FormatRegistry::instance().registerAudioFormats(fm);
    std::unique_ptr<juce::AudioFormatReader> reader(fm.createReaderFor(file));
    if (reader == nullptr)
    {
        error = "Unsupported or unreadable audio file: " + file.getFileName();
        return {};
    }
    if (! (reader->sampleRate > 0.0) || ! std::isfinite(reader->sampleRate))
    {
        error = "Invalid sample rate in " + file.getFileName();
        return {};
    }
    if (reader->numChannels < 1 || reader->numChannels > 2)
    {
        error = "Only mono and stereo files are supported (" + juce::String((int) reader->numChannels) + " ch)";
        return {};
    }
    if (reader->lengthInSamples <= 0 || reader->lengthInSamples > maxSingleSampleFrames)
    {
        error = "Sample length is empty or exceeds the Play memory limit";
        return {};
    }

    const int channels = (int) reader->numChannels;
    const int frames = (int) reader->lengthInSamples;
    juce::AudioBuffer<float> buf(channels, frames);
    if (! reader->read(&buf, 0, frames, 0, true, channels > 1))
    {
        error = "Failed to decode " + file.getFileName();
        return {};
    }

    auto out = std::make_shared<SampleAudio>();
    out->sampleRate = (int) std::llround(reader->sampleRate);
    out->channels = channels;
    out->bitsPerSample = reader->bitsPerSample;
    out->floatingPoint = reader->usesFloatingPointData;
    out->frames = frames;
    out->left.resize((size_t) frames);
    for (int i = 0; i < frames; ++i)
    {
        const float v = buf.getSample(0, i);
        out->left[(size_t) i] = std::isfinite(v) ? v : 0.0f;
    }
    if (channels > 1)
    {
        out->right.resize((size_t) frames);
        for (int i = 0; i < frames; ++i)
        {
            const float v = buf.getSample(1, i);
            out->right[(size_t) i] = std::isfinite(v) ? v : 0.0f;
        }
    }
    return out;
}

std::optional<FileInstrumentFormat> instrumentFormatForFile(const juce::File& file)
{
    const auto ext = file.getFileExtension().toLowerCase();
    if (ext == ".exs") return FileInstrumentFormat::exs24;
    if (ext == ".nki") return FileInstrumentFormat::nki;
    if (ext == ".sfz") return FileInstrumentFormat::sfz;
    if (ext == ".krz" || ext == ".k25" || ext == ".k26") return FileInstrumentFormat::krz;
    if (ext == ".xpm") return FileInstrumentFormat::mpcXpm;
    if (ext == ".pgm") return FileInstrumentFormat::mpcPgm;
    if (ext == ".akp") return FileInstrumentFormat::akp;
    if (ext == ".sxt") return FileInstrumentFormat::sxt;
    return std::nullopt;
}

juce::String formatKeyRange(int lo, int hi)
{
    if (lo == hi) return midiNoteName(lo);
    return midiNoteName(lo) + juce::String::fromUTF8("\xe2\x80\x93") + midiNoteName(hi);
}

bool loadSoundFontAsset(const PlayLoadRequest& req, LoadedPlayAsset& asset, juce::String& error)
{
    Sf2Bank bank;
    if (! bank.load(req.file, error)) return false;
    const auto& presets = bank.presets();
    if (presets.empty()) { error = "SoundFont contains no playable presets"; return false; }

    const int presetIdx = juce::jlimit(0, (int) presets.size() - 1, req.subIndex);
    const auto& preset = presets[(size_t) presetIdx];
    asset.isInstrument = true;
    asset.subProgramIndex = presetIdx;
    asset.formatLabel = "SF2";
    asset.displayName = preset.name.isNotEmpty() ? preset.name : req.file.getFileNameWithoutExtension();

    for (size_t i = 0; i < presets.size(); ++i)
    {
        PlaySubItem item;
        item.index = (int) i;
        item.name = presets[i].name.isNotEmpty() ? presets[i].name : ("Program " + juce::String((int) i));
        item.detail = "B" + juce::String(presets[i].bank) + " P" + juce::String(presets[i].program);
        item.isProgram = true;
        asset.programs.push_back(std::move(item));
    }

    juce::String usedErr;
    const auto descriptors = bank.usedSamples(presetIdx, usedErr);
    std::map<SampleId, int> idToSource;
    for (const auto& d : descriptors)
    {
        if (! d.isPlayable()) continue;
        juce::String pcmErr;
        auto audio = bank.sampleAudio(d.id, pcmErr);
        if (audio == nullptr) continue;
        const int srcIdx = (int) asset.sources.size();
        idToSource[d.id] = srcIdx;
        asset.sourcePeaks.push_back(WaveformPeaks::build(audio.get()));
        asset.sources.push_back(std::move(audio));

        PlaySubItem s;
        s.index = srcIdx;
        s.sourceIndex = srcIdx;
        s.name = d.name.isNotEmpty() ? d.name : ("Sample " + juce::String(srcIdx + 1));
        int kLo = 127, kHi = 0;
        for (const auto& zr : d.zones) { kLo = std::min(kLo, zr.keyLow); kHi = std::max(kHi, zr.keyHigh); }
        s.keyLow = kLo <= kHi ? kLo : 0;
        s.keyHigh = kLo <= kHi ? kHi : 127;
        s.detail = formatKeyRange(s.keyLow, s.keyHigh);
        asset.samples.push_back(std::move(s));
    }

    const auto& shdrs = bank.samples();
    for (const auto& sz : preset.zones)
    {
        if (sz.sampleIndex < 0 || sz.sampleIndex >= (int) shdrs.size()) continue;
        const auto& sh = shdrs[(size_t) sz.sampleIndex];
        const int canonical = (sh.sampleType == 2 && sh.sampleLink >= 0 && sh.sampleLink < (int) shdrs.size())
                                  ? sh.sampleLink : sz.sampleIndex;
        auto found = idToSource.find(canonical);
        if (found == idToSource.end()) continue;
        const int srcIdx = found->second;
        const auto& audio = *asset.sources[(size_t) srcIdx];

        PlayZone pz;
        pz.sourceIndex = srcIdx;
        pz.keyLow = sz.keyLow;
        pz.keyHigh = sz.keyHigh;
        pz.velocityLow = sz.velocityLow;
        pz.velocityHigh = sz.velocityHigh;
        pz.rootKey = sz.rootKey;
        pz.tuningCents = sz.tuningCents + (double) sh.pitchCorrection;
        pz.attenuationDb = sz.attenuationDb;
        pz.pan = sz.pan;
        pz.startFrame = 0;
        pz.endFrame = audio.frames;
        pz.loopStart = juce::jlimit<int64_t>(0, audio.frames, sh.loopStart - sh.start);
        pz.loopEnd = juce::jlimit<int64_t>(0, audio.frames, sh.loopEnd - sh.start);
        pz.looping = (sz.loopMode == 1 || sz.loopMode == 3) && pz.loopEnd > pz.loopStart;
        pz.oneShot = false;
        pz.articulation = sz.articulation;
        asset.zones.push_back(pz);
    }

    if (asset.zones.empty() || asset.sources.empty())
    {
        error = "Selected SoundFont preset has no playable zones";
        return false;
    }

    const int sel = juce::jlimit(0, (int) asset.sources.size() - 1, req.sampleIndex);
    asset.selectedSourceIndex = sel;
    asset.primaryAudio = asset.sources[(size_t) sel];
    asset.primaryPeaks = asset.sourcePeaks[(size_t) sel];
    for (const auto& z : asset.zones)
    {
        if (z.sourceIndex == sel)
        {
            asset.nativeRootKey = z.rootKey;
            asset.hasNativeLoop = z.looping;
            asset.nativeLoopStart = z.loopStart;
            asset.nativeLoopEnd = z.loopEnd;
            break;
        }
    }
    return true;
}

bool loadFileInstrumentAsset(const PlayLoadRequest& req, FileInstrumentFormat fmt,
                             LoadedPlayAsset& asset, juce::String& error)
{
    FileInstrument inst;
    if (! loadFileInstrument(req.file, fmt, inst, error)) return false;

    if (! inst.programs.empty())
    {
        const int progIdx = juce::jlimit(0, (int) inst.programs.size() - 1, req.subIndex);
        juce::String pErr;
        selectInstrumentProgram(inst, progIdx, pErr);
        asset.subProgramIndex = progIdx;
        for (size_t i = 0; i < inst.programs.size(); ++i)
        {
            PlaySubItem p;
            p.index = (int) i;
            p.name = inst.programs[i].name.isNotEmpty()
                         ? inst.programs[i].name : ("Program " + juce::String(inst.programs[i].number));
            p.detail = "#" + juce::String(inst.programs[i].number);
            p.isProgram = true;
            asset.programs.push_back(std::move(p));
        }
    }

    asset.isInstrument = true;
    asset.displayName = inst.name.isNotEmpty() ? inst.name : req.file.getFileNameWithoutExtension();
    asset.formatLabel = req.file.getFileExtension().trimCharactersAtStart(".").toUpperCase();
    asset.warnings = inst.warnings;

    std::map<int, int> origToCompact;
    for (size_t i = 0; i < inst.sources.size(); ++i)
    {
        if (i >= inst.audio.size() || inst.audio[i] == nullptr) continue;
        const int compact = (int) asset.sources.size();
        origToCompact[(int) i] = compact;
        asset.sourcePeaks.push_back(WaveformPeaks::build(inst.audio[i].get()));
        asset.sources.push_back(inst.audio[i]);

        const auto& d = inst.sources[i];
        PlaySubItem s;
        s.index = compact;
        s.sourceIndex = compact;
        s.name = d.name.isNotEmpty() ? d.name : ("Sample " + juce::String(compact + 1));
        int kLo = 127, kHi = 0;
        for (const auto& zr : d.zones) { kLo = std::min(kLo, zr.keyLow); kHi = std::max(kHi, zr.keyHigh); }
        s.keyLow = kLo <= kHi ? kLo : 0;
        s.keyHigh = kLo <= kHi ? kHi : 127;
        s.detail = formatKeyRange(s.keyLow, s.keyHigh);
        asset.samples.push_back(std::move(s));
    }

    for (const auto& ez : inst.zones)
    {
        auto it = origToCompact.find(ez.sampleIndex);
        if (it == origToCompact.end()) continue;
        PlayZone pz;
        pz.sourceIndex = it->second;
        pz.keyLow = ez.keyLow;
        pz.keyHigh = ez.keyHigh;
        pz.velocityLow = ez.velocityLow;
        pz.velocityHigh = ez.velocityHigh;
        pz.rootKey = ez.rootKey;
        pz.tuningCents = ez.tuningCents;
        pz.attenuationDb = ez.attenuationDb;
        pz.pan = ez.pan;
        pz.startFrame = ez.start;
        pz.endFrame = ez.end;
        pz.loopStart = ez.loopStart;
        pz.loopEnd = ez.loopEnd;
        pz.looping = ez.looping;
        pz.oneShot = ez.oneShot;
        pz.articulation = ez.articulation;
        if (pz.looping && pz.articulation.loopMode == ZoneLoopMode::None)
            pz.articulation.loopMode = ZoneLoopMode::Continuous;
        asset.zones.push_back(pz);
    }

    if (asset.zones.empty() || asset.sources.empty())
    {
        error = "Instrument has no playable samples";
        return false;
    }

    const int sel = juce::jlimit(0, (int) asset.sources.size() - 1, req.sampleIndex);
    asset.selectedSourceIndex = sel;
    asset.primaryAudio = asset.sources[(size_t) sel];
    asset.primaryPeaks = asset.sourcePeaks[(size_t) sel];
    for (const auto& z : asset.zones)
    {
        if (z.sourceIndex == sel)
        {
            asset.nativeRootKey = z.rootKey;
            asset.hasNativeLoop = z.looping;
            asset.nativeLoopStart = z.loopStart;
            asset.nativeLoopEnd = z.loopEnd;
            break;
        }
    }
    return true;
}

bool loadTrackerAsset(const PlayLoadRequest& req, LoadedPlayAsset& asset, juce::String& error)
{
    auto doc = TrackerDocument::open(req.file, error);
    if (doc == nullptr) return false;
    const auto& slots = doc->slots();
    if (slots.empty()) { error = "Tracker module contains no samples"; return false; }

    asset.isTrackerModule = true;
    asset.isInstrument = false;
    asset.formatLabel = req.file.getFileExtension().trimCharactersAtStart(".").toUpperCase();
    asset.displayName = doc->info().title.isNotEmpty()
                            ? doc->info().title : req.file.getFileNameWithoutExtension();

    int firstPlayable = -1;
    for (size_t i = 0; i < slots.size(); ++i)
    {
        const auto& sl = slots[i];
        PlaySubItem item;
        item.index = (int) i;
        item.name = sl.name.isNotEmpty() ? sl.name : ("Slot " + juce::String((int) i + 1));
        if (sl.error.isNotEmpty())
            item.detail = "empty";
        else if (sl.frames > 0 && sl.sampleRate > 0)
        {
            const double sec = (double) sl.frames / (double) sl.sampleRate;
            item.detail = juce::String(sec, 2) + "s";
            if (firstPlayable < 0) firstPlayable = (int) i;
        }
        else
            item.detail = juce::String(sl.sampleRate) + "Hz";
        asset.samples.push_back(std::move(item));
    }

    int chosen = req.subIndex;
    if (chosen < 0 || chosen >= (int) slots.size() || slots[(size_t) chosen].error.isNotEmpty()
        || slots[(size_t) chosen].frames <= 0)
        chosen = firstPlayable >= 0 ? firstPlayable : 0;

    juce::String slotErr;
    auto audio = doc->sampleAudio(chosen, slotErr);
    if (audio == nullptr)
    {
        error = slotErr.isNotEmpty() ? slotErr : "Selected tracker sample has no audio";
        return false;
    }

    asset.subProgramIndex = chosen;
    asset.selectedSourceIndex = chosen;
    asset.primaryAudio = audio;
    asset.primaryPeaks = WaveformPeaks::build(audio.get());
    const auto& sl = slots[(size_t) chosen];
    asset.nativeRootKey = (sl.rootKey >= 0 && sl.rootKey <= 127) ? sl.rootKey : 60;
    asset.hasNativeLoop = sl.looping && sl.loopEnd > sl.loopStart;
    asset.nativeLoopStart = sl.loopStart;
    asset.nativeLoopEnd = sl.loopEnd;
    return true;
}

bool loadRex2Asset(const PlayLoadRequest& req, LoadedPlayAsset& asset, juce::String& error)
{
    Rex2Audio rex;
    if (! decodeRex2Audio(req.file, rex, error)) return false;
    if (rex.frames <= 0 || rex.sampleRate <= 0 || rex.left.empty())
    {
        error = "REX2 file decoded to empty audio";
        return false;
    }

    auto audio = std::make_shared<SampleAudio>();
    audio->sampleRate = rex.sampleRate;
    audio->channels = std::clamp(rex.channels, 1, 2);
    audio->bitsPerSample = rex.bitDepth;
    audio->frames = rex.frames;
    audio->left = std::move(rex.left);
    if (audio->channels > 1 && rex.right.size() == (size_t) rex.frames)
        audio->right = std::move(rex.right);
    else
        audio->channels = 1;

    asset.primaryAudio = audio;
    asset.primaryPeaks = WaveformPeaks::build(audio.get());
    asset.formatLabel = "RX2";
    asset.displayName = req.file.getFileNameWithoutExtension();

    const auto meta = extractRex2Metadata(req.file);
    if (meta.info.originalTempo > 0.0) asset.nativeBpm = meta.info.originalTempo;
    else if (meta.info.previewTempo > 0.0) asset.nativeBpm = meta.info.previewTempo;
    const auto slices = playableRex2Slices(meta.info.slices, audio->frames);
    for (const auto& s : slices)
    {
        if (s.start >= 0 && s.start < audio->frames)
            asset.nativeSliceStarts.push_back(s.start);
    }
    return true;
}

} // namespace

PlayAssetLoader::PlayAssetLoader() : juce::Thread("SonicatorPlayLoader")
{
    startThread(juce::Thread::Priority::normal);
}

PlayAssetLoader::~PlayAssetLoader()
{
    cancelAll();
    signalThreadShouldExit();
    wakeup.signal();
    stopThread(4000);
}

uint64_t PlayAssetLoader::requestLoad(const juce::File& file, const juce::File& databaseFile,
                                      int subIndex, int sampleIndex, bool mergeStereoPairs)
{
    const uint64_t gen = nextGeneration.fetch_add(1, std::memory_order_acq_rel);
    latestRequested.store(gen, std::memory_order_release);
    {
        const juce::ScopedLock sl(lock);
        pending = {};
        pending.generation = gen;
        pending.file = file;
        pending.databaseFile = databaseFile;
        pending.subIndex = subIndex;
        pending.sampleIndex = sampleIndex;
        pending.useCatalog = true;
        pending.mergeStereoPairs = mergeStereoPairs;
        hasPending = true;
    }
    wakeup.signal();
    return gen;
}

void PlayAssetLoader::cancelAll()
{
    latestRequested.store(nextGeneration.fetch_add(1, std::memory_order_acq_rel),
                          std::memory_order_release);
    const juce::ScopedLock sl(lock);
    hasPending = false;
}

PlayLoadResult PlayAssetLoader::loadSynchronously(const PlayLoadRequest& req)
{
    PlayLoadResult result;
    result.generation = req.generation;

    if (! req.file.existsAsFile())
    {
        result.error = "File not found: " + req.file.getFullPathName();
        return result;
    }

    auto asset = std::make_shared<LoadedPlayAsset>();
    asset->generation = req.generation;
    asset->file = req.file;
    asset->displayName = req.file.getFileNameWithoutExtension();
    asset->formatLabel = req.file.getFileExtension().trimCharactersAtStart(".").toUpperCase();
    asset->kind = FormatRegistry::instance().classify(req.file);

    bool ok = false;
    if (asset->kind == FormatKind::SoundFont)
    {
        ok = loadSoundFontAsset(req, *asset, result.error);
    }
    else if (asset->kind == FormatKind::FileInstrument)
    {
        if (const auto fmt = instrumentFormatForFile(req.file))
            ok = loadFileInstrumentAsset(req, *fmt, *asset, result.error);
        else
            result.error = "Unsupported instrument format: " + req.file.getFileExtension();
    }
    else if (asset->kind == FormatKind::Tracker)
    {
        ok = loadTrackerAsset(req, *asset, result.error);
    }
    else if (asset->kind == FormatKind::Rex2)
    {
        ok = loadRex2Asset(req, *asset, result.error);
    }
    else
    {
        auto audio = decodeSingleAudioFile(req.file, req.mergeStereoPairs, result.error);
        if (audio != nullptr)
        {
            asset->primaryAudio = audio;
            asset->primaryPeaks = WaveformPeaks::build(audio.get());
            readWavSamplerChunk(req.file, *asset);
            ok = true;
        }
    }

    if (! ok) return result;

    if (! asset->isInstrument && asset->primaryAudio != nullptr)
    {
        asset->firstNonSilentFrame = findFirstNonSilentFrame(*asset->primaryAudio);
        asset->transientNovelty = buildTransientNovelty(*asset->primaryAudio);
    }

    if (req.useCatalog)
        populateCatalogMeta(req.file, req.databaseFile, asset->meta);

    if (asset->primaryAudio != nullptr && asset->primaryAudio->frames > 0)
    {
        const auto& a = *asset->primaryAudio;
        if (asset->meta.sampleRate <= 0) asset->meta.sampleRate = a.sampleRate;
        if (asset->meta.channels <= 0) asset->meta.channels = a.channels;
        if (asset->meta.bitDepth <= 0 && a.bitsPerSample > 0) asset->meta.bitDepth = a.bitsPerSample;
        if (asset->meta.durationSec <= 0.0 && a.sampleRate > 0)
            asset->meta.durationSec = (double) a.frames / (double) a.sampleRate;
        if (! asset->meta.hasPeakRms)
        {
            double peak = 0.0;
            double sumSq = 0.0;
            int64_t count = 0;
            const bool stereo = a.channels > 1 && a.right.size() == (size_t) a.frames;
            const int64_t stride = std::max<int64_t>(1, a.frames / 262144);
            for (int64_t i = 0; i < a.frames; i += stride)
            {
                const double l = a.left[(size_t) i];
                peak = std::max(peak, std::abs(l));
                sumSq += l * l;
                ++count;
                if (stereo)
                {
                    const double r = a.right[(size_t) i];
                    peak = std::max(peak, std::abs(r));
                    sumSq += r * r;
                    ++count;
                }
            }
            if (peak > 1e-6) asset->meta.peakDb = 20.0 * std::log10(peak);
            if (count > 0 && sumSq > 1e-12) asset->meta.rmsDb = 20.0 * std::log10(std::sqrt(sumSq / (double) count));
            asset->meta.hasPeakRms = true;
        }
    }

    if (asset->nativeBpm > 0.0 && ! asset->meta.hasBpm)
    {
        asset->meta.hasBpm = true;
        asset->meta.detectedBpm = asset->nativeBpm;
    }

    result.ok = true;
    result.asset = std::move(asset);
    return result;
}

void PlayAssetLoader::run()
{
    while (! threadShouldExit())
    {
        PlayLoadRequest req;
        {
            const juce::ScopedLock sl(lock);
            if (! hasPending)
            {
                lock.exit();
                wakeup.wait(500);
                lock.enter();
                if (! hasPending || threadShouldExit()) continue;
            }
            req = pending;
            hasPending = false;
        }

        if (threadShouldExit()) break;
        if (req.generation < latestRequested.load(std::memory_order_acquire))
            continue;

        auto result = loadSynchronously(req);
        if (threadShouldExit()) break;
        if (result.generation < latestRequested.load(std::memory_order_acquire))
            continue;

        if (onLoaded != nullptr)
        {
            juce::MessageManager::callAsync([cb = onLoaded, res = std::move(result)]() mutable
            {
                cb(std::move(res));
            });
        }
    }
}

} // namespace sonicator::play
