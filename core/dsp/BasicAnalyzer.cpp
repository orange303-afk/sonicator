#include "core/ucs/EmbeddedUcs.h"
#include "AnalysisFft.h"
#include "BasicAnalyzer.h"
#include "AnalysisHandoff.h"
#include "core/emu/EblReader.h"
#include "core/audio/ContentSniffer.h"
#include "core/audio/SonicatorFormats.h"
#include "core/audio/ContainerValidation.h"
#include "core/smart/RhythmCandidates.h"
#include <array>
#include <cmath>
#include "core/scanner/WindowsHashStream.h"
namespace sonicator {
namespace {
SampleRecord measure(const juce::File& file, const CancelCheck& cancel, bool hashWhileReading,
                     AnalysisHandoff* handoff, AnalysisHandoff::Prefix& prefix)
{
    SampleRecord r;
    r.filePath = file.getFullPathName(); r.fileName = file.getFileName();
    r.isLink = file.isSymbolicLink();
    // A bank file name is a bare sequence ("Orbit 8080SL289.ebl"); the sample's own name is in
    // the header, and that is what a user searches for. An empty header keeps the file name.
    if (isEblFile(file))
    {
        const auto headerName = readEblName(file);
        if (headerName.isNotEmpty()) r.fileName = headerName;
    }
    r.format = file.getFileExtension().trimCharactersAtStart(".").toUpperCase();
    if (r.format.isEmpty() || ! hasDecodableAudioExtension(r.format))
    {
        const auto sniff = sniffFileContent(file);
        if (sniff.valid() && sniff.kind == FormatKind::AudioPcm)
            r.format = sniff.canonicalFormat;
    }
    juce::String identity;
    if (handoff && !r.isLink && handoff->tryProbe())
    {
        try { identity = AnalysisHandoff::sourceIdentity(file); }
        catch (const std::bad_alloc&) {} // Continue without a cached prefix.
    }
    r.fileSize = file.getSize(); r.dateModified = file.getLastModificationTime().toMilliseconds();
    r.dateCreated = file.getCreationTime().toMilliseconds();
    r.error = validateContainer(file, &r.compatibility);
    if (r.error.isNotEmpty()) return r;
   #if JUCE_WINDOWS
    std::unique_ptr<WindowsHashStream> source;
   #else
    juce::ignoreUnused(hashWhileReading);
   #endif
    juce::AudioFormatManager formats;
    std::unique_ptr<juce::AudioFormatReader> reader;
   #if JUCE_WINDOWS
    if (hashWhileReading && r.fileSize >= 1024 * 1024 && file.hasFileExtension("wav;wave"))
    {
        source = std::make_unique<WindowsHashStream>(file, r.fileSize);
        if (source->ready())
            reader.reset(juce::WavAudioFormat().createReaderFor(new juce::BufferedInputStream(*source, 65536), true));
        if (!reader) source.reset();
    }
   #endif
    if (!reader)
    {
        registerSonicatorFormats(formats);
        reader.reset(formats.createReaderFor(file));
    }
    if (! reader || reader->sampleRate <= 0 || reader->lengthInSamples <= 0
        || reader->numChannels == 0 || reader->numChannels > 64)
    {
        // A missing reader may be an unsupported codec or a corrupt file. Guessing would either
        // hide a real format gap or label a broken file unsupported, so it stays unknown.
        r.error = "Unsupported, empty or corrupt audio file"; return r;
    }
    r.duration = reader->lengthInSamples / reader->sampleRate;
    r.sampleRate = reader->sampleRate; r.numChannels = (int) reader->numChannels;
    r.bitsPerSample = r.format == "MP3" ? 0 : (int) reader->bitsPerSample;
    if (identity.isNotEmpty())
    {
        prefix = handoff->reserve(r, reader->lengthInSamples);
        prefix.identity = identity;
    }
    constexpr int n = 2048, bins = n / 2 + 1;
    const auto& [fft, window] = AnalysisFft::forOrder(11);
    juce::AudioBuffer<float> buffer(r.numChannels, n);
    std::array<float, n * 2> transform {};
    std::array<double, bins> spectrum {};
    double sumSquares = 0;
    for (int64_t offset = 0; offset < reader->lengthInSamples; offset += n)
    {
        if (cancel && cancel()) { r.error = "Cancelled"; return r; }
        int count = (int) juce::jmin<int64_t>(n, reader->lengthInSamples - offset);
        buffer.clear();
        if (! reader->read(&buffer, 0, count, offset, true, true))
        {
            r.error = "Audio decode failed"; r.compatibility = AssetCompatibility::invalid; return r;
        }
        if (offset < prefix.audio.buffer.getNumSamples())
        {
            const int copied = std::min(count, prefix.audio.buffer.getNumSamples() - (int)offset);
            for (int ch = 0; ch < r.numChannels; ++ch)
                prefix.audio.buffer.copyFrom(ch, (int)offset, buffer, ch, 0, copied);
        }
        for (int channel = 0; channel < r.numChannels; ++channel)
        {
            auto* data = buffer.getReadPointer(channel);
            double blockPeak = 0;
            for (int i = 0; i < count; ++i)
            {
                double value = data[i];
                if (! std::isfinite(value))
                {
                    r.error = "Non-finite audio sample"; r.compatibility = AssetCompatibility::invalid; return r;
                }
                blockPeak = juce::jmax(blockPeak, std::abs(value));
                sumSquares += value * value;
            }
            // Zero energy contributes nothing to any spectral bin. Still read
            // every frame and keep the full duration in the RMS denominator.
            if (blockPeak == 0) continue;
            r.peakLevel = juce::jmax(r.peakLevel, blockPeak);
            transform.fill(0);
            std::copy(data, data + count, transform.begin());
            window.multiplyWithWindowingTable(transform.data(), n);
            fft.performFrequencyOnlyForwardTransform(transform.data(), true);
            // Average channel powers rather than downmixing: anti-phase stereo must not cancel.
            for (int k = 0; k < bins; ++k) spectrum[k] += (double) transform[k] * transform[k];
        }
    }
    r.rmsLevel = std::sqrt(sumSquares / ((double) reader->lengthInSamples * r.numChannels));
    double total = 0, weighted = 0, logSum = 0;
    for (int k = 0; k < bins; ++k)
    {
        total += spectrum[k]; weighted += spectrum[k] * (k * r.sampleRate / n);
        logSum += std::log(juce::jmax(spectrum[k], 1.0e-30));
    }
    if (total > 1.0e-20)
    {
        r.spectralCentroid = weighted / total;
        double cumulative = 0;
        for (int k = 0; k < bins; ++k)
        {
            cumulative += spectrum[k];
            if (cumulative >= 0.85 * total) { r.spectralRolloff = k * r.sampleRate / n; break; }
        }
        r.spectralFlatness = juce::jlimit(0.0, 1.0, std::exp(logSum / bins) / (total / bins));
    }
   #if JUCE_WINDOWS
    if (source)
    {
        try { r.fileHash = source->finish(cancel); }
        catch (const std::exception& e) { r.error = juce::String::fromUTF8(e.what()); return r; }
    }
   #endif
    r.dateAnalyzed = juce::Time::currentTimeMillis(); r.version = basicFeaturesVersion;
    r.compatibility = AssetCompatibility::supported;
    return r;
}
} // namespace

SampleRecord BasicAnalyzer::analyze(const juce::File& file, CancelCheck cancel) const
{
    AnalysisHandoff::Prefix unused;
    return measure(file, cancel, false, nullptr, unused);
}

SampleRecord BasicAnalyzer::analyzeAndHash(const juce::File& file, CancelCheck cancel, AnalysisHandoff* handoff) const
{
    AnalysisHandoff::Prefix prefix;
    auto r = measure(file, cancel, true, handoff, prefix);
    if (r.error.isNotEmpty())
    {
        // A decoder failure can still leave readable container metadata.
        if (!cancel || !cancel())
        {
            auto tag = ucs::readEmbedded(file);
            if (tag && tag->isNotEmpty() && file.getSize() == r.fileSize
                && file.getLastModificationTime().toMilliseconds() == r.dateModified)
                r.embeddedUcs = tag;
        }
        if (handoff) handoff->discard(prefix);
        return r;
    }
    try
    {
        if (r.fileHash.isEmpty()) r.fileHash = FileScanner::computeFileHash(file,cancel);
        r.embeddedUcs = ucs::readEmbedded(file);
        if (file.getSize() != r.fileSize || file.getLastModificationTime().toMilliseconds() != r.dateModified)
            r.error = "File changed during analysis; rescan to retry";
    }
    catch (const std::exception& e) { r.error = juce::String::fromUTF8(e.what()); }
    if (r.error.isNotEmpty())
    {
        r.version = 0;
        r.embeddedUcs.reset();
        r.fileHash.clear();
        if (handoff) handoff->discard(prefix);
    }
    else if (handoff && prefix.audio.ok()) handoff->commit(r, std::move(prefix));
    return r;
}
}
