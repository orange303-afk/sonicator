#include "core/match/OfflineMatchRenderer.h"
#include "core/match/MatchPolicy.h"
#include "core/audio/FormatRegistry.h"
#include "core/audio/SonicatorFormats.h"
#include "core/export/AudioExporter.h"
#include "core/rex/Rex2Decoder.h"
#include "core/smart/Rex2Metadata.h"
#include "rubberband/RubberBandStretcher.h"
#include <algorithm>
#include <cmath>
#include <vector>

#if JUCE_WINDOWS
 #include <windows.h>
#else
 #include <unistd.h>
#endif

namespace sonicator
{
namespace
{
constexpr int64_t blockFrames = 8192;
constexpr int outputBits = 24;
std::atomic<juce::uint64> partialCounter { 0 };

juce::String failureText (const juce::String& text) { return text; }

bool publishNoClobber (const juce::File& partial, const juce::File& destination)
{
    if (destination.existsAsFile()) return false;
#if JUCE_WINDOWS
    return MoveFileExW (partial.getFullPathName().toWideCharPointer(),
                        destination.getFullPathName().toWideCharPointer(), 0) != 0;
#else
    // link() is atomic and fails when the destination appears between the check and the call.
    if (::link (partial.getFullPathName().toRawUTF8(),
                destination.getFullPathName().toRawUTF8()) != 0)
        return false;
    partial.deleteFile(); // the published name now owns the same inode
    return true;
#endif
}

struct SourceFingerprint
{
    int64_t size = 0, modified = 0;
};

SourceFingerprint fingerprintOf (const juce::File& file)
{
    return { file.getSize(), file.getLastModificationTime().toMilliseconds() };
}

bool sameFingerprint (const SourceFingerprint& a, const SourceFingerprint& b)
{
    return a.size == b.size && a.modified == b.modified;
}

bool buildMetadata (juce::AudioFormatWriterOptions& options, const MatchRenderRequest& request)
{
    // A sampler root belongs to the source; a pitch-shifted result moved it by the same interval.
    // A stale loop or slice offset from the original would now point at the wrong audio, so none
    // is copied: the output stays a plain result WAV.
    if (request.source.rootNote >= 0 && request.source.rootState == MetadataState::known)
    {
        const int moved = juce::jlimit (0, 127, request.source.rootNote
                                              + (int) std::llround (request.plan.semitones));
        options = options.withMetadata ("MidiUnityNote", juce::String (moved));
    }
    return true;
}

bool finiteAudio (const juce::AudioBuffer<float>& buffer, int count)
{
    for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
    {
        const auto* samples = buffer.getReadPointer (channel);
        for (int i = 0; i < count; ++i)
            if (! std::isfinite (samples[i])) return false;
    }
    return true;
}

void readIntoBuffer (juce::AudioFormatReader& reader, juce::AudioBuffer<float>& buffer,
                     int64_t position, int count, int channels)
{
    buffer.clear();
    reader.read (&buffer, 0, count, position, true, channels > 1);
}
} // namespace

juce::File matchExportRoot()
{
    return AudioExporter::defaultExportFolder().getChildFile ("match");
}

juce::String matchAlgorithmVersion()
{
    return "rubberband-3.3.0-r3-offline-builtin-fft-v1";
}

juce::String makeMatchResultKey (const MatchSource& source, const MatchPlan& plan,
                                 int64_t sourceSize, int64_t sourceModified)
{
    juce::String material;
    material << matchAlgorithmVersion() << '|'
             << source.identity << '|'
             << juce::String (sourceSize) << '|' << juce::String (sourceModified) << '|'
             << juce::String (source.metadataRevision) << '|'
             << juce::String (source.startFrame) << '|' << juce::String (source.sourceFrames) << '|'
             << juce::String (source.sampleRate, 6) << '|' << juce::String (source.channels) << '|'
             << juce::String ((int) source.structure) << '|'
             << juce::String (source.bpm, 6) << '|' << juce::String ((int) source.bpmState) << '|'
             << juce::String (source.keyTonic) << '|' << source.keyMode << '|'
             << juce::String ((int) source.keyState) << '|'
             << juce::String (plan.timeRatio, 9) << '|' << juce::String (plan.semitones, 9) << '|'
             << juce::String (plan.targetFrames) << '|'
             << juce::String (plan.targetTonic) << '|' << targetModeName (plan.targetMode);
    return juce::SHA256 (material.toRawUTF8(), (size_t) material.getNumBytesAsUTF8())
        .toHexString().substring (0, 40);
}

juce::File matchOutputFile (const juce::String& key, const juce::String& sourceStem,
                            const juce::File& root)
{
    auto stem = AudioExporter::sanitizeStem (sourceStem);
    if (stem.isEmpty()) stem = "sample";
    const auto base = root == juce::File() ? matchExportRoot() : root;
    return base.getChildFile (key).getChildFile (stem + "-match.wav");
}

juce::File findUsableMatchOutput (const juce::String& key, const juce::String& sourceStem,
                                  const juce::File& root, int64_t expectedFrames,
                                  double sampleRate, int channels, juce::String* existingError)
{
    for (int attempt = 0; attempt < 8; ++attempt)
    {
        auto stem = AudioExporter::sanitizeStem (sourceStem);
        if (stem.isEmpty()) stem = "sample";
        if (attempt > 0) stem += "-r" + juce::String (attempt);
        const auto base = root == juce::File() ? matchExportRoot() : root;
        const auto file = base.getChildFile (key).getChildFile (stem + "-match.wav");
        if (! file.existsAsFile()) return file;
        juce::String error;
        if (validateMatchOutput (file, expectedFrames, sampleRate, channels, error)) return file;
        if (existingError != nullptr) *existingError = error;
    }
    return {};
}

bool validateMatchOutput (const juce::File& file, int64_t expectedFrames, double sampleRate,
                          int channels, juce::String& error)
{
    if (! file.existsAsFile())
    {
        error = "Matched WAV is missing";
        return false;
    }
    juce::AudioFormatManager formats;
    registerSonicatorFormats (formats);
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr)
    {
        error = "Matched WAV cannot be reopened";
        return false;
    }
    const auto problem = AudioExporter::validateWavOutput (file, expectedFrames, sampleRate,
                                                           channels, outputBits, false);
    if (problem.isNotEmpty())
    {
        error = problem;
        return false;
    }
    return true;
}

MatchRenderResult renderMatch (const MatchRenderRequest& request, CancelCheck cancel)
{
    MatchRenderResult result;
    result.targetTonic = request.plan.targetTonic;
    result.targetMode = targetModeName (request.plan.targetMode);

    if (request.plan.action != MatchAction::transform)
    {
        result.error = "Match plan is not a transform";
        return result;
    }
    if (! request.sourceFile.existsAsFile())
    {
        result.error = "Source file is missing";
        return result;
    }
    if (request.plan.targetFrames <= 0 || ! std::isfinite (request.plan.timeRatio)
        || ! std::isfinite (request.plan.semitones))
    {
        result.error = "Match plan has invalid parameters";
        return result;
    }
    if (request.outputFile == juce::File() || request.outputFile.getParentDirectory() == juce::File())
    {
        result.error = "Matched output path is empty";
        return result;
    }

    const bool isRex2 = FormatRegistry::instance().classify (request.sourceFile) == FormatKind::Rex2;
    std::unique_ptr<juce::AudioFormatReader> reader;
    int channels = 0;
    double sampleRate = 0.0;
    int64_t totalSourceFrames = 0;
    if (isRex2)
    {
        const auto metadata = extractRex2Metadata (request.sourceFile);
        if (metadata.error.isNotEmpty())
        {
            result.error = metadata.error;
            return result;
        }
        const auto& info = metadata.info;
        channels = info.channels;
        sampleRate = (double) info.sampleRate;
        totalSourceFrames = info.frames;
        if (info.sdatOffset <= 0 || info.sdatSize <= 0 || (info.format != 3 && info.format != 5))
        {
            result.error = "Source audio cannot be read";
            return result;
        }
    }
    else
    {
        juce::AudioFormatManager formats;
        registerSonicatorFormats (formats);
        reader.reset (formats.createReaderFor (request.sourceFile));
        if (reader == nullptr)
        {
            result.error = "Source audio cannot be read";
            return result;
        }
        channels = (int) reader->numChannels;
        sampleRate = reader->sampleRate;
        totalSourceFrames = reader->lengthInSamples;
    }
    if (channels < 1 || channels > 2)
    {
        result.error = "Only mono and stereo sources are supported for Match";
        return result;
    }
    if (! std::isfinite (sampleRate) || sampleRate <= 0.0)
    {
        result.error = "Source sample rate is not usable";
        return result;
    }
    if (request.source.sourceFrames <= 0
        || (double) request.source.sourceFrames / sampleRate
               > juce::jmax (0.0, request.maximumSeconds))
    {
        result.error = "Source is longer than the Match duration limit";
        return result;
    }
    if (request.source.startFrame < 0
        || request.source.startFrame + request.source.sourceFrames > totalSourceFrames)
    {
        result.error = "Source range is outside the file";
        return result;
    }

    const auto before = fingerprintOf (request.sourceFile);
    const auto expected = request.sourceSize >= 0
        ? SourceFingerprint { request.sourceSize, request.sourceModified } : before;
    if (! sameFingerprint (before, expected))
    {
        result.error = "Source changed since Match was requested";
        return result;
    }

    // Reuse a published file only after checking its content, not only its name.
    if (request.outputFile.existsAsFile())
    {
        juce::String error;
        if (validateMatchOutput (request.outputFile, request.plan.targetFrames, sampleRate,
                                 channels, error))
        {
            result.success = true;
            result.file = request.outputFile;
            result.frames = request.plan.targetFrames;
            result.sampleRate = sampleRate;
            result.channels = channels;
            return result;
        }
        result.error = "Published matched WAV is corrupt: " + error;
        return result;
    }

    if (! request.outputFile.getParentDirectory().createDirectory())
    {
        result.error = "Cannot create matched output folder";
        return result;
    }
    // PCM24 is three bytes per sample per channel. The partial file is renamed into place, not
    // copied, so one output size plus a little slack is enough. A full disk must fail before the
    // writer starts, not after a hundred megabytes were written.
    const int64_t needed = request.plan.targetFrames * (int64_t) channels * 3 + 4 * 1024 * 1024;
    const int64_t freeBytes = request.availableBytes >= 0
        ? request.availableBytes
        : request.outputFile.getParentDirectory().getBytesFreeOnVolume();
    if (freeBytes >= 0 && freeBytes < needed)
    {
        result.error = "Not enough disk space for the matched WAV";
        return result;
    }

    // Decode REX2 DWOP audio only after fingerprint, cache reuse, and disk-space checks pass.
    Rex2Audio rexAudio;
    if (isRex2)
    {
        if (cancel && cancel())
        {
            result.cancelled = true;
            result.error = "Match cancelled";
            return result;
        }
        juce::String rexError;
        if (! decodeRex2Audio (request.sourceFile, rexAudio, rexError))
        {
            result.error = rexError.isNotEmpty() ? rexError : "REX2 audio cannot be decoded";
            return result;
        }
        if (rexAudio.channels != channels || (double) rexAudio.sampleRate != sampleRate
            || (int64_t) rexAudio.left.size() < request.source.startFrame + request.source.sourceFrames
            || (channels > 1
                && (int64_t) rexAudio.right.size() < request.source.startFrame + request.source.sourceFrames))
        {
            result.error = "Decoded REX2 audio shape does not match its header";
            return result;
        }
    }

    // The partial keeps a .wav extension so the format manager can reopen it for validation.
    // The partial name must be unique per process and per thread: two workers that ask for the
    // same key at the same tick must not write into one temporary file.
    const auto unique = juce::String::toHexString (juce::Time::getHighResolutionTicks()) + "-"
        + juce::String ((juce::uint64) ++partialCounter);
    const auto partial = request.outputFile.getSiblingFile (
        request.outputFile.getFileNameWithoutExtension() + ".partial-" + unique + ".wav");
    std::unique_ptr<juce::OutputStream> stream;
    if (request.openStream)
        stream = request.openStream (partial);
    else
        stream.reset (partial.createOutputStream().release());
    if (stream == nullptr)
    {
        result.error = "Cannot create matched WAV";
        return result;
    }

    const int64_t targetFrames = request.plan.targetFrames;
    auto options = juce::AudioFormatWriterOptions {}
        .withSampleRate (sampleRate)
        .withNumChannels (channels)
        .withBitsPerSample (outputBits)
        .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::integral);
    buildMetadata (options, request);
    juce::WavAudioFormat wav;
    auto writer = wav.createWriterFor (stream, options);
    if (writer == nullptr)
    {
        stream.reset();
        partial.deleteFile();
        result.error = "WAV writer rejected the matched output";
        return result;
    }

    using Stretcher = RubberBand::RubberBandStretcher;
    const int stretcherOptions = Stretcher::OptionProcessOffline
        | Stretcher::OptionEngineFiner
        | Stretcher::OptionChannelsTogether
        | Stretcher::OptionPitchHighQuality;
    std::unique_ptr<Stretcher> stretcher;
    try
    {
        stretcher = std::make_unique<Stretcher> ((size_t) std::llround (sampleRate), (size_t) channels,
                                                 stretcherOptions, request.plan.timeRatio,
                                                 semitoneRatio ((int) std::llround (request.plan.semitones)));
    }
    catch (...)
    {
        writer.reset();
        partial.deleteFile();
        result.error = "The time/pitch engine could not be started";
        return result;
    }
    stretcher->setMaxProcessSize ((size_t) juce::jmin (blockFrames, request.source.sourceFrames));
    stretcher->setExpectedInputDuration ((size_t) request.source.sourceFrames);

    juce::AudioBuffer<float> input (channels, (int) juce::jmin (blockFrames, request.source.sourceFrames));
    auto readBlock = [&] (juce::AudioBuffer<float>& dest, int64_t position, int count)
    {
        if (! isRex2)
        {
            readIntoBuffer (*reader, dest, position, count, channels);
            return;
        }
        dest.clear();
        std::copy_n (rexAudio.left.data() + position, count, dest.getWritePointer (0));
        if (channels > 1)
            std::copy_n (rexAudio.right.data() + position, count, dest.getWritePointer (1));
    };

    // Pass one: study the whole range. Nothing is written yet, so a cancelled study leaves no
    // partial file behind.
    for (int64_t offset = 0; offset < request.source.sourceFrames;)
    {
        if (cancel && cancel())
        {
            writer.reset();
            partial.deleteFile();
            result.cancelled = true;
            result.error = "Match cancelled";
            return result;
        }
        const int count = (int) juce::jmin<int64_t> (input.getNumSamples(), request.source.sourceFrames - offset);
        readBlock (input, request.source.startFrame + offset, count);
        stretcher->study (input.getArrayOfReadPointers(), (size_t) count,
                          offset + count >= request.source.sourceFrames);
        offset += count;
    }

    juce::AudioBuffer<float> output (channels, (int) juce::jmin (blockFrames, targetFrames));
    int64_t written = 0, retrieved = 0;
    bool writeFailed = false;

    auto drain = [&]
    {
        for (;;)
        {
            // The R3 engine returns -1 once it is finished and its output ring is empty.
            const int available = stretcher->available();
            if (available <= 0) return true;
            if (cancel && cancel()) return false;
            const int count = juce::jmin (available, output.getNumSamples());
            const size_t got = stretcher->retrieve (output.getWritePointer (0) != nullptr
                                                        ? output.getArrayOfWritePointers() : nullptr,
                                                    (size_t) count);
            if (got == 0) return true;
            retrieved += (int64_t) got;
            if (! finiteAudio (output, (int) got))
            {
                result.error = "Matched audio contains NaN or infinity";
                return false;
            }
            const int64_t room = targetFrames - written;
            const int toWrite = (int) juce::jmin<int64_t> (room, (int64_t) got);
            if (toWrite > 0)
            {
                if (! writer->writeFromFloatArrays (output.getArrayOfReadPointers(), channels, toWrite))
                {
                    writeFailed = true;
                    return false;
                }
                written += toWrite;
            }
            if (got < (size_t) count) return true;
        }
    };

    for (int64_t offset = 0; offset < request.source.sourceFrames;)
    {
        if (cancel && cancel())
        {
            writer.reset();
            partial.deleteFile();
            result.cancelled = true;
            result.error = "Match cancelled";
            return result;
        }
        const int count = (int) juce::jmin<int64_t> (input.getNumSamples(), request.source.sourceFrames - offset);
        readBlock (input, request.source.startFrame + offset, count);
        stretcher->process (input.getArrayOfReadPointers(), (size_t) count,
                            offset + count >= request.source.sourceFrames);
        offset += count;
        if (! drain())
        {
            writer.reset();
            partial.deleteFile();
            if (writeFailed) result.error = "Cannot write matched audio";
            else if (result.error.isEmpty())
            {
                result.cancelled = true;
                result.error = "Match cancelled";
            }
            return result;
        }
    }
    if (! drain())
    {
        writer.reset();
        partial.deleteFile();
        result.error = result.error.isNotEmpty() ? result.error : "Cannot finish matched audio";
        return result;
    }

    // Offline mode compensates for padding and delay, so the remaining error is tiny. A larger
    // mismatch is a failure, never a long silence or a chopped note.
    const int64_t tolerance = juce::jmax<int64_t> (1, (int64_t) std::llround (sampleRate / 1000.0));
    if (std::llabs (retrieved - targetFrames) > tolerance || std::llabs (written - targetFrames) > tolerance)
    {
        writer.reset();
        partial.deleteFile();
        result.error = "Matched length differs from the requested length by "
            + juce::String (retrieved - targetFrames) + " frames";
        return result;
    }
    if (written < targetFrames)
    {
        const int padding = (int) (targetFrames - written);
        output.clear();
        if (! writer->writeFromFloatArrays (output.getArrayOfReadPointers(), channels, padding))
        {
            writer.reset();
            partial.deleteFile();
            result.error = "Cannot pad the matched output";
            return result;
        }
        written = targetFrames;
    }
    if (! writer->flush())
    {
        writer.reset();
        partial.deleteFile();
        result.error = "Cannot finalise the matched WAV";
        return result;
    }
    writer.reset();

    // A source edited while the worker was running invalidates the whole result.
    const auto after = fingerprintOf (request.sourceFile);
    if (! sameFingerprint (before, after))
    {
        partial.deleteFile();
        result.error = "Source changed during Match preparation";
        return result;
    }
    juce::String validationError;
    if (! validateMatchOutput (partial, targetFrames, sampleRate, channels, validationError))
    {
        partial.deleteFile();
        result.error = "Matched WAV failed validation: " + validationError;
        return result;
    }
    if (! publishNoClobber (partial, request.outputFile))
    {
        // Another instance published the same key first. Its file is the result; ours is dropped.
        if (! request.outputFile.existsAsFile())
        {
            partial.deleteFile();
            result.error = "Cannot publish the matched WAV";
            return result;
        }
        partial.deleteFile();
        juce::String error;
        if (! validateMatchOutput (request.outputFile, targetFrames, sampleRate, channels, error))
        {
            result.error = "Published matched WAV is corrupt: " + error;
            return result;
        }
    }

    result.success = true;
    result.file = request.outputFile;
    result.frames = targetFrames;
    result.sampleRate = sampleRate;
    result.channels = channels;
    return result;
}
} // namespace sonicator
