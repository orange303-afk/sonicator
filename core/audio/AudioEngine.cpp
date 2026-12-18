#include "AudioEngine.h"
#include "core/audio/ContentSniffer.h"
#include "core/audio/FormatRegistry.h"
#include "core/audio/SonicatorFormats.h"
#include "ContainerValidation.h"
#include "core/legacy/LegacyFormatProbe.h"
#include <algorithm>
#include <cmath>
namespace sonicator {
bool AudioEngine::selectReasonReference(int index)
{
    if (!reasonMode || index<0 || index>=(int)reasonMetadata.references.size()) return false;
    auto metadata=reasonMetadata;
    const auto ref=metadata.references[(size_t)index];
    // Reuse ordinary WAV/AIFF/RX2 playback, keeping the metadata document separate.
    // An unavailable reference also unloads the previous source: Play must not replay it.
    const bool ok=loadFile(ref.isLocal() ? ref.file : juce::File());
    reasonMode=true; reasonMetadata=std::move(metadata); reasonReference=index;
    if (!ref.isLocal()) lastError=ref.message;
    return ok;
}
AudioEngine::AudioEngine(bool openDevice) : deviceMode(openDevice)
{
    registerSonicatorFormats(formats);
    // The matched transport may be used from the host before any device callback exists, so its
    // read-ahead thread is owned for the whole engine lifetime.
    matchReadAhead.startThread();
    if (deviceMode)
    {
        readAhead.startThread();
        lastError = devices.initialiseWithDefaultDevices(0,2);
        player.setSource(&output);
        devices.addAudioCallback(&player);
    }
    source.setGain(0.7f);
}
AudioEngine::~AudioEngine()
{
    devices.removeMidiInputDeviceCallback({},&output.collector);
    devices.removeAudioCallback(&player);
    detachRender();
    player.setSource(nullptr);
    source.setSource(nullptr);
    reader.reset();
    matchedActive.store(false);
    matchedSource.setSource(nullptr);
    matchReader.reset();
    readAhead.stopThread(-1);
    matchReadAhead.stopThread(-1);
    devices.closeAudioDevice();
}
void AudioEngine::startHostAudio(double sampleRate, int maximumBlockSize)
{
    const auto rate = sampleRate > 0.0 ? sampleRate : 44100.0;
    const auto blockSize = juce::jmax(1, maximumBlockSize);
    if (hostMode.load(std::memory_order_acquire))
    {
        // The host may change the session sample rate or block size without recreating the
        // plugin; re-prepare so preview audio follows the new rate.
        if (rate == hostSampleRate && blockSize == hostBlockSize) return;
        hostSampleRate = rate;
        hostBlockSize = blockSize;
        output.prepareToPlay(blockSize, rate);
        return;
    }
    output.deferTransportStop.store(true, std::memory_order_release);
    hostSampleRate = rate;
    hostBlockSize = blockSize;
    hostRenderAttached.store(true, std::memory_order_release);
    hostMode.store(true, std::memory_order_release);
    if (! readAhead.isThreadRunning()) readAhead.startThread();
    output.prepareToPlay(blockSize, hostSampleRate);
}
void AudioEngine::stopHostAudio()
{
    if (! hostMode.load(std::memory_order_acquire)) return;
    stopTransport();
    detachRender();
    output.deferTransportStop.store(false, std::memory_order_release);
    output.transportMutedByMidi.store(false, std::memory_order_release);
    output.stopTransportRequested.store(false, std::memory_order_release);
    hostMode.store(false, std::memory_order_release);
    hostRenderAttached.store(false, std::memory_order_release);
    source.setSource(nullptr);
    readAhead.stopThread(2000);
}
void AudioEngine::processHostBlock(juce::AudioBuffer<float>& buffer, const juce::MidiBuffer& midi)
{
    lastHostBlockMs.store(juce::Time::getMillisecondCounter());
    const juce::ScopedTryLock callbackGuard(devices.getAudioCallbackLock());
    if (! callbackGuard.isLocked())
    {
        hostLockSkipped.fetch_add(1, std::memory_order_relaxed);
        buffer.clear();
        return;
    }
    if (! hostMode.load(std::memory_order_acquire) || ! hostRenderAttached.load(std::memory_order_acquire))
    {
        buffer.clear();
        return;
    }
    for (const auto metadata : midi)
        output.collector.push(metadata.getMessage());
    output.getNextAudioBlock({ &buffer, 0, buffer.getNumSamples() });
}
void AudioEngine::servicePendingHostActions()
{
    if (! output.stopTransportRequested.exchange(false, std::memory_order_acq_rel)) return;
    if (matchedActive.load(std::memory_order_acquire))
        stopMatchedTransport();
    else
        stopTransport();
    output.transportMutedByMidi.store(false, std::memory_order_release);
}
void AudioEngine::detachRender()
{
    if (deviceMode) { player.setSource(nullptr); return; }
    if (! hostMode.load(std::memory_order_acquire)) return;
    const juce::ScopedLock callbackGuard(devices.getAudioCallbackLock());
    hostRenderAttached.store(false, std::memory_order_release);
}
void AudioEngine::attachRender()
{
    if (deviceMode) { player.setSource(&output); return; }
    if (! hostMode.load(std::memory_order_acquire)) return;
    const juce::ScopedLock callbackGuard(devices.getAudioCallbackLock());
    hostRenderAttached.store(true, std::memory_order_release);
}
bool AudioEngine::stopTransport()
{
    // AudioTransportSource::stop() waits up to a second for the audio callback to set its
    // "stopped" flag. With neither a device nor a host block arriving there is nobody to answer,
    // so detach the source instead of paying that timeout on the message thread.
    const bool callbackAcknowledges = deviceMode
        || (hostMode.load(std::memory_order_acquire) && juce::Time::getMillisecondCounter() - lastHostBlockMs.load() < 250);
    if (callbackAcknowledges) { source.stop(); return false; }
    source.setSource(nullptr);
    if (reader != nullptr) attach(); // a stopped transport on the same reader, without the wait
    return true;
}
void AudioEngine::preparePreviewBlock(int blockSize)
{
    output.prepareToPlay(blockSize, deviceSampleRate());
}
void AudioEngine::renderPreviewBlock(juce::AudioBuffer<float>& buffer, int numSamples)
{
    output.getNextAudioBlock({ &buffer, 0, numSamples });
}
void AudioEngine::attach()
{
    const bool streaming = deviceMode || hostMode.load(std::memory_order_acquire);
    // Looping reads straight from the reader. The read-ahead buffer keeps its own position modulo
    // the file length while the reader also wraps, and the two disagree after the first pass: the
    // buffer stops serving audio and the loop appears to stick. A live range loop has the same
    // reason to bypass it. Everything else keeps the read-ahead.
    const int readAheadSamples = streaming && ! readerRangeLoop && ! looping ? 32768 : 0;
    jassert (readAheadSamples == 0 || ! looping);
    source.setSource(reader.get(), readAheadSamples,
                     readAheadSamples > 0 ? &readAhead : nullptr, inputRate);
}
void AudioEngine::releaseFileTransport()
{
    // Transport stop needs the still-connected callback to acknowledge its fade-out.
    stopTransport();
    source.setSource(nullptr);
    reader.reset();
    readerRangeLoop = false;
}

bool AudioEngine::loadFile(const juce::File& file)
{
    const bool midi = isMidiPreview();
    output.transportMutedByMidi.store(false, std::memory_order_release);
    output.stopTransportRequested.store(false, std::memory_order_release);
    // A fragment belonged to the previous source; the panel sets a new one with its next mask.
    midiFragment = juce::File();
    releaseFileTransport();
    detachRender();
    sampler.clear();
    clearContainers();
    loadedFile = juce::File(); audibleStart = -1; startAtNextPlay = true;
    const auto& registry = FormatRegistry::instance();
    if (registry.isReasonPreviewable(file))
    {
        reasonMetadata=readReasonPatch(file);
        lastError=reasonMetadata.error;
        reasonMode=lastError.isEmpty();
        output.midi=false;
        attachRender();
        return reasonMode;
    }
    lastError = validateContainer(file);
    if (lastError.isNotEmpty()) { attachRender(); return false; }
    const auto kind = registry.classify(file);
    if (kind == FormatKind::SoundFont)
    {
        attachRender();
        return previewSoundFont(file);
    }
    if (kind == FormatKind::Rex2)
    {
        attachRender();
        return previewRex2(file);
    }
    if (kind == FormatKind::FileInstrument)
    {
        attachRender();
        return previewFileInstrument(file);
    }
    if (kind == FormatKind::Tracker)
    {
        attachRender();
        return previewTracker(file);
    }
    std::unique_ptr<juce::AudioFormatReader> decoded(formats.createReaderFor(file));
    if (! decoded || decoded->sampleRate <= 0 || decoded->lengthInSamples <= 0)
    {
        lastError = "Cannot decode " + file.getFileName(); attachRender(); return false;
    }
    inputRate = decoded->sampleRate;
    reader = std::make_unique<PreviewReaderSource>(
        std::unique_ptr<juce::AudioFormatReader>(decoded.release()));
    reader->setLooping(looping);
    attach();
    playbackMode = PlaybackMode::AudioFile;
    loadedFile = file;
    lastError.clear();
    if (midi) lastError = sampler.load(file);
    attachRender();
    if (lastError.isNotEmpty()) return false;
    return true;
}
void AudioEngine::play()
{
    output.transportMutedByMidi.store(false, std::memory_order_release);
    output.stopTransportRequested.store(false, std::memory_order_release);
    if (matchedActive.load())
    {
        if (! matchReader) return;
        if (! matchedAttached) attachMatched();
        if (matchedSource.hasStreamFinished() || startAtNextPlay)
            matchedSource.setPosition(0);
        startAtNextPlay = false;
        matchedSource.start();
        return;
    }
    if (isTrackerMode())
    {
        if (trackerSampleChosen) { sf2Audition.play(looping); return; }
        // Restarting after the end flushes the renderer ring, so the consumer must be detached.
        if (trackerSong.isFinished())
        {
            detachRender();
            trackerSong.stop();
            trackerSong.play();
            attachRender();
        }
        else trackerSong.play();
        return;
    }
    if (auditionMode()) { sf2Audition.play(looping); return; }
    if (isRex2Mode()) { rexSampler.startAudition(looping); return; }
    if (! reader) return;
    if (source.hasStreamFinished() || startAtNextPlay)
    {
        if (skipSilence && audibleStart < 0)
        {
            std::unique_ptr<juce::AudioFormatReader> decoded(formats.createReaderFor(loadedFile));
            audibleStart = decoded ? firstAudibleFrame(*decoded)/inputRate : 0;
        }
        source.setPosition(skipSilence ? juce::jmax(0.0,audibleStart) : 0);
        startAtNextPlay = false;
    }
    source.start();
}
void AudioEngine::clearContainers()
{
    reasonMode=false;
    reasonMetadata={};
    reasonReference=-1;
    playbackMode = PlaybackMode::None;
    output.route.store(PreviewRoute::Transport, std::memory_order_release);
    sf2Sampler.reset();
    sf2Bank.clear();
    sf2Samples.clear();
    sf2SampleId = invalidSampleId;
    sf2Sample.reset();
    sf2Audition.clear();
    externalSampler.reset();
    externalInstrument = {};
    externalSampleId = invalidSampleId;
    externalSample.reset();
    rexSampler.reset();
    trackerSampleChosen = false;
    trackerSong.unload();
    trackerDocument.reset();
    trackerSampleIdValue = invalidSampleId;
    trackerSample.reset();
    discSample.reset();
    sampleVoices.clear();
    midiSelectionStart = midiSelectionEnd = 0;
    sampler.clearRange();
    sampleVoices.clearRange();
}
void AudioEngine::applyMidiSelection()
{
    sampler.clearRange();
    sampleVoices.clearRange();
    const bool samplePath = ! isSoundFontMode() && ! isExternalInstrumentMode() && ! isRex2Mode();
    if (midiFragment != juce::File() && samplePath)
    {
        // The fragment already is the selection: it holds exactly the mask window, so a voice
        // plays it whole. The time range is in source seconds and does not apply to it.
        return;
    }
    if (! (midiSelectionEnd > midiSelectionStart)) return;
    if (isTrackerMode() || isDiscMode()) sampleVoices.setRange(midiSelectionStart, midiSelectionEnd);
    else if (samplePath)
        sampler.setRange(midiSelectionStart, midiSelectionEnd);
}
void AudioEngine::setMidiSelection(double startSeconds, double endSeconds)
{
    if (std::isfinite(startSeconds) && std::isfinite(endSeconds) && endSeconds > startSeconds)
    {
        midiSelectionStart = startSeconds;
        midiSelectionEnd = endSeconds;
    }
    else midiSelectionStart = midiSelectionEnd = 0;
    applyMidiSelection();
}
double AudioEngine::deviceSampleRate() const
{
    if (hostMode.load(std::memory_order_acquire)) return hostSampleRate;
    if (deviceMode)
        if (auto* device = devices.getCurrentAudioDevice())
            return device->getCurrentSampleRate();
    return 44100.0;
}
juce::String AudioEngine::instrumentProgramLabel(int index) const
{
    if (index < 0 || index >= (int) externalInstrument.programs.size()) return {};
    const auto& program = externalInstrument.programs[(size_t) index];
    return juce::String(program.number) + "  " + program.name;
}
bool AudioEngine::selectInstrumentProgram(int index)
{
    if (! isExternalInstrumentMode()) { lastError = "Instrument is not loaded"; return false; }
    detachRender();
    juce::String error;
    if (! sonicator::selectInstrumentProgram(externalInstrument, index, error))
    {
        lastError = error;
        attachRender();
        return false;
    }
    lastError.clear();
    if (! externalSampler.load(externalInstrument, error))
    {
        lastError = error;
        attachRender();
        return false;
    }
    externalSampler.prepare(deviceSampleRate());
    ++externalGeneration;
    externalSampler.setGeneration(externalGeneration);
    refreshExternalSamples(true);
    attachRender();
    return true;
}
juce::String AudioEngine::soundFontPresetLabel(int index) const
{
    if (index < 0 || index >= (int) sf2Bank.presets().size()) return {};
    const auto& preset = sf2Bank.presets()[(size_t) index];
    return juce::String(preset.bank) + ":" + juce::String(preset.program) + "  " + preset.name;
}
bool AudioEngine::selectSoundFontPreset(int index)
{
    if (! isSoundFontMode()) return false;
    detachRender();
    juce::String error;
    const bool ok = sf2Sampler.load(sf2Bank, index, error);
    if (! ok) lastError = error;
    else
    {
        sf2Sampler.prepare(deviceSampleRate());
        output.route.store(PreviewRoute::Sf2Kit, std::memory_order_release);
        lastError.clear();
        ++sf2Generation;
        sf2Sampler.setGeneration(sf2Generation);
        refreshSoundFontSamples(true);
    }
    attachRender();
    return ok;
}
std::vector<SampleDescriptor> AudioEngine::soundFontSamples(juce::String& error) const
{
    error.clear();
    if (! isSoundFontMode()) { error = "SoundFont preset is not loaded"; return {}; }
    return sf2Samples;
}
bool AudioEngine::refreshSoundFontSamples(bool selectFirstPlayable)
{
    sf2Samples.clear();
    sf2SampleId = invalidSampleId;
    sf2Sample.reset();
    sf2Audition.clear();
    juce::String error;
    sf2Samples = sf2Bank.usedSamples(sf2Sampler.presetIndex(), error);
    if (! error.isEmpty()) { lastError = error; return false; }
    if (! selectFirstPlayable) return true;
    const auto first = std::find_if(sf2Samples.begin(), sf2Samples.end(),
        [] (const SampleDescriptor& descriptor) { return descriptor.isPlayable(); });
    if (first != sf2Samples.end()) return selectSoundFontSample(first->id);
    if (! sf2Samples.empty()) lastError = sf2Samples.front().error;
    else lastError = "SoundFont preset has no usable samples";
    return false;
}
bool AudioEngine::selectSoundFontSample(SampleId id)
{
    if (! isSoundFontMode()) { lastError = "SoundFont preset is not loaded"; return false; }
    const auto found = std::find_if(sf2Samples.begin(), sf2Samples.end(),
        [id] (const SampleDescriptor& descriptor) { return descriptor.id == id; });
    if (found == sf2Samples.end()) { lastError = "SoundFont sample is not part of this preset"; return false; }
    if (! found->isPlayable()) { lastError = found->error; return false; }
    juce::String error;
    auto audio = sf2Bank.sampleAudio(id, error);
    if (audio == nullptr) { lastError = error.isNotEmpty() ? error : "Cannot decode SoundFont sample"; return false; }
    {
        // Publish only the audition source. Reattaching PreviewOutput calls prepareToPlay(),
        // which resets every MIDI voice (including the note that caused MIDI-follow).
        const juce::ScopedLock callbackGuard(devices.getAudioCallbackLock());
        sf2Audition.setAudio(audio);
        sf2Audition.prepare(deviceSampleRate());
    }
    sf2SampleId = id;
    sf2Sample = std::move(audio);
    lastError.clear();
    return true;
}
bool AudioEngine::previewFileInstrument(const juce::File& file)
{
    releaseFileTransport();
    detachRender();
    clearContainers();
    const auto extension = file.getFileExtension().toLowerCase();
    FileInstrumentFormat format = FileInstrumentFormat::nki;
    if (extension == ".exs") format = FileInstrumentFormat::exs24;
    else if (extension == ".krz" || extension == ".k25" || extension == ".k26") format = FileInstrumentFormat::krz;
    else if (extension == ".sfz") format = FileInstrumentFormat::sfz;
    else if (extension == ".xpm") format = FileInstrumentFormat::mpcXpm;
    else if (extension == ".pgm") format = FileInstrumentFormat::mpcPgm;
    else if (extension == ".akp") format = FileInstrumentFormat::akp;
    else if (extension == ".sxt") format = FileInstrumentFormat::sxt;
    else if (extension != ".nki")
    {
        const auto sniff = sniffFileContent(file);
        if (sniff.container == SniffedContainer::akp) format = FileInstrumentFormat::akp;
        else if (sniff.container == SniffedContainer::exs24) format = FileInstrumentFormat::exs24;
    }
    juce::String error;
    if (! loadFileInstrument(file, format, externalInstrument, error))
    {
        externalInstrument = {};
        lastError = error;
        attachRender();
        return false;
    }
    if (! externalSampler.load(externalInstrument, error))
    {
        externalInstrument = {};
        lastError = error;
        attachRender();
        return false;
    }
    externalSampler.prepare(deviceSampleRate());
    playbackMode = PlaybackMode::ExternalKit;
    output.route.store(PreviewRoute::ExternalKit, std::memory_order_release);
    ++externalGeneration;
    externalSampler.setGeneration(externalGeneration);
    loadedFile = file;
    lastError.clear();
    refreshExternalSamples(true);
    if (! isMidiPreview()) setMidiPreview(true);
    attachRender();
    return true;
}
bool AudioEngine::refreshExternalSamples(bool selectFirstPlayable)
{
    externalSampleId = invalidSampleId;
    externalSample.reset();
    sf2Audition.clear();
    if (! selectFirstPlayable) return true;
    const auto first = std::find_if(externalInstrument.sources.begin(), externalInstrument.sources.end(),
        [] (const SampleDescriptor& descriptor) { return descriptor.isPlayable(); });
    if (first != externalInstrument.sources.end()) return selectExternalSample(first->id);
    lastError = externalInstrument.sources.empty() ? "Instrument has no samples"
                                                   : "Instrument has no usable samples";
    return false;
}
bool AudioEngine::selectExternalSample(SampleId id)
{
    if (! isExternalInstrumentMode()) { lastError = "Instrument is not loaded"; return false; }
    if (id < 0 || id >= (int) externalInstrument.sources.size())
    { lastError = "Instrument sample index is out of range"; return false; }
    const auto& descriptor = externalInstrument.sources[(size_t) id];
    if (! descriptor.isPlayable())
    {
        lastError = descriptor.error.isNotEmpty() ? descriptor.error : "Instrument sample is unavailable";
        return false;
    }
    if (id >= (int) externalInstrument.audio.size() || externalInstrument.audio[(size_t) id] == nullptr)
    { lastError = "Instrument sample has no decoded audio"; return false; }
    {
        const juce::ScopedLock callbackGuard(devices.getAudioCallbackLock());
        sf2Audition.setAudio(externalInstrument.audio[(size_t) id]);
        sf2Audition.prepare(deviceSampleRate());
    }
    externalSampleId = id;
    externalSample = externalInstrument.audio[(size_t) id];
    lastError.clear();
    return true;
}
bool AudioEngine::previewTracker(const juce::File& file)
{
    releaseFileTransport();
    detachRender();
    clearContainers();
    juce::String error;
    auto document = TrackerDocument::open(file, error);
    if (document == nullptr)
    {
        lastError = error.isNotEmpty() ? error : "Cannot open this tracker module";
        attachRender();
        return false;
    }
    // XI is a single instrument, not a module: libxmp has no song to render, so it enters the
    // same tracker document/sample path with its one source selected.
    if (document->info().format == TrackerFormat::xi)
    {
        trackerDocument = std::move(document);
        playbackMode = PlaybackMode::Tracker;
        trackerSampleChosen = false;
        trackerSampleIdValue = invalidSampleId;
        output.route.store(PreviewRoute::Transport, std::memory_order_release);
        ++trackerGenerationValue;
        loadedFile = file;
        lastError.clear();
        if (! selectTrackerSample(0))
        {
            if (lastError.isEmpty()) lastError = "The XI instrument has no playable sample";
            attachRender();
            return false;
        }
        attachRender();
        return true;
    }
    if (! trackerSong.load(file, deviceSampleRate(), error))
    {
        if (document->info().format == TrackerFormat::dsm)
        {
            trackerDocument = std::move(document);
            playbackMode = PlaybackMode::Tracker;
            trackerSampleChosen = false;
            trackerSampleIdValue = invalidSampleId;
            output.route.store(PreviewRoute::Transport, std::memory_order_release);
            ++trackerGenerationValue;
            loadedFile = file;
            lastError.clear();
            const auto& slots = trackerDocument->slots();
            for (const auto& slot : slots)
            {
                if (! slot.empty && ! slot.fmInstrument && slot.error.isEmpty() && slot.frames > 0)
                {
                    if (selectTrackerSample(slot.slot))
                    {
                        attachRender();
                        return true;
                    }
                }
            }
            if (lastError.isEmpty())
                lastError = "DSM module has no playable samples";
            attachRender();
            return false;
        }
        lastError = error.isNotEmpty() ? error : "Cannot start the tracker player";
        attachRender();
        return false;
    }
    trackerDocument = std::move(document);
    trackerSong.setLooping(looping);
    playbackMode = PlaybackMode::Tracker;
    trackerSampleChosen = false;
    trackerSampleIdValue = invalidSampleId;
    output.route.store(PreviewRoute::TrackerSong, std::memory_order_release);
    ++trackerGenerationValue;
    loadedFile = file;
    lastError.clear();
    attachRender();
    return true;
}

const TrackerDocumentInfo& AudioEngine::trackerInfo() const
{
    static const TrackerDocumentInfo empty;
    return trackerDocument != nullptr ? trackerDocument->info() : empty;
}

bool AudioEngine::trackerHasSong() const
{
    return isTrackerMode() && trackerDocument != nullptr
        && trackerDocument->info().format != TrackerFormat::xi
        && trackerSong.hasModule();
}

const std::vector<TrackerSampleSlot>& AudioEngine::trackerSlots() const
{
    static const std::vector<TrackerSampleSlot> empty;
    return trackerDocument != nullptr ? trackerDocument->slots() : empty;
}

bool AudioEngine::selectTrackerSample(SampleId id)
{
    if (! isTrackerMode() || trackerDocument == nullptr)
    { lastError = "No tracker module is loaded"; return false; }
    const auto& slots = trackerDocument->slots();
    if (id < 0 || id >= (int) slots.size()) { lastError = "Sample slot is out of range"; return false; }
    const auto& slot = slots[(size_t) id];
    if (slot.empty) { lastError = "Sample slot is empty"; return false; }
    if (slot.fmInstrument) { lastError = "AdLib instrument has no PCM sample"; return false; }
    if (slot.error.isNotEmpty()) { lastError = slot.error; return false; }
    juce::String error;
    auto audio = trackerDocument->sampleAudio((int) id, error);
    if (audio == nullptr)
    { lastError = error.isNotEmpty() ? error : "Cannot decode this sample"; return false; }
    // The song stops here; its position is kept by the renderer so returning to it is explicit.
    trackerSong.pause();
    discSample.reset();
    {
        const juce::ScopedLock callbackGuard(devices.getAudioCallbackLock());
        midiSelectionStart = midiSelectionEnd = 0;
        sampleVoices.clearRange();
        sf2Audition.setAudio(audio);
        sf2Audition.prepare(deviceSampleRate());
        if (slot.looping) sf2Audition.setLoopRange(slot.loopStart, slot.loopEnd, slot.pingPong);
        sampleVoices.setSource(audio, slot.looping, slot.loopStart, slot.loopEnd, slot.pingPong);
    }
    trackerSample = audio;
    trackerSampleIdValue = id;
    trackerSampleChosen = true;
    output.route.store(PreviewRoute::TrackerSampleMidi, std::memory_order_release);
    ++trackerGenerationValue;
    lastError.clear();
    return true;
}

bool AudioEngine::selectTrackerWholeSong()
{
    if (! isTrackerMode()) { lastError = "No tracker module is loaded"; return false; }
    if (! trackerHasSong())
    {
        lastError = "An XI file contains one instrument, not a song";
        return false;
    }
    trackerSampleChosen = false;
    trackerSampleIdValue = invalidSampleId;
    trackerSample.reset();
    {
        const juce::ScopedLock callbackGuard(devices.getAudioCallbackLock());
        midiSelectionStart = midiSelectionEnd = 0;
        sampleVoices.clearRange();
        sf2Audition.stop();
        sf2Audition.clear();
        sampleVoices.reset();
    }
    output.route.store(PreviewRoute::TrackerSong, std::memory_order_release);
    ++trackerGenerationValue;
    lastError.clear();
    return true;
}

bool AudioEngine::setDiscSample(const SampleAudioPtr& audio, bool looping, int64_t loopStart,
                                int64_t loopEnd, bool pingPong)
{
    if (audio == nullptr || audio->frames <= 0 || audio->sampleRate <= 0)
    {
        lastError = "The decoded disc sample is empty";
        return false;
    }
    releaseFileTransport();
    detachRender();
    clearContainers();
    {
        const juce::ScopedLock callbackGuard(devices.getAudioCallbackLock());
        sf2Audition.setAudio(audio);
        sf2Audition.prepare(deviceSampleRate());
        if (looping) sf2Audition.setLoopRange(loopStart, loopEnd, pingPong);
        sampleVoices.setSource(audio, looping, loopStart, loopEnd, pingPong);
    }
    playbackMode = PlaybackMode::Disc;
    discSample = audio;
    ++discGenerationValue;
    output.route.store(PreviewRoute::DiscMidi, std::memory_order_release);
    lastError.clear();
    attachRender();
    return true;
}

void AudioEngine::clearDiscSample()
{
    releaseFileTransport();
    detachRender();
    {
        const juce::ScopedLock callbackGuard(devices.getAudioCallbackLock());
        sf2Audition.stop();
        sf2Audition.clear();
        sampleVoices.reset();
        sampleVoices.clear();
    }
    playbackMode = PlaybackMode::None;
    output.route.store(PreviewRoute::Transport, std::memory_order_release);
    discSample.reset();
    ++discGenerationValue;
    lastError.clear();
    attachRender();
}

bool AudioEngine::previewRex2(const juce::File& file, int startNote)
{
    releaseFileTransport();
    detachRender();
    clearContainers();
    juce::String error;
    if (! rexSampler.load(file, startNote, error))
    {
        lastError = error;
        attachRender();
        return false;
    }
    rexSampler.prepare(deviceSampleRate());
    playbackMode = PlaybackMode::Rex2;
    output.route.store(PreviewRoute::RexSlice, std::memory_order_release);
    loadedFile = file;
    lastError.clear();
    if (! isMidiPreview()) setMidiPreview(true);
    attachRender();
    return true;
}
bool AudioEngine::previewSoundFont(const juce::File& file, int presetIndex)
{
    releaseFileTransport();
    detachRender();
    clearContainers();
    juce::String error;
    if (! sf2Bank.load(file, error))
    {
        lastError = error;
        attachRender();
        return false;
    }
    int index = presetIndex;
    if (index < 0)
    {
        index = sf2Bank.firstDrumPreset();
        if (index < 0) index = 0; // a bank without a drum kit opens its first melodic preset
    }
    if (index >= (int) sf2Bank.presets().size() || ! sf2Sampler.load(sf2Bank, index, error))
    {
        lastError = error.isNotEmpty() ? error : "Cannot load SoundFont preset";
        attachRender();
        return false;
    }
    sf2Sampler.prepare(deviceSampleRate());
    playbackMode = PlaybackMode::SoundFont;
    output.route.store(PreviewRoute::Sf2Kit, std::memory_order_release);
    ++sf2Generation;
    sf2Sampler.setGeneration(sf2Generation);
    loadedFile = file;
    lastError.clear();
    refreshSoundFontSamples(true);
    if (! isMidiPreview()) setMidiPreview(true);
    attachRender();
    return true;
}
void AudioEngine::pause()
{
    if (matchedActive.load())
    {
        // Pause keeps the position. Without a running callback, rebuild instead of waiting.
        const auto positionBefore = matchedSource.getCurrentPosition();
        if (stopMatchedTransport() && matchReader != nullptr)
        {
            attachMatched();
            matchedSource.setPosition(positionBefore);
        }
        return;
    }
    if (isTrackerMode())
    {
        if (trackerSampleChosen) sf2Audition.pause();
        else trackerSong.pause();
        return;
    }
    if (auditionMode()) { sf2Audition.pause(); return; }
    if (isRex2Mode()) { rexSampler.pauseAudition(); return; }
    // Pause keeps the position. Without a running callback stopTransport() rebuilds the
    // transport instead of waiting for an acknowledgement, which rewinds it.
    const auto positionBefore = position();
    if (stopTransport() && reader != nullptr)
        source.setPosition(positionBefore);
}
void AudioEngine::stop()
{
    output.transportMutedByMidi.store(false, std::memory_order_release);
    output.stopTransportRequested.store(false, std::memory_order_release);
    if (matchedActive.load())
    {
        stopMatchedTransport();
        if (! matchedAttached) attachMatched();
        matchedSource.setPosition(0);
        startAtNextPlay = true;
        return;
    }
    if (auditionMode()) sf2Audition.stop();
    if (isRex2Mode()) rexSampler.stopAudition();
    if (isTrackerMode() && trackerSampleChosen) sf2Audition.stop();
    stopTransport(); source.setPosition(0); startAtNextPlay = true;
    detachRender();
    sampler.reset();
    sf2Sampler.reset();
    externalSampler.reset();
    rexSampler.reset();
    sampleVoices.reset();
    // Stop always returns the composition to its beginning, including when a sample is selected.
    if (isTrackerMode()) trackerSong.stop();
    attachRender();
}
void AudioEngine::seek(double seconds)
{
    if (! std::isfinite(seconds)) return;
    if (matchedActive.load())
    {
        matchedSource.setPosition(juce::jlimit(0.0, length(), seconds));
        startAtNextPlay = false;
        return;
    }
    if (isTrackerMode())
    {
        if (trackerSampleChosen) { sf2Audition.seek(juce::jlimit(0.0, length(), seconds)); return; }
        const double target = juce::jlimit(0.0, length(), seconds);
        // The renderer flushes its ring, so the consumer must be detached while it happens.
        detachRender();
        trackerSong.seek(target);
        attachRender();
        return;
    }
    if (auditionMode()) { sf2Audition.seek(juce::jlimit(0.0, length(), seconds)); return; }
    if (isRex2Mode()) { rexSampler.seekAudition(juce::jlimit(0.0, length(), seconds)); return; }
    source.setPosition(juce::jlimit(0.0, length(), seconds)); startAtNextPlay = false;
}
void AudioEngine::prepareMatchedTransport()
{
    int block = 512;
    if (hostMode.load(std::memory_order_acquire)) block = juce::jmax (1, hostBlockSize);
    else if (deviceMode)
    {
        const auto setup = devices.getAudioDeviceSetup();
        if (setup.bufferSize > 0) block = setup.bufferSize;
    }
    matchedSource.prepareToPlay (block, deviceSampleRate());
}

void AudioEngine::attachMatched()
{
    if (matchReader == nullptr) return;
    const bool streaming = deviceMode || hostMode.load(std::memory_order_acquire);
    // The same rule as attach(): a looping reader must read straight from the file. The read-ahead
    // buffer wraps on its own modulo the length, so after one pass it serves stale audio or
    // nothing and the loop sticks. The spectral audition loops for as long as Loop is on.
    const int readAheadSamples = streaming && ! matchReader->isLooping() ? 32768 : 0;
    matchedSource.setSource (matchReader.get(), readAheadSamples,
                             readAheadSamples > 0 ? &matchReadAhead : nullptr, matchedRate);
    matchedAttached = true;
}

bool AudioEngine::stopMatchedTransport()
{
    if (! hostMode.load(std::memory_order_acquire) && ! deviceMode)
    {
        matchedSource.setSource(nullptr);
        matchedAttached = false;
        return true;
    }
    const bool callbackAcknowledges = deviceMode
        || (hostMode.load(std::memory_order_acquire) && juce::Time::getMillisecondCounter() - lastHostBlockMs.load() < 250);
    if (callbackAcknowledges) { matchedSource.stop(); return false; }
    matchedSource.setSource(nullptr);
    matchedAttached = false;
    return true;
}

bool AudioEngine::setMatchedTransport(const juce::File& preparedFile)
{
    if (! preparedFile.existsAsFile()) return false;
    std::unique_ptr<juce::AudioFormatReader> decoded(formats.createReaderFor(preparedFile));
    if (! decoded || decoded->lengthInSamples <= 0 || decoded->sampleRate <= 0.0)
        return false;
    // Stop the ordinary transport through the same lifecycle, then attach the prepared result.
    const double matchedRateIn = decoded->sampleRate;
    stopTransport();
    if (isRex2Mode()) rexSampler.stopAudition();
    matchedActive.store(false);
    matchedSource.setSource(nullptr);
    matchedAttached = false;
    matchReader = std::make_unique<PreviewReaderSource>(
        std::unique_ptr<juce::AudioFormatReader>(decoded.release()));
    matchReader->setLooping(looping);
    matchedRate = matchedRateIn;
    prepareMatchedTransport();
    attachMatched();
    matchedFile = preparedFile;
    startAtNextPlay = true;
    matchedActive.store(true);
    return true;
}

void AudioEngine::setMatchedLooping(bool enabled)
{
    if (matchReader == nullptr || matchReader->isLooping() == enabled) return;
    if (! matchedAttached)
    {
        matchReader->setLooping(enabled);
        return;
    }
    // The read-ahead buffer is attached or removed by the loop state, exactly as setLooping()
    // rebuilds the ordinary transport: detach, flip, re-attach, keep the position and playback.
    const double positionBefore = matchedSource.getCurrentPosition();
    const bool resume = matchedSource.isPlaying();
    stopMatchedTransport();
    matchedSource.setSource(nullptr);
    matchedAttached = false;
    matchReader->setLooping(enabled);
    attachMatched();
    const double lengthNow = matchedRate > 0.0
        ? (double) matchReader->getTotalLength() / matchedRate : positionBefore;
    matchedSource.setPosition(juce::jlimit(0.0, lengthNow, positionBefore));
    startAtNextPlay = false;
    if (resume) matchedSource.start();
}

void AudioEngine::clearMatchedTransport()
{
    if (! matchedActive.load() && matchReader == nullptr) return;
    stopMatchedTransport();
    matchedActive.store(false);
    matchedSource.setSource(nullptr);
    matchedSource.setPosition(0);
    matchedAttached = false;
    matchReader.reset();
    matchedFile = juce::File();
    startAtNextPlay = true;
}

void AudioEngine::setVolume(float gain)
{
    source.setGain(std::isfinite(gain) ? juce::jlimit(0.0f,1.0f,gain) : 0.0f);
    output.gain = source.getGain();
}
void AudioEngine::setLooping(bool enabled)
{
    if (looping == enabled) return;
    looping = enabled;
    sampler.loop = enabled;
    sampleVoices.setLooping(enabled);
    if (matchReader != nullptr) setMatchedLooping(enabled);
    if (isTrackerMode())
    {
        if (trackerSampleChosen) sf2Audition.setLooping(enabled);
        else trackerSong.setLooping(enabled);
        return;
    }
    if (auditionMode()) { sf2Audition.setLooping(enabled); return; }
    if (isRex2Mode()) { rexSampler.setAuditionLoop(enabled); return; }
    if (! reader) return;
    auto positionBefore = position(); bool resume = isPlaying();
    stopTransport(); source.setSource(nullptr);
    reader->setLooping(looping); // read-ahead is detached before mutating its source.
    attach(); seek(positionBefore);
    if (resume) play();
}
void AudioEngine::setSelectionLoop(bool enabled, double startSeconds, double endSeconds)
{
    if (reader == nullptr) return;
    const bool valid = std::isfinite(startSeconds) && std::isfinite(endSeconds) && endSeconds > startSeconds;
    const bool active = enabled && valid;
    if (valid) reader->setLoopRange(startSeconds, endSeconds);
    else reader->clearLoopRange();
    reader->setRangeLooping(active);
    if (active == readerRangeLoop) return;
    // The read-ahead buffer is attached or removed here. Live range edits never rebuild: only the
    // first and the last active edit do, so a mouse drag keeps producing continuous audio.
    readerRangeLoop = active;
    const double positionBefore = position();
    const bool resume = isPlaying();
    source.setSource(nullptr);
    attach();
    seek(positionBefore);
    if (resume) play();
}
void AudioEngine::setMidiFragment(const juce::File& preparedFile)
{
    const auto next = preparedFile.existsAsFile() ? preparedFile : juce::File();
    if (next == midiFragment) return;
    midiFragment = next;
    // With MIDI preview off the sampler is empty anyway; the fragment is decoded on the next
    // toggle through midiSourceFile().
    if (! isMidiPreview()) return;
    const bool samplePath = playbackMode == PlaybackMode::AudioFile || playbackMode == PlaybackMode::None;
    if (! samplePath)
    {
        // Container voices cannot adopt a WAV; the time window still restricts them.
        applyMidiSelection();
        return;
    }
    // Clearing the fragment must put the loaded source back, not leave the fragment's PCM behind.
    const auto file = midiSourceFile();
    lastError.clear();
    MidiSampler::Decoded decoded;
    if (file.existsAsFile())
    {
        lastError = MidiSampler::decode(file, decoded);
        if (lastError.isNotEmpty())
        {
            midiFragment = juce::File();
            return;
        }
    }
    MidiSampler::Decoded previous;
    {
        const juce::ScopedLock callbackGuard(devices.getAudioCallbackLock());
        previous = sampler.release();
        sampleVoices.reset();
        if (decoded.samples.getNumSamples() > 0) sampler.adopt(std::move(decoded));
        applyMidiSelection();
    }
    previous = {}; // the old PCM dies only after the audio callback may run again
}

bool AudioEngine::setMidiPreview(bool enabled)
{
    if (enabled == isMidiPreview()) return true;
    lastError.clear();
    const bool wantsSample = enabled && midiSourceFile() != juce::File()
        && (playbackMode == PlaybackMode::AudioFile || playbackMode == PlaybackMode::None);
    MidiSampler::Decoded decoded;
    // The whole file is decoded before any state is touched, so ordinary preview continues to play
    // while the MIDI sample is prepared. Only the buffer swap needs the callback lock.
    if (wantsSample) lastError = MidiSampler::decode(midiSourceFile(), decoded);
    MidiSampler::Decoded previous;
    {
        const juce::ScopedLock callbackGuard(devices.getAudioCallbackLock());
        previous = sampler.release();
        sampleVoices.reset();
        if (wantsSample && lastError.isEmpty()) sampler.adopt(std::move(decoded));
        applyMidiSelection(); // a waveform selection survives a MIDI toggle
        output.midi = enabled && lastError.isEmpty();
    }
    previous = {}; // release the old decoded PCM only after the audio callback can run again
    if (deviceMode)
    {
        if (enabled && ! midiInputsConnected)
        {
            for (const auto& input : juce::MidiInput::getAvailableDevices())
                devices.setMidiInputDeviceEnabled(input.identifier,true);
            devices.addMidiInputDeviceCallback({},&output.collector); midiInputsConnected = true;
        }
        player.setSource(&output);
    }
    attachRender(); // re-attach after detachRender() also in host mode
    return lastError.isEmpty();
}
}
