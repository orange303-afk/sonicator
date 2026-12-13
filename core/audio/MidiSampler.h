#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include "core/sf2/Sf2KitSampler.h"
#include "core/rex/Rex2SlicePlayer.h"
#include "SampleAudition.h"
#include "HoverAudition.h"
#include "SampleVoicePlayer.h"
#include "core/sampler/ExternalKitSampler.h"
#include "core/tracker/TrackerSongRenderer.h"
#include <array>
#include <atomic>
namespace sonicator {
int64_t firstAudibleFrame(juce::AudioFormatReader&);
// Bounded multi-producer MIDI queue. SysEx is rejected before storage. Audio never waits:
// a contended drain defers events to the next block; input contention/overflow requests panic.
class MidiEventQueue final : public juce::MidiInputCallback
{
public:
    static constexpr int capacity = 2048;
    void handleIncomingMidiMessage(juce::MidiInput*,const juce::MidiMessage& m) override { push(m); }
    void push(const juce::MidiMessage&);
    bool drain(juce::MidiBuffer&); // true means overflow panic (release all voices).
private:
    struct Event { std::array<juce::uint8,3> bytes {}; int size = 0; };
    std::array<Event,capacity> events;
    int count = 0;
    std::atomic_flag busy = ATOMIC_FLAG_INIT;
    std::atomic<bool> panic {false};
};
// Sample publication/load and reset are message-thread operations. load() and clear() require the
// output callback to be detached; decode()+adopt()/release() let a caller prepare the PCM entirely
// outside the lock and then swap it under the audio callback lock, so toggling MIDI Preview does
// not stop ordinary playback. render() and voices are audio-thread only; scalar options are atomic
// snapshots per note.
class MidiSampler
{
public:
    struct Decoded
    {
        juce::AudioBuffer<float> samples;
        double inputRate = 44100;
        int64_t onset = 0;
    };
    // Decodes one file without touching sampler state. Safe on the message thread while audio runs.
    static juce::String decode(const juce::File&, Decoded&);
    // Installs decoded PCM and resets voices. The caller must hold the audio callback lock.
    void adopt(Decoded&&);
    // Moves the installed PCM out and resets voices. The caller must hold the audio callback lock
    // and should let the returned data die after releasing it, off the audio thread.
    Decoded release();
    juce::String load(const juce::File&);
    void clear();
    void prepare(double rate);
    void reset();
    void render(juce::AudioBuffer<float>&,int start,int count,const juce::MidiBuffer&);
    int activeVoices() const;
    int64_t silenceStart() const { return onset; }
    // Restricts the next voices to a time range of the loaded sample; an empty/invalid range
    // plays the whole sample. Captured per voice at NoteOn, so ringing notes are not retuned.
    void setRange(double startSeconds,double endSeconds);
    void clearRange();
    std::atomic<bool> skipSilence {false}, loop {false};
private:
    struct Voice
    {
        bool active = false, releasing = false, looping = false, sustained = false;
        int note = 0, channel = 1, age = 0, attackFrames = 1, releaseFrames = 1;
        int64_t startFrame = 0, endFrame = 0;
        double position = 0, increment = 1;
        float envelope = 0, releaseStep = 0, velocity = 0;
    };
    std::array<Voice,16> voices;
    std::array<bool,16> sustain {};
    juce::AudioBuffer<float> samples;
    double inputRate = 44100, outputRate = 44100;
    int64_t onset = 0;
    std::atomic<int64_t> rangeStart {0}, rangeEnd {-1};
    void event(const juce::MidiMessage&);
    void renderRange(juce::AudioBuffer<float>&,int start,int count);
    void release(Voice&);
};
enum class PreviewRoute : int
{
    Transport = 0,
    MidiSampler,
    Sf2Kit,
    ExternalKit,
    RexSlice,
    TrackerSong,
    TrackerSampleMidi,
    DiscMidi
};

class PreviewOutput final : public juce::AudioSource
{
public:
    PreviewOutput(juce::AudioTransportSource& t,MidiSampler& s,Sf2KitSampler& f,Rex2SlicePlayer& r,
                  SampleAudition& a,ExternalKitSampler& e,TrackerSongRenderer& ts,
                  SampleVoicePlayer& sv,HoverAudition* h = nullptr,
                  juce::AudioTransportSource* matched = nullptr,
                  std::atomic<bool>* matchedEnabled = nullptr)
        : transport(t),sampler(s),sf2(f),rex(r),audition(a),external(e),tracker(ts),sampleVoices(sv),
          hover(h),matchedTransport(matched),matchedActive(matchedEnabled) {}
    void prepareToPlay(int,double) override;
    void releaseResources() override { transport.releaseResources(); }
    void getNextAudioBlock(const juce::AudioSourceChannelInfo&) override;
    MidiEventQueue collector;
    std::atomic<bool> midi {false};
    std::atomic<PreviewRoute> route { PreviewRoute::Transport };
    std::atomic<bool> deferTransportStop { false };
    std::atomic<bool> transportMutedByMidi { false };
    std::atomic<bool> stopTransportRequested { false };
    std::atomic<float> gain {0.7f};
    std::atomic<float> lastOutputPeak {0.0f};
private:
    juce::AudioTransportSource& transport;
    MidiSampler& sampler;
    Sf2KitSampler& sf2;
    Rex2SlicePlayer& rex;
    SampleAudition& audition;
    ExternalKitSampler& external;
    TrackerSongRenderer& tracker;
    SampleVoicePlayer& sampleVoices;
    HoverAudition* hover;
    // The prepared Match result is its own transport. The original MIDI sampler and container
    // stay loaded, so a NoteOn plays the untouched source and never a double-shifted copy.
    juce::AudioTransportSource* matchedTransport = nullptr;
    std::atomic<bool>* matchedActive = nullptr;
    juce::MidiBuffer messages;
    juce::AudioBuffer<float> midiBuffer;
};
}
