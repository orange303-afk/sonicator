#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "core/match/MatchPolicy.h"
#include "core/match/OfflineMatchRenderer.h"
#include "core/audio/SonicatorFormats.h"
#include "core/rex/Rex2Decoder.h"
#include "TestHelpers.h"
#include <cmath>
#include <cstring>
#include <thread>

using namespace sonicator;
using sonicator::plugin::HostTempoValue;

namespace
{
constexpr double testRate = 44100.0;

juce::File writeTone (const juce::File& file, double frequency, double seconds, int channels,
                      bool invertedRight = false, bool silence = false)
{
    file.deleteFile();
    std::unique_ptr<juce::OutputStream> stream (file.createOutputStream());
    REQUIRE (stream != nullptr);
    auto options = juce::AudioFormatWriterOptions {}
        .withSampleRate (testRate)
        .withNumChannels (channels)
        .withBitsPerSample (24);
    juce::WavAudioFormat wav;
    auto writer = wav.createWriterFor (stream, options);
    REQUIRE (writer != nullptr);
    const int64_t frames = (int64_t) std::llround (seconds * testRate);
    juce::AudioBuffer<float> buffer (channels, (int) juce::jmin<int64_t> (frames, 4096));
    int64_t done = 0;
    while (done < frames)
    {
        const int count = (int) juce::jmin<int64_t> (buffer.getNumSamples(), frames - done);
        for (int i = 0; i < count; ++i)
        {
            const double t = (double) (done + i) / testRate;
            const float value = silence ? 0.0f : (float) (0.5 * std::sin (juce::MathConstants<double>::twoPi * frequency * t));
            buffer.setSample (0, i, value);
            if (channels > 1) buffer.setSample (1, i, invertedRight ? -value : value);
        }
        REQUIRE (writer->writeFromFloatArrays (buffer.getArrayOfReadPointers(), channels, count));
        done += count;
    }
    REQUIRE (writer->flush());
    writer.reset();
    return file;
}

double estimateFrequency (const juce::File& file, double startSeconds, double durationSeconds)
{
    juce::AudioFormatManager formats;
    registerSonicatorFormats (formats);
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    REQUIRE (reader != nullptr);
    juce::AudioBuffer<float> buffer (1, (int) (durationSeconds * reader->sampleRate));
    reader->read (&buffer, 0, buffer.getNumSamples(),
                  (int64_t) (startSeconds * reader->sampleRate), true, false);
    int crossings = 0;
    const auto* samples = buffer.getReadPointer (0);
    for (int i = 1; i < buffer.getNumSamples(); ++i)
        if ((samples[i - 1] <= 0.0f && samples[i] > 0.0f) || (samples[i - 1] >= 0.0f && samples[i] < 0.0f))
            ++crossings;
    return (double) crossings / 2.0 / durationSeconds;
}

double centsOff (double measured, double expected)
{
    return 1200.0 * std::log2 (measured / expected);
}

MatchSource makeSource (const juce::File& file, MatchStructure structure = MatchStructure::loop)
{
    MatchSource source;
    source.identity = "test:" + file.getFullPathName();
    source.sourceFrames = (int64_t) std::llround (8.0 * testRate);
    source.sampleRate = testRate;
    source.channels = 1;
    source.structure = structure;
    source.bpm = 120.0;
    source.bpmState = MetadataState::known;
    return source;
}

MatchRenderRequest makeRequest (const juce::File& sourceFile, const juce::File& output,
                                const MatchSource& source, const MatchPlan& plan)
{
    MatchRenderRequest request;
    request.sourceFile = sourceFile;
    request.source = source;
    request.plan = plan;
    request.key = makeMatchResultKey (source, plan, sourceFile.getSize(),
                                      sourceFile.getLastModificationTime().toMilliseconds());
    request.outputFile = output;
    request.sourceSize = sourceFile.getSize();
    request.sourceModified = sourceFile.getLastModificationTime().toMilliseconds();
    return request;
}

PluginMatchPreferences bpmOnly()
{
    PluginMatchPreferences prefs;
    prefs.matchBpm = true;
    return prefs;
}

PluginMatchPreferences scaleOnly (int tonic)
{
    PluginMatchPreferences prefs;
    prefs.matchScale = true;
    prefs.targetTonic = tonic;
    prefs.targetMode = TargetMode::minor;
    return prefs;
}
} // namespace

TEST_CASE ("Match BPM renders an eight second loop to 7.5 s and keeps the pitch",
           "[plugin-match][render]")
{
    TestDirectory directory;
    const auto output = directory.dir.getChildFile ("out").getChildFile ("bpm.wav");
    auto source = makeSource (writeTone (directory.dir.getChildFile ("loop.wav"), 440.0, 8.0, 1));
    const auto plan = resolveMatch (source, bpmOnly(), HostTempoValue { true, 128.0, 1 });
    REQUIRE (plan.action == MatchAction::transform);

    const auto result = renderMatch (makeRequest (directory.dir.getChildFile ("loop.wav"), output, source, plan));
    INFO (result.error);
    REQUIRE (result.success);
    CHECK (result.frames == 330750);
    CHECK (result.sampleRate == Catch::Approx (44100.0));
    CHECK (result.channels == 1);

    juce::AudioFormatManager formats;
    registerSonicatorFormats (formats);
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (output));
    REQUIRE (reader != nullptr);
    CHECK (reader->lengthInSamples == 330750);
    CHECK (reader->bitsPerSample == 24);
    CHECK (reader->sampleRate == Catch::Approx (44100.0));

    const auto frequency = estimateFrequency (output, 2.0, 1.0);
    CHECK (std::abs (centsOff (frequency, 440.0)) < 5.0);
}

TEST_CASE ("Match Scale keeps the frame count and moves the pitch", "[plugin-match][render]")
{
    TestDirectory directory;
    const auto sourceFile = writeTone (directory.dir.getChildFile ("tone.wav"), 440.0, 2.0, 1);
    auto source = makeSource (sourceFile);
    source.sourceFrames = (int64_t) std::llround (2.0 * testRate);
    source.keyTonic = 9;
    source.keyMode = "minor";
    source.keyState = MetadataState::known;

    const auto plan = resolveMatch (source, scaleOnly (0), HostTempoValue { true, 120.0, 1 });
    REQUIRE (plan.action == MatchAction::transform);
    CHECK (plan.semitones == Catch::Approx (3.0));
    CHECK (plan.targetFrames == source.sourceFrames);

    const auto output = directory.dir.getChildFile ("scale.wav");
    const auto result = renderMatch (makeRequest (sourceFile, output, source, plan));
    INFO (result.error);
    REQUIRE (result.success);
    CHECK (result.frames == source.sourceFrames);
    const auto frequency = estimateFrequency (output, 0.5, 0.5);
    CHECK (std::abs (centsOff (frequency, 440.0 * std::pow (2.0, 3.0 / 12.0))) < 5.0);
}

TEST_CASE ("Both matches apply one length and one pitch change", "[plugin-match][render]")
{
    TestDirectory directory;
    const auto sourceFile = writeTone (directory.dir.getChildFile ("combo.wav"), 440.0, 8.0, 1);
    auto source = makeSource (sourceFile);
    source.keyTonic = 9;
    source.keyMode = "minor";
    source.keyState = MetadataState::known;
    auto prefs = bpmOnly();
    prefs.matchScale = true;
    prefs.targetTonic = 0;
    const auto plan = resolveMatch (source, prefs, HostTempoValue { true, 128.0, 1 });
    REQUIRE (plan.action == MatchAction::transform);

    const auto output = directory.dir.getChildFile ("combo-out.wav");
    const auto result = renderMatch (makeRequest (sourceFile, output, source, plan));
    INFO (result.error);
    REQUIRE (result.success);
    CHECK (result.frames == 330750);
    const auto frequency = estimateFrequency (output, 2.0, 1.0);
    CHECK (std::abs (centsOff (frequency, 440.0 * std::pow (2.0, 3.0 / 12.0))) < 5.0);
}

TEST_CASE ("Stereo stays coherent and silence stays silent", "[plugin-match][render]")
{
    TestDirectory directory;
    const auto sourceFile = writeTone (directory.dir.getChildFile ("stereo.wav"), 220.0, 2.0, 2, true);
    auto source = makeSource (sourceFile);
    source.sourceFrames = (int64_t) std::llround (2.0 * testRate);
    source.channels = 2;
    const auto plan = resolveMatch (source, bpmOnly(), HostTempoValue { true, 120.0, 1 });
    REQUIRE (plan.action == MatchAction::transform);

    const auto output = directory.dir.getChildFile ("stereo-out.wav");
    const auto result = renderMatch (makeRequest (sourceFile, output, source, plan));
    INFO (result.error);
    REQUIRE (result.success);
    juce::AudioFormatManager formats;
    registerSonicatorFormats (formats);
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (output));
    REQUIRE (reader != nullptr);
    CHECK (reader->numChannels == 2);
    juce::AudioBuffer<float> block (2, 1024);
    reader->read (&block, 0, 1024, reader->lengthInSamples / 2, true, true);
    for (int i = 0; i < 1024; ++i)
        CHECK (std::abs (block.getSample (0, i) + block.getSample (1, i)) < 1.0e-4f);

    const auto silentFile = writeTone (directory.dir.getChildFile ("silence.wav"), 440.0, 1.0, 1, false, true);
    auto silentSource = makeSource (silentFile, MatchStructure::oneShot);
    silentSource.sourceFrames = (int64_t) testRate;
    PluginMatchPreferences prefs;
    prefs.matchScale = true;
    prefs.targetTonic = 0;
    silentSource.pitchMidi = 60;
    silentSource.hasPitch = true;
    silentSource.pitchState = MetadataState::known;
    const auto silentPlan = resolveMatch (silentSource, prefs, HostTempoValue { true, 120.0, 1 });
    REQUIRE (silentPlan.action == MatchAction::transform);
    const auto silentOutput = directory.dir.getChildFile ("silence-out.wav");
    const auto silentResult = renderMatch (makeRequest (silentFile, silentOutput, silentSource, silentPlan));
    INFO (silentResult.error);
    REQUIRE (silentResult.success);
    std::unique_ptr<juce::AudioFormatReader> silentReader (formats.createReaderFor (silentOutput));
    REQUIRE (silentReader != nullptr);
    juce::AudioBuffer<float> silentBlock (1, (int) silentReader->lengthInSamples);
    silentReader->read (&silentBlock, 0, silentBlock.getNumSamples(), 0, true, false);
    CHECK (silentBlock.getMagnitude (0, silentBlock.getNumSamples()) < 1.0e-6f);
}

TEST_CASE ("A published file is reused only after its content is validated", "[plugin-match][render]")
{
    TestDirectory directory;
    const auto sourceFile = writeTone (directory.dir.getChildFile ("reuse.wav"), 330.0, 2.0, 1);
    auto source = makeSource (sourceFile);
    source.sourceFrames = (int64_t) std::llround (2.0 * testRate);
    const auto plan = resolveMatch (source, bpmOnly(), HostTempoValue { true, 120.0, 1 });
    const auto output = directory.dir.getChildFile ("reuse-out.wav");
    const auto first = renderMatch (makeRequest (sourceFile, output, source, plan));
    REQUIRE (first.success);
    const auto firstModified = output.getLastModificationTime().toMilliseconds();

    const auto second = renderMatch (makeRequest (sourceFile, output, source, plan));
    REQUIRE (second.success);
    CHECK (second.file == output);
    CHECK (output.getLastModificationTime().toMilliseconds() == firstModified);

    // A foreign file with the right name is not a cache hit.
    const auto corrupt = directory.dir.getChildFile ("corrupt.wav");
    corrupt.replaceWithText ("not a wav at all");
    const auto corruptResult = renderMatch (makeRequest (sourceFile, corrupt, source, plan));
    CHECK_FALSE (corruptResult.success);
    CHECK (corrupt.loadFileAsString() == "not a wav at all");
}

TEST_CASE ("A failed write never publishes a partial file", "[plugin-match][render]")
{
    TestDirectory directory;
    const auto sourceFile = writeTone (directory.dir.getChildFile ("disk.wav"), 330.0, 1.0, 1);
    auto source = makeSource (sourceFile);
    source.sourceFrames = (int64_t) testRate;
    const auto plan = resolveMatch (source, bpmOnly(), HostTempoValue { true, 120.0, 1 });
    const auto output = directory.dir.getChildFile ("disk-out.wav");
    auto request = makeRequest (sourceFile, output, source, plan);
    request.openStream = [] (const juce::File&) -> std::unique_ptr<juce::OutputStream> { return nullptr; };
    const auto result = renderMatch (request);
    CHECK_FALSE (result.success);
    CHECK_FALSE (output.existsAsFile());
}

namespace
{
class FailingWriteStream final : public juce::OutputStream
{
public:
    explicit FailingWriteStream (const juce::File& file)
        : stream (file.createOutputStream())
    {
    }
    void flush() override { if (stream != nullptr) stream->flush(); }
    bool setPosition (juce::int64 newPosition) override
    {
        return stream != nullptr && stream->setPosition (newPosition);
    }
    juce::int64 getPosition() override { return stream != nullptr ? stream->getPosition() : 0; }
    bool write (const void* data, size_t size) override
    {
        if (stream == nullptr) return false;
        if (written + (juce::int64) size > limit) return false;
        if (! stream->write (data, size)) return false;
        written += (juce::int64) size;
        return true;
    }
private:
    std::unique_ptr<juce::FileOutputStream> stream;
    juce::int64 written = 0;
    const juce::int64 limit = 4096;
};
} // namespace

TEST_CASE ("A full disk fails before writing and a failed write never publishes",
           "[plugin-match][render]")
{
    TestDirectory directory;
    const auto sourceFile = writeTone (directory.dir.getChildFile ("full.wav"), 330.0, 2.0, 1);
    auto source = makeSource (sourceFile);
    source.sourceFrames = (int64_t) std::llround (2.0 * testRate);
    const auto plan = resolveMatch (source, bpmOnly(), HostTempoValue { true, 120.0, 1 });

    const auto noSpace = directory.dir.getChildFile ("no-space.wav");
    auto request = makeRequest (sourceFile, noSpace, source, plan);
    request.availableBytes = 1024;
    const auto noSpaceResult = renderMatch (request);
    CHECK_FALSE (noSpaceResult.success);
    CHECK (noSpaceResult.error.contains ("disk space"));
    CHECK_FALSE (noSpace.existsAsFile());

    const auto failedWrite = directory.dir.getChildFile ("failed-write.wav");
    auto writeRequest = makeRequest (sourceFile, failedWrite, source, plan);
    writeRequest.openStream = [] (const juce::File& part) -> std::unique_ptr<juce::OutputStream>
    {
        return std::make_unique<FailingWriteStream> (part);
    };
    const auto writeResult = renderMatch (writeRequest);
    CHECK_FALSE (writeResult.success);
    CHECK_FALSE (failedWrite.existsAsFile());
}

TEST_CASE ("A corrupt published file is bypassed without deleting it", "[plugin-match][render]")
{
    TestDirectory directory;
    const auto root = directory.dir.getChildFile ("cache");
    const juce::String key = "key";
    const auto plain = matchOutputFile (key, "stem", root);
    REQUIRE (plain.getParentDirectory().createDirectory());
    plain.replaceWithText ("garbage");

    const auto chosen = findUsableMatchOutput (key, "stem", root, 100, 44100.0, 1);
    REQUIRE (chosen != juce::File());
    CHECK (chosen != plain);
    CHECK (chosen.getFileName().contains ("-r1"));
    CHECK (plain.loadFileAsString() == "garbage"); // project media is never deleted

    for (int attempt = 1; attempt < 8; ++attempt)
    {
        const auto file = plain.getSiblingFile ("stem-r" + juce::String (attempt) + "-match.wav");
        file.replaceWithText ("garbage");
    }
    CHECK (findUsableMatchOutput (key, "stem", root, 100, 44100.0, 1) == juce::File());
}

TEST_CASE ("The duration limit is measured in seconds, not 44.1 kHz frames",
           "[plugin-match][render]")
{
    TestDirectory directory;
    const auto sourceFile = writeTone (directory.dir.getChildFile ("limit.wav"), 330.0, 2.0, 1);
    auto source = makeSource (sourceFile);
    source.sourceFrames = (int64_t) std::llround (2.0 * testRate);
    const auto plan = resolveMatch (source, bpmOnly(), HostTempoValue { true, 120.0, 1 });

    auto request = makeRequest (sourceFile, directory.dir.getChildFile ("limit-out.wav"), source, plan);
    request.maximumSeconds = 1.0;
    const auto refused = renderMatch (request);
    CHECK_FALSE (refused.success);
    CHECK (refused.error.contains ("duration limit"));

    auto allowed = makeRequest (sourceFile, directory.dir.getChildFile ("limit-ok.wav"), source, plan);
    const auto rendered = renderMatch (allowed);
    INFO (rendered.error);
    CHECK (rendered.success);
}

TEST_CASE ("A source changed during preparation is never published", "[plugin-match][render]")
{
    TestDirectory directory;
    const auto sourceFile = writeTone (directory.dir.getChildFile ("changed.wav"), 330.0, 1.0, 1);
    auto source = makeSource (sourceFile);
    source.sourceFrames = (int64_t) testRate;
    const auto plan = resolveMatch (source, bpmOnly(), HostTempoValue { true, 120.0, 1 });
    const auto output = directory.dir.getChildFile ("changed-out.wav");
    auto request = makeRequest (sourceFile, output, source, plan);
    request.openStream = [sourceFile] (const juce::File& part)
    {
        sourceFile.appendData ("x", 1);
        return std::unique_ptr<juce::OutputStream> (part.createOutputStream().release());
    };
    const auto result = renderMatch (request);
    CHECK_FALSE (result.success);
    CHECK_FALSE (output.existsAsFile());
}

TEST_CASE ("Two renderers with one key publish one valid file", "[plugin-match][render]")
{
    TestDirectory directory;
    const auto sourceFile = writeTone (directory.dir.getChildFile ("race.wav"), 330.0, 1.0, 1);
    auto source = makeSource (sourceFile);
    source.sourceFrames = (int64_t) testRate;
    const auto plan = resolveMatch (source, bpmOnly(), HostTempoValue { true, 120.0, 1 });
    const auto output = directory.dir.getChildFile ("race-out.wav");
    MatchRenderResult first, second;
    std::thread a ([&] { first = renderMatch (makeRequest (sourceFile, output, source, plan)); });
    std::thread b ([&] { second = renderMatch (makeRequest (sourceFile, output, source, plan)); });
    a.join();
    b.join();
    INFO (first.error);
    INFO (second.error);
    CHECK (first.success);
    CHECK (second.success);
    juce::String error;
    CHECK (validateMatchOutput (output, plan.targetFrames, testRate, 1, error));
}

namespace
{
struct DwopBitWriter
{
    std::vector<juce::uint8> bytes;
    juce::uint32 word = 0;
    int bitsUsed = 0;

    void writeBit (bool bit)
    {
        word = (word << 1) | (bit ? 1u : 0u);
        if (++bitsUsed == 32) flushWord();
    }

    void writeBits (juce::uint32 value, int count)
    {
        for (int i = count - 1; i >= 0; --i)
            writeBit (((value >> i) & 1u) != 0);
    }

    void flushWord()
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
            flushWord();
        }
        return bytes;
    }
};

std::vector<juce::uint8> encodeDwop16 (const std::vector<int16_t>& interleaved, int channels)
{
    const int frames = (int) (interleaved.size() / (size_t) channels);
    struct State { int32_t d[5] = {}; juce::uint32 a[5] = { 2560, 2560, 2560, 2560, 2560 }; juce::uint32 j = 2; int rbits = 0; };
    State state[2];
    DwopBitWriter writer;

    auto adjustJR = [] (juce::uint32 step, juce::uint32& j, int& rbits)
    {
        if (step < j)
        {
            for (juce::uint32 cand = j >> 1; step < cand; cand >>= 1)
            {
                j = cand;
                --rbits;
            }
        }
        else
        {
            while (step >= j)
            {
                const juce::uint32 prev = j;
                j <<= 1;
                ++rbits;
                if (j <= prev) { j = prev; break; }
            }
        }
    };

    for (int frame = 0; frame < frames; ++frame)
    {
        const int32_t left = interleaved[(size_t) frame * (size_t) channels];
        const int32_t targets[2] = {
            left * 2,
            channels > 1 ? ((int32_t) interleaved[(size_t) frame * 2 + 1] - left) * 2 : 0
        };
        for (int c = 0; c < channels; ++c)
        {
            auto& s = state[c];
            juce::uint32 minimum = s.a[0];
            int index = 0;
            for (int i = 1; i < 5; ++i)
                if (s.a[i] < minimum) { minimum = s.a[i]; index = i; }
            juce::uint32 step = ((minimum * 3u) + 36u) >> 7;
            if (step == 0) step = 1;

            int32_t predictedBase = 0;
            for (int i = 0; i < index; ++i) predictedBase += s.d[i];
            const int32_t signed2x = targets[c] - predictedBase;
            const juce::uint32 code = signed2x >= 0
                ? (juce::uint32) signed2x
                : (juce::uint32) (-signed2x - 1);

            juce::uint32 prefix = 0;
            int zerosWindow = 7;
            while (code >= prefix + step)
            {
                writer.writeBit (false);
                prefix += step;
                if (--zerosWindow == 0) { step <<= 2; zerosWindow = 7; }
            }
            writer.writeBit (true);

            adjustJR (step, s.j, s.rbits);
            const juce::uint32 rem = code - prefix;
            const juce::uint32 threshold = s.j - step;
            if (rem < threshold)
            {
                if (s.rbits > 0) writer.writeBits (rem, s.rbits);
            }
            else
            {
                const juce::uint32 v = rem + threshold;
                if (s.rbits > 0) writer.writeBits (v >> 1, s.rbits);
                writer.writeBit ((v & 1u) != 0);
            }

            // Advance predictor state identically to DwopDecoder.
            switch (index)
            {
                case 0:
                {
                    const int32_t t0 = signed2x - s.d[0], t1 = t0 - s.d[1], t2 = t1 - s.d[2];
                    s.d[4] = t2 - s.d[3]; s.d[3] = t2; s.d[2] = t1; s.d[1] = t0; s.d[0] = signed2x;
                    break;
                }
                case 1:
                {
                    const int32_t t1 = signed2x - s.d[1], t2 = t1 - s.d[2], n0 = s.d[0] + signed2x;
                    s.d[4] = t2 - s.d[3]; s.d[3] = t2; s.d[2] = t1; s.d[1] = signed2x; s.d[0] = n0;
                    break;
                }
                case 2:
                {
                    const int32_t n1 = s.d[1] + signed2x, n0 = s.d[0] + n1, t = signed2x - s.d[2];
                    s.d[4] = t - s.d[3]; s.d[3] = t; s.d[2] = signed2x; s.d[1] = n1; s.d[0] = n0;
                    break;
                }
                case 3:
                {
                    const int32_t n2 = s.d[2] + signed2x, n1 = s.d[1] + n2, n0 = s.d[0] + n1;
                    s.d[4] = signed2x - s.d[3]; s.d[3] = signed2x; s.d[2] = n2; s.d[1] = n1; s.d[0] = n0;
                    break;
                }
                case 4:
                {
                    const int32_t n3 = s.d[3] + signed2x, n2 = s.d[2] + n3, n1 = s.d[1] + n2, n0 = s.d[0] + n1;
                    s.d[4] = signed2x; s.d[3] = n3; s.d[2] = n2; s.d[1] = n1; s.d[0] = n0;
                    break;
                }
            }
            for (int i = 0; i < 5; ++i)
            {
                const juce::uint32 mag = (juce::uint32) (s.d[i] ^ (s.d[i] >> 31));
                s.a[i] = s.a[i] + mag - (s.a[i] >> 5);
            }
        }
    }
    return writer.finish();
}

juce::File writeRex2Tone (const juce::File& file, double frequency, double seconds,
                          int channels, double bpm = 120.0, bool invertedRight = false)
{
    auto pushAscii = [] (std::vector<juce::uint8>& v, const char* s)
    {
        v.insert (v.end(), (const juce::uint8*) s, (const juce::uint8*) s + std::strlen (s));
    };
    auto pushU16 = [] (std::vector<juce::uint8>& v, juce::uint16 x)
    {
        v.push_back ((juce::uint8) (x >> 8));
        v.push_back ((juce::uint8) (x & 0xff));
    };
    auto pushU32 = [] (std::vector<juce::uint8>& v, juce::uint32 x)
    {
        for (int i = 3; i >= 0; --i) v.push_back ((juce::uint8) ((x >> (8 * i)) & 0xff));
    };
    auto pushChunk = [&] (std::vector<juce::uint8>& out, const char* id, const std::vector<juce::uint8>& payload)
    {
        pushAscii (out, id);
        pushU32 (out, (juce::uint32) payload.size());
        out.insert (out.end(), payload.begin(), payload.end());
        if (payload.size() & 1) out.push_back (0);
    };

    const int frames = (int) std::llround (seconds * testRate);
    std::vector<int16_t> pcm ((size_t) frames * (size_t) channels);
    for (int i = 0; i < frames; ++i)
    {
        const double t = (double) i / testRate;
        const int16_t v = (int16_t) std::llround (16000.0 * std::sin (juce::MathConstants<double>::twoPi * frequency * t));
        pcm[(size_t) i * (size_t) channels] = v;
        if (channels > 1) pcm[(size_t) i * 2 + 1] = invertedRight ? (int16_t) (-v) : v;
    }

    std::vector<juce::uint8> glob;
    pushU32 (glob, 2); // 2 slices
    pushU16 (glob, 1); glob.push_back (0); glob.push_back (4); glob.push_back (4); glob.push_back (0x4e);
    pushU16 (glob, 0); pushU16 (glob, 1200); pushU16 (glob, 1);
    pushU32 (glob, (juce::uint32) std::llround (bpm * 1000.0));
    glob.push_back (1); glob.push_back (0);

    std::vector<juce::uint8> recy (8, 0);
    pushU32 (recy, (juce::uint32) std::llround (bpm * 1000.0));
    pushU16 (recy, 0); recy.push_back (8);

    std::vector<juce::uint8> sinf;
    sinf.push_back ((juce::uint8) channels);
    sinf.push_back (3); // 16-bit
    pushU32 (sinf, (juce::uint32) testRate);
    pushU32 (sinf, (juce::uint32) frames);
    pushU32 (sinf, 0);
    pushU32 (sinf, (juce::uint32) frames);

    std::vector<juce::uint8> slcl;
    pushAscii (slcl, "SLCL");
    auto slicePayload = [&] (juce::uint32 start, juce::uint32 len)
    {
        std::vector<juce::uint8> s;
        pushU32 (s, start); pushU32 (s, len); pushU16 (s, 0x7fff); s.push_back (0);
        return s;
    };
    const juce::uint32 half = (juce::uint32) (frames / 2);
    pushChunk (slcl, "SLCE", slicePayload (0, half));
    pushChunk (slcl, "SLCE", slicePayload (half, (juce::uint32) frames - half));

    const auto sdat = encodeDwop16 (pcm, channels);

    std::vector<juce::uint8> body;
    pushChunk (body, "GLOB", glob);
    pushChunk (body, "RECY", recy);
    pushChunk (body, "SINF", sinf);
    pushChunk (body, "CAT ", slcl);
    pushChunk (body, "SDAT", sdat);

    std::vector<juce::uint8> full;
    pushAscii (full, "CAT ");
    pushU32 (full, (juce::uint32) body.size() + 4);
    pushAscii (full, "REX2");
    full.insert (full.end(), body.begin(), body.end());
    file.deleteFile();
    file.replaceWithData (full.data(), full.size());
    return file;
}
} // namespace

TEST_CASE ("REX2 Match BPM renders exact length and preserves pitch", "[plugin-match][render][rex2]")
{
    TestDirectory directory;
    const auto rx2File = writeRex2Tone (directory.dir.getChildFile ("loop.rx2"), 440.0, 8.0, 1, 120.0);
    Rex2Audio decoded;
    juce::String decodeError;
    REQUIRE (decodeRex2Audio (rx2File, decoded, decodeError));
    REQUIRE (decoded.frames == (int64_t) std::llround (8.0 * testRate));

    auto source = makeSource (rx2File, MatchStructure::rexLoop);
    const auto output = directory.dir.getChildFile ("out").getChildFile ("rex-bpm.wav");
    const auto plan = resolveMatch (source, bpmOnly(), HostTempoValue { true, 128.0, 1 });
    REQUIRE (plan.action == MatchAction::transform);

    const auto result = renderMatch (makeRequest (rx2File, output, source, plan));
    INFO (result.error);
    REQUIRE (result.success);
    CHECK (result.frames == 330750);
    CHECK (result.sampleRate == Catch::Approx (testRate));
    CHECK (result.channels == 1);

    const auto frequency = estimateFrequency (output, 2.0, 1.0);
    CHECK (std::abs (centsOff (frequency, 440.0)) < 5.0);

    // Second render reuses the validated cache file.
    const auto firstModified = output.getLastModificationTime().toMilliseconds();
    const auto reused = renderMatch (makeRequest (rx2File, output, source, plan));
    REQUIRE (reused.success);
    CHECK (output.getLastModificationTime().toMilliseconds() == firstModified);
}

TEST_CASE ("REX2 Match Scale and combined stereo Match render accurately", "[plugin-match][render][rex2]")
{
    TestDirectory directory;
    const auto rx2Mono = writeRex2Tone (directory.dir.getChildFile ("scale.rx2"), 440.0, 2.0, 1, 120.0);
    auto monoSource = makeSource (rx2Mono, MatchStructure::rexLoop);
    monoSource.sourceFrames = (int64_t) std::llround (2.0 * testRate);
    monoSource.keyTonic = 9;
    monoSource.keyMode = "minor";
    monoSource.keyState = MetadataState::known;

    const auto scalePlan = resolveMatch (monoSource, scaleOnly (0), HostTempoValue { true, 120.0, 1 });
    REQUIRE (scalePlan.action == MatchAction::transform);
    const auto scaleOut = directory.dir.getChildFile ("rex-scale.wav");
    const auto scaleResult = renderMatch (makeRequest (rx2Mono, scaleOut, monoSource, scalePlan));
    INFO (scaleResult.error);
    REQUIRE (scaleResult.success);
    CHECK (scaleResult.frames == monoSource.sourceFrames);
    CHECK (std::abs (centsOff (estimateFrequency (scaleOut, 0.5, 0.5),
                                440.0 * std::pow (2.0, 3.0 / 12.0))) < 5.0);

    const auto rx2Stereo = writeRex2Tone (directory.dir.getChildFile ("stereo.rx2"), 220.0, 4.0, 2, 120.0, true);
    auto stereoSource = makeSource (rx2Stereo, MatchStructure::rexLoop);
    stereoSource.sourceFrames = (int64_t) std::llround (4.0 * testRate);
    stereoSource.channels = 2;
    stereoSource.keyTonic = 9;
    stereoSource.keyMode = "minor";
    stereoSource.keyState = MetadataState::known;

    auto both = bpmOnly();
    both.matchScale = true;
    both.targetTonic = 0;
    const auto bothPlan = resolveMatch (stereoSource, both, HostTempoValue { true, 128.0, 1 });
    REQUIRE (bothPlan.action == MatchAction::transform);
    const auto bothOut = directory.dir.getChildFile ("rex-stereo-both.wav");
    const auto bothResult = renderMatch (makeRequest (rx2Stereo, bothOut, stereoSource, bothPlan));
    INFO (bothResult.error);
    REQUIRE (bothResult.success);
    CHECK (bothResult.channels == 2);
    CHECK (bothResult.frames == (int64_t) std::llround (4.0 * testRate * 120.0 / 128.0));
    CHECK (std::abs (centsOff (estimateFrequency (bothOut, 1.0, 0.5),
                                220.0 * std::pow (2.0, 3.0 / 12.0))) < 5.0);

    juce::AudioFormatManager formats;
    registerSonicatorFormats (formats);
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (bothOut));
    REQUIRE (reader != nullptr);
    juce::AudioBuffer<float> block (2, 1024);
    reader->read (&block, 0, 1024, reader->lengthInSamples / 2, true, true);
    for (int i = 0; i < 1024; ++i)
        CHECK (std::abs (block.getSample (0, i) + block.getSample (1, i)) < 1.0e-3f);
}

TEST_CASE ("REX2 duration limit and corrupt REX2 fail cleanly", "[plugin-match][render][rex2]")
{
    TestDirectory directory;
    const auto rx2File = writeRex2Tone (directory.dir.getChildFile ("limit.rx2"), 440.0, 2.0, 1, 120.0);
    auto source = makeSource (rx2File, MatchStructure::rexLoop);
    source.sourceFrames = (int64_t) std::llround (2.0 * testRate);
    const auto plan = resolveMatch (source, bpmOnly(), HostTempoValue { true, 128.0, 1 });
    auto req = makeRequest (rx2File, directory.dir.getChildFile ("limit-out.wav"), source, plan);
    req.maximumSeconds = 1.0;
    const auto refused = renderMatch (req);
    CHECK_FALSE (refused.success);
    CHECK (refused.error.contains ("duration limit"));

    const auto corrupt = directory.dir.getChildFile ("corrupt.rx2");
    corrupt.replaceWithText ("not a rex2");
    auto badReq = makeRequest (corrupt, directory.dir.getChildFile ("corrupt-out.wav"), source, plan);
    const auto badResult = renderMatch (badReq);
    CHECK_FALSE (badResult.success);
}
