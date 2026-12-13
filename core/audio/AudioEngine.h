#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include "MidiSampler.h"
#include "PreviewReaderSource.h"
#include "SampleAudition.h"
#include "core/sf2/Sf2Bank.h"
#include "core/sf2/Sf2KitSampler.h"
#include "core/rex/Rex2SlicePlayer.h"
#include "core/sampler/FileInstrument.h"
#include "core/sampler/ExternalKitSampler.h"
#include "core/audio/SampleVoicePlayer.h"
#include "core/tracker/TrackerDocument.h"
#include "core/tracker/TrackerSongRenderer.h"
#include "core/reason/ReasonPatch.h"
namespace sonicator {
enum class PlaybackMode
{
    None,
    AudioFile,
    SoundFont,
    ExternalKit,
    Rex2,
    Tracker,
    Disc
};

// Control methods are message-thread only. transport() also permits offline rendering.
class AudioEngine
{
public:
    explicit AudioEngine(bool openDevice = true);
    ~AudioEngine();
    PlaybackMode currentPlaybackMode() const { return playbackMode; }
    bool loadFile(const juce::File&);
    bool isReasonMode() const { return reasonMode; }
    const ReasonPatch& reasonPatch() const { return reasonMetadata; }
    int selectedReasonReference() const { return reasonReference; }
    bool selectReasonReference(int);
    void play();
    void pause();
    void stop();
    void seek(double seconds);
    void setVolume(float);
    void setLooping(bool);
    // Ordinary-file preview loops a waveform selection inside the transport instead of seeking from
    // the 30 Hz UI timer. Enabling it rebuilds the source without read-ahead, because a buffered
    // source would keep playing material from outside a range that is still being dragged; the
    // range itself then updates live through atomics. Other preview kinds keep the timer.
    void setSelectionLoop(bool enabled, double startSeconds, double endSeconds);
    bool setMidiPreview(bool);
    // A waveform selection restricts the next MIDI voices of an ordinary file or a selected
    // tracker/disc source to that range. Empty/invalid plays the whole source. SF2/EXS/NKI zone
    // maps and REX slice maps are unchanged.
    void setMidiSelection(double startSeconds, double endSeconds);
    // SF2 banks are presets of zones, not a single audio file. previewSoundFont selects a drum
    // preset (first drum bank if index < 0) and routes MIDI Preview to the kit sampler.
    bool previewSoundFont(const juce::File&, int presetIndex = -1);
    bool isSoundFontMode() const { return playbackMode == PlaybackMode::SoundFont; }
    juce::String soundFontPresetName() const { return sf2Sampler.presetName(); }
    int soundFontPresetCount() const { return (int) sf2Bank.presets().size(); }
    int soundFontPresetIndex() const { return sf2Sampler.presetIndex(); }
    juce::String soundFontPresetLabel(int index) const;
    bool selectSoundFontPreset(int index);
    // Unique audio sources used by the current preset, in deterministic first-use order. The
    // selected source feeds the waveform, ordinary Play and WAV export; MIDI keeps the preset map.
    const std::vector<SampleDescriptor>& soundFontSamples() const { return sf2Samples; }
    std::vector<SampleDescriptor> soundFontSamples(juce::String& error) const;
    SampleId soundFontSampleId() const { return sf2SampleId; }
    SampleAudioPtr soundFontSampleAudio() const { return sf2Sample; }
    bool selectSoundFontSample(SampleId);
    int soundFontActiveVoices() const { return sf2Sampler.activeVoices(); }
    juce::uint64 soundFontGeneration() const { return sf2Generation; }
    TriggerTelemetry::Snapshot lastSoundFontTrigger() const { return sf2Sampler.lastTrigger(); }
    // Built-in external-file instruments (EXS24 and supported NKI XML) share the sample browser,
    // audition and export behaviour with SF2. Presets stay SF2-only.
    bool isExternalInstrumentMode() const { return playbackMode == PlaybackMode::ExternalKit; }
    bool isSamplerInstrumentMode() const { return isSoundFontMode() || isExternalInstrumentMode(); }
    const std::vector<SampleDescriptor>& instrumentSamples() const
    { return isSoundFontMode() ? sf2Samples : externalInstrument.sources; }
    SampleId instrumentSampleId() const { return isSoundFontMode() ? sf2SampleId : externalSampleId; }
    SampleAudioPtr instrumentSampleAudio() const { return isSoundFontMode() ? sf2Sample : externalSample; }
    bool selectInstrumentSample(SampleId id)
    { return isSoundFontMode() ? selectSoundFontSample(id) : selectExternalSample(id); }
    juce::uint64 instrumentGeneration() const { return isSoundFontMode() ? sf2Generation : externalGeneration; }
    TriggerTelemetry::Snapshot lastInstrumentTrigger() const
    { return isSoundFontMode() ? sf2Sampler.lastTrigger() : externalSampler.lastTrigger(); }
    int instrumentActiveVoices() const
    { return isSoundFontMode() ? sf2Sampler.activeVoices() : externalSampler.activeVoices(); }
    int lastInstrumentMidiNote() const
    { return isSoundFontMode() ? sf2Sampler.midiMonitorNote() : externalSampler.midiMonitorNote(); }
    int lastInstrumentMidiLayers() const
    { return isSoundFontMode() ? sf2Sampler.midiMonitorLayers() : externalSampler.midiMonitorLayers(); }
    juce::String instrumentName() const
    {
        if (isSoundFontMode()) return sf2Sampler.presetName();
        if (externalInstrument.currentProgram >= 0
            && externalInstrument.currentProgram < (int) externalInstrument.programs.size())
            return externalInstrument.programs[(size_t) externalInstrument.currentProgram].name;
        return externalInstrument.name;
    }
    // Programs of a multi-program external bank (Kurzweil); empty for EXS24 and NKI.
    int instrumentProgramCount() const { return (int) externalInstrument.programs.size(); }
    juce::String instrumentProgramLabel(int index) const;
    int instrumentProgramIndex() const { return externalInstrument.currentProgram; }
    bool selectInstrumentProgram(int index);
    juce::StringArray instrumentWarnings() const { return externalInstrument.warnings; }
    // REX2 slices are a MIDI drum map starting at startNote (default 36). Gate stops a slice on
    // NoteOff; one-shot lets it ring out.
    bool previewRex2(const juce::File&, int startNote = 36);
    // Legacy tracker modules: the whole song and its individual source samples are separate
    // capabilities of one document. Selecting a sample stops the song but keeps its position.
    bool isTrackerMode() const { return playbackMode == PlaybackMode::Tracker; }
    // A standalone XI instrument has a source but no whole-song renderer.
    bool trackerHasSong() const;
    bool isTrackerSampleSelected() const { return trackerSampleChosen; }
    const TrackerDocumentInfo& trackerInfo() const;
    const std::vector<TrackerSampleSlot>& trackerSlots() const;
    SampleId selectedTrackerSampleId() const { return trackerSampleIdValue; }
    SampleAudioPtr trackerSampleAudio() const { return trackerSample; }
    juce::uint64 trackerSourceGeneration() const { return trackerGenerationValue; }
    int trackerUnderruns() const { return trackerSong.underruns(); }
    int trackerSampleActiveVoices() const { return sampleVoices.activeVoices(); }
    bool selectTrackerSample(SampleId);
    bool selectTrackerWholeSong();
    juce::String trackerSongTitle() const { return trackerSong.title(); }
    juce::String trackerSongFormat() const { return trackerSong.formatName(); }
    int trackerSongChannels() const { return trackerSong.channels(); }
    // A decoded source from a disc image. Ordinary Play auditions the whole immutable snapshot;
    // MIDI plays it chromatically with the same retained-source rules as a tracker sample.
    bool isDiscMode() const { return playbackMode == PlaybackMode::Disc; }
    SampleAudioPtr discSampleAudio() const { return discSample; }
    juce::uint64 discGeneration() const { return discGenerationValue; }
    int discActiveVoices() const { return sampleVoices.activeVoices(); }
    bool setDiscSample(const SampleAudioPtr&, bool looping, int64_t loopStart, int64_t loopEnd,
                       bool pingPong);
    void clearDiscSample();
    bool isRex2Mode() const { return playbackMode == PlaybackMode::Rex2; }
    int rexSliceCount() const { return rexSampler.sliceCount(); }
    int rexStartNote() const { return rexSampler.startNote(); }
    bool rexGateMode() const { return rexSampler.gateMode(); }
    std::shared_ptr<const Rex2Audio> rexAudio() const { return rexSampler.audio(); }
    std::vector<int64_t> rexSliceStarts() const { return rexSampler.sliceStarts(); }
    int rexLastMidiNote() const { return rexSampler.lastMidiNote(); }
    int rexActiveVoices() const { return rexSampler.activeVoices(); }
    float rexDecodedPeak() const { return rexSampler.decodedPeak(); }
    float rexLastVelocity() const { return rexSampler.lastVelocity(); }
    float rexMixPeak() const { return rexSampler.lastMixPeak(); }
    float outputPeak() const { return output.lastOutputPeak.load(); }
    // Hover audition for the cloud map: its own voice, never the preview transport.
    HoverAudition& hover() { return hoverAudition; }
    float outputGain() const { return output.gain.load(); }
    float rexFirstEnvelope() const { return rexSampler.firstVoiceEnvelope(); }
    double rexFirstPosition() const { return rexSampler.firstVoicePosition(); }
    std::vector<int> rexActiveSlices() const { return rexSampler.activeSlices(); }
    void setRexGateMode(bool enabled) { rexSampler.setGateMode(enabled); }
    bool isMidiPreview() const { return output.midi.load(); }
    void setMidiLooping(bool enabled) { sampler.loop = enabled; sampleVoices.setLooping(enabled); }
    void setSkipSilence(bool enabled) { skipSilence = enabled; sampler.skipSilence = enabled; }
    bool isSkipSilence() const { return skipSilence; }
    bool isPlaying() const
    {
        if (isTrackerMode()) return trackerSampleChosen ? sf2Audition.isPlaying() : trackerSong.isPlaying();
        if (matchedActive.load()) return matchedSource.isPlaying();
        switch (playbackMode)
        {
            case PlaybackMode::SoundFont:
            case PlaybackMode::ExternalKit:
            case PlaybackMode::Disc: return sf2Audition.isPlaying();
            case PlaybackMode::Rex2: return rexSampler.auditionPlaying();
            case PlaybackMode::AudioFile:
            case PlaybackMode::None:
            case PlaybackMode::Tracker: break;
        }
        return source.isPlaying();
    }
    bool isLooping() const { return looping; }
    float getVolume() const { return source.getGain(); }
    double position() const
    {
        if (isTrackerMode()) return trackerSampleChosen ? sf2Audition.position() : trackerSong.position();
        if (matchedActive.load()) return matchedSource.getCurrentPosition();
        switch (playbackMode)
        {
            case PlaybackMode::SoundFont:
            case PlaybackMode::ExternalKit:
            case PlaybackMode::Disc: return sf2Audition.position();
            case PlaybackMode::Rex2: return rexSampler.auditionSeconds();
            case PlaybackMode::AudioFile:
            case PlaybackMode::None:
            case PlaybackMode::Tracker: break;
        }
        return source.getCurrentPosition();
    }
    double length() const
    {
        if (isTrackerMode()) return trackerSampleChosen ? sf2Audition.length() : trackerSong.length();
        if (matchedActive.load()) return matchedSource.getLengthInSeconds();
        switch (playbackMode)
        {
            case PlaybackMode::SoundFont:
            case PlaybackMode::ExternalKit:
            case PlaybackMode::Disc: return sf2Audition.length();
            case PlaybackMode::Rex2: return rexSampler.lengthSeconds();
            case PlaybackMode::AudioFile:
            case PlaybackMode::None:
            case PlaybackMode::Tracker: break;
        }
        return source.getLengthInSeconds();
    }
    juce::String error() const { return lastError; }
    juce::AudioTransportSource& transport() { return source; }
    // The prepared Match result is a second, independent transport. It never replaces the
    // original reader, MIDI sampler, REX slices or container state, so stopping Match returns
    // to exactly the source the user selected. Message thread only.
    bool setMatchedTransport(const juce::File& preparedFile);
    void clearMatchedTransport();
    // Loop inside the prepared result (used by the spectral audition); the ordinary transport's
    // Loop toggle keeps its own state.
    void setMatchedLooping(bool enabled);
    // MIDI preview source override: a prepared fragment (the masked spectral selection) becomes
    // the sampler's whole sample, so a key plays exactly what Play auditions. An empty file
    // restores the loaded source. The time selection still restricts container voices.
    void setMidiFragment(const juce::File& preparedFile);
    juce::File midiFragmentFile() const { return midiFragment; }
    // The file MIDI preview decodes: the fragment while one is set, otherwise the loaded file.
    juce::File midiSourceFile() const
    {
        return midiFragment.existsAsFile() ? midiFragment : loadedFile;
    }
    bool hasMatchedTransport() const { return matchedActive.load(); }
    juce::File matchedTransportFile() const { return matchedFile; }
    juce::AudioDeviceManager& deviceManager() { return devices; }
    // Host mode: a plugin processor owns the audio path instead of an AudioDeviceManager. The
    // engine never opens a device; startHostAudio() is called from prepareToPlay() and
    // processHostBlock() from processBlock(), so preview audio and host MIDI follow the host
    // sample rate and run only while the host renders.
    void startHostAudio(double sampleRate, int maximumBlockSize);
    void stopHostAudio();
    void processHostBlock(juce::AudioBuffer<float>& buffer, const juce::MidiBuffer& midi);
    void servicePendingHostActions();
    bool isHostAudio() const { return hostMode.load(std::memory_order_acquire); }
    uint64_t hostAudioLockSkips() const { return hostLockSkipped.load(std::memory_order_relaxed); }
    // Offline render of the same PreviewOutput used by the device callback. Tests use it to
    // verify the complete MIDI -> sampler -> mix path without an audio device.
    void preparePreviewBlock(int blockSize);
    void renderPreviewBlock(juce::AudioBuffer<float>&, int numSamples);
    MidiEventQueue& midiCollector() { return output.collector; }
private:
    ReasonPatch reasonMetadata;
    bool reasonMode = false;
    int reasonReference = -1;
    bool deviceMode, looping = false;
    std::atomic<bool> hostMode { false }, hostRenderAttached { false };
    std::atomic<uint64_t> hostLockSkipped { 0 };
    double hostSampleRate = 44100.0;
    int hostBlockSize = 256;
    std::atomic<juce::uint32> lastHostBlockMs { 0 };
    bool skipSilence = false, startAtNextPlay = true, midiInputsConnected = false;
    bool readerRangeLoop = false;
    double audibleStart = -1;
    double midiSelectionStart = 0, midiSelectionEnd = 0;
    juce::File loadedFile;
    double inputRate = 0;
    juce::String lastError;
    juce::AudioFormatManager formats;
    juce::AudioDeviceManager devices;
    juce::TimeSliceThread readAhead { "Preview read-ahead" };
    juce::TimeSliceThread matchReadAhead { "Matched preview read-ahead" };
    std::unique_ptr<PreviewReaderSource> reader;
    juce::AudioTransportSource source;
    std::unique_ptr<PreviewReaderSource> matchReader;
    juce::AudioTransportSource matchedSource;
    std::atomic<bool> matchedActive { false };
    juce::File matchedFile;
    bool matchedAttached = false;
    double matchedRate = 44100.0;
    // Set by the panel when a 2D spectral selection has a prepared WAV; MIDI preview then plays
    // that fragment instead of the untouched source.
    juce::File midiFragment;
    bool stopMatchedTransport();
    void attachMatched();
    void prepareMatchedTransport();
    MidiSampler sampler;
    Sf2KitSampler sf2Sampler;
    Sf2Bank sf2Bank;
    std::vector<SampleDescriptor> sf2Samples;
    SampleId sf2SampleId = invalidSampleId;
    SampleAudioPtr sf2Sample;
    PlaybackMode playbackMode = PlaybackMode::None;
    juce::uint64 sf2Generation = 0;
    ExternalKitSampler externalSampler;
    FileInstrument externalInstrument;
    SampleId externalSampleId = invalidSampleId;
    SampleAudioPtr externalSample;
    juce::uint64 externalGeneration = 0;
    Rex2SlicePlayer rexSampler;
    SampleAudition sf2Audition;
    HoverAudition hoverAudition;
    std::unique_ptr<TrackerDocument> trackerDocument;
    TrackerSongRenderer trackerSong;
    SampleVoicePlayer sampleVoices;
    bool trackerSampleChosen = false;
    SampleId trackerSampleIdValue = invalidSampleId;
    SampleAudioPtr trackerSample;
    juce::uint64 trackerGenerationValue = 0;
    SampleAudioPtr discSample;
    juce::uint64 discGenerationValue = 0;
    PreviewOutput output {source,sampler,sf2Sampler,rexSampler,sf2Audition,externalSampler,trackerSong,sampleVoices,&hoverAudition,&matchedSource,&matchedActive};
    juce::AudioSourcePlayer player;
    void attach();
    // Drops the ordinary-file transport before another preview kind takes over. Without it a long
    // file keeps sounding under a disc, instrument or tracker source.
    void releaseFileTransport();
    void detachRender();
    void attachRender();
    bool stopTransport();
    void clearContainers();
    void applyMidiSelection();
    bool refreshSoundFontSamples(bool selectFirstPlayable);
    bool previewFileInstrument(const juce::File&);
    bool previewTracker(const juce::File&);
    bool refreshExternalSamples(bool selectFirstPlayable);
    bool selectExternalSample(SampleId);
    bool auditionMode() const
    {
        return playbackMode == PlaybackMode::SoundFont
            || playbackMode == PlaybackMode::ExternalKit
            || playbackMode == PlaybackMode::Disc;
    }
    double deviceSampleRate() const;
};
}
