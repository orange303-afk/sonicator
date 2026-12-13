#include "MpcSndAudioFormat.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>

namespace sonicator {
namespace {

constexpr int64_t maxFileBytes = 256 * 1024 * 1024;
constexpr int64_t maxDecodedFrames = 128LL * 1024 * 1024;
constexpr int mpc60HeaderBytes = 39;
constexpr int mpc3000HeaderBytes = 38;
constexpr int mpc2000HeaderBytes = 42;

uint16_t readU16Le(const juce::uint8* p) noexcept
{
    return (uint16_t) p[0] | ((uint16_t) p[1] << 8);
}

int16_t readS16Le(const juce::uint8* p) noexcept
{
    return (int16_t) readU16Le(p);
}

uint32_t readU32Le(const juce::uint8* p) noexcept
{
    return (uint32_t) p[0]
         | ((uint32_t) p[1] << 8)
         | ((uint32_t) p[2] << 16)
         | ((uint32_t) p[3] << 24);
}

bool readMpcAsciiName(const juce::uint8* p, int maxLen, juce::String& nameOut) noexcept
{
    int len = 0;
    while (len < maxLen && p[len] != 0)
    {
        const auto ch = p[len];
        if (ch < 0x20 || ch > 0x7e)
            return false;
        ++len;
    }
    nameOut = juce::String::fromUTF8((const char*) p, len).trim();
    return true;
}

int32_t asr32(int32_t v, int shift) noexcept
{
    if (v >= 0) return (int32_t) ((uint32_t) v >> shift);
    return (int32_t) (~(((uint32_t) ~v) >> shift));
}

struct Mpc60Op
{
    enum class Kind { add, sub, shiftOnly };
    Kind kind;
    int shift;
};

int32_t mpc60Transform(uint16_t lo, int16_t hi, const Mpc60Op* ops, int opCount) noexcept
{
    uint64_t base = ((uint64_t) (uint16_t) hi << 16) | (uint64_t) lo;
    if (hi < 0)
        base |= 0xFFFF00000000ULL;
    uint64_t acc = base;
    for (int i = 0; i < opCount; ++i)
    {
        acc = (acc << ops[i].shift) & 0xFFFFFFFFFFFFULL;
        if (ops[i].kind == Mpc60Op::Kind::add)
            acc = (acc + base) & 0xFFFFFFFFFFFFULL;
        else if (ops[i].kind == Mpc60Op::Kind::sub)
            acc = (acc - base) & 0xFFFFFFFFFFFFULL;
    }
    const int32_t upper = (int32_t) (uint32_t) (acc >> 16);
    return asr32(upper, 4);
}

struct Mpc60DecoderState
{
    uint16_t lo = 0;
    int16_t hi = 0;

    int16_t convert(uint16_t inputWord) noexcept
    {
        static constexpr std::array<Mpc60Op, 6> tableA {{
            { Mpc60Op::Kind::add, 2 },
            { Mpc60Op::Kind::sub, 4 },
            { Mpc60Op::Kind::add, 4 },
            { Mpc60Op::Kind::add, 4 },
            { Mpc60Op::Kind::add, 2 },
            { Mpc60Op::Kind::sub, 3 }
        }};
        static constexpr std::array<Mpc60Op, 6> tableB {{
            { Mpc60Op::Kind::add, 1 },
            { Mpc60Op::Kind::sub, 3 },
            { Mpc60Op::Kind::sub, 3 },
            { Mpc60Op::Kind::sub, 3 },
            { Mpc60Op::Kind::add, 5 },
            { Mpc60Op::Kind::shiftOnly, 3 }
        }};
        static constexpr std::array<Mpc60Op, 6> tableC {{
            { Mpc60Op::Kind::sub, 2 },
            { Mpc60Op::Kind::add, 3 },
            { Mpc60Op::Kind::add, 4 },
            { Mpc60Op::Kind::add, 1 },
            { Mpc60Op::Kind::sub, 3 },
            { Mpc60Op::Kind::add, 2 }
        }};

        const int32_t a = mpc60Transform(lo, hi, tableA.data(), (int) tableA.size());
        const int32_t shiftedIn = asr32((int32_t) (((uint32_t) inputWord << 16) | (uint32_t) lo), 8);
        const int32_t next = (int32_t) ((uint32_t) shiftedIn + (uint32_t) a);
        const uint16_t newLo = (uint16_t) ((uint32_t) next & 0xFFFFu);
        const int16_t newHi = (int16_t) (((uint32_t) next >> 16) & 0xFFFFu);

        const int32_t b = mpc60Transform(newLo, newHi, tableB.data(), (int) tableB.size());
        const int32_t c = mpc60Transform(lo, hi, tableC.data(), (int) tableC.size());
        const int32_t mixed = (int32_t) ((uint32_t) b + (uint32_t) c);

        lo = newLo;
        hi = newHi;

        int32_t tmp = asr32(mixed, 3);
        int32_t out = (int32_t) ((uint32_t) mixed + (uint32_t) tmp);
        tmp = asr32(tmp, 1);
        out = (int32_t) ((uint32_t) out + (uint32_t) tmp);

        const int32_t highCheck = asr32(out, 8);
        if (out > 0 && highCheck >= 0x7fff) return 32766;
        if (out < 0 && -highCheck >= 0x7fff) return -32766;
        const int64_t scaled = (int64_t) out * 128;
        return (int16_t) juce::jlimit<int64_t>(-32766, 32766, scaled / 0x7fff);
    }
};

struct HeaderCheck
{
    MpcSndVariant variant = MpcSndVariant::unknown;
    bool isSunNeXt = false;
    bool headerValid = false;
    int64_t requiredBytes = 0;
    juce::String name;
    int level = 100;
    int tuneTenths = 0;
    int channels = 0;
    int sampleRate = 0;
    int bitsPerSample = 16;
    int64_t frameCount = 0;
    int64_t startFrame = 0;
    int64_t endFrame = 0;
    int64_t loopFrameCount = 0;
    bool loopEnabled = false;
    juce::String error;
};

HeaderCheck parseMpcSndHeader(const juce::uint8* bytes, int64_t availableSize)
{
    HeaderCheck h;
    if (availableSize < 4)
    {
        h.error = "File is too small to be an Akai MPC .snd sample";
        return h;
    }

    if (bytes[0] == 0x2e && bytes[1] == 0x73 && bytes[2] == 0x6e && bytes[3] == 0x64)
    {
        h.isSunNeXt = true;
        h.error = "Sun/NeXT .snd audio is not supported";
        return h;
    }

    if (bytes[0] != 0x01)
    {
        h.error = "Not an Akai MPC .snd sample";
        return h;
    }

    if (bytes[1] == 0x04)
    {
        h.variant = MpcSndVariant::mpc2000;
        if (availableSize < mpc2000HeaderBytes)
        {
            h.error = "Truncated MPC2000 .snd header";
            return h;
        }
        if (! readMpcAsciiName(bytes + 0x02, 17, h.name))
        {
            h.error = "MPC2000 .snd header has an invalid sample name";
            return h;
        }
        const int stereoFlag = bytes[0x15];
        if (stereoFlag > 1)
        {
            h.error = "MPC2000 .snd header has an unsupported channel flag";
            return h;
        }
        const int loopFlag = bytes[0x26];
        if (loopFlag > 1)
        {
            h.error = "MPC2000 .snd header has an unsupported loop flag";
            return h;
        }
        const int rate = (int) readU16Le(bytes + 0x28);
        if (rate < 4000 || rate > 192000)
        {
            h.error = "MPC2000 .snd header has an unsupported sample rate";
            return h;
        }
        const int64_t frames = (int64_t) readU32Le(bytes + 0x1e);
        if (frames <= 0 || frames > maxDecodedFrames)
        {
            h.error = "MPC2000 .snd header has an invalid frame count";
            return h;
        }
        h.level = (int) bytes[0x13];
        h.tuneTenths = (int) (int8_t) bytes[0x14];
        h.channels = stereoFlag + 1;
        h.sampleRate = rate;
        h.bitsPerSample = 16;
        h.frameCount = frames;
        h.startFrame = (int64_t) readU32Le(bytes + 0x16);
        h.endFrame = (int64_t) readU32Le(bytes + 0x1a);
        h.loopFrameCount = (int64_t) readU32Le(bytes + 0x22);
        h.loopEnabled = loopFlag == 1;
        h.requiredBytes = mpc2000HeaderBytes + frames * (int64_t) h.channels * 2;
        h.headerValid = true;
        return h;
    }

    if (bytes[1] == 0x02)
    {
        h.variant = MpcSndVariant::mpc3000;
        if (availableSize < mpc3000HeaderBytes)
        {
            h.error = "Truncated MPC3000 .snd header";
            return h;
        }
        if (! readMpcAsciiName(bytes + 0x02, 17, h.name))
        {
            h.error = "MPC3000 .snd header has an invalid sample name";
            return h;
        }
        const int stereoFlag = bytes[0x15];
        if (stereoFlag > 1)
        {
            h.error = "MPC3000 .snd header has an unsupported channel flag";
            return h;
        }
        const int64_t frames = (int64_t) readU32Le(bytes + 0x1e);
        if (frames <= 0 || frames > maxDecodedFrames)
        {
            h.error = "MPC3000 .snd header has an invalid frame count";
            return h;
        }
        h.level = (int) bytes[0x13];
        h.tuneTenths = (int) (int8_t) bytes[0x14];
        h.channels = stereoFlag + 1;
        h.sampleRate = 44100;
        h.bitsPerSample = 16;
        h.frameCount = frames;
        h.startFrame = (int64_t) readU32Le(bytes + 0x16);
        h.endFrame = (int64_t) readU32Le(bytes + 0x1a);
        h.requiredBytes = mpc3000HeaderBytes + frames * (int64_t) h.channels * 2;
        h.headerValid = true;
        return h;
    }

    if (bytes[1] == 0x01)
    {
        h.variant = MpcSndVariant::mpc60;
        if (availableSize < mpc60HeaderBytes)
        {
            h.error = "Truncated MPC60 .snd header";
            return h;
        }
        if (! readMpcAsciiName(bytes + 0x02, 17, h.name))
        {
            h.error = "MPC60 .snd header has an invalid sample name";
            return h;
        }
        // Reserved bytes 0x21..0x25 are zero in saved MPC60 SND files; rejecting non-zero
        // values keeps headerless DOS binary files from matching `0x01 0x01` by chance.
        for (int i = 0x21; i <= 0x25; ++i)
        {
            if (bytes[i] != 0)
            {
                h.error = "MPC60 .snd header reserved bytes are non-zero";
                return h;
            }
        }
        const int64_t frames = (int64_t) readU32Le(bytes + 0x13);
        if (frames <= 0 || frames > maxDecodedFrames)
        {
            h.error = "MPC60 .snd header has an invalid sample count";
            return h;
        }
        const int64_t pairCount = (frames + 1) / 2;
        h.level = (int) bytes[0x1f];
        h.tuneTenths = (int) (int8_t) bytes[0x20];
        h.channels = 1;
        h.sampleRate = 40000;
        h.bitsPerSample = 12;
        h.frameCount = frames;
        h.requiredBytes = mpc60HeaderBytes + pairCount * 3;
        h.headerValid = true;
        return h;
    }

    h.error = "Unsupported .snd variant or headerless sample";
    return h;
}

class MpcSndAudioReader final : public juce::AudioFormatReader
{
public:
    MpcSndAudioReader(MpcSndAudio audioIn, juce::InputStream* stream)
        : juce::AudioFormatReader(stream, "Akai MPC SND"), audio(std::move(audioIn))
    {
        sampleRate = audio.sampleRate;
        bitsPerSample = audio.bitsPerSample;
        usesFloatingPointData = false;
        lengthInSamples = audio.frames();
        numChannels = (unsigned int) audio.channels;
    }

    bool readSamples(int* const* destChannels, int numDestChannels, int startOffsetInDestBuffer,
                     juce::int64 startSampleInFile, int numSamples) override
    {
        if (numSamples <= 0)
            return true;
        const auto available = startSampleInFile >= 0 && startSampleInFile < lengthInSamples
            ? lengthInSamples - startSampleInFile
            : 0;
        const int toRead = (int) juce::jlimit<juce::int64>(0, numSamples, available);
        for (int channel = 0; channel < numDestChannels; ++channel)
        {
            if (destChannels[channel] == nullptr)
                continue;
            const auto& source = channel == 1 && audio.right.size() == audio.left.size()
                ? audio.right : audio.left;
            for (int i = 0; i < toRead; ++i)
            {
                const float value = source[(size_t) (startSampleInFile + i)];
                const float scaled = juce::jlimit(-1.0f, 1.0f, value) * 2147483647.0f;
                destChannels[channel][startOffsetInDestBuffer + i] = (int) std::lround(scaled);
            }
            if (toRead < numSamples)
            {
                juce::zeromem(destChannels[channel] + startOffsetInDestBuffer + toRead,
                              (size_t) (numSamples - toRead) * sizeof(int));
            }
        }
        return true;
    }

private:
    MpcSndAudio audio;
};

} // namespace

MpcSndProbe probeMpcSndFile(const juce::File& file)
{
    MpcSndProbe probe;
    if (! file.existsAsFile())
    {
        probe.detail = "Cannot open .snd file";
        return probe;
    }
    const int64_t size = file.getSize();
    if (size <= 0 || size > maxFileBytes)
    {
        probe.detail = "Invalid .snd file size";
        return probe;
    }
    juce::FileInputStream stream(file);
    if (! stream.openedOk())
    {
        probe.detail = "Cannot read .snd file";
        return probe;
    }
    juce::uint8 header[mpc2000HeaderBytes] {};
    const int toRead = (int) juce::jmin<int64_t>(mpc2000HeaderBytes, size);
    if (stream.read(header, toRead) != toRead)
    {
        probe.detail = "Cannot read .snd header";
        return probe;
    }
    const auto parsed = parseMpcSndHeader(header, size);
    probe.isSunNeXt = parsed.isSunNeXt;
    if (! parsed.headerValid)
    {
        probe.isMpcSnd = parsed.variant != MpcSndVariant::unknown;
        probe.truncated = probe.isMpcSnd;
        probe.variant = parsed.variant;
        probe.detail = parsed.error.isNotEmpty() ? parsed.error : "Unsupported .snd file";
        return probe;
    }
    probe.isMpcSnd = true;
    probe.variant = parsed.variant;
    if (size < parsed.requiredBytes)
    {
        probe.truncated = true;
        probe.detail = "Truncated Akai MPC .snd audio payload";
    }
    return probe;
}

bool decodeMpcSnd(const std::vector<std::byte>& input, MpcSndAudio& out, juce::String& error)
{
    error.clear();
    out = {};
    if (input.size() < 4 || input.size() > (size_t) maxFileBytes)
    {
        error = "Not an Akai MPC .snd file or the file is too large";
        return false;
    }
    const auto* bytes = (const juce::uint8*) input.data();
    const int64_t size = (int64_t) input.size();
    const auto header = parseMpcSndHeader(bytes, size);
    if (! header.headerValid)
    {
        error = header.error;
        return false;
    }
    if (size < header.requiredBytes)
    {
        error = "Truncated Akai MPC .snd audio payload";
        return false;
    }

    out.variant = header.variant;
    out.name = header.name;
    out.sampleRate = header.sampleRate;
    out.channels = header.channels;
    out.bitsPerSample = header.bitsPerSample;
    out.level = header.level;
    out.tuneTenths = header.tuneTenths;
    out.startFrame = juce::jlimit<int64_t>(0, header.frameCount, header.startFrame);
    out.endFrame = header.endFrame > 0
        ? juce::jlimit<int64_t>(out.startFrame, header.frameCount, header.endFrame)
        : header.frameCount;

    if (header.variant == MpcSndVariant::mpc2000 && header.loopEnabled)
    {
        const int64_t loopEnd = out.endFrame > 0 ? out.endFrame : header.frameCount;
        const int64_t loopStart = header.loopFrameCount > 0 && header.loopFrameCount <= loopEnd
            ? loopEnd - header.loopFrameCount
            : out.startFrame;
        if (loopEnd > loopStart)
        {
            out.looping = true;
            out.loopStart = loopStart;
            out.loopEnd = loopEnd;
        }
    }

    out.left.resize((size_t) header.frameCount);
    if (header.channels == 2)
        out.right.resize((size_t) header.frameCount);

    constexpr float pcmScale = 1.0f / 32768.0f;
    if (header.variant == MpcSndVariant::mpc60)
    {
        Mpc60DecoderState state;
        const int64_t pairCount = (header.frameCount + 1) / 2;
        const juce::uint8* src = bytes + mpc60HeaderBytes;
        int64_t outIdx = 0;
        for (int64_t pair = 0; pair < pairCount; ++pair)
        {
            const uint8_t b0 = src[pair * 3 + 0];
            const uint8_t b1 = src[pair * 3 + 1];
            const uint8_t b2 = src[pair * 3 + 2];
            const uint16_t input0 = (uint16_t) (((uint16_t) b0 << 8) | ((uint16_t) (b1 & 0x0fu) << 4));
            const int16_t s0 = state.convert(input0);
            if (outIdx < header.frameCount)
                out.left[(size_t) outIdx++] = (float) s0 * pcmScale;
            if (outIdx < header.frameCount)
            {
                const uint16_t input1 = (uint16_t) (((uint16_t) b2 << 8) | (uint16_t) (b1 & 0xf0u));
                const int16_t s1 = state.convert(input1);
                out.left[(size_t) outIdx++] = (float) s1 * pcmScale;
            }
        }
        out.endFrame = header.frameCount;
        return true;
    }

    const int pcmOffset = header.variant == MpcSndVariant::mpc2000
        ? mpc2000HeaderBytes
        : mpc3000HeaderBytes;
    const juce::uint8* pcm = bytes + pcmOffset;
    if (header.channels == 1)
    {
        for (int64_t i = 0; i < header.frameCount; ++i)
            out.left[(size_t) i] = (float) readS16Le(pcm + i * 2) * pcmScale;
    }
    else
    {
        for (int64_t i = 0; i < header.frameCount; ++i)
        {
            out.left[(size_t) i] = (float) readS16Le(pcm + i * 4) * pcmScale;
            out.right[(size_t) i] = (float) readS16Le(pcm + i * 4 + 2) * pcmScale;
        }
    }
    return true;
}

MpcSndAudioFormat::MpcSndAudioFormat()
    : juce::AudioFormat("Akai MPC SND", ".snd")
{
}

juce::Array<int> MpcSndAudioFormat::getPossibleSampleRates() { return {}; }
juce::Array<int> MpcSndAudioFormat::getPossibleBitDepths() { return { 12, 16 }; }

juce::AudioFormatReader* MpcSndAudioFormat::createReaderFor(juce::InputStream* sourceStream,
                                                            bool deleteStreamIfOpeningFails)
{
    auto refuse = [sourceStream, deleteStreamIfOpeningFails]() -> juce::AudioFormatReader*
    {
        if (deleteStreamIfOpeningFails) delete sourceStream;
        return nullptr;
    };
    if (sourceStream == nullptr)
        return nullptr;
    const auto total = sourceStream->getTotalLength();
    if (total < 4 || total > maxFileBytes)
        return refuse();
    sourceStream->setPosition(0);
    std::vector<std::byte> bytes((size_t) total);
    size_t done = 0;
    while (done < bytes.size())
    {
        const int n = sourceStream->read(bytes.data() + done,
                                         (int) std::min<size_t>(bytes.size() - done, 1u << 20));
        if (n <= 0) break;
        done += (size_t) n;
    }
    if (done != bytes.size())
        return refuse();
    MpcSndAudio audio;
    juce::String error;
    if (! decodeMpcSnd(bytes, audio, error))
        return refuse();
    return new MpcSndAudioReader(std::move(audio), sourceStream);
}

std::unique_ptr<juce::AudioFormatWriter> MpcSndAudioFormat::createWriterFor(
    std::unique_ptr<juce::OutputStream>&, const juce::AudioFormatWriterOptions&)
{
    return nullptr; // Akai MPC .snd is read-only in Sonicator.
}

} // namespace sonicator
