#include "Mpeg4AudioFormat.h"
#include <cmath>

namespace {
struct Info { uint64_t frames; uint32_t rate, channels, bits; };
using ReadAt = int (*)(void*, uint64_t, void*, int);
extern "C" {
    void* son_media_open(void*, uint64_t, ReadAt, Info*);
    bool son_media_read(void*, uint64_t, float*, uint32_t);
    void son_media_close(void*);
}
int readAt(void* raw, uint64_t position, void* bytes, int size) noexcept
{
    try
    {
        auto& stream = *static_cast<juce::InputStream*>(raw);
        if (stream.getPosition() != (int64_t)position && !stream.setPosition((int64_t)position)) return -1;
        return stream.read(bytes, size);
    }
    catch (...) { return -1; }
}
using Decoder = std::unique_ptr<void, decltype(&son_media_close)>;
struct Reader final : juce::AudioFormatReader
{
    Decoder decoder;
    std::array<float, 4096 * 2> buffer {};
    Reader(juce::InputStream* stream, Decoder d, const Info& info)
        : AudioFormatReader(stream, "M4A / AAC"), decoder(std::move(d))
    {
        sampleRate = info.rate;
        lengthInSamples = (juce::int64)info.frames;
        bitsPerSample = info.bits;
        numChannels = info.channels;
        usesFloatingPointData = true;
    }
    bool readSamples(int* const* dest, int channels, int offset, juce::int64 start, int count) override
    {
        clearSamplesBeyondAvailableLength(dest, channels, offset, start, count, lengthInSamples);
        while (count > 0)
        {
            const int n = std::min(count, 4096);
            if (!son_media_read(decoder.get(), (uint64_t)start, buffer.data(), (uint32_t)n)) return false;
            for (int ch = 0; ch < channels; ++ch)
            {
                if (!dest[ch]) continue;
                auto* out = reinterpret_cast<float*>(dest[ch] + offset);
                for (int i = 0; i < n; ++i)
                {
                    const auto v = buffer[(size_t)i * numChannels + (unsigned)ch % numChannels];
                    out[i] = std::isfinite(v) ? v : 0.0f;
                }
            }
            start += n;
            count -= n;
            offset += n;
        }
        return true;
    }
};
}

juce::AudioFormatReader* sonicator::Mpeg4AudioFormat::createReaderFor(juce::InputStream* source, bool deleteOnFail)
{
    std::unique_ptr<juce::InputStream> owner(deleteOnFail ? source : nullptr);
    if (!source || source->getTotalLength() < 8) return nullptr;
    Info info {};
    Decoder decoder(son_media_open(source, (uint64_t)source->getTotalLength(), readAt, &info), son_media_close);
    if (!decoder || info.frames == 0 || info.frames > INT64_MAX || info.channels < 1 || info.channels > 2
        || !info.rate) return nullptr;
    owner.release();
    return new Reader(source, std::move(decoder), info);
}
