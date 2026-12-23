#include "WavPackAudioFormat.h"
#include <wavpack.h>
#include <array>
#include <cmath>
#include <cstring>

namespace sonicator {
namespace {
juce::InputStream& stream(void* id) { return *static_cast<juce::InputStream*>(id); }

int seekRelative(void* id, int64_t delta, int mode)
{
    auto& input = stream(id);
    const auto length = input.getTotalLength();
    const auto base = mode == SEEK_CUR ? input.getPosition() : mode == SEEK_END ? length : 0;
    if (base < 0 || base > length || delta < -base || delta > length - base) return -1;
    return input.setPosition(base + delta) ? 0 : -1;
}

WavpackStreamReader64 callbacks {
    [](void* id, void* dest, int32_t count) -> int32_t { return stream(id).read(dest, count); },
    nullptr,
    [](void* id) -> int64_t { return stream(id).getPosition(); },
    [](void* id, int64_t pos) { return seekRelative(id, pos, SEEK_SET); },
    seekRelative,
    [](void* id, int c) { return seekRelative(id, -1, SEEK_CUR) == 0 ? c : EOF; },
    [](void* id) -> int64_t { return stream(id).getTotalLength(); },
    [](void*) { return 1; },
    nullptr, nullptr
};

using Context = std::unique_ptr<WavpackContext, decltype(&WavpackCloseFile)>;

class WavPackReader final : public juce::AudioFormatReader
{
public:
    WavPackReader(juce::InputStream* source, Context decoder)
        : AudioFormatReader(source, "WavPack"), context(std::move(decoder))
    {
        sampleRate = WavpackGetSampleRate(context.get());
        numChannels = (unsigned) WavpackGetNumChannels(context.get());
        lengthInSamples = WavpackGetNumSamples64(context.get());
        bitsPerSample = (unsigned) WavpackGetBitsPerSample(context.get());
        usesFloatingPointData = (WavpackGetMode(context.get()) & MODE_FLOAT) != 0;
        shift = 32 - 8 * WavpackGetBytesPerSample(context.get());
    }

    bool readSamples(int* const* dest, int channels, int offset,
                     juce::int64 start, int count) override
    {
        clearSamplesBeyondAvailableLength(dest, channels, offset, start, count, lengthInSamples);
        if (count <= 0) return true;
        auto* ctx = context.get();
        if (WavpackGetSampleIndex64(ctx) != start && !WavpackSeekSample64(ctx, start)) return false;
        while (count > 0)
        {
            const auto frames = std::min(count, 4096);
            if (WavpackUnpackSamples(ctx, buffer.data(), (uint32_t) frames) != (uint32_t) frames
                || WavpackGetNumErrors(ctx) != 0) return false;
            for (int ch = 0; ch < channels; ++ch)
            {
                if (dest[ch] == nullptr) continue;
                auto* out = dest[ch] + offset;
                for (int i = 0; i < frames; ++i)
                {
                    const auto word = buffer[(size_t) i * numChannels + (unsigned) ch % numChannels];
                    if (usesFloatingPointData)
                    {
                        float value;
                        std::memcpy(&value, &word, sizeof(value));
                        out[i] = std::isfinite(value) ? word : 0;
                    }
                    else out[i] = (int) ((uint32_t) word << shift);
                }
            }
            offset += frames;
            count -= frames;
        }
        return true;
    }

private:
    Context context;
    std::array<int32_t, 4096 * 2> buffer;
    int shift;
};
} // namespace

juce::AudioFormatReader* WavPackAudioFormat::createReaderFor(juce::InputStream* source, bool deleteOnFail)
{
    std::unique_ptr<juce::InputStream> owner(deleteOnFail ? source : nullptr);
    char magic[4];
    if (!source || source->read(magic, 4) != 4 || std::memcmp(magic, "wvpk", 4) != 0
        || !source->setPosition(0)) return nullptr;
    char error[128] {};
    Context ctx(WavpackOpenFileInputEx64(&callbacks, source, nullptr, error,
                                        OPEN_NORMALIZE | OPEN_DSD_AS_PCM, 0), WavpackCloseFile);
    if (!ctx || WavpackGetNumChannels(ctx.get()) < 1 || WavpackGetNumChannels(ctx.get()) > 2
        || WavpackGetSampleRate(ctx.get()) == 0 || WavpackGetNumSamples64(ctx.get()) <= 0)
        return nullptr;
    owner.release();
    return new WavPackReader(source, std::move(ctx));
}
} // namespace sonicator
