#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "core/audio/AudioEngine.h"
#include "core/audio/MidiSampler.h"
#include "Sf2TestBank.h"
#include "TestHelpers.h"
#include <atomic>
#include <thread>
using namespace sonicator;
TEST_CASE("Oversized output callbacks chunk the transport as well as MIDI", "[audio][auto-preview]")
{
    struct Probe final : juce::PositionableAudioSource
    {
        int largest = 0, calls = 0; juce::int64 position = 0;
        void prepareToPlay(int,double) override {} void releaseResources() override {}
        void getNextAudioBlock(const juce::AudioSourceChannelInfo& info) override
        { largest = juce::jmax(largest,info.numSamples); ++calls; position += info.numSamples; info.clearActiveBufferRegion(); }
        void setNextReadPosition(juce::int64 p) override { position = p; }
        juce::int64 getNextReadPosition() const override { return position; }
        juce::int64 getTotalLength() const override { return 100000; }
        bool isLooping() const override { return false; }
    } probe;
    juce::AudioTransportSource transport; transport.setSource(&probe);
    MidiSampler sampler; Sf2KitSampler kit; Rex2SlicePlayer rex; SampleAudition audition; ExternalKitSampler external; TrackerSongRenderer tracker; SampleVoicePlayer voices; PreviewOutput output(transport,sampler,kit,rex,audition,external,tracker,voices); output.prepareToPlay(64,44100);
    transport.start(); juce::AudioBuffer<float> buffer(2,600);
    buffer.setSample(0,0,0.123f); output.getNextAudioBlock({&buffer,16,512});
    REQUIRE(probe.largest <= 64); REQUIRE(probe.calls == 8); REQUIRE(probe.position == 512);
    REQUIRE(buffer.getSample(0,0) == 0.123f);
    output.releaseResources(); transport.setSource(nullptr);
}
TEST_CASE("MIDI note starts interrupt auto preview", "[audio][auto-preview]")
{
    TestDirectory t; auto file = t.wave();
    juce::AudioFormatManager formats; formats.registerBasicFormats();
    juce::AudioFormatReaderSource reader(formats.createReaderFor(file),true);
    juce::AudioTransportSource transport; transport.setSource(&reader,0,nullptr,44100);
    MidiSampler sampler; Sf2KitSampler kit; Rex2SlicePlayer rex; SampleAudition audition; ExternalKitSampler external; TrackerSongRenderer tracker; SampleVoicePlayer voices; REQUIRE(sampler.load(file).isEmpty());
    PreviewOutput output(transport,sampler,kit,rex,audition,external,tracker,voices); output.prepareToPlay(128,44100); output.midi = true;
    transport.start(); juce::AudioBuffer<float> buffer(2,512);
    output.getNextAudioBlock({&buffer,0,512});
    REQUIRE(buffer.getMagnitude(0,512) > 0.5f);
    REQUIRE(transport.getCurrentPosition() > 0.01);
    output.collector.push(juce::MidiMessage::noteOn(1,72,1.0f));
    output.getNextAudioBlock({&buffer,0,512}); REQUIRE(sampler.activeVoices() == 1);
    REQUIRE_FALSE(transport.isPlaying());
    output.releaseResources(); transport.setSource(nullptr);
}
TEST_CASE("MIDI input rejects SysEx and bounds overflow without stuck notes", "[audio][midi]")
{
    MidiEventQueue queue; juce::MidiBuffer midi; midi.ensureSize(65536);
    std::vector<juce::uint8> payload(20000,1);
    queue.push(juce::MidiMessage::createSysExMessage(payload.data(),(int) payload.size()));
    REQUIRE_FALSE(queue.drain(midi)); REQUIRE(midi.isEmpty());
    for (int i = 0; i < MidiEventQueue::capacity; ++i) queue.push(juce::MidiMessage::noteOn(1,60,1.0f));
    REQUIRE_FALSE(queue.drain(midi)); REQUIRE(midi.getNumEvents() == MidiEventQueue::capacity);
    midi.clear();
    for (int i = 0; i <= MidiEventQueue::capacity; ++i) queue.push(juce::MidiMessage::noteOn(1,60,1.0f));
    REQUIRE(queue.drain(midi)); REQUIRE(midi.isEmpty());
}
TEST_CASE("MIDI sampler renders polyphony with short attack and release", "[audio][midi]")
{
    TestDirectory t; MidiSampler sampler;
    REQUIRE(sampler.load(t.wave("long.wav",440,1,44100*3)).isEmpty());
    sampler.prepare(44100);
    juce::AudioBuffer<float> buffer(2,512);
    juce::MidiBuffer notes; notes.addEvent(juce::MidiMessage::noteOn(1,60,1.0f),0);
    sampler.render(buffer,0,512,notes);
    REQUIRE(buffer.getSample(0,0) == 0.0f);
    REQUIRE(buffer.getMagnitude(0,512) > 0.1f);
    REQUIRE(sampler.activeVoices() == 1);
    notes.clear(); notes.addEvent(juce::MidiMessage::noteOn(1,67,0.8f),0);
    sampler.render(buffer,0,512,notes);
    REQUIRE(sampler.activeVoices() == 2);
    notes.clear(); notes.addEvent(juce::MidiMessage::noteOff(1,60),0); notes.addEvent(juce::MidiMessage::noteOff(1,67),0);
    sampler.render(buffer,0,512,notes);
    REQUIRE(sampler.activeVoices() == 2);
    notes.clear(); sampler.render(buffer,0,512,notes);
    REQUIRE(sampler.activeVoices() == 0);
}
TEST_CASE("Skip Silence detects a frame before the first nonzero sample", "[audio][silence]")
{
    TestDirectory t; auto file = t.wave("silence.wav",0,2,44100);
    // Rewrite a single frame of the second channel after 1000 silent frames.
    { juce::FileOutputStream out(file); REQUIRE(out.setPosition(44+1000*4+2)); out.writeShort(1000); }
    MidiSampler sampler; REQUIRE(sampler.load(file).isEmpty());
    REQUIRE(sampler.silenceStart() == 999);
    AudioEngine engine(false); REQUIRE(engine.loadFile(file)); engine.setSkipSilence(true); engine.play();
    REQUIRE(engine.position() == Catch::Approx(999.0/44100).margin(0.0001));
}
TEST_CASE("Non looping preview reaches EOF without automatically restarting", "[audio][regression]")
{
    TestDirectory t; AudioEngine engine(false); REQUIRE(engine.loadFile(t.wave("short.wav",440,1,4096)));
    engine.transport().prepareToPlay(256,44100); engine.play();
    juce::AudioBuffer<float> buffer(2,256);
    for (int i = 0; i < 40; ++i) engine.transport().getNextAudioBlock({&buffer,0,256});
    REQUIRE_FALSE(engine.isLooping()); REQUIRE_FALSE(engine.isPlaying());
    REQUIRE(buffer.getMagnitude(0,256) == 0);
    engine.transport().releaseResources();
}
TEST_CASE("MIDI pitch is chromatic and Skip Silence affects the next voice only", "[audio][midi]")
{
    TestDirectory t; MidiSampler sampler; REQUIRE(sampler.load(t.wave("tone.wav",440,1,44100*3)).isEmpty());
    sampler.prepare(44100); juce::AudioBuffer<float> block(2,4096);
    auto crossings = [&](int note)
    {
        sampler.reset(); juce::MidiBuffer midi; midi.addEvent(juce::MidiMessage::noteOn(1,note,1.0f),0);
        sampler.render(block,0,4096,midi);
        int n = 0; for (int i = 513; i < 4096; ++i)
            if (block.getSample(0,i-1) <= 0 && block.getSample(0,i) > 0) ++n;
        return n;
    };
    const int base = crossings(60), octave = crossings(72);
    REQUIRE(base > 30); REQUIRE(octave >= base*2-2); REQUIRE(octave <= base*2+2);
    auto file = t.wave("leading.wav",0,1,44100);
    { juce::FileOutputStream out(file); REQUIRE(out.setPosition(44+2000*2));
      for (int i = 0; i < 2048; ++i) out.writeShort(10000); }
    REQUIRE(sampler.load(file).isEmpty()); sampler.prepare(44100);
    juce::MidiBuffer note; note.addEvent(juce::MidiMessage::noteOn(1,60,1.0f),0);
    sampler.render(block,0,256,note); REQUIRE(block.getMagnitude(0,256) == 0);
    sampler.skipSilence = true;
    note.clear(); sampler.render(block,0,256,note); REQUIRE(block.getMagnitude(0,256) == 0);
    note.addEvent(juce::MidiMessage::noteOn(1,64,1.0f),0);
    sampler.render(block,0,256,note); REQUIRE(block.getMagnitude(0,256) > 0.05f);
}
TEST_CASE("MIDI selection starts, stops and loops at the waveform range", "[audio][midi][selection]")
{
    TestDirectory t;
    auto file = t.wave("leading.wav", 440, 1, 44100 * 2);
    REQUIRE(TestDirectory::zeroFrames(file, 0, 44100));
    MidiSampler sampler;
    REQUIRE(sampler.load(file).isEmpty()); sampler.prepare(44100);
    juce::AudioBuffer<float> block(2, 512);
    juce::MidiBuffer note, empty;
    note.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
    // No selection: the whole sample starts at zero, which is silent here.
    sampler.render(block, 0, 512, note);
    REQUIRE(block.getMagnitude(0, 512) == 0.0f);
    // A range starts the note at its beginning instead.
    sampler.reset(); sampler.setRange(1.0, 1.25);
    sampler.render(block, 0, 512, note);
    REQUIRE(block.getMagnitude(0, 512) > 0.05f);
    // One-shot: the voice ends at the selected range end.
    for (int i = 0; i < 30; ++i) sampler.render(block, 0, 512, empty);
    REQUIRE(sampler.activeVoices() == 0);
    // Loop: the voice wraps inside the range and keeps sounding.
    sampler.loop = true; sampler.reset(); sampler.setRange(1.0, 1.1);
    sampler.render(block, 0, 512, note);
    bool audible = false;
    for (int i = 0; i < 30; ++i)
    {
        sampler.render(block, 0, 512, empty);
        if (block.getMagnitude(0, 512) > 0.01f) audible = true;
    }
    REQUIRE(audible);
    REQUIRE(sampler.activeVoices() == 1);
    sampler.clearRange(); sampler.loop = false;
}

TEST_CASE("MIDI selection applies to a decoded source sample", "[audio][midi][selection]")
{
    SampleAudio audio;
    audio.sampleRate = 44100; audio.channels = 1; audio.frames = 44100 * 2;
    audio.left.assign((size_t) audio.frames, 0.0f);
    for (int64_t i = 44100; i < audio.frames; ++i) audio.left[(size_t) i] = 0.3f;
    const auto source = std::make_shared<const SampleAudio>(audio);
    SampleVoicePlayer voices; voices.setSource(source, false, 0, 0, false); voices.prepare(44100);
    juce::AudioBuffer<float> block(2, 512);
    juce::MidiBuffer note, empty;
    note.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
    voices.render(block, 0, 512, note);
    REQUIRE(voices.activeVoices() == 1);
    REQUIRE(block.getMagnitude(0, 512) == 0.0f);
    voices.reset(); voices.setRange(1.0, 1.25);
    voices.render(block, 0, 512, note);
    REQUIRE(voices.activeVoices() == 1);
    REQUIRE(block.getMagnitude(0, 512) > 0.02f);
    for (int i = 0; i < 30; ++i) voices.render(block, 0, 512, empty);
    REQUIRE(voices.activeVoices() == 0);
    voices.setLooping(true); voices.reset(); voices.setRange(1.0, 1.1);
    voices.render(block, 0, 512, note);
    for (int i = 0; i < 30; ++i) voices.render(block, 0, 512, empty);
    REQUIRE(voices.activeVoices() == 1);
}
TEST_CASE("MIDI voices are bounded and the output honours buffer offsets", "[audio][midi]")
{
    TestDirectory t; MidiSampler sampler; REQUIRE(sampler.load(t.wave()).isEmpty()); sampler.prepare(48000);
    juce::AudioBuffer<float> buffer(2,1024); juce::MidiBuffer midi;
    for (int i = 0; i < 20; ++i) midi.addEvent(juce::MidiMessage::noteOn(1,40+i,1.0f),0);
    buffer.clear(); buffer.setSample(0,0,0.123f); sampler.render(buffer,128,512,midi);
    REQUIRE(buffer.getSample(0,0) == 0.123f); REQUIRE(sampler.activeVoices() == 16);
    midi.clear(); midi.addEvent(juce::MidiMessage::allNotesOff(1),0);
    sampler.render(buffer,128,512,midi); midi.clear(); sampler.render(buffer,128,512,midi);
    REQUIRE(sampler.activeVoices() == 0);
}
TEST_CASE("Silent and oversized samples have explicit MIDI behaviour", "[audio][midi]")
{
    TestDirectory t; MidiSampler sampler;
    REQUIRE(sampler.load(t.wave("silent.wav",0)).isEmpty()); REQUIRE(sampler.silenceStart() == 0);
    sampler.skipSilence = true; sampler.loop = true; sampler.prepare(44100);
    juce::AudioBuffer<float> buffer(2,256); juce::MidiBuffer note;
    note.addEvent(juce::MidiMessage::noteOn(1,60,1.0f),0);
    sampler.render(buffer,0,256,note); REQUIRE(buffer.getMagnitude(0,256) == 0);
    auto large = t.dir.getChildFile("too-large.wav");
    constexpr int bytes = 80*1024*1024; // 160 MiB decoded stereo float.
    {
        auto out = large.createOutputStream(); REQUIRE(out != nullptr);
        out->write("RIFF",4); out->writeInt(bytes+36); out->write("WAVEfmt ",8);
        out->writeInt(16); out->writeShort(1); out->writeShort(2); out->writeInt(44100);
        out->writeInt(176400); out->writeShort(4); out->writeShort(16);
        out->write("data",4); out->writeInt(bytes);
        REQUIRE(out->setPosition((int64_t) bytes+43)); out->writeByte(0);
    }
    REQUIRE(sampler.load(large).contains("128 MiB")); REQUIRE(sampler.activeVoices() == 0);
}
TEST_CASE("Audio preview actually renders, resamples, loops and stops", "[audio]")
{
    TestDirectory t;
    AudioEngine engine(false);
    REQUIRE(engine.loadFile(t.wave()));
    REQUIRE_FALSE(engine.isPlaying());
    engine.transport().prepareToPlay(256, 48000);
    REQUIRE(engine.length() == Catch::Approx(1.0).margin(0.001));
    engine.setVolume(0.5f);
    engine.play();
    juce::AudioBuffer<float> buffer(2,256);
    for (int i = 0; i < 4; ++i) engine.transport().getNextAudioBlock({&buffer,0,256});
    REQUIRE(buffer.getMagnitude(0,256) > 0.3f);
    REQUIRE(buffer.getMagnitude(0,256) < 0.41f);
    REQUIRE(engine.position() > 0.01);
    engine.seek(-10); REQUIRE(engine.position() == 0);
    engine.seek(999); REQUIRE(engine.position() == Catch::Approx(1).margin(0.001));
    engine.setLooping(true); engine.seek(0.99); engine.play();
    for (int i = 0; i < 8; ++i) engine.transport().getNextAudioBlock({&buffer,0,256});
    REQUIRE(engine.isPlaying());
    REQUIRE(engine.position() < 0.1);
    engine.stop();
    REQUIRE_FALSE(engine.isPlaying()); REQUIRE(engine.position() == 0);
    engine.setVolume(-1); REQUIRE(engine.getVolume() == 0);
    engine.setVolume(5); REQUIRE(engine.getVolume() == 1);
    REQUIRE_FALSE(engine.loadFile(t.dir.getChildFile("absent.wav")));
    REQUIRE(engine.error().isNotEmpty());
    REQUIRE(engine.length() == 0);
}

TEST_CASE("MIDI preview gain is 20 percent louder without boosting audition", "[audio][midi-gain]")
{
    TestDirectory t;
    const auto file = t.wave("tone.wav", 220, 1, 44100);
    const auto bankFile = sf2test::writeBank(t, std::vector<juce::int16>(44100, 8192),
        { { "tone", 0, 44100, 0, 0, 44100 } },
        { { "Instrument", { { 60, 60, 0, 127, 0 } } } }, { { "Preset", 0, 0, { { 0 } } } });
    for (int route = 0; route < 3; ++route)
    {
        INFO("MIDI route " << route);
        juce::AudioTransportSource transport;
        MidiSampler sampler; Sf2KitSampler kit; Rex2SlicePlayer rex; SampleAudition audition; ExternalKitSampler external;
        TrackerSongRenderer tracker; SampleVoicePlayer voices;
        REQUIRE(sampler.load(file).isEmpty());
        Sf2Bank bank; juce::String error;
        REQUIRE(bank.load(bankFile, error)); REQUIRE(kit.load(bank, 0, error));
        SampleAudio audio;
        audio.sampleRate = 44100; audio.channels = 1; audio.frames = 44100; audio.left.assign(44100, 0.1f);
        const auto held = std::make_shared<const SampleAudio>(audio);
        FileInstrument instrument;
        SampleDescriptor descriptor; descriptor.id = 0; descriptor.frameCount = audio.frames;
        descriptor.sampleRate = audio.sampleRate; descriptor.channels = 1;
        instrument.sources.push_back(descriptor); instrument.audio.push_back(held);
        ExternalZone zone; zone.sampleIndex = 0; zone.end = audio.frames; instrument.zones.push_back(zone);
        REQUIRE(external.load(instrument, error));
        PreviewOutput output(transport, sampler, kit, rex, audition, external, tracker, voices);
        output.prepareToPlay(128, 44100);
        output.midi = true;
        output.route = route == 1 ? PreviewRoute::Sf2Kit
                     : (route == 2 ? PreviewRoute::ExternalKit : PreviewRoute::MidiSampler);
        output.gain = 0.5f;
        juce::AudioBuffer<float> reference(2, 512), actual(2, 544);
        juce::MidiBuffer notes; notes.addEvent(juce::MidiMessage::noteOn(1, 60, 0.5f), 0);
        if (route == 0) sampler.render(reference, 0, 512, notes);
        else if (route == 1) kit.render(reference, 0, 512, notes);
        else external.render(reference, 0, 512, notes);
        output.prepareToPlay(128, 44100);
        audition.setAudio(held); audition.play(false);
        actual.clear(); actual.setSample(0, 0, 0.123f);
        output.collector.push(juce::MidiMessage::controllerEvent(1, 64, 127));
        output.collector.push(juce::MidiMessage::noteOn(1, 60, 0.5f));
        output.getNextAudioBlock({ &actual, 16, 512 });
        REQUIRE(actual.getSample(0, 0) == 0.123f);
        for (int i : { 100, 200, 400, 511 })
            REQUIRE(actual.getSample(0, 16 + i)
                == Catch::Approx((reference.getSample(0, i) * 3.5f + 0.1f) * 0.5f).margin(0.00001f));
        output.prepareToPlay(128, 44100);
        audition.setAudio(held); audition.play(false);
        output.getNextAudioBlock({ &actual, 16, 512 });
        REQUIRE(actual.getSample(0, 116) == Catch::Approx(0.05f).margin(0.00001f));
        output.collector.push(juce::MidiMessage::controllerEvent(1, 64, 127));
        output.collector.push(juce::MidiMessage::noteOn(1, 60, 0.5f));
        output.getNextAudioBlock({ &actual, 16, 512 });
        for (int i = 0; i <= MidiEventQueue::capacity; ++i)
            output.collector.push(juce::MidiMessage::noteOn(1, 60, 0.5f));
        output.getNextAudioBlock({ &actual, 16, 512 });
        REQUIRE(actual.getSample(0, 116) == Catch::Approx(0.05f).margin(0.00001f)); // Panic, not audition.
        if (route == 0)
        {
            // An overflow may have dropped pedal-up. Panic must clear the old sustain state.
            output.collector.push(juce::MidiMessage::noteOn(1, 60, 0.5f));
            output.getNextAudioBlock({ &actual, 16, 512 });
            output.collector.push(juce::MidiMessage::noteOff(1, 60));
            output.getNextAudioBlock({ &actual, 16, 512 });
            output.getNextAudioBlock({ &actual, 16, 512 });
            REQUIRE(sampler.activeVoices() == 0);
        }
    }
}

TEST_CASE("Dense MIDI preview stays within the output safety knee", "[audio][midi-gain]")
{
    TestDirectory t;
    MidiSampler sampler; REQUIRE(sampler.load(t.wave()).isEmpty());
    Sf2KitSampler kit; Rex2SlicePlayer rex; SampleAudition audition; ExternalKitSampler external;
    TrackerSongRenderer tracker; SampleVoicePlayer voices;
    juce::AudioTransportSource transport;
    PreviewOutput output(transport, sampler, kit, rex, audition, external, tracker, voices);
    output.prepareToPlay(128, 44100); output.midi = true; output.gain = 1.0f;
    for (int i = 0; i < 16; ++i) output.collector.push(juce::MidiMessage::noteOn(1, 60, 1.0f));
    juce::AudioBuffer<float> buffer(2, 1024);
    output.getNextAudioBlock({ &buffer, 0, 1024 });
    REQUIRE(buffer.getMagnitude(0, 1024) > 0.9f);
    REQUIRE(buffer.getMagnitude(0, 1024) <= 1.0f);
}

TEST_CASE("Enabling MIDI preview does not boost ordinary transport", "[audio][midi-gain]")
{
    TestDirectory t;
    const auto file = t.wave();
    juce::AudioFormatManager formats; formats.registerBasicFormats();
    juce::AudioFormatReaderSource reader(formats.createReaderFor(file), true);
    juce::AudioFormatReaderSource referenceReader(formats.createReaderFor(file), true);
    juce::AudioTransportSource transport, reference;
    transport.setSource(&reader, 0, nullptr, 44100);
    reference.setSource(&referenceReader, 0, nullptr, 44100);
    MidiSampler sampler; Sf2KitSampler kit; Rex2SlicePlayer rex; SampleAudition audition; ExternalKitSampler external;
    TrackerSongRenderer tracker; SampleVoicePlayer voices;
    PreviewOutput output(transport, sampler, kit, rex, audition, external, tracker, voices);
    output.prepareToPlay(128, 44100); output.midi = true; output.gain = 0.5f;
    reference.prepareToPlay(128, 44100);
    transport.setGain(0.5f); reference.setGain(0.5f);
    transport.start(); reference.start();
    juce::AudioBuffer<float> actual(2, 128), expected(2, 128);
    output.getNextAudioBlock({ &actual, 0, 128 });
    reference.getNextAudioBlock({ &expected, 0, 128 });
    for (int i : { 50, 100, 127 })
        REQUIRE(actual.getSample(0, i) == Catch::Approx(expected.getSample(0, i)).margin(0.00001f));
    output.releaseResources(); reference.releaseResources();
    transport.setSource(nullptr); reference.setSource(nullptr);
}
TEST_CASE("Host audio renders the preview from processHostBlock", "[audio][host]")
{
    TestDirectory t; auto file = t.wave("preview.wav", 440.0, 2, 44100);
    AudioEngine engine(false);
    REQUIRE_FALSE(engine.isHostAudio());
    engine.startHostAudio(48000, 256);
    REQUIRE(engine.isHostAudio());
    REQUIRE(engine.loadFile(file));
    engine.play();
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;
    float peak = 0.0f;
    for (int block = 0; block < 4; ++block)
    {
        buffer.clear();
        engine.processHostBlock(buffer, midi);
        peak = juce::jmax(peak, buffer.getMagnitude(0, 256));
    }
    REQUIRE(peak > 0.01f);
    engine.stopHostAudio();
    REQUIRE_FALSE(engine.isHostAudio());
}
TEST_CASE("Host MIDI from processHostBlock reaches the sampler", "[audio][host]")
{
    TestDirectory t; auto file = t.wave("midi.wav", 220.0, 1, 44100);
    AudioEngine engine(false);
    engine.startHostAudio(44100, 256);
    REQUIRE(engine.loadFile(file));
    REQUIRE(engine.setMidiPreview(true));
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
    for (int block = 0; block < 4; ++block)
    {
        buffer.clear();
        engine.processHostBlock(buffer, midi);
        midi.clear();
    }
    REQUIRE(engine.outputPeak() > 0.01f);
    engine.stopHostAudio();
}
TEST_CASE("Toggling MIDI Preview keeps an ordinary preview playing", "[audio][midi]")
{
    TestDirectory t; auto file = t.wave("midi-toggle.wav", 440.0, 2, 44100 * 2);
    AudioEngine engine(false);
    REQUIRE(engine.loadFile(file));
    engine.preparePreviewBlock(256);
    engine.play();
    juce::AudioBuffer<float> buffer(2, 256);
    for (int i = 0; i < 4; ++i) engine.renderPreviewBlock(buffer, 256);
    const auto before = engine.position();
    REQUIRE(before > 0.0);
    REQUIRE(engine.setMidiPreview(true));
    REQUIRE(engine.isPlaying());
    REQUIRE(engine.position() == Catch::Approx(before).margin(0.01));
    buffer.clear();
    engine.renderPreviewBlock(buffer, 256);
    REQUIRE(buffer.getMagnitude(0, 256) > 0.01f);
    REQUIRE(engine.position() > before);
    const auto afterEnable = engine.position();
    REQUIRE(engine.setMidiPreview(false));
    REQUIRE(engine.isPlaying());
    REQUIRE(engine.position() == Catch::Approx(afterEnable).margin(0.01));
    buffer.clear();
    engine.renderPreviewBlock(buffer, 256);
    REQUIRE(buffer.getMagnitude(0, 256) > 0.01f);
    engine.stop();
}
TEST_CASE("Host transport stop is acknowledged instead of timing out", "[audio][host]")
{
    TestDirectory t; auto file = t.wave("stop.wav", 440.0, 2, 44100 * 4);
    AudioEngine engine(false);
    engine.startHostAudio(48000, 256);
    REQUIRE(engine.loadFile(file));
    engine.play();
    // The host callback keeps running on another thread, exactly as a DAW does while a user
    // changes the selection.
    std::atomic<bool> rendering { true };
    std::thread host([&engine, &rendering]
    {
        juce::AudioBuffer<float> block(2, 256);
        juce::MidiBuffer midi;
        while (rendering.load())
        {
            block.clear();
            engine.processHostBlock(block, midi);
            juce::Thread::sleep(2);
        }
    });
    juce::Thread::sleep(20);
    const auto started = juce::Time::getMillisecondCounterHiRes();
    engine.stop();
    const auto elapsed = juce::Time::getMillisecondCounterHiRes() - started;
    rendering.store(false);
    host.join();
    INFO("stop took " << elapsed << " ms");
    REQUIRE(elapsed < 200.0);
    engine.stopHostAudio();
}

TEST_CASE("Host audio callback does not block when callback lock is held", "[audio][host]")
{
    TestDirectory t;
    auto file = t.wave("contend.wav", 440.0, 2, 44100 * 2);
    AudioEngine engine(false);
    engine.startHostAudio(44100, 256);
    REQUIRE(engine.loadFile(file));
    engine.play();

    std::atomic<bool> holdLock { true };
    std::atomic<bool> lockAcquired { false };
    std::thread blocker([&]
    {
        const juce::ScopedLock lock(engine.deviceManager().getAudioCallbackLock());
        lockAcquired.store(true);
        while (holdLock.load()) juce::Thread::sleep(5);
    });
    while (! lockAcquired.load()) juce::Thread::sleep(1);

    juce::AudioBuffer<float> block(2, 256);
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < 256; ++i) block.setSample(ch, i, 0.5f);
    juce::MidiBuffer midi;
    const auto started = juce::Time::getMillisecondCounterHiRes();
    engine.processHostBlock(block, midi);
    const auto elapsed = juce::Time::getMillisecondCounterHiRes() - started;

    holdLock.store(false);
    blocker.join();

    REQUIRE(elapsed < 50.0);
    REQUIRE(block.getMagnitude(0, 256) == 0.0f);
    REQUIRE(engine.hostAudioLockSkips() >= 1);
    engine.stopHostAudio();
}

TEST_CASE("Host MIDI NoteOn defers transport stop and mutes transport immediately", "[audio][host]")
{
    TestDirectory t;
    auto file = t.wave("midi_defer.wav", 440.0, 2, 44100 * 2);
    AudioEngine engine(false);
    engine.startHostAudio(44100, 256);
    REQUIRE(engine.loadFile(file));
    REQUIRE(engine.setMidiPreview(true));
    engine.play();
    REQUIRE(engine.isPlaying());

    juce::AudioBuffer<float> block(2, 256);
    juce::MidiBuffer noteOn;
    noteOn.addEvent(juce::MidiMessage::noteOn(1, 60, 0.8f), 0);
    engine.processHostBlock(block, noteOn);

    // Real-time thread requested deferred stop instead of stopping AudioTransportSource inline.
    REQUIRE(engine.isPlaying());
    engine.servicePendingHostActions();
    REQUIRE_FALSE(engine.isPlaying());

    engine.stopHostAudio();
}

TEST_CASE("AudioEngine PlaybackMode transitions cleanly across sources", "[audio]")
{
    TestDirectory t;
    const auto wavFile = t.wave("mode_test.wav");
    const auto sf2File = sf2test::writeBank(t, std::vector<juce::int16>(44100, 8192),
        { { "tone", 0, 44100, 0, 0, 44100 } },
        { { "Instrument", { { 60, 60, 0, 127, 0 } } } },
        { { "Preset", 0, 0, { { 0 } } } });

    AudioEngine engine(false);
    REQUIRE(engine.currentPlaybackMode() == PlaybackMode::None);
    REQUIRE_FALSE(engine.isSoundFontMode());
    REQUIRE_FALSE(engine.isDiscMode());

    REQUIRE(engine.loadFile(wavFile));
    REQUIRE(engine.currentPlaybackMode() == PlaybackMode::AudioFile);
    REQUIRE_FALSE(engine.isSamplerInstrumentMode());

    REQUIRE(engine.previewSoundFont(sf2File));
    REQUIRE(engine.currentPlaybackMode() == PlaybackMode::SoundFont);
    REQUIRE(engine.isSoundFontMode());
    REQUIRE_FALSE(engine.isExternalInstrumentMode());
    REQUIRE_FALSE(engine.isTrackerMode());

    SampleAudio discAudio;
    discAudio.sampleRate = 44100.0;
    discAudio.channels = 1;
    discAudio.frames = 1024;
    discAudio.left.assign(1024, 0.2f);
    REQUIRE(engine.setDiscSample(std::make_shared<const SampleAudio>(discAudio), false, 0, 0, false));
    REQUIRE(engine.currentPlaybackMode() == PlaybackMode::Disc);
    REQUIRE(engine.isDiscMode());
    REQUIRE_FALSE(engine.isSoundFontMode());

    engine.clearDiscSample();
    REQUIRE(engine.currentPlaybackMode() == PlaybackMode::None);
    REQUIRE_FALSE(engine.isDiscMode());
}
