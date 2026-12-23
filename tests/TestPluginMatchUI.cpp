#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "plugin/PluginProcessor.h"
#include "plugin/PluginState.h"
#include "ui/MainComponent.h"
#include "ui/preview/PreviewPanel.h"
#include "core/database/SampleRepository.h"
#include "core/audio/SonicatorFormats.h"
#include "core/rex/Rex2Decoder.h"
#include "TestHelpers.h"
#include <cmath>
#include <cstring>
#include <thread>

using namespace sonicator;

namespace
{
juce::File writeLoop (const juce::File& file, double seconds = 8.0)
{
    file.deleteFile();
    std::unique_ptr<juce::OutputStream> stream (file.createOutputStream());
    REQUIRE (stream != nullptr);
    auto options = juce::AudioFormatWriterOptions {}
        .withSampleRate (44100.0).withNumChannels (1).withBitsPerSample (16);
    juce::WavAudioFormat wav;
    auto writer = wav.createWriterFor (stream, options);
    REQUIRE (writer != nullptr);
    const int frames = (int) std::llround (seconds * 44100.0);
    juce::AudioBuffer<float> buffer (1, frames);
    for (int i = 0; i < frames; ++i)
        buffer.setSample (0, i, 0.4f * std::sin (juce::MathConstants<float>::twoPi * 440.0f
                                                 * (float) i / 44100.0f));
    writer->writeFromAudioSampleBuffer (buffer, 0, frames);
    writer->flush();
    return file;
}

void press (juce::Button& button)
{
    button.setToggleState (! button.getToggleState(), juce::dontSendNotification);
    if (button.onClick) button.onClick();
}

struct PreviewMatchHarness
{
    TestDirectory t;
    AudioEngine engine { false };
    PreviewPanel preview { engine, t.dir.getChildFile ("cache"), t.dir.getChildFile ("exports") };
    PluginMatchPreferences preferences;
    plugin::HostTempoValue tempo { true, 128.0, 1 };
    juce::File sourceFile, secondFile;
    MatchSource source, secondSource;

    PreviewMatchHarness()
    {
        sourceFile = writeLoop (t.dir.getChildFile ("loop.wav"));
        source.identity = "catalog:1:" + sourceFile.getFullPathName();
        source.sourceFrames = (int64_t) std::llround (8.0 * 44100.0);
        source.sampleRate = 44100.0;
        source.channels = 1;
        source.structure = MatchStructure::loop;
        source.bpm = 120.0;
        source.bpmState = MetadataState::known;
        source.keyTonic = 9; // A
        source.keyMode = "minor";
        source.keyState = MetadataState::known;
        source.metadataRevision = 3;

        PluginMatchContext context;
        context.getPreferences = [this] { return preferences; };
        context.setPreferences = [this] (const PluginMatchPreferences& next) { preferences = next; };
        context.hostTempo = [this] { return tempo; };
        secondFile = writeLoop (t.dir.getChildFile ("second.wav"), 2.0);
        secondSource = source;
        secondSource.identity = "catalog:2:" + secondFile.getFullPathName();
        secondSource.sourceFrames = (int64_t) std::llround (2.0 * 44100.0);
        secondSource.metadataRevision = 4;
        context.sourceInfo = [this] (const juce::File& file, int64_t& size, int64_t& modified)
            -> std::optional<MatchSource>
        {
            if (file == sourceFile)
            {
                size = sourceFile.getSize();
                modified = sourceFile.getLastModificationTime().toMilliseconds();
                return source;
            }
            if (file == secondFile)
            {
                size = secondFile.getSize();
                modified = secondFile.getLastModificationTime().toMilliseconds();
                return secondSource;
            }
            return std::nullopt;
        };
        preview.setPluginMatchContext (std::move (context));
        preview.setSize (620, 420);
        REQUIRE (preview.loadFile (sourceFile, false));
    }

    juce::ToggleButton& toggle (const juce::String& id)
    {
        auto* component = findDescendantWithID (preview, id);
        REQUIRE (component != nullptr);
        auto* button = dynamic_cast<juce::ToggleButton*> (component);
        REQUIRE (button != nullptr);
        return *button;
    }
};
} // namespace

TEST_CASE ("The standalone window has no match controls", "[plugin-match][ui]")
{
    TestDirectory t;
    const auto catalog = t.dir.getChildFile ("standalone.sqlite");
    { Database db (catalog); SampleRepository repo (db); repo.createTables(); }
    MainComponent window (catalog, false, {}, t.dir.getChildFile ("settings.json"));
    CHECK_FALSE (window.matchControlsVisible());
    CHECK (findDescendantWithID (window, "pluginMatchBpm") == nullptr);
}

TEST_CASE ("The plugin places independent match toggles by Play and Stop", "[plugin-match][ui]")
{
    TestDirectory t;
    const auto catalog = t.dir.getChildFile ("plugin.sqlite");
    { Database db (catalog); SampleRepository repo (db); repo.createTables(); }
    plugin::PluginProcessor processor (catalog, t.dir.getChildFile ("settings.json"));
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    auto* main = editor->findChildWithID ("pluginMain");
    REQUIRE (main != nullptr);
    auto* browser = dynamic_cast<MainComponent*> (main);
    REQUIRE (browser != nullptr);
    REQUIRE (browser->matchControlsVisible());

    for (int percent : { 100, 125 })
    {
        main->setTransform (juce::AffineTransform::scale ((float) percent / 100.0f));
        main->setBounds (0, 0, 880, 580);
        main->resized();
        auto* bpm = dynamic_cast<juce::ToggleButton*> (findDescendantWithID (*main, "pluginMatchBpm"));
        auto* scale = dynamic_cast<juce::ToggleButton*> (findDescendantWithID (*main, "pluginMatchScale"));
        auto* play = findDescendantWithID (*main, "previewPlay");
        REQUIRE (bpm != nullptr);
        REQUIRE (scale != nullptr);
        REQUIRE (play != nullptr);
        CHECK (bpm->isVisible());
        CHECK (scale->isVisible());
        CHECK_FALSE (bpm->getToggleState());
        CHECK_FALSE (scale->getToggleState());
        // Same transport group: directly below the Play/Stop row, not over the volume slider.
        auto* row = bpm->getParentComponent();
        REQUIRE (row != nullptr);
        auto* format = findDescendantWithID(*main, "previewFormat");
        auto* stop = findDescendantWithID(*main, "previewStop");
        REQUIRE(format != nullptr);
        REQUIRE(stop != nullptr);
        CHECK(play->getY() >= format->getBottom());
        CHECK(stop->getY() >= format->getBottom());
        CHECK (row->getY() >= play->getBottom());
        CHECK (row->getX() == play->getX());
    }

    auto* bpm = dynamic_cast<juce::ToggleButton*> (findDescendantWithID (*main, "pluginMatchBpm"));
    auto* scale = dynamic_cast<juce::ToggleButton*> (findDescendantWithID (*main, "pluginMatchScale"));
    press (*bpm);
    CHECK (processor.pluginState().match.matchBpm);
    CHECK_FALSE (processor.pluginState().match.matchScale);
    CHECK_FALSE (scale->getToggleState());
    press (*scale);
    CHECK (processor.pluginState().match.matchBpm);
    CHECK (processor.pluginState().match.matchScale);
}

TEST_CASE ("A restored project sets the toggles without autoplay", "[plugin-match][ui][state]")
{
    TestDirectory t;
    const auto catalog = t.dir.getChildFile ("restore.sqlite");
    { Database db (catalog); SampleRepository repo (db); repo.createTables(); }
    plugin::PluginProcessor processor (catalog, t.dir.getChildFile ("settings.json"));
    plugin::PluginState state;
    state.match.matchScale = true;
    state.match.targetTonic = 9;
    state.match.targetMode = TargetMode::major;
    const auto block = state.toMemoryBlock();
    processor.setStateInformation (block.getData(), (int) block.getSize());

    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    auto* main = editor->findChildWithID ("pluginMain");
    REQUIRE (main != nullptr);
    auto* scale = dynamic_cast<juce::ToggleButton*> (findDescendantWithID (*main, "pluginMatchScale"));
    auto* bpm = dynamic_cast<juce::ToggleButton*> (findDescendantWithID (*main, "pluginMatchBpm"));
    auto* tonic = dynamic_cast<juce::ComboBox*> (findDescendantWithID (*main, "pluginMatchTonic"));
    auto* mode = dynamic_cast<juce::ComboBox*> (findDescendantWithID (*main, "pluginMatchMode"));
    REQUIRE (scale != nullptr);
    REQUIRE (bpm != nullptr);
    REQUIRE (tonic != nullptr);
    REQUIRE (mode != nullptr);
    CHECK (scale->getToggleState());
    CHECK_FALSE (bpm->getToggleState());
    CHECK (tonic->getSelectedId() == 10);
    CHECK (mode->getSelectedId() == 2);
    CHECK_FALSE (processor.engine().isPlaying());
}

TEST_CASE ("Match BPM prepares one WAV for the waveform and keeps the source identity",
           "[plugin-match][ui][integration]")
{
    PreviewMatchHarness harness;
    const auto originalModified = harness.sourceFile.getLastModificationTime().toMilliseconds();
    press (harness.toggle ("pluginMatchBpm"));
    REQUIRE (harness.preferences.matchBpm);
    REQUIRE (harness.preview.waitForMatchedPreview (8000));

    CHECK (harness.preview.matchedPreviewActive());
    CHECK (harness.preview.matchedPreviewFile().existsAsFile());
    CHECK (harness.preview.matchedPreviewFile().isAChildOf (harness.t.dir.getChildFile ("exports")));
    CHECK (harness.preview.loadedFilePath() == harness.sourceFile);
    CHECK (harness.preview.waveformLength() == Catch::Approx (7.5).margin (0.01));
    CHECK (harness.preview.waveformLength() != Catch::Approx (8.0));
    CHECK_FALSE (harness.preview.sourceIsEditable());
    CHECK (harness.engine.hasMatchedTransport());
    CHECK (harness.sourceFile.getLastModificationTime().toMilliseconds() == originalModified);

    press (harness.toggle ("pluginMatchBpm"));
    CHECK_FALSE (harness.preview.matchedPreviewActive());
    CHECK_FALSE (harness.engine.hasMatchedTransport());
    CHECK (harness.preview.waveformLength() == Catch::Approx (8.0).margin (0.01));
    CHECK (harness.preview.sourceIsEditable());
}

TEST_CASE ("Match Scale transposes in the same length and refuses a mode conversion",
           "[plugin-match][ui][integration]")
{
    PreviewMatchHarness harness;
    harness.preferences.matchScale = true;
    harness.preferences.targetTonic = 0; // C minor
    harness.preferences.targetMode = TargetMode::minor;
    harness.preview.applyPluginMatchPreferences (harness.preferences);
    auto* scale = dynamic_cast<juce::ToggleButton*> (findDescendantWithID (harness.preview, "pluginMatchScale"));
    REQUIRE (scale != nullptr);
    REQUIRE (harness.preferences.matchScale);
    REQUIRE (harness.preview.waitForMatchedPreview (8000));
    CHECK (harness.preview.matchedPreviewActive());
    CHECK (harness.preview.waveformLength() == Catch::Approx (8.0).margin (0.01));
    auto* status = dynamic_cast<juce::Label*> (findDescendantWithID (harness.preview, "pluginMatchStatus"));
    REQUIRE (status != nullptr);
    CHECK (status->getText().contains ("+3 st"));

    // A minor to C major is not a pitch shift; the panel says so and plays no result.
    auto* mode = dynamic_cast<juce::ComboBox*> (findDescendantWithID (harness.preview, "pluginMatchMode"));
    REQUIRE (mode != nullptr);
    mode->setSelectedId (2, juce::sendNotificationSync);
    harness.preferences.targetMode = TargetMode::major;
    harness.preview.applyPluginMatchPreferences (harness.preferences);
    harness.preview.waitForMatchedPreview (3000);
    CHECK_FALSE (harness.preview.matchedPreviewActive());
    CHECK (status->getText().contains ("Mode mismatch"));
}

TEST_CASE ("Stop during preparation prevents Auto Preview from starting", "[plugin-match][ui][integration]")
{
    PreviewMatchHarness harness;
    REQUIRE (harness.preview.autoPreviewEnabled());
    press (harness.toggle ("pluginMatchBpm"));
    harness.preview.stopPlayback();
    REQUIRE (harness.preview.waitForMatchedPreview (8000));
    CHECK (harness.preview.matchedPreviewActive());
    CHECK_FALSE (harness.engine.isPlaying());
}

TEST_CASE ("A matched transport keeps the original source loaded for MIDI", "[plugin-match][engine]")
{
    TestDirectory t;
    const auto sourceFile = writeLoop (t.dir.getChildFile ("original.wav"), 8.0);
    const auto prepared = writeLoop (t.dir.getChildFile ("prepared.wav"), 7.5);
    AudioEngine engine (false);
    REQUIRE (engine.loadFile (sourceFile));
    const auto originalLength = engine.length();
    CHECK (originalLength == Catch::Approx (8.0).margin (0.01));
    REQUIRE (engine.setMatchedTransport (prepared));
    CHECK (engine.hasMatchedTransport());
    CHECK (engine.length() == Catch::Approx (7.5).margin (0.01));
    engine.play();
    engine.seek (1.0);
    CHECK (engine.position() == Catch::Approx (1.0).margin (0.01));
    engine.clearMatchedTransport();
    CHECK_FALSE (engine.hasMatchedTransport());
    CHECK (engine.length() == Catch::Approx (8.0).margin (0.01));
}

TEST_CASE ("A matched result renders audio at the host rate and survives a suspended stop",
           "[plugin-match][engine][ui]")
{
    TestDirectory t;
    const auto sourceFile = writeLoop (t.dir.getChildFile ("render-source.wav"), 2.0);
    const auto prepared = writeLoop (t.dir.getChildFile ("render-prepared.wav"), 2.0);
    AudioEngine engine (false);
    REQUIRE (engine.loadFile (sourceFile));
    REQUIRE (engine.setMatchedTransport (prepared));
    engine.startHostAudio (48000.0, 512);
    engine.play();
    juce::AudioBuffer<float> buffer (2, 512);
    juce::MidiBuffer midi;
    float peak = 0.0f;
    for (int i = 0; i < 60 && peak < 0.001f; ++i)
    {
        std::this_thread::sleep_for (std::chrono::milliseconds (10));
        buffer.clear();
        engine.processHostBlock (buffer, midi);
        peak = juce::jmax (peak, buffer.getMagnitude (0, buffer.getNumSamples()));
    }
    CHECK (peak > 0.001f); // a prepared transport that is not prepared renders silence or crashes
    CHECK (engine.length() == Catch::Approx (2.0).margin (0.02));

    // A host that stopped sending blocks detaches the transport; a later Play must reattach it.
    engine.stopHostAudio();
    engine.stop();
    engine.play();
    engine.preparePreviewBlock (512);
    peak = 0.0f;
    for (int i = 0; i < 60 && peak < 0.001f; ++i)
    {
        std::this_thread::sleep_for (std::chrono::milliseconds (10));
        buffer.clear();
        engine.renderPreviewBlock (buffer, 512);
        peak = juce::jmax (peak, buffer.getMagnitude (0, buffer.getNumSamples()));
    }
    CHECK (peak > 0.001f);
}

TEST_CASE ("Selecting another file invalidates the previous matched result",
           "[plugin-match][ui][integration]")
{
    PreviewMatchHarness harness;
    press (harness.toggle ("pluginMatchBpm"));
    REQUIRE (harness.preview.waitForMatchedPreview (8000));
    REQUIRE (harness.preview.matchedPreviewIsCurrent());
    REQUIRE (harness.engine.length() == Catch::Approx (7.5).margin (0.01));

    REQUIRE (harness.preview.loadFile (harness.secondFile, false));
    CHECK_FALSE (harness.preview.matchedPreviewIsCurrent());
    CHECK (harness.engine.length() == Catch::Approx (2.0).margin (0.02));

    REQUIRE (harness.preview.waitForMatchedPreview (8000));
    CHECK (harness.preview.matchedPreviewIsCurrent());
    CHECK (harness.preview.waveformLength() == Catch::Approx (1.875).margin (0.01));
    CHECK (harness.preview.matchedPreviewFile().getFileName().contains ("second"));
}

TEST_CASE ("A host tempo change settles after the debounce and does not stay Preparing",
           "[plugin-match][ui][integration]")
{
    PreviewMatchHarness harness;
    press (harness.toggle ("pluginMatchBpm"));
    REQUIRE (harness.preview.waitForMatchedPreview (8000));
    const auto now = (juce::uint64) juce::Time::getMillisecondCounter();
    harness.tempo.bpm = 130.0;
    ++harness.tempo.revision;
    harness.preview.tickMatchForTest (now);
    harness.preview.tickMatchForTest (now + 300);
    REQUIRE (harness.preview.waitForMatchedPreview (8000));
    CHECK (harness.preview.matchedPreviewIsCurrent());
    CHECK (harness.preview.waveformLength() == Catch::Approx (8.0 * 120.0 / 130.0).margin (0.01));
}

TEST_CASE ("An invalid host tempo invalidates a Ready result", "[plugin-match][ui][integration]")
{
    PreviewMatchHarness harness;
    press (harness.toggle ("pluginMatchBpm"));
    REQUIRE (harness.preview.waitForMatchedPreview (8000));
    REQUIRE (harness.preview.matchedPreviewIsCurrent());
    harness.tempo.valid = false;
    ++harness.tempo.revision;
    const auto now = (juce::uint64) juce::Time::getMillisecondCounter();
    harness.preview.tickMatchForTest (now);
    harness.preview.tickMatchForTest (now + 300);
    CHECK_FALSE (harness.preview.matchedPreviewIsCurrent());
    CHECK_FALSE (harness.engine.hasMatchedTransport());
    auto* status = dynamic_cast<juce::Label*> (findDescendantWithID (harness.preview, "pluginMatchStatus"));
    REQUIRE (status != nullptr);
    CHECK (status->getText().contains ("Host tempo unavailable"));
    CHECK (harness.preview.matchPanel()->preferences().matchBpm); // intent is kept
}

TEST_CASE ("Restoring a project never starts prepared audio", "[plugin-match][ui][integration]")
{
    PreviewMatchHarness harness;
    auto prefs = harness.preferences;
    prefs.matchBpm = true;
    harness.preview.applyPluginMatchPreferences (prefs);
    REQUIRE (harness.preview.waitForMatchedPreview (8000));
    CHECK (harness.preview.matchedPreviewIsCurrent());
    CHECK_FALSE (harness.engine.isPlaying());
}

TEST_CASE ("The visible Stop button cancels Auto Preview during preparation",
           "[plugin-match][ui][integration]")
{
    PreviewMatchHarness harness;
    REQUIRE (harness.preview.autoPreviewEnabled());
    press (harness.toggle ("pluginMatchBpm"));
    auto* stop = findDescendantWithID (harness.preview, "previewStop");
    REQUIRE (stop != nullptr);
    auto* button = dynamic_cast<juce::Button*> (stop);
    REQUIRE (button != nullptr);
    if (button->onClick) button->onClick();
    REQUIRE (harness.preview.waitForMatchedPreview (8000));
    CHECK (harness.preview.matchedPreviewIsCurrent());
    CHECK_FALSE (harness.engine.isPlaying());
}

TEST_CASE ("A new editor clears a matched transport left by the previous one",
           "[plugin-match][ui][integration]")
{
    PreviewMatchHarness harness;
    press (harness.toggle ("pluginMatchBpm"));
    REQUIRE (harness.preview.waitForMatchedPreview (8000));
    REQUIRE (harness.engine.hasMatchedTransport());

    PreviewPanel second (harness.engine, harness.t.dir.getChildFile ("cache2"),
                         harness.t.dir.getChildFile ("exports2"));
    PluginMatchContext context;
    context.getPreferences = [] { return PluginMatchPreferences {}; };
    context.setPreferences = [] (const PluginMatchPreferences&) {};
    context.hostTempo = [] { return plugin::HostTempoValue {}; };
    context.sourceInfo = [] (const juce::File&, int64_t&, int64_t&) -> std::optional<MatchSource>
    {
        return std::nullopt;
    };
    second.setPluginMatchContext (std::move (context));
    REQUIRE (second.loadFile (harness.secondFile, false));
    CHECK_FALSE (harness.engine.hasMatchedTransport());
    CHECK (harness.engine.length() == Catch::Approx (2.0).margin (0.02));
}

TEST_CASE ("A metadata revision change re-prepares the result", "[plugin-match][ui][integration]")
{
    PreviewMatchHarness harness;
    press (harness.toggle ("pluginMatchBpm"));
    REQUIRE (harness.preview.waitForMatchedPreview (8000));
    const auto firstFile = harness.preview.matchedPreviewFile();
    harness.source.metadataRevision = 9;
    const auto now = (juce::uint64) juce::Time::getMillisecondCounter() + 2000;
    harness.preview.tickMatchForTest (now);
    REQUIRE (harness.preview.waitForMatchedPreview (8000));
    CHECK (harness.preview.matchedPreviewIsCurrent());
    CHECK (harness.preview.matchedPreviewFile() != firstFile);
}

namespace
{
class UIFakePlayHead final : public juce::AudioPlayHead
{
public:
    bool valid = true;
    double bpm = 128.0;
    juce::Optional<PositionInfo> getPosition() const override
    {
        if (! valid) return {};
        PositionInfo pos;
        pos.setIsPlaying (true);
        pos.setBpm (bpm);
        return pos;
    }
};

struct UIDwopWriter
{
    std::vector<juce::uint8> bytes;
    juce::uint32 word = 0;
    int bitsUsed = 0;

    void writeBit (bool bit)
    {
        word = (word << 1) | (bit ? 1u : 0u);
        if (++bitsUsed == 32) flush();
    }

    void writeBits (juce::uint32 value, int count)
    {
        for (int i = count - 1; i >= 0; --i)
            writeBit (((value >> i) & 1u) != 0);
    }

    void flush()
    {
        bytes.push_back ((juce::uint8) ((word >> 24) & 0xff));
        bytes.push_back ((juce::uint8) ((word >> 16) & 0xff));
        bytes.push_back ((juce::uint8) ((word >> 8) & 0xff));
        bytes.push_back ((juce::uint8) (word & 0xff));
        word = 0;
        bitsUsed = 0;
    }

    std::vector<juce::uint8> finish()
    {
        if (bitsUsed > 0)
        {
            word <<= (32 - bitsUsed);
            flush();
        }
        return bytes;
    }
};

std::vector<juce::uint8> encodeTestDwop (const std::vector<int16_t>& pcm)
{
    struct State { int32_t d[5] = {}; juce::uint32 a[5] = { 2560, 2560, 2560, 2560, 2560 }; juce::uint32 j = 2; int rbits = 0; };
    State s;
    UIDwopWriter writer;
    for (int16_t sample : pcm)
    {
        juce::uint32 minimum = s.a[0];
        int index = 0;
        for (int i = 1; i < 5; ++i)
            if (s.a[i] < minimum) { minimum = s.a[i]; index = i; }
        juce::uint32 step = ((minimum * 3u) + 36u) >> 7;
        if (step == 0) step = 1;
        int32_t base = 0;
        for (int i = 0; i < index; ++i) base += s.d[i];
        const int32_t signed2x = (int32_t) sample * 2 - base;
        const juce::uint32 code = signed2x >= 0 ? (juce::uint32) signed2x : (juce::uint32) (-signed2x - 1);
        juce::uint32 prefix = 0;
        int win = 7;
        while (code >= prefix + step)
        {
            writer.writeBit (false);
            prefix += step;
            if (--win == 0) { step <<= 2; win = 7; }
        }
        writer.writeBit (true);
        if (step < s.j)
        {
            for (juce::uint32 c = s.j >> 1; step < c; c >>= 1) { s.j = c; --s.rbits; }
        }
        else
        {
            while (step >= s.j)
            {
                const auto p = s.j;
                s.j <<= 1;
                ++s.rbits;
                if (s.j <= p) { s.j = p; break; }
            }
        }
        const juce::uint32 rem = code - prefix;
        const juce::uint32 thr = s.j - step;
        if (rem < thr)
        {
            if (s.rbits > 0) writer.writeBits (rem, s.rbits);
        }
        else
        {
            const juce::uint32 v = rem + thr;
            if (s.rbits > 0) writer.writeBits (v >> 1, s.rbits);
            writer.writeBit ((v & 1u) != 0);
        }
        switch (index)
        {
            case 0: { const int32_t t0 = signed2x - s.d[0], t1 = t0 - s.d[1], t2 = t1 - s.d[2]; s.d[4] = t2 - s.d[3]; s.d[3] = t2; s.d[2] = t1; s.d[1] = t0; s.d[0] = signed2x; break; }
            case 1: { const int32_t t1 = signed2x - s.d[1], t2 = t1 - s.d[2], n0 = s.d[0] + signed2x; s.d[4] = t2 - s.d[3]; s.d[3] = t2; s.d[2] = t1; s.d[1] = signed2x; s.d[0] = n0; break; }
            case 2: { const int32_t n1 = s.d[1] + signed2x, n0 = s.d[0] + n1, t = signed2x - s.d[2]; s.d[4] = t - s.d[3]; s.d[3] = t; s.d[2] = signed2x; s.d[1] = n1; s.d[0] = n0; break; }
            case 3: { const int32_t n2 = s.d[2] + signed2x, n1 = s.d[1] + n2, n0 = s.d[0] + n1; s.d[4] = signed2x - s.d[3]; s.d[3] = signed2x; s.d[2] = n2; s.d[1] = n1; s.d[0] = n0; break; }
            case 4: { const int32_t n3 = s.d[3] + signed2x, n2 = s.d[2] + n3, n1 = s.d[1] + n2, n0 = s.d[0] + n1; s.d[4] = signed2x; s.d[3] = n3; s.d[2] = n2; s.d[1] = n1; s.d[0] = n0; break; }
        }
        for (int i = 0; i < 5; ++i)
        {
            const juce::uint32 mag = (juce::uint32) (s.d[i] ^ (s.d[i] >> 31));
            s.a[i] = s.a[i] + mag - (s.a[i] >> 5);
        }
    }
    return writer.finish();
}

juce::File writeRex2LoopFile (const juce::File& file, double seconds = 8.0, double bpm = 120.0)
{
    auto pushAscii = [] (std::vector<juce::uint8>& v, const char* s)
    { v.insert (v.end(), (const juce::uint8*) s, (const juce::uint8*) s + std::strlen (s)); };
    auto pushU16 = [] (std::vector<juce::uint8>& v, juce::uint16 x)
    { v.push_back ((juce::uint8) (x >> 8)); v.push_back ((juce::uint8) (x & 0xff)); };
    auto pushU32 = [] (std::vector<juce::uint8>& v, juce::uint32 x)
    { for (int i = 3; i >= 0; --i) v.push_back ((juce::uint8) ((x >> (8 * i)) & 0xff)); };
    auto pushChunk = [&] (std::vector<juce::uint8>& out, const char* id, const std::vector<juce::uint8>& payload)
    {
        pushAscii (out, id);
        pushU32 (out, (juce::uint32) payload.size());
        out.insert (out.end(), payload.begin(), payload.end());
        if (payload.size() & 1) out.push_back (0);
    };
    const int frames = (int) std::llround (seconds * 44100.0);
    std::vector<int16_t> pcm ((size_t) frames);
    for (int i = 0; i < frames; ++i)
        pcm[(size_t) i] = (int16_t) std::llround (16000.0 * std::sin (juce::MathConstants<double>::twoPi * 440.0 * i / 44100.0));

    std::vector<juce::uint8> glob;
    pushU32 (glob, 2);
    pushU16 (glob, 1); glob.push_back (0); glob.push_back (4); glob.push_back (4); glob.push_back (0x4e);
    pushU16 (glob, 0); pushU16 (glob, 1200); pushU16 (glob, 1);
    pushU32 (glob, (juce::uint32) std::llround (bpm * 1000.0));
    glob.push_back (1); glob.push_back (0);

    std::vector<juce::uint8> recy (8, 0);
    pushU32 (recy, (juce::uint32) std::llround (bpm * 1000.0));
    pushU16 (recy, 0); recy.push_back (8);

    std::vector<juce::uint8> sinf;
    sinf.push_back (1); sinf.push_back (3);
    pushU32 (sinf, 44100); pushU32 (sinf, (juce::uint32) frames);
    pushU32 (sinf, 0); pushU32 (sinf, (juce::uint32) frames);

    std::vector<juce::uint8> slcl;
    pushAscii (slcl, "SLCL");
    auto slice = [&] (juce::uint32 start, juce::uint32 len)
    {
        std::vector<juce::uint8> s;
        pushU32 (s, start); pushU32 (s, len); pushU16 (s, 0x7fff); s.push_back (0);
        return s;
    };
    const juce::uint32 half = (juce::uint32) (frames / 2);
    pushChunk (slcl, "SLCE", slice (0, half));
    pushChunk (slcl, "SLCE", slice (half, (juce::uint32) frames - half));

    std::vector<juce::uint8> body;
    pushChunk (body, "GLOB", glob);
    pushChunk (body, "RECY", recy);
    pushChunk (body, "SINF", sinf);
    pushChunk (body, "CAT ", slcl);
    pushChunk (body, "SDAT", encodeTestDwop (pcm));

    std::vector<juce::uint8> full;
    pushAscii (full, "CAT ");
    pushU32 (full, (juce::uint32) body.size() + 4);
    pushAscii (full, "REX2");
    full.insert (full.end(), body.begin(), body.end());
    file.deleteFile();
    file.replaceWithData (full.data(), full.size());
    return file;
}

SampleRecord insertCatalogRow (SampleRepository& repo, const juce::File& file, const juce::String& format,
                               double durationSeconds, int channels)
{
    SampleRecord r;
    r.filePath = file.getFullPathName();
    r.fileName = file.getFileName();
    r.format = format;
    r.duration = durationSeconds;
    r.sampleRate = 44100;
    r.numChannels = channels;
    r.compatibility = AssetCompatibility::supported;
    r.id = repo.upsert (r);
    return r;
}

void setLoopSmart (SampleRepository& repo, int64_t sampleId, double bpm, int keyTonic = 9,
                   const juce::String& keyMode = "minor")
{
    SmartResult sr;
    sr.structure = "loop";
    sr.structureState = SmartState::Resolved;
    sr.bpm = bpm;
    sr.hasBpm = true;
    sr.bpmState = SmartState::Resolved;
    sr.keyTonic = keyTonic;
    sr.keyMode = keyMode;
    sr.keyState = SmartState::Resolved;
    sr.revision = 1;
    repo.setSmartResult (sampleId, sr);
}
} // namespace

TEST_CASE ("REX2 preview switches cleanly between matched transport and slice MIDI",
           "[plugin-match][ui][rex2]")
{
    TestDirectory t;
    const auto rx2File = writeRex2LoopFile (t.dir.getChildFile ("beat.rx2"), 8.0, 120.0);

    AudioEngine engine (false);
    PreviewPanel preview (engine, t.dir.getChildFile ("cache"), t.dir.getChildFile ("exports"));
    PluginMatchPreferences prefs;
    plugin::HostTempoValue tempo { true, 128.0, 1 };
    MatchSource rx2Source;
    rx2Source.identity = "catalog:1:" + rx2File.getFullPathName();
    rx2Source.sourceFrames = (int64_t) std::llround (8.0 * 44100.0);
    rx2Source.sampleRate = 44100.0;
    rx2Source.channels = 1;
    rx2Source.structure = MatchStructure::rexLoop;
    rx2Source.bpm = 120.0;
    rx2Source.bpmState = MetadataState::known;
    rx2Source.keyTonic = 9;
    rx2Source.keyMode = "minor";
    rx2Source.keyState = MetadataState::known;

    PluginMatchContext context;
    context.getPreferences = [&] { return prefs; };
    context.setPreferences = [&] (const PluginMatchPreferences& next) { prefs = next; };
    context.hostTempo = [&] { return tempo; };
    context.sourceInfo = [&] (const juce::File& f, int64_t& size, int64_t& modified)
        -> std::optional<MatchSource>
    {
        if (f != rx2File) return std::nullopt;
        size = rx2File.getSize();
        modified = rx2File.getLastModificationTime().toMilliseconds();
        return rx2Source;
    };
    preview.setPluginMatchContext (std::move (context));
    preview.setSize (620, 420);

    REQUIRE (preview.loadFile (rx2File, false));
    REQUIRE (engine.isRex2Mode());
    CHECK (preview.waveformLength() == Catch::Approx (8.0).margin (0.01));

    // Enabling Match BPM prepares the matched WAV and keeps REX2 slices ready for MIDI.
    auto* bpm = dynamic_cast<juce::ToggleButton*> (findDescendantWithID (preview, "pluginMatchBpm"));
    REQUIRE (bpm != nullptr);
    press (*bpm);
    REQUIRE (preview.waitForMatchedPreview (8000));
    CHECK (preview.matchedPreviewActive());
    CHECK (engine.hasMatchedTransport());
    CHECK (engine.isRex2Mode());
    CHECK (preview.waveformLength() == Catch::Approx (7.5).margin (0.01));

    // Host audio renders matched playback cleanly, and MIDI NoteOn triggers original REX2 slice.
    engine.startHostAudio (44100.0, 512);
    engine.play();
    juce::AudioBuffer<float> buffer (2, 512);
    juce::MidiBuffer midi;
    float peak = 0.0f;
    for (int i = 0; i < 60 && peak < 0.001f; ++i)
    {
        std::this_thread::sleep_for (std::chrono::milliseconds (10));
        buffer.clear();
        engine.processHostBlock (buffer, midi);
        peak = juce::jmax (peak, buffer.getMagnitude (0, buffer.getNumSamples()));
    }
    CHECK (peak > 0.001f);

    midi.addEvent (juce::MidiMessage::noteOn (1, engine.rexStartNote(), 1.0f), 0);
    buffer.clear();
    engine.processHostBlock (buffer, midi);
    CHECK (engine.rexActiveVoices() > 0);
    engine.stopHostAudio();

    // Turning Match BPM off restores the original REX2 waveform and duration.
    press (*bpm);
    CHECK_FALSE (preview.matchedPreviewActive());
    CHECK_FALSE (engine.hasMatchedTransport());
    CHECK (preview.waveformLength() == Catch::Approx (8.0).margin (0.01));
}

TEST_CASE ("Catalogued REX2 resolves metadata and physical L/R pairs are rejected for Match",
           "[plugin-match][ui][rex2]")
{
    TestDirectory t;
    const auto catalog = t.dir.getChildFile ("rex-catalog.sqlite");
    const auto rx2File = writeRex2LoopFile (t.dir.getChildFile ("catalog.rx2"), 2.0, 132.0);
    const auto pairL = t.dir.getChildFile ("stem-L.wav");
    const auto pairR = t.dir.getChildFile ("stem-R.wav");
    writeLoop (pairL, 1.0);
    writeLoop (pairR, 1.0);
    const auto clearedRx2File = writeRex2LoopFile (t.dir.getChildFile ("cleared.rx2"), 2.0, 132.0);

    SampleRecord rx2Rec, leftRec, clearedRx2Rec;
    {
        Database db (catalog);
        SampleRepository repo (db);
        repo.createTables();
        rx2Rec = insertCatalogRow (repo, rx2File, "RX2", 2.0, 1);
        leftRec = insertCatalogRow (repo, pairL, "WAV", 1.0, 1);
        clearedRx2Rec = insertCatalogRow (repo, clearedRx2File, "RX2", 2.0, 1);
        SmartResult clearedSmart;
        clearedSmart.structure = "loop";
        clearedSmart.structureState = SmartState::Resolved;
        clearedSmart.bpmState = SmartState::Unknown;
        clearedSmart.bpmOverride = OverrideState::Unknown;
        clearedSmart.revision = 1;
        repo.setSmartResult (clearedRx2Rec.id, clearedSmart);
    }

    plugin::PluginProcessor processor (catalog, t.dir.getChildFile ("settings.json"));
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    auto* main = dynamic_cast<MainComponent*> (editor->findChildWithID ("pluginMain"));
    REQUIRE (main != nullptr);

    // Verify via public PluginProcessor + MainComponent batch drag: REX2 with no SmartResult is
    // matchable when Match BPM is ON, whereas L/R stereo pair and explicitly cleared BPM are refused.
    UIFakePlayHead playHead;
    playHead.bpm = 128.0;
    processor.setPlayHead (&playHead);
    processor.prepareToPlay (44100.0, 64);
    juce::AudioBuffer<float> buf (2, 64);
    juce::MidiBuffer midi;
    processor.processBlock (buf, midi);

    main->setMatchExportRootForTest (t.dir.getChildFile ("exports"));
    juce::StringArray dragged;
    main->setMatchedDragHandlerForTest ([&] (const juce::StringArray& files, bool, juce::Component*)
    {
        dragged = files;
        return true;
    });

    // Enable Match BPM via UI toggle.
    auto* bpm = dynamic_cast<juce::ToggleButton*> (findDescendantWithID (*main, "pluginMatchBpm"));
    REQUIRE (bpm != nullptr);
    press (*bpm);

    // Batch of [rx2Rec, rx2Rec] succeeds via RECY/GLOB tempo fallback.
    CHECK (main->beginMatchedDrag ({ rx2Rec, rx2Rec }, main));
    REQUIRE (main->waitForMatchedBatchForTest (8000));
    CHECK (main->beginMatchedDrag ({ rx2Rec, rx2Rec }, main));
    REQUIRE (dragged.size() == 2);
    CHECK (juce::File (dragged[0]).isAChildOf (t.dir.getChildFile ("exports")));

    // Explicit OverrideState::Cleared must NOT fall back to RECY/GLOB.
    dragged.clear();
    CHECK (main->beginMatchedDrag ({ rx2Rec, clearedRx2Rec }, main));
    CHECK (dragged.isEmpty());
    CHECK (main->statusTextForTest().contains ("Source BPM unknown"));

    // Batch including physical L/R pair is refused cleanly.
    dragged.clear();
    CHECK (main->beginMatchedDrag ({ rx2Rec, leftRec }, main));
    CHECK (dragged.isEmpty());
    CHECK (main->statusTextForTest().contains ("Unsupported"));
}

TEST_CASE ("Batch drag in plugin MainComponent prepares WAV+REX2, passthroughs one-shots, and respects bypass",
           "[plugin-match][ui][batch-drag]")
{
    TestDirectory t;
    const auto catalog = t.dir.getChildFile ("batch.sqlite");
    const auto wavFile = writeLoop (t.dir.getChildFile ("synth.wav"), 4.0);
    const auto rx2File = writeRex2LoopFile (t.dir.getChildFile ("drums.rx2"), 4.0, 120.0);
    const auto shotFile = writeLoop (t.dir.getChildFile ("oneshot.wav"), 0.5);
    const auto bankFile = t.dir.getChildFile ("bank.sf2");
    bankFile.replaceWithText ("sf2");

    SampleRecord wavRec, rx2Rec, shotRec, bankRec;
    {
        Database db (catalog);
        SampleRepository repo (db);
        repo.createTables();
        wavRec = insertCatalogRow (repo, wavFile, "WAV", 4.0, 1);
        rx2Rec = insertCatalogRow (repo, rx2File, "RX2", 4.0, 1);
        shotRec = insertCatalogRow (repo, shotFile, "WAV", 0.5, 1);
        bankRec = insertCatalogRow (repo, bankFile, "SF2", 0.0, 1);

        setLoopSmart (repo, wavRec.id, 120.0, 9, "minor");
        setLoopSmart (repo, rx2Rec.id, 120.0, 9, "minor");

        SmartResult shotSmart;
        shotSmart.structure = "one-shot";
        shotSmart.structureState = SmartState::Resolved;
        shotSmart.revision = 1;
        repo.setSmartResult (shotRec.id, shotSmart);
    }

    plugin::PluginProcessor processor (catalog, t.dir.getChildFile ("settings.json"));
    UIFakePlayHead playHead;
    playHead.bpm = 128.0;
    processor.setPlayHead (&playHead);
    processor.prepareToPlay (44100.0, 64);
    juce::AudioBuffer<float> buf (2, 64);
    juce::MidiBuffer midi;
    processor.processBlock (buf, midi);

    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    auto* main = dynamic_cast<MainComponent*> (editor->findChildWithID ("pluginMain"));
    REQUIRE (main != nullptr);

    const auto exportRoot = t.dir.getChildFile ("match-exports");
    main->setMatchExportRootForTest (exportRoot);

    int dragStarts = 0;
    juce::StringArray draggedFiles;
    main->setMatchedDragHandlerForTest ([&] (const juce::StringArray& files, bool, juce::Component*)
    {
        ++dragStarts;
        draggedFiles = files;
        return true;
    });

    // Enable Match BPM + Match Scale (C minor: +3 st).
    auto* bpm = dynamic_cast<juce::ToggleButton*> (findDescendantWithID (*main, "pluginMatchBpm"));
    auto* scale = dynamic_cast<juce::ToggleButton*> (findDescendantWithID (*main, "pluginMatchScale"));
    REQUIRE (bpm != nullptr);
    REQUIRE (scale != nullptr);
    press (*bpm);
    press (*scale);

    // 1. First drag before batch is ready starts preparation and does NOT start an OS drag.
    CHECK (main->beginMatchedDrag ({ wavRec, rx2Rec }, main));
    CHECK (dragStarts == 0);
    CHECK (main->statusTextForTest().contains ("Preparing matched batch"));

    // 2. Once prepared, dragging returns both matched WAVs in selection order.
    REQUIRE (main->waitForMatchedBatchForTest (10000));
    CHECK (main->beginMatchedDrag ({ wavRec, rx2Rec }, main));
    REQUIRE (dragStarts == 1);
    REQUIRE (draggedFiles.size() == 2);
    CHECK (juce::File (draggedFiles[0]).isAChildOf (exportRoot));
    CHECK (juce::File (draggedFiles[1]).isAChildOf (exportRoot));
    CHECK (juce::File (draggedFiles[0]).getFileName().contains ("synth"));
    CHECK (juce::File (draggedFiles[1]).getFileName().contains ("drums"));

    juce::AudioFormatManager formats;
    registerSonicatorFormats (formats);
    const int64_t expectedFrames = (int64_t) std::llround (4.0 * 44100.0 * 120.0 / 128.0);
    for (const auto& path : draggedFiles)
    {
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (juce::File (path)));
        REQUIRE (reader != nullptr);
        CHECK (reader->lengthInSamples == expectedFrames);
        CHECK (reader->sampleRate == Catch::Approx (44100.0));
    }

    // 3. Mixed loop + confirmed one-shot under Match BPM only passes the one-shot through untouched.
    press (*scale); // BPM only
    draggedFiles.clear();
    CHECK (main->beginMatchedDrag ({ wavRec, shotRec }, main));
    if (dragStarts == 1)
    {
        REQUIRE (main->waitForMatchedBatchForTest (10000));
        CHECK (main->beginMatchedDrag ({ wavRec, shotRec }, main));
    }
    REQUIRE (dragStarts == 2);
    REQUIRE (draggedFiles.size() == 2);
    CHECK (juce::File (draggedFiles[0]).isAChildOf (exportRoot));
    CHECK (draggedFiles[1] == shotFile.getFullPathName());

    // 3b. Returning to { wavRec, rx2Rec } after switching batches resolves synchronously from cache.
    press (*scale); // back to BPM + Scale where { wavRec, rx2Rec } was already prepared
    draggedFiles.clear();
    CHECK (main->beginMatchedDrag ({ wavRec, rx2Rec }, main));
    REQUIRE (dragStarts == 3);
    REQUIRE (draggedFiles.size() == 2);

    // 4. Unsupported item in selection blocks batch without starting OS drag.
    CHECK (main->beginMatchedDrag ({ wavRec, bankRec }, main));
    CHECK (dragStarts == 3);
    CHECK (main->statusTextForTest().contains ("bank.sf2"));

    // 5. Explicit invalid host tempo blocks batch without starting OS drag.
    playHead.bpm = 0.0;
    processor.processBlock (buf, midi);
    CHECK (main->beginMatchedDrag ({ wavRec, rx2Rec }, main));
    CHECK (dragStarts == 3);
    CHECK (main->statusTextForTest() == "Host tempo unavailable");

    // 6. Match off restores ordinary drag path (beginMatchedDrag returns false).
    press (*bpm);
    press (*scale);
    CHECK_FALSE (main->beginMatchedDrag ({ wavRec, rx2Rec }, main));
}
